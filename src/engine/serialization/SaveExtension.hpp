#pragma once

#include <Alpha/Engine/FixedArchive.hpp>

namespace Alpha::Engine {
namespace detail { class SaveConnection; }

class SaveExtension {
    friend class detail::SaveConnection;
    using Write = Status (*)(void*, FixedWriter&);
    using Stage = Status (*)(void*, FixedReader&);
    using Finish = void (*)(void*, bool);
    using Relocate = void (*)(void*, void*) noexcept;
    struct Owners {
        const void* context;
        bool (*contains)(const void*, unsigned long long);
    };

    SaveExtension** owner_{};
    const Owners* owners_{};
    void* context_{};
    Write write_{};
    Stage stage_{};
    Finish finish_{};
    Relocate relocate_{};

public:
    SaveExtension() = default;
    SaveExtension(const SaveExtension&) = delete;
    SaveExtension& operator=(const SaveExtension&) = delete;
    ~SaveExtension() { detach(); }

    void bind(void* context, Write write, Stage stage, Finish finish, Relocate relocate = nullptr) noexcept {
        if (!write || !stage || !finish) detach();
        context_ = context;
        write_ = write;
        stage_ = stage;
        finish_ = finish;
        relocate_ = relocate;
    }
    void detach() noexcept {
        if (owner_) *owner_ = nullptr;
        owner_ = nullptr;
        owners_ = nullptr;
    }
    [[nodiscard]] bool contains(unsigned long long id) const noexcept {
        return owners_ && id && owners_->contains(owners_->context, id);
    }
};

namespace detail {
class SaveConnection {
    SaveExtension* extension_{};

public:
    static constexpr unsigned schema = fixed_detail::hash("Alpha.SaveExtension.v1");
    SaveConnection() = default;
    SaveConnection(const SaveConnection&) = delete;
    SaveConnection& operator=(const SaveConnection&) = delete;
    ~SaveConnection() { if (extension_) extension_->detach(); }

    explicit operator bool() const noexcept { return extension_ != nullptr; }
    void relocate(void* runtime) noexcept {
        if (extension_ && extension_->relocate_) extension_->relocate_(extension_->context_, runtime);
    }
    Status attach(SaveExtension& extension) {
        if (!extension.write_ || !extension.stage_ || !extension.finish_) return fail("Incomplete save extension");
        if (extension_ == &extension) return {};
        if (extension_ || extension.owner_) return fail("Save extension already attached");
        extension_ = &extension;
        extension.owner_ = &extension_;
        return {};
    }
    Status write(FixedWriter& out) const {
        if (!extension_) return fail("Missing save extension");
        return extension_->write_(extension_->context_, out);
    }

    class Restore {
        SaveConnection& slot_;
        SaveExtension* pending_{};
        bool committed_{};
    public:
        explicit Restore(SaveConnection& slot) : slot_(slot) {}
        Restore(const Restore&) = delete;
        Restore& operator=(const Restore&) = delete;
        ~Restore() {
            if (pending_ && slot_.extension_ == pending_) pending_->finish_(pending_->context_, committed_);
        }
        template<class Lookup> Status stage(FixedReader& in, const Lookup& contains) {
            if (!slot_ || !in.valid()) return fail("Missing or invalid save extension");
            pending_ = slot_.extension_;
            SaveExtension::Owners owners{&contains, [](const void* context, unsigned long long id) {
                return (*static_cast<const Lookup*>(context))(id);
            }};
            pending_->owners_ = &owners;
            auto result = pending_->stage_(pending_->context_, in);
            if (slot_.extension_ != pending_) return fail("Save extension was detached during restore");
            pending_->owners_ = nullptr;
            if (!result) return result;
            return in.finish();
        }
        void commit() noexcept { committed_ = true; }
    };
};
}
}
