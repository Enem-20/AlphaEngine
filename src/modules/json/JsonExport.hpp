#ifndef ALPHA_JSON_EXPORT_HPP
#define ALPHA_JSON_EXPORT_HPP

#if defined(ALPHA_JSON_STATIC)

#    define ALPHA_JSON_API

#elif defined(_WIN32) && defined(ALPHA_JSON_SHARED)

#    if defined(AlphaJson_EXPORTS)
#        define ALPHA_JSON_API __declspec(dllexport)
#    else
#        define ALPHA_JSON_API __declspec(dllimport)
#    endif

#elif defined(ALPHA_JSON_SHARED) && \
      (defined(__GNUC__) || defined(__clang__))

#    define ALPHA_JSON_API __attribute__((visibility("default")))

#else

#    define ALPHA_JSON_API

#endif

#endif
