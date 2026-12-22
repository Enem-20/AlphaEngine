include(CheckCXXSourceCompiles)
if("cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
    block()
        set(CMAKE_CXX_STANDARD 26)
        set(CMAKE_CXX_STANDARD_REQUIRED ON)
        set(probe [=[
            #include <meta>
            #include <expected>
            struct Tag {};
            class Record { [[=Tag{}]] int x{}; };
            int main() {
                Record record{};
                static constexpr auto members = std::define_static_array(
                    std::meta::nonstatic_data_members_of(^^Record, std::meta::access_context::unchecked()));
                static_assert(std::meta::annotations_of_with_type(members[0], ^^Tag).size() == 1);
                template for (constexpr auto m : members) { record.[:m:] = 1; }
                return 0;
            }
        ]=])
        check_cxx_source_compiles("${probe}" ALPHA_NATIVE_REFLECTION)
        if(NOT ALPHA_NATIVE_REFLECTION)
            set(CMAKE_REQUIRED_FLAGS "-freflection")
            check_cxx_source_compiles("${probe}" ALPHA_FLAG_REFLECTION)
        endif()
    endblock()
endif()

set(alpha_field_headers "${PROJECT_BINARY_DIR}/sdk/include/Alpha/Engine/detail")
configure_file(src/engine/serialization/detail/FieldVisitor.hpp "${alpha_field_headers}/FieldVisitor.hpp" COPYONLY)
set(ALPHA_DOCUMENT_FORMATS OFF)
if(ALPHA_NATIVE_REFLECTION OR ALPHA_FLAG_REFLECTION)
    file(REMOVE "${alpha_field_headers}/AggregateFields.inc"
        "${alpha_field_headers}/VisitFields.inc" "${alpha_field_headers}/VisitEnumerators.inc")
    target_compile_features(AlphaSDK INTERFACE cxx_std_26)
    if(NOT ALPHA_NATIVE_REFLECTION)
        target_compile_options(AlphaSDK INTERFACE "$<$<COMPILE_LANGUAGE:CXX>:-freflection>")
    endif()
    message(STATUS "AlphaEngine serialization: C++26 reflection")
    set(ALPHA_DOCUMENT_FORMATS ON)
    target_compile_definitions(AlphaSDK INTERFACE "$<$<NOT:$<BOOL:$<TARGET_PROPERTY:ALPHA_GAME_PACKED>>>:ALPHA_DOCUMENT_FORMATS=1>")
else()
    message(STATUS "AlphaEngine serialization: C++23 compatibility mode")
    include("${CMAKE_CURRENT_LIST_DIR}/CompatibilityFields.cmake")
endif()
add_subdirectory(src/modules/json)
if(ALPHA_DOCUMENT_FORMATS)
    add_subdirectory(src/modules/injection)
endif()
