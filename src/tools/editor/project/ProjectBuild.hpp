#pragma once
#include "EditorProject.hpp"
#include "ProjectLocation.hpp"
#include <Alpha/Engine/System.hpp>
#include <algorithm>
#include <cstdlib>
#include <Alpha/Contracts/IO.hpp>
#include <iterator>

namespace Editor {
class ProjectBuild {
    using Path = std::filesystem::path;
    EditorProject& project;
    static bool run(const char* const* args) {
        std::size_t count{};
        while (args[count]) ++count;
        auto status = Alpha::Engine::runProcess(std::span<const char* const>(args, count));
        if (!status) Alpha::IO::err() << status.error() << '\n';
        return bool(status);
    }
    static Path editorSdk() {
        namespace fs = std::filesystem;
        const fs::path init = "lib/cmake/AlphaEngine/EditorBuild.cmake";
        if (auto sdk = std::getenv("ALPHA_ENGINE_ROOT"); sdk && *sdk)
            return fs::path(sdk);
        if (auto base = Alpha::Engine::executableDirectory(nullptr); base) {
            auto prefix = (*base / "..").lexically_normal();
            std::error_code ec;
            if (fs::is_regular_file(prefix/init,ec)) return prefix;
            return prefix/"install";
        }
        return {};
    }
    static bool restoreLocalSdk(const Path& sdk) {
        if (sdk.empty()) return true;
        auto base = Alpha::Engine::executableDirectory(nullptr);
        if (!base) return true;
        const auto build = (*base / "..").lexically_normal();
        if (sdk.lexically_normal() != build / "install") return true;
        std::error_code ec;
        const auto package = sdk / "lib/cmake/AlphaEngine";
        if (std::filesystem::is_regular_file(package / "LocalSDK.cmake", ec) &&
            std::filesystem::is_regular_file(package / "EditorBuild.cmake", ec) &&
            std::filesystem::is_regular_file(package / "AlphaEngineConfig.cmake", ec))
            return true;
        if (!std::filesystem::is_regular_file(build / "cmake_install.cmake", ec) ||
            !std::filesystem::is_regular_file(build / "EditorBuild.cmake", ec))
            return true;
        const auto directory = build.string();
        const auto prefix = sdk.string();
        const char* args[]{"cmake", "--install", directory.c_str(), "--prefix", prefix.c_str(), nullptr};
        Alpha::IO::out() << "Restoring AlphaEngine SDK in " << sdk << '\n';
        return run(args);
    }
    static bool changed(const Path& path, std::filesystem::file_time_type stamp) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::exists(path,ec)) return bool(ec);
        if (fs::last_write_time(path,ec) > stamp || ec) return true;
        if (!fs::is_directory(path,ec)) return bool(ec);
        for (fs::recursive_directory_iterator it(path,ec), end; !ec && it!=end; it.increment(ec)) {
            if (it->last_write_time(ec) > stamp || ec) return true;
        }
        return bool(ec);
    }
    // A checkout or SDK restore can move timestamps backwards. Allow the fast
    // path only for byte-identical generated identities. CMake handles legacy
    // bundles, equivalent JSON formatting and detailed mismatch diagnostics.
    bool sameSdk() const {
        std::error_code ec;
        auto lock = project.root / "AlphaEngine.lock.json";
        if (!std::filesystem::exists(lock, ec)) return !ec;
        Alpha::IO::InputFile expected(lock);
        Alpha::IO::InputFile installed(Path(project.sdk) / "lib/cmake/AlphaEngine/SDKVersion.json");
        if (!expected || !installed) return false;
        const auto wanted = expected.rest();
        return !wanted.empty() && !expected.bad() && installed.rest() == wanted && !installed.bad();
    }
    bool current(const Path& marker) const {
        namespace fs = std::filesystem;
        std::error_code ec;
        const auto stamp = fs::last_write_time(marker,ec);
        if (ec || !fs::is_regular_file(project.bin/project.library,ec) ||
            !fs::is_regular_file(project.build/"build.ninja",ec)) return false;
        for (auto input : {"CMakeLists.txt","AlphaEngine.lock.json","game.features.cmake","game.platforms.json","limits.json",
                           "import.settings.json","imports","animation-sources","src","include","cmake","tools","assets","editor"})
            if (changed(project.root/input,stamp)) return false;
        if (!project.sdk.empty()) {
            auto installed = Path(project.sdk)/"lib/cmake/AlphaEngine/sdk.stamp";
            if (fs::last_write_time(installed,ec) > stamp || ec) return false;
        }
        return !changed(project.build/"editor.project",stamp);
    }
    bool configure(const char* preset, const Path& init) const {
        namespace fs = std::filesystem;
        auto dir = project.root.string();
        std::error_code ec;
        if (!init.empty()) {
            if (!fs::is_regular_file(init,ec)) {
                Alpha::IO::err() << "Missing editor SDK at " << init << ". Build the native editor workflow or set ALPHA_ENGINE_ROOT.\n";
                return false;
            }
            auto cache = init.string();
            auto out = project.build.string();
            const char* args[]{"cmake","--fresh","-S",dir.c_str(),"-B",out.c_str(),
                               "-G","Ninja","-C",cache.c_str(),nullptr};
            return run(args);
        }
        const char* args[]{"cmake","--fresh","-S",dir.c_str(),"--preset",preset,nullptr};
        return run(args);
    }

  public:
    explicit ProjectBuild(EditorProject& value) : project(value) {}
    static Alpha::Engine::Result<Path> localSdk() {
        auto sdk = editorSdk();
        std::error_code ec;
        if (sdk.empty() || !restoreLocalSdk(sdk) ||
            !std::filesystem::is_regular_file(sdk / "lib/cmake/AlphaEngine/EditorBuild.cmake", ec))
            return Alpha::Engine::fail("Install the editor SDK or set ALPHA_ENGINE_ROOT.");
        return sdk;
    }
    bool open(const Path& directory, auto&& prepareAssets) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto& root = project.root;
        auto& build = project.build;
        root = ProjectLocation::root(directory);
        if (root.empty()) return false;
        if (auto status = prepareAssets(root); !status) {
            Alpha::IO::err() << "Cannot synchronize project assets: " << status.error() << '\n';
            return false;
        }
#if defined(_WIN32)
        const char* preset = "windows-editor";
#elif defined(__APPLE__)
        const char* preset = "macos-editor";
#else
        const char* preset = "linux-editor";
#endif
        build = root/"build"/preset;
        project.bin = build/"bin";
        const bool hasManifest = project.readManifest();
        if (!restoreLocalSdk(Path(project.sdk))) return false;
        Path sdk;
        if (fs::exists(root/"cmake/ManagedToolchain.cmake",ec)) {
            sdk = editorSdk();
            if (!restoreLocalSdk(sdk)) return false;
            const auto* explicitSdk = std::getenv("ALPHA_ENGINE_ROOT");
            if (!(explicitSdk && *explicitSdk) &&
                !fs::is_regular_file(sdk / "lib/cmake/AlphaEngine/EditorBuild.cmake", ec) &&
                fs::is_regular_file(root/"external/preloaded/toolchain-manager/toolchains/Acquire.cmake", ec))
                sdk.clear();
        }
        const auto init = sdk.empty() ? Path{} : sdk / "lib/cmake/AlphaEngine/EditorBuild.cmake";
        const auto marker = build/"editor.ready";
        if (!hasManifest || !sameSdk() || !fs::is_regular_file(build/"CMakeCache.txt",ec) ||
            !fs::is_regular_file(build/"build.ninja",ec) ||
            !fs::is_regular_file(project.cmake,ec) ||
            (!init.empty() && !fs::equivalent(init,Path(project.sdk)/"lib/cmake/AlphaEngine/EditorBuild.cmake",ec))) {
            if (!configure(preset,init) || !project.readManifest()) return false;
        } else if (!fs::is_regular_file(build/"compile_commands.json",ec)) {
            const auto source = root.string(), out = build.string();
            const char* args[]{project.cmake.c_str(), "-S", source.c_str(), "-B", out.c_str(),
                               "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", nullptr};
            if (!run(args) || !project.readManifest()) return false;
        } else if (current(marker)) return true;
        auto dir = build.string();
        const char* compile[]{project.cmake.c_str(),"--build",dir.c_str(),"--target",project.target.c_str(),nullptr};
        const auto started = fs::file_time_type::clock::now();
        if (!run(compile) || !project.readManifest() || !fs::is_regular_file(project.bin/project.library,ec))
            return false;
        if (Alpha::IO::OutputFile{marker}) fs::last_write_time(marker,started,ec);
        return true;
    }
};
}
