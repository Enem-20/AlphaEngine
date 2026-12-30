#pragma once
#include "GraphInteraction.hpp"
#include <utility>

namespace Editor {
inline bool closerToSource(float x, float y, Box source, Box target) {
    auto distance = [&](Box b) {
        const float dx = x - (b.x + b.w / 2);
        const float dy = y - (b.y + b.h / 2);
        return dx * dx + dy * dy;
    };
    return distance(source) < distance(target);
}

inline bool closerToSource(const Surface& ui, Box source, Box target) {
    return closerToSource(ui.mouse.x, ui.mouse.y, source, target);
}

struct GraphPin {
    int node{-1}, port{-1};
    bool operator==(const GraphPin&) const = default;
    bool input() const { return node >= 0 && port >= 0; }
    bool output() const { return node >= 0 && port < 0; }
};

// A gesture proposes a single edit. Only the document knows how to validate
// and atomically apply it. Negative IDs mean absent, including for zero-based graphs.
class GraphWiring {
    GraphDrag drag_;
    GraphPin input_;
    int from_{-1}, picked_{-1};
    enum class Origin { Output, Input, Cable } origin_{};
    bool movingSource_{};

    void begin(const Surface& ui, Origin origin, GraphPin pin, int source, bool moveSource, int& picked) {
        drag_.begin(ui);
        origin_ = origin;
        input_ = pin;
        from_ = source;
        movingSource_ = moveSource;
        picked_ = std::exchange(picked, -1);
    }

  public:
    bool active() const { return drag_.active(); }
    void cancel() { drag_.cancel(); }
    int source() const { return movingSource_ ? -1 : from_; }
    GraphPin destination() const { return movingSource_ ? input_ : GraphPin{}; }
    GraphPin original() const { return from_ >= 0 ? input_ : GraphPin{}; }
    void output(const Surface& ui, int source, int& picked) {
        begin(ui, Origin::Output, {}, source, false, picked);
        picked = picked_ == source ? -1 : source;
    }
    void input(const Surface& ui, GraphPin input, int oldSource, int& picked) {
        begin(ui, Origin::Input, input, oldSource, oldSource < 0, picked);
    }
    void edge(const Surface& ui, GraphPin input, int oldSource, bool moveSource, int& picked) {
        begin(ui, Origin::Cable, input, oldSource, moveSource, picked);
    }
    void update(const Surface& ui, GraphPin hovered, bool blank, int& picked, auto apply, auto create) {
        if (!active()) return;
        const auto drop = drag_.update(ui);
        if (drop == GraphDrop::None) return;
        if (drop == GraphDrop::Click && origin_ == Origin::Output) return;
        picked = -1;
        if (drop == GraphDrop::Cancel) return;
        GraphPin target;
        int source = -1;
        if (drop == GraphDrop::Click) {
            if (origin_ != Origin::Input || hovered != input_) return;
            if (picked_ >= 0) {
                target = input_;
                source = picked_;
            }
        } else if (hovered.input() && !movingSource_) {
            target = hovered;
            source = from_;
        } else if (hovered.output() && input_.input() && (movingSource_ || origin_ == Origin::Input)) {
            target = input_;
            source = hovered.node;
        } else if (!blank) return;
        else if (!original().input()) {
            // A new wire dropped on the canvas requests a compatible node.
            // Moving an existing connection to the canvas still detaches it.
            create(movingSource_ ? input_ : GraphPin{from_}, GraphDrag::pointer(ui));
            return;
        }
        if (target.node < 0 && !original().input()) return;
        if (target.input() && (target.node == source || (target == input_ && source == from_))) return;
        apply(original(), target, source);
    }
};
}
