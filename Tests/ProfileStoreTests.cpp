// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// All I/O is confined to a private temporary directory.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "ProfileStore.h"
#include <cassert>
#include <filesystem>
#include <fstream>

using namespace setup;
namespace fs = std::filesystem;
using Bytes = std::vector<unsigned char>;

static void put(const fs::path &path, const Bytes &data) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!data.empty())
        file.write(reinterpret_cast<const char *>(data.data()), data.size());
    file.close();
    assert(file);
}

static Bytes get(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    return Bytes(std::istreambuf_iterator<char>(file), {});
}

int main() {
    char path[] = "/private/tmp/DisplayVolumeLab-tests.XXXXXX";
    assert(mkdtemp(path));
    const fs::path directory(path), database = directory / "profiles-v1", legacy = directory / "target";
    ProfileStore store(path);
    Preference a;
    std::strcpy(a.uid, "fixture:a");
    a.mode = 128;
    auto original = Profiles::migrate(a);
    original.entries.front().limit(5);
    Profile b;
    std::strcpy(b.binding.uid, "fixture:b");
    b.ultra = true;
    assert(original.select(b));
    const auto bytes = original.encode();
    const auto idle = [] { return true; };
    assert(!store.writable() && !store.save(original, idle));
    auto clean = store.load();
    assert(clean && clean->entries.empty() && store.writable());
    assert(!store.save(Profiles{}, idle) && !fs::exists(database));

    const auto *raw = reinterpret_cast<const unsigned char *>(&a);
    const Bytes old(raw, raw + sizeof a);
    put(legacy, {0});
    assert(!store.load() && !store.save(original, idle) && !fs::exists(database));
    put(legacy, old);
    auto migrated = store.load();
    assert(migrated && migrated->entries.size() == 1 && migrated->lookup(a.uid)->binding.mode == 128);
    assert(!fs::exists(database));
    int writes = 0;
    assert(store.save(original, idle, [&](int fd, const void *data, size_t n) -> ssize_t {
        if (++writes == 2) {
            errno = EINTR;
            return -1;
        }
        return write(fd, data, std::min(n, size_t(73)));
    }));
    assert(writes > 2 && get(database) == bytes && get(legacy) == old);
    int reads = 0;
    auto readBack = store.load([&](int fd, void *data, size_t n) -> ssize_t {
        if (++reads == 2) {
            errno = EINTR;
            return -1;
        }
        return read(fd, data, std::min(n, size_t(67)));
    });
    assert(reads > 2 && readBack && readBack->encode() == bytes);

    // Do not fall back to a valid legacy device or reset the database after
    // a failed read. A successful save would otherwise erase the other screen.
    for (ssize_t failure : {0, -1}) {
        auto result = store.load([&](int, void *, size_t) {
            errno = EIO;
            return failure;
        });
        assert(!result && !store.writable() && !store.save(*migrated, idle));
        assert(get(database) == bytes && store.load() && store.writable());
    }
    auto damaged = [&](const Bytes &bad) {
        put(database, bad);
        assert(!store.load() && !store.writable() && !store.save(*migrated, idle));
        assert(get(database) == bad && get(legacy) == old);
        put(database, bytes);
        assert(!store.save(*migrated, idle)); // Recovery requires a fresh load.
        auto recovered = store.load();
        assert(recovered && recovered->encode() == bytes && store.writable());
    };
    damaged({});
    damaged(Bytes(bytes.begin(), bytes.end() - 1));
    damaged(Bytes(maxFileBytes + 1));
    auto unknown = bytes;
    unknown.front() ^= 0xff;
    damaged(unknown);

    bool checked = false;
    assert(!store.save(*migrated, [&] { checked = true; return false; }));
    assert(checked && get(database) == bytes);
    size_t written = 0;
    assert(!store.save(*migrated, idle, [&](int fd, const void *data, size_t) -> ssize_t {
        if (written++ == 0)
            return write(fd, data, 1);
        errno = ENOSPC;
        return -1;
    }));
    assert(written == 2 && get(database) == bytes);
    for (const auto &entry : fs::directory_iterator(directory))
        assert(entry.path() == legacy || entry.path() == database);
    assert(store.save(*migrated, idle) && get(database) == migrated->encode());
    fs::remove(database);
    fs::create_symlink(legacy, database);
    assert(!store.load() && !store.save(original, idle));
    assert(fs::is_symlink(database) && get(legacy) == old);
    fs::remove_all(directory);
    std::puts("PASS profile migration, interrupted I/O, damaged or unknown formats, recovery and atomic saves.");
}
