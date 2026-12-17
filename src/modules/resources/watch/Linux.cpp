#include "Watch.hpp"
#include "Tree.hpp"

#include <cerrno>
#include <cstring>
#include <sys/inotify.h>
#include <unistd.h>

namespace Alpha::Engine::detail {

namespace {
constexpr auto entries = IN_CREATE | IN_DELETE | IN_MOVED_TO | IN_MOVED_FROM;
constexpr auto removed = IN_MOVE_SELF | IN_DELETE_SELF | IN_UNMOUNT | IN_IGNORED | IN_Q_OVERFLOW;
}

bool ResourceWatch::start() noexcept {
    fd_ = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (fd_ < 0) return false;
    return watchTree<false>(root_, recursive_, [this](const std::filesystem::path& path, bool) {
        constexpr auto flags = IN_ONLYDIR | IN_DONT_FOLLOW | IN_MODIFY | IN_CLOSE_WRITE |
                               IN_ATTRIB | IN_MOVE_SELF | IN_DELETE_SELF | entries;
        return inotify_add_watch(fd_, path.c_str(), flags) >= 0;
    });
}

ResourceWatch::Change ResourceWatch::poll() noexcept {
    char buffer[1024];
    const auto count = ::read(fd_, buffer, sizeof(buffer));
    if (count < 0 && errno == EAGAIN) return Change::None;
    if (count < 0 && errno == EINTR) return Change::Files;
    if (count <= 0) return Change::Rebuild;
    for (ssize_t pos = 0; pos < count;) {
        inotify_event event;
        std::memcpy(&event, buffer + pos, sizeof(event));
        if ((event.mask & removed) ||
            (recursive_ && (event.mask & IN_ISDIR) && (event.mask & entries)))
            return Change::Rebuild;
        pos += sizeof(event) + event.len;
    }
    return Change::Files;
}

void ResourceWatch::stop() noexcept {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
}

}
