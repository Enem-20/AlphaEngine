#include <Alpha/Engine/Screen.hpp>
#include "core/World.hpp"

#include <charconv>

namespace Alpha::Engine::UI {
namespace {
using screen::Member;
using screen::Scalar;

bool numeric(const Scalar& value) {
    return !std::holds_alternative<bool>(value) && !std::holds_alternative<std::string_view>(value);
}

const Member* lookup(std::span<const Member> entries, std::string_view name, bool action) {
    const Member* result{};
    for (const auto& item : entries) {
        if (item.name != name || bool(item.click) != action) continue;
        if (result) return nullptr;
        result = &item;
    }
    return result;
}

struct Part {
    std::string prefix;
    const Member* field{};
    bool percent{};
    std::string previousText;
    Scalar previous{};
    bool initialized{};

    bool changed(void* model) {
        if (!field) return false;
        auto v = field->read(model);
        bool dirty = !std::exchange(initialized, true);
        if (auto* text = std::get_if<std::string_view>(&v)) {
            if (!dirty && previousText == *text) return false;
            previousText.assign(*text);
            previous = std::string_view{};
        } else {
            if (!dirty && previous == v) return false;
            previous = v;
        }
        return true;
    }
    void append(std::string& out) const {
        out += prefix;
        if (!field) return;
        if (!previousText.empty()) { out += previousText; return; }
        std::visit([&](auto value) {
            using T = decltype(value);
            if constexpr (std::same_as<T, bool>) out += value ? "true" : "false";
            else if constexpr (std::is_arithmetic_v<T>) {
                char text[64];
                auto [end, ec] = percent ? std::to_chars(text, text + sizeof text, std::round(double(value) * 100))
                                         : std::to_chars(text, text + sizeof text, value);
                if (ec == std::errc{}) out.append(text, end);
                if (percent) out += " %";
            }
        }, previous);
    }
};

struct Caption {
    std::uint64_t id;
    std::vector<Part> parts;

    Status compile(std::string_view text, std::span<const Member> members, void* model) {
        while (!text.empty()) {
            auto left = text.find('{');
            auto& part = parts.emplace_back();
            part.prefix = text.substr(0, left);
            if (left == text.npos) break;
            text.remove_prefix(left + 1);
            if (text.starts_with('{')) {
                part.prefix += '{';
                text.remove_prefix(1);
                continue;
            }
            auto right = text.find('}');
            if (right == text.npos) return fail("Missing } in text");
            auto name = text.substr(0, right);
            text.remove_prefix(right + 1);
            if (name.ends_with(":percent")) {
                part.percent = true;
                name.remove_suffix(8);
            }
            part.field = lookup(members, name, false);
            if (!part.field) return fail("Unknown text field: " + std::string(name));
            if (part.percent && !numeric(part.field->read(model)))
                return fail("Expected numeric percent: " + std::string(name));
        }
        return {};
    }

    Status sync(Runtime& game, void* model, bool initial) {
        bool dirty = initial;
        for (auto& part : parts) dirty |= part.changed(model);
        if (!dirty) return {};
        auto* object = game.findObject(id);
        auto* label = object ? object->getComponent<Text>() : nullptr;
        if (!label) return fail("Missing bound UI text");
        label->text.clear();
        for (const auto& part : parts) part.append(label->text);
        return {};
    }
};

struct Range {
    std::uint64_t id;
    const Member* field;
    bool slider;
    float min, max, last{};

    Status input(Runtime& game, void* model) {
        if (!slider) return {};
        auto* object = game.findObject(id);
        auto* control = object ? object->getComponent<Slider>() : nullptr;
        if (!control) return fail("Missing bound slider");
        if (control->value != last) {
            if (!std::isfinite(control->value)) return fail("Invalid slider value");
            field->write(model, std::lerp(min, max, std::clamp(control->value, 0.f, 1.f)));
        }
        return {};
    }
    Status output(Runtime& game, void* model, bool initial) {
        double value = std::visit([](auto v) -> double {
            if constexpr (std::is_arithmetic_v<decltype(v)>) return double(v);
            else return 0;
        }, field->read(model));
        if (!std::isfinite(value)) return fail("Invalid number: " + std::string(field->name));
        float normalized = float(std::clamp((value - min) / (double(max) - min), 0., 1.));
        if (!initial && last == normalized) return {};
        auto* object = game.findObject(id);
        if (!object) return fail("Missing bound UI control");
        if (slider) {
            auto* s = object->getComponent<Slider>();
            if (!s) return fail("Missing bound slider");
            s->value = normalized;
        } else {
            auto* bar = object->getComponent<ProgressBar>();
            if (!bar) return fail("Missing bound progress bar");
            bar->value = normalized;
        }
        last = normalized;
        return {};
    }
};

struct Mounted {
    View view;
    std::vector<Caption> captions;
    std::vector<Range> ranges;
    std::vector<std::pair<std::uint64_t, const Member*>> actions;

    Status bind(const Link& link, std::span<const Member> members, void* model) {
        auto* object = view.object(link.id);
        if (!object) return fail("Missing control");
        const auto id = object->id();
        if (!link.onClick.empty()) {
            auto* action = lookup(members, link.onClick, true);
            if (!action) return fail("Unknown or ambiguous button action: " + link.onClick);
            actions.emplace_back(id, action);
        }
        if (!link.value.empty()) {
            auto* field = lookup(members, link.value, false);
            if (!field || !numeric(field->read(model))) return fail("Expected numeric field: " + link.value);
            bool slider = object->getComponent<Slider>() != nullptr;
            if (slider && !field->write) return fail("Expected writable floating-point field: " + link.value);
            ranges.push_back({id, field, slider, link.min, link.max});
        }
        if (!link.text.empty()) {
            auto& text = captions.emplace_back(id);
            if (auto status = text.compile(link.text, members, model); !status) return status;
        }
        if (!link.script.empty()) {
            auto result = object->addBehaviour("Lua", link.script);
            if (!result) return std::unexpected(std::move(result).error());
        }
        return {};
    }

    Status sync(Runtime& game, void* model, bool initial = false) {
        if (!initial) {
            for (auto& range : ranges)
                if (auto status = range.input(game, model); !status) return status;
            for (const auto& [id, action] : actions) {
                auto* object = game.findObject(id);
                auto* button = object ? object->getComponent<Button>() : nullptr;
                if (!button) return fail("Missing bound UI button");
                if (button->clicked)
                    if (auto status = action->click(model); !status) return status;
            }
        }
        for (auto& range : ranges)
            if (auto status = range.output(game, model, initial); !status) return status;
        for (auto& caption : captions)
            if (auto status = caption.sync(game, model, initial); !status) return status;
        return {};
    }
};
}

struct Page::State {
    Runtime& game;
    const Host& host;
    std::string path, format;
    std::span<const Member> members;
    const std::uint64_t scene = host.sceneRevision;
    std::uint64_t epoch{}, version{};
    std::optional<Mounted> current;
    bool closed{};

    Status refresh(void* model) {
        const auto revision = host.resourceRevision();
        if (current && revision && epoch == revision) return {};
        epoch = revision;
        struct Request { State& self; Result<std::optional<Layout>> result; } request{*this, {}};
        auto receive = [](void* data, const char* bytes, std::size_t size, std::uint64_t version) noexcept {
            auto& [self, result] = *static_cast<Request*>(data);
            if (self.version == version && version) return;
            self.version = version;
            auto doc = decodeDocument({bytes ? bytes : "", size}, self.format);
            if (!doc) result = std::unexpected(std::move(doc).error());
            else result = parseLayout(*doc);
        };
        if (!host.readResource(host.context, path.c_str(), receive, &request))
            return fail("Cannot read layout");
        if (!request.result) return std::unexpected(std::move(request.result).error());
        if (!*request.result) return {};
        auto& layout = **request.result;
        auto view = layout.panel.build(game);
        if (!view) return std::unexpected(std::move(view).error());
        Mounted next{std::move(*view)};
        auto prepare = [&]() -> Status {
            for (const auto& link : layout.links)
                if (auto status = next.bind(link, members, model); !status)
                    return fail(link.id + ": " + status.error());
            if (auto status = next.sync(game, model, true); !status) return status;
            if (current) {
                if (auto* canvas = current->view.get<Canvas>(); canvas && !canvas->visible)
                    if (auto status = next.view.show(false); !status) return status;
                return current->view.destroy();
            }
            return {};
        };
        if (auto status = prepare(); !status) {
            (void)next.view.destroy();
            return status;
        }
        current.emplace(std::move(next));
        return {};
    }
};

Page::Page(std::unique_ptr<State> state) : state_(std::move(state)) {}
Page::Page(Page&&) noexcept = default;
Page::~Page() = default;
View& Page::view() const { return state_->current->view; }

Result<Page> Page::open(Runtime& game, std::string path, std::span<const Member> members, void* model) {
    if (auto status = game.services_.world().requireOwner(); !status) return std::unexpected(std::move(status).error());
    if (path.empty() || path.contains('\0')) return fail("Invalid UI path");
    auto format = fileFormat(path);
    if (!format || format->empty()) return fail("Unsupported UI document: " + path);
    auto state = std::make_unique<State>(game, game.services_.world().host, std::move(path), std::move(*format), members);
    if (auto status = state->refresh(model); !status) return fail(state->path + ": " + status.error());
    return Page(std::move(state));
}

Status Page::update(void* model) {
    auto& s = *state_;
    if (auto status = s.game.services_.world().requireOwner(); !status) return status;
    if (s.closed || s.host.sceneRevision != s.scene) return fail("UI screen no longer active");
    if (auto status = s.current->sync(s.game, model); !status) return fail(s.path + ": " + status.error());
    if (auto status = s.refresh(model); !status) return fail(s.path + ": " + status.error());
    return {};
}

Status Page::destroy() {
    if (state_->closed) return {};
    if (state_->host.sceneRevision != state_->scene) return fail("UI scene was replaced");
    auto status = view().destroy();
    if (status) state_->closed = true;
    return status;
}
}
