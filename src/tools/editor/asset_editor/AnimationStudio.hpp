#pragma once
#include "AnimationStorage.hpp"
#include "AnimationPreview.hpp"
#include "AnimationTimeline.hpp"
#include "AnimationStates.hpp"
#include "AnimationInspector.hpp"
#include "EditorProject.hpp"
#include "StudioFiles.hpp"

namespace Editor {
class AnimationStudio {
    using Path = std::filesystem::path;
    enum class Pending { None, Close, New, Example, Open, Import };
    AnimationDocument document_;
    AnimationStorage storage_;
    AnimationControls controls_;
    AnimationTimeline timeline_;
    AnimationStates states_;
    std::string source_;
    bool importPending_{};
    AnimationPreview preview_;
    AnimationBlendPanel tree_;
    AnimationInspector inspector_;
    StudioFiles* files_{};
    std::string name_;
    Pending pending_{};
    bool active_{};
    int split_{};
    bool resizing_{};

    void reset() {
        controls_.field.cancel();
        controls_.message.clear();
        timeline_.reset();
        states_ = {};
        preview_.reset();
        tree_ = {};
        inspector_ = {};
        pending_ = {};
        resizing_ = false;
        active_ = true;
    }
    void fresh(bool example) {
        bool spatial = active_ && document_.asset().spatial;
        storage_ = AnimationStorage(project.root, &StudioFiles::resolve(files_));
        name_ = example ? "Wave" : "Motion";
        document_.install(AnimationDocument::create(example,spatial),example);
        reset();
    }
    Status load(const Path& file) {
        AnimationStorage next(project.root, &StudioFiles::resolve(files_));
        if (auto status = next.load(file,document_); !status) return status;
        storage_ = std::move(next);
        name_ = storage_.name();
        reset();
        return {};
    }
    Status importSource() {
        auto data = storage_.model(source_,document_.asset().fps);
        if (!data) return fail(data.error());
        storage_ = AnimationStorage(project.root, &StudioFiles::resolve(files_));
        auto stem = Path(std::u8string(source_.begin(),source_.end())).stem().u8string();
        name_.assign(stem.begin(),stem.end());
        if (storage_.file(name_).empty()) name_ = "Motion";
        document_.install(std::move(data->asset),true);
        reset();
        return {};
    }
    void sources(Surface& ui, Box button) {
        StageField::Options options;
        for (auto& name : storage_.sources()) options.emplace_back(name,name);
        if (options.empty()) {
            controls_.report(fail("Place FBX, glTF or GLB files under animation-sources or assets first"));
            return;
        }
        controls_.field.openMenu(ui,button,"",std::move(options),[this](std::string file)->Status {
            source_ = std::move(file);
            importPending_ = true;
            return {};
        });
    }
    void execute(Pending command) {
        pending_ = {};
        if (command == Pending::Close) {
            controls_.field.cancel();
            active_ = false;
        } else if (command == Pending::Open) {
            controls_.report(load(storage_.file(name_)));
        } else if (command == Pending::Import) {
            controls_.report(importSource(),"Imported. Save to create an animation asset");
        } else fresh(command == Pending::Example);
    }
    void request(Pending command) {
        if (dirty()) pending_ = command;
        else execute(command);
    }
    void confirm(Surface& ui) {
        const int w = std::min(432,ui.width-16);
        const int x = (ui.width-w)/2, y = (ui.height-128)/2;
        ui.fill({x,y,w,128},Palette::panel);
        ui.outline({x,y,w,128},Palette::border);
        ui.text({x+14,y+12,w-28,24},"Save changes to the animation?",Palette::heading);
        ui.text({x+14,y+39,w-28,25},controls_.failed ? controls_.message :
            storage_.path().empty() ? name_ : storage_.name(),controls_.failed ? Palette::error : Palette::text);
        const int part = (w-36)/3;
        if (ui.button({x+12,y+80,part,28},"Save",true)) {
            controls_.report(save());
            if (!controls_.failed) execute(pending_);
        } else if (ui.button({x+18+part,y+80,part,28},"Discard")) execute(pending_);
        else if (ui.button({x+24+part*2,y+80,part,28},"Cancel")) pending_ = {};
    }
    void jump(int direction) {
        auto& d = document_;
        float target = direction > 0 ? d.duration() : 0;
        if (auto track = d.track()) {
            for (auto& key : track->keys) {
                if (direction < 0 && key.time < d.player.time) target = key.time;
                if (direction > 0 && key.time > d.player.time) {
                    target = key.time;
                    break;
                }
            }
        }
        d.seek(target);
    }
    void events(const auto& input, Window* window) {
        using enum Alpha::Engine::Key;
        auto& field = controls_.field;
        if (field.active()) {
            for (auto& e : input)
                if (e.key.scancode == S && (e.key.mod & KeyModifier::Control)) {
                    controls_.report(save(),"Saved");
                    return;
                }
            field.handle(input,window);
            return;
        }
        auto& d = document_;
        for (auto& e : input) {
            auto key = e.key.scancode;
            bool ctrl = e.key.mod & KeyModifier::Control;
            if (key == Escape) {
                if (pending_ != Pending::None) pending_ = {};
                else if (d.machine && states_.interacting()) states_.cancel();
                else if (preview_.dragging() || timeline_.dragging() || tree_.dragging()) {
                    preview_.cancel();
                    timeline_.cancel();
                    tree_.cancel();
                } else request(Pending::Close);
                return;
            }
            if (pending_ != Pending::None || preview_.dragging() || timeline_.dragging() || tree_.dragging() ||
                (d.machine && states_.interacting())) continue;
            if (ctrl && key == S) controls_.report(save(),"Saved");
            else if (ctrl && (key == Z || key == Y)) d.undo(key == Y || (e.key.mod & KeyModifier::Shift));
            else if (key == Space && !e.key.repeat) d.play();
            else if (key == Left || key == Right) d.seek(d.snap(d.player.time+(key == Left ? -1.f : 1.f)/d.asset().fps));
            else if (key == Home) d.seek(0);
            else if (key == End) d.seek(d.duration());
            else if (key == Delete && d.machine) states_.deleteTransition(d,controls_);
            else if (key == Delete && !d.rest && d.key()) controls_.report(d.removeKey());
            else if (key == K && !d.machine && !d.tree() && !d.rest && !d.key())
                controls_.report(d.set(Anim::component(d.pose[d.bone].local,d.channel)));
        }
    }
    Status write(bool copy) {
        const auto file = copy || storage_.path().empty() ? storage_.file(name_) : storage_.path();
        if (file.empty()) return fail("Use a file name without a path");
        if (files_)
            if (auto result = files_->check(file); !result) return result;
        auto status = storage_.save(document_,name_,copy);
        if (status && files_) files_->written(file);
        return status;
    }
    void toolbar(Surface& ui) {
        auto& c = controls_;
        auto& d = document_;
        int w = std::min(245,ui.width-680);
        int x = 9;
        ui.text({x,5,86,24},dirty() ? "Animation *" : "Animation",Palette::heading);
        x += 91;
        c.field.draw(ui,{x,6,w,23},"File",name_,[this](std::string value)->Status{
            if (storage_.file(value).empty()) return fail("Use a file name without a path");
            name_ = std::move(value);
            return {};
        },StageField::Type::Text,{},false);
        x += w+4;
        auto button = [&](int width,const char* label,bool enabled = true) {
            x += width+3;
            return ui.button({x-width-3,6,width,23},label,false,enabled);
        };
        if (button(47,"Open")) request(Pending::Open);
        if (button(64,"Import")) sources(ui,{x-67,6,64,23});
        if (button(47,"Save")) c.report(save(),"Saved");
        if (button(64,"Save As")) c.report(write(true),"Saved a copy");
        if (button(44,"New")) request(Pending::New);
        if (button(65,"Example")) request(Pending::Example);
        if (button(47,"Undo",d.canUndo(false))) d.undo(false);
        if (button(47,"Redo",d.canUndo(true))) d.undo(true);
        if (ui.button({ui.width-64,6,55,23},"Close")) request(Pending::Close);
    }
    void playback(Surface& ui) {
        auto& d = document_;
        auto& c = controls_;
        auto& a = d.asset();
        ui.fill({0,35,ui.width,35},Palette::section);
        if (ui.button({9,41,59,23},d.player.playing ? "Pause" : "Play",d.player.playing)) d.play();
        if (ui.button({71,41,44,23},"Stop")) d.seek(0);
        c.target(ui,{122,41,146,23},d,d.player.target,unsigned(a.blends.size()),[this](Anim::Target target)->Status{
            document_.select(target);
            timeline_.reset();
            tree_ = {};
            return {};
        });
        if (ui.button({272,41,53,23},"+ Clip")) c.report(d.addClip(false));
        if (ui.button({328,41,49,23},"Copy",false,!d.tree())) c.report(d.addClip(true));
        if (ui.button({380,41,59,23},"+ Tree")) c.report(d.addTree());
        if (ui.button({442,41,27,23},"-",false,d.tree() || a.clips.size() > 1)) c.report(d.removeTarget());
        ui.text({482,41,39,23},"Fade",Palette::muted);
        c.number(ui,{522,41,58,23},"Fade",d.fade,[this](float value)->Status{
            document_.fade = value;
            return {};
        },{.01,0,30},false);
        if (ui.width >= 816) {
            ui.text({593,41,48,23},"Speed",Palette::muted);
            c.number(ui,{644,41,53,23},"Speed",d.player.speed,[this](float value)->Status{
                document_.player.speed = value;
                return {};
            },{.01,.01,10},false);
        }
        if (ui.button({ui.width-101,41,42,23},a.spatial ? "3D" : "2D",a.spatial)) {
            c.report(d.edit("Dimension",[](auto& data){data.spatial = !data.spatial;}));
            preview_.reset();
        }
        if (ui.button({ui.width-56,41,47,23},"Fit")) preview_.fit();
    }
    void transport(Surface& ui, int y) {
        auto& d = document_;
        auto& c = controls_;
        ui.fill({0,y-5,ui.width,34},Palette::section);
        if (ui.button({9,y,59,23},"Bind",d.rest)) {
            d.rest = !d.rest;
            d.seek(d.player.time);
        }
        if (ui.button({75,y,32,23},"|<")) jump(-1);
        if (ui.button({110,y,32,23},">|")) jump(1);
        ui.text({152,y,49,23},"Frame",Palette::muted);
        c.number(ui,{200,y,62,23},"Frame",std::round(d.player.time*d.asset().fps),[this](float n)->Status{
            document_.seek(n/document_.asset().fps);
            return {};
        },InspectorNumber::integer(0,std::ceil(d.duration()*d.asset().fps)),false);
        ui.text({271,y,53,23},"Length",Palette::muted);
        c.number(ui,{328,y,54,23},"Length (s)",d.duration(),[this](float seconds){
            auto t = document_.player.target;
            return document_.edit("Duration",[&](auto& asset){
                if (t.tree) asset.blends[t.index].duration = seconds;
                else {
                    auto& clip = asset.clips[t.index];
                    for (auto& track : clip.tracks)
                        for (auto& key : track.keys)
                            key.time = std::min(seconds, key.time / clip.duration * seconds);
                    clip.duration = seconds;
                }
            });
        },{.01,.001,3600},false);
        ui.text({393,y,33,23},"FPS",Palette::muted);
        c.number(ui,{427,y,48,23},"FPS",float(d.asset().fps),[this](float n) {
            return document_.edit("Frame rate",[&](auto& a){a.fps = unsigned(n);});
        },InspectorNumber::integer(1,240),false);
        if (ui.button({480,y,63,23},"States",d.machine)) {
            d.machine = !d.machine;
            preview_.ik = false;
            states_.cancel();
        }
        if (d.machine && ui.button({548,y,74,23},states_.graph ? "Pose" : "Graph")) {
            states_.graph = !states_.graph;
            states_.cancel();
        }
        if (!d.tree() && !d.machine) {
            if (ui.button({548,y,55,23},"Loop",d.clip().loop))
                c.report(d.edit("Loop",[&](auto& a){
                    auto& clip = a.clips[d.player.target.index];
                    clip.loop = !clip.loop;
                }));
            if (ui.button({608,y,37,23},"IK",preview_.ik,!d.rest)) preview_.ik = !preview_.ik;
            if (ui.button({ui.width-119,y,30,23},"-")) timeline_.zoom(.75f);
            if (ui.button({ui.width-86,y,44,23},"All")) timeline_.reset();
            if (ui.button({ui.width-39,y,30,23},"+")) timeline_.zoom(1.33f);
        }
    }
    void layout(Surface& ui, float dt) {
        auto& d = document_;
        auto& c = controls_;
        if (ui.width < 770 || ui.height < 438) {
            ui.text({8,38,ui.width-16,30},"Enlarge the editor to use the timeline",Palette::muted,true);
            if (ui.button({8,8,60,22},"Close")) request(Pending::Close);
            return;
        }
        toolbar(ui);
        if (!active_) return;
        playback(ui);
        if (c.field.active() && !d.machine) d.player.playing = false;
        d.update(dt);
        const int panel = std::clamp(ui.width/4,278,360);
        int y = std::clamp(split_ ? split_ : ui.height * 64 / 100,233,ui.height-164);
        Box handle{0,y-4,ui.width,6};
        if (ui.click(handle)) resizing_ = true;
        if (resizing_) {
            if (ui.mouse.down) split_ = y = std::clamp(int(ui.mouse.y),233,ui.height-164);
            else resizing_ = false;
        }
        ui.fill(handle,resizing_ || ui.hover(handle) ? Palette::focus : Palette::divider);
        ui.cursor(handle,CursorShape::ResizeVertical);
        transport(ui,y+7);
        Box region{0,y+36,ui.width,ui.height-y-61};
        if (d.machine) states_.draw(ui,region,d,c);
        else if (d.tree()) tree_.draw(ui,region,d,c);
        else if (auto result = timeline_.draw(ui,region,d); !result) c.report(std::move(result));
        Box top{0,70,ui.width-panel-2,y-74};
        if (d.machine && states_.graph) states_.diagram(ui,top,d,c);
        else if (auto result = preview_.draw(ui,top,d); !result) c.report(std::move(result));
        inspector_.draw(ui,{ui.width-panel,70,panel,y-74},d,c,storage_);
        std::string_view tip = d.machine ? "States    First matching transition wins    Start plays the source    Scroll for more" :
            d.tree() ? "Blend Tree    Drag slider to mix    Select an input to change source" :
            "Space   Play     K   Add key     Del   Remove     Double-click track   Key     Ctrl + wheel   Zoom";
        if (!c.message.empty()) tip = c.message;
        ui.text({10,ui.height-24,ui.width-20,23},tip,c.failed ? Palette::error : Palette::secondary);
    }

  public:
    void files(StudioFiles* files) { files_ = files; }
    static bool matches(const Path& path) { return AnimationStorage::matches(path); }
    void open() { if (!active_) fresh(false); }
    Status open(const Path& requested) {
        if (active_ && dirty()) return fail("Save the current animation before opening another");
        AnimationStorage store(project.root, &StudioFiles::resolve(files_));
        if (!requested.has_parent_path()) {
            auto file = matches(requested) ? project.root/"assets/animations"/requested : store.file(requested.string());
            return load(file);
        }
        if (requested.is_absolute()) return load(requested);
        return load(*requested.begin() == "assets" ? project.root/requested : project.root/"assets"/requested);
    }
    bool active() const { return active_; }
    const Path& editPath() const { return storage_.path(); }
    void cancelDrag() {
        preview_.cancel();
        timeline_.cancel();
        tree_.cancel();
        states_.cancel();
        resizing_ = false;
    }
    void previewControls(Surface& ui, int x) {
        if (ui.button({x,5,80,25}, document_.player.playing ? "Pause" : "Play")) document_.play();
        if (ui.button({x+84,5,92,25}, document_.machine ? "Timeline" : "States")) {
            document_.machine = !document_.machine;
            states_.graph = true;
            states_.cancel();
        }
    }
    bool dirty() const { return active_ && document_.dirty(); }
    bool typing() const { return active_ && controls_.field.active() && !controls_.field.choosing(); }
    Status save() {
        if (!active_) return {};
        if (!controls_.field.finish()) return fail(controls_.field.error);
        return write(false);
    }
    void draw(Surface& ui, const auto& input, Window* window, float dt) {
        if (!active_) return;
        if (importPending_) {
            importPending_ = false;
            request(Pending::Import);
        }
        auto& field = controls_.field;
        field.modifiers(window);
        const bool menu = states_.menuActive() || tree_.menuActive() || timeline_.menuActive();
        if (!menu) events(input,window);
        if (!active_) return;
        bool blocked = menu || pending_ != Pending::None || field.choosing();
        if (!blocked && field.active() && (ui.mouse.pressed || graphContext(ui)) && !field.inside(ui.mouse))
            blocked = !field.finish();
        auto pointer = ui.mouse;
        auto gestures = ui.gestures;
        if (blocked) {
            ui.mouse = {};
            ui.gestures = {};
        }
        ui.fill({0,0,ui.width,ui.height},Palette::panel);
        layout(ui,blocked ? 0 : dt);
        if (blocked) {
            ui.mouse = pointer;
            ui.gestures = gestures;
        } else ui.mouse.pressed = false;
        if (pending_ != Pending::None) confirm(ui);
        else if (field.choosing()) field.choices(ui,blocked ? window : nullptr);
        else if (states_.menuActive()) states_.drawMenu(ui,menu ? window : nullptr,document_,controls_);
        else if (tree_.menuActive()) tree_.drawMenu(ui,menu ? window : nullptr,document_,controls_);
        else if (timeline_.menuActive()) {
            if (auto result = timeline_.drawMenu(ui,menu ? window : nullptr,document_); !result)
                controls_.report(std::move(result));
        } else field.drawError(ui,std::max(0,ui.width-360));
        ui.mouse = pointer;
    }
};
}
