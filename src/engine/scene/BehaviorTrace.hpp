#pragma once
#include <cstdint>

namespace Alpha::Engine {
// The Play module owns the samples. The editor reads them after Play stops.
// Standalone targets have no recorder, storage or runtime checks.
class BehaviorTrace {
  public:
    static constexpr unsigned nodeLimit = 64;
    // Keep the record format visible to SDK tooling, including headless
    // validators which read PlayApi without building a live Play module.
    struct Sample {
        unsigned index{}, serial{};
        std::uint64_t active{};
        double values[nodeLimit]{};
        bool hit(unsigned node) const noexcept {
            return node < nodeLimit && (active & (std::uint64_t(1) << node));
        }
    };
    class Recorder {
        static constexpr unsigned capacity = 16;
        Sample samples_[capacity]{};
        std::uint64_t key_{};
        unsigned serial_{}, next_{}, size_{};
        int filter_{-1};
        bool enabled_{};
      public:
        void arm(std::uint64_t graph, int index) noexcept {
            key_ = graph;
            filter_ = index;
            serial_ = next_ = size_ = 0;
            enabled_ = true;
        }
        void stop() noexcept { enabled_ = false; }
        bool recording(std::uint64_t graph) const noexcept { return enabled_ && graph == key_; }
        unsigned size(std::uint64_t graph) const noexcept { return key_ == graph ? size_ : 0; }
        const Sample* recent(std::uint64_t graph, unsigned offset) const noexcept {
            if (offset >= size(graph)) return nullptr;
            return samples_ + (next_ + capacity - 1 - offset) % capacity;
        }
        Sample* begin(std::uint64_t graph, unsigned index) noexcept {
            if (!recording(graph) || (filter_ >= 0 && unsigned(filter_) != index)) return nullptr;
            auto& sample = samples_[next_];
            sample.active = 0;
            sample.index = index;
            sample.serial = ++serial_;
            next_ = (next_ + 1) % capacity;
            if (size_ < capacity) ++size_;
            return &sample;
        }
    };
#if ALPHA_PLAY_MODULE
    static Recorder& recorder() noexcept {
        static Recorder storage;
        return storage;
    }
    BehaviorTrace(std::uint64_t graph, unsigned index) noexcept : sample_(recorder().begin(graph, index)) {}
    void mark(unsigned node, auto value) const noexcept {
        if (sample_ && node < nodeLimit) {
            sample_->values[node] = double(value);
            sample_->active |= std::uint64_t(1) << node;
        }
    }
  private:
    Sample* sample_;
#else
    constexpr BehaviorTrace(std::uint64_t, unsigned) noexcept {}
    constexpr void mark(unsigned, auto) const noexcept {}
#endif
};
} // namespace Alpha::Engine
