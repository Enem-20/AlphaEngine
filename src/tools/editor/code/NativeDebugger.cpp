#include "NativeDebugger.hpp"
#include "NativeBreakpoints.hpp"
#include "DebuggerMI.hpp"
#include "DebuggerProcess.hpp"
#include "DebuggerReaper.hpp"

#include <array>
#include <deque>

namespace Editor {
namespace {
using Path = std::filesystem::path;
using Alpha::Engine::fail;
using Alpha::Engine::Status;
namespace mi = DebuggerMI;

std::string pathText(const Path& path) {
    auto bytes = path.generic_u8string();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

bool validPath(const Path& path) {
    const auto& text = path.native();
    return path.is_absolute() && text.size() < 8192 &&
           std::ranges::none_of(text, [](auto c) { return c == '\r' || c == '\n' || c == '\0'; });
}

Status validate(std::span<const NativeDebugger::Breakpoint> points) {
    for (const auto& point : points)
        if (!validPath(point.file) || point.line < 1) return fail("Invalid source breakpoint");
    return {};
}

NativeDebugger::Frame frame(std::string_view value) {
    auto file = mi::text(value, "fullname");
    if (file.empty()) file = mi::text(value, "file");
    auto name = mi::text(value, "func");
    if (name.empty() || name == "??") name = mi::text(value, "addr");
    return {mi::number(value, "level"), std::move(name),
            Path(std::u8string_view(reinterpret_cast<const char8_t*>(file.data()), file.size())), mi::number(value, "line")};
}
}

struct NativeDebugger::State {
    enum class Phase { Idle, Starting, Running, Interrupting, Paused, Resuming };
    enum class Kind { Setup, Breakpoint, Run, Resume, Interrupt, Frames, Variables };
    struct Command {
        std::string line;
        Kind kind;
        int level{};
        Breakpoint point{};
    };
    DebuggerReaper reaper;
    std::unique_ptr<DebuggerProcess> process;
    NativeBreakpoints points;
    std::deque<Command> queue;
    std::string status{"Ready"}, buffer, output;
    std::vector<Frame> frames;
    std::vector<Variable> locals;
    Phase phase{Phase::Idle};
    unsigned revision{};
    int selected{}, thread{};
    std::size_t sent{};

    void log(std::string_view text) {
        constexpr std::size_t limit = 128 * 1024;
        if (text.size() > limit) text.remove_prefix(text.size() - limit);
        if (output.size() + text.size() > limit) output.erase(0, std::max(output.size() / 2, output.size() + text.size() - limit));
        output.append(text);
    }
    void finish(std::string message, Path retired = {}) {
        status = std::move(message);
        phase = Phase::Idle;
        frames.clear();
        locals.clear();
        queue.clear();
        points.clear();
        selected = thread = 0;
        sent = 0;
        reaper.submit(std::move(process), std::move(retired));
    }
    void send(std::string command, Kind kind = Kind::Setup, int level = 0) {
        command += '\n';
        queue.push_back({std::move(command), kind, level});
    }
    void breakpoint(const Breakpoint& point, int number, bool priority = false) {
        auto line = number ? "-break-delete " + std::to_string(number)
                           : "-break-insert --source " + mi::quote(pathText(point.file)) +
                             " --line " + std::to_string(point.line);
        Command command{std::move(line) + '\n', Kind::Breakpoint, 0, point};
        if (priority) {
            queue.push_front(std::move(command));
            return;
        }
        if (queue.size() > std::size_t(sent != 0) &&
            (queue.back().kind == Kind::Run || queue.back().kind == Kind::Resume))
            queue.insert(std::prev(queue.end()), std::move(command));
        else queue.push_back(std::move(command));
    }
    void synchronize(std::span<const Breakpoint> requested) {
        points.update(requested, [&](const auto& p, int number) { breakpoint(p, number); });
    }
    void inspect(int level) {
        selected = level;
        locals.clear();
        const auto context = thread ? " --thread " + std::to_string(thread) + " --frame " + std::to_string(level) : "";
        send("-stack-list-variables" + context + " --all-values", Kind::Variables, level);
    }
    void resume(std::string command) {
        if (phase != Phase::Paused) return;
        phase = Phase::Resuming;
        status = "Resuming";
        send(std::move(command), Kind::Resume);
    }
    void stopped(std::string_view record) {
        const auto reason = mi::text(record, "reason");
        if (reason.starts_with("exited")) {
            auto detail = mi::text(record, "exit-code");
            if (detail.empty()) detail = mi::text(record, "signal-name");
            finish(detail.empty() ? "Game exited" : "Game exited: " + detail);
            return;
        }
        status = reason == "breakpoint-hit" ? "Breakpoint" : "Paused";
        const auto signal = mi::text(record, "signal-name");
        if (!signal.empty() && signal != "SIGINT") status = signal;
        phase = Phase::Paused;
        ++revision;
        thread = mi::number(record, "thread-id");
        frames.clear();
        if (const auto location = mi::find(record, "frame"); !location.empty()) frames.push_back(frame(location));
        send("-stack-list-frames 0 63", Kind::Frames);
        inspect(0);
    }
    void result(std::string_view record) {
        if (queue.empty()) return;
        auto command = std::move(queue.front());
        const auto kind = command.kind;
        const auto level = command.level;
        queue.pop_front();
        sent = 0;
        if (kind == Kind::Breakpoint && !points.complete(command.point, record,
                [&](const auto& p, int number) { breakpoint(p, number, true); })) {
            status = "Missing GDB breakpoint number";
            log(status + "\n");
            return;
        }
        if (record.starts_with("^error")) {
            auto message = mi::text(record, "msg");
            if (message.empty()) message = "GDB command failed";
            log(message + "\n");
            if (kind == Kind::Run || kind == Kind::Setup) return finish(std::move(message));
            if (kind == Kind::Resume) phase = Phase::Paused;
            if (kind == Kind::Interrupt && phase == Phase::Interrupting) phase = Phase::Running;
            status = std::move(message);
            return;
        }
        if (phase != Phase::Paused) return;
        if (kind == Kind::Frames) {
            std::vector<Frame> stack;
            mi::fields(mi::find(record, "stack"), [&](auto, auto item) {
                stack.push_back(frame(item));
                return stack.size() < 64;
            });
            if (!stack.empty()) frames = std::move(stack);
        } else if (kind == Kind::Variables && selected == level) {
            locals.clear();
            mi::fields(mi::find(record, "variables"), [&](auto, auto item) {
                locals.push_back({mi::text(item, "name"), mi::text(item, "value")});
                return locals.size() < 256;
            });
        }
    }
    void receive(std::string_view line) {
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.empty() || line.starts_with("(gdb)")) return;
        if (line.starts_with('^')) result(line);
        else if (line.starts_with("*stopped")) stopped(line);
        else if (line.starts_with("*running")) {
            phase = Phase::Running;
            status = "Running";
            frames.clear();
            locals.clear();
            selected = 0;
        } else if (line.front() == '~' || line.front() == '&' || line.front() == '@') {
            log(mi::decode(line.substr(1)));
        } else if (line.front() != '=') {
            log(line);
            log("\n");
        }
    }
    void poll() {
        if (!process) return;
        std::array<char, 8192> bytes;
        for (bool game : {true, false}) {
            for (int batch = 0; batch < 8; ++batch) {
                const int count = process->read(bytes, game);
                if (count <= 0) break;
                if (game) log({bytes.data(), std::size_t(count)});
                else buffer.append(bytes.data(), count);
            }
        }
        std::size_t consumed = 0;
        while (process) {
            auto end = buffer.find('\n', consumed);
            if (end == std::string::npos) break;
            receive(std::string_view(buffer).substr(consumed, end - consumed));
            consumed = end + 1;
        }
        if (consumed) buffer.erase(0, consumed);
        if (!process) return;
        if (buffer.size() > 4 * 1024 * 1024) return finish("GDB response too large");
        if (!process->alive()) return finish("GDB terminated");
        if (!queue.empty() && sent < queue.front().line.size()) {
            const auto n = process->write(std::string_view(queue.front().line).substr(sent));
            if (n < 0) return finish("Cannot write to GDB");
            sent += n;
        }
    }
};

NativeDebugger::NativeDebugger() : state_(std::make_unique<State>()) {}
NativeDebugger::~NativeDebugger() = default;

Status NativeDebugger::start(const Path& executable, const Path& directory, std::span<const Breakpoint> points,
                             const Path& session, DebugLaunch launch) {
    using enum Alpha::Engine::GraphicsBackend;
    if (active()) return fail("Debugger is already active");
    if (!validPath(executable) || !validPath(directory) || (!session.empty() && !validPath(session)))
        return fail("Expected absolute debug paths");
    if (launch.backend != OpenGL && launch.backend != Vulkan) return fail("Unsupported debug backend");
    if (auto result = validate(points); !result) return result;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(executable, ec)) || ec ||
        !std::filesystem::equivalent(directory, executable.parent_path(), ec) || ec)
        return fail("Expected a game executable in the debug directory");
#if defined(__unix__) || defined(__APPLE__)
    if (access(executable.c_str(), X_OK) != 0) return fail("Game binary is not executable");
#endif
    auto process = std::make_unique<DebuggerProcess>();
    if (auto result = process->start(executable, directory); !result) return result;
    auto& s = *state_;
    s.process = std::move(process);
    s.phase = State::Phase::Starting;
    s.status = "Starting GDB";
    s.buffer.clear();
    s.output.clear();
    s.send("-gdb-set mi-async on");
    s.send("-gdb-set pagination off");
    s.send("-gdb-set print elements 48");
    s.send("-gdb-set print max-depth 2");
    if (!session.empty()) {
        s.send("-gdb-set environment ALPHA_LUA_DEBUG=" + pathText(session));
        s.send(launch.backend == Vulkan ? "-gdb-set environment ALPHA_DEBUG_BACKEND=vulkan"
                                        : "-gdb-set environment ALPHA_DEBUG_BACKEND=opengl");
        if (launch.embedded) s.send("-gdb-set environment ALPHA_GAME_VIEW=" + pathText(session));
    }
    s.synchronize(points);
    s.send("-exec-run", State::Kind::Run);
    s.poll();
    if (!s.process) return fail(s.status);
    return {};
}
Status NativeDebugger::breakpoints(std::span<const Breakpoint> points) {
    if (auto result = validate(points); !result) return result;
    if (!active()) return fail("Debugger is not active");
    state_->synchronize(points);
    return {};
}
void NativeDebugger::poll() { state_->poll(); }
void NativeDebugger::stop(Path retired) {
    if (active()) state_->finish("Stopped", std::move(retired));
    else if (!retired.empty()) state_->reaper.submit({}, std::move(retired));
}
void NativeDebugger::pause() {
    if (!running()) return;
    state_->phase = State::Phase::Interrupting;
    state_->status = "Pausing";
    state_->send("-exec-interrupt --all", State::Kind::Interrupt);
}
void NativeDebugger::resume() { state_->resume("-exec-continue"); }
void NativeDebugger::stepIn() { state_->resume("-exec-step"); }
void NativeDebugger::stepOver() { state_->resume("-exec-next"); }
void NativeDebugger::stepOut() { state_->resume("-exec-finish"); }
void NativeDebugger::selectFrame(int level) {
    if (paused() && level != state_->selected && std::ranges::find(state_->frames, level, &Frame::level) != state_->frames.end())
        state_->inspect(level);
}
bool NativeDebugger::active() const { return bool(state_->process); }
bool NativeDebugger::paused() const { return state_->phase == State::Phase::Paused; }
bool NativeDebugger::running() const { return state_->phase == State::Phase::Running; }
int NativeDebugger::selectedFrame() const { return state_->selected; }
unsigned NativeDebugger::stopRevision() const { return state_->revision; }
const std::vector<NativeDebugger::Frame>& NativeDebugger::frames() const { return state_->frames; }
const std::vector<NativeDebugger::Variable>& NativeDebugger::locals() const { return state_->locals; }
const std::string& NativeDebugger::status() const { return state_->status; }
std::string NativeDebugger::takeOutput() { return std::exchange(state_->output, {}); }
}
