#pragma once

#include <Alpha/Engine/FixedScene.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/AdaptiveLayout.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#if !ALPHA_PS1
#include <algorithm>
#include <cstring>
#else
#include <bit>
#endif
#include <limits>

namespace Alpha::Engine::UI {

template<unsigned Capacity>
using FixedPage = FixedScene<Capacity, Canvas, RectTransform, FixedImage, FixedText, Button, ProgressBar, Slider, Group, Separator, Row, Grid, Flow>;

struct Brush {
    char material[160]{};
};

struct Navigation {
    bool up{}, down{}, left{}, right{}, activate{}, held{};
};

namespace fixed {

inline float dimension(float value, float scale, int span, float fraction) {
#if ALPHA_PS1
    if (std::bit_cast<unsigned>(scale) == 0x3f800000u) {
        if (std::bit_cast<unsigned>(fraction) == 0) return value;
        if (std::bit_cast<unsigned>(fraction) == 0x3f800000u) return value + span;
    }
#endif
    return value * scale + span * fraction;
}

inline bool validCoordinate(float value) {
#if ALPHA_PS1
    return (std::bit_cast<unsigned>(value) & 0x7fffffffu) <= std::bit_cast<unsigned>(16777216.f);
#else
    return value >= -16777216 && value <= 16777216;
#endif
}

inline bool validLength(float value) {
#if ALPHA_PS1
    const unsigned bits = std::bit_cast<unsigned>(value);
    return bits <= std::bit_cast<unsigned>(16777216.f) || bits == 0x80000000u;
#else
    return value >= 0 && value <= 16777216;
#endif
}

inline float position(int origin, int span, float anchor, float offset, float scale, float size, float pivot) {
#if ALPHA_PS1
    if ((std::bit_cast<unsigned>(anchor) | std::bit_cast<unsigned>(pivot)) == 0 &&
        std::bit_cast<unsigned>(scale) == 0x3f800000u) return origin ? origin + offset : offset;
#endif
    return origin + anchor * span + offset * scale - size * pivot;
}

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
    bool ascii = true;
    while (length < capacity && text[length]) {
        if (text[length] == '\n') ++lines;
        if (static_cast<unsigned char>(text[length]) >= 128) ascii = false;
        ++length;
    }
    const int fit = label.wrapText ? (area.width / unit + 1) / 4 : 0;
    const int limit = label.wrapText ? (fit > 0 ? fit : 1) : 0;
    const bool single = ascii && lines == 1 && (!limit || length <= limit);
    if (limit && !single) {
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
        const auto [end, next, columns] = single ? CaptionLine{length, length, length} : captionLine(text, start, length, limit);
        const int spare = area.width - (4 * columns - 1) * unit;
        const bool fits = spare >= 0 && top >= area.y && top + 5 * unit <= area.y + area.height;
        int left = area.x + (alignment == 'l' ? 0 : alignment == 'r' ? spare : spare / 2);
        for (int i = start; i < end; left += 4 * unit) {
            unsigned bits = glyph(codePoint(text, i, end));
            for (int y = 0; bits; ++y, bits <<= 3) {
                if (!(bits & 0x7000u)) continue;
                for (int x = 0; x < 3; ++x) {
                    const unsigned bit = 0x4000u >> x;
                    if (!(bits & bit)) continue;
                    int w = 1, h = 1;
                    unsigned row = bit;
                    while (x + w < 3 && (bits & (bit >> w))) row |= bit >> w++;
                    bits &= ~row;
                    while ((row >>= 3) && (bits & row) == row) {
                        bits &= ~row;
                        ++h;
                    }
                    Pixels part{left + x * unit, top + y * unit, w * unit, h * unit};
                    if (!paint(fits ? part : part.intersect(area), label.color)) return false;
#if ALPHA_PS1
                    x += w - 1;
#endif
                }
            }
        }
        start = next;
    }
    return true;
}

}

#if !ALPHA_PS1
class LayoutCache {
    struct Insets {
        float padding, header, border;
        bool operator==(const Insets&) const = default;
        static Insets of(const Group* group) {
            if (!group) return {-1, -1, -1};
            return {group->padding, group->title[0] ? group->headerHeight : 0, group->borderWidth};
        }
    };
    struct Input {
        Insets insets;
        unsigned char rect[sizeof(RectTransform)];
        unsigned char canvas[sizeof(Canvas)];
    };
    detail::GameBuffer<Input, 0> inputs_;
    detail::GameBuffer<unsigned, 0> indices_;
    int width_{}, height_{};
    unsigned count_{};
    bool valid_{};
public:
    bool ensure(unsigned size) { return inputs_.ensure(size) && indices_.ensure(size); }
    bool begin(int width, int height) {
        const bool reusable = valid_ && width == width_ && height == height_;
        valid_ = false;
        width_ = width;
        height_ = height;
        return reusable;
    }
    bool matches(unsigned i, const auto& previous, unsigned id, const RectTransform* rect, const Canvas* canvas, const Group* group) const {
        return i < count_ && previous.id == id && previous.rect == rect && previous.canvas == canvas &&
            previous.group == group && (!group || inputs_[i].insets == Insets::of(group)) &&
            (!rect || !std::memcmp(inputs_[i].rect, rect, sizeof(RectTransform))) &&
            (!canvas || !std::memcmp(inputs_[i].canvas, canvas, sizeof(Canvas)));
    }
    void prepare(auto& nodes, unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            auto& n = nodes[i];
            n.reset();
            if (n.group) inputs_[i].insets = Insets::of(n.group);
            if (n.rect) std::memcpy(inputs_[i].rect, n.rect, sizeof(RectTransform));
            if (n.canvas) std::memcpy(inputs_[i].canvas, n.canvas, sizeof(Canvas));
            indices_[i] = i;
        }
        auto byId = [&](unsigned a, unsigned b) { return nodes[a].id < nodes[b].id; };
        auto* begin = indices_.data();
        if (count > 1 && !std::is_sorted(begin, begin + count, byId))
            std::sort(begin, begin + count, byId);
        count_ = count;
    }
    unsigned parent(const auto& nodes, std::uint64_t id) {
        auto* begin = indices_.data();
        const auto* found = std::lower_bound(begin, begin + count_, id,
            [&](unsigned i, auto key) { return nodes[i].id < key; });
        return found != begin + count_ && nodes[*found].id == id ? *found : count_;
    }
    bool complete(unsigned count) const { return count == count_; }
    void commit() { valid_ = true; }
};
#endif

namespace fixed {
inline float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

inline bool finite(float v) {
    constexpr float limit = std::numeric_limits<float>::max();
    return v >= -limit && v <= limit;
}

inline void applyButton(Button& button, Navigation keys) {
    button.focused = true;
    button.pressed = keys.held;
    button.clicked = keys.activate;
}

struct ButtonFocus {
    Button* current{};
    bool sliders{};

    void observe(const auto& node, std::uint32_t focus) {
        sliders |= node.slider != nullptr;
        if (node.id == focus) current = node.button;
    }

    bool resume(Navigation keys) const {
        if (sliders || keys.up || keys.down || !current || !current->interactable) return false;
        applyButton(*current, keys);
        return true;
    }
};

template<class Nodes, class Indices>
Status interact(Nodes& nodes_, const Indices& order_, Indices& stack_, unsigned visible_,
            unsigned count_, std::uint32_t& focus_, Navigation keys) {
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
        applyButton(*n.button, keys);
    } else {
        auto& s = *n.slider;
        s.value = clamp(s.value + (int(keys.right) - int(keys.left)) * s.step);
    }
    return {};
}

template<class Scene, class Picture, class Caption, class Fill, class Texture>
Status draw(const auto& n, const auto& content, std::uint32_t focus, Fill& fill, Texture& texture) {
    const auto a = n.box.area;
    bool caption = false;
    auto emit = [&](Pixels rect, Pixels crop, unsigned rgba) {
        if (crop.empty() || !(rgba & 255)) return true;
        if constexpr (requires { fill.paint(*content.brush, rect, crop, rgba); }) {
            if (content.brush && content.brush->material[0] && !caption)
                return !content.brush->material[sizeof(content.brush->material)-1] &&
                       fill.paint(*content.brush, rect, crop, rgba);
        }
        return fill(crop.x, crop.y, crop.width, crop.height, rgba >> 8);
    };
    auto paint = [&](Pixels rect, unsigned rgba) {
        return emit(rect, rect.intersect(n.box.clip), rgba);
    };
    if constexpr (Scene::template hasComponentType<Group>) {
        if (n.group) {
            const auto& g = *n.group;
            const auto frame = decoration::Frame::layout(a, g, g.title[0], n.box.scale);
            if (!frame.draw(g, paint)) return fail("UI: group draw failed");
            if (!frame.caption.empty() && (g.titleColor & 255)) {
                const float size = g.titleSize * n.box.scale;
                if (!(size > 0 && size <= 65535)) return fail("UI: invalid title size");
                struct Title {
                    const char (&text)[sizeof(g.title)];
                    unsigned color;
                    const char* align{"left"};
                    bool wrapText{};
                };
                caption = true;
                if (!fixed::caption(Title{g.title, g.titleColor}, frame.caption, size < 5 ? 1 : int(size / 5), paint))
                    return fail("UI: title draw failed");
                caption = false;
            }
        }
    }
    if constexpr (Scene::template hasComponentType<Separator>) {
        if (const auto* line = content.separator)
            if (!paint(decoration::line(a, *line, n.box.scale), line->color))
                return fail("UI: separator draw failed");
    }
    if constexpr (Scene::template hasComponentType<Button> || Scene::template hasComponentType<Picture>) {
        if (n.button || content.image) {
            unsigned color = content.image ? content.image->color : 0;
            if (n.button) {
                const auto& b = *n.button;
                color = !b.interactable ? b.disabled : b.pressed ? b.active : b.focused ? b.highlight : b.normal;
            }
            if (content.image && content.image->texture[0] && !(content.brush && content.brush->material[0]) && (color & 255)) {
                if constexpr (std::is_same_v<std::remove_cvref_t<Texture>, decltype(nullptr)>) return fail("UI: no texture renderer");
                else {
                    const char* name;
                    if constexpr (requires { content.image->texture.c_str(); }) {
                        if (content.image->texture.find('\0') != content.image->texture.npos) return fail("UI: invalid texture name");
                        name = content.image->texture.c_str();
                    } else {
                        if (content.image->texture[sizeof(content.image->texture) - 1]) return fail("UI: invalid texture name");
                        name = content.image->texture;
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
            const int height = n.id == focus || a.height < 2 ? a.height : int(a.height * .76f);
            if (!paint({a.x + int((a.width - width) * value), a.y + (a.height - height) / 2, width, height},
                       s.interactable ? s.handle : s.track)) return fail("UI: slider handle draw failed");
        }
    }
    if constexpr (Scene::template hasComponentType<Caption>) {
        if (content.text && content.text->text[0] && (content.text->color & 255)) {
            const float size = content.text->size * n.box.scale;
            if (!(size > 0 && size <= 65535)) return fail("UI: invalid text size");
            caption = n.button || content.image || n.bar || n.slider;
            const auto clip = n.box.clip;
            const bool inside = a.x >= clip.x && a.y >= clip.y &&
                                a.x + a.width <= clip.x + clip.width && a.y + a.height <= clip.y + clip.height;
            auto ink = [&](Pixels rect, unsigned rgba) {
                return emit(rect, inside ? rect : rect.intersect(clip), rgba);
            };
            if (!fixed::caption(*content.text, a, size < 5 ? 1 : int(size / 5), ink)) return fail("UI: text draw failed");
        }
    }
    return {};
}

template<class T, class Scene>
T* component(auto& object) {
    if constexpr (Scene::template hasComponentType<T>) return object.template getComponent<T>();
    else return nullptr;
}

template<unsigned Capacity>
class Layout {
#if !ALPHA_PS1
    struct Uncached {};
    [[no_unique_address]] std::conditional_t<Capacity == 0, LayoutCache, Uncached> cache_;
#endif
    struct Box {
        Pixels area, clip;
        float scale;
        int canvasOrder;
        long long order;
        unsigned depth;
    };
    using Index = std::conditional_t<Capacity && Capacity < 256, unsigned char, unsigned>;
    static constexpr Index none = Index(-1);
    struct Node {
        std::uint32_t id;
        const Canvas* canvas;
        const RectTransform* rect;
        Button* button;
        const ProgressBar* bar;
        Slider* slider;
        const Group* group;
        Arrangement layout;
        enum : unsigned char { New, Visiting, Done } state = New;
        bool placed : 1 {};
        bool custom : 1 {};
        Index first, next;
        Box box{};
        void reset() {
            first = none;
            placed = false;
            state = New;
        }
    };
    detail::GameBuffer<Node, Capacity> nodes_;
    detail::GameBuffer<Index, Capacity> order_, stack_;
    unsigned count_{}, visible_{};
    std::uint32_t focus_{};
    WindowId window_;

    static bool before(const Node& a, const Node& b) {
        if (a.box.canvasOrder != b.box.canvasOrder) return a.box.canvasOrder < b.box.canvasOrder;
        if (a.box.order != b.box.order) return a.box.order < b.box.order;
        if (a.box.depth != b.box.depth) return a.box.depth < b.box.depth;
        return a.id < b.id;
    }

    static void constrainChildren(const Node& node, Box& box) {
        if (const auto* g = node.group)
            box.area = decoration::Frame::layout(box.area, *g, g->title[0], box.scale).content;
        if (node.layout.kind) box.area = node.layout.content(box.area, box.scale);
        if (node.group || node.layout.kind || (node.rect && node.rect->clipChildren))
            box.clip = box.clip.intersect(box.area);
    }

    unsigned parentIndex(std::uint64_t id) {
#if !ALPHA_PS1
        if constexpr (!Capacity) return cache_.parent(nodes_, id);
#endif
        unsigned index = 0;
        while (index < count_ && nodes_[index].id != id) ++index;
        return index;
    }

    void linkChildren() {
        unsigned last = count_;
        for (unsigned i = count_; i-- > 0;) {
            auto& child = nodes_[i];
            if (!child.rect || !child.rect->visible || !child.rect->parent) continue;
            const auto id = child.rect->parent;
            if (last == count_ || nodes_[last].id != id) last = parentIndex(id);
            if (last == count_ || !nodes_[last].layout.kind) continue;
            child.next = nodes_[last].first;
            nodes_[last].first = Index(i);
        }
    }

    bool distribute(const Node& node, const Box& body) {
        unsigned count = 0;
        for (auto i = node.first; i != none; i = nodes_[i].next) ++count;
        LayoutCursor cursor(node.layout, body.area, body.scale, count);
        for (auto i = node.first; i != none; i = nodes_[i].next) {
            auto& child = nodes_[i];
            const auto& rect = *child.rect;
            const float w = node.layout.kind == Arrangement::Wrap ?
                fixed::dimension(rect.width, body.scale, body.area.width, rect.relativeWidth) : 0;
            const float h = fixed::dimension(rect.height, body.scale, body.area.height, rect.relativeHeight);
            if (!validLength(w) || !validLength(h)) return false;
            child.box = body;
            child.box.area = cursor.next(int(w), int(h));
            child.placed = true;
        }
        return true;
    }

    Box viewport(const Canvas* canvas, Pixels screen) const {
        if (!canvas) return {screen, screen, 1, 0, 0, 0};
        if (!canvas->visible || (canvas->window && canvas->window != window_)) return {};
        float scale = 1;
        if (canvas->referenceWidth > 0 && canvas->referenceHeight > 0) {
            const float sx = screen.width / canvas->referenceWidth;
            const float sy = screen.height / canvas->referenceHeight;
            scale = sx < sy ? sx : sy;
        }
        return {screen, screen, scale, canvas->order, 0, 0};
    }

    Status layout(unsigned index, Pixels screen) {
        unsigned depth = 0;
        while (index < count_) {
            auto& n = nodes_[index];
            if (n.state == Node::Visiting) return fail("UI: cyclic rectangle hierarchy");
            if (n.state == Node::Done) break;
            n.state = Node::Visiting;
            stack_[depth++] = index;
            if (n.placed || !n.rect || !n.rect->parent) break;
            index = parentIndex(n.rect->parent);
        }
        while (depth) {
            const auto i = stack_[--depth];
            auto& n = nodes_[i];
            n.state = Node::Done;
            auto& box = n.box;
            if (!n.placed) {
                if (!n.rect || !n.rect->parent) box = viewport(n.canvas, screen);
                else if (index == count_) box = {};
                else {
                    const auto& parent = nodes_[index];
                    box = parent.box;
                    constrainChildren(parent, box);
                }
            }
            index = i;
            if (n.canvas && n.rect && n.rect->parent) {
                if (!n.canvas->visible || (n.canvas->window && n.canvas->window != window_)) box.clip = {};
                box.order += n.canvas->order;
            }
            if (!box.clip.empty() && n.rect) {
                const auto& r = *n.rect;
                if (!n.placed) {
                    const auto& a = box.area;
                    float w = fixed::dimension(r.width, box.scale, a.width, r.relativeWidth);
                    float h = fixed::dimension(r.height, box.scale, a.height, r.relativeHeight);
                    if (n.layout.kind) {
                        if (w == 0) w = float(a.width);
                        if (h == 0) h = float(a.height);
                    }
                    const float x = fixed::position(a.x, a.width, r.anchorX, r.x, box.scale, w, r.pivotX);
                    const float y = fixed::position(a.y, a.height, r.anchorY, r.y, box.scale, h, r.pivotY);
                    if (!validCoordinate(x) || !validCoordinate(y) || !validCoordinate(w) || !validCoordinate(h))
                        return fail("UI: invalid rectangle");
                    box.area = {int(x), int(y), int(w), int(h)};
                }
                if (!r.visible) box.clip = {};
                box.order += r.order;
                ++box.depth;
            }
            const auto part = box.clip.intersect(box.area);
            if (!n.custom && !part.empty()) {
                if (n.bar && !fixed::finite(n.bar->value)) return fail("UI: invalid progress");
                unsigned at = visible_++;
                while (Capacity && at && before(n, nodes_[order_[at - 1]])) {
                    order_[at] = order_[at - 1];
                    --at;
                }
                order_[at] = i;
            }
            if (n.first != none) {
                auto body = box;
                constrainChildren(n, body);
                if (!body.clip.empty() && !distribute(n, body)) return fail("UI: invalid layout child");
            }
        }
        return {};
    }


public:
    explicit Layout(WindowId window) : window_(window) {}
    std::uint32_t focus() const { return focus_; }
    void requestFocus(std::uint32_t id) { focus_ = id; }

    template<class Scene>
    [[nodiscard]] Status arrange(Scene& scene, int width, int height, Navigation keys, auto&& bind) {
        if (width <= 0 || height <= 0 || width > 65535 || height > 65535) return fail("UI: invalid viewport");
        count_ = 0;
        bool reuse = false;
#if !ALPHA_PS1
        if constexpr (!Capacity) {
            if (!cache_.ensure(scene.size())) return fail("UI: layout cache allocation failed");
            reuse = cache_.begin(width, height);
        }
#endif
        if constexpr (!Capacity) {
            const auto size = scene.size();
            if (!nodes_.ensure(size) || !order_.ensure(size) || !stack_.ensure(size))
                return fail("UI: layout allocation failed");
        }
        fixed::ButtonFocus buttons;
        bool overflow = false, adaptive = false, invalid = false, controls = false;
        scene.eachObject([&](auto& object) {
            auto* button = component<Button, Scene>(object);
            if (button) button->clicked = button->focused = button->pressed = button->hovered = false;
            if (!object.active()) return;
            const auto* canvas = component<Canvas, Scene>(object);
            const auto* rect = component<RectTransform, Scene>(object);
            if (!canvas && !rect) return;
            if (Capacity && count_ == Capacity) { overflow = true; return; }
            auto& node = nodes_[count_];
            const auto* group = component<Group, Scene>(object);
            const auto* row = component<Row, Scene>(object);
            const auto* grid = component<Grid, Scene>(object);
            const auto* flow = component<Flow, Scene>(object);
            Arrangement style;
            if (row || grid || flow) {
                style = row ? Arrangement::from(*row) : grid ? Arrangement::from(*grid) : Arrangement::from(*flow);
                if (!style.valid() || (row && grid) || (flow && (row || grid))) invalid = true;
                adaptive = true;
            }
#if !ALPHA_PS1
            if constexpr (!Capacity)
                reuse = reuse && cache_.matches(count_, node, object.id(), rect, canvas, group) &&
                        node.layout.kind == style.kind && (!style.kind || node.layout == style);
#endif
            const bool custom = bind(count_++, object);
            if (reuse && node.custom != custom) reuse = false;
            node.custom = custom;
            if constexpr (Capacity) node.reset();
            if (!reuse) {
                if (style.kind) node.layout = style;
                else node.layout.kind = Arrangement::Manual;
                node.id = object.id();
                node.canvas = canvas;
                node.rect = rect;
                node.group = group;
            }
            node.button = custom ? nullptr : button;
            node.bar = component<ProgressBar, Scene>(object);
            node.slider = custom ? nullptr : component<Slider, Scene>(object);
            if constexpr (Capacity) controls |= node.button || node.slider;
            else {
                buttons.observe(node, focus_);
                if (node.bar && !fixed::finite(node.bar->value)) reuse = false;
            }
        });
        if (overflow) return fail("UI: node capacity exceeded");
        if (invalid) return fail("UI: invalid or conflicting layout");
#if !ALPHA_PS1
        if constexpr (!Capacity) {
            reuse = reuse && cache_.complete(count_);
            if (!reuse) cache_.prepare(nodes_, count_);
        }
#endif
        if (!reuse) {
            if (adaptive) linkChildren();
            visible_ = 0;
            for (unsigned i = 0; i < count_; ++i)
                if (nodes_[i].state == Node::New)
                    if (auto status = layout(i, {0, 0, width, height}); !status) return status;
#if !ALPHA_PS1
            if constexpr (!Capacity) {
                if (visible_ > 1) {
                    auto* first = order_.data();
                    auto less = [&](unsigned a, unsigned b) { return before(nodes_[a], nodes_[b]); };
                    if (!std::is_sorted(first, first + visible_, less))
                        std::sort(first, first + visible_, less);
                }
            }
#endif
        }
        if constexpr (Scene::template hasComponentType<Button> || Scene::template hasComponentType<Slider>) {
            if (Capacity && !controls) focus_ = 0;
            else if (Capacity || !reuse || !buttons.resume(keys)) {
                if (auto status = fixed::interact(nodes_, order_, stack_, visible_, count_, focus_, keys); !status) return status;
            }
        } else focus_ = 0;
#if !ALPHA_PS1
        if constexpr (!Capacity) cache_.commit();
#endif
        return {};
    }

    void reportClipped(auto& fill) const {
        if constexpr (requires { fill.clippedWidget(0u, Pixels{}); }) {
            if (visible_ == count_) return;
            for (unsigned i = 0; i < count_; ++i) {
                const auto& node = nodes_[i];
                if (node.box.clip.intersect(node.box.area).empty()) fill.clippedWidget(node.id, node.box.area);
            }
        }
    }

    Status eachVisible(auto&& visit) const {
        for (unsigned i = 0; i < visible_; ++i) {
            const auto index = order_[i];
            if (auto status = visit(index, nodes_[index]); !status) return status;
        }
        return {};
    }
};
}

template<unsigned Capacity, class Picture = FixedImage, class Caption = FixedText>
class FixedUI {
    struct Content {
        const Picture* image;
        const Caption* text;
        const Brush* brush;
        const Separator* separator;
    };
    fixed::Layout<Capacity> layout_;
    detail::GameBuffer<Content, Capacity> content_;
public:
    explicit FixedUI(WindowId window = 1) : layout_(window) {}
    std::uint32_t focus() const { return layout_.focus(); }
    void requestFocus(std::uint32_t id) { layout_.requestFocus(id); }

    template<class Scene, class Fill, class Texture = decltype(nullptr), class Custom = decltype(nullptr)>
    [[nodiscard]] Status frame(Scene& scene, int width, int height, Navigation keys,
                               Fill&& fill, Texture&& texture = nullptr, Custom custom = nullptr) {
        if constexpr (!Capacity)
            if (!content_.ensure(scene.size())) return fail("UI: content allocation failed");
        auto bind = [&](unsigned index, auto& object) {
            if constexpr (!std::is_same_v<Custom, decltype(nullptr)>)
                if (custom(object.id())) return true;
            content_[index] = {fixed::component<Picture, Scene>(object), fixed::component<Caption, Scene>(object),
                               fixed::component<Brush, Scene>(object), fixed::component<Separator, Scene>(object)};
            return false;
        };
        if (auto result = layout_.arrange(scene, width, height, keys, bind); !result) return result;
        auto result = layout_.eachVisible([&](unsigned index, const auto& node) {
            if constexpr (requires { fill.beginWidget(node.id, node.box.area, node.box.clip); })
                fill.beginWidget(node.id, node.box.area, node.box.clip);
            return fixed::draw<Scene, Picture, Caption>(node, content_[index], focus(), fill, texture);
        });
        if (result) layout_.reportClipped(fill);
        return result;
    }
};

}
