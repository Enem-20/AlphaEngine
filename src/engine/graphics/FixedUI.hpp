#pragma once

#include <Alpha/Engine/FixedScene.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/UI.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#if !ALPHA_PS1
#include <algorithm>
#endif
#include <limits>

namespace Alpha::Engine::UI {

template<unsigned Capacity>
using FixedPage = FixedScene<Capacity, Canvas, RectTransform, FixedImage, FixedText, Button, ProgressBar, Slider>;

struct Brush {
    char material[160]{};
};

struct Navigation {
    bool up{}, down{}, left{}, right{}, activate{}, held{};
};

struct Pixels {
    int x{}, y{}, width{}, height{};

    Pixels intersect(Pixels b) const {
        const int x0 = x > b.x ? x : b.x, y0 = y > b.y ? y : b.y;
        const int x1 = x + width < b.x + b.width ? x + width : b.x + b.width;
        const int y1 = y + height < b.y + b.height ? y + height : b.y + b.height;
        return {x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0};
    }
    bool empty() const { return width <= 0 || height <= 0; }
};

namespace fixed {

inline unsigned glyph(unsigned c) {
    static constexpr unsigned short letters[]{
        0b010'101'111'101'101, 0b110'101'110'101'110, 0b011'100'100'100'011,
        0b110'101'101'101'110, 0b111'100'110'100'111, 0b111'100'110'100'100,
        0b011'100'101'101'011, 0b101'101'111'101'101, 0b111'010'010'010'111,
        0b001'001'001'101'010, 0b101'101'110'101'101, 0b100'100'100'100'111,
        0b101'111'111'101'101, 0b101'111'111'111'101, 0b010'101'101'101'010,
        0b110'101'110'100'100, 0b010'101'101'111'011, 0b110'101'110'101'101,
        0b011'100'010'001'110, 0b111'010'010'010'010, 0b101'101'101'101'111,
        0b101'101'101'101'010, 0b101'101'111'111'101, 0b101'101'010'101'101,
        0b101'101'010'010'010, 0b111'001'010'100'111
    };
    static constexpr unsigned short digits[]{
        0b111'101'101'101'111, 0b010'110'010'010'111, 0b110'001'010'100'111,
        0b110'001'010'001'110, 0b101'101'111'001'001, 0b111'100'110'001'110,
        0b011'100'111'101'111, 0b111'001'010'010'010, 0b111'101'111'101'111,
        0b111'101'111'001'110
    };
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    if (c >= '0' && c <= '9') return digits[c - '0'];
    static constexpr unsigned short cyrillic[]{
        0b010'101'111'101'101, 0b111'100'111'101'111, 0b110'101'110'101'110,
        0b111'100'100'100'100, 0b011'011'101'111'101, 0b111'100'110'100'111,
        0b101'111'010'111'101, 0b110'001'010'001'110, 0b101'101'111'111'101,
        0b010'101'111'111'101, 0b101'101'110'101'101, 0b011'101'101'101'101,
        0b101'111'111'101'101, 0b101'101'111'101'101, 0b010'101'101'101'010,
        0b111'101'101'101'101, 0b110'101'110'100'100, 0b011'100'100'100'011,
        0b111'010'010'010'010, 0b101'101'011'001'110, 0b010'111'111'111'010,
        0b101'101'010'101'101, 0b101'101'101'111'001, 0b101'101'111'001'001,
        0b101'101'111'111'111, 0b101'101'111'111'001, 0b110'010'011'011'011,
        0b101'101'111'111'111, 0b100'100'110'101'110, 0b110'001'011'001'110,
        0b101'111'111'111'101, 0b011'101'011'101'101
    };
    if (c == 0x401 || c == 0x451) return 0b101'111'100'110'111;
    if (c >= 0x410 && c < 0x450) return cyrillic[(c - 0x410) % 32];
    switch (c) {
        case ' ': return 0;
        case '!': return 0b010'010'010'000'010;
        case '.': return 0b000'000'000'000'010;
        case ':': return 0b000'010'000'010'000;
        case '+': return 0b000'010'111'010'000;
        case '-': return 0b000'000'111'000'000;
        case '/': return 0b001'001'010'100'100;
        case '%': return 0b101'001'010'100'101;
        default:  return 0b110'001'010'000'010;
    }
}

inline unsigned codePoint(const char* text, int& pos, int end) {
    const auto lead = static_cast<unsigned char>(text[pos++]);
    if (lead < 128) return lead;
    if (lead < 0xc2 || lead > 0xf4) return '?';
    const int count = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
    unsigned value = lead & (0x3f >> count);
    for (int i = 0; i < count; ++i) {
        if (pos == end || (text[pos] & 0xc0) != 0x80) return '?';
        value = value * 64 + (text[pos++] & 0x3f);
    }
    return value;
}

struct CaptionLine {
    int end, next, columns;
};

inline CaptionLine captionLine(const char* text, int start, int length, int limit) {
    int end = start, columns = 0;
    CaptionLine word{start, start, 0};
    while (end < length && text[end] != '\n') {
        if (limit && text[end] == ' ' && columns) {
            if (text[end - 1] != ' ') word = {end, end, columns};
            if (word.columns) word.next = end + 1;
        }
        if (columns == limit && limit) {
            if (!word.columns) return {end, end, columns};
            while (word.next < length && text[word.next] == ' ') ++word.next;
            if (word.next < length && text[word.next] == '\n') ++word.next;
            return word;
        }
        codePoint(text, end, length);
        ++columns;
    }
    return {end, end + (end < length), columns};
}

template<class Caption, class Paint>
bool caption(const Caption& label, Pixels area, int unit, Paint& paint) {
    const auto* text = [&] {
        if constexpr (requires { label.text.c_str(); }) return label.text.c_str();
        else return label.text;
    }();
    const int capacity = [&] {
        if constexpr (requires { label.text.size(); }) return int(label.text.size());
        else return int(sizeof(label.text));
    }();
    int length = 0, lines = 1;
    while (length < capacity && text[length]) {
        if (text[length] == '\n') ++lines;
        ++length;
    }
    const int fit = (area.width / unit + 1) / 4;
    const int limit = label.wrapText ? (fit > 0 ? fit : 1) : 0;
    if (limit) {
        lines = 1;
        for (int start = 0; start < length;) {
            const auto line = captionLine(text, start, length, limit);
            if (line.next < length || text[line.next - 1] == '\n') ++lines;
            start = line.next;
        }
    }
    int top = area.y + (area.height - (6 * lines - 1) * unit) / 2;
    const char alignment = label.align[0];
    for (int start = 0; start < length; top += 6 * unit) {
        const auto [end, next, columns] = captionLine(text, start, length, limit);
        const int spare = area.width - (4 * columns - 1) * unit;
        int left = area.x + (alignment == 'l' ? 0 : alignment == 'r' ? spare : spare / 2);
        for (int i = start; i < end; left += 4 * unit) {
            unsigned bits = glyph(codePoint(text, i, end));
            for (int y = 0; y < 5 && bits; ++y, bits <<= 3) {
                for (int x = 0; x < 3; ++x) {
                    const unsigned bit = 0x4000u >> x;
                    if (!(bits & bit)) continue;
                    int w = 1, h = 1;
                    unsigned row = bit;
                    while (x + w < 3 && (bits & (bit >> w))) row |= bit >> w++;
                    while (y + h < 5 && (bits & (row >> (3 * h))) == (row >> (3 * h))) ++h;
                    for (int j = 0; j < h; ++j) bits &= ~(row >> (3 * j));
                    if (!paint(Pixels{left + x * unit, top + y * unit, w * unit, h * unit}.intersect(area),
                               label.color)) return false;
                }
            }
        }
        start = next;
    }
    return true;
}

}

template<unsigned Capacity, class Picture = FixedImage, class Caption = FixedText>
class FixedUI {
    struct Box {
        Pixels area, clip;
        float scale;
        int canvasOrder;
        long long order;
        unsigned depth;
    };
    struct Node {
        std::uint32_t id;
        const Canvas* canvas;
        const RectTransform* rect;
        const Picture* image;
        const Caption* text;
        Button* button;
        const ProgressBar* bar;
        Slider* slider;
        const Brush* brush;
        Box box{};
        enum { New, Visiting, Done } state = New;
    };
    detail::GameBuffer<Node, Capacity> nodes_;
    detail::GameBuffer<unsigned, Capacity> order_, stack_;
    unsigned count_{}, visible_{};
    std::uint32_t focus_{};
    WindowId window_;

    template<class T, class Scene>
    static T* get(auto& object) {
        if constexpr (Scene::template hasComponentType<T>) return object.template getComponent<T>();
        else return nullptr;
    }

    static bool before(const Node& a, const Node& b) {
        if (a.box.canvasOrder != b.box.canvasOrder) return a.box.canvasOrder < b.box.canvasOrder;
        if (a.box.order != b.box.order) return a.box.order < b.box.order;
        if (a.box.depth != b.box.depth) return a.box.depth < b.box.depth;
        return a.id < b.id;
    }

    Status layout(unsigned index, Pixels screen) {
        unsigned depth = 0;
        Box parent{};
        while (index < count_) {
            auto& n = nodes_[index];
            if (n.state == Node::Visiting) return fail("UI: cyclic rectangle hierarchy");
            if (n.state == Node::Done) {
                parent = n.box;
                if (n.rect && n.rect->clipChildren) parent.clip = parent.clip.intersect(parent.area);
                break;
            }
            n.state = Node::Visiting;
            stack_[depth++] = index;
            if (n.canvas || !n.rect->parent) {
                const auto& c = n.canvas ? *n.canvas : Canvas{};
                if (!c.visible || (c.window && c.window != window_)) break;
                float scale = 1;
                if (c.referenceWidth > 0 && c.referenceHeight > 0) {
                    const float sx = screen.width / c.referenceWidth, sy = screen.height / c.referenceHeight;
                    scale = sx < sy ? sx : sy;
                }
                parent = {screen, screen, scale, c.order, 0, 0};
                break;
            }
#if !ALPHA_PS1
            if constexpr (!Capacity) {
                const auto* begin = nodes_.data();
                const auto* found = std::lower_bound(begin, begin + count_, n.rect->parent,
                    [](const Node& node, auto id) { return node.id < id; });
                index = found != begin + count_ && found->id == n.rect->parent ? unsigned(found - begin) : count_;
                continue;
            }
#endif
            index = 0;
            while (index < count_ && nodes_[index].id != n.rect->parent) ++index;
        }
        while (depth) {
            const auto i = stack_[--depth];
            auto& n = nodes_[i];
            n.state = Node::Done;
            if (!parent.clip.empty() && n.rect) {
                const auto& r = *n.rect;
                const auto& a = parent.area;
                const float w = r.width * parent.scale + a.width * r.relativeWidth;
                const float h = r.height * parent.scale + a.height * r.relativeHeight;
                const float x = a.x + r.anchorX * a.width + r.x * parent.scale - w * r.pivotX;
                const float y = a.y + r.anchorY * a.height + r.y * parent.scale - h * r.pivotY;
                auto valid = [](float v) { return v >= -16777216 && v <= 16777216; };
                if (!valid(x) || !valid(y) || !valid(w) || !valid(h)) return fail("UI: invalid rectangle");
                parent.area = {int(x), int(y), int(w), int(h)};
                if (!r.visible) parent.clip = {};
                parent.order += r.order;
                ++parent.depth;
            }
            n.box = parent;
            const auto part = parent.clip.intersect(parent.area);
            if (!part.empty()) {
                if (n.bar && !finite(n.bar->value)) return fail("UI: invalid progress");
                unsigned at = visible_++;
                while (Capacity && at && before(n, nodes_[order_[at - 1]])) {
                    order_[at] = order_[at - 1];
                    --at;
                }
                order_[at] = i;
            }
            if (n.rect && n.rect->clipChildren) parent.clip = part;
        }
        return {};
    }

    static float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

    static bool finite(float v) {
        constexpr float limit = std::numeric_limits<float>::max();
        return v >= -limit && v <= limit;
    }

    Status interact(Navigation keys) {
        unsigned controls = 0, selected = count_;
        for (unsigned i = 0; i < visible_; ++i) {
            auto& n = nodes_[order_[i]];
            if (n.button && n.slider) return fail("UI: cannot combine button and slider");
            if (n.slider && (!finite(n.slider->value) ||
                !finite(n.slider->step) || n.slider->step < 0)) return fail("UI: invalid slider");
            if ((n.button && n.button->interactable) || (n.slider && n.slider->interactable)) {
                if (focus_ == n.id) selected = controls;
                stack_[controls++] = order_[i];
            }
        }
        if (!controls) { focus_ = 0; return {}; }
        if (selected == count_) selected = keys.up ? controls - 1 : 0;
        else if (keys.up != keys.down) {
            if (keys.up) selected = selected ? selected - 1 : controls - 1;
            else selected = selected + 1 < controls ? selected + 1 : 0;
        }
        auto& n = nodes_[stack_[selected]];
        focus_ = n.id;
        if (n.button) {
            n.button->focused = true;
            n.button->pressed = keys.held;
            n.button->clicked = keys.activate;
        } else {
            auto& s = *n.slider;
            s.value = clamp(s.value + (int(keys.right) - int(keys.left)) * s.step);
        }
        return {};
    }

    template<class Scene, class Fill, class Texture>
    Status draw(const Node& n, Fill& fill, Texture& texture) const {
        const auto a = n.box.area;
        bool caption = false;
        auto paint = [&](Pixels rect, unsigned rgba) {
            const auto crop = rect.intersect(n.box.clip);
            if (crop.empty() || !(rgba & 255)) return true;
            if constexpr (requires { fill.paint(*n.brush, rect, crop, rgba); }) {
                if (n.brush && n.brush->material[0] && !caption)
                    return !n.brush->material[sizeof(n.brush->material)-1] &&
                           fill.paint(*n.brush, rect, crop, rgba);
            }
            return fill(crop.x, crop.y, crop.width, crop.height, rgba >> 8);
        };
        if constexpr (Scene::template hasComponentType<Button> || Scene::template hasComponentType<Picture>) {
            if (n.button || n.image) {
                unsigned color = n.image ? n.image->color : 0;
                if (n.button) {
                    const auto& b = *n.button;
                    color = !b.interactable ? b.disabled : b.pressed ? b.active : b.focused ? b.highlight : b.normal;
                }
                if (n.image && n.image->texture[0] && !(n.brush && n.brush->material[0]) && (color & 255)) {
                    if constexpr (std::is_same_v<std::remove_cvref_t<Texture>, decltype(nullptr)>) return fail("UI: no texture renderer");
                    else {
                        const char* name;
                        if constexpr (requires { n.image->texture.c_str(); }) {
                            if (n.image->texture.find('\0') != n.image->texture.npos) return fail("UI: invalid texture name");
                            name = n.image->texture.c_str();
                        } else {
                            if (n.image->texture[sizeof(n.image->texture) - 1]) return fail("UI: invalid texture name");
                            name = n.image->texture;
                        }
                        if (!texture(name, a, a.intersect(n.box.clip), color >> 8))
                            return fail("UI: image draw failed");
                    }
                } else if (!paint(a, color)) return fail("UI: background draw failed");
            }
        }
        if constexpr (Scene::template hasComponentType<ProgressBar>) {
            if (n.bar) {
                auto part = a;
                part.width = int(a.width * clamp(n.bar->value));
                if (!paint(a, n.bar->track) || !paint(part, n.bar->fill)) return fail("UI: progress draw failed");
            }
        }
        if constexpr (Scene::template hasComponentType<Slider>) {
            if (n.slider) {
                const auto& s = *n.slider;
                const float value = clamp(s.value);
                const int h = a.height < 5 ? 1 : a.height / 5;
                Pixels track{a.x, a.y + (a.height - h) / 2, a.width, h};
                if (!paint(track, s.track)) return fail("UI: slider track draw failed");
                track.width = int(a.width * value);
                if (!paint(track, s.fill)) return fail("UI: slider fill draw failed");
                const int w = a.height < 3 ? 1 : int(a.height * .38f);
                const int width = w < a.width ? w : a.width;
                const int height = n.id == focus_ || a.height < 2 ? a.height : int(a.height * .76f);
                if (!paint({a.x + int((a.width - width) * value), a.y + (a.height - height) / 2, width, height},
                           s.interactable ? s.handle : s.track)) return fail("UI: slider handle draw failed");
            }
        }
        if constexpr (Scene::template hasComponentType<Caption>) {
            if (n.text && n.text->text[0] && (n.text->color & 255)) {
                const float size = n.text->size * n.box.scale;
                if (!(size > 0 && size <= 65535)) return fail("UI: invalid text size");
                caption = n.button || n.image || n.bar || n.slider;
                if (!fixed::caption(*n.text, a, size < 5 ? 1 : int(size / 5), paint)) return fail("UI: text draw failed");
            }
        }
        return {};
    }

public:
    explicit FixedUI(WindowId window = 1) : window_(window) {}
    std::uint32_t focus() const { return focus_; }

    template<class Scene, class Fill, class Texture = decltype(nullptr)>
    [[nodiscard]] Status frame(Scene& scene, int width, int height, Navigation keys,
                               Fill&& fill, Texture&& texture = nullptr) {
        if (width <= 0 || height <= 0 || width > 65535 || height > 65535) return fail("UI: invalid viewport");
        count_ = visible_ = 0;
        if constexpr (!Capacity) {
            const auto size = scene.size();
            if (!nodes_.ensure(size) || !order_.ensure(size) || !stack_.ensure(size))
                return fail("UI: layout allocation failed");
        }
        bool overflow = false;
        scene.eachObject([&](auto& object) {
            auto* button = get<Button, Scene>(object);
            if (button) button->clicked = button->focused = button->pressed = button->hovered = false;
            if (!object.active()) return;
            const auto* canvas = get<Canvas, Scene>(object);
            const auto* rect = get<RectTransform, Scene>(object);
            if (!canvas && !rect) return;
            if (Capacity && count_ == Capacity) { overflow = true; return; }
            nodes_[count_++] = {object.id(), canvas, rect, get<Picture, Scene>(object), get<Caption, Scene>(object),
                                button, get<ProgressBar, Scene>(object), get<Slider, Scene>(object), get<Brush, Scene>(object)};
        });
        if (overflow) return fail("UI: node capacity exceeded");
#if !ALPHA_PS1
        if constexpr (!Capacity) {
            const auto byId = [](const Node& a, const Node& b) { return a.id < b.id; };
            if (count_ > 1 && !std::is_sorted(nodes_.data(), nodes_.data() + count_, byId))
                std::sort(nodes_.data(), nodes_.data() + count_, byId);
        }
#endif
        for (unsigned i = 0; i < count_; ++i)
            if (nodes_[i].state == Node::New)
                if (auto status = layout(i, {0, 0, width, height}); !status) return status;
#if !ALPHA_PS1
        if constexpr (!Capacity) {
            if (visible_ > 1)
                std::sort(order_.data(), order_.data() + visible_,
                          [&](unsigned a, unsigned b) { return before(nodes_[a], nodes_[b]); });
        }
#endif
        if constexpr (Scene::template hasComponentType<Button> || Scene::template hasComponentType<Slider>) {
            if (auto status = interact(keys); !status) return status;
        } else focus_ = 0;
        for (unsigned i = 0; i < visible_; ++i)
            if (auto status = draw<Scene>(nodes_[order_[i]], fill, texture); !status) return status;
        return {};
    }
};

}
