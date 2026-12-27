#pragma once

#include <Alpha/Engine/Authoring/JsonSource.hpp>
#include <Alpha/Engine/PanelStyleSheet.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <filesystem>
#include <functional>

namespace Editor {
class StyleAssets {
    using Path = std::filesystem::path;
    Path root_;
    std::function<Result<std::string>(const Path&)> read_;
    std::vector<std::string> paths_;
    Result<std::string> load(const Path& path) const {
        if (read_) return read_(path);
        return Alpha::Engine::readDocumentFile(path);
    }

  public:
    struct Resolved {
        std::string layout, sheet;
        const auto& text(const std::string& source) const { return layout.empty() ? source : layout; }
    };
    static bool accepts(const Path& file, const Path& assets) {
        auto relative = file.lexically_relative(assets / "ui/styles");
        return !relative.empty() && relative == relative.lexically_normal() && *relative.begin() != ".." &&
               file.filename().string().ends_with(".style.json");
    }
    void configure(const auto& documents) {
        read_ = [&documents](const Path& path) -> Result<std::string> {
            if (auto* draft = documents.draft(path)) return draft->text;
            return Alpha::Engine::readDocumentFile(path);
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
            paths_.push_back(i->path().lexically_relative(root_).generic_string());
        }
        std::ranges::sort(paths_);
    }
    const auto& paths() const { return paths_; }
    Status populate(auto& page) const {
        std::map<std::string, UI::WidgetStyle, std::less<>> colors;
        for (const auto& key : paths_) {
            auto path = root_ / key;
            auto raw = load(path);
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
    Result<Resolved> resolve(const std::string& source) const {
        if (!source.contains("$style")) return Resolved{};
        Alpha::Json::Value doc;
        auto root = Authoring::JsonSource::parse(source, doc);
        if (!root) return fail(root.error());
        const auto* style = doc.find("$style");
        const auto* key = style ? style->getIf<std::string>() : nullptr;
        if (!key) return Resolved{};
        if (!std::ranges::binary_search(paths_, *key)) return fail("Unknown UI style: " + *key);
        auto path = root_ / *key;
        auto raw = load(path);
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
