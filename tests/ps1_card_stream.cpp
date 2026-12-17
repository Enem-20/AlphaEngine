#include <Alpha/Engine/GameSlot.hpp>
#include <fstream>
#include <string_view>

int cardProbe() {
    using std::ios;
    const auto path = std::filesystem::path("/saves") / "TEST_7-A";
    if (std::ofstream("GAME.PAK") || std::ofstream("/materials/glider.amaterial") ||
        std::ofstream("saves/lower") || std::ofstream("saves/ABCDEFGHIJKL") ||
        std::ofstream("saves/../NAME")) return 1;
    std::fstream asset("materials/glider.amaterial", ios::in | ios::binary);
    if (!asset || asset.get() != 'A' || asset.put('!')) return 2;
    std::ofstream output(path, ios::binary);
    if (!output || !output.write("one\ntwo", 7) || output.tellp() != 7 || !output.flush()) return 3;
    if (!output.seekp(-3, ios::end).write("TWO", 3)) return 4;
    output.close();
    if (output.fail()) return 5;
    std::fstream edit("saves/TEST_7-A");
    std::string line;
    if (!std::getline(edit, line) || line != "one" || edit.tellg() != 4 || edit.tellp() != 4) return 6;
    if (!edit.seekp(0).put('O').seekg(4) || edit.get() != 'T') return 7;
    edit.close();
    if (edit.fail()) return 8;
    {
        std::ofstream append(path, ios::app);
        if (!append.seekp(0).put('!') || append.tellp() != 8) return 9;
    }
    static const char data[Alpha::Engine::GameSlot::capacity]{};
    {
        std::ofstream overflow(path);
        if (!overflow.write(data, sizeof(data)) || overflow.put('!') || !overflow.bad()) return 10;
        overflow.clear();
        overflow.close();
        if (!overflow.fail()) return 11;
    }
    std::ofstream empty(path);
    empty.close();
    if (!empty.fail()) return 12;
    char buffer[8];
    auto count = Alpha::Engine::GameSlot::read("TEST_7-A", buffer, sizeof(buffer));
    if (!count || *count != 8 || std::string_view(buffer, 8) != "One\nTWO!") return 13;
    std::ifstream input(path, ios::ate);
    if (input.tellg() != 8 || !input.seekg(0).read(buffer, 8) || input.gcount() != 8) return 14;
    return std::string_view(buffer, 8) == "One\nTWO!" ? 0 : 15;
}
