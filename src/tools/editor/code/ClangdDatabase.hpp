#pragma once

#include "../core/FileStamp.hpp"
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace Editor {
class ClangdDatabase {
    using Path = std::filesystem::path;
    Path build_, directory_;

    struct Staging {
        Path directory;
        ~Staging() {
            std::error_code ec;
            std::filesystem::remove(directory / "compile_commands.json", ec);
            std::filesystem::remove(directory, ec);
        }
    };

    static bool unsupported(std::string_view flag) {
        return flag == "-fno-gnu-unique" || flag == "-freflection";
    }

    static void filterCommand(std::string& line) {
        std::size_t first{};
        char quote{};
        for (std::size_t i = 0; i <= line.size(); ++i) {
            const char c = line[i];
            if (!quote && (!c || c == ' ' || c == '\t' || c == '\r' || c == '\n')) {
                auto word = std::string_view(line).substr(first, i - first);
                if (word.size() > 1 && (word.front() == '"' || word.front() == '\'') && word.front() == word.back())
                    word = word.substr(1, word.size() - 2);
                if (unsupported(word)) std::fill_n(line.begin() + first, i - first, ' ');
                first = i + 1;
            } else if (c == '\\' && quote != '\'') {
                ++i;
            } else if (c == quote) {
                quote = 0;
            } else if (!quote && (c == '"' || c == '\'')) {
                quote = c;
            }
        }
    }

    static bool filter(Alpha::Json::Value& entry) {
        using namespace Alpha::Json;
        auto object = entry.getIf<Object>();
        if (!object) return false;
        for (auto field : {"directory", "file"}) {
            auto item = entry.find(field);
            if (!item || !item->getIf<std::string>() || item->getIf<std::string>()->empty()) return false;
        }
        if (auto command = object->find("command"); command != object->end()) {
            auto text = command->second.getIf<std::string>();
            if (!text || text->empty()) return false;
            filterCommand(*text);
        }
        if (auto arguments = object->find("arguments"); arguments != object->end()) {
            auto args = arguments->second.getIf<Array>();
            if (!args || !std::ranges::all_of(*args, [](const Value& v) { return v.getIf<std::string>(); }))
                return false;
            std::erase_if(*args, [](const Value& v) { return unsupported(*v.getIf<std::string>()); });
            return !args->empty();
        }
        return object->contains("command");
    }

    static bool convert(std::istream& source, std::ostream& target, auto&& stopped) {
        Alpha::Json::Codec json;
        std::istreambuf_iterator<char> it(source), end;
        auto next = [&]() -> char {
            while (it != end && !stopped()) {
                const char c = *it++;
                if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return c;
            }
            return 0;
        };
        if (next() != '[') return false;
        target << '[';
        std::string record;
        for (;;) {
            if (stopped() || next() != '{') return false;
            record = "{";
            bool quoted{}, escaped{};
            unsigned depth = 1;
            while (depth) {
                if (it == end || record.size() >= 1024 * 1024) return false;
                const char c = *it++;
                record += c;
                if (escaped) escaped = false;
                else if (quoted && c == '\\') escaped = true;
                else if (c == '"') quoted = !quoted;
                else if (!quoted && c == '{') ++depth;
                else if (!quoted && c == '}') --depth;
            }
            auto entry = json.parse(record);
            if (!entry || !filter(*entry)) return false;
            auto result = json.serialize(*entry);
            if (!result || !(target << *result)) return false;
            const auto separator = next();
            if (separator == ']') break;
            if (separator != ',') return false;
            target << ",\n";
        }
        target << "]\n";
        return !next() && it == end && !source.bad() && target.good();
    }

    bool update(auto&& stopped) const {
        namespace fs = std::filesystem;
        const auto source = build_ / "compile_commands.json";
        const auto target = directory_ / "compile_commands.json";
        std::error_code ec;
        if (!fs::is_regular_file(source, ec)) return false;
        const auto stamp = fileStamp(source, ec);
        if (ec) return false;
        if (!fs::is_directory(fs::symlink_status(directory_, ec)) && !fs::create_directory(directory_, ec))
            return false;
        if (fs::is_regular_file(fs::symlink_status(target, ec)) && fileStamp(target, ec) >= stamp && !ec &&
            fs::file_size(target, ec) > 2 && !ec)
            return true;
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto staging = directory_ / ("pending-" + std::to_string(id));
        if (!fs::create_directory(staging, ec)) return false;
        Staging cleanup{staging};
        const auto temporary = staging / "compile_commands.json";
        std::ifstream input(source, std::ios::binary);
        if (!input) return false;
        std::ofstream output(temporary, std::ios::binary);
        if (!output) return false;
        const bool converted = convert(input, output, stopped);
        output.close();
        if (!converted || !output || stopped() || fileStamp(source, ec) != stamp || ec) return false;
        fs::rename(temporary, target, ec);
        return !ec;
    }

    void watch(std::stop_token stop) const {
        std::condition_variable_any timer;
        std::mutex mutex;
        std::unique_lock lock(mutex);
        while (!stop.stop_requested()) {
            timer.wait_for(lock, stop, std::chrono::seconds(1), [] { return false; });
            if (!stop.stop_requested()) update([&] { return stop.stop_requested(); });
        }
    }

  public:
    explicit ClangdDatabase(Path build) : build_(std::move(build)), directory_(build_ / ".alpha-clangd") {}

    std::jthread operator()(std::vector<std::string>& arguments, const std::atomic_bool& stopping) const {
        const bool ready = update([&] { return stopping.load(); });
        auto path = (ready ? directory_ : build_).generic_u8string();
        arguments.push_back("--compile-commands-dir=" +
                            std::string(reinterpret_cast<const char*>(path.data()), path.size()));
        if (!ready || stopping.load()) return {};
        return std::jthread([database = *this](std::stop_token stop) { database.watch(stop); });
    }
};
}
