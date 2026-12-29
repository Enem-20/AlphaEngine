#pragma once

#include "Bindings.hpp"
#include "Resources.hpp"
#include "Source.hpp"
#include <memory>
#include <vector>

namespace Alpha::Engine::LuaBindings {

struct LuaServices {
    ResourceAccess source;
    LuaAssets assets;
    const detail::SettingsService* settingsService;
    decltype(Host::reportError) reportError;
    std::size_t groups;

    LuaServices(const Host& host) noexcept
        : source(host), assets{host.context, host.loadAsset, host.assetEpoch, host.assetSchema},
          settingsService(host.settingsService), reportError(host.reportError), groups(host.objectGroupCount) {}

    void report(const char* error) const noexcept { reportError(source.context, error); }
};

class Machine {
    struct Definition {
        Source file;
        int methods, previous;
        Definition(const ResourceAccess&, const char*);
    };
    const LuaServices* services_{};
    std::map<std::string, Definition, std::less<>> definitions_;
public:
    bool pushComponentMember(const ComponentScript&, const char*);
    void finishDefinition(const ComponentScript&, bool success);
    Context context;
    int invokeRef;
    lua_State* const state;

    explicit Machine(std::recursive_mutex& nativeCalls);
    ~Machine();
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;
    bool initialize(const LuaServices& host);
    void pushEnvironment() const;
    void pushSlot() const;
};

class VmPool {
public:
    explicit VmPool(LuaServices host);
    const LuaServices& services() const noexcept { return host_; }
    std::shared_ptr<Machine> acquire(std::size_t group);
    Machine* componentMachine(std::size_t group);
    void publish(const std::string& path, std::shared_ptr<const std::string> source) {
        if (!previews_) previews_ = std::make_unique<Previews>();
        auto entry = previews_->files.try_emplace(path, host_.source, path.c_str()).first;
        entry->second.publish(std::move(source));
    }
    void pinLoaded(Source& file, const std::shared_ptr<const std::string>& source) {
        if (!previews_ || !previews_->pin) return;
        if (!file.published()) {
            std::lock_guard lock(previews_->firstLoad);
            if (!file.published()) publish(file.path(), source);
        }
        file.acceptPreview();
    }
    void clearPreviews(bool pin) {
        if (previews_) {
            for (auto& [_, file] : previews_->files) file.publish({});
            previews_.reset();
        }
        if (pin) {
            previews_ = std::make_unique<Previews>();
            previews_->pin = true;
        }
    }

private:
    struct Previews {
        std::mutex firstLoad;
        std::map<std::string, Source, std::less<>> files;
        bool pin{};
    };
    LuaServices host_;
    std::unique_ptr<Previews> previews_;
    std::recursive_mutex nativeCalls_;
    struct Group {
        std::weak_ptr<Machine> scripts;
        std::shared_ptr<Machine> components;
    };
    std::vector<Group> groups_;
};

void* createPool(const Host*) noexcept;
void destroyPool(void*) noexcept;
VmPool* findPool(const Host*) noexcept;
}
