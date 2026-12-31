include_guard(GLOBAL)

# Keep the NDK intact. If a new revision changes a declaration, do not
# silently generate an overlay with different behaviour.
function(_alpha_android_overlay source destination before after)
    file(READ "${source}" body)
    string(FIND "${body}" "${before}" at)
    if(at LESS 0)
        message(FATAL_ERROR "Unsupported NDK header ${source}. Check the GCC overlay for ${before}")
    endif()
    string(REPLACE "${before}" "${after}" body "${body}")
    file(CONFIGURE OUTPUT "${destination}" CONTENT "@body@" @ONLY)
endfunction()

# GCC's reflection queries are compiler intrinsics declared in <meta>.
# Keep that header's declarations, using the NDK versions of vector, string
# and the rest of the standard library. No libstdc++ object crosses the ABI.
function(alpha_android_gcc_meta_headers sysroot output meta_file)
    set(dir "${output}/meta")
    file(MAKE_DIRECTORY "${dir}")
    file(READ "${meta_file}" meta)
    if(NOT meta MATCHES "__glibcxx_reflection >= 202603L" OR NOT meta MATCHES "bits/version.h")
        message(FATAL_ERROR "Expected the GCC 16.2 libstdc++-v3/include/std/meta header at ${meta_file}")
    endif()
    string(REPLACE "#define __glibcxx_want_reflection\n#define __glibcxx_want_define_static\n#include <bits/version.h>"
        [=[#include <version>
#include <exception>
#if __cpp_impl_reflection >= 202603L
#define __cpp_lib_reflection 202603L
#define __cpp_lib_define_static 202506L
#endif]=] meta "${meta}")
    string(REPLACE "__glibcxx_reflection" "__cpp_lib_reflection" meta "${meta}")
    string(REPLACE "__glibcxx_is_structural >= 202603L" "__has_builtin(__builtin_is_structural)" meta "${meta}")
    string(REPLACE "_GLIBCXX_USE_CHAR8_T" "__cpp_char8_t" meta "${meta}")
    string(REPLACE "namespace std _GLIBCXX_VISIBILITY(default)" "namespace std" meta "${meta}")
    string(REPLACE "_GLIBCXX_BEGIN_NAMESPACE_VERSION" "" meta "${meta}")
    string(REPLACE "_GLIBCXX_END_NAMESPACE_VERSION" "" meta "${meta}")
    # GCC's data_member_spec intrinsic reads a constant array from c_str().
    # libc++ stores short names in a union. Give the consteval-only member
    # names a contiguous array independent of the NDK string representation.
    string(REPLACE "struct _Name {" [=[
      template<class C> struct _NameString {
        vector<C> text;
        constexpr _NameString() = default;
        constexpr _NameString(basic_string_view<C> value) : text(value.size() + 1) {
          for (size_t i = 0; i < value.size(); ++i) text[i] = value[i];
        }
        constexpr const C* c_str() const { return text.data(); }
      };
      struct _Name {]=] meta "${meta}")
    string(REPLACE "u8string _M_u8s;" "_NameString<char8_t> _M_u8s;" meta "${meta}")
    string(REPLACE "string _M_s;" "_NameString<char> _M_s;" meta "${meta}")
    if(meta MATCHES "bits/version.h")
        message(FATAL_ERROR "Cannot adapt the GCC version declarations in ${meta_file}")
    endif()
    file(CONFIGURE OUTPUT "${dir}/meta" CONTENT "@meta@" @ONLY)

    # std::meta::info is consteval-only. These helpers never use this, but
    # a non-static member would take a pointer to vector<info> at runtime.
    file(READ "${sysroot}/usr/include/c++/v1/vector" vector)
    foreach(helper IN ITEMS __throw_length_error __throw_out_of_range)
        string(REPLACE "void ${helper}() const" "static void ${helper}()" vector "${vector}")
    endforeach()
    file(CONFIGURE OUTPUT "${dir}/vector" CONTENT "@vector@" @ONLY)
endfunction()

# NDK r27c. Use these directories only for GCC and before their respective
# libc++ and Bionic include roots. Link with the NDK stubs for the same API.
function(alpha_android_gcc_headers sysroot output)
    set(h "${sysroot}/usr/include")
    file(MAKE_DIRECTORY "${output}/bionic/android" "${output}/libcxx/__type_traits")
    file(CONFIGURE OUTPUT "${output}/Bionic.hpp" CONTENT [=[
#pragma once
#if defined(__GNUC__) && !defined(__clang__)
#define _Nonnull
#define _Nullable
#define _Null_unspecified
#define BIONIC_IOCTL_NO_SIGNEDNESS_OVERLOAD
#include <android/versioning.h>
#undef __BIONIC_AVAILABILITY
#define __BIONIC_AVAILABILITY(...)
#endif
]=] @ONLY)

    set(overloads "/* Const-correct overloads. Placed after FORTIFY so we call those functions, if possible. */\n#if defined(__cplusplus)")
    _alpha_android_overlay("${h}/string.h" "${output}/bionic/string.h"
        "${overloads}" "${overloads} && defined(__clang__)")
    _alpha_android_overlay("${h}/android/hardware_buffer.h" "${output}/bionic/android/hardware_buffer.h"
        "AHARDWAREBUFFER_USAGE_FRONT_BUFFER = 1UL << 32" "AHARDWAREBUFFER_USAGE_FRONT_BUFFER = 1ULL << 32")

    # libc++ falls back to always_inline for its ABI exclusion attribute
    # on GCC. A deleter may release another shared_ptr recursively. Keep
    # the same hidden ABI and let GCC decide whether to inline that call.
    _alpha_android_overlay("${h}/c++/v1/__memory/shared_ptr.h" "${output}/libcxx/__memory/shared_ptr.h"
        "_LIBCPP_HIDE_FROM_ABI_VIRTUAL void __on_zero_shared()" "_LIBCPP_HIDDEN void __on_zero_shared()")

    # GCC lacks Clang's using_if_exists extension.
    foreach(header IN ITEMS cstdlib ctime)
        if(header STREQUAL "cstdlib")
            set(symbol aligned_alloc)
            set(api 28)
        else()
            set(symbol timespec_get)
            set(api 29)
        endif()
        set(declaration "using ::${symbol} _LIBCPP_USING_IF_EXISTS;")
        _alpha_android_overlay("${h}/c++/v1/${header}" "${output}/libcxx/${header}"
            "${declaration}" "#if __ANDROID_API__ >= ${api}\n${declaration}\n#endif")
    endforeach()

    # GCC 16 recognises these intrinsics but cannot mangle them in template
    # signatures. Select libc++'s own portable implementations.
    foreach(trait IN ITEMS decay remove_pointer add_pointer)
        set(header "__type_traits/${trait}.h")
        set(test "__has_builtin(__${trait})")
        _alpha_android_overlay("${h}/c++/v1/${header}" "${output}/libcxx/${header}"
            "${test}" "${test} && !defined(_LIBCPP_COMPILER_GCC)")
    endforeach()
endfunction()
