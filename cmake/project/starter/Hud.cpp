namespace Alpha::Engine::UI {
const char* hudSource(unsigned& size) {
    static constexpr unsigned char source[] = {
#embed ALPHA_HUD_SOURCE suffix(,)
        0
    };
    size = sizeof(source) - 1;
    return reinterpret_cast<const char*>(source);
}
}
