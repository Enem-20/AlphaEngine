#include <Alpha/Contracts/IO.hpp>
#include "Shader.hpp"
#include <cstring>

namespace Shader {
Bytes read(const std::string& path) {
    Alpha::IO::InputFile file(path, Alpha::IO::binary);
    return file.rest();
}

Status write(const std::string& path, Text data) {
    Alpha::IO::OutputFile file(path, Alpha::IO::binary);
    file.write(data.data(), data.size());
    file.close();
    if (!file) return std::unexpected("Cannot write " + path);
    return {};
}

Status packet(const Fields& fields, Text profiles, Text binary, Word version) {
    Bytes payload;
    put(payload, fields.size());
    put(payload, profiles.size());
    put(payload, binary.size());
    for (const auto& f : fields) {
        put(payload, f.kind);
        put(payload, f.index);
        put(payload, f.name.size());
        if (version >= 4) {
            put(payload, f.count);
            put(payload, f.stride);
            put(payload, f.rows);
        }
        payload += f.name;
    }
    payload += profiles;
    payload += binary;
    if (payload.size() + 12 > 16 * 1024 * 1024) return std::unexpected("Shader packet exceeds 16 MiB");
    Word checksum = 2166136261u;
    for (unsigned char c : payload) checksum = (checksum ^ c) * 16777619u;
    Bytes result = "ASHA";
    put(result, version);
    put(result, checksum);
    return write("packet", result + payload);
}

Status Spirv::inspect(Bytes& code, const Slots& images, bool compute, bool push) {
    static_assert(std::endian::native == std::endian::little);
    if (code.size() < 20 || code.size() % 4) return std::unexpected("Invalid SPIR-V size");
    std::vector<Word> words(code.size() / 4);
    std::memcpy(words.data(), code.data(), code.size());
    if (words[0] != 0x07230203 || words[1] != 0x10000) return std::unexpected("Expected SPIR-V 1.0");
    std::map<Word, Pair> pointers;
    std::vector<std::span<Word>> decorations;
    Word block{};
    for (std::size_t i = 5; i < words.size();) {
        auto n = words[i] >> 16;
        auto op = words[i] & 65535;
        if (!n || n > words.size() - i) return std::unexpected("Invalid SPIR-V instruction");
        auto w = std::span(words).subspan(i, n);
        if (op == 5 || op == 6) {
            const auto start = op == 5 ? 2u : 3u;
            if (n <= start) return std::unexpected("Invalid SPIR-V name");
            auto text = Text(code).substr((i + start) * 4, (n - start) * 4);
            auto end = text.find('\0');
            if (end == text.npos) return std::unexpected("Unterminated SPIR-V name");
            if (op == 5) names[w[1]] = text.substr(0, end);
            else members[{w[1], w[2]}] = text.substr(0, end);
        } else if (op == 32 && n == 4) pointers[w[1]] = {w[2], w[3]};
        else if (op == 59 && n >= 4 && (w[3] == 2 || w[3] == 9)) {
            const auto pointer = pointers[w[1]];
            if (pointer.first != w[3]) return std::unexpected("Invalid SPIR-V storage class");
            variables[w[2]] = pointer;
            if (push && w[3] == 9) {
                if (block) return std::unexpected("Multiple push constant blocks");
                block = pointer.second;
            }
        } else if (op == 71 && n == 4 && (w[2] == 33 || w[2] == 34)) {
            (w[2] == 33 ? bindings : sets)[w[1]] = w[3];
            decorations.push_back(w);
        } else if (op == 72 && n == 5 && w[3] == 35) {
            offsets[{w[1], w[2]}] = w[4];
            decorations.push_back(w);
        }
        i += n;
    }
    if (push && !block) return std::unexpected("Fragment push constant buffer must be used by shade()");
    for (auto w : decorations) {
        if (w.size() == 5) {
            if (block && w[1] == block) w[4] += base;
        } else if (auto slot = images.find(names[w[1]]); slot != images.end()) {
            w[3] = w[2] == 33 ? slot->second : Word(!compute && slot->second != 0);
        }
    }
    std::memcpy(code.data(), words.data(), code.size());
    return {};
}
}

int shaders(int argc, char** argv) {
    if (argc != 4) return 1;
    const bool prepare = std::string_view(argv[2]) == "prepare";
    auto result = std::string_view(argv[1]) == "shade" ? Shader::shade(argv[3], prepare) : Shader::slang(argv[3], prepare);
    if (!result) Alpha::IO::err() << result.error() << '\n';
    return result ? 0 : 1;
}
