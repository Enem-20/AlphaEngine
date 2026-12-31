#include <Alpha/Engine/ModalWindow.hpp>
#include <SDL3/SDL.h>

namespace Alpha::Engine {
struct ModalWindow::State {
    SDL_Window* window{};
    SDL_Renderer* renderer{};
    SDL_WindowID id{};
    float scaleX{}, scaleY{};
    bool closed{};
    std::vector<InputEvent> input;
    ~State() {
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
    }
    void color(unsigned rgb) { SDL_SetRenderDrawColor(renderer, rgb >> 16, rgb >> 8, rgb, 255); }
    static bool SDLCALL filter(void* context, SDL_Event* event) {
        auto& self = *static_cast<State*>(context);
        const auto type = event->type;
        if (type == SDL_EVENT_QUIT) self.closed = true;
        if (type >= SDL_EVENT_WINDOW_FIRST && type <= SDL_EVENT_WINDOW_LAST) {
            if (type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) self.closed = true;
            return event->window.windowID != self.id;
        }
        if (type == SDL_EVENT_KEY_DOWN || type == SDL_EVENT_KEY_UP) {
            if (event->key.windowID != self.id) return true;
            const auto key = Key(event->key.scancode);
            if (key != Key::Unknown)
                self.input.push_back({.type = type == SDL_EVENT_KEY_DOWN ? InputEventType::KeyDown : InputEventType::KeyUp,
                                      .key = key, .repeat = event->key.repeat});
            return false;
        }
        if (type == SDL_EVENT_MOUSE_MOTION) return event->motion.windowID != self.id;
        if (type == SDL_EVENT_MOUSE_WHEEL) return event->wheel.windowID != self.id;
        if (type == SDL_EVENT_MOUSE_BUTTON_DOWN || type == SDL_EVENT_MOUSE_BUTTON_UP) {
            const auto& b = event->button;
            if (b.windowID != self.id) return true;
            if (b.button >= SDL_BUTTON_LEFT && b.button <= SDL_BUTTON_RIGHT)
                self.input.push_back({.type = type == SDL_EVENT_MOUSE_BUTTON_DOWN ? InputEventType::MouseDown :
                                                                                   InputEventType::MouseUp,
                                      .button = MouseButton(b.button), .clicks = b.clicks,
                                      .x = b.x * self.scaleX, .y = b.y * self.scaleY});
            return false;
        }
        return true;
    }
};

ModalWindow::ModalWindow() = default;
ModalWindow::~ModalWindow() = default;
bool ModalWindow::onMainThread() noexcept { return SDL_IsMainThread(); }
bool ModalWindow::open(std::string_view title, int width, int height) {
    if (!onMainThread() || width <= 0 || height <= 0) return false;
    if (state_) return !state_->closed;
    auto* parent = SDL_GetKeyboardFocus();
    if (!parent) return false;
    auto next = std::make_unique<State>();
    SDL_Rect bounds{};
    int scale = SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(parent), &bounds) &&
                bounds.w / 2 >= width && (bounds.h - 48) / 2 >= height ? 2 : 1;
    next->window = SDL_CreateWindow(std::string(title).c_str(), width * scale, height * scale, SDL_WINDOW_HIDDEN);
    if (!next->window) return false;
    next->id = SDL_GetWindowID(next->window);
    // A private software renderer leaves the application's graphics context
    // and all GPU command buffers untouched.
    next->renderer = SDL_CreateRenderer(next->window, "software");
    if (!next->renderer || !SDL_SetRenderLogicalPresentation(next->renderer, width, height,
                                                            SDL_LOGICAL_PRESENTATION_STRETCH)) return false;
    if (SDL_SetWindowParent(next->window, parent)) SDL_SetWindowModal(next->window, true);
    int sizeX{}, sizeY{};
    if (!SDL_ShowWindow(next->window) || !SDL_GetWindowSize(next->window, &sizeX, &sizeY) || !sizeX || !sizeY)
        return false;
    next->scaleX = float(width) / sizeX;
    next->scaleY = float(height) / sizeY;
    state_ = std::move(next);
    return true;
}
void ModalWindow::close() { state_.reset(); }
void ModalWindow::clear(unsigned rgb) {
    if (!state_) return;
    state_->color(rgb);
    SDL_RenderClear(state_->renderer);
}
void ModalWindow::box(int x, int y, int width, int height, unsigned rgb) {
    if (!state_) return;
    state_->color(rgb);
    SDL_FRect area{float(x), float(y), float(width), float(height)};
    SDL_RenderFillRect(state_->renderer, &area);
}
void ModalWindow::text(int x, int y, unsigned rgb, const char* ascii) {
    if (!state_ || !ascii) return;
    state_->color(rgb);
    SDL_RenderDebugText(state_->renderer, float(x), float(y), ascii);
}
bool ModalWindow::present() {
    if (!state_ || state_->closed || !SDL_RenderPresent(state_->renderer)) return false;
    state_->input.clear();
    SDL_PumpEvents();
    SDL_FilterEvents(State::filter, state_.get());
    return !state_->closed;
}
std::span<const InputEvent> ModalWindow::events() const noexcept {
    if (!state_) return {};
    return state_->input;
}
} // namespace Alpha::Engine
