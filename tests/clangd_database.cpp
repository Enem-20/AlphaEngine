#include "Check.hpp"
#include "../src/tools/editor/code/ClangdDatabase.hpp"

namespace {
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using namespace Alpha::Json;

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string option(const fs::path& path) {
    auto bytes = path.generic_u8string();
    return "--compile-commands-dir=" + std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}
}

int main() {
    auto id = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto build = fs::temp_directory_path() / ("clangd database " + std::to_string(id));
    CHECK(fs::create_directory(build));
    const auto source = build / "compile_commands.json";
    const auto cache = build / ".alpha-clangd" / "compile_commands.json";
    Editor::ClangdDatabase database(build);
    std::atomic_bool stopping{};
    std::vector<std::string> args;
    for (auto invalid : {"", "[]", "[{}", "[{}]", "[{\"file\":\"x\",\"command\":true}]"}) {
        std::ofstream(source) << invalid;
        args.clear();
        CHECK(!database(args, stopping).joinable());
        CHECK(args.size() == 1 && args.front() == option(build) && !fs::exists(cache));
    }

    const std::string command =
        R"(g++ -I"/include -freflection dir" -DVALUE='a -fno-gnu-unique }' -freflection "-fno-gnu-unique" -funknown -c a.cpp)";
    const Array words{"g++", "-freflection", "-DTEST=-freflection", "-fno-gnu-unique", "-Wextra", "-c", "b.cpp"};
    const auto input = MUST(Codec{}.serialize(Array{
        Object{{"directory", "/tmp/a b"}, {"file", "a.cpp"}, {"command", command}},
        Object{{"directory", "/tmp/a b"}, {"file", "b.cpp"}, {"arguments", words}}}));
    std::ofstream(source, std::ios::binary) << input;
    args.clear();
    auto watcher = database(args, stopping);
    CHECK(watcher.joinable() && args.size() == 1 && args.front() == option(cache.parent_path()));
    CHECK(read(source) == input);
    auto result = MUST(Codec{}.parse(read(cache)));
    auto entries = result.getIf<Array>();
    CHECK(entries && entries->size() == 2);
    auto filtered = (*entries)[0].find("command")->getIf<std::string>();
    CHECK(filtered && filtered->starts_with(R"(g++ -I"/include -freflection dir" -DVALUE='a -fno-gnu-unique }')"));
    CHECK(!filtered->substr(filtered->find('}')).contains("-freflection"));
    CHECK(!filtered->substr(filtered->find('}')).contains("-fno-gnu-unique"));
    CHECK(filtered->ends_with("-funknown -c a.cpp"));
    CHECK(*(*entries)[1].find("arguments") == Value(Array{"g++", "-DTEST=-freflection", "-Wextra", "-c", "b.cpp"}));

    const auto stamp = fs::last_write_time(source);
    auto replace = [&](std::string_view flag, fs::file_time_type time) {
        std::ofstream(source) << R"([{"directory":"x","file":"a.cpp","command":"g++ -freflection -D)"
                              << flag << R"( a.cpp"}])";
        fs::last_write_time(source, time);
    };
    auto waitFor = [&](std::string_view flag) {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!read(cache).contains(flag)) {
            CHECK(std::chrono::steady_clock::now() < deadline);
            std::this_thread::sleep_for(20ms);
        }
    };
    replace("UPDATED", stamp + 2s);
    waitFor("-DUPDATED");
    const auto same = fs::last_write_time(source);
    const auto size = fs::file_size(source);
    replace("CHANGED", same);
    CHECK(fs::file_size(source) == size);
    waitFor("-DCHANGED");
    replace("EARLIER", stamp - 1h);
    waitFor("-DEARLIER");
    watcher.request_stop();
    watcher.join();
    CHECK(!read(cache).contains("-freflection"));
    const auto cached = fs::last_write_time(cache);
    args.clear();
    CHECK(database(args, stopping).joinable() && fs::last_write_time(cache) == cached);
    replace("RESTART", fs::last_write_time(source));
    args.clear();
    CHECK(database(args, stopping).joinable() && read(cache).contains("-DRESTART"));
    std::ofstream(cache) << "[{}]";
    args.clear();
    CHECK(database(args, stopping).joinable() && read(cache).contains("-DRESTART"));
    std::ofstream(source) << "[";
    fs::last_write_time(source, stamp + 4s);
    args.clear();
    CHECK(!database(args, stopping).joinable() && args.front() == option(build));
    CHECK(read(cache).contains("-DRESTART"));
    fs::remove_all(build);
}
