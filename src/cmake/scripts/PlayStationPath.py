import hashlib
from pathlib import Path
import sys


def checked(path, digest):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"Expected the libstdc++ 16.1.0 source for {path.name}")
    return data.decode("utf-8")


def path_header(include):
    text = checked(include / "bits/fs_path.h", "cd4d494d16d55e192f1c97fc63492f90010013065e3b78d83a1ec2eb9f6edb07")

    def section(first, following, replacement=""):
        nonlocal text
        start = text.index(first)
        end = text.index(following, start)
        text = text[:start] + replacement + text[end:]

    section("#include <locale>", "#include <bits/stl_algobase.h>", """#include <bits/fs_fwd.h>
#include <bits/unicode.h>
#include <string>
""")
    section("#include <bits/locale_conv.h>", "#include <bits/unique_ptr.h>")
    text = text.replace("# include <bits/formatfwd.h>", "# include <format>")
    section("  // SFINAE helper to check that an effective range", "  // C++20 [depr.fs.path.factory]")
    section("    template<typename _Source,\n\t     typename _Require = __detail::_Path<_Source>,", "    ~path()")
    section("    /// Write a path to a stream", "    // non-member operators")
    section("    // _S_convert_loc converts", "    template<typename _CharT, typename _Traits, typename _Allocator>")
    section("    template<typename _EcharT> struct _Codecvt;", "  };")
    section("  /// Exception type thrown by the Filesystem library", "  /** Create a path from a UTF-8-encoded sequence")
    section("  // path::_Codecvt<C>", "  template<typename _EcharT>\n    auto\n    path::_S_convert")
    section("#ifdef _GLIBCXX_FILESYSTEM_IS_WINDOWS\n# define _GLIBCXX_CONV_FROM_UTF8", "      if constexpr (is_same_v<_EcharT")
    section("return _GLIBCXX_CONV_FROM_UTF8(__str);", "  /// @endcond", """return __str;
        }
#endif
      else
        {
          using _View = basic_string_view<_EcharT>;
          auto __chars = __unicode::_Utf_view<value_type, _View>(_View(__f, __l - __f));
          return string_type(__chars.begin(), __chars.end());
        }
    }

""")
    section("#ifndef _GLIBCXX_FILESYSTEM_IS_WINDOWS\n      string_view __u8str", "  /// @endcond", """#ifdef _GLIBCXX_USE_CHAR8_T
      if constexpr (is_same_v<_CharT, char8_t>)
        return _WString(__str.begin(), __str.end(), __a);
      else
#endif
        {
          auto __chars = __unicode::_Utf_view<_CharT, string_view>(__str);
          return _WString(__chars.begin(), __chars.end(), __a);
        }
    }
""")
    section("extern template class __shared_ptr<const filesystem::filesystem_error::_Impl>;", "/// @endcond")
    return text


def path_source(include):
    text = checked(include.parent / "src/c++17/fs_path.cc",
                   "c212ca51fb255d21e9037e57a18eeee2f932955be8c669034789c56268d2439c")
    text = text.replace("#include <filesystem>", "#include <bits/fs_path.h>")
    text = text.replace("    return std::unique_ptr<_Impl, _Impl_deleter>(::new(p)",
                        "    if (!p) std::__throw_bad_alloc();\n    return std::unique_ptr<_Impl, _Impl_deleter>(::new(p)")
    return text[:text.index("path::string_type\npath::_S_convert_loc")] + text[
        text.index("std::size_t\nfs::hash_value"):text.index("struct fs::filesystem_error::_Impl")
    ]


if __name__ == "__main__":
    include, headers, work = map(Path, sys.argv[1:])
    header, implementation = path_header(include), path_source(include)
    (headers / "bits/fs_path.h").write_text(header, encoding="utf-8")
    (work / "fs_path.cc").write_text(implementation, encoding="utf-8")
