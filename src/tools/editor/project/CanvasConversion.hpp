#pragma once
#include "EditorProject.hpp"
#include "Output.hpp"
#include <Alpha/Engine/System.hpp>
#include <future>
#include <vector>

namespace Editor {
class CanvasConversion {
    using Status = Alpha::Engine::Status;
    std::future<Status> job_;

  public:
    bool running() const { return job_.valid(); }
    Status start(Output& output, const std::vector<std::filesystem::path>& inputs, std::string_view format) {
        if (job_.valid()) return Alpha::Engine::fail("UI conversion in progress");
        const auto script = std::filesystem::path(project.sdk) / "lib/cmake/AlphaEngine/ui.cmake";
        std::error_code ec;
        if (project.sdk.empty() || !std::filesystem::is_regular_file(script, ec))
            return Alpha::Engine::fail("UI converter missing. Update the editor SDK.");
        std::vector<std::string> args{project.cmake, "-P", script.string(), std::string(format), "--"};
        for (const auto& input : inputs) args.push_back(input.string());
        job_ = std::async(std::launch::async, [&output, args = std::move(args)]() -> Status {
            std::vector<const char*> command;
            for (const auto& arg : args) command.push_back(arg.c_str());
            Output::Stream lines(output, Output::Build);
            auto status = Alpha::Engine::runProcess(command, [](void* context, std::string_view text) {
                static_cast<Output::Stream*>(context)->append(text.data(), text.size());
            }, &lines);
            lines.finish();
            if (!status) return Alpha::Engine::fail("UI conversion failed. See Output.");
            return {};
        });
        return {};
    }
    bool ready() const {
        return job_.valid() && job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }
    Status finish() { return job_.get(); }
};
}
