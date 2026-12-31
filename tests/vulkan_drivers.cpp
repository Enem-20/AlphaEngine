#include "Check.hpp"
#include <fstream>
#include "vulkan/DriverSelection.hpp"

using namespace Alpha::Engine::Render::vulkan;

int main() {
    char pattern[] = "vk-test-XXXXXX";
    CHECK(::mkdtemp(pattern));
    const fs::path root(pattern);
    const auto card = root / "card10";
    const auto output = root / "card10-DP-1";
    fs::create_directories(card / "device");
    fs::create_directory(output);
    fs::create_symlink("../../drivers/example", card / "device/driver");
    std::ofstream(output / "enabled") << "disabled\n";
    CHECK(displayDriver(root).empty());
    std::ofstream(output / "enabled") << "enabled\n";
    CHECK(displayDriver(root) == "example");
    fs::create_directory(root / "card10-HDMI-A-2");
    std::ofstream(root / "card10-HDMI-A-2/enabled") << "enabled\n";
    CHECK(displayDriver(root) == "example");
    fs::create_directory(root / "card2-DP-2");
    std::ofstream(root / "card2-DP-2/enabled") << "enabled\n";
    CHECK(displayDriver(root).empty());
    CHECK(manifest({root}, "example").empty());
    std::ofstream(root / "example2_icd.json") << "{}";
    std::ofstream(root / "example_icd.json") << "{}";
    CHECK(manifest({root / "missing", root}, "example") == (root / "example_icd.json").string());
    std::ofstream(card / "example_icd.json") << "{}";
    CHECK(manifest({root, card}, "example").empty());
    std::ofstream(root / "example_icd.other.json") << "{}";
    CHECK(manifest({root}, "example").empty());
    fs::remove_all(root);

    for (auto name : selectionVariables) ::unsetenv(name);
    auto select = [] { return std::string("example_icd.json"); };
    auto selected = [] {
        const char* value = std::getenv("VK_DRIVER_FILES");
        return std::string_view(value ? value : "");
    };
    unsigned attempts{};
    CHECK(DriverSelection::open([&](DriverSelection& drivers) {
        ++attempts;
        auto result = drivers.load([&] {
            CHECK(selected() == (attempts == 1 ? "example_icd.json" : ""));
            return attempts == 2;
        });
        CHECK(selected().empty());
        return result;
    }, select));
    CHECK(attempts == 2);
    attempts = 0;
    CHECK(DriverSelection::open([&](DriverSelection& drivers) {
        ++attempts;
        return drivers.load([&] { return selected() == "example_icd.json"; });
    }, select));
    CHECK(attempts == 1 && selected().empty());
    for (auto name : selectionVariables) {
        ::setenv(name, "explicit", 1);
        attempts = 0;
        CHECK(!DriverSelection::open([&](DriverSelection& drivers) {
            ++attempts;
            return drivers.load([&] {
                CHECK(selected() == (std::string_view(name) == "VK_DRIVER_FILES" ? "explicit" : ""));
                return false;
            });
        }, select));
        CHECK(attempts == 1 && std::string_view(std::getenv(name)) == "explicit");
        ::unsetenv(name);
    }
}
