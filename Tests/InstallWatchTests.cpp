// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Exercise the real vnode notifications in an isolated, disposable tree.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <sys/event.h>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <semaphore>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

// Pause at each wait, after registration and validation. This lets us undo
// a move or replace an object during the grace period without racing a timer.
static std::binary_semaphore waiting{0}, resumeWait{0};
static bool timer;
static int synchronizedEvent(int fd, const struct kevent *changes, int count,
                             struct kevent *events, int capacity, const timespec *delay) {
    if (!changes) {
        timer = delay != nullptr;
        waiting.release();
        assert(resumeWait.try_acquire_for(5s));
    }
    return kevent(fd, changes, count, events, capacity, delay);
}
#define kevent(...) synchronizedEvent(__VA_ARGS__)
#include "Sources/CLI/InstallWatch.h"
#undef kevent

static void expectWait(bool pending) {
    assert(waiting.try_acquire_for(5s));
    assert(timer == pending);
}
static void advance(bool pending) {
    resumeWait.release();
    expectWait(pending);
}
static void finish(std::future<int> &result) {
    resumeWait.release();
    assert(result.wait_for(5s) == std::future_status::ready && result.get() == 0);
}

int main() {
    char tmp[] = "/private/tmp/DisplayVolumeWatch.XXXXXXXX";
    assert(mkdtemp(tmp));
    const auto root = fs::canonical(tmp);
    const auto app = root / "Applications/Display Volume.app", binary = root / "DisplayWatch";
    const auto lock = root / "maintenance", trash = root / "Trash", moved = trash / "Display Volume 2.app";
    const auto renamed = app.parent_path() / "Renamed.app", other = root / "Documents/Copy.app";
    const install::Paths paths{app.c_str(), binary.c_str(), lock.c_str(), trash.string()};
    fs::create_directories(app);
    fs::create_directories(other.parent_path());
    fs::create_directories(trash / "Folder");
    std::ofstream(binary) << "v1";
    assert(!install::inside((root / "Trash-old/App").string(), paths.trash));
    assert(!install::inside((trash / "Folder/App").string(), paths.trash));
    assert(!install::inside(trash.string(), paths.trash));
    assert(!install::inside(moved.string(), ""));

    unsigned calls = 0;
    auto start = [&] {
        auto result = std::async(std::launch::async, [&] {
            return install::observe(paths, getuid(), 25ms, [&](int bundle, int monitor) {
                assert(install::trashed(bundle, monitor, paths));
                fs::create_directory(lock);
                assert(!install::trashed(bundle, monitor, paths));
                assert(install::trashed(bundle, monitor, paths, true));
                if (calls == 0) {
                    fs::rename(binary, root / "staged");
                    fs::rename(root / "staged", binary);
                }
                fs::remove(lock);
                return ++calls == 2; // Cancel the first prompt.
            });
        });
        expectWait(false);
        return result;
    };

    auto watch = start();
    fs::rename(app, renamed);
    advance(false);
    fs::rename(renamed, other);
    advance(false);
    fs::rename(other, moved);
    advance(true);
    fs::rename(moved, app); // Undo before the timeout.
    advance(false);

    fs::rename(app, moved);
    advance(true);
    fs::create_directories(app); // An upgrade has already put the new app in place.
    advance(false);
    fs::remove(app);
    fs::rename(moved, app);
    advance(false);

    fs::rename(app, moved);
    advance(true);
    fs::create_directory(lock); // Installer acquired the lock during the grace period.
    advance(false);
    assert(calls == 0);
    fs::remove(lock);
    fs::rename(moved, app);
    advance(false);

    fs::rename(app, moved);
    advance(true);
    advance(false);
    assert(calls == 1);
    advance(false); // Drain the rollback rename without prompting again.
    assert(calls == 1);
    fs::rename(moved, app);
    advance(false);
    fs::rename(app, moved);
    advance(true);
    finish(watch);
    assert(calls == 2);

    fs::rename(moved, app);
    watch = start();
    fs::rename(app, moved);
    advance(true);
    std::ofstream(root / "new") << "v2";
    fs::rename(root / "new", binary);
    finish(watch);
    fs::rename(moved, app);
    watch = start();
    fs::remove(app);
    finish(watch);
    assert(calls == 2);
    fs::remove_all(root);
    puts("PASS install watcher moves, undo, replacement, lock, rollback, cancel, retry and deletion.");
}
