foreach(header meta string vector)
    file(COPY_FILE "${source}/include/std/${header}" "${headers}/${header}")
endforeach()
foreach(header allocator.h new_throw.h stdexcept_throwfwd.h version.h new_allocator.h stl_vector.h stl_bvector.h vector.tcc erase_if.h memory_resource.h
               stringfwd.h basic_string.h basic_string.tcc)
    file(COPY_FILE "${source}/include/bits/${header}" "${headers}/bits/${header}")
endforeach()

function(alpha_ps1_replace header before after)
    file(READ "${headers}/${header}" text)
    string(FIND "${text}" "${before}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "Unexpected libstdc++ ${version} header ${header}: missing ${before}")
    endif()
    string(REPLACE "${before}" "${after}" text "${text}")
    file(WRITE "${headers}/${header}" "${text}")
endfunction()

foreach(header string vector)
    alpha_ps1_replace("${header}" "#include <bits/requires_hosted.h>" "#include <bits/c++config.h>")
endforeach()
alpha_ps1_replace(string "#include <bits/localefwd.h>" "#if _GLIBCXX_HOSTED\n#include <bits/localefwd.h>")
alpha_ps1_replace(string "#include <bits/ostream_insert.h>" "#include <bits/ostream_insert.h>\n#endif")
alpha_ps1_replace(bits/basic_string.h
    "  /**\n   *  @brief  Read stream into a string."
    "#if _GLIBCXX_HOSTED\n  /**\n   *  @brief  Read stream into a string.")
alpha_ps1_replace(bits/basic_string.h
    "#endif\n\n_GLIBCXX_END_NAMESPACE_VERSION\n} // namespace\n\n#if __cplusplus >= 201103L\n\n#include <ext/string_conversions.h>"
    "#endif\n#endif\n\n_GLIBCXX_END_NAMESPACE_VERSION\n} // namespace\n\n#if _GLIBCXX_HOSTED && __cplusplus >= 201103L\n\n#include <ext/string_conversions.h>")
alpha_ps1_replace(bits/basic_string.tcc
    "#undef _GLIBCXX_STRING_CONSTEXPR" "#undef _GLIBCXX_STRING_CONSTEXPR\n#if _GLIBCXX_HOSTED")
alpha_ps1_replace(bits/basic_string.tcc
    "#endif // _GLIBCXX_EXTERN_TEMPLATE" "#endif // _GLIBCXX_EXTERN_TEMPLATE\n#endif")

alpha_ps1_replace(bits/new_throw.h "#endif // HOSTED" [=[#else
  [[noreturn]] inline void __throw_bad_alloc() { std::__terminate(); }
  [[noreturn]] inline void __throw_bad_array_new_length() { std::__terminate(); }
#endif]=])
alpha_ps1_replace(bits/stdexcept_throwfwd.h "#endif // HOSTED" [=[
  [[noreturn]] inline void __throw_logic_error(const char*) { std::__terminate(); }
  [[noreturn]] inline void __throw_length_error(const char*) { std::__terminate(); }
#endif]=])

alpha_ps1_replace(bits/allocator.h "return __allocator_base<_Tp>::allocate(__n, 0);" [=[auto* __memory = __allocator_base<_Tp>::allocate(__n, 0);
        if (!__memory && __n) std::__throw_bad_alloc();
        return __memory;]=])

function(alpha_ps1_features)
    file(READ "${headers}/bits/version.h" features)
    foreach(feature IN LISTS ARGN)
        string(FIND "${features}" "#if !defined(__cpp_lib_${feature})" begin)
        string(FIND "${features}" "#undef __glibcxx_want_${feature}\n" end)
        if(begin LESS 0 OR end LESS begin)
            message(FATAL_ERROR "Missing libstdc++ ${version} feature guard: ${feature}")
        endif()
        math(EXPR length "${end} - ${begin}")
        string(SUBSTRING "${features}" ${begin} ${length} guards)
        string(REPLACE " && _GLIBCXX_HOSTED" "" freestanding "${guards}")
        string(REPLACE "${guards}" "${freestanding}" features "${features}")
    endforeach()
    file(WRITE "${headers}/bits/version.h" "${features}")
endfunction()
alpha_ps1_features(string_view constexpr_string constexpr_vector)
