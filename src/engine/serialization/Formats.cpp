#include <Alpha/Engine/Formats.hpp>
#include <Alpha/Engine/detail/DocumentFormat.hpp>
#include "Cbor.hpp"
#include <mutex>

namespace Alpha::Engine {
namespace {

Result<std::string> normalize(std::string_view extension) {
    if (extension.starts_with('.')) extension.remove_prefix(1);
    if (extension.empty() || extension.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != extension.npos)
        return fail("Invalid format name");
    std::string key(extension);
    for (char& ch : key) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    return key;
}

bool binaryExtension(std::string_view name) {
    return name == "asav" || name == "bin" || name == "sav";
}

using Entry = std::shared_ptr<const Format>;

struct Registry {
    std::mutex mutex;
    std::map<std::string, Entry> formats{
        {"json", std::make_shared<Format>(makeFormat(Json::Codec{}))},
        {"cbor", std::make_shared<Format>(detail::encodeCbor, detail::decodeCbor)}
    };
};

Registry& registry() {
    static Registry reg;
    return reg;
}

Result<Entry> lookup(const std::string& key) {
    auto& reg = registry();
    std::lock_guard lock(reg.mutex);
    auto it = reg.formats.find(key);
    if (it == reg.formats.end()) return fail("Unknown serialization format: " + key);
    return it->second;
}

}

bool detail::registeredDocument(std::string_view suffix) {
    auto key = normalize(suffix);
    if (!key) return false;
    auto& reg = registry();
    std::lock_guard lock(reg.mutex);
    return reg.formats.contains(*key);
}

Status registerFormat(std::string_view extension, Format format) {
    auto name = normalize(extension);
    if (!name) return std::unexpected(std::move(name).error());
    if (!format.encode || !format.decode || binaryExtension(*name))
        return fail("Invalid or reserved format: " + *name);
    auto entry = std::make_shared<const Format>(std::move(format));
    auto& reg = registry();
    std::lock_guard lock(reg.mutex);
    if (!reg.formats.try_emplace(*name, std::move(entry)).second)
        return fail("Format already registered: " + *name);
    return {};
}

Status unregisterFormat(std::string_view extension) {
    auto key = normalize(extension);
    if (!key) return std::unexpected(std::move(key).error());
    if (*key == "json" || *key == "cbor") return fail("Cannot remove built-in format: " + *key);
    auto& reg = registry();
    std::unique_lock lock(reg.mutex);
    auto entry = reg.formats.extract(*key);
    lock.unlock();
    if (entry.empty()) return fail("Unknown format: " + *key);
    return {};
}

Result<std::string> fileFormat(const std::filesystem::path& path) {
    if (!path.has_extension()) return {};
    const auto ext = path.extension().u8string();
    auto key = normalize(std::string(ext.begin(), ext.end()));
    if (!key) return key;
    if (binaryExtension(*key)) return {};
    if (auto codec = lookup(*key); !codec) return std::unexpected(std::move(codec).error());
    return key;
}

Result<std::string> encodeDocument(const Value& value, std::string_view format) {
    auto key = normalize(format);
    if (!key) return key;
    auto codec = lookup(*key);
    if (!codec) return std::unexpected(std::move(codec).error());
    auto bytes = (*codec)->encode(value);
    if (!bytes) return bytes;
    if (bytes->size() > binary::maxBytes) return fail("Document too large");
    return bytes;
}

Result<Value> decodeDocument(std::string_view bytes, std::string_view format) {
    if (bytes.size() > binary::maxBytes) return fail("Document too large");
    auto key = normalize(format);
    if (!key) return std::unexpected(std::move(key).error());
    auto codec = lookup(*key);
    if (!codec) return std::unexpected(std::move(codec).error());
    return (*codec)->decode(bytes);
}

}
