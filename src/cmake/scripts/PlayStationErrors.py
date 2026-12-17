import hashlib
from pathlib import Path
import sys


def read(path, checksum):
    content = path.read_bytes()
    if hashlib.sha256(content).hexdigest() != checksum:
        raise ValueError(f"Expected libstdc++ 16.1.0 source at {path}")
    return content.decode("utf-8")


def replace_section(text, first, following, replacement=""):
    start = text.index(first)
    end = text.index(following, start)
    return text[:start] + replacement + text[end:]


def error_header(include):
    header = read(include / "std/system_error", "89e3dbb12002c2df7d64a17c9a1f2a0d2ceefe84a2388a47ef49d5d25a26c0f7")
    header = replace_section(header, "#include <bits/requires_hosted.h>", "#if __cplusplus < 201103L")
    header = header.replace("#include <iosfwd>\n#include <stdexcept>", "#include <string>")
    header = header.replace("  class system_error;\n", "")
    header = replace_section(header, "    // We need two different virtual functions", "    /// A description of the error")
    header = replace_section(header, "#else\n    virtual string", "    /// Return an error_condition")
    header = replace_section(header, "  /** Write a std::error_code", "  /** Class error_condition")
    return replace_section(header, "  /**\n   * @brief An exception type", "_GLIBCXX_END_NAMESPACE_VERSION")


def filesystem_types(include):
    header = read(include / "bits/fs_fwd.h", "46acd172da938437e3c00ce691638aeebc997090e411e93c6a0becaaae1d3365")
    header = header.replace("#include <bits/chrono.h>\n", "")
    for name in ("filesystem_error", "directory_iterator", "recursive_directory_iterator"):
        header = header.replace(f"  class {name};\n", "")
    return replace_section(header, "  /// The type used for file timestamps", "/// @}\n} // namespace filesystem")


def categories(include):
    source = read(include.parent / "src/c++11/system_error.cc",
                  "a131a5e8e7a716ecd6a6dfe354622fc9dd4a36f25c9e6aede8fe6a510a3c702c")
    source = replace_section(source, "#define _GLIBCXX_USE_CXX11_ABI 1", "  template<typename T>", """#include <system_error>

namespace
{
  using std::string;

  constexpr const char* description(int value) noexcept
  {
    using enum std::errc;
    switch (value)
      {
      case 0: return "Success";
      case int(no_such_file_or_directory): return "No such file or directory";
      case int(io_error): return "I/O error";
      case int(not_a_directory): return "Not a directory";
      case int(is_a_directory): return "Is a directory";
      case int(invalid_argument): return "Invalid argument";
      case int(read_only_file_system): return "Read-only file system";
      case int(result_out_of_range): return "Result out of range";
      case int(value_too_large): return "Value too large";
      case int(operation_not_supported): return "Operation not supported";
      default: return nullptr;
      }
  }

  string strerror_string(int value)
  {
    const auto* message = description(value);
    return message ? message : "Unknown error";
  }

""")
    source = replace_section(source, "#if defined(_WIN32)", "    std::error_condition\n    default_error_condition",
                             "      return strerror_string(i);\n    }\n\n")
    source = replace_section(source, "      // Use generic category", "    // Override this to avoid", """      if (description(ev))
        return std::error_condition(ev, generic_category_instance.obj);
      return std::error_condition(ev, *this);
    }

""")
    source = replace_section(source, "  void\n  __throw_system_error", "  error_category::~error_category")
    source = source.replace("  system_error::~system_error() = default;\n\n", "")
    return replace_section(source, "#if _GLIBCXX_USE_CXX11_ABI", "_GLIBCXX_END_NAMESPACE_VERSION")


if __name__ == "__main__":
    include, headers, work = map(Path, sys.argv[1:])
    (headers / "system_error").write_text(error_header(include), encoding="utf-8")
    (headers / "bits/fs_fwd.h").write_text(filesystem_types(include), encoding="utf-8")
    (work / "system_error.cc").write_text(categories(include), encoding="utf-8")
