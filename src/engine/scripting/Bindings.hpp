#pragma once

#include <cstddef>
#include <cstdint>

namespace Alpha::Engine {

enum class NativeKind : std::uint8_t {
    Void, Boolean, Integer, Number, String, Object, Error,
    Returned, Failure
};
struct NativeValue {
    NativeKind kind = NativeKind::Void;
    bool boolean{};
    std::int64_t integer{};
    double number{};
    const char* text{};
    std::size_t length{};
    void* object{};
    void (*release)(void*) noexcept = nullptr;
};

enum class NativeOp : std::uint8_t {
    Get, Set, Method, Static, Constructor, Function,
    CheckedMethod, CheckedStatic, CheckedFunction
};
enum class NativeConcurrency : std::uint8_t { Automatic, Concurrent };
struct NativeFunction {
    const char* name;
    NativeOp op;
    std::size_t arity;
    int (*score)(const NativeValue*) noexcept;
    NativeValue (*invoke)(void*, const NativeValue*) noexcept;
    NativeConcurrency concurrency = NativeConcurrency::Automatic;
};

struct ComponentScript {
    const char* language;
    const char* path;
    const char* schema;
};

struct NativeType {
    const char* name;
    const NativeFunction* functions;
    std::size_t functionCount;
    const ComponentScript* script{};
};

struct NativeObject {
    const NativeType* type;
    void* instance;
};

struct NativeConstant {
    const char* name;
    NativeValue value;
};

struct NativeExports {
    const NativeType* types{};
    std::size_t typeCount{};
    const NativeFunction* functions{};
    std::size_t functionCount{};
    const NativeConstant* constants{};
    std::size_t constantCount{};
};

struct NativeLease {
    void* token{};
    void (*release)(void*) noexcept = nullptr;
};

struct Host;
struct Object;
struct Transform;
struct NativeScript;

struct NativeScriptStorage {
    const NativeScript* binding;
};

struct NativeScript {
    NativeType type;
    NativeScriptStorage* (*allocate)(const NativeScript*) noexcept;
    void (*release)(NativeScriptStorage*) noexcept;
    void (*begin)(NativeScriptStorage*, void* instance, const Object& object) noexcept;
    void (*finish)(NativeScriptStorage*, void* instance, bool commit) noexcept;
};

struct NativeContext {
    const Host& host;
    void* state;
};

struct SettingsSection;
struct NativeApi {
    NativeExports exports;
    const char* luaHints{};
    const SettingsSection* settings{};
    std::size_t settingsCount{};
};

struct NativeService {
    const NativeApi* api;
    NativeContext context;
    NativeConcurrency concurrency = NativeConcurrency::Automatic;
};

struct NativeComponentRef {
    const char* name;
    std::size_t length;
    std::uint64_t revision{};
    std::size_t index{};
};

struct NativeView {
    const NativeExports* modules{};
    std::size_t moduleCount{};
    std::uint64_t revision{};
    void* context{};
    void* (*component)(void*, const char*, const NativeType**, bool write) noexcept = nullptr;
    NativeLease (*pin)(void*, const NativeType*) noexcept = nullptr;
    void (*finish)(void*, bool commit) noexcept = nullptr;
    const NativeService* services{};
    std::size_t serviceCount{};
    NativeLease (*pinFunction)(void*, const NativeFunction*) noexcept = nullptr;
    std::uint64_t componentRevision{};
    void* (*resolveComponent)(void*, NativeComponentRef*, const NativeType**, bool write) noexcept = nullptr;
    void* (*resolveMember)(void*, NativeComponentRef*, const NativeType**, bool write, Transform*) noexcept = nullptr;
    NativeValue (*property)(void*, const NativeComponentRef&, const char*, NativeValue, bool) noexcept = nullptr;
    const char* (*changeComponent)(void*, const char*, bool add, std::uint64_t*) noexcept = nullptr;
};

}
