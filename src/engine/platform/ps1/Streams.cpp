#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/GameAssets.hpp>
#include <Alpha/Engine/GameSlot.hpp>
#include <fstream>

namespace std::filesystem::__detail {
Alpha::Engine::GameAssets& disc(error_code&);
}

namespace std {
namespace {
using Alpha::Engine::GameSlot;
using Alpha::Engine::detail::resourceArena;
struct CardFile {
    char name[12];
    unsigned length{}, cursor{};
    bool dirty{}, canceled{};
    char bytes[GameSlot::capacity];
};
}

struct __file_stream::_File {
    Alpha::Engine::GameAssets::Stream asset;
    openmode mode;
    CardFile* card{};
    unsigned position() const { return card ? card->cursor : asset.position(); }
    unsigned size() const { return card ? card->length : asset.size(); }
    bool seek(unsigned offset) {
        if (!card) return bool(asset.seek(offset));
        if (offset > card->length) return false;
        card->cursor = offset;
        return true;
    }
    Alpha::Engine::Result<unsigned> read(char* dst, unsigned count) {
        if (!card) return asset.read(dst, count);
        const auto n = min(count, card->length - card->cursor);
        if (n) std::memcpy(dst, card->bytes + card->cursor, n);
        card->cursor += n;
        return n;
    }
};

__file_stream::~__file_stream() { if (is_open()) close(); }

void __file_stream::swap(__file_stream& other) noexcept {
    std::swap(static_cast<ios&>(*this), static_cast<ios&>(other));
    std::swap(_M_file, other._M_file);
    std::swap(_M_count, other._M_count);
}

__file_stream& __file_stream::operator=(__file_stream&& other) noexcept {
    if (this != &other) {
        __file_stream old(std::move(*this));
        swap(other);
    }
    return *this;
}

void __file_stream::open(const string& name, openmode mode) {
    if (name.find('\0') != string::npos) return setstate(failbit);
    open(name.c_str(), mode);
}

void __file_stream::open(const char* name, openmode mode) {
    if (mode & app) mode |= out;
    if (!name || !*name || is_open() || !(mode & (in | out)) ||
        (mode & ~(in | out | binary | ate | app | trunc)) ||
        ((mode & trunc) && (!(mode & out) || (mode & app)))) return setstate(failbit);
    while (*name == '/') ++name;
    if (string_view(name).starts_with("saves/")) return _M_card(name + 6, mode);
    if (!*name || (mode & out)) return setstate(failbit);
    if (*name == '.' || std::strstr(name, "/.") || std::strstr(name, "//")) {
        const auto normalized = (filesystem::path("/") / name).lexically_normal().relative_path();
        _M_open(normalized.c_str(), mode);
    } else _M_open(name, mode);
}

void __file_stream::_M_open(const char* name, openmode mode) {
    error_code ec;
    auto& volume = filesystem::__detail::disc(ec);
    if (ec) return setstate(badbit | failbit);
    auto source = volume.stream(name);
    if (!source || ((mode & ate) && !source->seek(source->size()))) return setstate(failbit);
    auto* storage = resourceArena().allocate(sizeof(_File));
    if (!storage) return setstate(badbit | failbit);
    _M_file = ::new (storage) _File{*source, mode};
    _M_count = 0;
    clear();
}

void __file_stream::_M_card(const char* name, openmode mode) {
    if (!*name || std::strlen(name) > 11) return setstate(failbit);
    auto* storage = resourceArena().allocate(sizeof(_File) + sizeof(CardFile));
    if (!storage) return setstate(badbit | failbit);
    auto* file = ::new (storage) _File{{}, mode};
    auto* card = file->card = ::new (file + 1) CardFile;
    auto length = GameSlot::readIfPresent(name, card->bytes, GameSlot::capacity);
    const bool replace = (mode & trunc) || ((mode & out) && !(mode & (in | app)));
    if (!length || (!*length && !replace && !(mode & app))) {
        resourceArena().release(storage);
        return setstate(failbit);
    }
    std::strcpy(card->name, name);
    card->length = replace ? 0 : *length;
    card->cursor = mode & (app | ate) ? card->length : 0;
    card->dirty = replace || !*length;
    _M_file = file;
    _M_count = 0;
    clear();
}

void __file_stream::_M_cancel() {
    if (_M_file && _M_file->card) _M_file->card->canceled = true;
    setstate(badbit | failbit);
}

void __file_stream::_M_commit() {
    auto* card = _M_file->card;
    if (!card || !(_M_file->mode & out)) return;
    if (card->canceled) return setstate(badbit | failbit);
    if (!card->dirty) return;
    if (!card->length || !GameSlot::write(card->name, card->bytes, card->length)) return _M_cancel();
    card->dirty = false;
}

__file_stream& __file_stream::flush() {
    if (!is_open()) setstate(failbit);
    else _M_commit();
    return *this;
}

__file_stream& __file_stream::write(const char* data, streamsize count) {
    if (!_M_ready(out) || count < 0 || (!data && count)) {
        _M_cancel();
        return *this;
    }
    auto& card = *_M_file->card;
    if (_M_file->mode & app) card.cursor = card.length;
    if (card.canceled || static_cast<unsigned>(count) > GameSlot::capacity - card.cursor) _M_cancel();
    else if (count) {
        std::memcpy(card.bytes + card.cursor, data, count);
        card.cursor += count;
        card.length = max(card.cursor, card.length);
        card.dirty = true;
    }
    return *this;
}

void __file_stream::close() {
    if (!is_open()) return setstate(failbit);
    _M_commit();
    _M_file->~_File();
    resourceArena().release(_M_file);
    _M_file = nullptr;
}

bool __file_stream::_M_ready(openmode mode) {
    if (good() && is_open() && (_M_file->mode & mode)) return true;
    setstate(failbit);
    return false;
}

streampos __file_stream::tellg() {
    return _M_ready() ? streampos(_M_file->position()) : streampos(-1);
}

streampos __file_stream::tellp() {
    return _M_ready(out) ? streampos(_M_file->position()) : streampos(-1);
}

void __file_stream::_M_seek(streamoff offset, seekdir origin, openmode mode) {
    if (!_M_ready(mode)) return;
    const streamoff size = _M_file->size();
    const streamoff base = origin == beg ? 0 : origin == cur ? _M_file->position() : size;
    if ((origin != beg && origin != cur && origin != end) || offset < -base || offset > size - base ||
        !_M_file->seek(static_cast<unsigned>(base + offset))) setstate(failbit);
}

__file_stream& __file_stream::seekg(streamoff offset, seekdir origin) {
    clear(rdstate() & ~eofbit);
    _M_seek(offset, origin, in);
    return *this;
}

__file_stream& __file_stream::seekp(streamoff offset, seekdir origin) {
    _M_seek(offset, origin, out);
    if (fail()) _M_cancel();
    return *this;
}

__file_stream& __file_stream::read(char* dst, streamsize count) {
    _M_count = 0;
    if (!_M_ready()) return *this;
    if (count < 0 || (!dst && count)) {
        setstate(failbit);
        return *this;
    }
    auto bytes = _M_file->read(dst, static_cast<unsigned>(count));
    if (!bytes) setstate(badbit);
    else if ((_M_count = *bytes) < count) setstate(eofbit | failbit);
    return *this;
}

__file_stream::int_type __file_stream::_M_next() {
    char c;
    auto bytes = _M_file->read(&c, 1);
    if (!bytes) setstate(badbit);
    else if (!*bytes) setstate(eofbit);
    else return traits_type::to_int_type(c);
    return -1;
}

void __file_stream::_M_back() {
    auto& file = *_M_file;
    if (!file.seek(file.position() - 1)) setstate(badbit);
}

__file_stream::int_type __file_stream::peek() {
    _M_count = 0;
    if (!_M_ready()) return -1;
    const auto c = _M_next();
    if (c != -1) _M_back();
    return c;
}

__file_stream::int_type __file_stream::get() {
    char c;
    read(&c, 1);
    return _M_count ? traits_type::to_int_type(c) : -1;
}

__file_stream& __file_stream::get(char& c) { return read(&c, 1); }

__file_stream& __file_stream::_M_line(char* dst, streamsize count, char delim, bool consume) {
    _M_count = 0;
    if (!dst || count < 0) {
        setstate(failbit);
        return *this;
    }
    streamsize length = 0;
    if (_M_ready()) {
        while (true) {
            const auto c = _M_next();
            if (c == -1) break;
            if (c == traits_type::to_int_type(delim)) {
                if (consume) ++_M_count;
                else _M_back();
                break;
            }
            if (length + 1 >= count) {
                _M_back();
                if (consume) setstate(failbit);
                break;
            }
            dst[length++] = traits_type::to_char_type(c);
            ++_M_count;
        }
    }
    if (count) dst[length] = '\0';
    if (!_M_count) setstate(failbit);
    return *this;
}

__file_stream& getline(__file_stream& input, string& dst, char delim) {
    if (!input._M_ready()) return input;
    dst.clear();
    while (true) {
        const auto c = input._M_next();
        if (c == -1) {
            if (dst.empty()) input.setstate(ios::failbit);
            break;
        }
        if (c == char_traits<char>::to_int_type(delim)) break;
        if (dst.size() == dst.max_size()) {
            input._M_back();
            input.setstate(ios::failbit);
            break;
        }
        dst.push_back(char_traits<char>::to_char_type(c));
    }
    return input;
}
}
