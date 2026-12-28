#pragma once

#include "CodeDocument.hpp"

namespace Editor {
class CodeCall {
    struct Frame {
        std::size_t open;
        std::string help;
    };
    enum class Request { None, Immediate, Queued, Sent };
    Request request_{};
    std::vector<Frame> calls_;

    static bool code(const CodeDocument& d, std::size_t at) {
        return !d.lexicalColor(at);
    }
    static bool contains(const CodeDocument& d, std::size_t open) {
        if (open >= d.cursor || d.text[open] != '(') return false;
        auto arguments = std::string_view(d.text).substr(open + 1, d.cursor - open - 1);
        if (!arguments.contains(')') && !arguments.contains(';')) return true;
        unsigned depth = 1, braces{};
        for (auto i = open + 1; i < d.cursor;) {
            auto c = d.text[i];
            d.token(i, d.cursor);
            if (c == '(') ++depth;
            if (c == ')' && !--depth) return false;
            if (c == '{') ++braces;
            if (c == '}' && braces) --braces;
            if (c == ';' && !braces) return false;
        }
        return true;
    }
    static std::size_t opening(const CodeDocument& d) {
        std::vector<std::size_t> stack;
        // An explicit request can start on the second or later argument line.
        // Keep the scan local even if the file has no enclosing call.
        auto i = d.begin(d.cursor);
        while (i && d.cursor - i < 4096) {
            auto previous = d.begin(i - 1);
            if (d.cursor - previous > 4096) break;
            i = previous;
        }
        while (i < d.cursor) {
            if (d.text[i] == '(') stack.push_back(i);
            if (d.text[i] == ')' && !stack.empty()) stack.pop_back();
            if (d.text[i] == ';') stack.clear();
            d.token(i, d.cursor);
        }
        return stack.empty() ? std::string::npos : stack.back();
    }

  public:
    static bool needsServer(const CodeDocument& d) {
        if (!d.cursor || d.text[d.cursor - 1] != '(') return false;
        auto end = d.cursor - 1;
        while (end && std::isspace(static_cast<unsigned char>(d.text[end - 1]))) --end;
        auto name = end;
        while (name && CodeDocument::word(d.text[name - 1])) --name;
        if (name == end || std::isdigit(static_cast<unsigned char>(d.text[name]))) return false;
        while (name && std::isspace(static_cast<unsigned char>(d.text[name - 1]))) --name;
        auto prefix = std::string_view(d.text).substr(0, name);
        return (prefix.ends_with('.') || prefix.ends_with("->") || prefix.ends_with("::")) &&
               code(d, d.cursor - 1) && d.hint().empty();
    }
    void clear() {
        calls_.clear();
        request_ = Request::None;
    }
    bool update(const CodeDocument& d, bool invalidated) {
        const auto count = calls_.size();
        while (!calls_.empty() && !contains(d, calls_.back().open)) calls_.pop_back();
        if (calls_.size() != count) {
            request_ = !calls_.empty() && calls_.back().help.empty() ? Request::Queued : Request::None;
            return true;
        }
        if (invalidated && request_ == Request::Sent) request_ = Request::Queued;
        return false;
    }
    bool ask(const CodeDocument& d) {
        update(d, false);
        if (!d.cursor || !code(d, d.cursor - 1)) return false;
        if (d.text[d.cursor - 1] == '(' || calls_.empty()) {
            auto open = d.text[d.cursor - 1] == '(' ? d.cursor - 1 : opening(d);
            if (open == std::string::npos) return false;
            if (calls_.empty() || calls_.back().open != open) calls_.push_back({open, {}});
        }
        request_ = Request::Immediate;
        return true;
    }
    bool immediate() const { return request_ == Request::Immediate; }
    bool dispatch() {
        if (!immediate() && request_ != Request::Queued) return false;
        request_ = Request::Sent;
        return true;
    }
    void receive(std::string help) {
        if (request_ != Request::Sent) return;
        if (!help.empty()) calls_.back().help = std::move(help);
        request_ = Request::None;
    }
    std::string_view help() const {
        for (auto i = calls_.rbegin(); i != calls_.rend(); ++i)
            if (!i->help.empty()) return i->help;
        return {};
    }
};
}
