#pragma once

#include "Console.hpp"
#include "EditorStyle.hpp"
#include "Ascii.hpp"
#include <Alpha/Contracts/IO.hpp>
#include <charconv>

namespace Editor {
class Commands {
    GameLua::State<16384> state_;
    Output& output_;
    ConsolePanel& console_;
    static std::string quoted(std::string_view value) {
        Alpha::IO::Writer stream;
        stream << Alpha::IO::quoted(value);
        return std::move(stream).str();
    }

  public:
    Commands(Output& out, ConsolePanel& console) : output_(out), console_(console) {}
    Status execute(const std::string& text, EditorFrame& frame, auto&& commit) {
        auto space = text.find(' ');
        auto verb = text.substr(0, space);
        auto pos = text.find_first_not_of(' ', space);
        auto arg = pos == text.npos ? std::string{} : text.substr(pos);
        auto print = [&](std::string_view value) { output_.post(Output::Console, value); };
        print("> " + text);
        if (text == "help") {
            print("play  stop  pause  step  build  save  undo  redo  focus  fit  grid  snap");
            print("scenes  scene N  objects  select N  parent N  unparent  new [name]  duplicate  delete");
            print("components  add Type  remove Type  open path  echo text  history  clear  reset");
            print("Lua    =editor.state.sceneName    lua state.x=42    =state.x");
            print("Up/Down  history    Tab  complete    Ctrl+L  clear    Esc  leave");
            return {};
        }
        if (text == "clear") {
            output_.clear();
            return {};
        }
        if (text == "history") {
            console_.showHistory();
            return {};
        }
        if (text == "reset") {
            state_ = {};
            print("Lua state cleared");
            return {};
        }
        if (verb == "echo") {
            print(arg);
            return {};
        }
        std::string code;
        if (text == "unparent")
            code = "editor:setParent(nil,0)";
        else if (verb == "scene" || verb == "select" || verb == "parent") {
            int number{};
            auto [end, error] = std::from_chars(arg.data(), arg.data() + arg.size(), number);
            if (error != std::errc{} || end != arg.data() + arg.size() || number < (verb == "scene" ? 1 : 0))
                return fail("Expected a numeric index");
            if (verb == "parent")
                code = "editor:setParent(nil," + std::to_string(number) + ")";
            else
                code = std::string("editor.state.") + (verb == "scene" ? "scene" : "selection") + "=" +
                       std::to_string(number);
        } else if (verb == "new")
            code = "editor:newObject(" + quoted(arg) + ")";
        else if (verb == "add" || verb == "remove" || verb == "open") {
            if (arg.empty())
                return fail("Expected a component type or project path");
            code = "editor:" + verb + (verb == "open" ? "" : "Component") + "(" + quoted(arg) + ")";
        } else if (text == "scenes" || text == "objects" || text == "components") {
            unsigned i = 0;
            if (text == "components") {
                for (const auto& item : frame.componentTypes())
                    print(item.type);
            } else if (text == "scenes") {
                for (const auto& item : frame.scenes())
                    print(std::to_string(++i) + "  " + item.name);
            } else {
                for (const auto& item : frame.objects())
                    print(std::to_string(++i) + "  " + item.name);
            }
            return {};
        } else if (text.starts_with('='))
            code = "print(" + text.substr(1) + ")";
        else if (verb == "lua")
            code = arg;
        else {
            constexpr std::string_view actions[]{"Play",  "Stop", "Pause", "Step",      "Build",
                                                 "Save",  "Undo", "Redo",  "Duplicate", "Delete",
                                                 "Focus", "Fit",  "Grid",  "Snap"};
            for (auto name : actions)
                if (asciiCaseEqual(name, text)) {
                    frame.requests.emplace_back("command", name);
                    return commit(frame);
                }
            code = text;
        }
        auto next = state_;
        if (auto status = EditorStyle::evaluate(code, frame, next); !status)
            return status;
        if (auto status = commit(frame); !status)
            return status;
        state_ = next;
        return {};
    }
};
}
