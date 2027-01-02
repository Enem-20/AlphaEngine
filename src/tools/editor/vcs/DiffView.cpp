#include "DiffView.hpp"
#include "DiffViewStyle.hpp"
#include "TextMerge.hpp"
#include "ThemePreference.hpp"
#include <Alpha/Engine/GameLoop.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Contracts/IO.hpp>

namespace Editor::Vcs {
namespace {
bool jsonPath(const std::filesystem::path& path) {
    auto extension=path.extension().native();
    return extension.size()==5 && extension[0]=='.' &&
           (extension[1]=='j' || extension[1]=='J') && (extension[2]=='s' || extension[2]=='S') &&
           (extension[3]=='o' || extension[3]=='O') && (extension[4]=='n' || extension[4]=='N');
}
}
struct DiffView::TextPlan {
    enum class Show { Conflict, BaseLocal, BaseIncoming, Sources, Result };
    TextMerge merge;
    std::string ancestor, result;
    TextDiff preview;
    std::size_t current{};
    Show mode{};

    void display(Show show) {
        mode=show;
        if (show==Show::Sources) return;
        if (show==Show::Result) {
            if (auto output=merge.resolve()) {
                result=std::move(*output);
                preview.load(ancestor,result);
            }
            return;
        }
        const auto& conflict=merge.conflicts()[current];
        if (show==Show::BaseLocal) preview.load(conflict.original,conflict.left);
        else if (show==Show::BaseIncoming) preview.load(conflict.original,conflict.right);
        else preview.load(conflict.left,conflict.right);
    }
};

DiffView::DiffView() = default;
DiffView::~DiffView() = default;

void DiffView::load(const std::filesystem::path& file, std::string a, std::string b) {
    source_ = {std::move(a), std::move(b)};
    auto& [before, after] = source_;
    sizes_ = std::to_string(before.size()) + " B   /   " + std::to_string(after.size()) + " B";
    if (before == after) sizes_ += "    Identical";
    warning_.clear();
    scene_.reset();
    text_.reset();
    json_=jsonPath(file);
    output_.clear();
    message_.clear();
    first_ = 0;
    raw_ = saved_ = false;
    auto visual = [&]<class T>() {
        if (!T::supports(file)) return false;
        auto status = view_.emplace<T>().load(file, before, after);
        if (!status) warning_ = status.error();
        return bool(status);
    };
    if (visual.operator()<ImageDiff>() || visual.operator()<ModelDiff>()) return;
    view_.emplace<TextDiff>().load(before, after);
    if (json_ && !scene_.emplace().load(before, after)) scene_.reset();
}
bool DiffView::merge(std::string_view base, const std::filesystem::path& output) {
    if (output.empty() || !output_.empty()) return false;
    // Temporary files from a VCS need not have a .json suffix. Detect a
    // structurally valid scene in any revision before selecting a merger.
    if (!json_ && std::holds_alternative<TextDiff>(view_)) {
        json_=jsonPath(output);
        for (const auto text : {std::string_view(source_[0]),std::string_view(source_[1]),base}) {
            if (json_) break;
            if (text.size()>(8u<<20) || !text.contains("\"objects\"")) continue;
            auto parsed=Alpha::Json::Codec{}.parse(text);
            auto* objects=parsed?parsed->find("objects"):nullptr;
            json_=objects && objects->getIf<Alpha::Json::Array>();
        }
        if (json_ && !scene_.emplace().load(source_[0],source_[1])) scene_.reset();
    }
    if (scene_) {
        if (!scene_->load(source_[0],source_[1],base)) return false;
    } else {
        if (!std::holds_alternative<TextDiff>(view_) || !warning_.empty()) return false;
        auto plan=std::make_unique<TextPlan>();
        if (!plan->merge.load(source_[0],source_[1],base)) return false;
        if (json_) {
            // Never route a malformed or partially deleted scene through
            // a text merge that skips the scene identity/cycle checks.
            for (const auto text : {std::string_view(source_[0]),std::string_view(source_[1]),base}) {
                auto doc=Alpha::Json::Codec{}.parse(text);
                if (!doc) return false;
                auto* objects=doc->find("objects");
                if (objects && objects->getIf<Alpha::Json::Array>()) return false;
            }
        }
        plan->ancestor=base;
        plan->display(plan->merge.ready()?TextPlan::Show::Result:TextPlan::Show::Conflict);
        text_=std::move(plan);
    }
    output_ = output;
    return true;
}

void DiffView::textMerge(Surface& ui, Box area) {
    using Choice=TextMerge::Choice;
    using Show=TextPlan::Show;
    auto& plan=*text_;
    auto& merge=plan.merge;
    int x=area.x+6,y=area.y,w=area.w-12;
    if (w<594 || area.h<198) {
        ui.text(area,"Enlarge the window to review a merge",Palette::secondary,true);
        return;
    }
    if (ui.button({x,y,130,24},"Save merged",false,!saved_ && merge.ready())) {
        auto output=merge.resolve();
        if (!output) message_=output.error();
        else if (json_ && !Alpha::Json::Codec{}.parse(*output))
            message_="The chosen edits produce invalid JSON";
        else if (auto status=createDocumentFile(output_,*output); !status) message_=status.error();
        else { saved_=true; message_="Created "+output_.filename().string(); }
    }
    auto tab=[&](int offset,int width,std::string_view label,Show show,bool enabled=true) {
        if (ui.button({x+offset,y,width,24},label,plan.mode==show,enabled) && plan.mode!=show) plan.display(show);
    };
    auto count=merge.conflicts().size();
    tab(136,98,"Full A / B",Show::Sources);
    tab(240,134,"Base / Result",Show::Result,merge.ready());
    ui.text({x+382,y,w-382,24}, message_.empty()?
        std::to_string(merge.remaining())+" unresolved of "+std::to_string(count):message_,
        saved_?Palette::success:message_.empty()?Palette::secondary:Palette::warning);
    y+=29;
    if (count) {
        auto go=[&](std::size_t index) {
            plan.current=index;
            plan.display(Show::Conflict);
        };
        if (ui.button({x,y,36,24},"<",false,count>1)) go((plan.current+count-1)%count);
        if (ui.button({x+40,y,36,24},">",false,count>1)) go((plan.current+1)%count);
        if (ui.button({x+80,y,106,24},"Next open",false,!merge.ready())) {
            for (std::size_t step=1;step<=count;++step) {
                auto index=(plan.current+step)%count;
                if (merge.conflicts()[index].choice==Choice::Pending) { go(index); break; }
            }
        }
        tab(192,90,"A / B",Show::Conflict);
        tab(286,100,"Base / A",Show::BaseLocal);
        tab(390,100,"Base / B",Show::BaseIncoming);
        auto& conflict=merge.conflicts()[plan.current];
        y+=29;
        const bool selecting=plan.mode!=Show::Sources && plan.mode!=Show::Result;
        auto choose=[&](int pos, std::string_view caption, Choice side) {
            if (ui.button({x+pos,y,92,24},caption,conflict.choice==side,!saved_ && selecting)) {
                merge.choose(plan.current,side);
                message_.clear();
            }
        };
        choose(0,"Take A",Choice::Local);
        choose(96,"Take B",Choice::Incoming);
        choose(192,"Use base",Choice::Ancestor);
        ui.text({x+294,y,w-294,24},"Conflict "+std::to_string(plan.current+1)+" / "+std::to_string(count)+
                "    Base line "+std::to_string(conflict.line),Palette::heading);
        y+=29;
    }
    const bool original=plan.mode==Show::Sources || plan.mode==Show::Conflict;
    diff_style::heading(ui,{x,y,w/2-1,24},false,original?"A":"Base");
    diff_style::heading(ui,{x+w/2,y,w/2-1,24},true,plan.mode==Show::Result?"Result":
                        plan.mode==Show::BaseLocal?"A":"B");
    y+=26;
    auto& comparison=plan.mode==Show::Sources ? std::get<TextDiff>(view_) : plan.preview;
    comparison.draw(ui,{x,y,w,area.y+area.h-y});
}
void DiffView::properties(Surface& ui, Box area) {
    using Choice = SceneMerge::Choice;
    const bool merge = !output_.empty();
    const auto& changes = scene_->changes;
    const int x = area.x+6, w = area.w-12;
    if (merge && ui.button({x, area.y, 136, 24}, "Save merged", false, !saved_ && scene_->ready())) {
        auto value = scene_->resolve();
        if (!value) message_ = value.error();
        else if (auto s = createDocumentFile(output_, *value); !s) message_ = s.error();
        else { saved_ = true; message_ = "Created " + output_.filename().string(); }
    }
    const int offset = merge ? 144 : 0;
    ui.text({x+offset,area.y,w-offset,24}, message_.empty() ?
        std::to_string(changes.size()) + (merge ? " conflicts    /    Select A or B for every conflict" : " scene changes") :
        message_, saved_ ? Palette::success : message_.empty() ? Palette::secondary : Palette::warning);
    const int rows = (area.h - 28)/52;
    first_ = std::clamp(first_ + ui.scroll(area), 0, std::max(0,int(changes.size())-rows));
    for (int i = 0; i < rows && i+first_ < int(changes.size()); ++i) {
        auto& change = scene_->changes[first_+i];
        const int y = area.y+28+i*52;
        ui.fill({x,y,w,50}, Palette::field);
        ui.text({x+5,y,w-10,24},change.path,Palette::heading);
        auto cell = [&](int pos, const std::string& text, Choice value) {
            if (merge && ui.button({pos,y+24,40,24}, value==Choice::Local?"A":"B",change.choice==value,!saved_)) {
                change.choice=value;
                message_.clear();
            }
            const int gap = merge ? 46 : 5;
            ui.text({pos+gap,y+24,w/2-gap-5,24},text,value==Choice::Local?Palette::warning:Palette::success);
        };
        cell(x,change.left,Choice::Local);
        cell(x+w/2,change.right,Choice::Incoming);
    }
}
void DiffView::draw(Surface& ui, GameFrame& frame, Box area) {
    if (!warning_.empty()) {
        ui.text({area.x + 8, area.y, area.w - 16, 26}, warning_, Palette::warning);
        area.y += 28;
        area.h -= 28;
    }
    if (area.h < 80 || area.w < 220) return;
    if (text_) return textMerge(ui, area);
    if (scene_) {
        if (ui.button({area.x+6,area.y,112,24},"Properties",!raw_)) raw_ = false;
        if (ui.button({area.x+122,area.y,80,24},"Text",raw_)) raw_ = true;
        area.y += 28;
        area.h -= 28;
        if (!raw_) return properties(ui, area);
    }
    std::visit(
        [&](auto& value) {
            if constexpr (requires { value.draw(ui, frame, area); })
                value.draw(ui, frame, area);
            else
                value.draw(ui, area);
        },
        view_);
}

namespace {
Result<std::string> readSnapshot(const std::filesystem::path& file) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec) || std::filesystem::file_size(file, ec) > 64ull * 1024 * 1024 || ec)
        return fail("Expected a local file up to 64 MiB");
    return readDocumentFile(file);
}
} // namespace
int externalDiff(int argc, char** argv) {
    // No project discovery, module loading, asset sync or user script execution
    // when started with temporary snapshots from P4V or git difftool.
    if (argc < 4) {
        Alpha::IO::err() << "Usage: AlphaEditor --diff <left> <right> [--as name.ext] [--base ancestor --out new-file]\n";
        return 1;
    }
    std::filesystem::path left(argv[2]), right(argv[3]), kind = left, ancestor, output;
    if (!ModelDiff::supports(left) && !ImageDiff::supports(left) && !jsonPath(left)) kind = right;
    auto a = readSnapshot(left), b = readSnapshot(right);
    if (!a || !b) {
        Alpha::IO::err() << (a ? b.error() : a.error()) << '\n';
        return 1;
    }
    char* executable = argv[0];
    argv[3] = executable;
    auto launch = Game::parseLaunch(argc - 3, argv + 3, "AlphaEditor Diff",
                                    [&](std::string_view flag, int& i, int size, char** args) -> Status {
                                        if (flag == "--as" && i + 1 < size) {
                                            kind = args[++i];
                                            return {};
                                        }
                                        if ((flag == "--base" || flag == "--out") && i + 1 < size) {
                                            (flag == "--base" ? ancestor : output) = args[++i];
                                            return {};
                                        }
                                        return fail("Expected --as, --base, --out or an editor launch option");
                                    });
    if (!launch) {
        Alpha::IO::err() << launch.error() << '\n';
        return 1;
    }
    DiffView view;
    view.load(kind, std::move(*a), std::move(*b));
    if (!ancestor.empty() || !output.empty()) {
        auto base = readSnapshot(ancestor);
        if (!base || output.empty() || !view.merge(*base,output)) {
            Alpha::IO::err() << "Merge needs --base <ancestor> --out <new file> and compatible scenes or UTF-8 text (4 MiB, under 150000 LF per file)\n";
            return 1;
        }
    }
    if (!view.warning().empty()) Alpha::IO::err() << view.warning() << '\n';
    Alpha::IO::out() << view.sizes() << '\n';
    auto& config = launch->config;
    config.width = 1360;
    config.height = 810;
    config.windowTitle = "AlphaEditor   /   Compare";
    config.maxFps = 90;
    std::error_code ec;
    auto folder = std::filesystem::canonical(executable, ec);
    if (!ec) config.assetRoot = folder.parent_path() / "assets";
    auto game = Game::create(executable, config);
    if (!game) {
        Alpha::IO::err() << game.error() << '\n';
        return 1;
    }
    Surface ui(*game);
    ui.requestedScale = ThemePreference{}.loadScale();
    auto result = Game::loop(*game, *launch, [&](float dt) -> Status {
        auto window = game->windows().main();
        if (window && window->isKeyPressed(Key::Escape)) game->requestQuit();
        ui.begin(window ? &*window : nullptr);
        int half = ui.width / 2;
        ui.fill({0, 0, ui.width, 60}, Palette::panel);
        diff_style::heading(ui, {0, 2, half - 1, 26}, false, "A     " + left.filename().string());
        diff_style::heading(ui, {half, 2, half, 26}, true, "B     " + right.filename().string());
        ui.text({12, 29, ui.width - 16, 25}, view.sizes(), Palette::text);
        view.draw(ui, game->draw(), {0, 60, ui.width, ui.height - 60});
        if (auto s = ui.finish(); !s) return s;
        return game->tick(dt);
    });
    auto stopped = game->shutdown();
    if (!result || !stopped) {
        Alpha::IO::err() << (result ? stopped.error() : result.error()) << '\n';
        return 1;
    }
    return output.empty() || view.saved() ? 0 : 1;
}
} // namespace Editor::Vcs
