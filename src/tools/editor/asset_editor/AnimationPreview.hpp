#pragma once
#include "AnimationDocument.hpp"
#include "Surface.hpp"

namespace Editor {
class AnimationPreview {
    struct Point { float x,y; };
    float zoom_{1}, yaw_{-30}, pitch_{22}, panX_{}, panY_{};
    Point start_{}, pivot_{};
    float old_{};
    bool rotating_{}, framing_{true};
    static void mark(Surface& ui, Box area, Point p, int size, unsigned color) {
        if (p.x >= area.x+size/2 && p.y >= area.y+size/2 &&
            p.x < area.x+area.w-size/2 && p.y < area.y+area.h-size/2)
            ui.fill({int(p.x)-size/2,int(p.y)-size/2,size,size},color);
    }
    static void line(Surface& ui, Box area, Point a, Point b, int size, unsigned color, unsigned& budget) {
        float dx = b.x-a.x, dy = b.y-a.y;
        float dist = std::max(std::abs(dx),std::abs(dy));
        if (!(dist >= 0 && dist < 1e7f) || !budget) return;
        int count = std::min(72, int(dist / size)+1);
        for (int n = 0; n <= count && budget; ++n,--budget)
            mark(ui,area,{a.x + dx*n/count,a.y + dy*n/count},size,color);
    }
    static float distance(Point a, Point b, Point mouse) {
        float dx = b.x-a.x, dy = b.y-a.y;
        float t = std::clamp(((mouse.x-a.x)*dx+(mouse.y-a.y)*dy)/std::max(.01f,dx*dx+dy*dy),0.f,1.f);
        return std::hypot(mouse.x-a.x-t*dx,mouse.y-a.y-t*dy);
    }
    float angle(Point p) const {
        auto angle = [&](Point point) {return std::atan2(pivot_.y-point.y,point.x-pivot_.x);};
        return old_+std::remainder((angle(p)-angle(start_))*57.295779513f,360.f);
    }
  public:
    bool ik{};
    bool dragging() const { return rotating_; }
    void cancel() { rotating_ = false; }
    void reset() { *this = {}; }
    void fit() { framing_ = true; }
    Status draw(Surface& ui, Box b, AnimationDocument& doc) {
        auto& asset = doc.asset();
        if (b.w < 120 || b.h < 95) return {};
        if (auto wheel = ui.zoomSteps(b)) zoom_ = std::clamp(zoom_*std::pow(1.15f,wheel),1e-6f,1000.f);
        if (ui.hover(b) && !rotating_) {
            if (ui.gestures.held & MiddleButton) {
                panX_ += ui.gestures.relativeX;
                panY_ += ui.gestures.relativeY;
            } else if (asset.spatial && (ui.gestures.held & RightButton)) {
                yaw_ += ui.gestures.relativeX*.55f;
                pitch_ = std::clamp(pitch_+ui.gestures.relativeY*.55f,-89.f,89.f);
            }
        }
        auto view = asset.spatial ? Anim::Matrix::from(Transform{.rotation={pitch_,yaw_,0}}) : Anim::Matrix{};
        if (framing_) {
            framing_ = false;
            Vec3 lo = view.point(doc.pose.front().world.origin), hi = lo;
            auto extend = [&](Vec3 p) {
                auto v = view.point(p);
                lo.x = std::min(lo.x,v.x);
                hi.x = std::max(hi.x,v.x);
                lo.y = std::min(lo.y,v.y);
                hi.y = std::max(hi.y,v.y);
            };
            for (unsigned i = 0; i < doc.pose.size(); ++i) {
                extend(doc.pose[i].world.origin);
                extend(doc.pose[i].world.point({asset.bones[i].length,0,0}));
            }
            float extent = std::max({.01f,hi.x-lo.x,hi.y-lo.y});
            zoom_ = std::clamp(2.35f/extent,1e-6f,1000.f);
            const float factor = std::min(b.w,b.h)*zoom_*.125f;
            panX_ = -(hi.x+lo.x)*factor;
            panY_ = (hi.y+lo.y)*factor;
        }
        const float step = std::min(b.w,b.h)*zoom_*.25f;
        Point origin{b.x+b.w*.5f+panX_,b.y+b.h*.5f+panY_};
        auto project = [&](Vec3 p) {
            auto q = view.point(p);
            return Point{origin.x+step*q.x,origin.y-step*q.y};
        };
        auto joint = [&](unsigned i){return project(doc.pose[i].world.origin);};
        auto tip = [&](unsigned i){return project(doc.pose[i].world.point({asset.bones[i].length,0,0}));};
        ui.fill(b,Palette::inset);
        auto gap = step;
        while (gap < 28) gap *= 2;
        while (gap > 72) gap *= .5f;
        for (float x = std::fmod(origin.x-b.x,gap); x < b.w; x += gap)
            if (x >= 0) ui.fill({b.x+int(x),b.y,1,b.h},Palette::surface);
        for (float y = std::fmod(origin.y-b.y,gap); y < b.h; y += gap)
            if (y >= 0) ui.fill({b.x,b.y+int(y),b.w,1},Palette::surface);
        if (origin.x >= b.x && origin.x < b.x+b.w) ui.fill({int(origin.x),b.y,1,b.h},Palette::divider);
        if (origin.y >= b.y && origin.y < b.y+b.h) ui.fill({b.x,int(origin.y),b.w,1},Palette::divider);
        Point mouse{ui.mouse.x,ui.mouse.y};
        if (doc.tree() || doc.rest || doc.machine) ik = false;
        if (ui.click(b)) {
            float best = 10;
            int picked = -1;
            for (unsigned i = 0; i < doc.pose.size(); ++i) {
                float dist = distance(joint(i),tip(i),mouse);
                if (dist <= best) {
                    best = dist;
                    picked = int(i);
                }
            }
            if (ik) {
                doc.seek(doc.player.time);
                rotating_ = true;
            } else if (picked >= 0) {
                doc.bone = unsigned(picked);
                doc.channel = Anim::Channel::Roll;
                doc.seek(doc.player.time);
                pivot_ = joint(doc.bone);
                old_ = doc.pose[doc.bone].local.rotation.z;
                start_ = mouse;
                rotating_ = (doc.rest || !doc.tree()) && std::hypot(mouse.x-pivot_.x,mouse.y-pivot_.y) > 6;
            }
        }
        if (rotating_ && ik) {
            const auto index = doc.bone;
            auto p = view.point(doc.pose[index].world.point({asset.bones[index].length,0,0}));
            Vec3 goal{};
            if (!view.local({(mouse.x-origin.x)/step,(origin.y-mouse.y)/step,p.z},goal) ||
                !Anim::IK{index,2,12,goal}.solve(asset,doc.pose)) {
                cancel();
                return fail("Cannot solve IK on a singular pose");
            }
            if (!ui.mouse.down || ui.mouse.released) {
                cancel();
                return doc.edit("IK target",[&](auto& a) {
                    int i = int(index);
                    for (int level=0; level<2 && i>=0; ++level,i=a.bones[i].parent) {
                        auto& clip = a.clips[doc.player.target.index];
                        auto r = doc.pose[i].local.rotation;
                        if (a.spatial) {
                            doc.put(clip,unsigned(i),Anim::Channel::Pitch,doc.player.time,r.x);
                            doc.put(clip,unsigned(i),Anim::Channel::Yaw,doc.player.time,r.y);
                        }
                        doc.put(clip,unsigned(i),Anim::Channel::Roll,doc.player.time,r.z);
                    }
                });
            }
        } else if (rotating_) {
            if (ui.mouse.released && ui.mouse.hasEdgePositions) mouse = {ui.mouse.releaseX,ui.mouse.releaseY};
            auto z = angle(mouse);
            if (ui.gestures.shift) z = std::round(z/15)*15;
            if (!ui.mouse.down || ui.mouse.released) {
                cancel();
                if (std::abs(old_-z) > .05f) {
                    if (!doc.rest) return doc.set(z);
                    return doc.edit("Bind angle",[&](auto& a){a.bones[doc.bone].bind.rotation.z = z;});
                }
            } else {
                doc.pose[doc.bone].local.rotation.z = z;
                Anim::compose(asset,doc.pose);
            }
        }
        unsigned budget = 620;
        if (!doc.rest && (!asset.feet.empty() || !asset.bodies.empty())) {
            auto plane=[&](Vec3 p) {
                doc.ground(p,0,p.y);
                return project(p);
            };
            auto center=doc.pose[doc.bone].world.origin;
            float half=b.w/(2*step);
            unsigned guide=240;
            line(ui,b,plane({center.x-half,0,center.z}),plane({center.x+half,0,center.z}),3,Palette::muted,guide);
            for (const auto& foot : asset.feet) {
                Vec3 sole=doc.pose[foot.bone].world.point({asset.bones[foot.bone].length,0,0});
                auto surface=plane(sole);
                line(ui,b,tip(foot.bone),surface,2,Palette::secondary,guide);
                mark(ui,b,surface,9,Palette::success);
            }
            for (const auto& body : asset.bodies) mark(ui,b,tip(body.bone),11,Palette::focus);
        }
        auto paint = [&](unsigned i) {
            auto a = joint(i), end = tip(i);
            auto parent = asset.bones[i].parent;
            unsigned color = i == doc.bone ? Palette::activeHandle : Palette::secondary;
            if (parent >= 0) line(ui,b,tip(parent),a,2,Palette::muted,budget);
            line(ui,b,a,end,i == doc.bone ? 6 : 4,color,budget);
            mark(ui,b,a,11,color);
            mark(ui,b,a,5,Palette::inset);
            mark(ui,b,end,7,color);
        };
        paint(doc.bone);
        for (unsigned i = 0; i < doc.pose.size(); ++i)
            if (i != doc.bone) paint(i);
        if (asset.spatial) {
            Point centre{float(b.x+b.w-35),float(b.y+36)};
            for (unsigned i = 0; i < 3; ++i) {
                auto dir = i == 0 ? view.x : i == 1 ? view.y : view.z;
                Point p{centre.x+dir.x*24,centre.y-dir.y*24};
                line(ui,b,centre,p,2,Palette::axisX+i,budget);
                mark(ui,b,p,5,Palette::axisX+i);
            }
        }
        ui.text({b.x+10,b.y+5,b.w-82,18},asset.bones[doc.bone].name,Palette::heading);
        ui.text({b.x+10,b.y+b.h-24,b.w-18,18},ik ? "Drag an IK target    Release to key    Esc cancels" : asset.spatial ?
                "Drag bone to turn   RMB orbit   MMB pan" : "Drag bone to turn   MMB pan   Wheel zoom",
                Palette::muted);
        return {};
    }
};
}
