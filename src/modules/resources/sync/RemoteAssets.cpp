#include "RemoteAssets.hpp"

#include <curl/curl.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <thread>

namespace Alpha::Engine::detail {
namespace {
using namespace std::literals;
constexpr std::size_t maxPayload = 16 * 1024 * 1024;
constexpr auto digits = "0123456789abcdef"sv;
using Bytes = std::shared_ptr<const std::string>;
struct File {
    Bytes bytes;
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest;
    std::uint64_t version{};
};
using Bundle = std::map<std::string, File, std::less<>>;

std::string hex(std::string_view bytes) {
    std::string result;
    result.reserve(bytes.size() * 2);
    for (unsigned char byte : bytes) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

std::string mac(std::string_view key, std::string_view message) {
    unsigned char bytes[SHA256_DIGEST_LENGTH];
    if (!HMAC(EVP_sha256(), key.data(), int(key.size()),
              reinterpret_cast<const unsigned char*>(message.data()), message.size(), bytes, nullptr))
        return {};
    return {reinterpret_cast<const char*>(bytes), sizeof(bytes)};
}

bool allowed(std::string_view path) {
    if (path == "graphics.json") return true;
    const bool profile = path.starts_with("graphics/") && path.ends_with(".json");
    if (path.empty() || path.size() > 512 ||
        path.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./ ") != path.npos)
        return false;
    for (;;) {
        auto slash = path.find('/');
        auto part = path.substr(0, slash);
        if (part.empty() || part.front() == '.' || part.front() == ' ' ||
            part.back() == '.' || part.back() == ' ') return false;
        if (slash == path.npos) break;
        path.remove_prefix(slash + 1);
    }
    for (auto suffix : {".ashader", ".mat", ".png", ".jpg", ".jpeg", ".bmp", ".obj", ".fbx", ".wav"})
        if (path.ends_with(suffix)) return true;
    return profile;
}

bool decode(std::string_view bytes, Bundle& next) {
    while (!bytes.empty()) {
        if (bytes.size() < 6 || next.size() >= 1024) return false;
        auto length = [&](unsigned count) {
            std::uint32_t n{};
            while (count--) {
                n = (n << 8) | static_cast<unsigned char>(bytes.front());
                bytes.remove_prefix(1);
            }
            return n;
        };
        const auto size = length(2);
        const auto count = length(4);
        if (size > bytes.size() || count > bytes.size() - size) return false;
        auto name = bytes.substr(0, size);
        if (!allowed(name)) return false;
        auto [it, inserted] = next.try_emplace(std::string(name));
        if (!inserted) return false;
        if (!SHA256(reinterpret_cast<const unsigned char*>(bytes.data() + size), count,
                    it->second.digest.data())) return false;
        it->second.bytes = std::make_shared<const std::string>(bytes.substr(size, count));
        bytes.remove_prefix(size + count);
    }
    return true;
}

std::size_t append(char* bytes, std::size_t width, std::size_t count, void* context) noexcept {
    auto& result = *static_cast<std::string*>(context);
    if (width != 1 || count > maxPayload + SHA256_DIGEST_LENGTH - result.size()) return 0;
    result.append(bytes, count);
    return count;
}

enum class Update { Failed, Unchanged, Changed };

Update fetch(CURL* curl, const std::string& endpoint, const std::string& key,
             std::string& revision, Bundle& next) {
    std::array<unsigned char, 16> random;
    if (RAND_bytes(random.data(), int(random.size())) != 1) return Update::Failed;
    const auto nonce = hex({reinterpret_cast<const char*>(random.data()), random.size()});
    const auto path = "/v1/" + nonce + "/" + revision;
    auto auth = mac(key, "request " + path);
    if (auth.empty()) return Update::Failed;
    const auto header = "Authorization: Bearer " + hex(auth);
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(
        curl_slist_append(nullptr, header.c_str()), curl_slist_free_all);
    std::string response;
    if (!headers || curl_easy_setopt(curl, CURLOPT_PROXY, "") ||
        curl_easy_setopt(curl, CURLOPT_URL, (endpoint + path).c_str()) ||
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers.get()) ||
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L) ||
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 1500L) ||
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append) ||
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response) ||
        curl_easy_perform(curl) != CURLE_OK) return Update::Failed;
    long status = 0;
    if (curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status)) return Update::Failed;
    if (status == 304) return Update::Unchanged;
    if (status != 200 || response.size() < SHA256_DIGEST_LENGTH) return Update::Failed;
    const auto payload = std::string_view(response).substr(SHA256_DIGEST_LENGTH);
    unsigned char digest[SHA256_DIGEST_LENGTH];
    if (!SHA256(reinterpret_cast<const unsigned char*>(payload.data()), payload.size(), digest))
        return Update::Failed;
    auto id = hex({reinterpret_cast<const char*>(digest), sizeof(digest)});
    auto tag = mac(key, "reply " + nonce + id);
    if (tag.empty() || CRYPTO_memcmp(response.data(), tag.data(), tag.size()) != 0) return Update::Failed;
    if (id == revision) return Update::Unchanged;
    if (!decode(payload, next)) return Update::Failed;
    revision = std::move(id);
    return Update::Changed;
}

std::string_view relativeName(const char* name, std::string& storage) {
    std::string_view path(name);
#ifdef _WIN32
    const auto separators = "/\\"sv;
#else
    const auto separators = "/"sv;
#endif
    while (path.starts_with("./")) path.remove_prefix(2);
    if (!path.contains("//") && !path.contains("/./") && !path.contains('\\')) return path;
    while (!path.empty()) {
        auto i = path.find_first_of(separators);
        auto part = path.substr(0, i);
        if (!part.empty() && part != ".") {
            if (!storage.empty()) storage += '/';
            storage += part;
        }
        if (i == path.npos) break;
        path.remove_prefix(i + 1);
    }
    return storage;
}
}

struct RemoteAssets::State {
    const Host& host;
    std::mutex mutex;
    Bundle current, pending, delivered;
    std::atomic_bool ready{}, diagnostic{};
    std::jthread worker;

    State(const Host& h, std::string endpoint, std::string key)
        : host(h), worker([this, url = std::move(endpoint), secret = std::move(key)](std::stop_token stop) {
            std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
            std::string revision = "-";
            std::mutex waitMutex;
            std::condition_variable_any wake;
            bool failed = false;
            if (!curl) diagnostic.store(true, std::memory_order_relaxed);
            while (curl && !stop.stop_requested()) {
                Bundle next;
                auto status = fetch(curl.get(), url, secret, revision, next);
                if (status == Update::Changed) {
                    std::lock_guard guard(mutex);
                    pending.swap(next);
                    ready.store(true, std::memory_order_release);
                }
                if (!failed && status == Update::Failed) diagnostic.store(true, std::memory_order_relaxed);
                failed = status == Update::Failed;
                std::unique_lock lock(waitMutex);
                wake.wait_for(lock, stop, failed ? 1s : 250ms, [] { return false; });
            }
        }) {}
};

RemoteAssets::RemoteAssets(const Host& host) {
    auto* secret = std::getenv("ALPHA_ASSET_KEY");
    if (!secret || !*secret) return;
    const std::string_view key(secret);
    const char* port = std::getenv("ALPHA_ASSET_PORT");
    if (!port) port = "51743";
    unsigned number{};
    const auto end = port + std::char_traits<char>::length(port);
    auto [last, error] = std::from_chars(port, end, number);
    if (!host.nextResourceVersion || key.size() != 64 || key.find_first_not_of(digits) != key.npos ||
        error != std::errc{} || last != end || !number || number > 65535 ||
        curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        if (host.log) host.log(host.context, "Cannot initialize remote assets. Check ALPHA_ASSET_KEY and ALPHA_ASSET_PORT.");
        return;
    }
    state_ = std::make_unique<State>(host, "http://127.0.0.1:" + std::to_string(number), secret);
}

RemoteAssets::~RemoteAssets() {
    if (state_) {
        state_.reset();
        curl_global_cleanup();
    }
}

bool RemoteAssets::changed() noexcept {
    if (!state_) return false;
    if (state_->diagnostic.load(std::memory_order_relaxed) && state_->host.log) {
        state_->diagnostic.store(false, std::memory_order_relaxed);
        state_->host.log(state_->host.context, "Remote assets unavailable or rejected. Keeping the last accepted snapshot.");
    }
    if (!state_->ready.load(std::memory_order_acquire)) return false;
    Bundle previous;
    std::lock_guard guard(state_->mutex);
    state_->ready.store(false, std::memory_order_relaxed);
    for (auto& [name, file] : state_->pending) {
        auto it = state_->current.find(name);
        if (it != state_->current.end() && file.digest == it->second.digest)
            file.version = it->second.version;
        else file.version = state_->host.nextResourceVersion(state_->host.context);
    }
    previous.swap(state_->current);
    state_->current.swap(state_->pending);
    if (const auto enabled = state_->host.autoReloadResource)
        std::erase_if(state_->delivered, [&](const auto& entry) {
            return enabled(state_->host.context, entry.first.c_str());
        });
    return true;
}

bool RemoteAssets::read(const char* name, Receive receive, void* context, bool cachedOnly) const noexcept {
    if (!state_) return false;
    Bytes bytes;
    std::uint64_t version;
    {
        std::string storage;
        std::lock_guard guard(state_->mutex);
        auto& source = cachedOnly ? state_->delivered : state_->current;
        auto it = source.find(relativeName(name, storage));
        if (it == source.end()) return false;
        if (!cachedOnly && state_->host.autoReloadResource)
            state_->delivered.insert_or_assign(it->first, it->second);
        bytes = it->second.bytes;
        version = it->second.version;
    }
    receive(context, bytes->data(), bytes->size(), version);
    return true;
}

void RemoteAssets::invalidate(const char* name) noexcept {
    if (!state_) return;
    std::string storage;
    std::lock_guard guard(state_->mutex);
    const auto key = relativeName(name, storage);
    if (auto served = state_->delivered.find(key); served != state_->delivered.end())
        state_->delivered.erase(served);
    auto it = state_->current.find(key);
    if (it != state_->current.end())
        it->second.version = state_->host.nextResourceVersion(state_->host.context);
}

}
