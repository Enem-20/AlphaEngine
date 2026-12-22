#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <regex>
#include <string>

int main(int argc, char** argv) {
    if (argc != 4) return 1;
    std::ifstream in(argv[1], std::ios::binary);
    std::string packet{std::istreambuf_iterator<char>(in), {}};
    std::size_t offset = 0;
    auto word = [&] {
        std::uint32_t value{};
        if (offset + 4 > packet.size()) std::exit(2);
        std::memcpy(&value, packet.data() + offset, 4);
        offset += 4;
        return value;
    };
    if (word() != 0x41485341 || word() != 5) return 3;
    word();
    auto count = word(), sources = word(), binary = word();
    std::map<std::string, std::pair<unsigned, unsigned>> fields;
    for (unsigned i = 0; i < count; ++i) {
        auto kind = word(), index = word(), length = word();
        if (word() != 1 || word() != 0 || word() != 1 || offset + length > packet.size()) return 4;
        fields[packet.substr(offset, length)] = {kind, index};
        offset += length;
    }
    if (offset + sources + binary != packet.size()) return 5;
    bool mixed = std::string_view(argv[3]) == "mixed";
    auto push = word();
    decltype(fields) expected{{"gain", {0, push}}, {"color", {4, push + 4}}};
    if (mixed) expected["opacity"] = {0, 0};
    if (push != (mixed ? 4u : 0u) || fields != expected) return 6;
    offset = packet.find("#version 120", offset);
    if (offset == packet.npos || offset < 4) return 7;
    offset -= 4;
    for (auto version : {120, 130, 150, 330}) {
        auto length = word();
        std::string source = packet.substr(offset, length);
        if (!source.starts_with("#version " + std::to_string(version) + "\n") || source.contains("push_constant"))
            return 8;
        std::regex uniform(R"(\buniform\s+\w+\s+(\w+)\s*;)");
        for (auto& [name, _] : fields) {
            bool found = false;
            for (std::sregex_iterator it(source.begin(), source.end(), uniform), end; it != end; ++it)
                found |= source.contains((*it)[1].str() + "." + name);
            if (!found) return 9;
        }
        offset += length;
    }
    if (offset + binary != packet.size()) return 10;
    return std::ofstream(argv[2], std::ios::binary).write(packet.data() + offset, binary) ? 0 : 11;
}
