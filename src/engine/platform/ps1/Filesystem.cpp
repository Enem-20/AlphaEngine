#include <Alpha/Engine/GameAssets.hpp>
#include <filesystem>

namespace std::filesystem::__detail {
using Alpha::Engine::GameAssets;

static GameAssets volume;

GameAssets& disc(error_code& ec) {
    auto& archive = volume;
    static bool mounted{};
    if (!mounted) mounted = bool(archive.open());
    if (mounted) ec.clear();
    else ec = make_error_code(errc::io_error);
    return archive;
}

}

namespace std::filesystem {
namespace {
using Alpha::Engine::GameAssets;
using __detail::disc;

string key(const path& p, error_code& ec) {
    if (p.empty() || p.native().find('\0') != string::npos) {
        ec = make_error_code(errc::invalid_argument);
        return {};
    }
    auto name = absolute(p, ec).lexically_normal().relative_path().string();
    if (!name.empty() && name.back() == '/') name.pop_back();
    return name;
}

bool item(GameAssets& archive, unsigned index, string& name, unsigned& bytes, error_code& ec) {
    if (index >= archive.count()) return false;
    auto length = archive.entry(index, nullptr, 0, bytes);
    if (length && *length < name.max_size()) {
        name.resize(*length);
        if (archive.entry(index, name.data(), *length + 1, bytes)) return true;
    }
    ec = make_error_code(errc::io_error);
    return false;
}

unsigned lower(GameAssets& archive, string_view target, error_code& ec) {
    unsigned lo = 0, hi = archive.count(), bytes{};
    string name;
    while (lo < hi) {
        const auto mid = lo + (hi - lo) / 2;
        if (!item(archive, mid, name, bytes, ec)) return hi;
        if (string_view(name) < target) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

file_status info(file_type t) {
    constexpr auto read = perms::owner_read | perms::group_read | perms::others_read;
    constexpr auto exec = perms::owner_exec | perms::group_exec | perms::others_exec;
    return file_status(t, t == file_type::directory ? read | exec : read);
}

file_status lookup(const path& p, uintmax_t& size, error_code& ec) {
    auto name = key(p, ec);
    if (ec) return {};
    auto& archive = disc(ec);
    if (ec) return {};
    if (name.empty()) return info(file_type::directory);
    unsigned bytes{};
    string found;
    auto index = lower(archive, name, ec);
    if (ec) return {};
    if (item(archive, index, found, bytes, ec)) {
        if (found == name) {
            if (!p.has_filename() || p.filename() == ".") {
                ec = make_error_code(errc::not_a_directory);
                return file_status(file_type::not_found);
            }
            size = bytes;
            return info(file_type::regular);
        }
        name += '/';
        if (found < name) {
            index = lower(archive, name, ec);
            if (ec) return {};
            if (!item(archive, index, found, bytes, ec)) found.clear();
        }
        if (found.starts_with(name)) return info(file_type::directory);
    }
    if (ec) return {};
    ec = make_error_code(errc::no_such_file_or_directory);
    return file_status(file_type::not_found);
}
}

file_status status(const path& p, error_code& ec) noexcept {
    uintmax_t size{};
    return lookup(p, size, ec);
}

uintmax_t file_size(const path& p, error_code& ec) noexcept {
    uintmax_t size{};
    if (is_regular_file(lookup(p, size, ec))) return size;
    if (!ec) ec = make_error_code(errc::is_a_directory);
    return uintmax_t(-1);
}

bool is_empty(const path& p, error_code& ec) {
    uintmax_t size{};
    const auto s = lookup(p, size, ec);
    if (ec) return false;
    if (is_regular_file(s)) return size == 0;
    return !disc(ec).count();
}

void directory_entry::refresh(error_code& ec) noexcept {
    _M_status = lookup(_M_path, _M_bytes, ec);
}

template<bool R> void __directory_iterator<R>::_M_start(error_code& ec) {
    const auto s = filesystem::status(_M_base, ec);
    if (ec) return;
    if (!is_directory(s)) {
        ec = make_error_code(errc::not_a_directory);
        return;
    }
    _M_parent = key(_M_base, ec);
    if (!_M_parent.empty()) _M_parent += '/';
    _M_root = _M_parent.size();
    auto& archive = disc(ec);
    _M_index = _M_root ? lower(archive, _M_parent, ec) : 0;
    _M_next(ec);
}

template<bool R> void __directory_iterator<R>::_M_next(error_code& ec) {
    _M_recurse = true;
    if (ec) { _M_index = ~0u; return; }
    auto& archive = disc(ec);
    string name;
    unsigned bytes{};
    if (!item(archive, _M_index, name, bytes, ec)) { _M_index = ~0u; return; }
    while (!name.starts_with(_M_parent)) {
        if (!_M_depth) { _M_index = ~0u; return; }
        _M_parent.resize(_M_parent.rfind('/', _M_parent.size() - 2) + 1);
        --_M_depth;
    }
    const auto slash = name.find('/', _M_parent.size());
    const auto dir = slash != string::npos;
    if (dir) name.resize(slash);
    _M_entry._M_path = _M_base / name.substr(_M_root);
    _M_entry._M_status = info(dir ? file_type::directory : file_type::regular);
    _M_entry._M_bytes = dir ? 0 : bytes;
}

template<bool R> void __directory_iterator<R>::_M_skip(error_code& ec) {
    auto& archive = disc(ec);
    if (ec) return;
    _M_parent.back() = char('/' + 1);
    _M_index = lower(archive, _M_parent, ec);
    _M_parent.back() = '/';
}

template<bool R> __directory_iterator<R>& __directory_iterator<R>::increment(error_code& ec) {
    ec.clear();
    if (_M_index == ~0u) { ec = make_error_code(errc::invalid_argument); return *this; }
    if (_M_entry.is_directory()) {
        _M_parent += _M_entry.path().filename().native();
        _M_parent += '/';
        ++_M_depth;
        if (!R || !_M_recurse) _M_skip(ec);
    } else ++_M_index;
    _M_next(ec);
    return *this;
}

template class __directory_iterator<false>;
template class __directory_iterator<true>;
}
