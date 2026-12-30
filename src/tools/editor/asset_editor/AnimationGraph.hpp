#pragma once
#include "AnimationControls.hpp"
#include "GraphInteraction.hpp"
#include "GraphViewport.hpp"

namespace Editor {
// Graph layout belongs to the workspace. The authored transition array keeps playback priority.
class AnimationGraph {
    using Node = AnimationLayout::Position;
    static constexpr int width = 146, height = 51;
    GraphViewport view_;
    GraphSelection selection_;
    GraphDrag move_;
    Node origin_{}, delta_{}, pan_{};
    bool panning_{};
    struct Link {
        int fixed{-1}, edge{-1};
        bool source{};
        GraphDrag drag;
    } link_;
    unsigned revision_{};
    enum class Action { None, Auto, Reset, Cancel, Link, Play, Edit, Copy, Delete, Clip, Tree,
                        Start, End, Remove, Earlier, Later };
    GraphMenu<Action> menu_;
    Node insertion_{};
    std::optional<Anim::Transition> incoming_;
    static int index(Anim::Target target, unsigned clips) {
        return int(target.index + (target.tree ? clips : 0));
    }
    static Anim::Target target(unsigned i, unsigned clips) {
        return i<clips ? Anim::Target{i} : Anim::Target{i-clips,true};
    }
    static Anim::Transition transition(const AnimationDocument& d,Anim::Target from,Anim::Target to,unsigned input) {
        return {from,to,Anim::Trigger::Above,input,.5f,d.fade};
    }
    Node position(const AnimationDocument& d, int id) const {
        auto p = d.layout.nodes[id];
        if (move_.active() && selection_.contains(id)) {
            p.x += delta_.x;
            p.y += delta_.y;
        }
        return p;
    }
    Box card(const AnimationDocument& d, int id) const {
        auto p = position(d,id);
        return view_.project({p.x,p.y,width,height});
    }
    Box plus(Node p) const { return view_.project({p.x+width-29,p.y+13,25,24}); }
    void moveSelection(const Surface& ui, AnimationDocument& d, Node cursor) {
        auto drop = move_.update(ui);
        if (drop == GraphDrop::Release || move_.moved())
            delta_ = {cursor.x-origin_.x,cursor.y-origin_.y};
        if (drop != GraphDrop::Release) return;
        for (int id : selection_.ids()) {
            d.layout.nodes[id].x += delta_.x;
            d.layout.nodes[id].y += delta_.y;
        }
    }
    void startEdge(const Surface& ui, const AnimationDocument& d, int id, unsigned clips, Node mouse) {
        const auto& edge = d.asset().transitions[id];
        const int from=index(edge.from,clips), to=index(edge.to,clips);
        auto distance = [&](Node p, int offset) {
            const auto x = double(mouse.x) - p.x - offset, y = double(mouse.y) - p.y - height/2;
            return x*x + y*y;
        };
        link_.source = distance(d.layout.nodes[from],width) < distance(d.layout.nodes[to],0);
        link_.fixed = link_.source ? to : from;
        link_.edge = id;
        link_.drag.begin(ui);
    }
    Anim::Transition candidate(const AnimationDocument& d, Anim::Target state, unsigned input) const {
        if (link_.edge<0) return transition(d,target(link_.fixed,unsigned(d.asset().clips.size())),state,input);
        auto edge=d.asset().transitions[link_.edge];
        (link_.source ? edge.from : edge.to) = state;
        return edge;
    }
    void dropLink(AnimationDocument& d, AnimationControls& c, unsigned input, int& scroll, int hit) {
        const int id = link_.edge;
        const auto clips = unsigned(d.asset().clips.size());
        if (hit < 0) {
            if (id >= 0) {
                c.report(remove(d,id));
                if (!c.failed) d.selectedTransition = -1;
            }
        } else if (hit != link_.fixed) {
            const auto state = target(hit,clips);
            if (id < 0) {
                c.report(d.connect(candidate(d,state,input)));
                if (!c.failed) scroll = d.selectedTransition = int(d.asset().transitions.size()) - 1;
            } else {
                // Edit in place only on a valid drop. Priority, condition and fade stay intact.
                const auto& edge = d.asset().transitions[id];
                if (state != (link_.source ? edge.from : edge.to))
                    c.report(d.replaceTransition(unsigned(id),candidate(d,state,input)));
            }
        }
        revision_ = d.revision();
        link_ = {};
    }
    struct Wire {
        Box lines[5], arrow;
        unsigned count{};
        bool contains(const PointerState& m) const {
            if (!m.inside) return false;
            if (arrow.contains(m.x,m.y)) return true;
            for (unsigned i=0;i<count;++i) {
                auto b=lines[i];
                if (Box{b.x-3,b.y-3,b.w+6,b.h+6}.contains(m.x,m.y)) return true;
            }
            return false;
        }
        void draw(Surface& ui,unsigned color,float font) const {
            for (unsigned i=0;i<count;++i) ui.fill(lines[i],color);
            ui.textWithFont(arrow,">",color,"",font,true);
        }
    };
    Wire wire(Node from,Node to) const {
        Wire route{};
        auto stroke = [&](int x,int y,int dx,int dy) {
            route.lines[route.count++] = view_.project({x,y,dx,dy});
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
        route.arrow = view_.project({end-3,row-11,14,22});
        return route;
    }
    int stateAt(const AnimationDocument& d, const PointerState& mouse) const {
        if (mouse.inside)
            for (int i = int(d.layout.nodes.size()); i-- > 0;)
                if (card(d,i).contains(mouse.x,mouse.y)) return i;
        return -1;
    }
    struct EdgeHit { int pressed{-1}; bool released{}; };
    EdgeHit drawEdges(Surface& ui, const AnimationDocument& d, unsigned clips, const PointerState& mouse) {
        EdgeHit hit;
        const auto& edges = d.asset().transitions;
        for (int i=0; i<int(edges.size()); ++i) {
            if (i == link_.edge && link_.drag.moved() && !ui.mouse.released) continue;
            const auto& edge=edges[i];
            unsigned color = i==d.selectedTransition ? Palette::handle :
                             edge.from==d.player.target ? Palette::focus : Palette::secondary;
            auto route = wire(position(d,index(edge.from,clips)),position(d,index(edge.to,clips)));
            route.draw(ui,color,float(14*view_.scale));
            if (route.contains(ui.mouse)) hit.pressed=i;
            if (mouse.released && route.contains(mouse)) hit.released=true;
        }
        return hit;
    }
    void drawCards(Surface& ui, AnimationDocument& d, unsigned clips, int hit, Node cursor, unsigned input) {
        const bool preview = linking() && (!link_.drag.active() || link_.drag.moved());
        const bool compatible = preview && hit >= 0 && hit != link_.fixed &&
                                !Anim::File::transitionError(d.asset(),candidate(d,target(hit,clips),input));
        const int snap = compatible ? hit : -1;
        if (preview) {
            auto loose = snap >= 0 ? d.layout.nodes[snap] : Node{cursor.x - (link_.source ? width : 0),cursor.y-height/2};
            auto fixed = d.layout.nodes[link_.fixed];
            const unsigned color = hit>=0 && !compatible ? Palette::error : Palette::handle;
            auto route = link_.source ? wire(loose,fixed) : wire(fixed,loose);
            route.draw(ui,color,float(14*view_.scale));
        }
        for (int i=0; i<int(d.layout.nodes.size()); ++i) {
            auto p=position(d,i);
            auto t=target(i,clips);
            const bool active=d.player.target==t, chosen=selection_.contains(i);
            const auto b=card(d,i);
            ui.fill(b,chosen ? Palette::selection : Palette::section);
            ui.outline(b,link_.fixed==i || snap==i ? Palette::handle :
                         chosen || active ? Palette::focus : Palette::border);
            const auto font=float(14*view_.scale);
            if (view_.scale>=.55) {
                ui.textWithFont(view_.project({p.x+6,p.y+2,width-39,23}),d.name(t),Palette::text,"",font);
                ui.textWithFont(view_.project({p.x+6,p.y+24,width-40,22}),
                                (t.tree ? "Tree " : "Clip ")+std::to_string(t.index),Palette::secondary,"",font);
            }
            const bool enabled=Anim::File::canAddTransition(d.asset());
            ui.button(plus(p),"",link_.fixed==i,enabled);
            ui.textWithFont(plus(p),"+",enabled ? Palette::text : Palette::disabled,"",font,true);
            if (active) ui.fill(view_.project({p.x,p.y+height-3,int(width*d.player.time/d.duration()),3}),Palette::handle);
        }
    }
    void navigate(Surface& ui, Box body) {
        if (!(ui.gestures.held & MiddleButton)) panning_ = false;
        if (!dragging()) {
            view_.navigate(body,ui);
            if (ui.hover(body) && (ui.gestures.pressed & MiddleButton)) {
                panning_ = true;
                pan_ = {int(std::lround(ui.mouse.x-view_.x)),int(std::lround(ui.mouse.y-view_.y))};
            }
        }
        if (panning_) {
            view_.x = std::clamp(double(ui.mouse.x)-pan_.x,-65536.,65536.);
            view_.y = std::clamp(double(ui.mouse.y)-pan_.y,-65536.,65536.);
        }
    }
    void reset(AnimationDocument& d) {
        d.layout = {};
        view_ = {};
        cancel();
        selection_.clear();
        d.selectedTransition = -1;
    }
    void destinationMenu(Surface& ui, const PointerState& drop, Node cursor, const AnimationDocument& d,
                         AnimationControls& c, unsigned input) {
        const auto& asset = d.asset();
        const auto source = target(link_.fixed,unsigned(asset.clips.size()));
        link_ = {};
        if (!Anim::File::canAddTransition(asset)) {
            c.report(fail("Transition limit reached"));
            return;
        }
        menu_.open(ui,drop);
        if (asset.clips.size() < Anim::File::maxClips) menu_.add("Create clip and connect",Action::Clip);
        if (asset.blends.size() < Anim::File::maxBlends) menu_.add("Create blend tree and connect",Action::Tree);
        if (menu_.empty()) {
            menu_.close();
            c.report(fail("State limit reached"));
            return;
        }
        insertion_ = {cursor.x-width/2,cursor.y-height/2};
        incoming_ = transition(d,source,{},input);
    }
    void openMenu(Surface& ui, AnimationDocument& d, int hit, int x, int y) {
        const auto& asset = d.asset();
        const bool clips = asset.clips.size() < Anim::File::maxClips;
        menu_.open(ui);
        if (linking()) menu_.add("Cancel transition",Action::Cancel,true,"Esc");
        if (hit >= 0) {
            if (!selection_.contains(hit)) selection_.only(hit);
            d.selectedTransition = -1;
            auto state = target(hit,unsigned(asset.clips.size()));
            if (state != d.player.target) d.select(state);
            menu_.add("Start transition",Action::Link,
                      d.layout.nodes.size()>1 && Anim::File::canAddTransition(asset),{},hit);
            menu_.add("Play from start",Action::Play);
            menu_.add(state.tree ? "Edit blend tree" : "Edit clip",Action::Edit);
            if (!state.tree) {
                insertion_ = {d.layout.nodes[hit].x+24,d.layout.nodes[hit].y+height+12};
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
    void cancel() {
        move_.cancel();
        selection_.cancel();
        link_ = {};
        menu_.close();
        incoming_.reset();
        panning_ = false;
    }
    bool linking() const { return link_.fixed >= 0; }
    bool dragging() const { return panning_ || move_.active() || selection_.active() || link_.drag.active(); }
    void deleteTransition(AnimationDocument& d, AnimationControls& c) {
        if (d.selectedTransition < 0 || revision_ != d.revision()) return;
        c.report(remove(d,d.selectedTransition));
        if (!c.failed) d.selectedTransition = -1;
    }
    bool menuActive() const { return menu_.active(); }
    void edgeMenu(Surface& ui, AnimationDocument& d, int edge, int& scroll) {
        scroll = d.selectedTransition = edge;
        revision_ = d.revision();
        selection_.clear();
        d.layout.selection.clear();
        menu_.open(ui);
        menu_.add("Play from source",Action::Start);
        menu_.add("Select destination",Action::End);
        menu_.add("Move earlier",Action::Earlier,edge>0);
        menu_.add("Move later",Action::Later,edge+1<int(d.asset().transitions.size()));
        menu_.add("Delete transition",Action::Remove);
    }
    static Status remove(AnimationDocument& d, int i) {
        if (i < 0 || i >= int(d.asset().transitions.size())) return fail("Select a transition");
        return d.edit("Remove transition",[&](auto& a) { a.transitions.erase(a.transitions.begin()+i); });
    }
    void drawMenu(Surface& ui,const Window* window,AnimationDocument& d,AnimationControls& c,int& scroll) {
        auto choice = menu_.draw(ui,window);
        if (choice.action == Action::None) {
            if (!menu_.active()) incoming_.reset();
            return;
        }
        const auto incoming = incoming_;
        cancel();
        if (revision_ != d.revision()) return;
        switch (choice.action) {
        case Action::Auto: reset(d); break;
        case Action::Reset: view_ = {}; break;
        case Action::Link: link_.fixed = choice.index; break;
        case Action::Play: d.seek(0); d.play(); break;
        case Action::Edit: d.machine = false; break;
        case Action::Delete:
            c.report(d.removeTarget());
            if (!c.failed) selection_.clear();
            break;
        case Action::Clip: case Action::Tree: case Action::Copy: {
            c.report(choice.action == Action::Tree ? d.addTree(incoming) : d.addClip(choice.action == Action::Copy,incoming));
            if (!c.failed) {
                const int i = index(d.player.target,unsigned(d.asset().clips.size()));
                d.layout.nodes[i] = insertion_;
                selection_.only(i);
                if (incoming) scroll = d.selectedTransition = int(d.asset().transitions.size())-1;
            }
            break;
        }
        case Action::Start:
            d.select(d.asset().transitions[d.selectedTransition].from);
            d.seek(0);
            d.play();
            break;
        case Action::End: d.select(d.asset().transitions[d.selectedTransition].to); break;
        case Action::Earlier: case Action::Later: {
            const int next = d.selectedTransition + (choice.action == Action::Earlier ? -1 : 1);
            c.report(d.edit("Transition priority",[&](auto& a) {
                std::swap(a.transitions[d.selectedTransition],a.transitions[next]);
            }));
            if (!c.failed) scroll = d.selectedTransition = next;
            break;
        }
        case Action::Remove:
            c.report(remove(d,d.selectedTransition));
            d.selectedTransition = -1;
            break;
        default: break;
        }
        revision_ = d.revision();
    }
    void draw(Surface& ui,Box bounds,AnimationDocument& d,AnimationControls& c,unsigned input,int& scroll) {
        unsigned clips=unsigned(d.asset().clips.size()), count=clips+unsigned(d.asset().blends.size());
        if (revision_ != d.revision()) {
            cancel();
            revision_ = d.revision();
            selection_.restore(d.layout.selection);
        }
        Box body{bounds.x,bounds.y+30,bounds.w,bounds.h-30};
        if (ui.button({bounds.x+7,bounds.y+3,55,22},"Auto")) reset(d);
        if (linking() && ui.button({bounds.x+66,bounds.y+3,60,22},"Cancel")) cancel();
        const int left = linking() ? 133 : 70;
        ui.text({bounds.x+left,bounds.y+3,bounds.w-left-5,22},
            link_.edge>=0 ? "Drop on a state to reconnect or empty space to detach" :
            linking() ? "Drop on a state or drag to empty space to create one" :
            "Drag to select    MMB pan    Drag + or a transition",Palette::secondary);
        d.layout.nodes.resize(count);
        const int columns=std::max(1,bounds.w/(width+80));
        for (int i=0;i<int(count);++i)
            if (!d.layout.nodes[i].placed)
                d.layout.nodes[i]={30+(i%columns)*(width+80),24+(i/columns)*(height+60)};
        navigate(ui,body);
        ui.fill(body,Palette::background);
        ui.region(body,0,0,body.w,body.h,[&] {
            const auto mouse = GraphDrag::pointer(ui);
            const Node cursor{view_.units(mouse.x-view_.x),view_.units(mouse.y-view_.y)};
            const bool idle = !dragging() && !c.field.active();
            ui.mouse = mouse;
            if (move_.active()) moveSelection(ui,d,cursor);
            if (idle && ui.mouse.pressed) ui.mouse = GraphDrag::pressPointer(ui);
            const int hit = stateAt(d,ui.mouse);
            const auto wires = drawEdges(ui,d,clips,mouse);
            const int edge = wires.pressed;
            if (idle && graphContext(ui)) {
                if (hit<0 && edge>=0) edgeMenu(ui,d,edge,scroll);
                else openMenu(ui,d,hit,cursor.x,cursor.y);
            } else if (idle && ui.mouse.pressed && ui.mouse.inside) {
                const Node press{view_.units(ui.mouse.x-view_.x),view_.units(ui.mouse.y-view_.y)};
                if (linking()) dropLink(d,c,input,scroll,hit);
                else if (hit>=0) {
                    d.selectedTransition=-1;
                    if (ui.hover(plus(d.layout.nodes[hit]))) {
                        if (Anim::File::canAddTransition(d.asset())) {
                            link_.fixed = hit;
                            link_.drag.begin(ui);
                        }
                    } else if (selection_.pick(hit,ui)) {
                        d.select(target(hit,clips));
                        origin_ = press;
                        delta_ = {};
                        move_.begin(ui);
                        ui.mouse = mouse;
                        moveSelection(ui,d,cursor);
                    }
                } else if (edge>=0) {
                    selection_.clear();
                    scroll = d.selectedTransition = edge;
                    startEdge(ui,d,edge,clips,press);
                } else {
                    d.selectedTransition=-1;
                    selection_.begin(ui);
                }
            }
            ui.mouse = mouse;
            const int destination = stateAt(d,mouse);
            if (link_.drag.active()) {
                auto drop = link_.drag.update(ui);
                if (drop == GraphDrop::Release) {
                    if (destination < 0 && wires.released) link_ = {};
                    else if (destination < 0 && link_.edge < 0) destinationMenu(ui,mouse,cursor,d,c,input);
                    else dropLink(d,c,input,scroll,destination);
                }
                else if (drop == GraphDrop::Cancel || (drop == GraphDrop::Click && link_.edge >= 0))
                    link_ = {};
            }
            drawCards(ui,d,clips,destination,cursor,input);
            if (selection_.update(ui,[&](auto add){
                for (int i=0; i<int(count); ++i) add(i,card(d,i));
            }) && mouse.released && selection_.primary() >= 0) {
                const auto state=target(selection_.primary(),clips);
                if (state!=d.player.target) d.select(state);
            }
            if (!selection_.active() && (mouse.pressed || mouse.released || (ui.gestures.pressed & RightButton)))
                d.layout.selection = selection_.ids();
        });
    }

    static Status connect(AnimationDocument& d,Anim::Target from,Anim::Target to,unsigned input) {
        return d.connect(transition(d,from,to,input));
    }
};
}
