#pragma once
#include "AnimationControls.hpp"
#include "GraphViewport.hpp"

namespace Editor {
// Graph layout belongs to the workspace. The authored transition array keeps playback priority.
class AnimationGraph {
    struct Node { int x{}, y{}; };
    static constexpr int width = 146, height = 51;
    std::vector<Node> nodes_;
    GraphViewport view_;
    int drag_{-1}, offsetX_{}, offsetY_{};
    bool middle_{};
    int link_{-1}, selected_{-1};
    enum class Action { None, Auto, Reset, Cancel, Link, Play, Edit, Copy, Delete, Clip, Tree,
                        Start, End, Remove, Earlier, Later };
    GraphMenu<Action> menu_;
    Node insertion_{};
    static int index(Anim::Target target, unsigned clips) {
        return int(target.index + (target.tree ? clips : 0));
    }
    static Anim::Target target(unsigned i, unsigned clips) {
        return i<clips ? Anim::Target{i} : Anim::Target{i-clips,true};
    }
    bool wire(Surface& ui,Node from,Node to,unsigned color) {
        bool hit{};
        auto stroke = [&](int x,int y,int dx,int dy) {
            auto line = view_.project({x,y,dx,dy});
            hit |= graphStroke(ui,line,color);
        };
        int x = from.x+width, y = from.y+height/2;
        int end = to.x-10, row = to.y+height/2;
        if (end>x+14) {
            int mid = (x+end)/2;
            stroke(x,y,mid-x,2);
            stroke(mid,std::min(y,row),2,std::abs(row-y)+2);
            stroke(mid,row,end-mid+1,2);
        } else {
            int mid = to.y<from.y ? to.y+height+14 : to.y-14;
            stroke(x,y,16,2);
            stroke(x+16,std::min(y,mid),2,std::abs(mid-y)+2);
            stroke(end-8,mid,x+26-end,2);
            stroke(end-8,std::min(mid,row),2,std::abs(mid-row)+2);
            stroke(end-8,row,10,2);
        }
        ui.textWithFont(view_.project({end-3,row-11,14,22}),">",color,"",14*view_.scale,true);
        return hit;
    }
    void reset() {
        nodes_.clear();
        view_ = {};
        cancel();
    }
    void openMenu(Surface& ui, AnimationDocument& d, int hit, int x, int y) {
        const auto& asset = d.asset();
        const bool clips = asset.clips.size() < Anim::File::maxClips;
        menu_.open(ui);
        if (linking()) menu_.add("Cancel transition",Action::Cancel,true,"Esc");
        if (hit >= 0) {
            auto state = target(hit,unsigned(asset.clips.size()));
            if (state != d.player.target) d.select(state);
            menu_.add("Start transition",Action::Link,
                      nodes_.size()>1 && asset.transitions.size()<Anim::File::maxTransitions,{},hit);
            menu_.add("Play from start",Action::Play);
            menu_.add(state.tree ? "Edit blend tree" : "Edit clip",Action::Edit);
            if (!state.tree) {
                insertion_ = {nodes_[hit].x+24,nodes_[hit].y+height+12};
                menu_.add("Duplicate clip",Action::Copy,clips);
            }
            menu_.add(state.tree ? "Delete blend tree" : "Delete clip",Action::Delete,bool(d.canRemoveTarget()),{},hit);
        } else {
            insertion_ = {x-width/2,y-height/2};
            menu_.add("Add clip",Action::Clip,clips);
            menu_.add("Add blend tree",Action::Tree,asset.blends.size()<Anim::File::maxBlends);
            menu_.add("Auto layout",Action::Auto);
            menu_.add("Reset view",Action::Reset);
        }
    }
public:
    void cancel() { drag_=link_=-1; }
    bool linking() const { return link_>=0; }
    bool menuActive() const { return menu_.active(); }
    void edgeMenu(Surface& ui, const AnimationDocument& d, int edge, int& scroll) {
        scroll = selected_ = edge;
        menu_.open(ui);
        menu_.add("Play from source",Action::Start);
        menu_.add("Select destination",Action::End);
        menu_.add("Move earlier",Action::Earlier,edge>0);
        menu_.add("Move later",Action::Later,edge+1<int(d.asset().transitions.size()));
        menu_.add("Delete transition",Action::Remove);
    }
    static Status remove(AnimationDocument& d, int i) {
        return d.edit("Remove transition",[&](auto& a) { a.transitions.erase(a.transitions.begin()+i); });
    }
    void drawMenu(Surface& ui,const Window* window,AnimationDocument& d,AnimationControls& c,int& scroll) {
        auto choice = menu_.draw(ui,window);
        if (choice.action == Action::None) return;
        cancel();
        switch (choice.action) {
        case Action::Auto: reset(); break;
        case Action::Reset: view_ = {}; break;
        case Action::Link: link_ = choice.index; break;
        case Action::Play: d.seek(0); d.play(); break;
        case Action::Edit: d.machine = false; break;
        case Action::Delete:
            c.report(d.removeTarget());
            if (!c.failed) nodes_.erase(nodes_.begin()+choice.index);
            break;
        case Action::Clip: case Action::Tree: case Action::Copy: {
            c.report(choice.action == Action::Tree ? d.addTree() : d.addClip(choice.action == Action::Copy));
            if (!c.failed) {
                const int i = index(d.player.target,unsigned(d.asset().clips.size()));
                nodes_.insert(nodes_.begin()+i,insertion_);
            }
            break;
        }
        case Action::Start:
            d.select(d.asset().transitions[selected_].from);
            d.seek(0);
            d.play();
            break;
        case Action::End: d.select(d.asset().transitions[selected_].to); break;
        case Action::Earlier: case Action::Later: {
            const int next = selected_ + (choice.action == Action::Earlier ? -1 : 1);
            c.report(d.edit("Transition priority",[&](auto& a) {
                std::swap(a.transitions[selected_],a.transitions[next]);
            }));
            if (!c.failed) scroll = selected_ = next;
            break;
        }
        case Action::Remove:
            c.report(remove(d,selected_));
            selected_ = -1;
            break;
        default: break;
        }
    }
    void draw(Surface& ui,Box bounds,AnimationDocument& d,AnimationControls& c,unsigned input,int& scroll) {
        unsigned clips=unsigned(d.asset().clips.size()), count=clips+unsigned(d.asset().blends.size());
        if (nodes_.size()!=count) { cancel(); nodes_.clear(); }
        Box body{bounds.x,bounds.y+30,bounds.w,bounds.h-30};
        if (ui.button({bounds.x+7,bounds.y+3,55,22},"Auto")) reset();
        if (linking() && ui.button({bounds.x+66,bounds.y+3,60,22},"Cancel")) cancel();
        ui.text({bounds.x+133,bounds.y+3,bounds.w-138,22},linking() ?
            "Select a destination state" : "RMB menu    Wheel zoom    MMB pan    + to connect",Palette::secondary);
        if (nodes_.empty()) {
            const int columns=std::max(1,bounds.w/(width+80));
            for (int i=0;i<int(count);++i)
                nodes_.push_back({30+(i%columns)*(width+80),24+(i/columns)*(height+60)});
        }
        if (middle_ ? !(ui.gestures.held & MiddleButton) : !ui.mouse.down) drag_=-1;
        if (drag_==-1) view_.navigate(body,ui);
        const int px = int(ui.mouse.x), py = int(ui.mouse.y);
        auto startPan = [&](bool middle) {
            middle_=middle;
            drag_=-2;
            offsetX_=px-int(std::lround(view_.x));
            offsetY_=py-int(std::lround(view_.y));
        };
        if (ui.hover(body) && (ui.gestures.pressed & MiddleButton)) startPan(true);
        if (drag_==-2) {
            view_.x=std::clamp(px-offsetX_,-65536,65536);
            view_.y=std::clamp(py-offsetY_,-65536,65536);
        }
        ui.fill(body,Palette::background);
        ui.region(body,0,0,body.w,body.h,[&] {
            const int x=view_.units(ui.mouse.x-view_.x), y=view_.units(ui.mouse.y-view_.y);
            if (drag_>=0) nodes_[drag_] = {x-offsetX_,y-offsetY_};
            auto plus = [&](Node p) { return view_.project({p.x+width-29,p.y+13,25,24}); };
            int hit=-1;
            const bool context = graphContext(ui) && !c.field.active() && drag_==-1;
            for (int i=0;i<int(count);++i) {
                auto p=nodes_[i];
                if ((context || ui.mouse.pressed) && ui.hover(view_.project({p.x,p.y,width,height}))) hit=i;
            }
            auto& edges=d.asset().transitions;
            if (selected_>=int(edges.size())) selected_=-1;
            int edgeHit = -1;
            for (int i=0;i<int(edges.size());++i) {
                const auto& edge=edges[i];
                unsigned color = i==selected_ ? Palette::handle :
                                 edge.from==d.player.target ? Palette::focus : Palette::secondary;
                if (wire(ui,nodes_[index(edge.from,clips)],nodes_[index(edge.to,clips)],color)) edgeHit=i;
            }
            for (unsigned i=0;i<count;++i) {
                auto p=nodes_[i];
                auto t=target(i,clips);
                bool active=d.player.target==t;
                auto b=view_.project({p.x,p.y,width,height});
                ui.fill(b,active ? Palette::selection : Palette::section);
                ui.outline(b,link_==int(i) ? Palette::handle : active ? Palette::focus : Palette::border);
                const auto font=float(14*view_.scale);
                if (view_.scale>=.55) {
                    ui.textWithFont(view_.project({p.x+6,p.y+2,width-39,23}),d.name(t),Palette::text,"",font);
                    ui.textWithFont(view_.project({p.x+6,p.y+24,width-40,22}),
                                    (t.tree ? "Tree " : "Clip ")+std::to_string(t.index),Palette::secondary,"",font);
                }
                ui.button(plus(p),"",link_==int(i));
                ui.textWithFont(plus(p),"+",Palette::text,"",font,true);
                if (active) ui.fill(view_.project({p.x,p.y+height-3,int(width*d.player.time/d.duration()),3}),Palette::handle);
            }
            if (context) {
                if (hit<0 && edgeHit>=0) edgeMenu(ui,d,edgeHit,scroll);
                else openMenu(ui,d,hit,x,y);
            } else if (hit>=0) {
                auto p=nodes_[hit];
                if (linking() && link_!=hit) {
                    scroll=selected_=int(edges.size());
                    c.report(connect(d,target(link_,clips),target(hit,clips),input));
                    cancel();
                } else if (ui.click(plus(p)))
                    link_=link_==hit ? -1 : hit;
                else {
                    d.select(target(hit,clips));
                    drag_=hit;
                    middle_=false;
                    offsetX_=x-p.x;
                    offsetY_=y-p.y;
                }
            } else if (edgeHit>=0 && ui.mouse.pressed) scroll=selected_=edgeHit;
            else if (ui.mouse.pressed) {
                cancel();
                startPan(false);
            }
        });
    }

    static Status connect(AnimationDocument& d,Anim::Target from,Anim::Target to,unsigned input) {
        return d.edit("Transition",[&](auto& a) {
            a.transitions.push_back({from,to,Anim::Trigger::Above,input,.5f,d.fade});
        });
    }
};
}
