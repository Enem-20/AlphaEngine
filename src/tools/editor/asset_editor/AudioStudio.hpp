#pragma once
#include "AudioAssets.hpp"
#include "EditorProject.hpp"
#include "Surface.hpp"
#include <Alpha/Engine/AudioTransition.hpp>
#include <cstdio>

namespace Editor {
// Audition uses a separate SDK device so repeated imports never consume the game's sound bank.
class AudioMonitor {
    GameAudio device_;
    Sound sound_;
    acoustics::Playback voice_;
    float remaining_{};

  public:
    void stop() {
        voice_.stop(device_);
        remaining_ = 0;
    }
    void clear() {
        stop();
        device_.close();
        sound_ = {};
    }
    bool active() const { return remaining_ > 0; }
    Status play(const Authoring::AudioClipImport& clip) {
        stop();
        if (!sound_) {
            clear();
            if (auto s = device_.open(); !s) return s;
            auto uploaded = device_.uploadSound(clip.adpcm.data(), unsigned(clip.adpcm.size()));
            if (!uploaded) return fail(uploaded.error());
            sound_ = *uploaded;
        }
        remaining_ = 1.f + float(sound_.samples) / clip.rate;
        return {};
    }
    Status tick(const acoustics::Mix& mix, float dt, bool repeat = false) {
        if (!active()) return {};
        if (auto s = voice_.tick(device_, sound_, mix, dt, false); !s) {
            stop();
            return s;
        }
        remaining_ = std::min(remaining_, 1.f + float(sound_.samples) / mix.rate) - dt;
        if (repeat && remaining_ <= 0) {
            stop();
            remaining_ = 1.f + float(sound_.samples) / mix.rate;
        }
        return {};
    }
};

class AudioStudio {
    using File = Authoring::AudioMixerDocument;
    AudioAssets assets_, otherAssets_;
    AudioMixer mixer_, otherMixer_, preview_;
    AudioTransition<AudioMixer> transition_;
    unsigned fadeMs_{1000};
    float fractionalMs_{};
    bool alternate_{};
    AudioMonitor monitor_;
    std::vector<std::filesystem::path> sources_;
    Authoring::AudioClipImport clip_;
    unsigned selected_{1}, source_{};
    Vec3 position_{3, 0, 1};
    bool open_{}, dirty_{}, confirm_{}, wall_{}, repeat_{}, error_{};
    int drag_{-1};
    std::string message_;

    void report(Status result, std::string success = {}) {
        error_ = !result;
        message_ = result ? std::move(success) : std::move(result).error();
    }
    void select(unsigned i) {
        source_ = i;
        monitor_.clear();
        auto clip = assets_.load(sources_[i]);
        if (!clip) {
            clip_ = {};
            report(fail(clip.error()));
        } else {
            clip_ = std::move(*clip);
            report({});
        }
    }
    void save() {
        auto status = assets_.save(mixer_);
        if (status) dirty_ = confirm_ = false;
        report(std::move(status), alternate_ ? "Saved alternate.mixer.json and alternate.mix" :
                                             "Saved main.mixer.json and main.mix");
    }
    void switchMix() {
        if (dirty_) return report(fail("Save this mixer before switching states"));
        if (!transition_.active()) preview_ = mixer_;
        if (!transition_.start(preview_, otherMixer_, fadeMs_)) return report(fail("Invalid transition"));
        fractionalMs_ = 0;
        std::swap(assets_, otherAssets_);
        std::swap(mixer_, otherMixer_);
        alternate_ = !alternate_;
        report({}, alternate_ ? "Editing alternate.mix" : "Editing main.mix");
    }
    void fadeControls(Surface& ui) {
        if (ui.button({146,5,81,25}, "Main A", !alternate_) && alternate_) switchMix();
        if (ui.button({231,5,81,25}, "Alt B", alternate_) && !alternate_) switchMix();
        if (ui.button({321,5,25,25}, "-", false, fadeMs_ > 0)) fadeMs_ -= 250;
        ui.text({350,5,115,25}, "Fade " + number(float(fadeMs_) * .001f) + " s",
                transition_.active() ? Palette::success : Palette::secondary);
        if (ui.button({465,5,25,25}, "+", false, fadeMs_ < 10000)) fadeMs_ += 250;
    }
    static std::string number(float v) {
        char text[24];
        std::snprintf(text, sizeof(text), "%.2f", double(v));
        return text;
    }
    void strip(Surface& ui, Box panel, unsigned i) {
        int x = panel.x + 6, y = panel.y + 5, w = panel.w - 12;
        auto& bus = i ? mixer_.buses[i - 1] : mixer_.master;
        ui.fill(panel, Palette::panel);
        if (ui.button({x, y, w, 24}, File::names[i], selected_ == i)) selected_ = i;
        y += 30;
        if (ui.button({x, y, i ? w / 2 - 1 : w, 22}, "Mute", bus.mute)) {
            bus.mute = !bus.mute;
            dirty_ = true;
        }
        if (i && ui.button({x + w / 2 + 2, y, w / 2 - 2, 22}, "Solo", bus.solo)) {
            bus.solo = !bus.solo;
            dirty_ = true;
        }
        y += 25;
        int id = int(i) * 5;
        auto slider = [&](std::string_view name, float& value, float lo, float hi) {
            Box track{x, y + 20, w, 13};
            if (ui.click(track)) {
                drag_ = id;
                selected_ = i;
            }
            if (drag_ == id) {
                auto t = std::clamp((ui.mouse.x - track.x) / track.w, 0.f, 1.f);
                float next = std::round((lo + t * (hi - lo)) * 100) / 100;
                if (value != next) {
                    value = next;
                    dirty_ = true;
                }
            }
            ui.text({x, y, w - 43, 19}, name, Palette::secondary);
            ui.text({x + w - 43, y, 43, 19}, number(value));
            ui.fill(track, Palette::field);
            auto fill = int((w - 5) * (value - lo) / (hi - lo));
            ui.fill({x, y + 20, fill, 13}, Palette::accent);
            ui.fill({x + fill, y + 19, 5, 15}, drag_ == id ? Palette::focus : Palette::heading);
            y += 40;
            ++id;
        };
        slider("Gain", bus.gain, 0, 2);
        slider("Pitch", bus.pitch, .5f, 2);
        slider("Pan", bus.pan, -1, 1);
        slider("Echo", bus.echo, 0, 1);
        slider("Delay s", bus.delay, 0, 1);
        if (ui.button({x, y, w, 23}, "Reset bus")) {
            bus = {};
            dirty_ = true;
        }
    }
    void audition(Surface& ui, Box panel, float dt) {
        const int size = std::min(246, panel.h - 16);
        Box map{panel.x + 8, panel.y + 8, size, size};
        int mx = map.x + size / 2, my = map.y + size / 2;
        float unit = float(size) / 16;
        ui.fill(panel, Palette::panel);
        ui.fill(map, Palette::inset);
        ui.outline(map, Palette::border);
        if (ui.click(map)) drag_ = 100;
        if (drag_ == 100)
            position_ = {std::clamp((ui.mouse.x - mx) / unit, -8.f, 8.f), 0,
                         std::clamp((ui.mouse.y - my) / unit, -8.f, 8.f)};
        if (wall_)
            ui.fill({int(mx + unit * 1.4f), int(my - 3 * unit), std::max(2, int(unit * .2f)), int(6 * unit)},
                    Palette::muted);
        ui.fill({mx - 4, my - 4, 9, 9}, Palette::success);
        ui.fill({int(mx + position_.x * unit) - 5, int(my + position_.z * unit) - 5, 11, 11}, Palette::heading);
        const int x = map.x + size + 16, w = panel.w - size - 34;
        int y = map.y;
        ui.text({x, y, w - 76, 21}, "Drag the sound around the listener", Palette::heading);
        if (ui.button({x + w - 72, y, 72, 21}, "Repeat", repeat_)) repeat_ = !repeat_;
        y += 24;
        if (ui.button({x, y, 27, 23}, "<")) select((source_ + sources_.size() - 1) % sources_.size());
        if (ui.button({x + w - 27, y, 27, 23}, ">")) select((source_ + 1) % sources_.size());
        auto& file = sources_[source_];
        const auto bytes = file.filename().u8string();
        auto title = file.empty() ? "Test knock" : std::string(bytes.begin(), bytes.end());
        ui.text({x + 32, y, w - 64, 23}, title + "   " + std::to_string(clip_.rate) + " Hz", Palette::text, true);
        y += 28;
        auto group = selected_ ? selected_ - 1 : 0;
        if (ui.button({x, y, 108, 24}, monitor_.active() ? "Stop" : "Play", monitor_.active(), clip_.rate != 0)) {
            if (monitor_.active())
                monitor_.stop();
            else
                report(monitor_.play(clip_));
        }
        if (ui.button({x + 113, y, 74, 24}, "Wall", wall_)) wall_ = !wall_;
        if (ui.button({x + 192, y, 108, 24}, "Import clip", false, clip_.rate != 0))
            report(assets_.create(file, clip_),
                   AudioAssets::name(file) + "    AudioSource.rate = " + std::to_string(clip_.rate));
        if (ui.button({x + 305, y, w - 305, 24}, "Refresh")) {
            sources_ = assets_.sources();
            select(0);
        }
        y += 30;
        acoustics::Path path({}, position_, AudioSource{});
        if (wall_) path.wall({AudioWall{.width = .2f, .height = 4, .depth = 6}, Transform{{1.5f, 0, 0}}});
        if (transition_.active() && dt > 0) {
            fractionalMs_ += std::min(dt, 10.f) * 1000;
            const auto ticks = unsigned(fractionalMs_);
            fractionalMs_ -= float(ticks);
            transition_.advance(preview_, ticks);
        }
        const auto& audible = transition_.active() ? preview_ : mixer_;
        auto mix = path.mix(audible.route(group), clip_.rate, 1);
        if (auto s = monitor_.tick(mix, dt, repeat_); !s) report(std::move(s));
        ui.text({x, y, w, 22},
                std::string(File::names[group + 1]) + "     Direct + reflection    " +
                    std::to_string(int(1000 * mix.delay)) + " ms",
                Palette::secondary);
        y += 24;
        auto meter = [&](int x0, int width, const char* label, unsigned level) {
            ui.text({x0, y, 20, 20}, label);
            ui.fill({x0 + 20, y + 4, width - 24, 12}, Palette::field);
            ui.fill({x0 + 20, y + 4, int((width - 24) * level / 16383), 12}, Palette::success);
        };
        meter(x, w / 2, "L", mix.dry.left);
        meter(x + w / 2, w / 2, "R", mix.dry.right);
        y += 18;
        meter(x, w / 2, "L", mix.wet.left);
        meter(x + w / 2, w / 2, "R", mix.wet.right);
        if (panel.h >= 195)
            ui.text({x, y + 26, w, 23}, "Drop PCM16 WAV files into imports/audio, then refresh.", Palette::secondary);
    }

  public:
    Status open(std::filesystem::path root, const std::filesystem::path& path, StudioFiles* files) {
        alternate_ = path == root / File::alternate;
        if (auto result = assets_.open(root, path, files, mixer_); !result) return result;
        const auto other = root / (alternate_ ? File::source : File::alternate);
        if (auto result = otherAssets_.open(root, other, files, otherMixer_); !result) return result;
        sources_ = assets_.sources();
        select(0);
        open_ = true;
        return {};
    }
    bool active() const { return open_; }
    auto editPath() const { return assets_.editPath(); }
    bool dirty() const { return dirty_; }
    void previewControls(Surface& ui, int x) {
        if (ui.button({x+96,5,80,25},monitor_.active() ? "Stop" : "Play",false,clip_.rate != 0)) {
            if (monitor_.active()) monitor_.stop();
            else report(monitor_.play(clip_));
        }
    }
    void draw(Surface& ui, Window* window, float dt) {
        const int w = ui.width, h = ui.height;
        if (!ui.mouse.down && !ui.mouse.pressed) drag_ = -1;
        ui.fill({0, 0, w, h}, Palette::background);
        if (confirm_) {
            int x = std::max(0, (w - 326) / 2), y = h / 2;
            ui.text({x, y - 36, 326, 22}, "Save changes to the audio mixer?");
            if (ui.button({x, y, 98, 25}, "Save", true)) {
                save();
                if (!dirty_) open_ = false;
            }
            if (ui.button({x + 104, y, 98, 25}, "Discard")) open_ = false;
            if (ui.button({x + 208, y, 98, 25}, "Cancel") || (window && window->isKeyPressed(Key::Escape)))
                confirm_ = false;
            if (error_) ui.text({16, y + 44, w - 32, 24}, message_, Palette::error);
            return;
        }
        ui.text({10, 5, w - 186, 25}, dirty_ ? "Audio Mixer *" : "Audio Mixer", Palette::heading);
        if (ui.button({w - 166, 5, 75, 25}, "Save", true)) save();
        if (ui.button({w - 86, 5, 75, 25}, "Close") || (window && window->isKeyPressed(Key::Escape))) {
            monitor_.stop();
            if (dirty_)
                confirm_ = true;
            else
                open_ = false;
            return;
        }
        if (w < 680 || h < 550) {
            ui.text({12, 50, w - 24, 25}, "Resize the window to edit the mixer (680 x 550).");
            return;
        }
        fadeControls(ui);
        for (unsigned i = 0; i <= AudioMixer::groups; ++i) {
            int step = (w - 12) / 5;
            strip(ui, {8 + int(i) * step, 40, step - 5, 291}, i);
        }
        audition(ui, {8, 339, w - 17, h - 377}, dt);
        ui.text({12, h - 31, w - 24, 25},
                message_.empty() ? "Select a group to audition it. Pitch and echo delay apply to new sounds."
                                 : message_,
                error_ ? Palette::error : Palette::secondary);
    }
};
} // namespace Editor
