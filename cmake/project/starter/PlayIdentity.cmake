file(STRINGS "${ROOT}/headers" headers ENCODING UTF-8)
file(SHA256 "${ROOT}/options-CXX" state)
foreach(header IN LISTS headers)
    file(SHA256 "${header}" digest)
    string(APPEND state "|${header}=${digest}")
endforeach()
string(SHA256 identity "${state}")
file(CONFIGURE OUTPUT "${ROOT}/PlayIdentity.cpp" CONTENT
    "const char* alphaReloadKey() noexcept { return \"${identity}\"; }\n" @ONLY)
