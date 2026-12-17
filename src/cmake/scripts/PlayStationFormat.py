import hashlib
from pathlib import Path
import re
import sys


def adapt(source):
    if hashlib.sha256(source).hexdigest() != "58d1be76bdf1f09d04f42ac5103086d80b3b851834951cbb6eea0d1b5a2420e6":
        raise ValueError("Expected the libstdc++ 16.1.0 format header")
    text = source.decode("utf-8")

    def section(first, following, replacement=""):
        nonlocal text
        start = text.index(first)
        end = text.index(following, start)
        text = text[:start] + replacement + text[end:]

    section("#include <bits/requires_hosted.h>", "#define __glibcxx_want_format")
    section("#include <locale>", "#include <optional>")
    section("#if __cpp_lib_constexpr_exceptions >= 202502L", "  /// @cond undocumented")
    section("#undef _GLIBCXX_CONSTEXPR_FORMAT_ERROR", "namespace __format")
    text = text.replace("_GLIBCXX_THROW_OR_ABORT(format_error(__what))", "std::__terminate()")

    section("#ifdef __BFLT16_DIG__", "  template<__format::__char _CharT>\n    struct __formatter_ptr")
    section("#if defined __glibcxx_to_chars", "  /** Format a pointer.")
    section("#if __glibcxx_to_chars // FIXME", "case _Arg_str:")
    section("      // pre: __first != __last\n      constexpr iterator\n      _M_parse_locale",
            "      template<typename _Context>")
    section("  // A lightweight optional<locale>.", "  template<__char _CharT>\n    struct __formatter_str")
    section("__first = __spec._M_parse_locale", "switch (*__first)")
    section("if (_M_spec._M_localized) [[unlikely]]", "{\n\t      if constexpr (is_same_v<char, _CharT>)")
    section("if (_M_spec._M_localized)", "if (__width <= __str.size())")

    section("      __format::_Optional_locale _M_loc;", "      basic_format_context(")
    section("      basic_format_context(basic_format_args<basic_format_context> __args,\n"
            "\t\t\t   _Out __out, const std::locale&", "      // _GLIBCXX_RESOLVE_LIB_DEFECTS")
    section("      [[nodiscard]]\n      std::locale locale()", "      [[nodiscard]]\n      iterator out()")
    section("auto __ctx = __loc == nullptr", "return __format::__do_vformat_to(__out, __fmt, __ctx);",
            "_Context __ctx(__args, __out);\n\t  ")
    text = re.sub(r",\s+const locale\*(?: __loc)?(?: = nullptr)?\)", ")", text)
    text = text.replace("__args, __loc);", "__args);")
    text = "\n\n".join(part for part in text.split("\n\n") if "const locale& __loc" not in part)
    return text.replace("an output iterator and locale to use", "an output iterator to use")


if __name__ == "__main__":
    include, destination = map(Path, sys.argv[1:])
    result = adapt((include / "std/format").read_bytes())
    (destination / "format").write_text(result, encoding="utf-8")
