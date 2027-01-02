#pragma once
#include "RetroAtlas.hpp"
#include "EditorProject.hpp"
#include "RetroPatterns.hpp"
#include "Surface.hpp"
#include <atomic>
#include <thread>

namespace Editor {
class RetroPanel {
    using Path = std::filesystem::path;
    RetroPatterns patterns_;
    unsigned scene_{}, tile_{1}, index_{1};
    const Path& root_;
    const AssetAudit& audit_;
    std::vector<AssetAudit::Key> sources_{AssetAudit::none};
    unsigned group_{}, selected_{};
    int offset_{};
    RetroAtlas atlas_;
    std::atomic<bool> ready_{true};
    std::jthread task_;

    static unsigned rgb(unsigned word) {
        auto channel = [&](unsigned shift) { return ((word >> shift) & 7) * 255 / 7; };
        return channel(1) << 16 | channel(5) << 8 | channel(9);
    }
    void load(unsigned scene, std::string& notice) {
        RetroPatterns next;
        auto result = next.load(root_, audit_.patterns[scene]);
        notice = result ? "" : result.error();
        patterns_ = std::move(next);
        scene_ = scene;
        index_ = 1;
        tile_ = 1;
    }
    void pack() {
        atlas_ = {};
        selected_ = 0;
        offset_ = 0;
        ready_.store(false,std::memory_order_relaxed);
        task_ = std::jthread([this,key=sources_[group_]](std::stop_token stop) {
            atlas_.build(root_,audit_,key,stop);
            ready_.store(true,std::memory_order_release);
        });
    }
    static unsigned ink(unsigned index) {
        constexpr unsigned colors[]{0x739ec5,0xd39757,0x739782,0xc78475,0x9686c5,0x579eab};
        return colors[index % std::size(colors)];
    }
    static Box map(Box box, int x, int y, int w, int h) {
        return {box.x+x*box.w/1024, box.y+y*box.h/512, std::max(1,(x+w)*box.w/1024-x*box.w/1024),
                std::max(1,(y+h)*box.h/512-y*box.h/512)};
    }
    void vram(Surface& ui, Box box) {
        ui.fill(box,Palette::field);
        auto area = [&](int x,int y,int w,int h,unsigned color,std::string_view title) {
            auto rect = map(box,x,y,w,h);
            ui.fill({rect.x,rect.y,rect.w-1,rect.h-1},color);
            ui.text(rect,title,Palette::secondary,true);
        };
        area(0,0,320,240,0x403738,"Draw");
        area(0,240,320,240,0x4b3c37,"Display");
        for (int p=0;p<4;++p)
            area(320+(p%2)*256,(p/2)*256,256,256,0x322d28,p==3?"Reserved":"P"+std::to_string(p));
        for (unsigned i=0;i<atlas_.items.size();++i) {
            auto& item = atlas_.items[i];
            if (!item.error.empty()) continue;
            auto [page,region] = item.region;
            auto r = map(box,int(320+page%2*256+region.u), int(page/2*256+region.v),region.w,region.h);
            ui.fill(r,i==selected_?Palette::focus:ink(i));
            if (ui.click(r)) { selected_=i; offset_=int(i); }
        }
    }
public:
    RetroPanel(const Path& root,const AssetAudit& audit) : root_(root),audit_(audit) {
        for (auto i : audit.sizes) {
            const auto& path = audit.files[i].path;
            if (path.starts_with("assets/scenes/") && path.ends_with(".json")) sources_.push_back(i);
        }
        for (auto i : audit.sizes) {
            auto& file = audit.files[i];
            if (file.path.ends_with(".mat") || RetroAtlas::supported(file.path)) sources_.push_back(i);
        }
    }
    bool dirty() const { return patterns_.dirty(); }
    void megaDrive(Surface& ui, Box b, std::string& notice) {
        if (audit_.patterns.empty()) {
            ui.text(b,"Rebuild a Mega Drive 2D scene with the current SDK to edit its .mdtiles",Palette::secondary,true);
            return;
        }
        if (b.w<530 || b.h<290) { ui.text(b,"Enlarge this window to edit tiles",Palette::secondary,true); return; }
        const int x=b.x,y=b.y,w=b.w;
        if (ui.button({x,y,110,26},"Open / Next",false,!dirty())) {
            load(patterns_.data.tiles.empty() ? scene_ : unsigned((scene_+1)%audit_.patterns.size()),notice);
        }
        ui.text({x+118,y,w-418,26},audit_.patterns[scene_].lexically_relative(root_/"build").generic_string()+
                (dirty()?" *":""),Palette::heading);
        if (ui.button({x+w-288,y,70,26},"Undo",false,dirty())) patterns_.undo();
        if (ui.button({x+w-213,y,86,26},"Discard",false,dirty())) { patterns_.discard(); notice.clear(); }
        if (ui.button({x+w-122,y,122,26},"Save override",false,dirty())) {
            auto s=patterns_.save(&project.files());
            notice=s?"Saved to retro/. Rebuild the cartridge to apply.":s.error();
        }
        auto& data = patterns_.data;
        if (data.tiles.empty()) {
            ui.text({x,y+56,w,28},"Open a scene to edit shared 8 x 8 tiles and CRAM colors.",Palette::secondary,true);
            return;
        }
        const int side = std::clamp((b.h-106)/8,18,34);
        const int left=x+8*side+18, span=w-8*side-18;
        auto tile=[&](int n) {
            tile_=unsigned(std::clamp(int(tile_)+n,1,std::max(1,int(data.tiles.size())-1)));
        };
        if (data.tiles.size()>1) {
            for (int i=0;i<8;++i) for (int j=0;j<8;++j) {
                Box point{x+i*side,y+40+j*side,side-1,side-1};
                auto pen = data.pixel(tile_,i,j);
                ui.fill(point,pen?rgb(data.colors[(index_&~15u)+pen]):(i+j)%2?0x292929:0x404040);
                if (ui.click(point)) patterns_.paint(tile_,i,j,index_%16);
            }
            int base=y+8*side+47;
            if (ui.button({x,base,46,24},"-16")) tile(-16);
            if (ui.button({x+50,base,34,24},"-")) tile(-1);
            if (ui.button({x+88,base,34,24},"+")) tile(1);
            if (ui.button({x+126,base,46,24},"+16")) tile(16);
            tile(ui.scroll({x,y+40,8*side,8*side}));
            ui.text({x,base+25,8*side+10,24},"Tile "+std::to_string(tile_)+" / "+std::to_string(data.tiles.size()-1));
        } else ui.text({x,y+40,8*side,24},"Blank pattern only",Palette::muted);
        int step=std::min(28,span/16);
        for (unsigned i=0;i<data.colors.size();++i) {
            Box c{left+int(i%16)*step,y+40+int(i/16)*step,step-1,step-1};
            if (index_==i) ui.fill(c,Palette::focus);
            ui.fill({c.x+2,c.y+2,c.w-4,c.h-4},rgb(data.colors[i]));
            if (ui.click(c)) index_=i;
        }
        int top=y+46+int(data.colors.size()/16)*step;
        ui.text({left,top,span,22},"Bank "+std::to_string(index_/16)+"   /   "+(index_%16?
            "Color "+std::to_string(index_%16):"Transparent pen"),Palette::heading);
        for (int j=0;j<3;++j) {
            unsigned shift=1+4*j;
            int v=(data.colors[index_]>>shift)&7;
            int pos=top+26+j*30;
            ui.text({left,pos,55,24},std::string(1,"RGB"[j])+"  "+std::to_string(v));
            for (int i=0;i<8;++i) {
                Box button{left+56+i*step,pos,step-2,24};
                auto color=(data.colors[index_]&~(7u<<shift))|(unsigned(i)<<shift);
                if (i==v) ui.fill(button,Palette::heading);
                ui.fill({button.x+2,pos+2,button.w-4,20},rgb(color));
                if (ui.click(button)) patterns_.color(index_,color);
            }
        }
        if (b.y+b.h>top+148)
            ui.text({left,top+120,span,24},"A pattern changes every cell sharing it.",Palette::muted);
    }
    void playStation(Surface& ui, Box b, std::string& notice) {
        if (b.w<500 || b.h<212) { ui.text(b,"Enlarge this window to inspect VRAM",Palette::secondary,true); return; }
        int x=b.x,y=b.y,w=b.w;
        if (!ready_.load(std::memory_order_acquire)) {
            ui.text(b,"Packing PS1 texture pages...",Palette::heading,true);
            return;
        }
        auto change = [&](int n) {
            group_ = unsigned(std::clamp(int(group_)+n,0,int(sources_.size()-1)));
            atlas_={};
            notice.clear();
        };
        if (ui.button({x,y,34,26},"<",false,group_>0)) change(-1);
        if (ui.button({x+38,y,34,26},">",false,group_+1<sources_.size())) change(1);
        auto key=sources_[group_];
        Box selector{x+78,y,w-298,26};
        ui.text(selector,key==AssetAudit::none?"All images":audit_.files[key].path,Palette::heading);
        if (auto step=ui.scroll(selector)) change(step);
        if (ui.button({x+w-216,y,90,26},"Pack")) { notice.clear(); pack(); return; }
        if (ui.button({x+w-120,y,120,26},"Export C++",false,atlas_.bytes() && !atlas_.failures)) {
            namespace fs=std::filesystem;
            std::error_code ec;
            auto dir=root_/"build";
            fs::create_directory(dir,ec);
            if (ec || !fs::is_directory(fs::symlink_status(dir,ec))) notice="Cannot write to project build directory";
            else {
                auto s=atlas_.save(dir/"ProjectAtlas.hpp");
                notice=s?"Saved build/ProjectAtlas.hpp":s.error();
            }
        }
        int width=std::min(w/2,(b.h-98)*2);
        vram(ui,{x,y+40,width,width/2});
        ui.text({x,y+44+width/2,width,23},"1024 x 512   /   16 bpp   /   "+std::to_string(atlas_.bytes()/1024)+" KiB packed");
        ui.text({x,y+68+width/2,width,23},std::to_string(atlas_.occupied*100/(256*256*3))+
                "% of 3 pages used   /   "+std::to_string(atlas_.failures)+" skipped",atlas_.failures?Palette::warning:Palette::secondary);
        auto& items=atlas_.items;
        if (items.empty()) {
            ui.text({x+width+14,y+40,w-width-14,60},atlas_.atlas?"No images in this set":"Choose a source and click Pack",Palette::secondary);
            return;
        }
        Box list{x+width+14,y+40,w-width-14,b.h-40};
        int count=list.h/48;
        offset_=std::clamp(offset_+ui.scroll(list),0,std::max(0,int(items.size())-count));
        for (int i=offset_;i<offset_+count && i<int(items.size());++i) {
            auto& item = items[i];
            Box row{list.x,list.y+(i-offset_)*48,list.w,46};
            ui.fill(row,unsigned(i)==selected_?Palette::hover:Palette::surface);
            if (ui.click(row)) selected_=unsigned(i);
            auto& r=item.region;
            ui.fill({row.x,row.y,4,46},item.error.empty()?ink(i):Palette::error);
            ui.text({row.x+8,row.y,row.w-10,23},item.name);
            ui.text({row.x+8,row.y+22,row.w-10,22},item.error.empty()?
                "P"+std::to_string(r.page)+"    "+std::to_string(r.area.u)+", "+std::to_string(r.area.v)+
                "    "+std::to_string(item.w)+" x "+std::to_string(item.h):item.error,Palette::secondary);
        }
    }
};
}
