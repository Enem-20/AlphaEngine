#pragma once

#include "ComponentHistory.hpp"
#include "Creator.hpp"

namespace Editor {
struct ComponentFileChecks {
    static Status check(const std::filesystem::path& root) {
        namespace fs = std::filesystem;
        using Path = fs::path;
        Creator creator(root);
        creator.choose(Creator::Component);
        creator.name = "Charge";
        if (auto status = creator.save(); !status) return status;
        const auto header = creator.path(), source = creator.implementation();
        const auto next = header.parent_path() / "Energy.hpp";
        const auto other = header.parent_path() / "Energy.cpp";
        const auto system = root / "src/System.cpp";
        const auto script = root / "editor/ui.lua";
        const auto scene = root / "assets/scenes/Test.json";
        const auto origin = root / "assets/origins/Test.origin.json";
        const std::string code = "#include \"components/Charge.hpp\"\r\n"
            "auto& c = obj.getComponent<Components::Charge>();\r\n"
            "typedef Store<int, \"Charge\"> Values;\r\n"
            "bool match = c.type == (other.type == \"Charge\" ? \"Other\" : \"Charge\");\r\n"
            "auto unrelatedName = std::string{\"Charge\"};\r\n"
            "auto sibling = Components::ChargeRate{};\r\n"
            "auto unrelated = Other::Charge{};\r\n"
            "auto label = \"Charge\";\r\n";
        const std::string lua = "local label = 'Charge'\nlocal x = editor:component('Charge')\n";
        const std::string json = R"({"objects":[{"name":"Charge","components":[{"type":"Charge","fields":[]},{"type":"Other"}],"originOverrides":["removed:Charge","material:Charge","other","field:Charge:value","field:Charge:hp"]}]})";
        const std::string clean = R"({"objects":[{"name":"Charge","components":[{"type":"Other"}],"originOverrides":["other"]}]})";
        if (auto s = Creator::create(system, code); !s) return s;
        if (auto s = Creator::create(script, lua); !s) return s;
        if (auto s = Creator::create(scene, json); !s) return s;
        if (auto s = Creator::create(origin, json); !s) return s;
        if (auto s = Creator::create(other, "protected"); !s) return s;
        ComponentHistory changes;
        auto begin = [&](Path file = {}, Path target = {}, bool redo = false) {
            return changes.begin(root, file, target, redo, [](const auto&, auto) -> Status { return {}; });
        };
        auto original = [&] {
            return readDocumentFile(header) == creator.source() && fs::exists(source) && !fs::exists(next) &&
                   readDocumentFile(scene) == json && readDocumentFile(origin) == json &&
                   readDocumentFile(system) == code && readDocumentFile(script) == lua;
        };
        if (begin(header, next) || !original() || readDocumentFile(other) != "protected")
            return fail("Component name conflict modified project files");
        std::error_code ec;
        if (!fs::remove(other, ec)) return fail("Cannot release component test name");
        if (begin(source) || !original()) return fail("Deleted a component still used in code");
        if (auto s = begin(source, other); !s) return s;
        auto updated = readDocumentFile(system);
        auto implementation = readDocumentFile(other);
        if (!updated || !implementation || !updated->contains("components/Energy.hpp") ||
            !updated->contains("Components::Energy>") || !updated->contains("Store<int, \"Energy\">") ||
            !updated->contains("other.type == \"Energy\" ? \"Other\" : \"Energy\"") ||
            !updated->contains("std::string{\"Charge\"}") ||
            !updated->contains("Components::ChargeRate") || !updated->contains("Other::Charge") ||
            !updated->ends_with("label = \"Charge\";\r\n") || !implementation->contains("Energy::defaults") ||
            !implementation->starts_with("#include \"Energy.hpp\"") || fs::exists(source) || fs::exists(header) ||
            !fs::exists(next) || readDocumentFile(script) != "local label = 'Charge'\nlocal x = editor:component('Energy')\n")
            return fail("Component rename did not preserve code references");
        auto modified = readDocumentFile(scene);
        if (!modified || !modified->contains("\"type\":\"Energy\"") || !modified->contains("field:Energy:hp") ||
            !modified->contains("\"name\":\"Charge\"") || readDocumentFile(origin) != *modified)
            return fail("Component rename damaged scene or Origin overrides");
        if (auto s = changes.rollback(root); !s) return s;
        if (!original() || changes.undoable()) return fail("Rejected component build changed the project");
        if (auto s = begin(header, next); !s) return s;
        changes.accept();
        if (auto s = writeDocumentFile(other, "external change"); !s) return s;
        if (begin() || readDocumentFile(other) != "external change" || fs::exists(header))
            return fail("Component Undo overwrote an external edit");
        if (auto s = writeDocumentFile(other, *implementation); !s) return s;
        const auto extra = root / "src/Extra.cpp";
        if (auto s = Creator::create(extra, "Components::Energy c;"); !s) return s;
        if (begin() || fs::exists(header)) return fail("Component Undo missed a new reference");
        if (auto s = writeDocumentFile(extra, ""); !s) return s;
        if (auto s = begin(); !s) return s;
        changes.accept();
        if (!original() || !changes.redoable()) return fail("Component rename Undo failed");
        if (auto s = begin({}, {}, true); !s) return s;
        changes.accept();
        if (readDocumentFile(other) != *implementation) return fail("Component rename Redo failed");
        if (auto s = writeDocumentFile(system, "#include \"components/Energy.hpp\"\n"); !s) return s;
        if (begin(next)) return fail("Lua component reference did not block deletion");
        if (auto s = writeDocumentFile(script, ""); !s) return s;
        if (auto s = begin(other); !s) return s;
        changes.accept();
        if (fs::exists(next) || fs::exists(other) || readDocumentFile(scene) != clean ||
            readDocumentFile(origin) != clean || readDocumentFile(system) != "")
            return fail("Component removal left dangling references");
        if (auto s = begin(); !s) return s;
        changes.accept();
        if (!fs::exists(next) || readDocumentFile(other) != *implementation ||
            readDocumentFile(origin) != *modified || readDocumentFile(scene) != *modified)
            return fail("Component delete Undo failed");
        if (auto s = begin({}, {}, true); !s) return s;
        changes.accept();
        if (fs::exists(next) || fs::exists(other) || readDocumentFile(scene) != clean)
            return fail("Component delete Redo failed");
        return {};
    }
};
}
