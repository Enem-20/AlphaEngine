#pragma once

#include "EditorProject.hpp"
#include "Surface.hpp"
#include <future>
#include <stop_token>

namespace Editor {
class ProjectTests {
    using Path = std::filesystem::path;
    enum class Action { Project, Scene, All, Reference, Compare, Screenshot, Pixels, Baseline, Budget };
    struct Request {
        Action action{};
        Path root, build, module, cmake, server, replay;
        std::vector<std::string> scenes;
        unsigned players{1};
    };
    struct Report {
        bool ok{true};
        std::string log;
    };
    Request plan_;
    std::vector<Path> tapes_, builds_;
    std::size_t target_{};
    std::size_t scene_{}, tape_{};
    bool active_{}, dirty_{};
    int scroll_{};
    std::vector<std::string> lines_;
    std::future<Report> worker_;
    std::stop_source stop_;
    bool ok_{true};

    static Report run(const Request& request, std::stop_token stop);
    void launch(Action action);
public:
    ~ProjectTests() { stop_.request_stop(); }
    bool active() const { return active_; }
    void open(const EditorProject&, std::vector<std::string> scenes, unsigned index, bool dirty);
    void draw(Surface&, Window*);
};
}
