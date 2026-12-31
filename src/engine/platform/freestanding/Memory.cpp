// Compiler-emitted operations shared by freestanding targets. The archive pulls this object
// in only if the application or the compiler actually needs one of them.
using Size = __SIZE_TYPE__;
using Byte = unsigned char;
extern "C" {
void* memcpy(void* destination, const void* source, Size count) {
    auto* out = static_cast<Byte*>(destination);
    auto* in = static_cast<const Byte*>(source);
    for (Size i = 0; i < count; ++i) out[i] = in[i];
    return destination;
}
void* memmove(void* destination, const void* source, Size count) {
    if (reinterpret_cast<__UINTPTR_TYPE__>(destination) <= reinterpret_cast<__UINTPTR_TYPE__>(source)) return memcpy(destination, source, count);
    auto* out = static_cast<Byte*>(destination);
    auto* in = static_cast<const Byte*>(source);
    while (count) { --count; out[count] = in[count]; }
    return destination;
}
void* memset(void* destination, int value, Size count) {
    auto* out = static_cast<Byte*>(destination);
    for (Size i = 0; i < count; ++i) out[i] = Byte(value);
    return destination;
}
int memcmp(const void* left, const void* right, Size count) {
    auto* a = static_cast<const Byte*>(left);
    auto* b = static_cast<const Byte*>(right);
    for (Size i = 0; i < count; ++i)
        if (a[i] != b[i]) return int(a[i]) - int(b[i]);
    return 0;
}
}
extern "C" Size strlen(const char* text) {
    Size length{};
    while (text[length]) ++length;
    return length;
}
