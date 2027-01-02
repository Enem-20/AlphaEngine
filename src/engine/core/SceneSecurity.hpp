#pragma once

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/Datagram.hpp>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <span>
#include <string_view>
#include <utility>
#if ALPHA_SODIUM_STATIC
#include <sodium.h>
#elif defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace Alpha::Engine::Net {
namespace scene_security {

using Byte = unsigned char;
using Bytes = std::span<const Byte>;
using Key = std::array<Byte, 32>;
using Prefix = std::array<Byte, 16>;

// Only the opt-in secure transport needs libsodium.
struct Sodium {
    using Length = unsigned long long;
    using Encrypt = int (*)(Byte*, Length*, const Byte*, Length, const Byte*, Length,
                            const Byte*, const Byte*, const Byte*);
    using Decrypt = int (*)(Byte*, Length*, Byte*, const Byte*, Length, const Byte*, Length,
                            const Byte*, const Byte*);
    using Derive = int (*)(Byte*, const Byte*, const Byte*, const Byte*);
    int (*init)(){};
    void (*random)(void*, std::size_t){};
    Encrypt encrypt{};
    Decrypt decrypt{};
    Derive derive{};
    Encrypt encryptIetf{};
    Decrypt decryptIetf{};
    bool ready{};
#if !ALPHA_SODIUM_STATIC && !defined(_WIN32)
    void* handle{};
    ~Sodium() { if (handle) dlclose(handle); }
#endif
    Sodium(const Sodium&) = delete;
    Sodium& operator=(const Sodium&) = delete;

    Sodium() {
#if ALPHA_SODIUM_STATIC
        init = &sodium_init;
        random = &randombytes_buf;
        encrypt = &crypto_aead_xchacha20poly1305_ietf_encrypt;
        decrypt = &crypto_aead_xchacha20poly1305_ietf_decrypt;
#if defined(crypto_core_hchacha20_OUTPUTBYTES)
        derive = &crypto_core_hchacha20;
        encryptIetf = &crypto_aead_chacha20poly1305_ietf_encrypt;
        decryptIetf = &crypto_aead_chacha20poly1305_ietf_decrypt;
#endif
#else
#if defined(_WIN32)
        // MSVC and MinGW distributions use different filenames. Never
        // search the working directory or PATH. Do not unload in DllMain.
        HMODULE module{};
        constexpr const wchar_t* names[]{L"libsodium.dll", L"libsodium-26.dll", L"libsodium-23.dll"};
        for (auto name : names)
            if ((module = LoadLibraryExW(name, nullptr,
                LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32))) break;
        auto symbol = [module](const char* name) { return GetProcAddress(module, name); };
#else
#if defined(__APPLE__)
        constexpr const char* names[]{"@rpath/libsodium.dylib", "libsodium.dylib"};
#else
        constexpr const char* names[]{"libsodium.so.26", "libsodium.so.23", "libsodium.so"};
#endif
        for (auto name : names)
            if ((handle = dlopen(name, RTLD_NOW | RTLD_LOCAL))) break;
        auto* module = handle;
        auto symbol = [module](const char* name) { return dlsym(module, name); };
#endif
        if (!module) return;
        init = std::bit_cast<decltype(init)>(symbol("sodium_init"));
        random = std::bit_cast<decltype(random)>(symbol("randombytes_buf"));
        encrypt = std::bit_cast<Encrypt>(symbol("crypto_aead_xchacha20poly1305_ietf_encrypt"));
        decrypt = std::bit_cast<Decrypt>(symbol("crypto_aead_xchacha20poly1305_ietf_decrypt"));
        derive = std::bit_cast<Derive>(symbol("crypto_core_hchacha20"));
        encryptIetf = std::bit_cast<Encrypt>(symbol("crypto_aead_chacha20poly1305_ietf_encrypt"));
        decryptIetf = std::bit_cast<Decrypt>(symbol("crypto_aead_chacha20poly1305_ietf_decrypt"));
#endif
        ready = init && random && encrypt && decrypt && init() >= 0;
    }
    static const Sodium& get() {
        static const Sodium library;
        return library;
    }
};

inline void clear(Key& key) noexcept {
    volatile Byte* data = key.data();
    for (std::size_t i = 0; i < key.size(); ++i) data[i] = 0;
}
class Protection;
}

// One independent, uniformly random 256-bit pre-shared key per player.
// Never a reflected component. The caller owns provisioning and rotation.
class SceneCredentials {
    using Key = scene_security::Key;
    std::array<Key, 8> keys_{};
    unsigned present_{};
    friend class scene_security::Protection;
    bool has(unsigned player) const {
        return player && player <= keys_.size() && (present_ & (1u << (player - 1)));
    }
public:
    SceneCredentials() = default;
    SceneCredentials(const SceneCredentials&) = delete;
    SceneCredentials& operator=(const SceneCredentials&) = delete;
    ~SceneCredentials() { for (auto& key : keys_) scene_security::clear(key); }

    static bool available() { return scene_security::Sodium::get().ready; }
    [[nodiscard]] static Status generate(std::span<unsigned char, 32> out) {
        if (!available()) return fail("Secure networking requires libsodium with XChaCha20-Poly1305");
        scene_security::Sodium::get().random(out.data(), out.size());
        return {};
    }
    [[nodiscard]] Status set(unsigned player, std::span<const unsigned char, 32> key) {
        if (!player || player > keys_.size()) return fail("Invalid credential player");
        unsigned nonzero{};
        for (auto c : key) nonzero |= c;
        if (!nonzero) return fail("An empty network key is not permitted");
        for (unsigned i = 0; i < keys_.size(); ++i) {
            if (i + 1 == player || !has(i + 1)) continue;
            unsigned different{};
            for (unsigned j = 0; j < key.size(); ++j) different |= key[j] ^ keys_[i][j];
            if (!different) return fail("Each network player requires a different key");
        }
        std::memcpy(keys_[player - 1].data(), key.data(), key.size());
        present_ |= 1u << (player - 1);
        return {};
    }
    [[nodiscard]] Status setHex(unsigned player, std::string_view hex) {
        if (hex.size() != 64) return fail("Network key requires 64 hex digits");
        auto digit = [](unsigned char c) -> unsigned {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return 256;
        };
        Key key{};
        unsigned invalid{};
        for (unsigned i = 0; i < key.size(); ++i) {
            const auto a = digit(hex[2 * i]), b = digit(hex[2 * i + 1]);
            invalid |= a | b;
            key[i] = static_cast<unsigned char>(16 * a + b);
        }
        Status status = invalid >= 256 ? Status(fail("Malformed network key")) : set(player, key);
        scene_security::clear(key);
        return status;
    }
};

namespace scene_security {
struct Identity {
    unsigned player{};
    Prefix connection{};
    bool operator==(const Identity&) const = default;
};

// Accept reordered fragments without admitting a datagram twice.
struct Window {
    std::uint64_t high{}, mask{};
    bool admit(std::uint64_t number) {
        if (!number) return false;
        if (number > high) {
            mask = number - high < 64 ? mask << (number - high) : 0;
            high = number;
        }
        const auto diff = high - number;
        if (diff >= 64 || (mask >> diff & 1)) return false;
        mask |= std::uint64_t{1} << diff;
        return true;
    }
};

// XChaCha20-Poly1305, draft-irtf-cfrg-xchacha-03, section 2.
// Only HChaCha20's inputs stay constant across packets from one sender.
// Each slot owns both directions. All cryptographic operations use libsodium.
class PacketKeys {
    Key outgoing_{}, incoming_{};
    Prefix sender_{};
    bool prepared_{}, authenticated_{};

public:
    PacketKeys() = default;
    PacketKeys(const PacketKeys&) = delete;
    PacketKeys& operator=(const PacketKeys&) = delete;
    ~PacketKeys() { clear(outgoing_); clear(incoming_); }

    void prepare(const Sodium& api, const Key& key, const Prefix& local) {
        clear(outgoing_);
        clear(incoming_);
        authenticated_ = false;
        // A provider with only the combined XChaCha20 API remains usable.
        prepared_ = api.derive && api.encryptIetf && api.decryptIetf &&
                    api.derive(outgoing_.data(), local.data(), key.data(), nullptr) == 0;
    }
    const Key* outgoing() const { return prepared_ ? &outgoing_ : nullptr; }
    const Key* incoming(const Prefix& sender) const {
        return authenticated_ && sender == sender_ ? &incoming_ : nullptr;
    }
    // A different prefix uses the combined API first. Unauthenticated
    // input must never populate or displace the current receive key.
    void remember(const Sodium& api, const Key& key, const Prefix& sender) {
        if (!prepared_) return;
        clear(incoming_);
        authenticated_ = api.derive(incoming_.data(), sender.data(), key.data(), nullptr) == 0;
        sender_ = sender;
    }
};

class Protection {
    // Version, direction, key slot, 16 random bytes per sender and 64-bit counter.
    // Bind replies to the client's fresh connection ID through associated data.
    static constexpr unsigned nonceOffset = 6, counterOffset = nonceOffset + sizeof(Prefix);
    static constexpr unsigned header = counterOffset + sizeof(std::uint64_t), tag = 16;
    using AuthData = std::array<Byte, header + sizeof(Prefix)>;
    // IETF nonce = four zero bytes followed by the unchanged 64-bit
    // counter from the wire. The entire original header remains in the AD.
    static std::array<Byte, 12> ietfNonce(const AuthData& ad) {
        std::array<Byte, 12> nonce{};
        std::memcpy(nonce.data() + 4, ad.data() + counterOffset, sizeof(std::uint64_t));
        return nonce;
    }
    // Allocate only provisioned players once at startup. A client has
    // exactly one slot even when it uses the eighth player number.
    struct Slot {
        std::uint64_t counter{};
        Key master{};
        PacketKeys traffic;
        ~Slot() { clear(master); }
    };
    const Sodium& sodium_ = Sodium::get();
    std::unique_ptr<Slot[]> storage_;
    std::array<Slot*, 8> slots_{};
    Slot* find(unsigned player) const {
        return player && player <= slots_.size() ? slots_[player - 1] : nullptr;
    }
    Prefix prefix_{};
    unsigned player_{}; // zero is the server
    Byte protocol_{1};
    Window replies_;
    Prefix remote_{};
public:
    enum class Protocol : Byte { scene = 1, authority = 2 };
    static constexpr unsigned overhead = header + tag;
    static constexpr unsigned mtu = Datagram::mtu - overhead;
    struct Incoming {
        Identity identity{};
        std::uint64_t number{};
    };

    Protection() = default;
    Protection(const Protection&) = delete;
    Protection& operator=(const Protection&) = delete;

    std::size_t storageBytes() const {
        std::size_t bytes = sizeof(*this);
        for (const auto* slot : slots_) if (slot) bytes += sizeof(Slot);
        return bytes;
    }

    [[nodiscard]] Status start(unsigned player, const SceneCredentials* supplied, Protocol protocol = Protocol::scene) {
        if (!sodium_.ready) return fail("Secure networking requires libsodium with XChaCha20-Poly1305");
        if (storage_) return fail("Protected session already configured");
        if (player > slots_.size()) return fail("Invalid network player");
        SceneCredentials credentials;
        for (unsigned i = 1; i <= slots_.size(); ++i) {
            if (player && i != player) continue;
            if (supplied) {
                if (supplied->has(i))
                    if (auto s = credentials.set(i, supplied->keys_[i - 1]); !s) return s;
            } else {
                char name[] = "ALPHA_NETWORK_KEY_1";
                name[sizeof(name) - 2] = char('0' + i);
                if (auto* value = std::getenv(name))
                    if (auto s = credentials.setHex(i, value); !s) return s;
            }
        }
        if (!credentials.present_) return fail("No pre-shared key for secure network session");
        storage_.reset(new (std::nothrow) Slot[std::popcount(credentials.present_)]);
        if (!storage_) return fail("Cannot allocate protected session keys");
        auto* next = storage_.get();
        for (unsigned i = 0; i < slots_.size(); ++i) {
            if (!credentials.has(i + 1)) continue;
            next->master = credentials.keys_[i];
            slots_[i] = next++;
        }
        protocol_ = Byte(protocol);
        player_ = player;
        refresh();
        return {};
    }
    void refresh() {
        sodium_.random(prefix_.data(), prefix_.size());
        for (auto* slot : slots_) {
            if (!slot) continue;
            slot->traffic.prepare(sodium_, slot->master, prefix_);
            slot->counter = 0;
        }
        replies_ = {};
    }
    std::uint64_t ticket() const {
        std::uint64_t random{};
        sodium_.random(&random, sizeof(random));
        return random;
    }
    Identity local() const { return {player_, prefix_}; }

    [[nodiscard]] Result<unsigned> seal(const Identity& client, Bytes payload, std::span<Byte> out) {
        auto* slot = find(client.player);
        if (!slot || (player_ && client != local()) ||
            payload.empty() || payload.size() > mtu || out.size() < payload.size() + overhead)
            return fail("Invalid protected datagram");
        if (slot->counter == UINT64_MAX) return fail("Protected session exhausted");
        AuthData ad{'A', 'N', 'S', protocol_, Byte(player_ ? 1 : 2), Byte(client.player)};
        std::memcpy(ad.data() + nonceOffset, prefix_.data(), prefix_.size());
        auto number = ++slot->counter;
        if constexpr (std::endian::native == std::endian::big) number = std::byteswap(number);
        std::memcpy(ad.data() + counterOffset, &number, sizeof number);
        std::memcpy(ad.data() + header, client.connection.data(), client.connection.size());
        std::memcpy(out.data(), ad.data(), header);
        Sodium::Length written{};
        const auto* prepared = slot->traffic.outgoing();
        const auto encrypt = prepared ? sodium_.encryptIetf : sodium_.encrypt;
        if (encrypt(out.data() + header, &written, payload.data(), payload.size(), ad.data(),
                    ad.size(), nullptr, prepared ? ietfNonce(ad).data() : ad.data() + nonceOffset,
                    (prepared ? *prepared : slot->master).data()) ||
            written != payload.size() + tag) return fail("Network encryption failed");
        return unsigned(header + written);
    }
    // Consume the caller's datagram. Both libsodium AEAD entry points support
    // identical input/output addresses. Only expose the payload on success.
    [[nodiscard]] bool open(std::span<Byte>& payload, Incoming& incoming) {
        const auto packet = std::exchange(payload, {});
        if (packet.size() <= overhead || packet.size() > Datagram::mtu ||
            std::memcmp(packet.data(), "ANS", 3) || packet[3] != protocol_ || packet[4] != (player_ ? 2 : 1)) return false;
        const unsigned player = packet[5];
        auto* slot = find(player);
        if (!slot || (player_ && player != player_)) return false;
        Prefix sender;
        std::memcpy(sender.data(), packet.data() + nonceOffset, sender.size());
        const auto& client = player_ ? prefix_ : sender;
        AuthData ad;
        std::memcpy(ad.data(), packet.data(), header);
        std::memcpy(ad.data() + header, client.data(), client.size());
        Sodium::Length written{};
        const auto* prepared = slot->traffic.incoming(sender);
        const auto decrypt = prepared ? sodium_.decryptIetf : sodium_.decrypt;
        auto* body = packet.data() + header;
        // A caller may still own a view of the original packet. Do not
        // leave plaintext there when a valid tag fails session checks.
        auto reject = [&] {
            std::memset(body, 0, packet.size() - overhead);
            return false;
        };
        if (decrypt(body, &written, nullptr, body, packet.size() - header,
                    ad.data(), ad.size(), prepared ? ietfNonce(ad).data() : ad.data() + nonceOffset,
                    (prepared ? *prepared : slot->master).data()) ||
            written != packet.size() - overhead) return reject();
        std::uint64_t number;
        std::memcpy(&number, ad.data() + counterOffset, sizeof number);
        if constexpr (std::endian::native == std::endian::big) number = std::byteswap(number);
        if (!number) return reject();
        if (player_) {
            if (replies_.high && remote_ != sender) return reject();
            if (!replies_.admit(number)) return reject();
            remote_ = sender;
        }
        if (!prepared) slot->traffic.remember(sodium_, slot->master, sender);
        incoming = {{player, client}, number};
        payload = {body, std::size_t(written)};
        return true;
    }
};
}
}
#endif
