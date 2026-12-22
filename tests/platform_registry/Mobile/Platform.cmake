# Registry-only fixtures. No vendor SDK or native compiler needed.
alpha_register_group(NAME apple)
alpha_register_group(NAME mobile)
alpha_register_platform(NAME macos SYSTEM Darwin ENTRY DESKTOP RUNTIME HOSTED
    ARCHITECTURES aarch64 x86_64 PROVIDERS GCC ARTIFACTS APP GROUPS desktop apple)
alpha_register_platform(NAME ios SYSTEM iOS ENTRY CUSTOM RUNTIME HOSTED
    ARCHITECTURES aarch64 PROVIDERS GCC ARTIFACTS IPA GROUPS mobile apple)
alpha_register_platform(NAME android SYSTEM Android ENTRY CUSTOM RUNTIME HOSTED
    ARCHITECTURES aarch64 x86_64 PROVIDERS GCC ARTIFACTS APK GROUPS mobile)
foreach(arch IN ITEMS aarch64 x86_64)
    alpha_register_target(PLATFORM macos ARCH "${arch}" TRIPLE "${arch}-apple-darwin"
        ABI darwin PROVIDER GCC PRESET macos)
    alpha_register_target(PLATFORM android ARCH "${arch}" TRIPLE "${arch}-linux-android"
        ABI android PROVIDER GCC PRESET android)
endforeach()
alpha_register_target(PLATFORM ios ARCH aarch64 TRIPLE aarch64-apple-ios ABI ios PROVIDER GCC PRESET ios)
