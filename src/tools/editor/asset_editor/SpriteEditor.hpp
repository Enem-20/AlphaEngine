#pragma once
#include <Alpha/Engine/Authoring/ModelImport.hpp>
#include <Alpha/Engine/Authoring/SpriteFiles.hpp>
#include <Alpha/Engine/MaterialDocument.hpp>
#include "Surface.hpp"
#include "UndoTree.hpp"
#include "Project.hpp"
#include "ProjectChanges.hpp"
#include "../vcs/OfflineEdits.hpp"
#include <charconv>
#include <optional>

namespace Editor {
using Alpha::Engine::Authoring::ModelImport;
class SpriteEditor {
    using Path = std::filesystem::path;
    struct State {
        SpriteFrames frames;
        SpriteSettings settings;
        unsigned selected{};
    };
    UndoTree<State, 64> history_;
    Authoring::SpriteFiles<SpriteClip> files_;
    struct Source {
        std::string key, material;
        std::optional<std::string> metadata;
    } source_;
    // The ordinary exporter also installs build mirrors. A local draft must touch neither
    // the project files nor the mirrors, so stage just the existing source pair.
    Result<std::string> saveDraft(const Path& assets, auto&& dirty, bool separate) {
        const auto& key = source_.key;
        if (grid || separate || key != "materials/sprites/" + name + ".mat")
            return fail("Check out the sprite before exporting new files");
        const Path file = assets / key, meta = assets / SpriteData::metadata(key);
        if (dirty(file) || dirty(meta)) return fail("Save the open sprite documents first");
        auto spec = clip();
        if (!spec.count) return fail("Invalid sprite clip");
        auto bytes = files_.encode(texture, width, height, spec.frames[0]);
        if (!bytes) return fail(bytes.error());
        std::vector<ProjectChange> changes{{file, source_.material, *bytes}};
        if (source_.metadata) {
            auto encoded = SpriteData::encode(spec);
            if (!encoded) return fail(encoded.error());
            changes.push_back({meta, *source_.metadata, std::move(*encoded)});
        } else {
            std::error_code ec;
            if (spec.count > 1 || spec.settings != SpriteSettings{} || std::filesystem::exists(meta, ec) || ec)
                return fail("Check out the sprite before creating its metadata");
        }
        // Give the ordinary exporter the new baseline too, for a checkout while the sprite stays open.
        auto material = Alpha::Engine::MaterialDocument::decode(std::as_bytes(std::span(*bytes)));
        auto next = files_;
        SpriteData preview{texture, width, height, {}, {}};
        if (!material || !next.restore(key, **material, *bytes, assets, preview, [&](const Path&) -> Result<std::string> {
                if (changes.size() < 2) return fail("Sprite metadata changed");
                return changes.back().after;
            })) return fail("Invalid sprite draft or modified sprite metadata");
        if (auto s = ProjectChanges::commit(assets.parent_path(), changes); !s) return fail(s.error());
        files_ = std::move(next);
        source_.material = std::move(*bytes);
        if (source_.metadata) source_.metadata = std::move(changes.back().after);
        history_.markSaved();
        return key;
    }
    SpriteCell draft_{};
    SpriteSettings guides_{};
    int drag_{}, startX_{}, startY_{};
    float elapsed_{};
    unsigned measured_{};
    int widest_{}, tallest_{};
    State &state() { return history_.current(); }
    SpriteCell fit(SpriteCell b) const {
        b.x = std::clamp(b.x, 0, width - 1);
        b.y = std::clamp(b.y, 0, height - 1);
        b.w = std::clamp(b.w, 1, width - b.x);
        b.h = std::clamp(b.h, 1, height - b.y);
        return b;
    }
    void change(State next, const char *label) {
        drag_ = 0;
        playing = false;
        if (next.frames != state().frames || next.settings != state().settings)
            history_.append(label, std::move(next));
    }
    Status change(SpriteCell b) {
        auto next = state();
        next.frames[next.selected] = fit(b);
        if (!next.settings.fits(fit(b))) return fail("Reduce 9-slice borders first");
        change(std::move(next), "Sprite region");
        return {};
    }
    Status configure(SpriteSettings s) {
        for (auto b : state().frames)
            if (!s.fits(b)) return fail("Borders must leave a centre pixel in every frame");
        auto next = state();
        next.settings = s;
        change(std::move(next), "Sprite settings");
        return {};
    }
    Status replace(Result<SpriteFrames> cells) {
        if (!cells) return fail(cells.error());
        for (auto b : *cells)
            if (!state().settings.fits(b)) return fail("Reduce 9-slice borders first");
        change({std::move(*cells), state().settings, 0}, "Slice frames");
        select(0);
        grid = false;
        return {};
    }

  public:
    enum Tab { Slice, Pivot, Borders, Animation };
    Tab tab{Slice};
    int width{1}, height{1}, threshold{1}, previewWidth{160}, previewHeight{80};
    std::string texture, name;
    bool editing{}, grid{}, playing{}, stretched{};
    void open(std::string path, int w, int h) {
        files_.clear();
        source_ = {};
        texture = std::move(path);
        name = ModelImport::clean(Path(texture).stem().string());
        width = w;
        height = h;
        history_.reset();
        state().frames.push_back({0, 0, w, h});
        tab = Slice;
        drag_ = 0;
        playing = stretched = grid = editing = false;
        threshold = 1;
    }
    void undo(bool redo) {
        drag_ = 0;
        playing = false;
        history_.visit(history_.target(redo), [](auto &, bool) {});
    }
    unsigned selected() { return state().selected; }
    unsigned count() { return unsigned(state().frames.size()); }
    SpriteCell region() { return drag_ == 1 ? draft_ : state().frames[selected()]; }
    SpriteSettings settings() { return drag_ >= 2 ? guides_ : state().settings; }
    SpriteClip clip() { return {texture.c_str(), width, height, settings(), state().frames.data(), count()}; }
    std::pair<int, int> extent() {
        if (measured_ != history_.head()) {
            widest_ = tallest_ = 0;
            for (auto cell : state().frames) {
                widest_ = std::max(widest_, cell.w);
                tallest_ = std::max(tallest_, cell.h);
            }
            measured_ = history_.head();
        }
        return {widest_, tallest_};
    }
    void select(unsigned n) {
        playing = false;
        drag_ = 0;
        state().selected = std::min(n, count() - 1);
    }
    void shortcut(Alpha::Engine::Key key) {
        if (key == Alpha::Engine::Key::Space && count() > 1) {
            tab = Animation;
            grid = false;
            play();
        }
        if (key == Alpha::Engine::Key::Left && selected()) select(selected() - 1);
        if (key == Alpha::Engine::Key::Right && selected() + 1 < count()) select(selected() + 1);
        if (key == Alpha::Engine::Key::Delete && tab == Animation) remove();
    }
    void play() {
        playing = !playing;
        if (playing) {
            if (!settings().loop && selected() + 1 == count()) select(0);
            elapsed_ = float(selected()) / settings().fps;
            playing = true;
        }
    }
    void advance(float dt) {
        if (!playing || !editing || dt <= 0) return;
        elapsed_ += dt;
        auto s = settings();
        float duration = float(count()) / s.fps;
        if (elapsed_ >= duration) {
            if (s.loop)
                elapsed_ = std::fmod(elapsed_, duration);
            else {
                select(count() - 1);
                return;
            }
        }
        state().selected = s.index(count(), elapsed_);
    }
    void insert() {
        if (count() >= SpriteData::limit) return;
        auto next = state();
        next.frames.insert(next.frames.begin() + selected() + 1, region());
        ++next.selected;
        change(std::move(next), "Duplicate frame");
    }
    void remove() {
        if (count() == 1) return;
        auto next = state();
        next.frames.erase(next.frames.begin() + selected());
        next.selected = std::min(selected(), count() - 2);
        change(std::move(next), "Delete frame");
    }
    void move(int delta) {
        int to = int(selected()) + delta;
        if (to < 0 || to >= int(count())) return;
        auto next = state();
        std::swap(next.frames[selected()], next.frames[to]);
        next.selected = unsigned(to);
        change(std::move(next), "Move frame");
        select(to);
    }
    void loop() {
        auto s = settings();
        s.loop = !s.loop;
        (void)configure(s);
    }
    void pivot(int x, int y) {
        auto s = settings();
        s.pivotX = x;
        s.pivotY = y;
        (void)configure(s);
    }
    void clearBorders() {
        auto s = settings();
        s.left = s.top = s.right = s.bottom = 0;
        (void)configure(s);
    }
    void reset() { (void)change({0, 0, width, height}); }
    Status sliceGrid() { return replace(SpriteSlicer::grid(width, height, region())); }
    Status sliceAlpha(const Texture &t) {
        if (int(t.width) != width || int(t.height) != height) return fail("Reopen the resized image");
        return replace(SpriteSlicer::alpha(t, threshold));
    }
    Status edit(std::string_view field, const std::string &value) {
        if (field == "Name") {
            if (value.empty() || value != ModelImport::clean(value))
                return fail("Use letters A-Z, numbers and underscores (up to 28)");
            name = value;
            return {};
        }
        auto s = settings();
        auto end = value.data() + value.size();
        if (field == "Pivot X" || field == "Pivot Y") {
            float v{};
            auto parsed = std::from_chars(value.data(), end, v);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !(v >= 0 && v <= 1))
                return fail("Pivot range is 0 to 1");
            (field == "Pivot X" ? s.pivotX : s.pivotY) = int(std::lround(v * 1000));
            return configure(s);
        }
        int n{};
        auto parsed = std::from_chars(value.data(), end, n);
        if (parsed.ec != std::errc{} || parsed.ptr != end || n < 0 || n > 65535)
            return fail("Expected 0 to 65535");
        if (field == "Alpha") {
            if (!n || n > 255) return fail("Alpha range is 1 to 255");
            threshold = n;
        } else if (field == "Preview W" || field == "Preview H") {
            if (!n || n > 4096) return fail("Preview range is 1 to 4096");
            (field == "Preview W" ? previewWidth : previewHeight) = n;
        } else if (field == "Frame") {
            if (!n || unsigned(n) > count()) return fail("Unknown frame");
            select(n - 1);
        } else if (field == "FPS") {
            if (!n || n > 120) return fail("FPS range is 1 to 120");
            s.fps = n;
            return configure(s);
        } else if (field == "Left" || field == "Right" || field == "Top" || field == "Bottom") {
            (field == "Left" ? s.left : field == "Right" ? s.right : field == "Top" ? s.top : s.bottom) = n;
            return configure(s);
        } else {
            auto b = region();
            if (field == "X")
                b.x = n;
            else if (field == "Y")
                b.y = n;
            else if (field == "Width")
                b.w = n;
            else if (field == "Height")
                b.h = n;
            else
                return fail("Unknown sprite field");
            return change(b);
        }
        return {};
    }
    Status draw(Surface &ui, Box frame, Box image);
    bool restore(const Path &key, const Material &paint, const std::string &bytes, const Path &assets = {}) {
        SpriteData data{texture, width, height, {}, {}};
        Source source{key.generic_string(), bytes, {}};
        if (!files_.restore(key, paint, bytes, assets, data, [&](const Path& path) {
                auto raw = Vcs::OfflineEdits::read(path);
                if (raw) source.metadata = *raw;
                return raw;
            })) return false;
        source_ = std::move(source);
        state() = {std::move(data.frames), data.settings, 0};
        if (count() > 1) tab = Animation;
        measured_ = 0;
        name = key.stem().string();
        editing = true;
        return true;
    }
    Result<std::string> save(const Path &assets, const Path &build, auto &&dirty, auto &&invalidate,
                             bool separate = false) {
        if (!source_.key.empty() &&
            (Vcs::OfflineEdits::draftMode(assets / source_.key) ||
             (source_.metadata && Vcs::OfflineEdits::draftMode(assets / SpriteData::metadata(source_.key)))))
            return saveDraft(assets, dirty, separate);
        SpriteFrames cells;
        if (grid) {
            auto result = SpriteSlicer::grid(width, height, region());
            if (!result) return fail(result.error());
            cells = std::move(*result);
        }
        if (separate) cells = state().frames;
        Vcs::OfflineEdits edits;
        auto result = files_.save(assets, build, dirty, invalidate, name, clip(), std::move(cells),
                                  [&](const Path& file, std::string_view before) { return edits.prepare(file, before); });
        if (result) {
            edits.commit();
            if (!grid && !separate) {
                const bool metadata = count() > 1 || settings() != SpriteSettings{} ||
                                      (source_.key == *result && source_.metadata);
                source_ = {*result, files_.encode(texture, width, height, state().frames.front()).value_or(""), {}};
                if (metadata) source_.metadata = SpriteData::encode(clip()).value_or("");
            }
            history_.markSaved();
        }
        return result;
    }
    static Status check(const Path &folder) {
        std::vector<std::uint8_t> pixels(16 * 8 * 4);
        Texture source{16, 8, pixels};
        if (SpriteSlicer::alpha(source, 1)) return fail("Transparent image produced frames");
        for (int y = 1; y < 6; ++y)
            for (int x = 1; x < 14; ++x)
                if (x < 6 || x > 8) pixels[(y * 16 + x) * 4 + 3] = 255;
        pixels[(2 * 16 + 6) * 4 + 3] = 1;
        SpriteEditor animation;
        animation.open("ui/check.png", 16, 8);
        animation.editing = true;
        if (!animation.edit("Alpha", "2") || !animation.sliceAlpha(source) || animation.count() != 2 ||
            animation.region() != SpriteCell{1, 1, 5, 5})
            return fail("Alpha bounds");
        if (!animation.edit("Pivot X", "0") || !animation.edit("Pivot Y", "1") ||
            animation.edit("Pivot X", "nan") || !animation.edit("FPS", "4") || animation.edit("FPS", "0"))
            return fail("Sprite settings");
        for (auto field : {"Left", "Top", "Right", "Bottom"})
            if (!animation.edit(field, "1")) return fail("9-slice margins");
        if (animation.edit("Top", "4")) return fail("Empty 9-slice centre");
        int pieces = 0;
        float area = 0;
        auto check = [&](float l, float t, float r, float b, SpriteCell uv) {
            if (l < 0 || b > 0 || uv.w < 1 || uv.h < 1) return false;
            if (!pieces && (r - l != 1 || b - t != 1 || uv != SpriteCell{1, 1, 1, 1})) return false;
            area += (r - l) * (b - t);
            ++pieces;
            return true;
        };
        if (!animation.clip().patches(0, 24, 10, check) || pieces != 9 || area != 240)
            return fail("9-slice layout");
        int small = 0;
        if (!animation.clip().patches(0, 1, 1,
                                      [&](float l, float t, float r, float b, SpriteCell) {
                                          ++small;
                                          return r > l && b > t;
                                      }) ||
            small != 4)
            return fail("9-slice overconstrained dimensions");
        animation.insert();
        animation.move(1);
        if (animation.count() != 3 || animation.selected() != 2) return fail("Insert frame");
        animation.remove();
        animation.undo(false);
        if (animation.count() != 3) return fail("Delete frame undo");
        animation.undo(true);
        animation.select(0);
        animation.play();
        animation.advance(.26f);
        if (animation.region().x != 9) return fail("Animation timing");
        animation.advance(.25f);
        if (animation.selected() != 0) return fail("Animation loop");
        animation.loop();
        animation.play();
        animation.advance(.7f);
        if (animation.playing || animation.selected() != 1) return fail("Animation end");
        auto keyframe = animation.save(
            folder / "assets", folder / "build", [](const auto &) { return false; },
            [](const auto &) -> Status { return {}; });
        if (!keyframe) return fail(keyframe.error());
        SpriteLibrary library;
        auto loaded = library.find(folder / "build", *keyframe);
        if (!loaded || !*loaded || (*loaded)->count != 2 || (*loaded)->settings != animation.settings() ||
            (*loaded)->frames[1] != animation.region())
            return fail("Animation metadata");
        GameFrame frame;
        frame.begin();
        if (!(*loaded)->draw(frame, 1, 20, 40, 24, 10, 1, 0, 0xffffff) || frame.frame().count != 9)
            return fail("9-slice render commands");
        auto &firstPatch = frame.frame().commands[0];
        if (firstPatch.points[0].x != 20 || firstPatch.points[0].y != 30 || !firstPatch.surface.material ||
            firstPatch.surface.material->offsetU != 9.f / 16 || firstPatch.surface.material->scaleV != 1.f / 8)
            return fail("Sprite pivot and UV");
        SpriteEditor editor;
        editor.open("ui/test.png", 32, 16);
        if (!editor.edit("Width", "8") || !editor.edit("Height", "8") || editor.edit("X", "-1"))
            return fail("Sprite dimensions");
        editor.undo(false);
        if (editor.region().h != 16) return fail("Sprite undo");
        editor.undo(true);
        if (editor.region().h != 8) return fail("Sprite redo");
        auto save = [&] {
            return editor.save(
                folder / "assets", folder / "build", [](const auto &) { return false; },
                [](const auto &) -> Status { return {}; });
        };
        editor.grid = true;
        auto first = save();
        if (!first || *first != "materials/sprites/test_0.mat") return fail("Sprite grid export");
        auto last = "materials/sprites/test_7.mat";
        auto expected = editor.files_.encode(editor.texture, editor.width, editor.height, {24, 8, 8, 8});
        if (!expected || readDocumentFile(folder / "assets" / last) != expected ||
            readDocumentFile(folder / "build" / last) != expected)
            return fail("Grid coordinates");
        SpriteEditor restored;
        restored.open("ui/test.png", 32, 16);
        Material paint;
        paint.texture = restored.texture;
        paint.offsetU = .75f;
        paint.offsetV = .5f;
        paint.scaleU = .25f;
        paint.scaleV = .5f;
        if (!restored.restore(last, paint, *expected) || restored.region().x != 24 || restored.name != "test_7" ||
            restored.restore(last, paint, *expected + " "))
            return fail("Restore sprite");
        if (!editor.edit("Width", "7") || save()) return fail("Invalid sprite grid accepted");
        editor.grid = false;
        auto key = save();
        if (!key || !editor.edit("X", "4")) return fail("Sprite replacement setup");
        if (!Vcs::OfflineEdits::active()) {
            namespace fs = std::filesystem;
            auto file = folder / "assets" / *key;
            auto before = readDocumentFile(file);
            std::error_code ec;
            const auto mode = fs::status(file, ec).permissions();
            if (ec || !before) return fail("Sprite permission setup");
            fs::permissions(file, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                            fs::perm_options::remove, ec);
            if (ec) return fail("Sprite read-only setup");
            auto denied = save();
            fs::permissions(file, mode, fs::perm_options::replace, ec);
            if (ec || denied || readDocumentFile(file) != before || readDocumentFile(folder / "build" / *key) != before)
                return fail("Read-only sprite changed a material or its build mirror");
        }
        if (!save()) return fail("Sprite replacement");
        if (!writeDocumentFile(folder / "assets" / *key, "external") || save() ||
            readDocumentFile(folder / "assets" / *key).value_or("") != "external")
            return fail("Sprite collision");
        return {};
    }
};
}

namespace Editor {
inline Status SpriteEditor::draw(Surface &ui, Box frame, Box image) {
    if (!editing) return {};
    auto px = [&](int v) { return image.x + int(std::lround(double(v) * image.w / width)); };
    auto py = [&](int v) { return image.y + int(std::lround(double(v) * image.h / height)); };
    auto line = [&](int l, int t, int r, int b, unsigned color) {
        int x = std::max(l, frame.x), y = std::max(t, frame.y);
        int w = std::min(r, frame.x + frame.w) - x, h = std::min(b, frame.y + frame.h) - y;
        if (w > 0 && h > 0) ui.fill({x, y, w, h}, color);
    };
    auto outline = [&](SpriteCell b, int size, unsigned color) {
        int l = px(b.x), t = py(b.y), r = px(b.x + b.w), d = py(b.y + b.h);
        line(l, t, r, t + size, color);
        line(l, d - size, r, d, color);
        line(l, t, l + size, d, color);
        line(r - size, t, r, d, color);
    };
    float fx = (ui.mouse.x - image.x) * width / image.w, fy = (ui.mouse.y - image.y) * height / image.h;
    int x = std::clamp(int(fx), 0, width - 1), y = std::clamp(int(fy), 0, height - 1);
    auto b = region();
    if (ui.click(frame) && ui.hover(image)) {
        startX_ = x;
        startY_ = y;
        guides_ = settings();
        if (tab == Pivot)
            drag_ = 2;
        else if (tab == Borders) {
            float distances[]{std::abs(ui.mouse.x - px(b.x + guides_.left)),
                              std::abs(ui.mouse.x - px(b.x + b.w - guides_.right)),
                              std::abs(ui.mouse.y - py(b.y + guides_.top)),
                              std::abs(ui.mouse.y - py(b.y + b.h - guides_.bottom))};
            drag_ = 3 + int(std::ranges::min_element(distances) - distances);
        } else
            drag_ = 1;
    }
    if (drag_ == 1) {
        draft_ = {std::min(startX_, x), std::min(startY_, y), std::abs(startX_ - x) + 1,
                  std::abs(startY_ - y) + 1};
        if (!ui.mouse.down) {
            drag_ = 0;
            if (x == startX_ && y == startY_ && count() > 1) {
                for (unsigned i = 0; i < count(); ++i) {
                    auto a = state().frames[i];
                    if (Box{a.x, a.y, a.w, a.h}.contains(x, y)) {
                        select(i);
                        break;
                    }
                }
            } else if (auto status = change(draft_); !status)
                return status;
        }
    } else if (drag_ >= 2) {
        int u = int(std::lround(fx)) - b.x, v = int(std::lround(fy)) - b.y;
        if (drag_ == 2) {
            guides_.pivotX = std::clamp(int(std::lround((fx - b.x) * 1000 / b.w)), 0, 1000);
            guides_.pivotY = std::clamp(int(std::lround((fy - b.y) * 1000 / b.h)), 0, 1000);
        }
        if (drag_ == 3) guides_.left = std::clamp(u, 0, b.w - guides_.right - 1);
        if (drag_ == 4) guides_.right = std::clamp(b.w - u, 0, b.w - guides_.left - 1);
        if (drag_ == 5) guides_.top = std::clamp(v, 0, b.h - guides_.bottom - 1);
        if (drag_ == 6) guides_.bottom = std::clamp(b.h - v, 0, b.h - guides_.top - 1);
        if (!ui.mouse.down) {
            drag_ = 0;
            return configure(guides_);
        }
    }
    b = region();
    if (grid && width / b.w + height / b.h < 512) {
        for (int i = b.w; i < width; i += b.w)
            line(px(i), image.y, px(i) + 1, image.y + image.h, 0x647887);
        for (int i = b.h; i < height; i += b.h)
            line(image.x, py(i), image.x + image.w, py(i) + 1, 0x647887);
    }
    if (tab == Slice && count() <= 128)
        for (auto a : state().frames)
            outline(a, 1, 0x718893);
    outline(b, 2, Palette::handle);
    auto s = settings();
    if (tab == Borders) {
        for (auto i : {px(b.x + s.left), px(b.x + b.w - s.right)})
            line(i - 1, py(b.y), i + 1, py(b.y + b.h), Palette::success);
        for (auto i : {py(b.y + s.top), py(b.y + b.h - s.bottom)})
            line(px(b.x), i - 1, px(b.x + b.w), i + 1, Palette::success);
    }
    if (tab == Pivot) {
        int cx = px(b.x) + int(std::lround((px(b.x + b.w) - px(b.x)) * s.pivotX * .001));
        int cy = py(b.y) + int(std::lround((py(b.y + b.h) - py(b.y)) * s.pivotY * .001));
        line(cx - 9, cy - 1, cx + 10, cy + 2, Palette::activeHandle);
        line(cx - 1, cy - 9, cx + 2, cy + 10, Palette::activeHandle);
    }
    return {};
}
}
