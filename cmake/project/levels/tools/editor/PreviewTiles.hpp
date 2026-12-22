#pragma once

#include "Surface.hpp"
#include <unordered_map>
#include <vector>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace Editor {
class PreviewTiles {
    struct Paint { unsigned color{0xffffff}, alpha{255}; };
    static constexpr unsigned side = 256;
    static constexpr unsigned pixels = side * side;
    std::vector<std::uint32_t> data_;
    std::unordered_map<const Material*, Paint> paints_;
    unsigned columns_{}, rows_{}, revision_{};
    Box box_{};
    using Point = DrawCommand::Point;

    static bool simple(const Material& m) {
        return m.texture.empty() && m.shader.empty() && !m.state && m.variants.empty() &&
               (m.blend.empty() || m.blend == "alpha" || m.blend == "opaque");
    }
    static Paint color(const Material& m) {
        auto byte = [](float v) { return unsigned(std::clamp(v,0.f,1.f)*255.f+.5f); };
        return {(byte(m.r)<<16)|(byte(m.g)<<8)|byte(m.b),m.blend=="opaque" ? 255u : byte(m.a)};
    }
    static unsigned composite(unsigned dst, unsigned src, unsigned alpha) {
        if (alpha == 255 || !(dst >> 24)) return src | (alpha << 24);
        unsigned back = ((dst >> 24) * (255-alpha) + 127)/255;
        unsigned a = alpha + back;
        auto channel = [&](unsigned shift) {
            return ((((src>>shift)&255)*alpha + ((dst>>shift)&255)*back + a/2)/a)<<shift;
        };
        return (a<<24) | channel(0) | channel(8) | channel(16);
    }
    std::size_t index(unsigned x, unsigned y) const {
        return ((y/side)*columns_+x/side)*pixels+(y%side)*side+x%side;
    }
    static int edge(Point a,Point b,int x,int y) {
        return (b.x-a.x)*(2*y+1-2*a.y) - (b.y-a.y)*(2*x+1-2*a.x);
    }
  public:
    static constexpr unsigned threshold = 16384;
    bool active() const { return columns_ != 0; }
    unsigned revision() const { return active() ? revision_ : 0; }
    void release() {
        if (!active()) return;
        clear();
#if defined(__GLIBC__)
        malloc_trim(0);
#endif
    }
    void clear() {
        columns_ = rows_ = 0;
        paints_.clear();
        if (!data_.empty()) std::vector<std::uint32_t>{}.swap(data_);
    }
    bool include(Runtime& runtime, const Material* value) {
        if (!value || paints_.contains(value)) return true;
        if (!simple(*value)) return false;
        auto paint = color(*value);
        if (!value->source.empty()) {
            auto base = runtime.resources().load<Material>(value->source);
            if (!base || !simple(**base)) return false;
            auto other = color(**base);
            paint.color = detail::modulate(paint.color,other.color);
            paint.alpha = (paint.alpha*other.alpha+127)/255;
        }
        paints_.emplace(value,paint);
        return true;
    }
    bool begin(Box box) {
        paints_.clear();
        if (box.w <= 0 || box.h <= 0 || box.w > 16383 || box.h > 16383) return false;
        unsigned cols = (box.w+side-1)/side, rows = (box.h+side-1)/side;
        if (cols*rows > 256) return false;
        columns_ = cols;
        rows_ = rows;
        box_ = box;
        data_.assign(columns_*rows_*pixels,0);
        if (!++revision_) ++revision_;
        return true;
    }
    Status batch(auto&& emit) { return emit(); }
    bool submit(const DrawCommand& command) {
        Paint paint;
        if (auto* material = command.surface.material) {
            auto it = paints_.find(material);
            if (it == paints_.end()) return false;
            paint = it->second;
        }
        if (!paint.alpha) return true;
        auto a = command.points[0], b = command.points[1], c = command.points[2];
        int area = (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);
        if (!area) return true;
        if (area < 0) std::swap(b,c);
        int left = std::min({a.x,b.x,c.x}), right = std::max({a.x,b.x,c.x});
        int top = std::min({a.y,b.y,c.y}), bottom = std::max({a.y,b.y,c.y});
        if (left < 0 || top < 0 || right > box_.w || bottom > box_.h) return false;
        auto rgb = detail::modulate(command.color,paint.color);
        auto rgba = ((rgb&255)<<16) | (rgb&0xff00) | (rgb>>16);
        auto start = [&](Point p, Point q) {
            return edge(p,q,left,top) - int(q.y>p.y || (q.y==p.y && q.x<p.x));
        };
        int u = start(a,b), v = start(b,c), w = start(c,a);
        for (int y = top; y < bottom; ++y) {
            int i = u, j = v, k = w;
            for (int x = left; x < right; ++x) {
                if ((i|j|k) >= 0) {
                    auto& pixel = data_[index(x,y)];
                    pixel = composite(pixel,rgba,paint.alpha);
                }
                i += 2*(a.y-b.y);
                j += 2*(b.y-c.y);
                k += 2*(c.y-a.y);
            }
            u += 2*(b.x-a.x);
            v += 2*(c.x-b.x);
            w += 2*(a.x-c.x);
        }
        return true;
    }
    static Status check() {
        PreviewTiles target;
        GameFrame frame;
        Box area{8,9,258,32};
        if (!target.begin(area)) return fail("Cannot begin tile check");
        DrawCommand triangle{{{254,0},{258,0},{258,4},{258,4}},0x2488cc};
        if (!target.submit(triangle) || !target.present(frame,area)) return fail("Cannot draw across tiles");
        auto result = frame.frame();
        if (result.count!=2 || result.commands[1].points[2].x!=266 || result.commands[1].w!=2)
            return fail("Preview tile bounds");
        auto* page = result.texture(result.commands[1].surface.page);
        if (!page || !page->rgba || page->rgba[0]!=0x24 || page->rgba[1]!=0x88 || page->rgba[2]!=0xcc ||
            page->rgba[3]!=255 || page->rgba[side*5*4+3]) return fail("Preview tile color");
        return {};
    }
    Status present(GameFrame& frame, Box box) const {
        if (!active() || box.w!=box_.w || box.h!=box_.h) return fail("Invalid preview size");
        return frame.batch([&]() -> Status {
            for (unsigned y=0; y<rows_; ++y) for (unsigned x=0; x<columns_; ++x) {
                auto* data = data_.data()+(y*columns_+x)*pixels;
                auto page = frame.bind({nullptr,side,side,revision_,reinterpret_cast<const std::uint8_t*>(data)});
                if (!page) return fail(page.error());
                int l = box.x+int(x*side), t = box.y+int(y*side);
                int r = std::min(box.x+box.w,l+int(side)), b = std::min(box.y+box.h,t+int(side));
                DrawCommand command{{{short(l),short(t)},{short(r),short(t)},{short(r),short(b)},{short(l),short(b)}},
                                    0xffffff,0,0,static_cast<unsigned short>(r-l),static_cast<unsigned short>(b-t),
                                    {.page=*page}};
                if (!frame.submit(command)) return fail("Cannot draw preview tiles");
            }
            return {};
        });
    }
};
}
