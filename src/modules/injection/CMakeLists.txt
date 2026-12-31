alpha_library(AlphaResolver ResolverCore LINKED DependencyResolver.cpp)
alpha_system_headers(AlphaResolver ResolverCore.hpp)
target_compile_features(AlphaResolver PUBLIC cxx_std_26)
if(ALPHA_FLAG_REFLECTION)
    target_compile_options(AlphaResolver PUBLIC -freflection)
endif()

# The existing SDK target retains the document and file APIs. In-memory
# clients can use the core without linking a parser or another runtime DLL.
add_library(AlphaResolverJson STATIC DependencyJson.cpp)
set_target_properties(AlphaResolverJson PROPERTIES POSITION_INDEPENDENT_CODE ON)
alpha_system(AlphaResolverJson Resolver LINKED)
alpha_system_headers(AlphaResolverJson DependencyResolver.hpp DependencyJson.hpp)
target_link_libraries(AlphaResolverJson PUBLIC Alpha::ResolverCore Alpha::Json PRIVATE Alpha::Contracts)
