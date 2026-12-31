#pragma once

#if defined(__cpp_impl_reflection) && defined(__cpp_expansion_statements) && __has_include(<meta>)
#  include <meta>
#  define ALPHA_HAS_STATIC_REFLECTION 1
#else
#  define ALPHA_HAS_STATIC_REFLECTION 0
#endif

#if defined(ALPHA_REQUIRE_STATIC_REFLECTION) && ALPHA_REQUIRE_STATIC_REFLECTION && !ALPHA_HAS_STATIC_REFLECTION
#  error "Static reflection requires C++26, -freflection and the matching <meta> header"
#endif
