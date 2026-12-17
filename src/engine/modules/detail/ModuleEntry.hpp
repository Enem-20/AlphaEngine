#pragma once

namespace Alpha::Engine {

struct Module;
struct NativeApi;

using ModuleEntry = const Module* (*)() noexcept;
using ModuleApiEntry = const NativeApi* (*)() noexcept;

}
