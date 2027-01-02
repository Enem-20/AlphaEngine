#pragma once

#include <Alpha/Contracts/IO.hpp>
#include <vulkan/vulkan_core.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <span>
#include <vector>

namespace Alpha::Engine::Render::vulkan {

// One cache per logical device. Vulkan synchronizes concurrent pipeline
// creation. Read at startup and replace atomically only after render shutdown.
class PipelineCache {
    using Path = std::filesystem::path;
    using Bytes = std::vector<char>;
    static constexpr std::size_t capacity = 32u << 20;
    using Identity = VkPipelineCacheHeaderVersionOne;
    struct Header {
        std::uint32_t schema, driver, abi, bytes, checksum;
        bool operator==(const Header&) const = default;
    };
    VkDevice device_{};
    VkPipelineCache handle_{};
    Path file_;
    Identity id_{};
    std::uint32_t driver_{};
    Header loaded_{};

    static Path directory() {
        if (const auto* overridePath = std::getenv("ALPHA_VULKAN_CACHE_DIR")) return overridePath;
#ifdef _WIN32
        if (const auto* local = std::getenv("LOCALAPPDATA")) return Path(local) / "AlphaEngine" / "Vulkan";
#else
        if (const auto* dir = std::getenv("XDG_CACHE_HOME"); dir && *dir) return Path(dir) / "AlphaEngine" / "Vulkan";
        if (const auto* home = std::getenv("HOME"); home && *home)
            return Path(home) / ".cache" / "AlphaEngine" / "Vulkan";
#endif
        return {};
    }

    Header header(std::span<const char> data) const noexcept {
        // Detect truncated or corrupted driver blobs before using them.
        std::uint32_t hash = 2166136261u;
        for (unsigned char byte : data) hash = (hash ^ byte) * 16777619u;
        return {1, driver_, sizeof(void*), static_cast<std::uint32_t>(data.size()), hash};
    }
    bool matches(std::span<const char> data) const {
        if (data.size() < sizeof(Identity)) return false;
        Identity candidate{};
        std::memcpy(&candidate, data.data(), sizeof(candidate));
        return candidate.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
               candidate.headerSize == sizeof(Identity) && candidate.vendorID == id_.vendorID &&
               candidate.deviceID == id_.deviceID && std::ranges::equal(candidate.pipelineCacheUUID, id_.pipelineCacheUUID);
    }
    Bytes read() {
        if (file_.empty()) return {};
        std::error_code ec;
        const auto length = std::filesystem::file_size(file_, ec);
        if (ec || length < sizeof(Header) + sizeof(Identity) || length > capacity + sizeof(Header)) return {};
        IO::InputFile in(file_, IO::binary);
        Header meta{};
        if (!in.read(reinterpret_cast<char*>(&meta), sizeof(meta)) || meta.bytes != length - sizeof(meta)) return {};
        Bytes bytes(meta.bytes);
        if (!in.read(bytes.data(), bytes.size()) || !matches(bytes) || header(bytes) != meta) return {};
        loaded_ = meta;
        return bytes;
    }
    void save() const {
        if (file_.empty()) return;
        std::size_t size{};
        if (vkGetPipelineCacheData(device_, handle_, &size, nullptr) != VK_SUCCESS ||
            size <= sizeof(Identity) || size > capacity) return;
        Bytes data(size);
        if (vkGetPipelineCacheData(device_, handle_, &size, data.data()) != VK_SUCCESS) return;
        data.resize(size);
        if (!matches(data)) return;
        const auto meta = header(data);
        if (meta == loaded_) return;
        std::error_code ec;
        std::filesystem::create_directories(file_.parent_path(), ec);
        if (ec) return;
        auto temp = file_;
        temp += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
        IO::OutputFile out(temp, IO::binary);
        if (!out) return;
        out.write(reinterpret_cast<const char*>(&meta), sizeof(meta)).write(data.data(), data.size());
        out.close();
        if (out) std::filesystem::rename(temp, file_, ec);
        if (!out || ec) std::filesystem::remove(temp, ec);
    }

public:
    PipelineCache() = default;
    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;
    ~PipelineCache() { close(); }
    VkPipelineCache get() const noexcept { return handle_; }
    bool restored() const noexcept { return loaded_.bytes != 0; }

    void open(VkDevice device, const VkPhysicalDeviceProperties& props, const Path& path = directory()) {
        close();
        device_ = device;
        driver_ = props.driverVersion;
        id_.vendorID = props.vendorID;
        id_.deviceID = props.deviceID;
        std::ranges::copy(props.pipelineCacheUUID, id_.pipelineCacheUUID);
        file_.clear();
        if (!path.empty()) {
            std::string name = std::to_string(props.vendorID) + "-" + std::to_string(props.deviceID) + "-";
            constexpr char hex[] = "0123456789abcdef";
            for (auto b : id_.pipelineCacheUUID) {
                name += hex[b >> 4];
                name += hex[b & 15];
            }
            file_ = path / (name + ".vkcache");
        }
        const auto bytes = read();
        const auto create = [&](std::span<const char> initial) {
            VkPipelineCache temp{};
            const VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, nullptr, 0,
                                                  initial.size(), initial.data()};
            if (vkCreatePipelineCache(device_, &info, nullptr, &temp) != VK_SUCCESS) return false;
            handle_ = temp;
            return true;
        };
        if (!create(bytes) && !bytes.empty()) {
            loaded_ = {};
            create({});
        }
    }
    void close() {
        if (!handle_) return;
        save();
        vkDestroyPipelineCache(device_, handle_, nullptr);
        handle_ = {};
        loaded_ = {};
    }
};

}
