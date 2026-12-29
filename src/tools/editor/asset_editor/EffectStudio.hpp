#pragma once
#include "StudioDocument.hpp"
#include <Alpha/Engine/ParticleFile.hpp>
#include <array>

namespace Editor {
class EffectStudio {
    using File = ParticleFile;
    StudioDocument<File::Layers> doc_;
    std::array<ParticlePool<256>, File::maxLayers> pools_;
    unsigned layer_{};
    bool playing_{true}, loop_{true};
    int drag_{-1}, scroll_{};
    float elapsed_{}, originX_{.5f}, originY_{.6f};
    void restart() {
        layer_ = std::min(layer_, unsigned(doc_.value.size() - 1));
        elapsed_ = 0;
        drag_ = -1;
        for (unsigned i = 0; i < doc_.value.size(); ++i)
            pools_[i].restart(doc_.value[i], i + 1);
    }
    void inspector(Surface& ui, Box area) {
        auto& layer = doc_.value[layer_];
        scroll_ = std::clamp(scroll_ + ui.scroll(area) * 28, 0, std::max(0, 540 - area.h));
        ui.region(area, 0, 0, area.w, area.h, [&] {
            int y = 3 - scroll_;
            int index{};
            auto slider = [&](std::string_view name, float& value, float min, float max) {
                const int id = index++;
                Box b{100, y, area.w - 164, 22};
                if (ui.click(b)) {
                    doc_.checkpoint();
                    drag_ = id;
                }
                if (drag_ == id) {
                    value = min + (max - min) * std::clamp((ui.mouse.x - b.x) / b.w, 0.f, 1.f);
                    if (!(ui.gestures.held & LeftButton)) drag_ = -1;
                }
                ui.text({4, y, 94, 22}, name);
                ui.fill(b, Palette::field);
                ui.fill({b.x, b.y, int(b.w * (value - min) / (max - min)), b.h}, Palette::accent);
                char number[24];
                std::snprintf(number, sizeof number, "%.2f", double(value));
                ui.text({b.x + b.w + 4, y, 60, 22}, number, Palette::secondary);
                y += 28;
            };
            for (const auto& f : File::fields)
                slider(f.key, layer.*f.value, f.min, f.max);
            for (auto* rgb : {&layer.startColor, &layer.endColor}) {
                ui.text({4, y, 92, 24}, rgb == &layer.startColor ? "Birth" : "Death", Palette::heading);
                ui.rawFill({100, y, area.w - 164, 22}, *rgb);
                y += 28;
                for (int shift : {16, 8, 0}) {
                    float channel = (*rgb >> shift) & 255;
                    slider(shift == 16 ? "Red" : shift ? "Green" : "Blue", channel, 0, 255);
                    *rgb = (*rgb & ~(255u << shift)) | (unsigned(channel) << shift);
                }
            }
        });
    }

  public:
    Status open(const std::filesystem::path& root, const std::filesystem::path& path, StudioFiles* files = nullptr) {
        doc_.files = files;
        auto status = doc_.open(root, path, "assets/effects", "Effect", ".fx.json", File::parse);
        if (status) {
            if (path.empty()) doc_.value.emplace_back();
            restart();
        }
        return status;
    }
    bool active() const { return doc_.active(); }
    auto editPath() const { return doc_.editPath(); }
    bool dirty() const { return doc_.dirty(); }
    Status save() { return doc_.commit(File::encode(doc_.value)); }
    void draw(Surface& ui, Window* window, float dt) {
        if (!doc_.chrome(ui, window, "Particles", [&] { return save(); }, [&] { restart(); })) return;
        if (ui.width < 730 || ui.height < 340) {
            ui.text({20, 70, 680, 28}, "Enlarge the editor to continue");
            return;
        }
        if (ui.button({12, 54, 80, 27}, playing_ ? "Pause" : "Play")) playing_ = !playing_;
        bool step = ui.button({98, 54, 62, 27}, "Step", false, !playing_);
        if (ui.button({166, 54, 84, 27}, "Restart")) restart();
        if (ui.button({256, 54, 74, 27}, "Loop", loop_)) loop_ = !loop_;
        auto& layers = doc_.value;
        const int right = ui.width - 340;
        const Box canvas{12, 94, right - 24, ui.height - 142};
        if (ui.click(canvas)) {
            originX_ = (ui.mouse.x - canvas.x) / canvas.w;
            originY_ = (ui.mouse.y - canvas.y) / canvas.h;
            restart();
        }
        ui.fill(canvas, Palette::inset);
        ui.text({22, 100, canvas.w - 24, 24}, "Click to reposition emitter", Palette::muted);
        if (playing_ || step) {
            dt = step ? 1.f / 60 : std::clamp(dt, 0.f, .1f);
            elapsed_ += dt;
            if (loop_ && elapsed_ >= 4) restart();
            for (unsigned i = 0; i < layers.size(); ++i)
                pools_[i].update(layers[i], dt, elapsed_ < 3);
        }
        unsigned total{};
        ui.region(canvas, 0, 0, canvas.w, canvas.h, [&] {
            for (unsigned i = 0; i < layers.size(); ++i) {
                total += pools_[i].size();
                pools_[i].visit(layers[i], [&](float dx, float dy, float size, unsigned color) {
                    int s = std::max(1, int(size));
                    ui.rawFill({int(originX_ * canvas.w + dx) - s / 2, int(originY_ * canvas.h + dy) - s / 2, s, s},
                               color);
                    return true;
                });
            }
        });
        ui.text({340, 54, right - 344, 27}, std::to_string(total) + " particles");
        ui.fill({right, 48, 340, ui.height - 86}, Palette::panel);
        ui.text({right + 10, 54, 144, 26}, "Emitter " + std::to_string(layer_ + 1), Palette::heading);
        if (ui.button({right + 160, 54, 80, 26}, "+ Layer", false, layers.size() < File::maxLayers)) {
            doc_.checkpoint();
            layer_ = unsigned(layers.size());
            layers.emplace_back();
            restart();
        }
        if (ui.button({right + 246, 54, 82, 26}, "Remove", false, layers.size() > 1)) {
            doc_.checkpoint();
            layers.erase(layers.begin() + layer_);
            restart();
        }
        for (unsigned i = 0; i < layers.size(); ++i)
            if (ui.button({right + 10 + int(i) * 40, 88, 36, 24}, std::to_string(i + 1), i == layer_)) layer_ = i;
        auto preset = [&](int x, const char* name, ParticleEmitter settings) {
            if (ui.button({right + x, 122, 100, 26}, name)) {
                doc_.checkpoint();
                layers[layer_] = settings;
                restart();
            }
        };
        preset(10, "Sparks", {});
        preset(118, "Smoke", {22, 2.8f, 66, 40, -90, -8, 12, 8, 35, 0, 0x9a9386, 0x393838});
        preset(226, "Burst", {0, 1.6f, 310, 360, -90, 54, 0, 8, 1, 164, 0xffedf6, 0xb88bc2});
        inspector(ui, {right + 8, 158, 324, ui.height - 207});
    }
};
} // namespace Editor
