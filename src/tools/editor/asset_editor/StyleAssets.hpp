#pragma once
#include "EditorProject.hpp"

#include <Alpha/Engine/Authoring/JsonSource.hpp>
#include <Alpha/Engine/PanelStyleSheet.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <filesystem>
#include <functional>

namespace Editor {
class StyleAssets {
    using Path = std::filesystem::path;
    template<class T> using Result = Alpha::Engine::Result<T>;
    Path root_;
    std::function<Result<std::string>(const Path&)> read_;
    std::vector<std::string> paths_;
    Path location(std::string_view key) const {
        return root_ / Path(std::u8string(key.begin(), key.end()));
    }
    Result<std::string> load(const Path& path) const {
        if (read_) return read_(path);
        return Editor::project.files().read(path);
    }

  public:
    struct Resolved {
        std::string layout, sheet;
        const auto& text(const std::string& source) const { return layout.empty() ? source : layout; }
    };
    static bool accepts(const Path& file, const Path& assets) {
        auto relative = file.lexically_relative(assets / "ui/styles");
        return !relative.empty() && relative == relative.lexically_normal() && *relative.begin() != ".." &&
               file.filename().generic_u8string().ends_with(u8".style.json");
    }
    void configure(const auto& documents) {
        read_ = [&documents](const Path& path) -> Result<std::string> {
            if (auto* draft = documents.draft(path)) return draft->text;
            return Editor::project.files().read(path);
        };
    }
    void scan(const Path& assets) {
        root_ = assets;
        paths_.clear();
        std::error_code ec;
        const Path folder = root_ / "ui/styles";
        if (std::filesystem::is_symlink(root_ / "ui", ec) || std::filesystem::is_symlink(folder, ec)) return;
        for (std::filesystem::recursive_directory_iterator i(folder, ec), end; !ec && i != end; i.increment(ec)) {
            if (i->is_symlink(ec) || !i->is_regular_file(ec) || !accepts(i->path(), root_)) continue;
            const auto bytes = i->path().lexically_relative(root_).generic_u8string();
            paths_.emplace_back(bytes.begin(), bytes.end());
        }
        std::ranges::sort(paths_);
    }
    const auto& paths() const { return paths_; }
    Alpha::Engine::Status populate(auto& page) const {
        using namespace Alpha::Engine;
        std::map<std::string, UI::WidgetStyle, std::less<>> colors;
        for (const auto& key : paths_) {
            auto raw = load(location(key));
            if (!raw) return fail(raw.error());
            auto doc = Alpha::Json::Codec{}.parse(*raw);
            UI::PanelStyleSheet sheet;
            if (!doc || !sheet.read(*doc)) continue;
            for (auto [id, palette] : sheet.palettes) {
                auto name = std::string(sheet.name) + "_" + std::string(id);
                palette.name = {};
                if (!colors.emplace(name, palette).second) return fail("Duplicate UI palette: " + name);
            }
        }
        page.setPalettes(std::move(colors));
        return {};
    }
    Result<Resolved> resolve(const std::string& source, std::string_view onlyStyle = {}) const {
        using namespace Alpha::Engine;
        if (!source.contains("$style")) return Resolved{};
        Alpha::Json::Value doc;
        auto root = Authoring::JsonSource::parse(source, doc);
        // A different, unfinished panel must not block a stylesheet refresh.
        if (!root && !onlyStyle.empty()) return Resolved{};
        if (!root) return fail(root.error());
        const auto* style = doc.find("$style");
        const auto* key = style ? style->getIf<std::string>() : nullptr;
        if (!key || (!onlyStyle.empty() && *key != onlyStyle)) return Resolved{};
        if (!std::ranges::binary_search(paths_, *key)) return fail("Unknown UI style: " + *key);
        auto raw = load(location(*key));
        if (!raw) return fail(raw.error());
        auto data = Alpha::Json::Codec{}.parse(*raw);
        UI::PanelStyleSheet sheet;
        if (!data || !sheet.read(*data)) return fail("Invalid UI style: " + *key);
        auto span = root->field("$style").range;
        Resolved result{source, std::move(*raw)};
        result.layout.replace(span.begin, span.end - span.begin, result.sheet);
        return result;
    }
};
}
