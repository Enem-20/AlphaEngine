#include "Watch.hpp"

#include <new>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace Alpha::Engine::detail {

struct ResourceWatch::Requests {
    struct Request {
        HANDLE directory = INVALID_HANDLE_VALUE;
        OVERLAPPED operation{};
        alignas(DWORD) char buffer[1024];
        bool pending{};

        ~Request() {
            if (directory == INVALID_HANDLE_VALUE) return;
            if (pending) {
                CancelIoEx(directory, &operation);
                DWORD ignored;
                GetOverlappedResult(directory, &operation, &ignored, TRUE);
            }
            CloseHandle(directory);
        }

        bool open(const std::filesystem::path& path) noexcept {
            directory = CreateFileW(path.c_str(), FILE_LIST_DIRECTORY,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
                                    nullptr);
            return directory != INVALID_HANDLE_VALUE;
        }

        bool arm(bool recursive, DWORD filter) noexcept {
            operation = {};
            pending = ReadDirectoryChangesW(directory, buffer, sizeof(buffer), recursive,
                                             filter, nullptr, &operation, nullptr);
            return pending;
        }

        Change poll() noexcept {
            if (!pending) return Change::None;
            DWORD bytes = 0;
            const bool ok = GetOverlappedResult(directory, &operation, &bytes, FALSE);
            if (!ok && GetLastError() == ERROR_IO_INCOMPLETE) return Change::None;
            pending = false;
            return ok && bytes ? Change::Files : Change::Rebuild;
        }
    };
    static constexpr DWORD filters = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
        FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_ATTRIBUTES;
    Request parent, tree;
};

bool ResourceWatch::start() noexcept {
    requests_ = new (std::nothrow) Requests;
    if (!requests_) return false;
    std::error_code error;
    auto path = std::filesystem::absolute(root_, error).lexically_normal();
    if (error) return false;
    if (path.has_relative_path() && path.filename().empty()) path = path.parent_path();
    if (path.has_relative_path() &&
        (!requests_->parent.open(path.parent_path()) ||
         !requests_->parent.arm(false, FILE_NOTIFY_CHANGE_DIR_NAME)))
        return false;
    if (!requests_->tree.open(path) || !requests_->tree.arm(recursive_, Requests::filters)) return false;
    if (recursive_ && GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")) {
        std::filesystem::recursive_directory_iterator it(path, error), end;
        while (!error && it != end) it.increment(error);
    }
    return !error;
}

ResourceWatch::Change ResourceWatch::poll() noexcept {
    if (requests_->parent.poll() != Change::None) return Change::Rebuild;
    const auto event = requests_->tree.poll();
    if (event == Change::Files && !requests_->tree.arm(recursive_, Requests::filters))
        return Change::Rebuild;
    return event;
}

void ResourceWatch::stop() noexcept {
    delete requests_;
    requests_ = nullptr;
}

}
