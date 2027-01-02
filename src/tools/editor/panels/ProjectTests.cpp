#include "ProjectTests.hpp"
#include "ProjectCTest.hpp"
#include "ProfileBudget.hpp"
#include "ToolProcess.hpp"
#include <Alpha/Engine/System.hpp>
#include <algorithm>

namespace Editor {
namespace {
std::string argument(const std::filesystem::path& p) {
    auto s = p.u8string();
    return {s.begin(), s.end()};
}
// Map arbitrary scene and slot names to a single, portable filename.
std::string referenceName(std::string_view scene, unsigned players, std::string_view slot) {
    std::uint64_t id = 14695981039346656037ull;
    for (auto part : {scene, slot}) {
        for (unsigned char ch : part) id = (id ^ ch) * 1099511628211ull;
        id = (id ^ 0xffu) * 1099511628211ull;
    }
    return std::to_string(id) + "-" + std::to_string(players) + ".avf";
}
}

void ProjectTests::open(const EditorProject& p, std::vector<std::string> scenes, unsigned index, bool dirty) {
    auto base = Alpha::Engine::executableDirectory(nullptr);
    plan_ = {Action::Scene, p.root, p.build, p.bin / p.library, pathFromUtf8(p.cmake),
             base ? *base / "AlphaServer" : Path{}, {}, std::move(scenes)};
#if defined(_WIN32)
    if (base) plan_.server += ".exe";
#endif
    dirty_ = dirty;
    scene_ = index < plan_.scenes.size() ? index : 0;
    tape_ = 0;
    tapes_.clear();
    std::error_code ec;
    for (std::filesystem::directory_iterator it(p.root / "build/replays", ec), end;
         !ec && it != end && tapes_.size() < 1024; it.increment(ec)) {
        if (it->path().extension() == ".areplay" && it->is_regular_file(ec) && !it->is_symlink(ec))
            tapes_.push_back(it->path());
    }
    std::ranges::sort(tapes_);
    builds_ = {p.build};
    target_ = 0;
    // Only configured, direct children of this project's build directory.
    ec.clear();
    for (std::filesystem::directory_iterator it(p.root / "build", ec), end;
         !ec && it != end && builds_.size() < 128; it.increment(ec)) {
        std::error_code error;
        if (it->path() != p.build && !it->is_symlink(error) &&
            std::filesystem::is_regular_file(it->path() / "CTestTestfile.cmake", error))
            builds_.push_back(it->path());
    }
    std::sort(builds_.begin()+1, builds_.end());
    active_ = true;
}

ProjectTests::Report ProjectTests::run(const Request& r, std::stop_token stop) {
    Report result;
    auto invoke = [&](std::vector<std::string> args, std::string_view title) {
        std::string log;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
        auto cancelled = [&] { return stop.stop_requested() || std::chrono::steady_clock::now() >= deadline; };
        auto status = ToolProcess{}.run(args, log, cancelled, title, false, 256 * 1024);
        if (!status) {
            result.ok = false;
            result.log += stop.stop_requested() ? "Cancelled\n" : cancelled() ? "Timed out\n" : status.error() + "\n";
        }
        if (result.log.size() < (2u << 20)) result.log += log + "\n";
    };
    if (r.action == Action::Project) {
        if (auto s = runProjectCTest(r.cmake,r.build,stop,result.log); !s) {
            result.ok = false;
            result.log.insert(0,s.error()+"\n");
        }
        return result;
    }
    std::error_code ec;
    const auto profiles = r.build / "profiles";
    const auto refs = r.root / "build/references";
    std::filesystem::create_directories(profiles, ec);
    if (!ec && (r.action == Action::Reference || r.action == Action::Screenshot || r.action == Action::Baseline))
        std::filesystem::create_directories(refs, ec);
    if (ec) return {false, ec.message()};
    const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
    unsigned index{};
    for (const auto& scene : r.scenes) {
        if (stop.stop_requested()) return {false, "Cancelled"};
        auto report = "check-" + std::to_string(stamp) + "-" + std::to_string(++index) + ".json";
        auto baseline=refs/referenceName(scene,r.players,argument(r.replay.filename()));
        baseline.replace_extension(".profile.json");
        const auto capture = r.action==Action::Baseline ? baseline : profiles/report;
        std::vector<std::string> args{argument(r.server), "check", "--project", argument(r.root),
                    "--module", argument(r.module), "--scene", scene, "--players", std::to_string(r.players),
                    "--capture", argument(capture)};
        if (r.replay.empty()) args.insert(args.end(), {"--frames", "180", "--seed", "1"});
        else args.insert(args.end(), {"--replay", argument(r.replay)});
        if (r.action == Action::Reference || r.action == Action::Compare) {
            auto file = refs / referenceName(scene, r.players, argument(r.replay.filename()));
            result.log += argument(file.filename()) + "\n";
            args.insert(args.end(), {r.action == Action::Reference ? "--reference" : "--compare", argument(file)});
        }
        if (r.action == Action::Screenshot || r.action == Action::Pixels) {
            auto file = refs / referenceName(scene, r.players, argument(r.replay.filename()));
            file.replace_extension(".bmp");
            result.log += argument(file.filename()) + "\n";
            args.insert(args.end(), {r.action == Action::Screenshot ? "--screenshot" : "--check-screen", argument(file)});
        }
        result.log += scene + "   /   " + argument(capture.filename()) + "\n";
        invoke(std::move(args), "Scene check");
        if (r.action == Action::Budget && result.ok) {
            auto a=ProfileReader::load(baseline), b=ProfileReader::load(capture);
            if (!a || !b) {
                result.ok=false;
                result.log+="Cannot load profile: "+(!a?a.error():b.error())+"\n";
                break;
            }
            auto rules=r.root/"editor/profile-budget.json";
            if (!std::filesystem::exists(rules,ec) && !ec) rules.clear();
            auto s=ProfileBudget::check(*a,*b,rules);
            result.ok=bool(s);
            result.log+=s?"Performance checks passed\n":s.error()+"\n";
        }
    }
    return result;
}

void ProjectTests::launch(Action action) {
    if (worker_.valid()) return;
    auto request = plan_;
    request.action = action;
    if (action == Action::Project) request.build = builds_[target_];
    if (action != Action::Project && action != Action::All) {
        request.scenes = {plan_.scenes.at(scene_)};
        if (tape_) request.replay = tapes_[tape_-1];
    }
    lines_.clear();
    scroll_ = 0;
    stop_ = std::stop_source{};
    worker_ = std::async(std::launch::async, run, std::move(request), stop_.get_token());
}

void ProjectTests::draw(Surface& ui, Window* window) {
    if (worker_.valid() && worker_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto report = worker_.get();
        ok_ = report.ok;
        for (std::string_view rest = report.log; !rest.empty();) {
            auto n = rest.find_first_of("\r\n");
            if (n) lines_.emplace_back(rest.substr(0, n));
            rest.remove_prefix(n == rest.npos ? rest.size() : n+1);
        }
    }
    const bool busy = worker_.valid(), scene = !plan_.scenes.empty() && !busy;
    const int w = ui.width - 32;
    ui.fill({0, 0, ui.width, ui.height}, Palette::background);
    ui.text({16, 12, w-125, 24}, "Test Runner    /    " + project.name, Palette::heading);
    if (ui.button({w-86, 10, 102, 26}, busy ? "Cancel" : "Close") ||
            (window && window->isKeyPressed(Key::Escape))) {
        if (busy) stop_.request_stop();
        else active_ = false;
        return;
    }
    ui.text({16, 45, w, 22}, dirty_ ? "Unsaved changes. Checks use the last saved scene and built module." :
            "Scene checks run the built module in isolation. Open Profiler > Compare to inspect CPU and memory.",
            dirty_ ? Palette::warning : Palette::secondary);
    const int col = (w-12)/3;
    if (ui.button({16, 76, col, 26}, plan_.scenes.empty() ? "No scene" : plan_.scenes[scene_] + "  >", false, scene))
        scene_ = (scene_ + 1) % plan_.scenes.size();
    if (ui.button({22+col, 76, col, 26}, tape_ ? argument(tapes_[tape_-1].filename()) : "No replay  /  180 frames",
                  tape_, scene && !tapes_.empty() && plan_.players == 1))
        tape_ = (tape_ + 1) % (tapes_.size()+1);
    if (ui.button({28+col*2, 76, col, 26}, plan_.players == 2 ? "Split screen" : "One player", false, scene && !tape_))
        plan_.players = 3 - plan_.players;
    if (ui.button({16, 109, col, 26}, "Run CTest", false, !busy)) launch(Action::Project);
    if (ui.button({22+col, 109, col, 26}, "Check scene", false, scene)) launch(Action::Scene);
    if (ui.button({28+col*2, 109, col, 26}, "Check all scenes", false, scene && !tape_)) launch(Action::All);
    if (ui.button({16, 142, col, 26}, "Create reference", false, scene)) launch(Action::Reference);
    if (ui.button({22+col, 142, col, 26}, "Compare render data", false, scene)) launch(Action::Compare);
    ui.text({28+col*2,142,col,26}, busy ? "Running..." : lines_.empty() ? "Ready" : ok_ ? "Passed" : "Failed",
            busy || lines_.empty() ? Palette::secondary : ok_ ? Palette::success : Palette::error);
    if (ui.button({16, 175, col, 26}, "CTest / " + argument(builds_[target_].filename()) + "  >",
                  false, !busy && builds_.size() > 1)) target_ = (target_ + 1) % builds_.size();
    if (ui.button({22+col,175,col,26}, "Capture GPU frame", false, scene)) launch(Action::Screenshot);
    if (ui.button({28+col*2,175,col,26}, "Compare pixels", false, scene)) launch(Action::Pixels);
    if (ui.button({16,208,col,26},"Save CPU baseline",false,scene)) launch(Action::Baseline);
    if (ui.button({22+col,208,col,26},"Check performance",false,scene)) launch(Action::Budget);
    ui.text({28+col*2,208,col,26},tape_?"Seed from replay":"Seed 1   /   60 Hz",Palette::secondary);
    const Box area{16, 242, w, ui.height-258};
    ui.fill(area, Palette::field);
    const int count = std::max(0,area.h/21);
    scroll_ = std::clamp(scroll_ + ui.scroll(area), 0, std::max(0,int(lines_.size())-count));
    for (int i=0; i<count && i+scroll_ < int(lines_.size()); ++i)
        ui.text({22,area.y+i*21,w-12,21},lines_[i+scroll_],Palette::text);
}
}
