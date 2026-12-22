#pragma once
#include "SpriteData.hpp"
#include <algorithm>

namespace Alpha::Engine::Authoring {
template<class Data>
struct SpriteSlicer {
    using SpriteCell = typename Data::SpriteCell;
    using SpriteFrames = typename Data::SpriteFrames;
    static Result<SpriteFrames> grid(int width, int height, SpriteCell box) {
        if (width <= 0 || height <= 0 || box.w <= 0 || box.h <= 0 || width % box.w || height % box.h)
            return fail("Grid cell size must divide the image dimensions");
        if (std::int64_t(width / box.w) * (height / box.h) > Data::limit) return fail("Too many cells");
        SpriteFrames frames;
        for (int y = 0; y < height; y += box.h)
            for (int x = 0; x < width; x += box.w)
                frames.push_back({x, y, box.w, box.h});
        return frames;
    }
    static Result<SpriteFrames> alpha(const auto &texture, int threshold) {
        int w = texture.width, h = texture.height;
        if (w < 1 || h < 1 || texture.pixels.size() != std::size_t(w) * h * 4) return fail("Expected RGBA pixels");
        struct Run {
            int left, right, id;
        };
        struct Island {
            SpriteCell cell;
            int parent, next;
        };
        std::vector<Run> previous, row;
        std::vector<Island> islands, live;
        SpriteFrames frames;
        auto root = [&](int i) {
            while (islands[i].parent != i) {
                islands[i].parent = islands[islands[i].parent].parent;
                i = islands[i].parent;
            }
            return i;
        };
        for (int y = 0; y <= h; ++y) {
            row.clear();
            std::size_t start = 0;
            auto visible = [&](int x) { return texture.pixels[(std::size_t(y) * w + x) * 4 + 3] >= threshold; };
            for (int x = 0; y < h && x < w;) {
                if (!visible(x)) {
                    ++x;
                    continue;
                }
                int left = x++;
                while (x < w && visible(x))
                    ++x;
                int id = int(islands.size());
                islands.push_back({{left, y, x - left, 1}, id, -1});
                while (start < previous.size() && previous[start].right < left)
                    ++start;
                for (auto p = start; p < previous.size() && previous[p].left <= x; ++p) {
                    int old = root(previous[p].id);
                    if (old == id) continue;
                    auto &a = islands[id].cell;
                    auto b = islands[old].cell;
                    int right = std::max(a.x + a.w, b.x + b.w);
                    a.x = std::min(a.x, b.x);
                    a.w = right - a.x;
                    a.y = std::min(a.y, b.y);
                    a.h = y - a.y + 1;
                    islands[old].parent = id;
                }
                row.push_back({left, x, id});
            }
            live.clear();
            for (auto &run : row) {
                auto &group = islands[root(run.id)];
                if (group.next < 0) {
                    group.next = int(live.size());
                    live.push_back({group.cell, group.next, -1});
                }
                run.id = group.next;
            }
            for (int i = 0; i < int(islands.size()); ++i) {
                if (islands[i].parent != i || islands[i].next >= 0) continue;
                if (frames.size() == Data::limit) return fail("Too many islands. Raise Alpha");
                frames.push_back(islands[i].cell);
            }
            islands.swap(live);
            previous.swap(row);
        }
        if (frames.empty()) return fail("No pixels at this alpha threshold");
        std::ranges::sort(frames, [](SpriteCell a, SpriteCell b) { return a.y == b.y ? a.x < b.x : a.y < b.y; });
        return frames;
    }
};
}
