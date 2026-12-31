#pragma once
#include "EditorProject.hpp"

#include "../core/Time.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <deque>
#include <Alpha/Contracts/IO.hpp>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#if defined(_WIN32)
#include <io.h>
#include <fcntl.h>
#else
#include <unistd.h>
#endif

namespace Editor {
class Output {
  public:
    enum Source : unsigned char { Editor, Build, Game, Console };
    enum Level : unsigned char { Info, Warning, Error };
    static constexpr const char* names[]{"Editor", "Build", "Game", "Console"};
    struct Line {
        unsigned long long id, time;
        Source source;
        Level level;
        unsigned short tableColumns{};
        bool heading{};
        std::string text;
    };

  private:
    std::mutex mutex_;
    std::deque<Line> incoming_;
    Alpha::IO::OutputFile log_;
    unsigned long long serial_{};
    static constexpr unsigned limit = 8192;

  public:
    std::deque<Line> lines;
    unsigned revision{};
    void start() { log_.open(Editor::project.build / "editor-output.log", Alpha::IO::binary | Alpha::IO::trunc); }
    void table(Source source, std::string_view message) {
        std::size_t columns{};
        for (auto rest = message; !rest.empty();) {
            const auto part = rest.substr(0, rest.find('\n'));
            columns = std::max(columns, part.size());
            rest.remove_prefix(std::min(part.size() + 1, rest.size()));
        }
        enqueue(source, message, Info, static_cast<unsigned short>(std::min<std::size_t>(16384, columns)));
    }
    void post(Source source, std::string_view message, Level level = Info) {
        enqueue(source, message, level, 0);
    }

  private:
    void enqueue(Source source, std::string_view message, Level level, unsigned short tableColumns) {
        std::lock_guard lock(mutex_);
        unsigned row{};
        while (!message.empty()) {
            const auto n = std::min<std::size_t>(message.find('\n'), 16384);
            auto part = message.substr(0, n);
            if (part.ends_with('\r'))
                part.remove_suffix(1);
            if (!part.empty()) {
                auto severity = level;
                if (level == Info && source != Console) {
                    if (part.contains("error:") || part.contains("CMake Error") ||
                        part.starts_with("FAILED:") || part.contains("undefined reference"))
                        severity = Error;
                    else if (part.contains("warning:") || part.contains("CMake Warning"))
                        severity = Warning;
                }
                const bool heading = tableColumns && row < 2;
                ++row;
                auto& line = incoming_.emplace_back(++serial_, ticks(), source, severity, tableColumns,
                                                    heading, std::string(part));
                std::ranges::replace(line.text, '\0', ' ');
                if (log_.is_open())
                    log_ << line.time << " [" << names[source] << "] " << line.text << '\n';
                if (incoming_.size() > limit)
                    incoming_.pop_front();
            }
            if (n >= message.size())
                break;
            message.remove_prefix(n + unsigned(message[n] == '\n'));
        }
    }
  public:
    void flush() {
        std::lock_guard lock(mutex_);
        if (incoming_.empty())
            return;
        while (!incoming_.empty()) {
            lines.push_back(std::move(incoming_.front()));
            incoming_.pop_front();
            if (lines.size() > limit)
                lines.pop_front();
        }
        if (log_.is_open())
            log_.flush();
        ++revision;
    }
    void clear() {
        flush();
        lines.clear();
        ++revision;
    }
    class Stream {
        Output& destination_;
        Source source_;
        Level level_;
        std::string buffer_;

      public:
        Stream(Output& target, Source source, Level level = Info)
            : destination_(target), source_(source), level_(level) {}
        void append(const char* bytes, std::size_t length) {
            buffer_.append(bytes, length);
            auto end = buffer_.rfind('\n');
            if (end != std::string::npos) {
                destination_.post(source_, std::string_view(buffer_).substr(0, end + 1), level_);
                buffer_.erase(0, end + 1);
            }
            if (buffer_.size() >= 16384)
                finish();
        }
        void finish() {
            destination_.post(source_, buffer_, level_);
            buffer_.clear();
        }
    };
};

class StreamCapture {
    int target_{-1}, saved_{-1};
    std::thread pump_;
#if defined(_WIN32)
    static int duplicate(int fd) { return _dup(fd); }
    static int redirect(int from, int to) { return _dup2(from, to); }
    static void closeFd(int fd) { _close(fd); }
    static int readFd(int fd, char* data, unsigned n) { return _read(fd, data, n); }
    static int writeFd(int fd, const char* data, unsigned n) { return _write(fd, data, n); }
#else
    static int duplicate(int fd) { return dup(fd); }
    static int redirect(int from, int to) { return dup2(from, to); }
    static void closeFd(int fd) { close(fd); }
    static int readFd(int fd, char* data, unsigned n) { return int(read(fd, data, n)); }
    static int writeFd(int fd, const char* data, unsigned n) { return int(write(fd, data, n)); }
#endif
  public:
    void start(Output& out, int fd) {
        if (target_ != -1)
            return;
        int pipes[2];
#if defined(_WIN32)
        if (_fileno(fd == 1 ? stdout : stderr) < 0)
            return;
        if (_pipe(pipes, 8192, _O_BINARY | _O_NOINHERIT) < 0)
            return;
#else
        if (pipe(pipes) < 0)
            return;
#endif
        int saved = duplicate(fd);
        if (saved < 0 || redirect(pipes[1], fd) < 0) {
            closeFd(pipes[0]);
            closeFd(pipes[1]);
            if (saved >= 0)
                closeFd(saved);
            return;
        }
        closeFd(pipes[1]);
        target_ = fd;
        saved_ = saved;
        pump_ = std::thread([&out, reader = pipes[0], fd, saved] {
            Output::Stream stream(out, Output::Game, fd == 2 ? Output::Error : Output::Info);
            char buffer[4096];
            for (;;) {
                int n = readFd(reader, buffer, sizeof(buffer));
                if (n < 0 && errno == EINTR)
                    continue;
                if (n <= 0)
                    break;
                stream.append(buffer, unsigned(n));
                for (int i = 0; i < n;) {
                    int count = writeFd(saved, buffer + i, unsigned(n - i));
                    if (count < 0 && errno == EINTR)
                        continue;
                    if (count <= 0)
                        break;
                    i += count;
                }
            }
            stream.finish();
            closeFd(reader);
        });
    }
    ~StreamCapture() {
        if (target_ < 0)
            return;
        std::fflush(target_ == 1 ? stdout : stderr);
        if (redirect(saved_, target_) < 0)
            closeFd(target_);
        pump_.join();
        closeFd(saved_);
    }
};
}
