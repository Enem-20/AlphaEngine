#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <string_view>
#include <utility>

int streamProbe() {
    const auto start = std::chrono::steady_clock::now();
    using std::ios;
    char name[] = "materials/glider.amaterial";
    char buf[8]{};
    std::ifstream input(name, ios::binary);
    if (!input.is_open() || !input.good() || input.tellg() != 0) return 1;
    if (input.peek() != 'A' || input.gcount() || input.tellg()) return 2;
    if (!input.read(buf, 4) || input.gcount() != 4 || std::string_view(buf, 4) != "AMT2") return 3;
    if (input.get() != 32 || input.gcount() != 1 || input.tellg() != 5) return 4;
    char c = 1;
    if (!input.get(c) || c != 0 || input.tellg() != 6) return 5;

    const auto path = std::filesystem::path("/materials") / "./glider.amaterial";
    std::ifstream second(path, std::ios_base::ate | ios::binary);
    if (!second || second.tellg() != 594 || input.tellg() != 6) return 6;
    if (second.peek() != -1 || !second.eof() || second.fail()) return 7;
    if (!second.seekg(-3, ios::end) || second.tellg() != 591) return 8;
    if (second.read(buf, 4) || !second.eof() || !second.fail() || second.bad() ||
        second.gcount() != 3 || second.tellg() != -1) return 9;
    if (second.seekg(0)) return 10;
    second.clear();
    if (!second.seekg(0) || !second.seekg(1, ios::cur) || second.get() != 'M') return 11;
    if (second.seekg(-3, ios::cur) || !second.fail() || second.eof()) return 12;
    second.clear();
    if (second.tellg() != 2 || second.seekg(std::numeric_limits<std::streamoff>::max(), ios::end)) return 13;

    input.seekg(0, ios::beg);
    if (!input.getline(buf, 4, '2') || input.gcount() != 4 || std::string_view(buf) != "AMT") return 14;
    if (!input.seekg(0).get(buf, sizeof(buf), '2') || input.gcount() != 3 || input.peek() != '2') return 15;
    if (!input.seekg(0).read(buf, 1) || buf[0] != 'A') return 16;
    std::string text;
    if (!std::getline(input, text, '\0') || text != "MT2 " || input.gcount() != 1 || input.tellg() != 6) return 17;
    if (input.seekg(0).getline(buf, 3, '2') || !input.fail() || input.gcount() != 2 ||
        std::string_view(buf) != "AM") return 18;
    input.clear();
    if (input.get() != 'T') return 19;
    input.close();
    if (input.is_open() || input.get() != -1 || !input.fail()) return 20;
    input.open("missing");
    if (input.is_open() || !input.fail()) return 21;
    input.open(name, ios::out);
    if (input.is_open() || !input.fail()) return 22;
    input.open(std::string("./materials/../materials/glider.amaterial"));
    if (!input || input.get() != 'A') return 23;
    input.open(name);
    if (!input.fail() || !input.is_open()) return 24;
    input.clear();
    std::ifstream moved(std::move(input));
    if (input.is_open() || !moved || moved.get() != 'M') return 25;
    moved.close();
    moved.open(std::string(name) + '\0' + "suffix");
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    std::cout << std::to_string(std::lround(elapsed.count() * 1000)) << " ms" << std::endl;
    if (elapsed.count() < 0 || !std::cout) return 27;
    return moved.is_open() || !moved.fail() ? 26 : 0;
}
