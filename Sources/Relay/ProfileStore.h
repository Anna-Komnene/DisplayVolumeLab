// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Owned by the relay control queue. No filesystem access on the audio path.
#pragma once
#include "Profiles.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace setup {
class ProfileStore {
    const std::string database, legacy, temporary;
    bool loaded = false;

    template <class Call> static auto retry(Call call) {
        auto result = call();
        while (result < 0 && errno == EINTR)
            result = call();
        return result;
    }

    template <class Read> static std::optional<Profiles> readFile(int fd, bool migrate, Read readBytes) {
        struct stat info{};
        if (retry([&] { return fstat(fd, &info); }) != 0 || !S_ISREG(info.st_mode) ||
            info.st_size <= 0 || size_t(info.st_size) > maxFileBytes)
            return {};
        std::vector<unsigned char> data(size_t(info.st_size));
        for (size_t offset = 0; offset < data.size();) {
            auto n = retry([&] { return readBytes(fd, data.data() + offset, data.size() - offset); });
            if (n <= 0)
                return {};
            offset += size_t(n);
        }
        // Reject a file that grew during the read, even if its prefix is valid.
        unsigned char extra;
        if (retry([&] { return readBytes(fd, &extra, 1); }) != 0)
            return {};
        if (migrate)
            return Profiles::migrate(decode(data));
        return Profiles::parse(data);
    }

  public:
    explicit ProfileStore(const std::string &directory)
        : database(directory + "/profiles-v1"), legacy(directory + "/target"),
          temporary(directory + "/settings.XXXXXX") {}

    // Only a successful load (including first use) enables writes. A failed
    // reload revokes the previous permission until the data can be read again.
    bool writable() const { return loaded; }

    template <class Read = decltype(&::read)> std::optional<Profiles> load(Read readBytes = ::read) {
        loaded = false;
        auto openFile = [](const std::string &path) {
            return retry([&] { return open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK); });
        };
        int fd = openFile(database);
        const bool migrate = fd < 0 && errno == ENOENT;
        if (migrate)
            fd = openFile(legacy);
        if (fd < 0) {
            if (errno != ENOENT)
                return {};
            loaded = true;
            return Profiles{};
        }
        auto profiles = readFile(fd, migrate, readBytes);
        if (close(fd) != 0 || !profiles || profiles->entries.empty())
            return {};
        loaded = true;
        return profiles;
    }

    template <class IdleCheck, class Write = decltype(&::write)>
    bool save(const Profiles &profiles, IdleCheck idle, Write writeBytes = ::write) const {
        if (!loaded)
            return false;
        const auto data = profiles.encode();
        if (data.empty())
            return false;
        auto path = temporary;
        int fd = mkstemp(path.data());
        if (fd < 0)
            return false;
        size_t offset = 0;
        while (offset < data.size()) {
            auto n = retry([&] { return writeBytes(fd, data.data() + offset, data.size() - offset); });
            if (n <= 0)
                break;
            offset += size_t(n);
        }
        const bool ok = offset == data.size() && retry([&] { return fsync(fd); }) == 0;
        // Playback can start while the file is being written. Recheck at commit.
        if (close(fd) == 0 && ok && idle() && rename(path.c_str(), database.c_str()) == 0)
            return true;
        unlink(path.c_str());
        return false;
    }
};
} // namespace setup
