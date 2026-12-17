#pragma once
#include <Alpha/Contracts/Reflection.hpp>

struct Probe {
    static constexpr auto type = "Test.Probe.v1";
    int awake{}, enabled{}, started{}, disabled{}, destroyed{};
    int updates{}, process{}, nested{};
};

struct ProbeService {
#if !ALPHA_HAS_STATIC_REFLECTION
    static constexpr auto serviceId = "Test.ProbeService.v1";
#endif
    int (*version)() noexcept;
};
