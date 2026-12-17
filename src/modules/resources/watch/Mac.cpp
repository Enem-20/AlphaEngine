#include "Watch.hpp"
#include "Tree.hpp"

#include <cerrno>
#include <fcntl.h>
#include <sys/event.h>
#include <sys/resource.h>
#include <unistd.h>

namespace Alpha::Engine::detail {

bool ResourceWatch::start() noexcept {
    struct rlimit limit;
    if (getrlimit(RLIMIT_NOFILE, &limit) < 0) return false;
    fd_ = kqueue();
    if (fd_ < 0 || fcntl(fd_, F_SETFD, FD_CLOEXEC) < 0) return false;

    return watchTree<true>(root_, recursive_, [&](const std::filesystem::path& path, bool directory) {
        const int file = ::open(path.c_str(), O_EVTONLY | O_CLOEXEC | O_NOFOLLOW);
        if (file < 0) return false;
        files_.push_back(file);
        if (static_cast<rlim_t>(file) >= limit.rlim_cur - limit.rlim_cur / 4) return false;
        struct kevent event;
        constexpr auto flags = NOTE_WRITE | NOTE_EXTEND | NOTE_ATTRIB | NOTE_RENAME |
                               NOTE_DELETE | NOTE_LINK | NOTE_REVOKE;
        EV_SET(&event, file, EVFILT_VNODE, EV_ADD | EV_CLEAR, flags, 0, directory ? this : nullptr);
        return kevent(fd_, &event, 1, nullptr, 0, nullptr) == 0;
    });
}

ResourceWatch::Change ResourceWatch::poll() noexcept {
    struct kevent events[16];
    const timespec immediate{};
    const int count = kevent(fd_, nullptr, 0, events, 16, &immediate);
    if (count < 0) return errno == EINTR ? Change::Files : Change::Rebuild;
    for (int i = 0; i < count; ++i) {
        const auto& event = events[i];
        if (event.udata || (event.flags & (EV_ERROR | EV_EOF)) ||
            (event.fflags & (NOTE_RENAME | NOTE_DELETE | NOTE_REVOKE)))
            return Change::Rebuild;
    }
    return count ? Change::Files : Change::None;
}

void ResourceWatch::stop() noexcept {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    for (int file : files_) ::close(file);
    files_.clear();
}

}
