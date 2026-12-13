#pragma once
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include <unistd.h>

namespace ytui {
// Keep a copy of a file we could not read, because the next save replaces it.
// Returns what to tell the user, or "" for an empty or missing file.
inline std::string keep_unreadable(const std::string& path) {
    std::error_code ec;
    if (std::filesystem::file_size(path, ec) == 0 || ec) return {};
    const std::string copy = path + ".broken";
    std::filesystem::copy_file(path, copy, std::filesystem::copy_options::overwrite_existing, ec);
    const std::string name = std::filesystem::path(path).filename().string();
    return ec ? name + " is damaged and could not be copied"
              : name + " is damaged, kept a copy as " + name + ".broken";
}

// Replace only after a complete, durable write in the destination directory.
// A symlink stays a symlink: the file it points to is the one replaced.
inline bool atomic_write(const std::string& target, const std::string& data,
                         std::string* error = nullptr) {
    std::error_code ec;
    std::string path = target;
    if (std::filesystem::is_symlink(target, ec)) {
        auto real = std::filesystem::weakly_canonical(target, ec);
        if (!ec) path = real.string();
    }
    std::vector<char> temp(path.begin(), path.end());
    const std::string suffix = ".tmp.XXXXXX";
    temp.insert(temp.end(), suffix.begin(), suffix.end());
    temp.push_back('\0');
    int fd = ::mkstemp(temp.data());
    if (fd < 0) { if (error) *error = std::strerror(errno); return false; }
    bool ok = true;
    size_t offset = 0;
    while (offset < data.size()) {
        ssize_t n = ::write(fd, data.data() + offset, data.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
        offset += static_cast<size_t>(n);
    }
    if (ok && ::fsync(fd) != 0) ok = false;
    int saved_errno = errno;
    if (::close(fd) != 0 && ok) { ok = false; saved_errno = errno; }
    if (ok && ::rename(temp.data(), path.c_str()) != 0) {
        ok = false; saved_errno = errno;
    }
    if (!ok) {
        ::unlink(temp.data());
        if (error) *error = std::strerror(saved_errno);
    }
    return ok;
}
} // namespace ytui
