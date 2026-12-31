#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cstddef>
#include <cstdint>
// The cartridge toolchain provides <string> for constant evaluation only.
#if !ALPHA_MEGADRIVE && __has_include(<string_view>) && __has_include(<string>)
#include <string>
#include <string_view>
#else
#include <cstring>
#endif

namespace Alpha::Engine {
namespace detail {

#if ALPHA_PS1 || ALPHA_MEGADRIVE
inline constexpr unsigned sharedMessageLimit = 512;
#endif

#if !ALPHA_MEGADRIVE && __has_include(<string_view>) && __has_include(<string>)
using SharedKey = std::string_view;
using SharedValue = std::string;
using SharedCounter = std::int64_t;
#else
using SharedCounter = long long;

class SharedKey {
    const char* data_{};
    std::size_t size_{};
public:
    SharedKey() = default;
    SharedKey(const char* text) : data_(text), size_(text ? std::strlen(text) : 0) {}
    SharedKey(const char* data, std::size_t size) : data_(data), size_(size) {}
    const char* data() const noexcept { return data_; }
    std::size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return !size_; }
    char operator[](std::size_t i) const noexcept { return data_[i]; }
    bool operator==(SharedKey other) const noexcept {
        return size_ == other.size_ && (!size_ || !std::memcmp(data_, other.data_, size_));
    }
};

class SharedValue {
    char data_[sharedMessageLimit + 1]{};
    std::size_t size_{};
public:
    void assign(const char* bytes, std::size_t count) noexcept {
        if (count > sharedMessageLimit || (!bytes && count)) return;
        if (count) std::memcpy(data_, bytes, count);
        size_ = count;
        data_[size_] = 0;
    }
    const char* data() const noexcept { return data_; }
    const char* c_str() const noexcept { return data_; }
    std::size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return !size_; }
    char operator[](std::size_t i) const noexcept { return data_[i]; }
    operator SharedKey() const noexcept { return {data_, size_}; }
    bool operator==(SharedKey other) const noexcept { return SharedKey(*this) == other; }
};
#endif

enum class SharedOp { Set, Push, Get, Take, Add };

struct SharedRequest {
    SharedOp op;
    const char* key;
    std::size_t keySize;
    const char* bytes{};
    std::size_t size{};
    SharedCounter number{};
    void* output{};
    void (*receive)(void*, const char*, std::size_t) noexcept = nullptr;
};

struct SharedService {
    void* context;
    void (*retain)(void*) noexcept;
    void (*release)(void*) noexcept;
    const char* (*access)(void*, SharedRequest&) noexcept;
};

struct SharedOwner {
    const SharedService* const service;
    SharedOwner();
    ~SharedOwner();
    SharedOwner(const SharedOwner&) = delete;
    SharedOwner& operator=(const SharedOwner&) = delete;
};

}

class Shared {
public:
    explicit Shared(const detail::SharedService* service = nullptr) noexcept : service_(service) {
        if (service_) service_->retain(service_->context);
    }
    Shared(const Shared& other) noexcept : Shared(other.service_) {}
    Shared(Shared&& other) noexcept : service_(other.service_) { other.service_ = nullptr; }
    Shared& operator=(Shared other) noexcept {
        const auto* previous = service_;
        service_ = other.service_;
        other.service_ = previous;
        return *this;
    }
    ~Shared() {
        if (service_) service_->release(service_->context);
    }

    [[nodiscard]] Status set(detail::SharedKey key, detail::SharedKey value) const {
        return write(detail::SharedOp::Set, key, value);
    }
    [[nodiscard]] Status push(detail::SharedKey key, detail::SharedKey value) const {
        return write(detail::SharedOp::Push, key, value);
    }
    [[nodiscard]] Result<detail::SharedValue> get(detail::SharedKey key) const {
        return read(detail::SharedOp::Get, key);
    }
    [[nodiscard]] Result<detail::SharedValue> take(detail::SharedKey key) const {
        return read(detail::SharedOp::Take, key);
    }

    [[nodiscard]] Result<detail::SharedCounter> add(detail::SharedKey key, detail::SharedCounter delta) const {
        detail::SharedRequest request{detail::SharedOp::Add, key.data(), key.size()};
        request.number = delta;
        if (auto* error = access(request)) return fail(error);
        return request.number;
    }

private:
    const detail::SharedService* service_;
    const char* access(detail::SharedRequest& request) const noexcept {
        return service_ ? service_->access(service_->context, request) : "Shared storage unavailable";
    }
    Status write(detail::SharedOp op, detail::SharedKey key, detail::SharedKey value) const {
#if ALPHA_PS1 || ALPHA_MEGADRIVE
        if (value.size() > detail::sharedMessageLimit) return fail("Shared message too large");
#endif
        detail::SharedRequest request{op, key.data(), key.size(), value.data(), value.size()};
        if (auto* error = access(request)) return fail(error);
        return {};
    }
    Result<detail::SharedValue> read(detail::SharedOp op, detail::SharedKey key) const {
        detail::SharedValue result;
        detail::SharedRequest request{op, key.data(), key.size()};
        request.output = &result;
        request.receive = [](void* out, const char* data, std::size_t size) noexcept {
            static_cast<detail::SharedValue*>(out)->assign(data, size);
        };
        if (auto* error = access(request)) return fail(error);
        return result;
    }
};

}
