// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// One vnode subscription for the installed bundle, no directory enumeration.
// Keep the original descriptors across moves and through the authorization UI.
#pragma once
#include <sys/event.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <fcntl.h>
#include <unistd.h>
#include <limits.h>
#include <cerrno>
#include <chrono>
#include <string>
#include <string_view>

namespace install {
inline constexpr char app[] = "/Applications/Display Volume.app";
inline constexpr char watcher[] = "/Library/Application Support/DisplayVolumeLab/DisplayWatch";
inline constexpr char maintenance[] = "/private/var/run/local.displayvolumelab.maintenance";
inline bool missing(const char *path) {
    struct stat st{};
    return lstat(path, &st) < 0 && errno == ENOENT;
}
inline bool same(int fd, const char *path) {
    struct stat pinned{}, current{};
    return fstat(fd, &pinned) == 0 && lstat(path, &current) == 0 &&
           pinned.st_dev == current.st_dev && pinned.st_ino == current.st_ino;
}
inline bool inside(std::string_view path, std::string_view trash) {
    if (trash.empty() || trash.front() != '/' || !path.starts_with(trash))
        return false;
    path.remove_prefix(trash.size());
    return path.size() > 1 && path.front() == '/' && path.find('/', 1) == path.npos &&
           path != "/." && path != "/..";
}
struct Paths {
    const char *bundle, *binary, *lock;
    std::string trash;
};
inline bool trashed(int fd, int binary, const Paths &p, bool authorized = false) {
    char path[PATH_MAX]{};
    struct stat st{};
    return same(binary, p.binary) && missing(p.bundle) && (authorized || missing(p.lock)) &&
           !fstat(fd, &st) && st.st_nlink && S_ISDIR(st.st_mode) &&
           !fcntl(fd, F_GETPATH, path) && inside(path, p.trash);
}
struct Handle {
    int fd;
    ~Handle() { if (fd >= 0) close(fd); }
};
// The handler runs only after the observed directory itself has been in
// this user's Trash for a quiet interval. Replacing an app never qualifies.
template <typename Handler>
int observe(const Paths &p, uid_t owner, std::chrono::milliseconds grace, Handler handler) {
    using namespace std::chrono;
    Handle dir{open(p.bundle, O_EVTONLY | O_NOFOLLOW | O_DIRECTORY | O_CLOEXEC)};
    Handle binary{open(p.binary, O_EVTONLY | O_NOFOLLOW | O_CLOEXEC)};
    Handle queue{kqueue()};
    struct stat st{};
    if (dir.fd < 0 || binary.fd < 0 || queue.fd < 0 || fstat(dir.fd, &st) || st.st_uid != owner ||
        fstat(binary.fd, &st) || st.st_uid != owner || !S_ISREG(st.st_mode)) return 1;
    struct kevent changes[2]{};
    constexpr unsigned events = NOTE_RENAME | NOTE_DELETE | NOTE_REVOKE;
    EV_SET(&changes[0], dir.fd, EVFILT_VNODE, EV_ADD | EV_CLEAR, events, 0, nullptr);
    EV_SET(&changes[1], binary.fd, EVFILT_VNODE, EV_ADD | EV_CLEAR, events, 0, nullptr);
    if (kevent(queue.fd, changes, 2, nullptr, 0, nullptr) < 0 ||
        !same(dir.fd, p.bundle) || !same(binary.fd, p.binary)) return 1;
    auto due = steady_clock::time_point::max();
    while (true) {
        timespec delay{};
        bool pending = due != steady_clock::time_point::max();
        if (pending) {
            auto ns = duration_cast<nanoseconds>(due - steady_clock::now()).count();
            if (ns > 0) delay = {time_t(ns / 1000000000), long(ns % 1000000000)};
        }
        struct kevent event{};
        int n = kevent(queue.fd, nullptr, 0, &event, 1, pending ? &delay : nullptr);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 || (event.flags & EV_ERROR)) return 1;
        if (n && (event.fflags & (NOTE_DELETE | NOTE_REVOKE))) return 0;
        if (n && event.ident == uintptr_t(binary.fd)) {
            // Rollback can move the running watcher into staging and back
            // while the dialog is open. Keep watching only the original file.
            if (!same(binary.fd, p.binary)) return 0;
            continue;
        }
        due = steady_clock::time_point::max();
        if (!trashed(dir.fd, binary.fd, p)) continue;
        if (n) {
            due = steady_clock::now() + grace;
        } else if (handler(dir.fd, binary.fd)) {
            return 0;
        }
    }
}
} // namespace install
