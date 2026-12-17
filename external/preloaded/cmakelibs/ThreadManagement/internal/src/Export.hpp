#pragma once

#ifdef ALPHA_THREAD_STATIC
#  define ALPHA_THREAD_API
#elif defined(_WIN32)
#  ifdef ALPHA_THREAD_BUILD
#    define ALPHA_THREAD_API __declspec(dllexport)
#  else
#    define ALPHA_THREAD_API __declspec(dllimport)
#  endif
#else
#  define ALPHA_THREAD_API __attribute__((visibility("default")))
#endif
