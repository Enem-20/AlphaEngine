#pragma once

// Hosted streams. Freestanding builds use Alpha::Engine::TextStream.
// The SDK supplies the implementation. Standalone tools can use just this file.
#include <charconv>
#include <concepts>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#if !defined(ALPHA_IO_COMPILED) || !ALPHA_IO_COMPILED || defined(ALPHA_IO_IMPLEMENTATION)
#include <compare>
#include <new>
#define ALPHA_IO_DEFINE
#endif

namespace Alpha::IO {
enum Mode : unsigned { binary = 1, ate = 2, app = 4, trunc = 8 };
inline constexpr int cur = SEEK_CUR, end = SEEK_END;
struct Hex {};
inline constexpr Hex hex{};
struct EndLine {};
inline constexpr EndLine endl{};
struct Quoted {
    std::string_view text;
    std::string* destination{};
};
inline Quoted quoted(std::string_view text) { return {text}; }
inline Quoted quoted(std::string& text) { return {text, &text}; }

namespace detail {
class File {
    std::FILE* handle_{};
    char* buffer_{};
    bool owned_{};
    bool buffered_{};
public:
    bool failed{};
    explicit File(std::FILE* handle) : handle_(handle), failed(!handle) {}
    File(const std::filesystem::path& path, unsigned mode, bool write);
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File& operator=(File&& other) noexcept;
    File(File&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)),
        buffer_(std::exchange(other.buffer_, nullptr)), owned_(other.owned_), buffered_(other.buffered_),
        failed(std::exchange(other.failed, true)) {}
    ~File() { if (owned_) close(); }
    std::FILE* handle() const { return handle_; }
    void close();
    void seek(std::int64_t offset, int origin);
    std::int64_t tell();
    bool refill(std::string_view& available);
};

constexpr bool whitespace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
struct Empty {};
}

template<bool Memory>
class Input {
    [[no_unique_address]] std::conditional_t<Memory, detail::Empty, detail::File> file_;
    std::string_view available_;
    std::size_t count_{};
    bool failed_{};
    int base_{10};

    // Only formatted input reads ahead. Raw reads go straight to the caller.
    int next() {
        if (available_.empty()) {
            if constexpr (Memory) return EOF;
            else if (!file_.refill(available_)) return std::fgetc(file_.handle());
        }
        const auto c = static_cast<unsigned char>(available_.front());
        available_.remove_prefix(1);
        return c;
    }
    void putBack(int c) {
        if (c == EOF) return;
        if constexpr (!Memory) {
            if (!available_.data()) {
                if (std::ungetc(c, file_.handle()) == EOF) failed_ = true;
                return;
            }
        }
        available_ = {available_.data() - 1, available_.size() + 1};
    }
    int nonSpace() {
        if (fail()) return EOF;
        int c;
        do c = next(); while (detail::whitespace(c));
        return c;
    }
    int first() {
        const int c = nonSpace();
        if (c == EOF) failed_ = true;
        return c;
    }
    void word(std::string& text, int c);
    bool number(std::uint64_t& magnitude, bool& negative) requires (!Memory);
    template<std::integral T>
    bool parse(T& value) requires Memory {
        if (failed_) return false;
        auto text = available_;
        while (!text.empty() && detail::whitespace(text.front())) text.remove_prefix(1);
        if (text.empty()) { available_ = {}; return false; }
        const bool negative = text.front() == '-';
        if (negative || text.front() == '+') text.remove_prefix(1);
        if (base_ == 16 && text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
            text.remove_prefix(2);
        using Magnitude = std::conditional_t<(sizeof(T) <= sizeof(unsigned)), unsigned, std::uint64_t>;
        Magnitude magnitude{};
        const auto result = std::from_chars(text.data(), text.data() + text.size(), magnitude, base_);
        text.remove_prefix(result.ptr - text.data());
        available_ = text;
        constexpr auto limit = Magnitude(std::numeric_limits<T>::max());
        if (result.ec != std::errc{} || (negative && !std::is_signed_v<T>) ||
            magnitude > limit + unsigned(negative)) return false;
        value = static_cast<T>(negative ? 0 - magnitude : magnitude);
        return true;
    }
public:
    explicit Input(std::string_view source) requires Memory : available_(source) {}
    explicit Input(std::FILE* stream) requires (!Memory) : file_(stream) {}
    explicit Input(const std::filesystem::path& path, unsigned mode = 0) requires (!Memory)
        : file_(path, mode, false) {}
    bool fail() const {
        if constexpr (!Memory) if (file_.failed || !file_.handle() || bad()) return true;
        return failed_;
    }
    bool bad() const {
        if constexpr (Memory) return false;
        else return file_.handle() && std::ferror(file_.handle());
    }
    bool eof() const {
        if constexpr (Memory) return available_.empty();
        else return available_.empty() && file_.handle() && std::feof(file_.handle());
    }
    bool good() const { return !fail() && !eof(); }
    explicit operator bool() const { return !fail(); }
    void close() requires (!Memory) { available_ = {}; file_.close(); }
    std::int64_t tellg() requires (!Memory) {
        const auto pos = file_.tell();
        return pos < 0 ? pos : pos - std::int64_t(available_.size());
    }
    Input& seekg(std::int64_t offset, int origin = SEEK_SET) requires (!Memory);
    Input& read(char* data, std::size_t size) requires (!Memory) {
        count_ = 0;
        if (size && !fail()) {
            if (!available_.empty()) {
                count_ = available_.copy(data, size);
                available_.remove_prefix(count_);
            }
            if (count_ < size) count_ += std::fread(data + count_, 1, size - count_, file_.handle());
        }
        if (count_ != size) failed_ = true;
        return *this;
    }
    std::size_t gcount() const { return count_; }
    int get() {
        const int c = fail() ? EOF : next();
        if (c == EOF) failed_ = true;
        return c;
    }
    int peek() {
        if (fail()) return EOF;
        const int c = next();
        putBack(c);
        return c;
    }
    bool atEnd() {
        putBack(nonSpace());
        return eof() && !bad();
    }
    void ignore(std::size_t count, int delimiter) {
        while (count-- && !fail() && get() != delimiter) {}
    }
    std::string rest();
    bool line(std::string& text, char delimiter);
    Input& operator>>(Hex) { base_ = 16; return *this; }
    template<std::size_t N>
    Input& operator>>(char (&buffer)[N]) {
        std::size_t i = 0;
        int c = first();
        while (i + 1 < N && c != EOF && !detail::whitespace(c)) {
            buffer[i++] = char(c);
            c = next();
        }
        putBack(c);
        buffer[i] = '\0';
        if (!i) failed_ = true;
        return *this;
    }
    Input& operator>>(std::string& text) {
        if (int c = first(); c != EOF) word(text, c);
        return *this;
    }
    Input& operator>>(Quoted value);
    template<std::integral T>
    Input& operator>>(T& value) {
        if constexpr (std::same_as<T, char>) {
            if (int c = first(); c != EOF) value = char(c);
        } else if constexpr (Memory) {
            if (!parse(value)) failed_ = true;
        } else {
            std::uint64_t magnitude{};
            bool negative{};
            constexpr auto limit = std::uint64_t(std::numeric_limits<T>::max());
            if (!number(magnitude, negative) || (negative && !std::is_signed_v<T>) ||
                magnitude > limit + unsigned(negative)) failed_ = true;
            else value = static_cast<T>(negative ? 0 - magnitude : magnitude);
        }
        return *this;
    }
};
using InputFile = Input<false>;
using Reader = Input<true>;

template<class Stream>
bool getline(Stream&& stream, std::string& line, char delimiter = '\n') {
    return stream.line(line, delimiter);
}

template<bool Memory>
class Output {
    std::conditional_t<Memory, std::string, detail::File> target_;
    Output& format(unsigned number);
public:
    Output() requires Memory = default;
    Output() requires (!Memory) : target_(nullptr) {}
    bool is_open() const requires (!Memory) { return target_.handle(); }
    void open(const std::filesystem::path& path, unsigned mode = 0) requires (!Memory) {
        target_ = detail::File(path, mode, true);
    }
    explicit Output(std::FILE* stream) requires (!Memory) : target_(stream) {}
    explicit Output(const std::filesystem::path& path, unsigned mode = 0) requires (!Memory)
        : target_(path, mode, true) {}
    bool good() const {
        if constexpr (Memory) return true;
        else return !target_.failed;
    }
    bool fail() const { return !good(); }
    explicit operator bool() const { return good(); }
    void close() requires (!Memory) { target_.close(); }
    void flush() requires (!Memory) {
        if (!target_.handle() || std::fflush(target_.handle()) != 0) target_.failed = true;
    }
    void reserve(std::size_t bytes) requires Memory { target_.reserve(bytes); }
    std::string_view view() const & requires Memory { return target_; }
    const std::string& str() const & requires Memory { return target_; }
    std::string str() && requires Memory { return std::move(target_); }
    Output& write(const char* data, std::size_t size) {
        if (!size) return *this;
        if constexpr (Memory) target_.append(data, size);
        else if (!target_.handle() || !good() || std::fwrite(data, 1, size, target_.handle()) != size)
            target_.failed = true;
        return *this;
    }
    Output& put(char c) {
        if constexpr (Memory) target_.push_back(c);
        else if (!target_.handle() || !good() || std::fputc(c, target_.handle()) == EOF)
            target_.failed = true;
        return *this;
    }
    Output& operator<<(EndLine) { put('\n'); if constexpr (!Memory) flush(); return *this; }
    Output& operator<<(const std::filesystem::path& path) {
        const auto bytes = path.u8string();
        return *this << Alpha::IO::quoted(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }
    Output& operator<<(const std::string& text) { return write(text.data(), text.size()); }
    Output& operator<<(char c) { return put(c); }
    Output& operator<<(std::string_view text) { return write(text.data(), text.size()); }
    Output& operator<<(const char* text) { return *this << std::string_view(text); }
    Output& operator<<(Quoted value);
    template<class T> requires (std::integral<T> || std::floating_point<T>)
    Output& operator<<(T number) {
        if constexpr (std::same_as<T, bool>) return put(number ? '1' : '0');
        else if constexpr (std::unsigned_integral<T> && sizeof(T) <= sizeof(unsigned))
            return format(unsigned(number));
        else {
            char data[64];
            const auto result = std::to_chars(data, data + sizeof data, +number);
            return write(data, result.ptr - data);
        }
    }
};
using OutputFile = Output<false>;
using Writer = Output<true>;

// No file is opened at startup. Resolve redirected console handles on demand.
inline InputFile in() { return InputFile(stdin); }
inline OutputFile out() { return OutputFile(stdout); }
inline OutputFile err() { return OutputFile(stderr); }

#ifdef ALPHA_IO_DEFINE
#ifdef ALPHA_IO_IMPLEMENTATION
#define ALPHA_IO_INLINE
#else
#define ALPHA_IO_INLINE inline
#endif

namespace detail {
ALPHA_IO_INLINE File::File(const std::filesystem::path& path, unsigned mode, bool write) : owned_(true) {
    const char action = !write ? 'r' : (mode & app) ? 'a' : 'w';
#ifdef _WIN32
    const wchar_t flags[]{wchar_t(action), (mode & binary) ? L'b' : L't', 0};
    handle_ = ::_wfopen(path.c_str(), flags);
    // In Windows text mode byte offsets are not character offsets.
    buffered_ = mode & binary;
#else
    const char flags[]{action, (mode & binary) ? 'b' : '\0', 0};
    handle_ = std::fopen(path.c_str(), flags);
    buffered_ = true;
#endif
    failed = !handle_;
    if (mode & ate) seek(0, SEEK_END);
}

ALPHA_IO_INLINE File& File::operator=(File&& other) noexcept {
    if (this != &other) {
        close();
        handle_ = std::exchange(other.handle_, nullptr);
        buffer_ = std::exchange(other.buffer_, nullptr);
        owned_ = other.owned_;
        buffered_ = other.buffered_;
        failed = std::exchange(other.failed, true);
    }
    return *this;
}

ALPHA_IO_INLINE void File::close() {
    delete[] buffer_;
    buffer_ = nullptr;
    if (handle_ && owned_ && std::fclose(handle_) != 0) failed = true;
    handle_ = nullptr;
}

ALPHA_IO_INLINE void File::seek(std::int64_t offset, int origin) {
    if (!handle_) { failed = true; return; }
#ifdef _WIN32
    failed = ::_fseeki64(handle_, offset, origin) != 0;
#else
    failed = ::fseeko(handle_, offset, origin) != 0;
#endif
}

ALPHA_IO_INLINE std::int64_t File::tell() {
    if (!handle_ || failed) return -1;
#ifdef _WIN32
    const auto pos = ::_ftelli64(handle_);
#else
    const auto pos = ::ftello(handle_);
#endif
    if (pos < 0) failed = true;
    return pos;
}

ALPHA_IO_INLINE bool File::refill(std::string_view& available) {
    constexpr std::size_t capacity = 8192;
    if (!buffer_) {
        // Borrowed handles, pipes and terminals must not lose unread characters
        // when the wrapper dies, or block waiting for a full buffer.
        if (!buffered_) return false;
        if (std::ftell(handle_) < 0 || !(buffer_ = new (std::nothrow) char[capacity])) {
            buffered_ = false;
            return false;
        }
    }
    const auto n = std::fread(buffer_, 1, capacity, handle_);
    available = {buffer_, n};
    // Report EOF only once the caller has tried to read past the final byte.
    if (n && n < capacity && std::feof(handle_) && !std::ferror(handle_)) std::clearerr(handle_);
    return n != 0;
}
}

template<bool Memory>
Input<Memory>& Input<Memory>::seekg(std::int64_t offset, int origin) requires (!Memory) {
    if (origin == cur) {
        const auto pending = std::int64_t(available_.size());
        if (offset < std::numeric_limits<std::int64_t>::min() + pending) {
            failed_ = true;
            return *this;
        }
        offset -= pending;
    }
    file_.seek(offset, origin);
    if (!file_.failed) available_ = {};
    failed_ = file_.failed;
    return *this;
}

template<bool Memory>
std::string Input<Memory>::rest() {
    if (fail()) return {};
    std::string bytes(std::exchange(available_, {}));
    if constexpr (!Memory) {
        char block[8192];
        for (;;) {
            const auto n = std::fread(block, 1, sizeof block, file_.handle());
            bytes.append(block, n);
            if (n != sizeof block) break;
        }
    }
    return bytes;
}

template<bool Memory>
bool Input<Memory>::line(std::string& text, char delimiter) {
    text.clear();
    if (fail()) return false;
    for (;;) {
        if (available_.empty()) {
            if constexpr (Memory) return !text.empty();
            else if (!file_.refill(available_)) {
                for (int c; (c = std::fgetc(file_.handle())) != EOF;) {
                    if (c == static_cast<unsigned char>(delimiter)) return true;
                    text.push_back(char(c));
                }
                return !text.empty() && !bad();
            }
        }
        const auto end = available_.find(delimiter);
        if (end != available_.npos) {
            text.append(available_.data(), end);
            available_.remove_prefix(end + 1);
            return true;
        }
        text.append(available_);
        available_ = {};
    }
}

template<bool Memory>
void Input<Memory>::word(std::string& text, int c) {
    text.clear();
    do {
        text.push_back(char(c));
        c = next();
    } while (c != EOF && !detail::whitespace(c));
    putBack(c);
}

template<bool Memory>
Input<Memory>& Input<Memory>::operator>>(Quoted value) {
    if (!value.destination) { failed_ = true; return *this; }
    auto& text = *value.destination;
    int c = first();
    if (c == EOF) return *this;
    if (c != '"') { word(text, c); return *this; }
    text.clear();
    for (;;) {
        const auto size = available_.size();
        std::size_t i = 0;
        while (i < size && available_[i] != '"' && available_[i] != '\\') ++i;
        if (i) {
            text.append(available_.data(), i);
            available_.remove_prefix(i);
        }
        c = next();
        if (c == '"') return *this;
        if (c == '\\') c = next();
        if (c == EOF) { failed_ = true; return *this; }
        text.push_back(char(c));
    }
}

template<bool Memory>
bool Input<Memory>::number(std::uint64_t& magnitude, bool& negative) requires (!Memory) {
    int c = first();
    negative = c == '-';
    if (negative || c == '+') c = next();
    bool any = false;
    if (base_ == 16 && c == '0') {
        c = next();
        if (c == 'x' || c == 'X') c = next();
        else any = true;
    }
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    for (;;) {
        unsigned digit = unsigned(c - '0');
        if (base_ == 10) {
            if (digit >= 10) break;
            if (magnitude > max / 10 || (magnitude == max / 10 && digit > max % 10)) return false;
            magnitude = magnitude * 10 + digit;
        } else {
            if (digit >= 10) {
                const auto letter = unsigned((c | 32) - 'a');
                if (letter >= 6) break;
                digit = letter + 10;
            }
            if (magnitude > max / 16) return false;
            magnitude = magnitude * 16 + digit;
        }
        any = true;
        c = next();
    }
    putBack(c);
    return any;
}

template<bool Memory>
Output<Memory>& Output<Memory>::operator<<(Quoted value) {
    if constexpr (Memory) {
        // The opening quote may reallocate our own string. Preserve borrowed
        // views of it, including a substring starting after the first byte.
        constexpr auto compare = std::compare_three_way{};
        if (!value.text.empty() && compare(value.text.data(), target_.data()) >= 0 &&
            compare(value.text.data(), target_.data() + target_.size()) <= 0) {
            const std::string copy(value.text);
            return *this << Alpha::IO::quoted(copy);
        }
    }
    put('"');
    auto text = value.text;
    std::size_t start = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '"' && text[i] != '\\') continue;
        write(text.data() + start, i - start);
        put('\\');
        start = i;
    }
    if (start < text.size()) write(text.data() + start, text.size() - start);
    return put('"');
}

template<bool Memory>
Output<Memory>& Output<Memory>::format(unsigned number) {
    char data[std::numeric_limits<unsigned>::digits10 + 1];
    return write(data, std::to_chars(data, data + sizeof data, number).ptr - data);
}

#ifdef ALPHA_IO_IMPLEMENTATION
template Writer& Writer::format(unsigned);
template OutputFile& OutputFile::format(unsigned);
template InputFile& InputFile::seekg(std::int64_t, int);
template bool InputFile::number(std::uint64_t&, bool&);
template void InputFile::word(std::string&, int);
template void Reader::word(std::string&, int);
template std::string InputFile::rest();
template std::string Reader::rest();
template bool InputFile::line(std::string&, char);
template bool Reader::line(std::string&, char);
template InputFile& InputFile::operator>>(Quoted);
template Reader& Reader::operator>>(Quoted);
template OutputFile& OutputFile::operator<<(Quoted);
template Writer& Writer::operator<<(Quoted);
#endif
#undef ALPHA_IO_INLINE
#undef ALPHA_IO_DEFINE
#endif
}
