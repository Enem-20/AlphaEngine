#pragma once

#include "../project/AssetFingerprint.hpp"
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#if defined(_WIN32)
#include <windef.h>
#include <winbase.h>
#else
#include <sys/stat.h>
#endif

namespace Editor {
class ClangdDatabase {
    using Path = std::filesystem::path;
    Path build_, directory_;

    struct Staging {
        Path directory;
        ~Staging() {
            std::error_code ec;
            std::filesystem::remove(directory / "compile_commands.json", ec);
            std::filesystem::remove(directory / "fingerprint", ec);
            std::filesystem::remove(directory, ec);
        }
    };

    struct Version {
        AssetFingerprint file;
        std::uint64_t changed{};

        static std::uint64_t changeTime(const Path& path) {
#if defined(_WIN32)
            auto handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                      OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (handle == INVALID_HANDLE_VALUE) return 0;
            FILE_BASIC_INFO info{};
            const bool ok = GetFileInformationByHandleEx(handle, FileBasicInfo, &info, sizeof(info));
            CloseHandle(handle);
            return ok ? std::uint64_t(info.ChangeTime.QuadPart) : 0;
#else
            struct stat info{};
            if (::lstat(path.c_str(), &info)) return 0;
#if defined(__APPLE__)
            const auto time = info.st_ctimespec;
#else
            const auto time = info.st_ctim;
#endif
            return std::uint64_t(time.tv_sec) * 1000000000 + time.tv_nsec;
#endif
        }

        bool unchanged(const Path& path) const {
            return changed && changed == changeTime(path) && file.current(path);
        }

        bool read(const Path& path) {
            changed = changeTime(path);
            auto fresh = AssetFingerprint::read(path);
            if (!fresh || changeTime(path) != changed) return false;
            file = std::move(*fresh);
            return true;
        }
    };

    struct Snapshot {
        Version source, target;

        std::string key() const {
            return "1 " + source.file.digest + " " + target.file.digest;
        }
        bool matches(const Path& metadata) const {
            namespace fs = std::filesystem;
            std::error_code ec;
            const auto expected = key();
            if (!fs::is_regular_file(fs::symlink_status(metadata, ec)) ||
                fs::file_size(metadata, ec) != expected.size() || ec)
                return false;
            std::string stored(expected.size(), '\0');
            return Alpha::IO::InputFile(metadata, Alpha::IO::binary).read(stored.data(), stored.size()) && stored == expected;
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

    static bool convert(Alpha::IO::InputFile& source, Alpha::IO::OutputFile& target, auto&& stopped) {
        Alpha::Json::Codec json;
        constexpr std::size_t recordLimit = 1024 * 1024;
        char block[8192];
        std::size_t pos{}, size{};
        auto refill = [&] {
            if (stopped()) return false;
            source.read(block, sizeof block);
            size = source.gcount();
            pos = 0;
            return size != 0;
        };
        auto next = [&]() -> int {
            while (pos < size || refill()) {
                const char c = block[pos++];
                if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return static_cast<unsigned char>(c);
            }
            return EOF;
        };
        if (next() != '[') return false;
        target << '[';
        std::string record;
        for (;;) {
            if (stopped() || next() != '{') return false;
            record.clear();
            auto start = pos - 1;
            bool quoted{}, escaped{};
            unsigned depth = 1;
            while (depth) {
                if (pos == size) {
                    if (record.size() + (pos - start) >= recordLimit) return false;
                    record.append(block + start, pos - start);
                    if (!refill()) return false;
                    start = 0;
                }
                const char c = block[pos++];
                if (escaped) escaped = false;
                else if (quoted && c == '\\') escaped = true;
                else if (c == '"') quoted = !quoted;
                else if (!quoted && c == '{') ++depth;
                else if (!quoted && c == '}') --depth;
            }
            // Parse contiguous objects directly. Only objects spanning multiple reads need a copy.
            std::string_view view(block + start, pos - start);
            if (!record.empty()) {
                if (record.size() + view.size() > recordLimit) return false;
                view = record.append(view);
            }
            auto entry = json.parse(view);
            if (!entry || !filter(*entry)) return false;
            auto result = json.serialize(*entry);
            if (!result || !(target << *result)) return false;
            const auto separator = next();
            if (separator == ']') break;
            if (separator != ',') return false;
            target << ",\n";
        }
        target << "]\n";
        return next() == EOF && source.eof() && !source.bad() && target.good();
    }

    bool update(Snapshot& cache, auto&& stopped) const {
        namespace fs = std::filesystem;
        const auto source = build_ / "compile_commands.json";
        const auto target = directory_ / "compile_commands.json";
        const auto metadata = directory_ / "fingerprint";
        std::error_code ec;
        if (stopped() || !fs::is_regular_file(fs::symlink_status(source, ec))) return false;
        if (!fs::is_directory(fs::symlink_status(directory_, ec)) && !fs::create_directory(directory_, ec))
            return false;
        if (cache.source.unchanged(source) && cache.target.unchanged(target)) return true;
        Snapshot next;
        if (!next.source.read(source) || stopped()) return false;
        if (next.target.read(target) && next.matches(metadata)) {
            cache = std::move(next);
            return true;
        }
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto staging = directory_ / ("pending-" + std::to_string(id));
        if (!fs::create_directory(staging, ec)) return false;
        Staging cleanup{staging};
        const auto temporary = staging / "compile_commands.json";
        Alpha::IO::InputFile input(source, Alpha::IO::binary);
        if (!input) return false;
        Alpha::IO::OutputFile output(temporary, Alpha::IO::binary);
        if (!output) return false;
        const bool converted = convert(input, output, stopped);
        output.close();
        if (!converted || !output || stopped() || !next.target.read(temporary)) return false;
        Alpha::IO::OutputFile fingerprint(staging / "fingerprint", Alpha::IO::binary);
        fingerprint << next.key();
        fingerprint.close();
        if (!fingerprint || stopped() || !next.source.file.current(source) ||
            Version::changeTime(source) != next.source.changed) return false;
        fs::rename(temporary, target, ec);
        if (ec) return false;
        fs::rename(staging / "fingerprint", metadata, ec);
        next.target.changed = Version::changeTime(target);
        cache = std::move(next);
        return true;
    }

    void watch(std::stop_token stop, Snapshot cache) const {
        std::condition_variable_any timer;
        std::mutex mutex;
        std::unique_lock lock(mutex);
        while (!stop.stop_requested()) {
            timer.wait_for(lock, stop, std::chrono::seconds(1), [] { return false; });
            if (!stop.stop_requested()) update(cache, [&] { return stop.stop_requested(); });
        }
    }

  public:
    explicit ClangdDatabase(Path build) : build_(std::move(build)), directory_(build_ / ".alpha-clangd") {}

    std::jthread operator()(std::vector<std::string>& arguments, const std::atomic_bool& stopping) const {
        Snapshot cache;
        const bool ready = update(cache, [&] { return stopping.load(); });
        auto path = (ready ? directory_ : build_).generic_u8string();
        arguments.push_back("--compile-commands-dir=" +
                            std::string(reinterpret_cast<const char*>(path.data()), path.size()));
        if (!ready || stopping.load()) return {};
        return std::jthread([database = *this, cache = std::move(cache)](std::stop_token stop) mutable {
            database.watch(stop, std::move(cache));
        });
    }
};
}
