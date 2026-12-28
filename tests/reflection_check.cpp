#include "../src/tools/editor/code/ReflectionCheck.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

namespace {
namespace fs = std::filesystem;
using Check = Editor::ReflectionCheck;
using namespace std::chrono_literals;

std::optional<Check::Result> waitFor(Check& check) {
    const auto until = std::chrono::steady_clock::now() + 30s;
    while (std::chrono::steady_clock::now() < until) {
        if (auto result = check.poll()) {
            if (!result->error.empty()) std::cerr << result->error << '\n';
            for (auto& issue : result->issues)
                std::cerr << issue.line << ':' << issue.column << ' ' << issue.message << '\n';
            return result;
        }
        std::this_thread::sleep_for(10ms);
    }
    return {};
}

int run(const fs::path& build) {
    const auto file = build / "game.hpp";
    const auto headers = build / "game includes";
    if (!fs::create_directory(headers)) return 1;
    std::ofstream(headers / "model.hpp") << "struct Model { int field; };\n";
    std::ofstream(build / "local.hpp") << "#include <model.hpp>\n";
    std::ofstream(file) << "#error unsaved\n";
    const auto config = build / "alpha-reflection-CXX";
    std::ofstream(config) << "I" << headers.generic_string() << "\nDALPHA_PLAY_MODULE=1\nDVALUE=42\n";
    const std::string valid = "#pragma once\n#include <meta>\n#include \"local.hpp\"\n"
                              "constexpr auto type = ^^Model;\n[:type:] item{VALUE};\n";
    if (!Check::uses(valid) || !Check::uses("template\n    for (auto x : data)") || Check::uses("int main() {}") ||
        Check::uses("// ^^Type\n/* <meta> */ auto s = \"std::meta\";") || Check::uses("std::metadata a[::count];"))
        return 2;
    Check check;
    check.request(build, file, "#error stale", 1);
    check.request(build, file, valid, 2);
    auto result = waitFor(check);
    if (!result || result->revision != 2 || result->file != file || !result->issues.empty() || !result->error.empty())
        return 3;
    check.request(build, file, valid + "int é=missing;\n", 3);
    result = waitFor(check);
    if (!result || result->revision != 3 || !result->error.empty() || result->issues.size() != 1) return 4;
    auto& issue = result->issues.front();
    if (issue.line != 6 || issue.column != 8 || issue.warning || !issue.message.contains("missing")) return 5;
    std::ofstream(config, std::ios::app) << "-include missing.hpp\n";
    check.request(build, file, valid, 4);
    result = waitFor(check);
    if (!result || result->revision != 4 || result->error.empty() || !result->issues.empty()) return 6;
    check.request(build, file, valid, 5);
    check.cancel();
    if (check.poll()) return 7;
    std::string unchanged;
    std::getline(std::ifstream(file), unchanged);
    return unchanged == "#error unsaved" ? 0 : 8;
}
}

int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = fs::temp_directory_path() / ("alpha reflection " + std::to_string(stamp));
    if (!fs::create_directory(dir)) return 9;
    const int code = run(dir);
    fs::remove_all(dir);
    return code;
}
