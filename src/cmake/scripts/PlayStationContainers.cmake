foreach(header map set unordered_map unordered_set memory_resource)
    file(COPY_FILE "${source}/include/std/${header}" "${headers}/${header}")
    alpha_ps1_replace("${header}" "#include <bits/requires_hosted.h>" "#include <bits/c++config.h>")
endforeach()
foreach(header stl_tree.h stl_map.h stl_multimap.h stl_set.h stl_multiset.h node_handle.h
               hashtable.h hashtable_policy.h unordered_map.h unordered_set.h functional_hash.h
               indirect.h allocated_ptr.h)
    file(COPY_FILE "${source}/include/bits/${header}" "${headers}/bits/${header}")
endforeach()
alpha_ps1_features(memory_resource polymorphic_allocator make_unique smart_ptr_for_overwrite indirect polymorphic
                   generic_associative_lookup generic_unordered_lookup node_extract map_try_emplace
                   unordered_map_try_emplace erase_if containers_ranges ranges_to_container)
alpha_ps1_replace(bits/indirect.h "#if _GLIBCXX_HOSTED" "#if __glibcxx_memory_resource")
alpha_ps1_replace(memory_resource "#include <shared_mutex>" "#ifdef _GLIBCXX_HAS_GTHREADS\n#include <shared_mutex>\n#endif")
alpha_ps1_replace(bits/functional_hash.h "operator()(long double __val) const noexcept;" [=[operator()(long double __val) const noexcept
      {
        static_assert(__LDBL_MANT_DIG__ == __DBL_MANT_DIG__ && __LDBL_MAX_EXP__ == __DBL_MAX_EXP__);
        return hash<double>{}(static_cast<double>(__val));
      }]=])

alpha_ps1_replace(bits/hashtable_policy.h "  struct _Default_ranged_hash { };" [=[  struct _Default_ranged_hash { };

  inline size_t __bucket_floor(double __n) noexcept
  { return __n >= size_t(-1) ? size_t(-1) : size_t(__n); }

  inline size_t __bucket_ceil(double __n) noexcept
  {
    const size_t __whole = __bucket_floor(__n);
    return __whole + (__whole < size_t(-1) && __n > __whole);
  }]=])
alpha_ps1_replace(bits/hashtable_policy.h "__builtin_ceil(" "__bucket_ceil(")
alpha_ps1_replace(bits/hashtable_policy.h "__builtin_floor(" "__bucket_floor(")

file(STRINGS "${headers}/${target}/bits/c++config.h" memalign REGEX "^#define _GLIBCXX_HAVE_MEMALIGN 1$")
if(memalign)
    alpha_ps1_replace("${target}/bits/c++config.h" "#define _GLIBCXX_HAVE_MEMALIGN 1" "#undef _GLIBCXX_HAVE_MEMALIGN")
endif()
block()
    set(headers "${work}")
    file(COPY_FILE "${source}/src/c++17/memory_resource.cc" "${work}/memory_resource.cc")
    alpha_ps1_replace(memory_resource.cc "#if ATOMIC_POINTER_LOCK_FREE != 2"
        "#if defined(_GLIBCXX_HAS_GTHREADS) && ATOMIC_POINTER_LOCK_FREE != 2")
    file(COPY_FILE "${source}/src/c++11/hashtable_c++0x.cc" "${work}/hashtable.cc")
    alpha_ps1_replace(hashtable.cc "__builtin_floor(" "__bucket_floor(")
endblock()

block()
    separate_arguments(flags UNIX_COMMAND "$ENV{CXXFLAGS}")
    list(APPEND flags -std=gnu++26 -nostdinc++ "-I${headers}" "-I${headers}/${target}"
        "-I${ps1_root}/include/libpsn00b" "-I${source}/src/c++11")
    gcc_step(containers "${compiler}" ${flags} -c "${source}/src/c++98/tree.cc"
        hashtable.cc memory_resource.cc
        "${source}/libsupc++/new_opa.cc" "${source}/libsupc++/del_opa.cc")
    set(ar "${ps1_root}/bin/${target}-ar")
    gcc_step(containers-archive "${ar}" rcs "${stdlib}/lib/libstdc++.a"
        tree.o hashtable.o memory_resource.o new_opa.o del_opa.o)
    gcc_step(containers-support "${ar}" rcs "${stdlib}/lib/libsupc++.a" new_opa.o del_opa.o)
endblock()
