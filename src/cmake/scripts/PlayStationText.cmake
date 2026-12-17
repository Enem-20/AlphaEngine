alpha_ps1_replace("${target}/bits/c++config.h" "/* #undef _GLIBCXX_STDIO_EOF */" "#define _GLIBCXX_STDIO_EOF (-1)")
file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/PlayStationStreams.hpp.in" "${headers}/fstream")
foreach(header chrono charconv)
    file(COPY_FILE "${source}/include/std/${header}" "${headers}/${header}")
endforeach()
foreach(header chrono.h charconv.h unicode.h unicode-data.h)
    file(COPY_FILE "${source}/include/bits/${header}" "${headers}/bits/${header}")
endforeach()
alpha_ps1_replace(charconv "#include <bits/requires_hosted.h>" "#include <bits/c++config.h>")
alpha_ps1_replace(bits/version.h "#if !defined(__cpp_lib_to_chars)" "#if _GLIBCXX_HOSTED && !defined(__cpp_lib_to_chars)")
set(errors "${headers}/${target}/bits/error_constants.h")
file(READ "${errors}" content)
string(FIND "${content}" "    {" start)
string(FIND "${content}" "    };" end)
string(SUBSTRING "${content}" 0 ${start} prefix)
string(SUBSTRING "${content}" ${end} -1 suffix)
string(REPLACE "#include <cerrno>" "" prefix "${prefix}")
file(WRITE "${errors}" "${prefix}    {
      no_such_file_or_directory = 2,
      io_error = 5,
      not_a_directory = 20,
      is_a_directory = 21,
      invalid_argument = 22,
      read_only_file_system = 30,
      result_out_of_range = 34,
      value_too_large = 75,
      operation_not_supported = 95
${suffix}")

alpha_ps1_features(format format_ranges format_uchar)
find_program(python_exe NAMES python3 python REQUIRED)
gcc_step(format-headers "${python_exe}" -B "${CMAKE_CURRENT_LIST_DIR}/PlayStationFormat.py" "${source}/include" "${headers}")
alpha_ps1_features(format_path)
foreach(part Errors Path)
    gcc_step("stdlib-${part}" "${python_exe}" -B "${CMAKE_CURRENT_LIST_DIR}/PlayStation${part}.py"
        "${source}/include" "${headers}" "${work}")
endforeach()
file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/PlayStationFilesystem.hpp.in" "${headers}/filesystem")
block()
    separate_arguments(flags UNIX_COMMAND "$ENV{CXXFLAGS}")
    gcc_step(filesystem "${compiler}" ${flags} -std=gnu++26 -nostdinc++
        "-I${headers}" "-I${headers}/${target}" "-I${ps1_root}/include/libpsn00b" -c system_error.cc fs_path.cc)
    gcc_step(filesystem-archive "${ps1_root}/bin/${target}-ar" rcs "${stdlib}/lib/libstdc++.a" system_error.o fs_path.o)
endblock()
