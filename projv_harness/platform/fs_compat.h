#pragma once
// The one name for the filesystem library in this tree.
//
// Why a header instead of `namespace fs = std::filesystem;` in every file:
// std::filesystem arrived with macOS 10.15, and this project still has to build
// on macOS 10.13 / 10.14, whose libc++ never had it. There the CMake build
// defines PROJV_LEGACY_FS and `fs` below points at boost::filesystem instead,
// with the handful of API differences smoothed over right here. Every other
// file says `fs::` and does not care which library is underneath.
//
// Modern builds (Windows, Linux, Android, macOS 10.15+) leave the macro unset:
// `fs` is then exactly std::filesystem and this header adds nothing. One set of
// sources, compiled both ways.

#if defined(PROJV_LEGACY_FS)

#include <boost/filesystem.hpp>
#include <chrono>
#include <ctime>
#include <string>
#include <system_error>

namespace projv_fs {

// --- names boost already has, re-exported so `fs::` reads the same ---------
using boost::filesystem::absolute;
using boost::filesystem::copy_file;
using boost::filesystem::copy_options;
using boost::filesystem::create_directories;
using boost::filesystem::create_symlink;
using boost::filesystem::current_path;
using boost::filesystem::directory_entry;
using boost::filesystem::directory_iterator;
using boost::filesystem::directory_options;
using boost::filesystem::equivalent;
using boost::filesystem::exists;
using boost::filesystem::file_size;
using boost::filesystem::is_directory;
using boost::filesystem::is_regular_file;
using boost::filesystem::is_symlink;
using boost::filesystem::path;
using boost::filesystem::read_symlink;
using boost::filesystem::recursive_directory_iterator;
using boost::filesystem::remove;
using boost::filesystem::remove_all;
using boost::filesystem::rename;
using boost::filesystem::temp_directory_path;

// --- the differences, smoothed ---------------------------------------------
//
// 1. Time. fs::last_write_time returns a file_time_type on the
//    file clock; boost returns a std::time_t. The call sites only take
//    .time_since_epoch().count(), compare two stamps, subtract now(), or add
//    them to system_clock. So the shim returns a system_clock time point and
//    calls it file_time_type: the same expressions compile, at one-second
//    resolution -- which is all an mtime stamp needs.
using file_time_type = std::chrono::system_clock::time_point;

inline file_time_type last_write_time(const path& p, std::error_code& ec) {
    const std::time_t t = boost::filesystem::last_write_time(p, ec);
    if (ec) return file_time_type();
    return std::chrono::system_clock::from_time_t(t);
}
inline file_time_type last_write_time(const path& p) {
    std::error_code ec;
    const file_time_type t = last_write_time(p, ec);
    if (ec) throw boost::filesystem::filesystem_error("last_write_time", p, ec);
    return t;
}

// 2. weakly_canonical: not in every boost release. canonical() when the path
//    exists (the case the callers depend on: symlinks resolved), otherwise the
//    absolute lexical normal form, which is the "weak" half.
inline path weakly_canonical(const path& p, std::error_code& ec) {
    path c = boost::filesystem::canonical(p, ec);
    if (!ec) return c;
    ec.clear();
    return boost::filesystem::absolute(p, ec).lexically_normal();
}

// 3. relative: exists in newer boost; spelled out here so the vendored boost
//    version does not decide whether the build works.
inline path relative(const path& p, const path& base, std::error_code& ec) {
    ec.clear();
    const path cp = weakly_canonical(p, ec);
    if (ec) return path();
    const path cb = weakly_canonical(base, ec);
    if (ec) return path();
    return cp.lexically_relative(cb);
}

// 4. u8path: no boost equivalent. On macOS the narrow encoding is already
//    UTF-8, so the UTF-8 path and the native path are the same bytes.
inline path u8path(const std::string& s) {
    return path(s);
}

} // namespace projv_fs

namespace fs = projv_fs;

#else

#include <filesystem>

namespace fs = std::filesystem;

#endif
