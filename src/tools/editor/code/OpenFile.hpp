#pragma once
#include "CodeDocument.hpp"
#include <Alpha/Engine/Authoring/DialogueGraphLocales.hpp>
#include <cstdint>
#include <memory>

namespace Editor {
using Alpha::Engine::Authoring::DialogueGraphLocales;
using Alpha::Engine::Authoring::DialogueProfile;

struct OpenFile {
    struct Identity {};
    CodeDocument doc;
    DialogueGraphLocales locales;
    std::shared_ptr<Identity> identity;
    auto pin() {
        if (!identity) identity = std::make_shared<Identity>();
        return identity;
    }
    Status load(const std::filesystem::path& file, bool discard = false) {
        auto revision = doc.history().head();
        auto result = doc.open(file, discard);
        if (result && revision != doc.history().head()) locales = {};
        return result;
    }
};
}
