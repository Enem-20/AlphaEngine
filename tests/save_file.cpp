#include "Check.hpp"
#include <Alpha/Engine/SaveFile.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <future>
#include <iterator>
#include <vector>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

int main() {
    const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
    std::error_code ec;
    auto entries = [&](const fs::path& directory) {
        std::size_t count = 0;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec))
            ++count;
        CHECK(!ec);
        return count;
    };
    const auto root = fs::temp_directory_path(ec) / ("alpha-save-" + std::to_string(id));
    CHECK(!ec && fs::create_directory(root, ec));
#if !ALPHA_DOCUMENT_FORMATS
    CHECK_ERROR(saveFile(root / "unsupported.cbor", 1));
    CHECK_ERROR(saveFile(root / "unsupported.JSON", 1));
#endif
    const auto path = root / u8"сохранения" / u8"слот-1.asav";
    CHECK_ERROR(readSaveFile(path));
    MUST(writeSaveFile(path, {}));
    CHECK(MUST(readSaveFile(path)).empty());
    MUST(writeSaveFile(path, "123456789"));
    const std::string golden{"ASAV\x01\0\0\0\x09\0\0\0\x26\x39\xf4\xcb" "123456789", 25};
    {
        std::ifstream input(path, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(input), {}};
        CHECK(bytes == golden);
    }
    const auto reject = [&](std::string bytes) {
        std::ofstream(path, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        CHECK_ERROR(readSaveFile(path));
    };
    for (auto index : {0u, 4u, 8u, 11u, 12u, 16u}) {
        auto bad = golden;
        bad[index] ^= 0x40;
        reject(bad);
    }
    reject(golden.substr(0, 5));
    reject(golden.substr(0, 24));
    reject(golden + "x");

    const std::vector<std::string> items{"coin", std::string("a\0b", 3), ""};
    MUST(saveFile(path, items));
    CHECK(MUST(loadFile<std::vector<std::string>>(path)) == items);
    CHECK_ERROR(loadFile<std::string>(path));
    CHECK_ERROR(writeSaveFile(path.parent_path(), "invalid target"));
    CHECK(MUST(loadFile<std::vector<std::string>>(path)) == items);
    CHECK(entries(root) == 1);

    std::vector<std::string> payloads;
    for (char c : {'a', 'b', 'c', 'd'}) payloads.emplace_back(65536, c);
    std::vector<std::future<Status>> writes;
    for (const auto& data : payloads)
        writes.push_back(std::async(std::launch::async, [&path, &data] { return writeSaveFile(path, data); }));
    for (auto& write : writes) MUST(write.get());
    const auto last = MUST(readSaveFile(path));
    CHECK(std::find(payloads.begin(), payloads.end(), last) != payloads.end());
    CHECK(entries(path.parent_path()) == 1);

    const auto document = root / u8"документы" / u8"данные.txt";
    CHECK_ERROR(readDocumentFile(document));
    const std::string text = "plain\r\ntext\n";
    fs::create_directories(document.parent_path(), ec);
    MUST(createDocumentFile(document, text));
    CHECK_ERROR(createDocumentFile(document, "overwrite"));
    CHECK(fs::file_size(document, ec) == text.size());
    CHECK(MUST(readDocumentFile(document)) == text);
    CHECK_ERROR(readSaveFile(document));
    MUST(writeDocumentFile(document, golden));
    CHECK(MUST(readDocumentFile(document)) == golden);
    CHECK(MUST(readSaveFile(document)) == "123456789");
    CHECK_ERROR(writeDocumentFile(document.parent_path(), "invalid target"));
    CHECK(MUST(readDocumentFile(document)) == golden);
    CHECK(entries(root) == 2);
    MUST(writeDocumentFile(document, {}));
    CHECK(MUST(readDocumentFile(document)).empty());
    CHECK(fs::file_size(document, ec) == 0);
    fs::remove_all(root, ec);
    CHECK(!ec);
}
