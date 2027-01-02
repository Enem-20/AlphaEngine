#pragma once

#include <Alpha/Json/Json.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <map>
#include <set>
#include <optional>
#include <vector>

namespace Editor::Vcs {
// A missing member is distinct from a JSON null. Identity comes from the
// scene format, never from a component's current position in the file.
class SceneMerge {
    using Value = Alpha::Json::Value;
    using Object = Alpha::Json::Object;
    using Array = Alpha::Json::Array;
    using Item = const Value*;
    using Text = std::string_view;
    using Optional = std::optional<Value>;
    struct Sequence {
        Object elements;
        Array order;
        bool index(Item v, Text key) {
            if (!v) return true;
            for (const auto& child : *v->getIf<Array>()) {
                auto* name = child.find(key);
                if (!name || (!name->getIf<std::string>() && !name->getIf<std::int64_t>())) return false;
                auto id = format(name);
                if (!elements.emplace(id, child).second) return false;
                order.emplace_back(id);
            }
            return true;
        }
    };
    static std::string format(Item v) {
        if (!v) return "<absent>";
        return Alpha::Json::Codec{}.serialize(*v).value_or("?");
    }
    static bool same(Item a, Item b) { return (!a || !b) ? a == b : *a == *b; }
    static Optional copy(Item a) { return a ? Optional{*a} : Optional{}; }
    static Text identity(Text member) {
        if (member == "objects") return "id";
        if (member == "components") return "type";
        if (member == "fields") return "name";
        return {};
    }
    Value left_, right_, base_;
    bool three_{}, collecting_{};
    std::size_t cursor_{};
    static Item field(const Object* o, const std::string& k) {
        if (!o) return nullptr;
        auto it = o->find(k);
        return it == o->end() ? nullptr : &it->second;
    }
    Object members(const std::string& path, const Object* a, const Object* b, const Object* base, bool keyed = false) {
        std::set<std::string> keys;
        for (auto* source : {a,b})
            for (const auto& [key, value] : *source) keys.insert(key);
        Object result;
        for (const auto& key : keys) {
            auto child = merge(path + (keyed ? "[" + key + "]" : "/" + key), keyed ? "" : key,
                               field(a,key), field(b,key), field(base,key));
            if (child) result.emplace(key, std::move(*child));
        }
        return result;
    }
    Optional merge(const std::string& path, Text key, Item a, Item b, Item base) {
        if (same(a,b)) return copy(a);
        if (three_ && same(a,base)) return copy(b);
        if (three_ && same(b,base)) return copy(a);
        if (a && b && a->getIf<Object>() && b->getIf<Object>() && (!three_ || (base && base->getIf<Object>())))
            return members(path,a->getIf<Object>(),b->getIf<Object>(),base ? base->getIf<Object>() : nullptr);
        const auto id = identity(key);
        if (a && b && !id.empty() && a->getIf<Array>() && b->getIf<Array>() &&
            (!three_ || (base && base->getIf<Array>()))) {
            Sequence l, r, old;
            if (l.index(a,id) && r.index(b,id) && old.index(base,id)) {
                auto result = members(path, &l.elements, &r.elements, &old.elements, true);
                const Value x = l.order, y = r.order, z = old.order;
                auto order = merge(path+"/@order", "", &x,&y,&z);
                Array list;
                auto append = [&](const Array& keys) {
                    for (const auto& item : keys) {
                        auto found = result.find(*item.getIf<std::string>());
                        if (found == result.end()) continue;
                        list.push_back(std::move(found->second));
                        result.erase(found);
                    }
                };
                append(*order->getIf<Array>());
                append(l.order);
                append(r.order);
                return list;
            }
        }
        if (collecting_) changes.push_back({path, format(a), format(b)});
        const auto choice = changes[cursor_++].choice;
        return copy(choice == Choice::Incoming ? b : a);
    }
public:
    enum class Choice { Pending, Local, Incoming };
    struct Change {
        std::string path, left, right;
        Choice choice{Choice::Pending};
    };
    std::vector<Change> changes;
    bool load(Text left, Text right, std::optional<Text> ancestor = {}) {
        auto parse = [](Text s, Value& dest) {
            if (s.size() > (8u << 20)) return false;
            auto result = Alpha::Json::Codec{}.parse(s);
            if (!result || !result->find("objects") || !result->find("objects")->getIf<Array>()) return false;
            dest = std::move(*result);
            return true;
        };
        changes.clear();
        if (!parse(left, left_) || !parse(right, right_) || (ancestor && !parse(*ancestor, base_))) return false;
        three_ = ancestor.has_value();
        cursor_ = 0;
        collecting_ = true;
        merge("", "", &left_, &right_, three_ ? &base_ : nullptr);
        collecting_ = false;
        return true;
    }
    bool ready() const {
        return std::ranges::none_of(changes, [](const auto& item){return item.choice == Choice::Pending;});
    }
    Alpha::Engine::Result<std::string> resolve() {
        using Alpha::Engine::fail;
        if (!ready()) return fail("Choose a revision for each change");
        cursor_ = 0;
        auto doc = merge("", "", &left_, &right_, three_ ? &base_ : nullptr);
        auto* objects = doc ? doc->find("objects") : nullptr;
        if (!objects || !objects->getIf<Array>()) return fail("Missing objects");
        std::map<std::int64_t,std::int64_t> parents;
        for (auto& object : *objects->getIf<Array>()) {
            auto id = object.find("id"), parent = object.find("parent");
            if (!id || !id->getIf<std::int64_t>() || *id->getIf<std::int64_t>() <= 0 ||
                (parent && !parent->getIf<std::int64_t>()) ||
                !parents.emplace(*id->getIf<std::int64_t>(), parent ? *parent->getIf<std::int64_t>() : 0).second)
                return fail("Invalid object identity or parent");
        }
        std::set<std::int64_t> visited;
        for (const auto& [id,parent] : parents) {
            std::set<std::int64_t> path;
            for (auto node = id; node && !visited.contains(node); node = parents.at(node)) {
                if (!parents.contains(node)) return fail("Merged scene would have a missing parent");
                if (!path.insert(node).second) return fail("Merged scene would have a parent cycle");
            }
            visited.merge(path);
        }
        auto json = Alpha::Json::Codec{}.serialize(*doc);
        if (!json) return fail(json.error());
        return std::move(*json);
    }
};
}
