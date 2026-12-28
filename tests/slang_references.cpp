#include "Check.hpp"
#include "../src/tools/editor/code/SlangReferences.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <thread>

namespace {
using namespace Editor;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

void check(const fs::path& root) {
    const auto file = root / "main.slang", header = root / "shared.slangh", third = root / "other.slang";
    const std::string head = "\n/* \xf0\x9f\x90\x88 */ struct Obj { float amount; };\n";
    std::string source = "#include \"shared.slangh\"\n"
                         "float test(Obj object){ return object.amount; }\n"
                         "float example(){float amount=3;return amount;}\n"
                         "// amount\n";
    const std::string other = "#include \"shared.slangh\"\r\nfloat otherTest(Obj obj){return obj.amount;}\r\n";
    CHECK(std::ofstream(file) << "// draft\n");
    CHECK(std::ofstream(header) << "struct Obj { float unrelated; };\n");
    CHECK(std::ofstream(third, std::ios::binary) << other);
    CHECK(fs::create_directory(root / "build"));
    CHECK(std::ofstream(root / "build/ignored.slang") << "float f(){return amount;}\n");

    SlangReferences client;
    auto start = [&](bool declaration, std::string replacement) {
        const auto& text = declaration ? head : source;
        client.start(root, root / "build", declaration ? header : file, lspPosition(text, text.find("amount") + 2),
                     "amount", std::move(replacement), {{file, source}, {header, head}});
    };
    auto wait = [&]() -> LspClient::Reply {
        const auto deadline = Clock::now() + 15s;
        while (client.busy() && Clock::now() < deadline) {
            if (auto reply = client.poll()) return std::move(*reply);
            std::this_thread::sleep_for(2ms);
        }
        test::failed("Missing slangd result", __FILE__, __LINE__);
    };
    start(false, {});
    client.cancel();
    CHECK(!client.busy() && !client.poll());
    start(true, {});
    const auto refs = wait();
    CHECK(refs.action == LspAction::References && refs.error.empty() && refs.targets.size() == 3);
    start(false, "price");
    const auto edits = wait();
    CHECK(edits.action == LspAction::Rename && edits.error.empty() && edits.edits.size() == 3);
    auto verify = [&](const fs::path& path, const std::string& text) {
        auto matches = [&](const auto& item) {
            const auto first = text.find("amount");
            return item.path == path && lspOffset(text, item.range.start) == first &&
                   lspOffset(text, item.range.end) == first + 6;
        };
        CHECK(std::ranges::any_of(refs.targets, matches));
        const auto edit = std::ranges::find_if(edits.edits, matches);
        CHECK(edit != edits.edits.end() && edit->text == "price");
    };
    verify(file, source);
    verify(header, head);
    verify(third, other);

    start(true, "test");
    const auto collision = wait();
    CHECK(!collision.error.empty() && collision.edits.empty());
    source += "float broken(){return amount;}\n";
    start(false, "price");
    const auto incomplete = wait();
    CHECK(!incomplete.error.empty() && incomplete.edits.empty());
    for (int i = 0; i < 513; ++i) source += "amount ";
    start(false, "price");
    const auto capped = wait();
    CHECK(!capped.error.empty() && capped.edits.empty());
    std::string disk;
    CHECK(std::getline(std::ifstream(file), disk) && disk == "// draft");
}
}

int main(int argc, char** argv) {
    if (argc > 1 && *argv[1]) {
        const auto path = fs::absolute(argv[1]);
#if defined(_WIN32)
        CHECK(!_wputenv_s(L"ALPHA_SLANGD", path.c_str()));
#else
        CHECK(!setenv("ALPHA_SLANGD", path.c_str(), 1));
#endif
    }
    const auto root =
        fs::temp_directory_path() / ("alpha-slang-" + std::to_string(Clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(root));
    check(root);
    CHECK(fs::remove_all(root));
}
