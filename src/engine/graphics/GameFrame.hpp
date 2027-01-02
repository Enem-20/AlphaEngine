#pragma once

#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#if !ALPHA_PS1 || ALPHA_SCENE_INTERPOLATION
#include <Alpha/Engine/RenderInterpolation.hpp>
#endif
#if !ALPHA_PS1
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/MeshTint.hpp>
#include <Alpha/Engine/Primitive3D.hpp>
#include <deque>
#include <memory>
#endif
#include <Alpha/Engine/detail/GameBuffer.hpp>
#include <limits>
#include <span>

namespace Alpha::Engine {

class RenderInterpolation;

class GameFrame {
#if ALPHA_PS1
    friend class GameDevice;
    void clip(unsigned width, unsigned height) noexcept {
        encoder_.clipWidth_ = int(width * 256);
        encoder_.clipHeight_ = int(height * 256);
    }
#endif
    static constexpr unsigned capacity = GameLimits::dynamic ? 0 : GameLimits::drawCommands;
    detail::GameBuffer<DrawCommand, capacity> commands_;
    detail::GameBuffer<TexturePage, GameLimits::dynamic ? 0 : 3> pages_;
    unsigned pageCount_{};
#if !ALPHA_PS1 || ALPHA_SCENE_INTERPOLATION
    const RenderInterpolation* interpolation_{};
#endif
#if ALPHA_PS1 && ALPHA_SCENE_MIXED
    RenderFrame::DrawOrder order_{~0u};
#endif
#if !ALPHA_PS1
    friend class FrameCapture;
    using Styles = std::deque<Material>;
    std::shared_ptr<Styles> styles_;
    std::vector<std::shared_ptr<const void>> retained_;
    std::vector<RenderObject> objects_;
    RenderFrame::MeshViewport meshViewport_{};
    FrameCapture* capture_{};
#endif
    FrameEncoder encoder_{commands_.data(), capacity};

    bool prepare() noexcept {
        if constexpr (GameLimits::dynamic) {
            if (encoder_.size_ < encoder_.capacity_) return true;
            if (encoder_.size_ == ~0u || !commands_.ensure(encoder_.size_ + 1)) return false;
            encoder_.commands_ = commands_.data();
            encoder_.capacity_ = commands_.capacity();
        }
        return true;
    }

public:
    GameFrame() noexcept = default;
    GameFrame(const GameFrame&) = delete;
    GameFrame& operator=(const GameFrame&) = delete;

#if !ALPHA_PS1 || ALPHA_SCENE_INTERPOLATION
    void interpolation(const RenderInterpolation* history) noexcept { interpolation_ = history; }
    const RenderInterpolation* interpolation() const noexcept { return interpolation_; }
    const Transform& pose(const auto& object) const noexcept {
        return interpolation_ ? interpolation_->pose(object.id(), object.transform()) : object.transform();
    }
#else
    const RenderInterpolation* interpolation() const noexcept { return nullptr; }
    const auto& pose(const auto& object) const noexcept { return object.transform(); }
#endif

    void begin(TexturePage atlas = {}) noexcept {
#if !ALPHA_PS1 || ALPHA_SCENE_INTERPOLATION
        interpolation_ = nullptr;
#endif
        encoder_.begin(atlas);
        pageCount_ = 0;
#if ALPHA_PS1 && ALPHA_SCENE_MIXED
        order_ = {~0u};
#endif
#if !ALPHA_PS1
        retained_.clear();
        if (styles_.use_count() == 1) styles_->clear();
        else styles_.reset();
        objects_.clear();
        meshViewport_ = {};
#endif
    }
#if !ALPHA_PS1
    void meshViewport(RenderFrame::MeshViewport view) noexcept { meshViewport_ = view; }
    void splitScreen(const auto& views, const auto& cameras, unsigned canvasWidth, unsigned canvasHeight) {
        auto settings = std::make_shared<RenderFrame::SplitViews>();
        for (unsigned i = 0; i < 2; ++i) {
            const auto& v = views[i];
            settings->views[i] = {v.x, v.y, v.width, v.height, cameras[i]};
        }
        settings->canvasWidth = canvasWidth;
        settings->canvasHeight = canvasHeight;
        objects_.push_back(settings->descriptor());
        retain(std::move(settings));
    }
    [[nodiscard]] Status submitObject(const auto& object) {
        auto material = object.material();
        if (!material) return fail(material.error());
        const auto* mesh = object.template getComponent<MeshRenderer>();
        const auto* camera = object.template getComponent<Camera3D>();
        const auto* primitive = object.template getComponent<Levels::Primitive3D>();
        objects_.push_back({object.id(), &pose(object), object.components(), {
            object.template getComponent<Rectangle>(), mesh,
            camera, object.template getComponent<Drawable>(),
            object.template getComponent<GraphicsProfile>(), object.template getComponent<RenderLayer>(),
            *material, object.template getComponent<VertexAttributes>(), mesh ? object.template getComponent<MeshTint>() : nullptr,
            camera ? object.template getComponent<CameraView>() : nullptr, object.template getComponent<RenderMask>(),
            object.template getComponent<RenderTexture>(), primitive,
            primitive ? object.template getComponent<Levels::PrimitiveMaterial>() : nullptr}});
        return {};
    }
    void canvasFrom(unsigned first, ComponentReader owner) noexcept {
        for (unsigned i = first; i < encoder_.size_; ++i) {
            auto& command = encoder_.commands_[i];
            command.layer = DrawCommand::Layer::Canvas;
            command.surface.components = owner;
        }
    }
    void filterFrom(unsigned start, auto&& keep) {
        if (start >= encoder_.size_) return;
        unsigned out = start;
        for (unsigned i = start; i < encoder_.size_; ++i) {
            auto& command = encoder_.commands_[i];
            if (!keep(command)) continue;
            if (out != i) encoder_.commands_[out] = command;
            ++out;
        }
        encoder_.size_ = out;
    }
    const Material* style(Material&& material) {
        if (!styles_) styles_ = std::make_shared<Styles>();
        return &styles_->emplace_back(std::move(material));
    }
    void retain(std::shared_ptr<const void> resource) {
        if (resource) retained_.push_back(std::move(resource));
    }
#endif
    [[nodiscard]] Result<unsigned short> bind(TexturePage page) {
        if (!page.valid()) return fail("Invalid material texture");
        if (!encoder_.atlas_.valid()) {
            setAtlas(page);
            return 0;
        }
        if (encoder_.atlas_ == page) return 0;
        for (unsigned i = 0; i < pageCount_; ++i)
            if (pages_[i] == page) return static_cast<unsigned short>(i + 1);
        if (pageCount_ == 65535 || !pages_.ensure(pageCount_ + 1))
            return fail("Texture page capacity exceeded");
        pages_[pageCount_++] = page;
        return static_cast<unsigned short>(pageCount_);
    }
    void setAtlas(TexturePage atlas) noexcept { encoder_.atlas_ = atlas; }
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
    unsigned commandCount() const noexcept { return encoder_.size_; }
    void setLayer(unsigned first, DrawCommand::Layer layer) noexcept {
        for (unsigned i = first; i < encoder_.size_; ++i) encoder_.commands_[i].layer = layer;
    }
#endif
#if ALPHA_PS1 && ALPHA_SCENE_MIXED
    void beginCanvas() noexcept {
        if (order_.canvas == ~0u) order_.canvas = encoder_.size_;
    }
    void finishScene(unsigned first) noexcept {
        if (first >= encoder_.size_) return;
        auto* commands = encoder_.commands_;
        auto canvas = order_.canvas;
        if (canvas > first) {
            canvas = 0;
            while (canvas < first && commands[canvas].layer != DrawCommand::Layer::Canvas) ++canvas;
        }
        if (canvas < first) order_ = {canvas, first, encoder_.size_};
    }
#endif
    const TexturePage* texture(unsigned index) const noexcept {
        if (!index) return &encoder_.atlas_;
        return index <= pageCount_ ? &pages_[index - 1] : nullptr;
    }
    RenderFrame frame(std::uint32_t window = 0) const noexcept {
        auto result = encoder_.frame(window);
        result.pages = pageCount_ ? &pages_[0] : nullptr;
        result.pageCount = pageCount_;
#if ALPHA_PS1 && ALPHA_SCENE_MIXED
        if (order_.end) result.order = order_;
#endif
#if !ALPHA_PS1
        result.objects = objects_.data();
        result.objectCount = static_cast<unsigned>(objects_.size());
        if (styles_ && !styles_->empty()) result.styles = styles_;
        result.retained = retained_;
        result.meshViewport = meshViewport_;
        result.capture = capture_;
#endif
        return result;
    }
    template<class Emit> [[nodiscard]] Status batch(Emit&& emit) {
        const auto original = encoder_.atlas_;
        const auto count = pageCount_;
#if ALPHA_PS1 && ALPHA_SCENE_MIXED
        const auto order = order_;
#endif
#if !ALPHA_PS1
        const auto styles = styles_ ? styles_->size() : 0;
        const auto retained = retained_.size();
        const auto objects = objects_.size();
#endif
        auto status = encoder_.batch(emit);
        if (!status) {
            encoder_.atlas_ = original;
            pageCount_ = count;
#if ALPHA_PS1 && ALPHA_SCENE_MIXED
            order_ = order;
#endif
#if !ALPHA_PS1
            if (styles_) styles_->resize(styles);
            retained_.resize(retained);
            objects_.resize(objects);
#endif
        }
        return status;
    }
    [[nodiscard]] bool aliases(const RenderFrame& source) const noexcept {
        auto contains = [](const auto* data, unsigned count, const auto* address) {
            if (!count || !address) return false;
            const auto offset = reinterpret_cast<std::uintptr_t>(address) - reinterpret_cast<std::uintptr_t>(data);
            return offset / sizeof(*data) < count;
        };
        if (source.count && contains(encoder_.commands_, encoder_.size_, source.commands)) return true;
        if (source.pageCount && pageCount_ && contains(&pages_[0], pageCount_, source.pages)) return true;
#if !ALPHA_PS1
        if (!source.retained.empty() && contains(retained_.data(), static_cast<unsigned>(retained_.size()), source.retained.data()))
            return true;
        if (source.objectCount && contains(objects_.data(), static_cast<unsigned>(objects_.size()), source.objects))
            return true;
#endif
        return false;
    }
    [[nodiscard]] static Status validateBuffers(const RenderFrame& frame) {
        if ((frame.count && !frame.commands) || (frame.pageCount && !frame.pages))
            return fail("Invalid frame buffers");
#if ALPHA_PS1
        if (!frame.order.valid(frame.count)) return fail("Invalid draw order");
#else
        if (frame.objectCount && !frame.objects) return fail("Missing render objects");
        for (unsigned i = 0; i < frame.objectCount; ++i)
            if (!frame.objects[i].transform) return fail("Missing render transform");
#endif
        return {};
    }
    // Reject malformed input before simulation or resetting the pending draw layers.
    [[nodiscard]] static Status validateTick(float dt, const RenderFrame* frame,
                                             const GameFrame* pending, const auto& windows) {
        if (!(dt >= 0 && dt <= std::numeric_limits<float>::max())) return fail("Invalid delta time");
        if (!frame) return {};
        if (pending && pending->aliases(*frame)) return fail("Cannot submit the current draw buffer twice");
        if (auto status = validateBuffers(*frame); !status) return status;
        if (frame->window && !windows.get(frame->window)) return fail("Unknown window ID");
        for (unsigned i = 0; i < frame->count; ++i) {
            const auto& command = frame->commands[i];
            if (!command.textured()) continue;
            const auto* page = frame->texture(command.surface.page);
            if (!page || !page->valid()) return fail("Invalid frame texture page");
        }
        return {};
    }
    [[nodiscard]] Status append(const RenderFrame& frame) {
        if (aliases(frame)) return fail("Frame cannot append its own buffers");
        if (auto status = validateBuffers(frame); !status) return status;
        return batch([&]() -> Status {
            for (unsigned i = 0; i < frame.count; ++i) {
#if ALPHA_PS1
                auto command = frame.command(i);
#else
                auto command = frame.commands[i];
#endif
                if (command.textured()) {
                    const auto* texture = frame.texture(command.surface.page);
                    if (!texture) return fail("Invalid frame texture page");
                    auto page = bind(*texture);
                    if (!page) return fail(page.error());
                    command.surface.page = *page;
                }
                if (!submit(command)) return fail("Frame exceeds draw command budget");
            }
#if !ALPHA_PS1
            retain(frame.styles);
            if (!frame.retained.empty())
                retained_.insert(retained_.end(), frame.retained.begin(), frame.retained.end());
            if (frame.objectCount)
                objects_.insert(objects_.end(), frame.objects, frame.objects + frame.objectCount);
#endif
            return {};
        });
    }
#if ALPHA_PS1
    [[nodiscard]] bool replay(std::span<const DrawCommand> commands) {
        if (commands.size() > encoder_.capacity_ - encoder_.size_) return false;
        auto* out = encoder_.commands_ + encoder_.size_;
        for (const auto& command : commands) detail::copyCommand(*out++, command);
        encoder_.size_ += unsigned(commands.size());
        return true;
    }
    [[nodiscard]] bool submit(const DrawCommand& command) { return encoder_.submit(command); }
#else
    [[nodiscard]] bool submit(DrawCommand command) { return prepare() && encoder_.submit(command); }
#endif
    [[nodiscard]] bool submitScreenQuad(DrawCommand::Point first, DrawCommand::Point opposite,
                                        unsigned rgb, Sprite uv, DrawSurface surface = {}) {
        return prepare() && encoder_.submitScreenQuad(first, opposite, rgb, uv, surface);
    }
    [[nodiscard]] bool fill(int x, int y, int width, int height, unsigned rgb, DrawSurface surface = {}) {
        return prepare() && encoder_.fill(x, y, width, height, rgb, surface);
    }
    [[nodiscard]] bool draw(const Transform& transform, const Rectangle& rectangle) {
        return prepare() && encoder_.draw(transform, rectangle);
    }
    [[nodiscard]] bool draw(const Transform& transform, const Sprite& sprite) {
        return prepare() && encoder_.draw(transform, sprite);
    }
    [[nodiscard]] bool drawQuad(const Transform& transform, float width, float height, unsigned tint, Sprite uv = {},
                                DrawSurface surface = {}) {
        return prepare() && encoder_.quad(transform.position.x, transform.position.y,
                                         FrameEncoder::scaled(width, transform.scale.x),
                                         FrameEncoder::scaled(height, transform.scale.y),
                                         transform.rotation.z, tint, uv, surface, texture(surface.page));
    }
    template<class Scene> [[nodiscard]] Status process(Scene& scene) {
        return FrameEncoder::encode(scene, *this);
    }
};

}
