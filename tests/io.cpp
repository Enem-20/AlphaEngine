#include "Check.hpp"
#include <Alpha/Contracts/IO.hpp>
#include <chrono>
#include <limits>

namespace {
namespace io = Alpha::IO;
namespace fs = std::filesystem;
using namespace std::string_view_literals;

template<class T>
void invalidNumber(std::string_view input, bool hexadecimal = false) {
    io::Reader reader(input);
    if (hexadecimal) reader >> io::hex;
    T value{1};
    reader >> value;
    CHECK(reader.fail() && !reader.bad() && value == 1);
    char unchanged = '!';
    reader >> unchanged;
    CHECK(unchanged == '!' && reader.rest().empty());
}

void numbers() {
    constexpr auto low = std::numeric_limits<long long>::min();
    constexpr auto high = std::numeric_limits<unsigned long long>::max();
    io::Writer out;
    out.reserve(128);
    out << low << ',' << high << ' ' << true << ' ' << false << io::endl << 3.125;
    CHECK(out.view() == "-9223372036854775808,18446744073709551615 1 0\n3.125");
    io::Reader in(out.view());
    long long a{};
    unsigned long long b{};
    char comma{};
    bool yes{}, no{true};
    CHECK(in >> a >> comma >> b >> yes >> no);
    CHECK(a == low && b == high && comma == ',' && yes && !no);
    CHECK(in.rest() == "\n3.125" && in.eof() && !in.fail());

    io::Reader hex(" \t+0x2A,0XFf -a 00 0");
    int value{}, signedValue{};
    unsigned mask{}, zero{1}, final{1};
    CHECK(hex >> io::hex >> value >> comma >> mask >> signedValue >> zero >> final);
    CHECK(value == 42 && comma == ',' && mask == 255 && signedValue == -10 && !zero && !final);
    CHECK(hex.eof() && !hex.fail() && !hex.good());
    CHECK(hex.peek() == EOF && !hex.fail());
    CHECK(hex.get() == EOF && hex.fail());

    invalidNumber<int>("   ");
    invalidNumber<int>("+");
    invalidNumber<int>("-x");
    invalidNumber<int>("0x", true);
    invalidNumber<int>("+-1");
    invalidNumber<int>("0x-1", true);
    invalidNumber<bool>("2");
    invalidNumber<unsigned>("-1");
    invalidNumber<short>("32768");
    invalidNumber<long long>("-9223372036854775809");
    invalidNumber<unsigned long long>("18446744073709551616");
    invalidNumber<unsigned long long>("999999999999999999999999999999999999999999999999999999");
    io::Reader padded("0000000000000000000000000000000000000000000042!");
    CHECK(padded >> value && value == 42 && padded.get() == '!');
}

void quoting() {
    const std::string text = R"(alpha "beta" \ path)";
    io::Writer out;
    out << io::quoted(text) << ' ' << io::quoted("") << " unquoted " << io::quoted(" x\ty\n");
    CHECK(out.str() == "\"alpha \\\"beta\\\" \\\\ path\" \"\" unquoted \" x\ty\n\"");
    io::Reader in(out.view());
    std::string word;
    CHECK(in >> io::quoted(word));
    CHECK(word == text);
    CHECK(in >> io::quoted(word));
    CHECK(word.empty());
    CHECK(in >> io::quoted(word));
    CHECK(word == "unquoted");
    CHECK(in >> io::quoted(word));
    CHECK(word == " x\ty\n" && in.eof());
    io::Writer self;
    self << std::string(30, 'a');
    self << io::quoted(self.view());
    CHECK(self.str() == std::string(30, 'a') + '"' + std::string(30, 'a') + '"');
    self << io::quoted(self.view().substr(30));
    CHECK(self.str().ends_with("\"\\\"" + std::string(30, 'a') + "\\\"\""));
    for (auto broken : {"", " \t", "\"", "\"unclosed", "\"dangling\\", "\"escaped\\\""}) {
        io::Reader bad(broken);
        bad >> io::quoted(word);
        CHECK(bad.fail() && !bad.bad() && bad.eof());
    }
}

void lines() {
    io::Reader in("  abcdef\tignore|one;;two\nlast");
    char prefix[4]{};
    std::string word;
    CHECK(in >> prefix >> word);
    CHECK(std::string_view(prefix) == "abc" && word == "def");
    in.ignore(20, '|');
    CHECK(io::getline(in, word, ';') && word == "one");
    CHECK(io::getline(in, word, ';') && word.empty());
    CHECK(io::getline(in, word) && word == "two");
    CHECK(io::getline(in, word) && word == "last");
    CHECK(!io::getline(in, word) && in.eof());
    io::Reader spaces(" \r\n\v\f\t");
    CHECK(spaces.atEnd() && !spaces.fail());
    io::Reader bytes("A\0\xff"sv);
    CHECK(bytes.get() == 'A' && bytes.peek() == 0 && bytes.get() == 0);
    CHECK(bytes.get() == 255 && bytes.eof());
}

void bufferedInput(const fs::path& path) {
    for (const std::size_t boundary : {8191, 8192, 8193, 16384}) {
        std::string text(boundary - 2, 'x');
        text += "\"\\";
        text.append("\0\xff", 2);
        {
            io::OutputFile out(path, io::binary);
            out << io::quoted(text) << " -9223372036854775808,0xFf\n";
            out.write(text.data(), text.size()) << '\n' << '\n' << "last";
            out.close();
            CHECK(out.good());
        }
        io::InputFile file(path, io::binary);
        CHECK(file.peek() == '"' && file.tellg() == 0);
        std::string decoded;
        CHECK(file >> io::quoted(decoded) && decoded == text);
        auto in = std::move(file);
        CHECK(!file && in);
        long long low{};
        CHECK(in >> low && low == std::numeric_limits<long long>::min());
        const auto comma = in.tellg();
        CHECK(in.peek() == ',' && in.get() == ',');
        CHECK(in.seekg(-1, io::cur) && in.tellg() == comma);
        char bytes[3]{};
        CHECK(in.read(bytes, 3) && in.gcount() == 3 && std::string_view(bytes, 3) == ",0x");
        unsigned value{};
        CHECK(in >> io::hex >> value && value == 255);
        CHECK(in.get() == '\n' && io::getline(in, decoded) && decoded == text);
        CHECK(io::getline(in, decoded) && decoded.empty());
        CHECK(in.get() == 'l' && !in.eof());
        CHECK(in.rest() == "ast" && in.eof() && !in.fail());
        CHECK(in.seekg(comma) && in.peek() == ',');
        CHECK(in.read(bytes, 3) && in.gcount() == 3 && in.tellg() == comma + 3);
        std::string block(text.size() + 3, '\0');
        CHECK(in.read(block.data(), block.size()) && block == "Ff\n" + text);
        CHECK(in.rest() == "\n\nlast");
    }
}

void borrowedInput() {
    auto* handle = std::tmpfile();
    CHECK(handle && std::fputs(" 17,word\nnext", handle) >= 0);
    std::rewind(handle);
    {
        io::InputFile in(handle);
        int value{};
        CHECK(in >> value && value == 17 && in.peek() == ',');
    }
    CHECK(std::fgetc(handle) == ',');
    std::string line;
    CHECK(io::getline(io::InputFile(handle), line) && line == "word");
    CHECK(std::fgetc(handle) == 'n' && std::fclose(handle) == 0);
}

void files(const fs::path& directory) {
    auto path = directory / u8"уровень 01 世界.bin";
    io::Writer name;
    name << path;
    std::string decoded;
    CHECK(io::Reader(name.view()) >> io::quoted(decoded));
    const auto bytes = path.u8string();
    CHECK(decoded == std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    CHECK(!io::InputFile(path, io::binary));
    io::OutputFile out;
    CHECK(!out.is_open());
    out.open(directory / "missing" / "file");
    CHECK(!out.is_open() && out.fail());
    out.open(path, io::binary | io::trunc);
    CHECK(out.is_open() && out.good());
    std::string payload(2 * 8192, 'A');
    payload[0] = '\0';
    payload[8191] = '\r';
    payload[8192] = '\n';
    payload[8193] = '\x1a';
    payload.back() = char(255);
    out.write(payload.data(), payload.size());
    auto moved = std::move(out);
    CHECK(!out.is_open() && moved.is_open());
    moved.close();
    CHECK(!moved.is_open() && !moved.fail());
    moved.put('!');
    CHECK(moved.fail());
    {
        io::InputFile in(path, io::binary | io::ate);
        CHECK(in && in.tellg() == std::int64_t(payload.size()));
        CHECK(in.seekg(-1, io::end) && in.peek() == 255 && in.get() == 255);
        CHECK(in.peek() == EOF && in.eof() && !in.fail());
        CHECK(in.seekg(0) && in.good() && in.rest() == payload);
        CHECK(in.eof() && !in.fail() && in.rest().empty());
        char bytes[4]{};
        CHECK(in.seekg(-2, io::end));
        in.read(bytes, sizeof bytes);
        CHECK(in.gcount() == 2 && in.fail() && in.eof() && !in.bad());
        CHECK(bytes[0] == 'A' && static_cast<unsigned char>(bytes[1]) == 255);
        CHECK(in.seekg(8190) && in.seekg(1, io::cur) && in.read(bytes, 2));
        CHECK(in.gcount() == 2 && bytes[0] == '\r' && bytes[1] == '\n');
        CHECK(in.rest() == payload.substr(8193));
        in.close();
        CHECK(in.fail() && in.tellg() == -1 && !in.seekg(0));
    }
    {
        io::OutputFile reset(path, io::binary | io::trunc);
        reset << 73 << ' ' << io::quoted("two words") << io::endl;
        CHECK(reset.good());
    }
    {
        io::OutputFile append(path, io::binary | io::app);
        append << "tail";
    }
    {
        io::InputFile original(path, io::binary);
        auto in = std::move(original);
        CHECK(!original && in);
        int value{};
        std::string text;
        CHECK(in >> value >> io::quoted(text));
        CHECK(value == 73 && text == "two words" && in.rest() == "\ntail");
        CHECK(in.eof() && !in.fail());
    }
    bufferedInput(path);
    std::error_code ec;
    CHECK(fs::remove(path, ec) && !ec);
}
}

int main() {
    numbers();
    quoting();
    lines();
    borrowedInput();
    auto directory = fs::path("alpha-io-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    CHECK(fs::create_directory(directory, ec) && !ec);
    files(directory);
    CHECK(fs::remove(directory, ec) && !ec);
}
