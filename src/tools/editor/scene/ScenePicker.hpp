#pragma once

#include "SceneSnapshot.hpp"
#include <Alpha/Engine/Authoring/MeshTarget.hpp>

namespace Editor {
class ScenePicker {
    struct Face {
        DrawCommand::Point points[3];
        int object;
    };
    SceneSnapshot projection_;
    std::vector<Face> faces_;
    std::vector<Box> bounds_;
    int x_{-1}, y_{-1}, hit_{-1};

  public:
    void invalidate() { projection_.width = 0; }
    Status batch(auto&& emit) { return emit(); }
    bool submit(const DrawCommand& triangle) {
        const int index = int(triangle.color) - 1;
        if (index < 0 || index >= int(bounds_.size())) return false;
        auto& box = bounds_[index];
        auto* p = triangle.points;
        for (int i = 0; i < 3; ++i) {
            const int x = p[i].x, y = p[i].y;
            if (!box.w) box = {x, y, 1, 1};
            const int right = std::max(box.x + box.w, x + 1);
            const int bottom = std::max(box.y + box.h, y + 1);
            box.x = std::min(box.x, x);
            box.y = std::min(box.y, y);
            box.w = right - box.x;
            box.h = bottom - box.y;
        }
        faces_.push_back({{p[0], p[1], p[2]}, index});
        return true;
    }
    Result<int> pick(Selection& edit, Box frame, Transform eye, std::uint64_t revision,
                     int x, int y, auto&& render) {
        if (!projection_.matchesGeometry(edit, frame, eye, revision)) {
            projection_.width = 0;
            faces_.clear();
            bounds_.assign(edit.scene().objects.size(), {});
            if (auto status = render(*this); !status) return fail(status.error());
            projection_.rememberGeometry(edit, frame, eye, revision);
            x_ = y_ = -1;
        }
        x -= frame.x;
        y -= frame.y;
        if (x == x_ && y == y_) return hit_;
        x_ = x;
        y_ = y;
        Authoring::TrianglePicker picker{x, y};
        for (auto it = faces_.rbegin(); it != faces_.rend(); ++it) {
            if (!bounds_[it->object].contains(x, y)) continue;
            const auto* p = it->points;
            picker.submit({{p[0], p[1], p[2]}, unsigned(it->object + 1)});
            if (picker.hit >= 0) break;
        }
        hit_ = picker.hit;
        return hit_;
    }
};
}
