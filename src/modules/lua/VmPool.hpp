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

private:
    LuaServices host_;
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
