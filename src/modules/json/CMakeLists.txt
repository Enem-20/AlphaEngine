alpha_library(AlphaJson Json LINKED Parser.cpp Serializer.cpp)

alpha_system_headers(AlphaJson
    Decimal.hpp
    Json.hpp
    Utf8.hpp
)

target_compile_features(AlphaJson PUBLIC cxx_std_23)

get_target_property(alpha_json_type AlphaJson TYPE)

if(alpha_json_type STREQUAL "STATIC_LIBRARY")

    target_compile_definitions(AlphaJson PUBLIC
        ALPHA_JSON_STATIC
    )

elseif(alpha_json_type STREQUAL "SHARED_LIBRARY")

    target_compile_definitions(AlphaJson PUBLIC
        ALPHA_JSON_SHARED
    )

    set_target_properties(AlphaJson PROPERTIES
        WINDOWS_EXPORT_ALL_SYMBOLS OFF
    )

    if(MINGW)
        target_link_options(AlphaJson PRIVATE
            "LINKER:--exclude-all-symbols"
        )
    endif()

endif()

set_property(TARGET AlphaJson
    PROPERTY ALPHA_EXPLICIT_EXPORTS TRUE
)

if(ALPHA_DOCUMENT_FORMATS)
    target_link_libraries(AlphaSDK INTERFACE Alpha::Json)
endif()
