#include "../src/tools/editor/code/ReflectionCheck.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

namespace {
namespace fs = std::filesystem;
using Check = Editor::ReflectionCheck;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

int compiler(const fs::path& wrapper) {
    const auto directory = wrapper.parent_path();
    std::string text;
    std::getline(std::ifstream(directory / "input.hpp"), text);
    if (text == "fresh") return 0;
    std::cerr << std::string(256 * 1024, 'x');
    std::ofstream(directory.parent_path() / "active") << "active";
    std::this_thread::sleep_for(2s);
    return 1;
}

bool cancellation(const fs::path& build, const fs::path& program) {
    const auto active = build / "active";
    const auto file = build / "game.hpp";
    for (int mode : {0, 1, 2}) {
        fs::remove(active);
        Clock::time_point start;
        {
            Check check(program);
            check.request(build, file, "slow", 1);
            const auto deadline = Clock::now() + 5s;
            while (!fs::exists(active)) {
                if (check.poll() || Clock::now() >= deadline) return false;
                std::this_thread::sleep_for(1ms);
            }
            start = Clock::now();
            if (mode == 0) {
                check.cancel();
                if (check.poll()) return false;
            } else if (mode == 1) {
                check.request(build, file, "fresh", 2);
                while (true) {
                    if (auto result = check.poll()) {
                        if (result->revision != 2 || !result->error.empty()) return false;
                        break;
                    }
                    if (Clock::now() - start >= 1s) return false;
                    std::this_thread::sleep_for(1ms);
                }
            }
        }
        const auto elapsed = Clock::now() - start;
        std::cout << "compiler stop " << mode << " us="
                  << std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count() << '\n';
        if (elapsed >= 1s) return false;
        for (const auto& item : fs::directory_iterator(build))
            if (item.path().filename().string().starts_with("alpha-check-")) return false;
    }
    return true;
}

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

int run(const fs::path& build, const fs::path& program) {
    const auto file = build / "game.hpp";
    const auto headers = build / "game includes";
    if (!fs::create_directory(headers)) return 1;
    std::ofstream(headers / "model.hpp") << "struct Model { int field; };\n";
    std::ofstream(build / "local.hpp") << "#include <model.hpp>\n";
    std::ofstream(file) << "#error unsaved\n";
    const auto config = build / "alpha-reflection-CXX";
    std::ofstream(config) << "I" << headers.generic_string() << "\nDALPHA_PLAY_MODULE=1\nDVALUE=42\n";
    if (!cancellation(build, program)) return 10;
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

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "-std=gnu++26") return compiler(argv[argc - 1]);
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = fs::temp_directory_path() / ("alpha reflection " + std::to_string(stamp));
    if (!fs::create_directory(dir)) return 9;
    const int code = run(dir, fs::absolute(argv[0]));
    fs::remove_all(dir);
    return code;
}
