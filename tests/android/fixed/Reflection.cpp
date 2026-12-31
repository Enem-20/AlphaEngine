#include <meta>
#include <android/native_activity.h>
#include <cstdio>
#include <array>
#include <string_view>
#include <Alpha/Contracts/Reflection.hpp>

struct Location { int x, y, z; };
constexpr auto fields = std::define_static_array(std::meta::nonstatic_data_members_of(
    ^^Location, std::meta::access_context::current()));
constexpr unsigned char data[]{
#embed "Reflection.cpp" limit(7)
};
static_assert(ALPHA_HAS_STATIC_REFLECTION && fields.size() == 3);
static_assert(std::meta::identifier_of(fields[1]) == "y");
static_assert(sizeof(data) == 7);
int main(){
    const Location position{1,2,3};
    int sum = 0;
    template for (constexpr auto field : fields) sum += position.[:field:];
    std::printf("ARM %u GCC %s API %u fields %u sum %u bytes %zu\n",
        unsigned(sizeof(void*) * 8), __VERSION__, __ANDROID_API__, unsigned(fields.size()), sum, sizeof(data));
    return sum == 6 && data[0] == '#' ? 0 : 1;
}
