#include "DataStudio.hpp"
#include <Alpha/Engine/Authoring/SaveInspector.hpp>
#include <Alpha/Engine/System.hpp>
#include <cstdio>

namespace Editor {
namespace {
using Kind = DataSheet::Kind;
constexpr std::string_view tabs[]{"Data Tables","Sequencer","Localization","Save Inspector"};
constexpr std::string_view folders[]{"assets/data","assets/sequences","assets/dialogues","build/saves"};
constexpr std::string_view suffix[]{".table.json",".sequence.json",".json",".json"};
Result<std::string> convertSave(const std::filesystem::path& root, std::string_view bytes,
                                std::string_view edits = {}) {
    if (root!=project.root || project.library.empty()) return fail("Open a project with an editor save schema");
    auto module=DynamicLibrary::open(project.bin/project.library);
    if (!module) return fail(module.error());
    auto symbol=module->symbol("alphaSaveInspector1");
    if (!symbol) return fail("Register save types in editor/saves.hpp and rebuild the module");
    using Entry=Alpha::Engine::Authoring::ProjectSaveCodec(*)();
    auto codec=reinterpret_cast<Entry>(*symbol)();
    if (!codec) return fail("No project save schema");
    return codec(bytes,edits);
}
}

Status DataStudio::open(const Path& root, const Path& path, StudioFiles& files) {
    root_ = root;
    files_ = &files;
    const bool sequence = path.filename().string().ends_with(".sequence.json");
    list(sequence ? Kind::Sequence : Kind::Table,path);
    active_ = true;
    return {};
}

void DataStudio::status(Status s, std::string_view ok) {
    error_ = !s;
    message_ = s ? std::string(ok) : s.error();
}
void DataStudio::list(Kind kind, const Path& file) {
    lane_=0;
    dragging_=-1;
    kind_ = kind;
    dirty_ = creating_ = typing_ = error_ = false;
    sheet_.reset();
    source_.clear();
    paths_.clear();
    message_.clear();
    file_ = peer_ = 0;
    const auto dir = root_ / folders[unsigned(kind)];
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir,ec), end; !ec && it!=end && paths_.size()<2048; it.increment(ec)) {
        const auto& path = it->path();
        if (!(path.filename().string().ends_with(suffix[unsigned(kind)]) ||
            (kind == Kind::Save && (path.extension() == ".sav" || path.extension() == ".asav")))) continue;
        if (ProjectChanges::inside(root_,path)) paths_.push_back(path);
    }
    std::ranges::sort(paths_);
    if (!file.empty()) {
        auto item = std::ranges::find(paths_,file);
        if (item==paths_.end() && ProjectChanges::inside(root_,file)) { file_ = paths_.size(); paths_.push_back(file); }
        else if (item!=paths_.end()) file_ = std::size_t(item-paths_.begin());
        else return status(fail("Expected a regular project file"));
    }
    if (!paths_.empty()) load(file_);
    else message_ = "Open files in " + std::string(folders[unsigned(kind)]);
}

void DataStudio::compare(std::size_t index) {
    source_.clear();
    peer_ = index;
    auto bytes = files_->storage().read(paths_[index]);
    if (!bytes) return status(fail(bytes.error()));
    DataSheet other;
    if (auto s = other.read(*bytes, Kind::Dialogue); !s) return status(std::move(s));
    for (const auto& c : other.cells) source_[c.label] = c.text();
    unsigned missing{};
    if (sheet_) {
        auto remaining = source_.size();
        for (const auto& c : sheet_->cells) {
            if (source_.contains(c.label)) {
                if (remaining) --remaining;
                if (c.text().empty()) ++missing;
            }
        }
        message_ = std::to_string(remaining) + " missing from target, " + std::to_string(missing) + " empty translations";
    }
}

void DataStudio::load(std::size_t index) {
    file_ = index;
    typing_ = running_ = dirty_ = error_ = creating_ = false;
    top_ = 0;
    tick_ = 0;
    sheet_.reset();
    source_.clear();
    const auto& path = paths_[file_];
    std::error_code ec;
    if (!ProjectChanges::inside(root_,path) || std::filesystem::file_size(path,ec) > 8*1024*1024 || ec)
        return status(fail("Expected a file up to 8 MiB inside the project"));
    if (auto s = files_->check(path); !s) return status(std::move(s));
    const bool packed = kind_ == Kind::Save && path.extension() != ".json";
    auto bytes = packed ? readSaveFile(path) : files_->storage().read(path);
    if (!bytes) return status(fail(bytes.error()));
    before_ = std::move(*bytes);
    message_.clear();
    if (packed) {
        message_ = "ASAV checksum OK  /  " + std::to_string(before_.size()) + " payload bytes";
        if (!before_.starts_with("AES\1")) { message_ += "  /  custom payload"; return; }
        auto json=convertSave(root_,before_);
        if (!json) { message_ += "  /  " + json.error(); return; }
        auto doc=std::make_unique<DataSheet>();
        if (auto s=doc->read(*json,Kind::Save); !s) return status(std::move(s));
        sheet_=std::move(doc);
        select(0);
        message_ += "  /  current schema, save a copy to migrate";
        return;
    }
    auto doc = std::make_unique<DataSheet>();
    if (auto s = doc->read(before_,kind_); !s) return status(std::move(s));
    sheet_ = std::move(doc);
    select(0);
    if (kind_ == Kind::Dialogue && paths_.size()>1) compare((file_+1)%paths_.size());
}
void DataStudio::select(std::size_t index) {
    selected_ = index;
    input_.install({},sheet_->cells[index].text());
    left_ = 0;
    typing_ = false;
}
void DataStudio::apply() {
    auto s = sheet_->edit(selected_,input_.text);
    if (!s) return status(std::move(s));
    dirty_ = true;
    auto valid = sheet_->refresh();
    select(selected_);
    status(std::move(valid));
}

Status DataStudio::save() {
    auto encoded = sheet_->encode();
    if (!encoded) return fail(encoded.error());
    auto& path = paths_[file_];
    if (kind_ == Kind::Save) {
        const auto dest = path.parent_path() / (path.stem().string()+".edited"+path.extension().string());
        if (path.extension() != ".json") {
            auto bytes=convertSave(root_,before_,*encoded);
            if (!bytes) return fail(bytes.error());
            if (auto s=createSaveFile(dest,*bytes); !s) return s;
            encoded=std::move(bytes);
        } else if (auto s = createDocumentFile(dest,*encoded); !s) return s;
        path = dest;
    } else {
        if (creating_) {
            std::error_code ec;
            if (std::filesystem::canonical(path.parent_path().parent_path(),ec)!=root_/"assets" || ec)
                return fail("Missing project assets folder");
            std::filesystem::create_directory(path.parent_path(),ec);
            if (ec || std::filesystem::canonical(path.parent_path(),ec)!=path.parent_path() || ec)
                return fail("Cannot create data folder");
        }
        std::vector<ProjectChange> batch{{path,before_,*encoded}};
        if (creating_) batch[0].kind = ProjectChange::Kind::Create;
        if (auto s = files_->commit(root_,batch); !s) return s;
    }
    before_ = std::move(*encoded);
    dirty_ = creating_ = false;
    return {};
}

void DataStudio::timeline(Surface& ui, int y, float dt) {
    auto& keys = sheet_->keys;
    if (keys.empty()) return;
    const int width = ui.width-238;
    if (width < 10) return;
    const unsigned end = std::max(1u,unsigned(std::ranges::max(keys,{},&SequenceKey::tick).tick));
    const unsigned span=std::min(65535u,std::max(120u,end+60));
    if (ui.button({12,y,80,24},running_?"Pause":"Preview",running_)) running_ = !running_;
    if (running_) {
        tick_+=dt*60;
        if (tick_>=end+1) {
            if (loop_) tick_=std::fmod(tick_,float(end+1));
            else { tick_=float(end); running_=false; }
        }
    }
    const Box bar{98,y,width,24};
    ui.fill(bar,Palette::field);
    if (ui.click(bar)) { tick_ = std::clamp((ui.mouse.x-bar.x)*span/bar.w,0.f,float(span)); running_=false; }
    const auto track = keys[sheet_->cells[selected_].index].track;
    for (auto& k : keys) if (k.track==track)
        ui.fill({bar.x+int(k.tick*float(width-3)/span),y+4,3,16},k.mode==2?Palette::warning:Palette::accent);
    ui.fill({bar.x+int(tick_*(width-2)/span),y,2,24},Palette::text);
    auto seq = Sequence(keys.data(),unsigned(keys.size()));
    const auto t = unsigned(tick_);
    std::string value = std::to_string(seq.sample(track,t));
    seq.events(track,t,t+1,[&](const auto& k){value="Event "+std::to_string(k.value);});
    ui.text({bar.x+width+6,y,126,24},std::to_string(t)+" / "+value,Palette::heading);
    if (ui.width<700 || ui.height<430) return;
    y+=30;
    const bool ready=!input_.dirty() && dragging_<0;
    if (ui.button({12,y,150,24},std::string(DataSheet::channels[channel_])+"  >",false,ready))
        channel_=(channel_+1)%std::size(DataSheet::channels);
    if (ui.button({166,y,25,24},"-",false,ready && target_)) --target_;
    ui.text({193,y,86,24},"Slot "+std::to_string(target_),Palette::heading);
    if (ui.button({280,y,25,24},"+",false,ready && target_<65535)) ++target_;
    auto focus=[&](std::size_t row){
        select(row*4+3);
        top_=int(row*4);
    };
    if (ui.button({310,y,85,24},"+ Track",false,ready)) {
        auto s=sheet_->addTrack(Cue(channel_),target_);
        if (s) {
            focus(keys.size()-1);
            lane_=int(sheet_->tracks.size())-1;
            dirty_=true;
        }
        status(std::move(s));
        return;
    }
    auto place=[&](std::size_t row,bool insert){
        auto id=keys[row].track;
        auto at=unsigned(tick_);
        auto s=sheet_->place(row,at,insert);
        if (s) {
            auto it=std::ranges::find_if(keys,[&](auto k){return k.tick==at && k.track==id;});
            if (it!=keys.end()) focus(it-keys.begin());
            dirty_=true;
        }
        status(std::move(s));
    };
    if (ui.button({400,y,80,24},"+ Key",false,ready)) { place(sheet_->cells[selected_].index,true); return; }
    if (ui.button({485,y,60,24},"Loop",loop_)) loop_=!loop_;
    if (ui.button({550,y,40,24},"<",false,tick_>=1)) { tick_=std::floor(tick_)-1; running_=false; }
    if (ui.button({595,y,40,24},">",false,tick_<span)) { tick_=std::floor(tick_)+1; running_=false; }
    if (ui.button({640,y,45,24},"|<")) { tick_=0; running_=false; }
    if (ui.width>=795 && ui.button({690,y,86,24},"Bind",false,ready)) {
        auto s=sheet_->bindTrack(sheet_->cells[selected_].index,Cue(channel_),target_);
        if (s) dirty_=true;
        status(std::move(s));
        return;
    }
    if (ui.width>=965 && ui.button({781,y,155,24},"Move key here",false,ready)) {
        place(sheet_->cells[selected_].index,false);
        return;
    }
    const Box lanes{12,y+29,ui.width-24,96};
    lane_=std::clamp(lane_+ui.scroll(lanes),0,std::max(0,int(sheet_->tracks.size())-4));
    auto pos=[&](float tick){return 215+int((ui.width-239)*tick/span);};
    auto scrub=[&]{
        tick_=std::clamp(std::round((ui.mouse.x-215)*span/(ui.width-239)),0.f,float(span));
        running_=false;
    };
    for (int i=0;i<4 && i+lane_<int(sheet_->tracks.size());++i) {
        auto b=sheet_->tracks[i+lane_];
        int yy=lanes.y+i*24;
        ui.fill({12,yy,lanes.w,23},track==b.track?Palette::selection:Palette::field);
        ui.text({17,yy,189,23},std::to_string(b.target)+" / "+std::string(DataSheet::channels[unsigned(b.channel)])+
                (b.discrete()?"":"   "+std::to_string(seq.sample(b.track,t))),Palette::text);
        auto start=std::ranges::lower_bound(keys,b.track,{},&SequenceKey::track);
        bool hit=ready && ui.click({12,yy,lanes.w,23});
        if (hit) {
            focus(start-keys.begin());
            target_=b.target;
            channel_=unsigned(b.channel);
            if (ui.mouse.x>=212) scrub();
        }
        for (auto k=start;k!=keys.end() && k->track==b.track;++k) {
            int x=pos(k->tick);
            ui.fill({x-3,yy+5,7,14},k->mode==2?Palette::warning:Palette::accent);
            if (hit && std::abs(ui.mouse.x-x)<=5) {
                dragging_=int(k-keys.begin());
                tick_=k->tick;
                focus(dragging_);
                hit=false;
            }
        }
        ui.fill({pos(tick_),yy,1,23},Palette::heading);
    }
    if (dragging_>=0) {
        if (unsigned(dragging_)>=keys.size()) { dragging_=-1; return; }
        if (ui.mouse.down && !ui.mouse.pressed) scrub();
        if (ui.mouse.released || (!ui.mouse.down && !ui.mouse.pressed)) {
            int row=std::exchange(dragging_,-1);
            if (unsigned(tick_)!=keys[row].tick) place(row,false);
        }
    }
}

void DataStudio::draw(Surface& ui, const std::vector<TextInput::Input>& events, Window* window, float dt) {
    ui.fill({0,0,ui.width,ui.height},Palette::background);
    const int w = ui.width-24, col = (w-96)/4;
    bool escape = window && window->isKeyPressed(Key::Escape);
    if (confirm_) {
        ui.text({12,30,w,26},"Discard unsaved changes?",Palette::warning);
        if (ui.button({12,65,90,25},"Discard")) active_ = false;
        if (ui.button({108,65,90,25},"Cancel") || escape) confirm_ = false;
        return;
    }
    const bool pending = typing_ && input_.dirty();
    if (escape && typing_) { select(selected_); return; }
    if (ui.button({ui.width-92,10,80,26},"Close") || escape) {
        if (dirty()) confirm_ = true;
        else active_ = false;
        return;
    }
    for (unsigned i=0;i<4;++i) if (ui.button({12+int(i)*col,10,col-4,26},tabs[i],i==unsigned(kind_),!dirty())) {
        list(Kind(i)); return;
    }
    const bool rows = kind_ == Kind::Table || kind_ == Kind::Sequence;
    if (ui.button({12,45,w/2-6,25},paths_.empty() ? "No files" : paths_[file_].filename().string()+"   >",
                   false,!dirty() && paths_.size()>1)) { load((file_+1)%paths_.size()); return; }
    if (rows && ui.button({12+w/2,45,85,25},"New",false,!dirty())) {
        const auto dir = root_ / folders[unsigned(kind_)];
        const auto path = dir / (kind_==Kind::Table?"Data.table.json":"Timeline.sequence.json");
        std::error_code ec;
        if (std::filesystem::exists(path,ec) || ec) return status(fail("Template already exists. Rename it first."));
        auto doc = std::make_unique<DataSheet>();
        auto example = kind_==Kind::Table ? R"([{"id":"row1","value":1}])" :
            R"([{"track":0,"tick":0,"value":0,"mode":1},{"track":0,"tick":60,"value":100,"mode":0}])";
        if (auto s = doc->read(example,kind_); !s) return status(std::move(s));
        paths_.push_back(path);
        file_ = paths_.size()-1;
        sheet_ = std::move(doc);
        before_.clear();
        select(0);
        dirty_ = creating_ = true;
        status({});
    }
    if (kind_==Kind::Dialogue && paths_.size()>1 && ui.button({12+w/2,45,w/2-142,25},
            paths_[peer_].filename().string()+"  >",false,!dirty())) {
        auto next = (peer_+1)%paths_.size();
        if (next==file_) next = (next+1)%paths_.size();
        compare(next);
    }
    if (ui.button({w-115,45,127,25},kind_==Kind::Save?"Save copy":"Save",false,
                  (dirty_ || kind_==Kind::Save) && !pending && sheet_))
        status(save(),"Saved " + paths_[file_].filename().string());
    ui.text({12,76,w,22}, message_.empty()?std::string(folders[unsigned(kind_)]):message_,
            error_?Palette::error:Palette::secondary);
    if (!sheet_) return;
    if (typing_) for (auto& e : events) {
        if (e.key.scancode==Key::Enter) { apply(); return; }
        if (!e.text.empty()) TextInput::insert(input_,e.text,true);
        else if (auto s=TextInput::edit(input_,e.key,window,true); !s) status(std::move(s));
    }
    const int y = ui.height-48;
    if (rows) {
        if (ui.button({12,104,110,24},"Duplicate",false,!input_.dirty()) ||
            ui.button({128,104,88,24},"Remove",false,!input_.dirty())) {
            auto s = sheet_->changeRow(selected_,ui.mouse.x>=128);
            if (!sheet_->cells.empty()) select(std::min(selected_,sheet_->cells.size()-1));
            dirty_ = true;
            status(std::move(s));
        }
        if (kind_==Kind::Sequence) {
            ui.text({224,104,w-344,24},"Mode 0 Hold    1 Linear    2 Event",Palette::secondary);
            if (ui.button({w-105,104,117,24},"Export C++",false,!dirty())) {
                auto dest = root_ / "build" / (paths_[file_].stem().string()+".hpp");
                status(createDocumentFile(dest,sheet_->rom()),"Saved build/"+dest.filename().string());
            }
            timeline(ui,135,dt);
        }
    }
    int begin = kind_==Kind::Sequence?(ui.width>=700 && ui.height>=430?326:167):rows?136:104;
    const int height = std::max(0,(y-begin-10)/24);
    top_=std::clamp(top_+ui.scroll({12,begin,w,height*24}),0,std::max(0,int(sheet_->cells.size())-height));
    for (int n=0;n<height && top_+n<int(sheet_->cells.size());++n) {
        auto i = unsigned(top_+n);
        const auto& c = sheet_->cells[i];
        const Box b{12,begin+n*24,w,23};
        if (ui.click(b) && !input_.dirty()) select(i);
        ui.fill(b,i==selected_?Palette::selection:Palette::field);
        ui.text({17,b.y,w/3-7,23},c.label,Palette::secondary);
        const bool side = kind_==Kind::Dialogue;
        auto it = source_.find(c.label);
        ui.text({17+w/3,b.y,(side?w/3:w*2/3)-7,23},c.text(),Palette::text);
        if (side) ui.text({17+2*w/3,b.y,w/3-7,23},it==source_.end()?"Missing":it->second,
                          it==source_.end()?Palette::warning:Palette::secondary);
    }
    typing_ = TextInput::field(ui,{12,y,w-180,28},input_,left_,typing_,"Value");
    if (ui.button({w-163,y,86,28},"Apply",false,input_.dirty())) apply();
    if (ui.button({w-70,y,82,28},"Revert",false,input_.dirty())) select(selected_);
}
}
