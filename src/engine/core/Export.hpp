#pragma once

#ifdef ALPHA_STATIC_ENGINE
#  define ALPHA_API
#elif defined(_WIN32)
#  ifdef ALPHA_ENGINE_BUILD
#    define ALPHA_API __declspec(dllexport)
#  else
#    define ALPHA_API __declspec(dllimport)
#  endif
#else
#  define ALPHA_API __attribute__((visibility("default")))
#endif

#ifdef ALPHA_STATIC_MODULE
#  define ALPHA_MODULE extern "C"
#elif defined(_WIN32)
#  define ALPHA_MODULE extern "C" __declspec(dllexport)
#else
#  define ALPHA_MODULE extern "C" __attribute__((visibility("default")))
#endif
