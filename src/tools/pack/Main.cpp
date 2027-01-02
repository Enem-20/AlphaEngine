#include <Alpha/Contracts/IO.hpp>
#include <Alpha/Engine/Authoring/AssetPaths.hpp>
#include <Alpha/Engine/Authoring/NetworkTemplates.hpp>
#include "Pack.hpp"
#include "DiscLayout.hpp"
#include "TerrainVersions.hpp"
#include "DiscLocation.hpp"
#include <numeric>
#include <random>

namespace pack {
namespace {
constexpr auto limit = 0x7fffffff / 2048 * 2044;
std::uintmax_t align4(std::uintmax_t n) { return (n + 3) & ~std::uintmax_t(3); }

// The generated level tables already omit network components on offline
// consoles. Drop the same metadata from the archived scene source, including
// projects that keep uncompressed textures and original material files.
std::optional<Bytes> localScene(const fs::path& file) {
    auto data = read(file);
    if (!data.contains("Network") && !data.contains("\\u")) return {};
    auto scene = Codec{}.parse(data);
    if (!scene) error(scene.error());
    auto array = [](Value& parent, View key) -> Array* {
        auto* record = parent.getIf<Object>();
        if (!record) return nullptr;
        auto item = record->find(key);
        return item == record->end() ? nullptr : item->second.getIf<Array>();
    };
    auto* objects = array(*scene, "objects");
    if (!objects) return {};
    const auto templates = Alpha::Engine::Authoring::networkTemplates(*objects);
    bool changed{};
    std::size_t kept{};
    for (std::size_t index = 0; index < objects->size(); ++index) {
        if (templates[index]) { changed = true; continue; }
        auto& object = (*objects)[index];
        auto* components = array(object, "components");
        if (components) changed |= std::erase_if(*components, [&](const Value& component) {
            const auto* type = component.find("type");
            const auto* name = type ? type->getIf<std::string>() : nullptr;
            return name && (*name == "NetworkSession" || *name == "NetworkIdentity" ||
                            *name == "NetworkTransform" || *name == "NetworkAnimator" ||
                            *name == "NetworkPrediction");
        }) != 0;
        if (kept != index) {
            if (auto* item = object.getIf<Object>()) item->try_emplace("id", std::uint64_t(index + 1));
            (*objects)[kept] = std::move(object);
        }
        ++kept;
    }
    if (!changed) return {};
    objects->resize(kept);
    auto result = Codec{}.serialize(*scene);
    if (!result) error(result.error());
    return std::move(*result);
}

std::vector<Entry> collect(const fs::path& root, bool ps1, const fs::path& project, bool localScenes) {
    context = utf8(root);
    std::vector<Entry> entries;
    if (fs::is_symlink(root)) error("Symlinked asset directory");
    if (!fs::exists(root)) return entries;
    std::error_code ec;
    fs::recursive_directory_iterator dir(root, ec);
    if (ec) error(ec.message());
    const TerrainVersions terrain(root, project);
    std::set<std::string> names;
    for (; dir != fs::recursive_directory_iterator{}; dir.increment(ec)) {
        if (ec) error(ec.message());
        auto file = dir->path();
        auto name = utf8(file.lexically_relative(root));
        context = name;
        auto filename = utf8(file.filename());
        auto ext = lower(utf8(file.extension()));
        if (filename.starts_with('.') || (!dir.depth() && (name == "desktop" || name == "shaders"))) {
            dir.disable_recursion_pending();
            continue;
        }
        if (filename == "graphics.json" || ext == ".shade" || ext == ".slang" || ext == ".slangh" ||
            ext == ".avariant" || ext == ".ashader" || ext == ".spv")
            continue;
        if (dir->is_symlink(ec) || ec) error("Symlinked asset");
        if (dir->is_directory(ec)) continue;
        if (!dir->is_regular_file(ec) || name.find_first_of(":\\") != name.npos) error("Unsupported asset path");
        if (terrain.skip(name)) continue;
        // Keep the logical asset key stable. A graph's PS1 material has no shader or GPU bindings.
        if (Alpha::Engine::Authoring::bakedSource(name)) continue;
        if (ps1 && ext==".mat") {
            auto fallback=file;
            fallback+=".ps1.json";
            auto status=fs::symlink_status(fallback,ec);
            if (status.type()!=fs::file_type::not_found) {
                if (ec || !fs::is_regular_file(status)) error("Invalid fixed material fallback");
                file=std::move(fallback);
            }
        }
        auto length = fs::file_size(file,ec);
        if (ec || length > limit) error("Unsupported asset size");
        auto add = [&](std::string key, std::optional<Bytes> data = {}) {
            if (!names.insert(key).second) error("Duplicate asset " + key);
            if (data && fs::is_directory(root / fs::path(reinterpret_cast<const char8_t*>(key.c_str()))))
                error("Asset is also a directory: " + key);
            auto size = data ? data->size() : length;
            entries.push_back({key, file, std::move(data), size, hash(key)});
        };
        if (localScenes && name.starts_with("scenes/") && ext == ".json")
            add(name, localScene(file));
        else if (name.ends_with(".material.json"))
            add(name.substr(0, name.size() - 14) + ".amaterial", texture(file, false, ps1));
        else {
            if (ext != ".amesh") add(name);
            if (imageFile(ext)) add(name + ".amaterial", texture(file, true, ps1));
            if (ext == ".obj" || ext == ".fbx" || ext == ".amesh") add(name + ".amodel", model(file));
        }
    }
    if (ec) error(ec.message());
    std::ranges::sort(entries,
                      [](const Entry& a, const Entry& b) { return std::tie(a.key, a.name) < std::tie(b.key, b.name); });
    return entries;
}

Bytes index(const std::vector<Entry>& entries, const std::vector<U32>& layout) {
    auto start = 16 + 24 * entries.size();
    std::uintmax_t payload = start, size = 0;
    for (auto& e : entries) {
        payload += e.name.size();
        size += align4(e.size);
    }
    payload = align4(payload);
    size += payload;
    if (size > limit) error("Game archive exceeds supported size");
    Bytes data = "APK2";
    u32(data, size);
    u32(data, entries.size());
    u32(data, payload);
    std::vector<U32> offsets(entries.size());
    for (auto i : layout) {
        offsets[i] = payload;
        payload += align4(entries[i].size);
    }
    for (std::size_t i = 0; i < entries.size(); ++i) {
        auto& e = entries[i];
        u32(data, e.key);
        u32(data, start);
        u32(data, e.name.size());
        u32(data, offsets[i]);
        u32(data, e.size);
        start += e.name.size();
    }
    std::vector<U32> order(entries.size());
    std::iota(order.begin(), order.end(), 0);
    std::ranges::sort(order, [&](U32 a, U32 b) { return entries[a].name < entries[b].name; });
    for (auto i : order)
        u32(data, i);
    for (auto& e : entries)
        data += e.name;
    data.resize(align4(data.size()));
    return data;
}

struct Writer {
    static constexpr std::size_t sector = 2048, payload = sector - 4, batch = 32 * sector;
    Alpha::IO::OutputFile stream;
    Bytes pending;
    explicit Writer(const fs::path& path) : stream(path, Alpha::IO::binary) { pending.reserve(batch); }

    void flush() {
        if (!pending.empty() && !stream.write(pending.data(), pending.size())) error("Cannot write archive");
        pending.clear();
    }
    // Keep a CRC per sector but submit adjacent sectors in one write.
    void emit(View chunk) {
        while (!chunk.empty()) {
            const auto room = payload - pending.size() % sector;
            const auto n = std::min(chunk.size(), room);
            pending.append(chunk.substr(0, n));
            chunk.remove_prefix(n);
            if (n == room) {
                u32(pending, crc(View(pending).substr(pending.size() - payload)));
                if (pending.size() == batch) flush();
            }
        }
    }
    void finish() {
        if (const auto used = pending.size() % sector) emit(Bytes(payload - used, 0));
        flush();
        stream.close();
        if (!stream) error("Cannot finish archive");
    }
    void append(const Entry& e) {
        context = e.name;
        if (e.data)
            emit(*e.data);
        else {
            Alpha::IO::InputFile file(e.path, Alpha::IO::binary);
            std::array<char, 65536> buf;
            std::uintmax_t total = 0;
            while (file.read(buf.data(), buf.size()) || file.gcount()) {
                total += file.gcount();
                if (total > e.size) error("Asset changed during packing");
                emit({buf.data(), std::size_t(file.gcount())});
            }
            if (!file.eof() || total != e.size) error("Cannot read asset or size changed");
        }
        emit(Bytes(align4(e.size) - e.size, 0));
    }
};

std::vector<fs::path> temporary;
fs::path stage(const fs::path& path) {
    context = utf8(path);
    std::error_code ec;
    auto parent = path.parent_path();
    if (!parent.empty()) fs::create_directories(parent, ec);
    if (ec) error(ec.message());
    auto dir = parent / (".alpha-pack-" + std::to_string(std::random_device{}()));
    if (!fs::create_directory(dir, ec)) error("Cannot create staging directory");
    temporary.push_back(dir);
    return dir / "data";
}

fs::path destination(const fs::path& path) {
    context = utf8(path);
    std::error_code ec;
    auto status = fs::symlink_status(path, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) error(ec.message());
    if (fs::exists(status) && !fs::is_regular_file(status)) error("Expected a regular output file");
    auto resolved = fs::weakly_canonical(fs::absolute(path, ec), ec);
    if (ec) error(ec.message());
    return resolved;
}

// The archive is the commit point. A failed rename leaves the old archive
// intact, so only a changed header needs a rollback copy.
void publish(const fs::path& archive, const fs::path& output,
             const fs::path& stagedHeader, const fs::path& header) {
    std::error_code ec;
    fs::path backup;
    if (!stagedHeader.empty()) {
        context = utf8(header);
        if (fs::exists(header, ec)) {
            backup = stagedHeader.parent_path() / "previous";
            fs::copy_file(header, backup, ec);
        }
        if (ec) error(ec.message());
        fs::rename(stagedHeader, header, ec);
        if (ec) error(ec.message());
    }
    context = utf8(output);
    fs::rename(archive, output, ec);
    if (!ec) return;
    if (!stagedHeader.empty()) {
        std::error_code rollback;
        if (backup.empty()) fs::remove(header, rollback);
        else fs::rename(backup, header, rollback);
        if (rollback) {
            std::erase(temporary, stagedHeader.parent_path());
            error(ec.message() + "; rollback failed for " + utf8(header) + ": " + rollback.message() +
                  (backup.empty() ? "" : " (backup " + utf8(backup) + ")"));
        }
    }
    error(ec.message());
}

int run(int argc, auto** argv) {
    std::atexit([] {
        std::error_code ec;
        for (auto& dir : temporary)
            fs::remove_all(dir, ec);
    });
    if (argc == 7 && (fs::path(argv[1]) == "--ps1-location" || fs::path(argv[1]) == "--require-ps1-location")) {
        auto output = destination(argv[6]);
        auto temp = stage(output);
        stageDiscExecutable(argv[2], argv[3], argv[4], argv[5], temp, fs::path(argv[1]) == "--require-ps1-location");
        publish(temp, output, {}, {});
        return 0;
    }
    bool ps1 = false, omit = false, localScenes = false;
    fs::path project;
    std::vector<fs::path> args;
    for (int i = 1; i < argc; ++i) {
        fs::path arg(argv[i]);
        if (arg == "--terrain-project") {
            if (++i >= argc || !project.empty()) error("Expected one terrain project directory");
            project = argv[i];
        } else if (arg == "--ps1")
            ps1 = true;
        else if (arg == "--local-scenes")
            localScenes = true;
        else if (arg == "--omit-sources")
            omit = true;
        else
            args.push_back(arg);
    }
    if (args.size() != 2 && args.size() != 3) error("Usage: AlphaPack ROOT OUTPUT [HEADER] [--ps1] [--local-scenes] [--omit-sources] [--terrain-project ROOT]");
    auto output = destination(args[1]);
    if (args.size() == 3) {
        auto header = destination(args[2]);
        std::error_code ec;
        if (output == header || fs::equivalent(output, header, ec)
#ifdef _WIN32
            || lower(utf8(output)) == lower(utf8(header))
#endif
        ) error("Archive and header must have different paths");
    }
    auto entries = collect(args[0], ps1, project, ps1 || localScenes);
    auto header = args.size() == 3 ? bindings(entries) : "";
    if (omit)
        std::erase_if(entries, [](const Entry& e) {
            auto name = lower(e.name);
            return imageFile(name) || name.ends_with(".obj") || name.ends_with(".fbx");
        });
    std::vector<U32> layout(entries.size());
    std::iota(layout.begin(), layout.end(), 0);
    if (ps1) orderDiscPayload(layout, entries);
    auto data = index(entries, layout);
    auto archive = stage(args[1]);
    Writer writer(archive);
    writer.emit(data);
    for (auto i : layout)
        writer.append(entries[i]);
    writer.finish();
    fs::path temp;
    if (args.size() == 3) context = utf8(args[2]);
    if (args.size() == 3 && (!fs::exists(args[2]) || read(args[2]) != header)) {
        temp = stage(args[2]);
        Alpha::IO::OutputFile out(temp, Alpha::IO::binary);
        out << header;
        out.close();
        if (!out) error("Cannot write bindings");
    }
    publish(archive, args[1], temp, temp.empty() ? fs::path{} : args[2]);
    return 0;
}
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) { return pack::run(argc, argv); }
#else
int main(int argc, char** argv) { return pack::run(argc, argv); }
#endif
