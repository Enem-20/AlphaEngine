#include "MaterialCatalog.hpp"

namespace Alpha::Engine::Render {

bool MaterialCatalog::read(std::string_view bytes, std::uint64_t revision) {
    if (revision == revision_) return false;
    decltype(rules_) next;
    while (!bytes.empty()) {
        const auto end = bytes.find('\n');
        const auto path = bytes.substr(0, end);
        if (!path.empty() && !path.contains('\0')) {
            auto old = rules_.find(path);
            if (old != rules_.end()) next.insert(rules_.extract(old));
            else next[std::string(path)].selection.source = path;
        }
        if (end == bytes.npos) break;
        bytes.remove_prefix(end + 1);
    }
    rules_.swap(next);
    revision_ = revision;
    return true;
}

void MaterialCatalog::refresh(const ResourceAccess& host) {
    if (!host.readResource) return;
    const auto epoch = host.revision();
    if (epoch && checked_ == epoch) return;
    checked_ = epoch;
    struct Request { MaterialCatalog& catalog; bool changed{}; } request{*this};
    auto receive = [](void* context, const char* bytes, std::size_t n, std::uint64_t version) noexcept {
        auto& r = *static_cast<Request*>(context);
        r.changed = r.catalog.read({bytes ? bytes : "", bytes ? n : 0}, version);
    };
    if (!host.readResource(host.context, "alpha.materials", receive, &request)) {
        if (revision_) {
            index_.clear();
            rules_.clear();
            revision_ = 0;
        }
        return;
    }
    for (auto& [path, rule] : rules_) {
        auto current = rule.selection.sourceRef().load(host.assets);
        if (!current) {
            checked_ = 0;
            if (rule.diagnostic != current.error()) {
                rule.diagnostic = current.error();
                auto text = path + ": " + rule.diagnostic;
                host.log(host.context, text.c_str());
            }
            continue;
        }
        rule.diagnostic.clear();
        if (rule.file.handle() == current->handle()) continue;
        rule.file = std::move(*current);
        request.changed = true;
    }
    if (!request.changed) return;
    index_.clear();
    for (const auto& [_, rule] : rules_) {
        if (rule.file && !rule.file->components.empty())
            index_.emplace(rule.file->components.front(), &rule);
    }
}

Result<const Material*> MaterialCatalog::match(ComponentReader reader) const {
    if (!reader.typeAt || !reader.find) return nullptr;
    const Material* selection = nullptr;
    const char* selectedType = nullptr;
    const Rule* best = nullptr;
    const Rule* other = nullptr;
    auto consider = [&](std::string_view key) {
        const auto [first, last] = index_.equal_range(key);
        for (auto it = first; it != last; ++it) {
            const Rule* rule = it->second;
            if (rule == best || rule == other) continue;
            const auto& names = rule->file->components;
            if (best && names.size() < best->file->components.size()) continue;
            if (!std::ranges::all_of(names, [&](const auto& name) {
                    return reader.find(reader.context, name.c_str()).instance != nullptr;
                })) continue;
            if (best && names.size() == best->file->components.size()) other = rule;
            else {
                best = rule;
                other = nullptr;
            }
        }
    };
    for (std::size_t i = 0; i < reader.count; ++i) {
        const char* alias{};
        const char* id = reader.typeAt(reader.context, i, &alias);
        if (id) {
            const auto view = reader.find(reader.context, id);
            if (view.instance && view.count && view.fields && view.fields->kind == FieldKind::Material) {
                if (selection) return fail(std::string("Ambiguous material classes ") + selectedType +
                    " and " + id + ". Set Material explicitly");
                FieldValue value{};
                if (!view.fields->read || !view.fields->read(view.instance, value) || !value.material ||
                    value.material->shader.empty() || value.material->shader.contains('\0') ||
                    value.material->texture.contains('\0'))
                    return fail(std::string("Invalid material class ") + id);
                selection = value.material;
                selectedType = id;
            }
        }
        if (selection || index_.empty()) continue;
        if (id) consider(id);
        if (alias && (!id || std::string_view(alias) != id)) consider(alias);
    }
    if (selection) return selection;
    if (other) return fail("Ambiguous materials " + best->selection.source + " and " +
                           other->selection.source + ". Set Material.source explicitly");
    return best ? &best->selection : nullptr;
}

}
