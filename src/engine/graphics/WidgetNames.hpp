#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Alpha::Engine::UI {

struct WidgetLink {
    unsigned id{};
    bool outgoing{};
    std::string type, field, screen, key, remoteType, remoteField;

    bool parse(unsigned local, const char* kind, bool send, std::string_view path) {
        const auto hash = path.find('#');
        const auto dot = path.rfind('.');
        if (!hash || hash == path.npos || dot == path.npos || dot <= hash + 1 || dot + 1 == path.size()) return false;
        const auto component = path.rfind('.', dot - 1);
        if (component == path.npos || component <= hash || component + 1 == dot || path.contains('\0')) return false;
        const auto split = path.substr(0, hash).find('=');
        id = local;
        type = kind;
        outgoing = send;
        remoteField = path.substr(dot + 1);
        field = split == path.npos ? std::string_view(remoteField) : path.substr(0, split);
        const auto start = split == path.npos ? 0 : split + 1;
        screen = path.substr(start, hash - start);
        key = path.substr(hash + 1, component - hash - 1);
        remoteType = path.substr(component + 1, dot - component - 1);
        return !screen.empty() && !field.empty() && field != "parent" && remoteField != "parent";
    }

    bool sync(auto& tree) const {
        auto* item = tree.linked(*this);
        if (!item) return true;
        if (item->id() == id && remoteField == field) return true;
        auto* other = tree.access(item->id());
        if (!other) return true;
        double value{};
        bool boolean{};
        const char* text{};
        std::size_t length{};
        auto transfer = [&](bool write, bool string) {
            const bool remote = outgoing == write;
            return (remote ? *other : tree).field(remote ? item->id() : id,
                (remote ? remoteType : type).c_str(), (remote ? remoteField : field).c_str(),
                value, write, string ? nullptr : &boolean, string ? &text : nullptr, string ? &length : nullptr);
        };
        if (transfer(false, false)) return transfer(true, false);
        return transfer(false, true) && transfer(true, true);
    }
};

class WidgetNames {
#if ALPHA_EDITOR && !ALPHA_PS1
    friend class LiveWidgets;
#endif
    struct Entry {
        std::string key;
        unsigned id;
    };
    std::vector<Entry> entries_;
    std::string screen_;

    auto lower(std::string_view key) {
        return std::lower_bound(entries_.begin(), entries_.end(), key,
            [](const Entry& entry, std::string_view value) { return entry.key < value; });
    }
public:
    std::vector<WidgetLink> links;
    Status (*sync)(void*, const WidgetNames&){};
    std::string_view screen() const { return screen_; }
    bool publish(std::string_view name) {
        if (name.empty() || name.contains('#') || name.contains('\0')) return false;
        if (!screen_.empty()) return screen_ == name;
        screen_ = name;
        return true;
    }
    bool bind(unsigned id, std::string_view key) {
        if (!id || key.empty() || key.contains('\0')) return false;
        auto it = lower(key);
        if (it != entries_.end() && it->key == key) return false;
        entries_.insert(it, {std::string(key), id});
        return true;
    }
    unsigned lookup(std::string_view key) {
        auto it = lower(key);
        return it != entries_.end() && it->key == key ? it->id : 0;
    }
    void prune(auto&& removed) {
        std::erase_if(entries_, [&](const Entry& entry) { return removed(entry.id); });
        std::erase_if(links, [&](const WidgetLink& link) { return removed(link.id); });
    }
};

}
