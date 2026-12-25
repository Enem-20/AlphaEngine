#include <Alpha/Engine/UILayout.hpp>

#if ALPHA_DOCUMENT_FORMATS
#include <array>
#include <charconv>
#include <set>

namespace Alpha::Engine::UI {
namespace {

class Fields {
    const Json::Object& fields;
    std::vector<std::string_view> used;
    std::string error;

public:
    explicit Fields(const Json::Object& object) : fields(object) { used.reserve(object.size()); }

    const Value* take(std::string_view key) {
        auto it = fields.find(key);
        if (it == fields.end()) return nullptr;
        used.push_back(key);
        return &it->second;
    }
    void invalid(std::string_view key, std::string_view reason) {
        if (error.empty()) error = std::string(key) + ": " + std::string(reason);
    }
    void read(std::string_view key, auto& out) {
        if (auto* field = take(key)) {
            auto value = fromValue<std::remove_cvref_t<decltype(out)>>(*field);
            if (value) out = *value;
            else invalid(key, value.error());
        }
    }
    void text(std::string_view key, std::string& out, bool required = false, bool allowEmpty = false) {
        if (auto* field = take(key)) {
            auto* s = field->getIf<std::string>();
            if (!s || (!allowEmpty && s->empty()) || s->contains('\0')) invalid(key, "invalid string");
            else out = *s;
        } else if (required) invalid(key, "required");
    }
    void path(std::string_view key, std::string& out) {
        text(key, out);
        if (out.empty()) return;
        std::string_view rest = out;
        for (;;) {
            const auto slash = rest.find('/');
            const auto part = rest.substr(0, slash);
            if (part.empty() || part == "." || part == ".." || part.find_first_of(":\\") != part.npos)
                return invalid(key, "expected a path relative to assets");
            if (slash == rest.npos) return;
            rest.remove_prefix(slash + 1);
        }
    }
    void color(std::string_view key, std::uint32_t& out) {
        auto* value = take(key);
        if (!value) return;
        auto* s = value->getIf<std::string>();
        if (s && (s->size() == 7 || s->size() == 9) && s->front() == '#') {
            std::uint32_t bits{};
            const auto end = s->data() + s->size();
            auto result = std::from_chars(s->data() + 1, end, bits, 16);
            if (result.ec == std::errc{} && result.ptr == end) {
                out = s->size() == 7 ? (bits << 8) | 255u : bits;
                return;
            }
        }
        invalid(key, "expected #RRGGBB or #RRGGBBAA");
    }
    Status finish() const {
        if (!error.empty()) return fail(error);
        if (used.size() != fields.size())
            for (auto& [name, value] : fields)
                if (!std::ranges::contains(used, name)) return fail("Unknown property: " + name);
        return {};
    }
};

Status meter(Fields& fields, Panel& panel, Link& link, float height, bool interactive) {
    fields.read("min", link.min);
    fields.read("max", link.max);
    const float range = link.max - link.min;
    if (range <= 0 || !std::isfinite(range)) return fail("Expected a finite range with min < max");
    float normalized = 0;
    if (const auto* raw = fields.take("value")) {
        if (auto* s = raw->getIf<std::string>()) {
            if (s->size() < 3 || s->front() != '{' || s->back() != '}')
                return fail("value: expected a number or {field}");
            link.value = s->substr(1, s->size() - 2);
            if (link.value.find_first_of("{}: \t\n\r") != std::string::npos || link.value.contains('\0'))
                return fail("value: invalid field name");
        } else {
            auto value = fromValue<float>(*raw);
            if (!value || *value < link.min || *value > link.max) return fail("value: expected a number in [min, max]");
            normalized = (*value - link.min) / range;
        }
    }
    if (interactive) {
        Slider slider{.value = normalized};
        if (auto* raw = fields.take("step")) {
            auto step = fromValue<float>(*raw);
            if (!step || *step <= 0 || *step > range || *step / range == 0)
                return fail("step: expected a positive value within the slider range");
            slider.step = *step / range;
        }
        fields.read("interactable", slider.interactable);
        fields.color("track", slider.track);
        fields.color("fill", slider.fill);
        fields.color("handle", slider.handle);
        panel.slider(link.id, slider, height ? height : 26);
    } else {
        ProgressBar bar{.value = normalized};
        fields.color("track", bar.track);
        fields.color("fill", bar.fill);
        panel.progress(link.id, bar, height ? height : 8);
    }
    return {};
}

Status append(Layout& layout, const Value& row, std::size_t index, std::set<std::string>& ids) {
    const auto* object = row.getIf<Json::Object>();
    if (!object) return fail("Expected a control object");
    Fields fields(*object);
    Link link;
    std::string type;
    fields.text("type", type, true);
    fields.text("id", link.id);
    fields.path("script", link.script);
    if (type == "Button") fields.text("onClick", link.onClick);
    if (link.id.empty()) link.id = link.onClick.empty() ? "@" + std::to_string(index) : link.onClick;
    if (!ids.insert(link.id).second) return fail("Duplicate UI control: " + link.id);
    float height{};
    fields.read("height", height);
    if (row.find("height") && height <= 0) return fail("height: expected a positive number");
    if (type == "Text" || type == "Button") {
        Text label;
        fields.text("text", label.text, true, true);
        fields.text("align", label.align);
        fields.path("font", label.font);
        fields.read("fontSize", label.size);
        fields.read("wrapText", label.wrapText);
        fields.color("color", label.color);
        if (label.align != "left" && label.align != "center" && label.align != "right")
            return fail("align: expected left, center or right");
        if (label.size <= 0 || label.size > 65535) return fail("fontSize: expected a number in (0, 65535]");
        if (label.text.contains('{')) link.text = label.text;
        if (type == "Text") layout.panel.text(std::move(label), link.id, height);
        else {
            Button button;
            fields.read("interactable", button.interactable);
            fields.color("normal", button.normal);
            fields.color("highlight", button.highlight);
            fields.color("active", button.active);
            fields.color("disabled", button.disabled);
            layout.panel.buttonText(std::move(label), link.id, button, height ? height : 44);
        }
    } else if (type == "Slider" || type == "ProgressBar") {
        if (auto status = meter(fields, layout.panel, link, height, type == "Slider"); !status) return status;
    } else if (type == "Image") {
        Image image;
        fields.path("texture", image.texture);
        fields.color("color", image.color);
        layout.panel.image(std::move(image), height ? height : 64, link.id);
    } else return fail("Unknown control type: " + type);
    if (auto status = fields.finish(); !status) return status;
    if (!link.text.empty() || !link.value.empty() || !link.onClick.empty() || !link.script.empty())
        layout.links.push_back(std::move(link));
    return {};
}

}

Result<Layout> parseLayout(const Value& document) {
    const auto* object = document.getIf<Json::Object>();
    if (!object) return fail("Expected a UI layout object");
    Fields fields(*object);
    PanelStyle style;
    std::string type, schema, anchor = "center";
    fields.text("$schema", schema);
    fields.text("type", type, true);
    fields.text("anchor", anchor);
    fields.read("x", style.x);
    fields.read("y", style.y);
    fields.read("width", style.width);
    fields.read("padding", style.padding);
    fields.read("gap", style.gap);
    fields.color("background", style.background);
    fields.read("referenceWidth", style.canvas.referenceWidth);
    fields.read("referenceHeight", style.canvas.referenceHeight);
    fields.read("window", style.canvas.window);
    fields.read("order", style.canvas.order);
    const auto* rows = fields.take("children");
    if (auto status = fields.finish(); !status) return std::unexpected(std::move(status).error());
    if (type != "Column") return fail("UI root type must be Column");
    constexpr std::array<std::string_view, 9> anchors{
        "topLeft", "top", "topRight", "left", "center", "right", "bottomLeft", "bottom", "bottomRight"};
    auto position = std::ranges::find(anchors, anchor);
    if (position == anchors.end()) return fail("Unknown anchor: " + anchor);
    style.anchor = static_cast<Anchor>(position - anchors.begin());
    if (style.gap < 0 || style.padding < 0 || style.width <= 2 * style.padding)
        return fail("Expected non-negative gap and padding, and width > 2 * padding");
    if ((document.find("referenceWidth") || document.find("referenceHeight")) &&
        (style.canvas.referenceWidth <= 0 || style.canvas.referenceHeight <= 0))
        return fail("Set both referenceWidth and referenceHeight to positive values");
    auto* children = rows ? rows->getIf<Json::Array>() : nullptr;
    if (!children) return fail("children: expected an array of controls");
    Layout layout{Panel(style), {}};
    std::set<std::string> ids;
    for (std::size_t i = 0; i < children->size(); ++i) {
        if (auto s = append(layout, (*children)[i], i, ids); !s)
            return fail("children[" + std::to_string(i) + "]: " + s.error());
    }
    return layout;
}

}
#endif
