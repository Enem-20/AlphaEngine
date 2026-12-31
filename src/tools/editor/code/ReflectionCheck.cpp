#include "ReflectionCheck.hpp"
#include "../core/Utf8.hpp"

#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cctype>
#include <condition_variable>
#include <cstdint>
#include <Alpha/Contracts/IO.hpp>
#include <mutex>
#include <thread>
#include <utility>

#if defined(ALPHA_EDITOR_GXX)
#include "../core/ToolProcess.hpp"
#endif

namespace Editor {
namespace {
namespace fs = std::filesystem;
using Result = ReflectionCheck::Result;
using Args = std::vector<std::string>;

struct Request {
    fs::path build, file;
    std::string text;
    unsigned revision;
};

#ifdef ALPHA_EDITOR_GXX
std::string utf8(const fs::path& path) {
    auto value = path.generic_u8string();
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}

struct Scratch {
    fs::path directory;
    bool create(const fs::path& build, std::string_view text) {
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        auto temp = build / ("alpha-check-" + std::to_string(id));
        std::error_code ec;
        if (!fs::create_directory(temp, ec)) return false;
        directory = std::move(temp);
        Alpha::IO::OutputFile out(directory / "input.hpp", Alpha::IO::binary);
        out.write(text.data(), text.size());
        out.close();
        if (!out) return false;
        Alpha::IO::OutputFile wrapper(directory / "input.cpp");
        wrapper << "#include \"input.hpp\"\n";
        wrapper.close();
        return bool(wrapper);
    }
    ~Scratch() {
        if (directory.empty()) return;
        std::error_code ec;
        fs::remove(directory / "input.cpp", ec);
        fs::remove(directory / "input.hpp", ec);
        fs::remove(directory, ec);
    }
};

bool gameOptions(const fs::path& build, Args& args) {
    auto path = build / "alpha-reflection-CXX";
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || fs::file_size(path, ec) > 65536 || ec) return false;
    Alpha::IO::InputFile input(path);
    bool sdk{}, module{};
    for (std::string line; Alpha::IO::getline(input, line);) {
        if (line.ends_with('\r')) line.pop_back();
        if (line.empty()) continue;
        if (line.contains('\0') || line.size() > 8192 || args.size() >= 1024) return false;
        if (line.starts_with('I') && pathFromUtf8(std::string_view(line).substr(1)).is_absolute()) {
            sdk = true;
            args.emplace_back("-" + line);
        } else if (line.starts_with('D')) {
            auto name = std::string_view(line).substr(1, line.find('=') - 1);
            if (name.empty() || name.find_first_not_of(
                                    "_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != name.npos)
                return false;
            module |= line == "DALPHA_PLAY_MODULE=1";
            args.emplace_back("-" + line);
        } else if (line == "-fno-exceptions" || line == "-fno-rtti")
            args.push_back(std::move(line));
        else
            return false;
    }
    return input.eof() && sdk && module;
}

struct Diagnostics {
    std::string bytes;
    static bool number(std::string_view& s, unsigned& value) {
        const auto end = s.data() + s.size();
        const auto [next, error] = std::from_chars(s.data(), end, value);
        if (error != std::errc{} || !value || next == end || *next != ':') return false;
        s.remove_prefix(next + 1 - s.data());
        return true;
    }
    void read(Result& result, std::string file, const Alpha::Engine::Status& status) const {
        auto rest = std::string_view(bytes);
        std::string_view failure;
        file += ':';
        while (!rest.empty() && result.issues.size() < 32) {
            auto line = rest.substr(0, rest.find('\n'));
            rest.remove_prefix(std::min(line.size() + 1, rest.size()));
            if (line.ends_with('\r')) line.remove_suffix(1);
            if (failure.empty() && line.contains("error:")) failure = line;
            if (!line.starts_with(file)) continue;
            line.remove_prefix(file.size());
            ReflectionCheck::Issue issue;
            if (!number(line, issue.line) || !number(line, issue.column)) continue;
            if (line.starts_with(" ")) line.remove_prefix(1);
            if (line.starts_with("note:") || line.starts_with("required from")) continue;
            issue.warning = line.starts_with("warning:");
            if (!issue.warning && !line.starts_with("error:") && !line.starts_with("fatal error:")) continue;
            line.remove_prefix(line.find(':') + 1);
            if (line.starts_with(' ')) line.remove_prefix(1);
            issue.message = line.substr(0, 2048);
            result.issues.push_back(std::move(issue));
        }
        if (!status && std::ranges::none_of(result.issues, [](const auto& issue) { return !issue.warning; }))
            result.error = failure.empty() ? status.error() : std::string(failure.substr(0, 2048));
    }
};

#endif

Result inspect(const Request& request, [[maybe_unused]] const fs::path& compiler, [[maybe_unused]] auto&& stopped) {
    Result result{request.file, request.revision, {}, {}};
#ifdef ALPHA_EDITOR_GXX
    Args args{utf8(compiler),
              "-std=gnu++26",
              "-freflection",
              "-fsyntax-only",
              "-fdiagnostics-plain-output",
              "-fdiagnostics-column-unit=byte",
              "-fmessage-length=0",
              "-fmax-errors=16",
              "-ftemplate-backtrace-limit=4",
              "-ftemplate-depth=900",
              "-fconstexpr-depth=512",
              "-fconstexpr-ops-limit=33554432",
              "-iquote" + utf8(request.file.parent_path())};
    Scratch scratch;
    std::error_code ec;
    if (!compiler.is_absolute() || !fs::is_regular_file(compiler, ec))
        result.error = "The editor GCC compiler is unavailable";
    else if (!request.build.is_absolute() || !request.file.is_absolute() || !gameOptions(request.build, args))
        result.error = "Configure the editor game target to check C++26 reflection";
    else if (!scratch.create(request.build, request.text))
        result.error = "Cannot stage C++26 source";
    else {
        args.push_back(utf8(scratch.directory / "input.cpp"));
        if (stopped()) return result;
        Diagnostics output;
        auto status = ToolProcess{}.run(args, output.bytes, stopped);
        output.read(result, utf8(scratch.directory / "input.hpp"), status);
    }
#else
    result.error = "C++26 reflection checking requires GCC";
#endif
    return result;
}
}

struct ReflectionCheck::State {
    fs::path compiler;
    std::mutex mutex;
    std::condition_variable_any changed;
    std::optional<Request> queued;
    std::optional<Result> completed;
    std::atomic_uint64_t generation{};
    explicit State(fs::path path) : compiler(std::move(path)) {}
    std::jthread worker{[this](std::stop_token stop) {
        std::unique_lock lock(mutex);
        while (changed.wait(lock, stop, [&] { return queued.has_value(); }) && !stop.stop_requested()) {
            auto request = std::exchange(queued, {});
            const auto current = generation.load();
            lock.unlock();
            auto result = inspect(*request, compiler, [&] {
                return stop.stop_requested() || current != generation.load();
            });
            lock.lock();
            if (current == generation) completed = std::move(result);
        }
    }};
};

ReflectionCheck::ReflectionCheck() = default;
ReflectionCheck::ReflectionCheck(fs::path compiler) : state_(std::make_unique<State>(std::move(compiler))) {}
ReflectionCheck::~ReflectionCheck() = default;

bool ReflectionCheck::uses(std::string_view text) {
    if (!text.contains("^^") && !text.contains("[:") && !text.contains("[[=") && !text.contains("std::meta") &&
        !text.contains("template") && !text.contains("<meta>"))
        return false;
    auto boundary = [&](std::size_t i) {
        return i >= text.size() || (text[i] != '_' && !std::isalnum(static_cast<unsigned char>(text[i])));
    };
    for (std::size_t i = 0; i < text.size();) {
        const auto tail = text.substr(i);
        if (tail.starts_with("//"))
            i = text.find('\n', i + 2);
        else if (tail.starts_with("/*")) {
            const auto end = text.find("*/", i + 2);
            if (end == text.npos) return false;
            i = end + 2;
        } else if (text[i] == '"') {
            ++i;
            while (i < text.size() && text[i] != '\n') {
                if (text[i++] == '"') break;
                if (text[i - 1] == '\\' && i < text.size()) ++i;
            }
        } else {
            if (tail.starts_with("^^") || (tail.starts_with("[:") && !tail.starts_with("[::")) ||
                tail.starts_with("[[=") || tail.starts_with("<meta>") ||
                (tail.starts_with("std::meta") && boundary(i + 9)))
                return true;
            if (tail.starts_with("template") && (!i || boundary(i - 1))) {
                const auto at = tail.find_first_not_of(" \t\r\n", 8);
                if (at != tail.npos && at > 8 && tail.substr(at).starts_with("for") && boundary(i + at + 3))
                    return true;
            }
            ++i;
        }
    }
    return false;
}

void ReflectionCheck::request(const fs::path& build, const fs::path& file, std::string_view text, unsigned revision) {
    if (!state_) {
#ifdef ALPHA_EDITOR_GXX
        state_ = std::make_unique<State>(pathFromUtf8(ALPHA_EDITOR_GXX));
#else
        state_ = std::make_unique<State>(fs::path{});
#endif
    }
    std::lock_guard lock(state_->mutex);
    ++state_->generation;
    state_->completed.reset();
    if (text.size() > 1024 * 1024) {
        state_->queued.reset();
        state_->completed = Result{file, revision, {}, "C++26 check paused above 1 MiB"};
        return;
    }
    state_->queued.emplace(build, file, std::string(text), revision);
    state_->changed.notify_one();
}

void ReflectionCheck::cancel() {
    if (!state_) return;
    std::lock_guard lock(state_->mutex);
    ++state_->generation;
    state_->queued.reset();
    state_->completed.reset();
}

std::optional<ReflectionCheck::Result> ReflectionCheck::poll() {
    if (!state_) return {};
    std::lock_guard lock(state_->mutex);
    return std::exchange(state_->completed, {});
}
}
