#include "ImageDiff.hpp"
#include "DiffViewStyle.hpp"
#include <Alpha/Engine/Authoring/ImageDecode.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <vector>

namespace Editor::Vcs {
namespace {
using Image = Authoring::DecodedImage;
using Pixel = std::array<std::uint8_t, 4>;
enum class Mode { Split, Overlay, Wipe, Heat };

unsigned delta(const std::uint8_t* a, const std::uint8_t* b) {
    if (!a || !b) return a == b ? 0u : 255u;
    int n = 0;
    for (int k = 0; k < 4; ++k)
        n = std::max(n, std::abs(int(a[k]) - b[k]));
    return unsigned(n);
}

// A visible texel becoming transparent is a removal even inside the
// common extent. A hidden RGB edit still belongs to the modified category.
enum class Edit { Removed, Added, Modified };
Edit category(const std::uint8_t* a, const std::uint8_t* b) {
    if (!a || (b && !a[3] && b[3])) return Edit::Added;
    if (!b || (a[3] && !b[3])) return Edit::Removed;
    return Edit::Modified;
}

struct Comparison {
    Image before, after;
    ImageDiff::Stats stats;
    // Max pooling preserves single-pixel edits at reduced magnification. Only
    // the shared rectangle needs storage, even for two opposite aspect ratios.
    struct Level {
        unsigned w, h;
        std::vector<std::uint8_t> values;
    };
    std::vector<Level> heat;

    void compare() {
        const auto& a = before;
        const auto& b = after;
        unsigned w = std::min(a.width, b.width), h = std::min(a.height, b.height);
        stats.width = std::max(a.width, b.width);
        stats.height = std::max(a.height, b.height);
        stats.total = a.width * a.height + b.width * b.height - w * h;
        stats.removed = a.width * a.height - w * h;
        stats.added = b.width * b.height - w * h;
        stats.changed = stats.removed + stats.added;
        if (a.pixels == b.pixels) return;
        while (w && h) {
            const unsigned cols = (w + 1) / 2, rows = (h + 1) / 2;
            Level next{cols, rows, std::vector<std::uint8_t>(cols * rows)};
            for (unsigned y = 0; y < h; ++y) {
                for (unsigned x = 0; x < w; ++x) {
                    unsigned d;
                    if (heat.empty()) {
                        auto left = a.sample(x, y), right = b.sample(x, y);
                        d = delta(left, right);
                        auto kind = category(left, right);
                        stats.removed += kind == Edit::Removed;
                        stats.added += kind == Edit::Added;
                        stats.changed += d != 0;
                    } else
                        d = heat.back().values[y * w + x];
                    auto& entry = next.values[y / 2 * cols + x / 2];
                    entry = std::max(entry, std::uint8_t(d));
                }
            }
            heat.push_back(std::move(next));
            if (cols == 1 && rows == 1) break;
            w = cols;
            h = rows;
        }
    }
    unsigned difference(int x, int y, unsigned level) const {
        if (level && x >= 0 && y >= 0 && before.sample(x, y) && after.sample(x, y)) {
            const auto& map = heat[level - 1];
            return map.values[(unsigned(y) >> level) * map.w + (unsigned(x) >> level)];
        }
        return delta(before.sample(x, y), after.sample(x, y));
    }
};

struct Projection {
    Mode mode{};
    int width{}, height{}, originX{}, originY{}, mix{};
    float zoom{};
    unsigned backdrop{}, removed{}, added{}, modified{};
    bool marks{};
    bool operator==(const Projection&) const = default;
    int pane() const { return mode == Mode::Split ? width / 2 : width; }
    int localX(int x) const { return mode == Mode::Split && x >= pane() ? x - pane() : x; }
    int column(int x) const { return int(std::floor((localX(x) + .5f - originX) / zoom)); }
    int row(int y) const { return int(std::floor((y + .5f - originY) / zoom)); }
};

struct Navigator {
    Mode mode{};
    float panX{}, panY{}, zoom{};
    int mix{50};
    bool panning{}, sliding{}, marks{true};
    float lastX{}, lastY{};

    void center(float scale) {
        zoom = scale;
        panX = panY = 0;
    }

    Projection interact(Surface& ui, Box box, ImageDiff::Stats stats) {
        const int w = mode == Mode::Split ? box.w / 2 : box.w;
        const float fit = std::min({float(w - 12) / stats.width, float(box.h - 12) / stats.height, 64.f});
        const auto& mouse = ui.mouse;
        const auto& g = ui.gestures;
        const float x = mouse.x - box.x, y = mouse.y - box.y;
        if (ui.hover(box) && g.twice) center(0);
        if (const float wheel = ui.zoomSteps(box); wheel != 0) {
            const float prev = zoom ? zoom : fit;
            zoom = std::clamp(prev * std::exp2(wheel * .25f), std::min(fit, 1.f) / 4, 128.f);
            float px = g.wheelX - box.x, py = g.wheelY - box.y;
            if (mode == Mode::Split && px >= w) px -= w;
            panX += (px - w * .5f - panX) * (1 - zoom / prev);
            panY += (py - box.h * .5f - panY) * (1 - zoom / prev);
        }
        const bool other = g.pressed & (MiddleButton | RightButton);
        if (ui.hover(box) && (other || mouse.pressed)) {
            sliding = !other && mode == Mode::Wipe;
            panning = !sliding;
            lastX = x;
            lastY = y;
        }
        const float z = zoom ? zoom : fit;
        if (panning && (mouse.down || (g.held & (MiddleButton | RightButton)))) {
            if (x != lastX || y != lastY) zoom = z;
            panX += x - lastX;
            panY += y - lastY;
            lastX = x;
            lastY = y;
        } else
            panning = false;
        if (sliding && (mouse.down || mouse.pressed))
            mix = std::clamp(int(x * 100 / box.w + .5f), 0, 100);
        else
            sliding = false;
        ui.cursor(box, panning              ? CursorShape::Hand
                       : mode == Mode::Wipe ? CursorShape::ResizeHorizontal
                                            : CursorShape::Crosshair);
        const float limitX = (w + stats.width * z) * .5f - 8, limitY = (box.h + stats.height * z) * .5f - 8;
        panX = std::clamp(panX, -limitX, limitX);
        panY = std::clamp(panY, -limitY, limitY);
        return {mode,
                box.w,
                box.h,
                int(std::round((w - stats.width * z) * .5f + panX)),
                int(std::round((box.h - stats.height * z) * .5f + panY)),
                mix,
                z,
                ui.color(Palette::inset), ui.color(diff_style::ink(false)), ui.color(diff_style::ink(true)),
                ui.color(Palette::warning), marks};
    }
};

Pixel over(const std::uint8_t* p, std::uint8_t grey) {
    if (!p) return {grey, grey, grey, 255};
    Pixel result{0, 0, 0, 255};
    for (int i = 0; i < 3; ++i)
        result[i] = std::uint8_t((p[i] * p[3] + grey * (255 - p[3]) + 127) / 255);
    return result;
}

Pixel rgb(unsigned color) {
    return {std::uint8_t(color >> 16), std::uint8_t(color >> 8), std::uint8_t(color), 255};
}

Pixel shade(const Comparison& images, const Projection& p, int x, int y, unsigned level) {
    const int u = p.column(x), v = p.row(y);
    const auto* a = images.before.sample(u, v);
    const auto* b = images.after.sample(u, v);
    if (!a && !b) return rgb(p.backdrop);
    const auto checker = std::uint8_t(((p.localX(x) / 10 ^ y / 10) & 1) ? 145 : 186);
    switch (p.mode) {
    case Mode::Split: {
        bool after = x >= p.pane();
        auto own = after ? b : a;
        auto original = over(own, checker);
        if (!p.marks || !own || !images.difference(u, v, level)) return original;
        // At high zoom outline the texel without hiding its actual RGBA.
        // At overview scale use a tint, preserving isolated changes via max pooling.
        if (p.zoom >= 6) {
            float dx = p.localX(x) + .5f - p.originX - u * p.zoom, dy = y + .5f - p.originY - v * p.zoom;
            if (dx > 1 && dx < p.zoom - 1 && dy > 1 && dy < p.zoom - 1) return original;
        }
        const auto kind = category(a, b);
        if ((after && kind == Edit::Removed) || (!after && kind == Edit::Added)) return original;
        const auto accent = rgb(kind == Edit::Modified ? p.modified : after ? p.added : p.removed);
        for (int i = 0; i < 3; ++i) original[i] = std::uint8_t((original[i] + 2 * accent[i]) / 3);
        return original;
    }
    case Mode::Wipe:
        return over(x < p.width * p.mix / 100 ? a : b, checker);
    case Mode::Overlay: {
        auto first = over(a, checker), second = over(b, checker);
        for (int i = 0; i < 3; ++i)
            first[i] = std::uint8_t((first[i] * (100 - p.mix) + second[i] * p.mix + 50) / 100);
        return first;
    }
    case Mode::Heat: {
        const auto d = images.difference(u, v, level);
        const auto kind = category(a, b);
        if (kind == Edit::Added) return rgb(p.added);
        if (kind == Edit::Removed) return rgb(p.removed);
        if (d) return rgb(diff_style::mix(p.backdrop, p.modified, 132 + 124 * d / 255));
        const auto color = over(a, checker);
        const auto grey = (color[0] + 2 * color[1] + color[2]) / 4;
        return rgb(diff_style::mix(p.backdrop, grey * 0x010101u, 44));
    }
    }
    return {};
}

class Canvas {
    struct Buffer {
        unsigned width, height, revision;
        std::vector<Pixel> pixels;
    };
    Projection saved_{};
    std::shared_ptr<Buffer> buffer_;

  public:
    void update(const Comparison& images, Projection p) {
        if (buffer_ && saved_ == p) return;
        saved_ = p;
        if (!buffer_ || buffer_.use_count() > 1) buffer_ = std::make_shared<Buffer>();
        auto& out = *buffer_;
        static std::atomic_uint revision{1};
        out.revision = revision.fetch_add(1, std::memory_order_relaxed);
        const float scale = std::min(1.f, 2560.f / std::max(p.width, p.height));
        out.width = std::max(1, int(p.width * scale));
        out.height = std::max(1, int(p.height * scale));
        out.pixels.resize(out.width * out.height);
        unsigned level = 0;
        while (level < images.heat.size() && (1u << level) * p.zoom * scale < 1)
            ++level;
        for (unsigned y = 0; y < out.height; ++y) {
            int sourceY = int((y + .5f) * p.height / out.height);
            for (unsigned x = 0; x < out.width; ++x)
                out.pixels[y * out.width + x] = shade(images, p, int((x + .5f) * p.width / out.width), sourceY, level);
        }
    }
    bool show(GameFrame& frame, Box box) const {
        const auto& image = *buffer_;
        auto page = frame.bind({nullptr, image.width, image.height, image.revision,
                                reinterpret_cast<const std::uint8_t*>(image.pixels.data())});
        if (!page) return false;
        frame.retain(buffer_);
        return frame.submitScreenQuad(
            {short(box.x), short(box.y)}, {short(box.x + box.w), short(box.y + box.h)}, 0xffffff,
            {0, 0, static_cast<unsigned short>(image.width), static_cast<unsigned short>(image.height)},
            {.page = *page});
    }
};

std::string resolution(const Image& image) {
    if (!image.pixels) return "Absent";
    return std::to_string(image.width) + " x " + std::to_string(image.height);
}

std::string rgba(const std::uint8_t* p) {
    if (!p) return "absent";
    char s[12];
    std::snprintf(s, sizeof s, "#%02X%02X%02X%02X", unsigned(p[0]), unsigned(p[1]), unsigned(p[2]), unsigned(p[3]));
    return s;
}
} // namespace

struct ImageDiff::View {
    Comparison images;
    Navigator nav;
    Canvas canvas;
    bool mixing{};

    void controls(Surface& ui, Box b) {
        ui.fill(b, Palette::panel);
        int x = b.x + 4;
        auto mode = [&](Mode m, int w, std::string_view text) {
            if (ui.button({x, b.y + 4, w, 23}, text, nav.mode == m)) nav.mode = m;
            x += w + 3;
        };
        mode(Mode::Split, 47, "Split");
        mode(Mode::Overlay, 65, "Overlay");
        mode(Mode::Wipe, 46, "Wipe");
        mode(Mode::Heat, 70, "Heatmap");
        if (nav.mode == Mode::Split && b.w >= 407) {
            if (ui.button({x, b.y + 4, 62, 23}, "Marks", nav.marks)) nav.marks = !nav.marks;
            x += 65;
        }
        const int end = b.x + b.w;
        if (b.w >= 346 && ui.button({end - 89, b.y + 4, 40, 23}, "1:1")) nav.center(1);
        if (ui.button({end - 45, b.y + 4, 41, 23}, "Fit")) nav.center(0);
        if (b.h > 31) ui.fill({b.x, b.y + 31, b.w, b.h - 31}, Palette::section);
        if (nav.mode == Mode::Overlay || nav.mode == Mode::Wipe) {
            const bool wrap = b.h > 31;
            const int sx = wrap ? b.x + 6 : x + 10, sy = wrap ? b.y + 31 : b.y + 4;
            Box slider{sx, sy, std::min(180, end - sx - (wrap ? 58 : 150)), 23};
            if (ui.click(slider)) mixing = true;
            if (mixing && (ui.mouse.down || ui.mouse.pressed))
                nav.mix = std::clamp(int((ui.mouse.x - sx) * 100 / slider.w + .5f), 0, 100);
            else
                mixing = false;
            ui.cursor(slider, CursorShape::ResizeHorizontal);
            ui.fill({sx, sy + 10, slider.w, 3}, Palette::divider);
            const int amount = nav.mix * slider.w / 100;
            ui.fill({sx, sy + 10, amount, 3}, Palette::focus);
            ui.fill({sx + amount - 3, sy + 4, 6, 15}, Palette::heading);
            ui.text({sx + slider.w + 9, sy, 47, 23}, std::to_string(nav.mix) + "%", Palette::secondary);
        } else if (b.h > 31 || b.w >= 535) {
            auto sx = b.h > 31 ? b.x + 7 : x + 10;
            auto sy = b.h > 31 ? b.y + 31 : b.y + 4;
            auto space = end - sx - (b.h > 31 ? 8 : 97);
            ui.fill({sx,sy + 7,9,9},Palette::warning);
            ui.text({sx + 15,sy,space - 15,23}, std::to_string(images.stats.modified()) +
                (space >= 390 ? " modified    Wheel to zoom    Drag to pan" : " modified"), Palette::warning);
        }
    }

    void annotate(Surface& ui, Box area, const Projection& p) const {
        auto stats = images.stats;
        int y = area.y - 27;
        ui.fill({area.x, y, area.w, 27}, Palette::section);
        const int mid = area.x + area.w / 2;
        auto caption = [&](int x, bool after, unsigned count, const Image& image) {
            std::string label = after ? "B    + Added    " : "A    - Removed    ";
            label += std::to_string(count);
            if (area.w >= 570) label += "     " + resolution(image);
            diff_style::heading(ui, {x, y, area.w / 2 - 1, 27}, after, label);
        };
        caption(area.x, false, stats.removed, images.before);
        caption(mid, true, stats.added, images.after);
        if (p.mode == Mode::Split || p.mode == Mode::Wipe) {
            int line = p.mode == Mode::Split ? mid : area.x + area.w * p.mix / 100;
            ui.fill({std::clamp(line, area.x, area.x + area.w - 2), area.y, 2, area.h}, Palette::focus);
        }
        const int bottom = area.y + area.h;
        const bool wrap = area.w < 730;
        ui.fill({area.x, bottom, area.w, wrap ? 49 : 26}, Palette::panel);
        char info[100];
        std::snprintf(info, sizeof info, "%u / %u changed   %.2f%%    %.1f%% zoom", stats.changed, stats.total,
                      100. * stats.changed / stats.total, 100. * p.zoom);
        ui.text({area.x + 7, bottom, area.w - 14, 25}, info, Palette::heading);
        std::string hint = p.mode == Mode::Heat   ? "Tinted = modified RGBA    Grey = unchanged"
                           : p.mode == Mode::Wipe ? "Drag to wipe    MMB to pan"
                                                  : "Hover to inspect RGBA";
        if (ui.hover(area)) {
            int x = int(ui.mouse.x) - area.x, y = int(ui.mouse.y) - area.y;
            int u = p.column(x), v = p.row(y);
            auto a = images.before.sample(u, v), b = images.after.sample(u, v);
            if (a || b) {
                hint = std::to_string(u) + ", " + std::to_string(v) + "    " + rgba(a) + " to " + rgba(b) + "    d " +
                       std::to_string(delta(a, b));
                if (p.mode == Mode::Split)
                    ui.outline({area.x + std::clamp(p.localX(x) + (x < p.pane() ? p.pane() : 0) - 4, 0, area.w - 9),
                                area.y + std::clamp(y - 4, 0, area.h - 9), 9, 9},
                               Palette::focus);
            }
        }
        const int offset = wrap ? 7 : area.w / 2;
        ui.text({area.x + offset, bottom + (wrap ? 23 : 0), area.w - offset - 4, 25}, hint, Palette::secondary);
    }
};

ImageDiff::ImageDiff() = default;
ImageDiff::~ImageDiff() = default;
ImageDiff::ImageDiff(ImageDiff&&) noexcept = default;
ImageDiff& ImageDiff::operator=(ImageDiff&&) noexcept = default;

bool ImageDiff::supports(const std::filesystem::path& file) {
    auto ext = file.extension().u8string();
    for (auto& c : ext)
        if (c >= u8'A' && c <= u8'Z') c += u8'a' - u8'A';
    return ext == u8".png" || ext == u8".bmp" || ext == u8".jpg" || ext == u8".jpeg";
}

Status ImageDiff::load(const std::filesystem::path& file, std::string_view a, std::string_view b) {
    if (!supports(file)) return fail("Unsupported image comparison format");
    if (a.empty() && b.empty()) return fail("Both image revisions are empty");
    auto next = std::make_unique<View>();
    auto loadSide = [](std::string_view bytes, Image& out) -> Status {
        if (bytes.empty()) return {};
        auto decoded = Authoring::decodeImage(bytes);
        if (!decoded) return fail(decoded.error());
        out = std::move(*decoded);
        return {};
    };
    if (auto s = loadSide(a, next->images.before); !s) return fail("Before: " + s.error());
    if (a == b)
        next->images.after = next->images.before;
    else if (auto s = loadSide(b, next->images.after); !s)
        return fail("After: " + s.error());
    next->images.compare();
    view_ = std::move(next);
    return {};
}

ImageDiff::Stats ImageDiff::stats() const {
    return view_ ? view_->images.stats : Stats{};
}

void ImageDiff::draw(Surface& ui, GameFrame& frame, Box box) {
    if (!view_ || box.w < 300 || box.h < 180) {
        ui.text(box, view_ ? "Enlarge the comparison" : "No image loaded", Palette::secondary, true);
        return;
    }
    int bar = box.w < 535 ? 56 : 31;
    view_->controls(ui, {box.x, box.y, box.w, bar});
    Box area{box.x, box.y + bar + 27, box.w, box.h - bar - 27 - (box.w < 730 ? 49 : 26)};
    auto p = view_->nav.interact(ui, area, view_->images.stats);
    view_->canvas.update(view_->images, p);
    if (!view_->canvas.show(frame, ui.absolute(area)))
        ui.text(area, "Image comparison texture unavailable", Palette::error, true);
    view_->annotate(ui, area, p);
}
} // namespace Editor::Vcs
