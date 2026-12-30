#pragma once
#include "AnimationControls.hpp"
#include "GraphInteraction.hpp"
#include "GraphViewport.hpp"

namespace Editor {
// Graph layout belongs to the workspace. The authored transition array keeps playback priority.
class AnimationGraph {
    struct Node { int x{}, y{}; };
    static constexpr int width = 146, height = 51;
    std::vector<Node> nodes_;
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
    int selected_{-1};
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
    Node position(int id) const {
        auto p = nodes_[id];
        if (move_.active() && selection_.contains(id)) {
            p.x += delta_.x;
            p.y += delta_.y;
        }
        return p;
    }
    Box card(int id) const {
        auto p = position(id);
        return view_.project({p.x,p.y,width,height});
    }
    Box plus(Node p) const { return view_.project({p.x+width-29,p.y+13,25,24}); }
    void moveSelection(const Surface& ui, Node cursor) {
        auto drop = move_.update(ui);
        if (drop == GraphDrop::Release || move_.moved())
            delta_ = {cursor.x-origin_.x,cursor.y-origin_.y};
        if (drop != GraphDrop::Release) return;
        for (int id : selection_.ids()) {
            nodes_[id].x += delta_.x;
            nodes_[id].y += delta_.y;
        }
    }
    void startEdge(const Surface& ui, const Anim::Transition& edge, int id, unsigned clips, Node mouse) {
        const int from=index(edge.from,clips), to=index(edge.to,clips);
        auto distance = [&](Node p, int offset) {
            const auto x = double(mouse.x) - p.x - offset, y = double(mouse.y) - p.y - height/2;
            return x*x + y*y;
        };
        link_.source = distance(nodes_[from],width) < distance(nodes_[to],0);
        link_.fixed = link_.source ? to : from;
        link_.edge = id;
        link_.drag.begin(ui);
    }
    void dropLink(AnimationDocument& d, AnimationControls& c, unsigned input, int& scroll, int hit) {
        const int id = link_.edge;
        const auto clips = unsigned(d.asset().clips.size());
        if (hit < 0) {
            if (id >= 0) {
                c.report(remove(d,id));
                if (!c.failed) selected_ = -1;
            }
        } else if (hit != link_.fixed) {
            const auto state = target(hit,clips);
            if (id < 0) {
                c.report(connect(d,target(link_.fixed,clips),state,input));
                if (!c.failed) scroll = selected_ = int(d.asset().transitions.size()) - 1;
            } else {
                // Edit in place only on a valid drop. Priority, condition and fade stay intact.
                const auto& edge = d.asset().transitions[id];
                if (state != (link_.source ? edge.from : edge.to))
                    c.report(d.edit("Reconnect transition",[&](auto& a) {
                        auto& e = a.transitions[id];
                        (link_.source ? e.from : e.to) = state;
                    }));
            }
        }
        revision_ = d.revision();
        link_ = {};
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
        const auto arrow = view_.project({end-3,row-11,14,22});
        ui.textWithFont(arrow,">",color,"",14*view_.scale,true);
        return hit || ui.hover(arrow);
    }
    int stateAt(const PointerState& mouse) const {
        if (mouse.inside)
            for (int i = int(nodes_.size()); i-- > 0;)
                if (card(i).contains(mouse.x,mouse.y)) return i;
        return -1;
    }
    int drawEdges(Surface& ui, const AnimationDocument& d, unsigned clips) {
        int hit = -1;
        const auto& edges = d.asset().transitions;
        for (int i=0; i<int(edges.size()); ++i) {
            if (i == link_.edge && link_.drag.moved() && !ui.mouse.released) continue;
            const auto& edge=edges[i];
            unsigned color = i==selected_ ? Palette::handle :
                             edge.from==d.player.target ? Palette::focus : Palette::secondary;
            if (wire(ui,position(index(edge.from,clips)),position(index(edge.to,clips)),color)) hit=i;
        }
        return hit;
    }
    void drawCards(Surface& ui, AnimationDocument& d, unsigned clips, int hit, Node cursor) {
        const bool preview = linking() && (!link_.drag.active() || link_.drag.moved());
        const int snap = preview && hit != link_.fixed ? hit : -1;
        if (preview) {
            auto loose = snap >= 0 ? nodes_[snap] : Node{cursor.x - (link_.source ? width : 0),cursor.y-height/2};
            auto fixed = nodes_[link_.fixed];
            if (link_.source) wire(ui,loose,fixed,Palette::handle);
            else wire(ui,fixed,loose,Palette::handle);
        }
        for (int i=0; i<int(nodes_.size()); ++i) {
            auto p=position(i);
            auto t=target(i,clips);
            const bool active=d.player.target==t, chosen=selection_.contains(i);
            const auto b=card(i);
            ui.fill(b,chosen ? Palette::selection : Palette::section);
            ui.outline(b,link_.fixed==i || snap==i ? Palette::handle :
                         chosen || active ? Palette::focus : Palette::border);
            const auto font=float(14*view_.scale);
            if (view_.scale>=.55) {
                ui.textWithFont(view_.project({p.x+6,p.y+2,width-39,23}),d.name(t),Palette::text,"",font);
                ui.textWithFont(view_.project({p.x+6,p.y+24,width-40,22}),
                                (t.tree ? "Tree " : "Clip ")+std::to_string(t.index),Palette::secondary,"",font);
            }
            ui.button(plus(p),"",link_.fixed==i);
            ui.textWithFont(plus(p),"+",Palette::text,"",font,true);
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
    void reset() {
        nodes_.clear();
        view_ = {};
        cancel();
        selection_.clear();
        selected_ = -1;
    }
    void destinationMenu(Surface& ui, const PointerState& drop, Node cursor, const AnimationDocument& d,
                         AnimationControls& c, unsigned input) {
        const auto& asset = d.asset();
        const auto source = target(link_.fixed,unsigned(asset.clips.size()));
        link_ = {};
        if (asset.transitions.size() >= Anim::File::maxTransitions) {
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
            selected_ = -1;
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
        if (selected_ < 0 || revision_ != d.revision()) return;
        c.report(remove(d,selected_));
        if (!c.failed) selected_ = -1;
    }
    bool menuActive() const { return menu_.active(); }
    void edgeMenu(Surface& ui, const AnimationDocument& d, int edge, int& scroll) {
        scroll = selected_ = edge;
        revision_ = d.revision();
        selection_.clear();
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
        case Action::Auto: reset(); break;
        case Action::Reset: view_ = {}; break;
        case Action::Link: link_.fixed = choice.index; break;
        case Action::Play: d.seek(0); d.play(); break;
        case Action::Edit: d.machine = false; break;
        case Action::Delete:
            c.report(d.removeTarget());
            if (!c.failed) {
                nodes_.erase(nodes_.begin()+choice.index);
                selection_.clear();
            }
            break;
        case Action::Clip: case Action::Tree: case Action::Copy: {
            c.report(choice.action == Action::Tree ? d.addTree(incoming) : d.addClip(choice.action == Action::Copy,incoming));
            if (!c.failed) {
                const int i = index(d.player.target,unsigned(d.asset().clips.size()));
                nodes_.insert(nodes_.begin()+i,insertion_);
                selection_.only(i);
                if (incoming) scroll = selected_ = int(d.asset().transitions.size())-1;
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
        revision_ = d.revision();
    }
    void draw(Surface& ui,Box bounds,AnimationDocument& d,AnimationControls& c,unsigned input,int& scroll) {
        unsigned clips=unsigned(d.asset().clips.size()), count=clips+unsigned(d.asset().blends.size());
        if (revision_ != d.revision() || nodes_.size()!=count) {
            cancel();
            selected_ = -1;
            revision_ = d.revision();
            if (nodes_.size()!=count) {
                nodes_.clear();
                selection_.clear();
            }
        }
        Box body{bounds.x,bounds.y+30,bounds.w,bounds.h-30};
        if (ui.button({bounds.x+7,bounds.y+3,55,22},"Auto")) reset();
        if (linking() && ui.button({bounds.x+66,bounds.y+3,60,22},"Cancel")) cancel();
        const int left = linking() ? 133 : 70;
        ui.text({bounds.x+left,bounds.y+3,bounds.w-left-5,22},
            link_.edge>=0 ? "Drop on a state to reconnect or empty space to detach" :
            linking() ? "Drop on a state or drag to empty space to create one" :
            "Drag to select    MMB pan    Drag + or a transition",Palette::secondary);
        if (nodes_.empty()) {
            const int columns=std::max(1,bounds.w/(width+80));
            for (int i=0;i<int(count);++i)
                nodes_.push_back({30+(i%columns)*(width+80),24+(i/columns)*(height+60)});
        }
        navigate(ui,body);
        ui.fill(body,Palette::background);
        ui.region(body,0,0,body.w,body.h,[&] {
            const auto mouse = GraphDrag::pointer(ui);
            const Node cursor{view_.units(mouse.x-view_.x),view_.units(mouse.y-view_.y)};
            const bool idle = !dragging() && !c.field.active();
            ui.mouse = mouse;
            if (move_.active()) moveSelection(ui,cursor);
            if (idle && ui.mouse.pressed) ui.mouse = GraphDrag::pressPointer(ui);
            const int hit = stateAt(ui.mouse);
            const int edge = drawEdges(ui,d,clips);
            if (idle && graphContext(ui)) {
                if (hit<0 && edge>=0) edgeMenu(ui,d,edge,scroll);
                else openMenu(ui,d,hit,cursor.x,cursor.y);
            } else if (idle && ui.mouse.pressed && ui.mouse.inside) {
                const Node press{view_.units(ui.mouse.x-view_.x),view_.units(ui.mouse.y-view_.y)};
                if (linking()) dropLink(d,c,input,scroll,hit);
                else if (hit>=0) {
                    selected_=-1;
                    if (ui.hover(plus(nodes_[hit]))) {
                        link_.fixed = hit;
                        link_.drag.begin(ui);
                    } else if (selection_.pick(hit,ui)) {
                        d.select(target(hit,clips));
                        origin_ = press;
                        delta_ = {};
                        move_.begin(ui);
                        ui.mouse = mouse;
                        moveSelection(ui,cursor);
                    }
                } else if (edge>=0) {
                    selection_.clear();
                    scroll = selected_ = edge;
                    startEdge(ui,d.asset().transitions[edge],edge,clips,press);
                } else {
                    selected_=-1;
                    selection_.begin(ui);
                }
            }
            ui.mouse = mouse;
            const int destination = stateAt(mouse);
            if (link_.drag.active()) {
                auto drop = link_.drag.update(ui);
                if (drop == GraphDrop::Release) {
                    if (destination < 0 && edge >= 0 && !mouse.pressed) link_ = {};
                    else if (destination < 0 && link_.edge < 0) destinationMenu(ui,mouse,cursor,d,c,input);
                    else dropLink(d,c,input,scroll,destination);
                }
                else if (drop == GraphDrop::Cancel || (drop == GraphDrop::Click && link_.edge >= 0))
                    link_ = {};
            }
            drawCards(ui,d,clips,destination,cursor);
            if (selection_.update(ui,[&](auto add){
                for (int i=0; i<int(count); ++i) add(i,card(i));
            }) && mouse.released && selection_.primary() >= 0) {
                const auto state=target(selection_.primary(),clips);
                if (state!=d.player.target) d.select(state);
            }
        });
    }

    static Status connect(AnimationDocument& d,Anim::Target from,Anim::Target to,unsigned input) {
        return d.edit("Transition",[&](auto& a) {
            a.transitions.push_back(transition(d,from,to,input));
        });
    }
};
}
