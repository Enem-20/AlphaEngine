#pragma once

#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/Point2D.hpp>
#include <algorithm>
#include <array>
#include <cstdint>

namespace Alpha::Engine::Authoring {
class DebugDraw {
public:
    enum Layer : unsigned { Bounds = 1, Colliders = 2, Rays = 4, Vision = 8, Lights = 16, Paths = 32 };
    static constexpr unsigned color(Layer layer) {
        switch (layer) {
        case Bounds: return 0x73c3ea;
        case Colliders: return 0x69d59a;
        case Rays: return 0xff816e;
        case Vision: return 0xd3a3ff;
        case Lights: return 0xffcd60;
        case Paths: return 0x6be1d7;
        }
        return 0xffffff;
    }
    using Point = Point2D;

private:
    GameFrame* target_{};
    Point min_, max_, origin_, scale_{1,1};
    std::uint64_t selection_{};
    unsigned mask_{}, count_{};
    static constexpr float pi = 3.14159265f;

    Point screen(Point p) const { return {origin_.x + scale_.x*p.x, origin_.y + scale_.y*p.y}; }
    static Point radial(float a) { return {std::cos(a), std::sin(a)}; }
    static bool clip(float p, float q, float& first, float& last) {
        if (!p) return q >= 0;
        if (p < 0) first = std::max(first, q/p);
        else last = std::min(last, q/p);
        return first <= last;
    }
    bool outside(Point a, Point b) const {
        return (a.x < min_.x && b.x < min_.x) || (a.x > max_.x && b.x > max_.x)
            || (a.y < min_.y && b.y < min_.y) || (a.y > max_.y && b.y > max_.y);
    }
    bool inside(Point p) const {
        return p.x >= min_.x && p.x <= max_.x && p.y >= min_.y && p.y <= max_.y;
    }
    void segment(Point a, Point b, unsigned color) {
        const Point d = b-a;
        const float squared = d.dot(d);
        if (!std::isfinite(squared) || squared < .25f) return;
        if (inside(a) && inside(b)) {
            b = a+d;
        } else {
            float first{}, last{1};
            if (outside(a,b) || !clip(-d.x,a.x-min_.x,first,last) || !clip(d.x,max_.x-a.x,first,last)
                || !clip(-d.y,a.y-min_.y,first,last) || !clip(d.y,max_.y-a.y,first,last)) return;
            b = a+d*last;
            a = a+d*first;
        }
        const float length = std::sqrt(squared);
        Point n{-d.y/length,d.x/length};
        auto pixel = [](Point p) {
            return DrawCommand::Point{short(std::lround(p.x)),short(std::lround(p.y))};
        };
        if (target_->submit(DrawCommand{{pixel(a-n),pixel(b-n),pixel(b+n),pixel(a+n)},color})) ++count_;
    }
    template<int Steps> static auto directions(float start, float span) {
        std::array<Point,Steps+1> result;
        result[0] = radial(start);
        for (int i = 1; i <= Steps; ++i) result[i] = radial(start+span*i/Steps);
        return result;
    }
    template<int Steps> void arc(Point center, float radius, unsigned color, auto direction) {
        if (!target_ || count_ >= capacity) return;
        const Point extent{radius,radius};
        if (outside(screen(center-extent),screen(center+extent))) return;
        Point prev = screen(center + direction(0)*radius);
        for (int i = 1; i <= Steps && count_ < capacity; ++i) {
            const auto next = screen(center + direction(i)*radius);
            segment(prev, next, color);
            prev = next;
        }
    }

public:
    static constexpr unsigned capacity = 4096;
    void begin(GameFrame& frame, int x, int y, int w, int h, unsigned mask, std::uint64_t selection = 0) {
        target_ = &frame;
        min_ = {float(x+1), float(y+1)};
        max_ = {float(x+w-2), float(y+h-2)};
        projection({}, {1,1});
        mask_ = mask;
        selection_ = selection;
        count_ = 0;
    }
    void projection(Point origin, Point scale) { origin_ = origin; scale_ = scale; }
    void withLayers(unsigned layers, auto&& draw) {
        if (!(mask_ & layers)) return;
        const auto before = mask_;
        mask_ &= layers;
        draw();
        mask_ = before;
    }
    bool enabled(Layer layer) const { return (mask_ & layer) != 0; }
    bool accepts(std::uint64_t id) const { return !selection_ || selection_ == id; }
    int x() const { return int(min_.x)-1; }
    int y() const { return int(min_.y)-1; }
    int width() const { return int(max_.x)-x()+2; }
    int height() const { return int(max_.y)-y()+2; }
    unsigned size() const { return count_; }

    void line(Point a, Point b, unsigned color) {
        if (!target_ || count_ >= capacity) return;
        segment(screen(a),screen(b),color);
    }
    void box(Point center, Point size, unsigned color, float radians = 0) {
        const Point axis = radial(radians);
        const Point x = axis*(size.x*.5f), y = Point{-axis.y,axis.x}*(size.y*.5f);
        line(center-x-y,center+x-y,color);
        line(center+x-y,center+x+y,color);
        line(center+x+y,center-x+y,color);
        line(center-x+y,center-x-y,color);
    }
    void circle(Point center, float radius, unsigned color) {
        static const auto ring = directions<40>(0,2*pi);
        if (radius > 0) arc<40>(center,radius,color,[](int i) { return ring[i]; });
    }
    void capsule(Point center, Point size, unsigned color) {
        float r = .5f*std::min(size.x,size.y);
        if (r <= 0) return;
        static const auto right = directions<16>(-pi*.5f,pi), left = directions<16>(pi*.5f,pi);
        static const auto bottom = directions<16>(0,pi), top = directions<16>(pi,pi);
        const bool horizontal = size.x > size.y;
        const float angle = horizontal ? 0.f : pi*.5f;
        Point delta = radial(angle)*(.5f*std::max(size.x,size.y)-r);
        Point n = radial(angle+pi*.5f)*r;
        arc<16>(center+delta,r,color,[&](int i) { return (horizontal ? right : bottom)[i]; });
        arc<16>(center-delta,r,color,[&](int i) { return (horizontal ? left : top)[i]; });
        line(center+delta+n,center-delta+n,color);
        line(center+delta-n,center-delta-n,color);
    }
    void cone(Point eye, Point direction, float radius, float angle, unsigned color) {
        if (direction.length() == 0 || radius <= 0) return;
        float from = std::atan2(direction.y,direction.x) - angle*.5f;
        line(eye,eye+radial(from)*radius,color);
        arc<32>(eye,radius,color,[&](int i) { return radial(from+angle*i/32); });
        line(eye,eye+radial(from+angle)*radius,color);
    }
};
}
