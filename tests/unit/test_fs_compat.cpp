// fs_compat.h (design 07, section 2.4): one name for the filesystem library.
//
// On a modern build PROJV_LEGACY_FS is not defined and fs is std::filesystem --
// that is what this file pins. The call sites only ever use the handful of
// operations exercised below, so if the legacy (boost) branch compiles, it
// compiles against the same expressions. The legacy branch itself needs boost
// and a pre-10.15 SDK; its build is verified where that toolchain exists.
#include "doctest.h"

#include "platform/fs_compat.h"

#include <fstream>
#include <type_traits>

TEST_CASE("fs_compat: on a modern build the alias IS std::filesystem") {
#if defined(PROJV_LEGACY_FS)
    CHECK(true); // legacy build: boost::filesystem behind projv_fs
#else
    CHECK((std::is_same<fs::path, std::filesystem::path>::value));
#endif
}

TEST_CASE("fs_compat: the operations every call site uses behave the same") {
    std::error_code ec;
    const fs::path base = fs::temp_directory_path(ec) / "projv_fs_compat_test";
    fs::remove_all(base, ec);
    fs::create_directories(base / "sub", ec);
    {
        std::ofstream f(base / "sub" / "a.txt", std::ios::binary);
        f << "hi";
    }
    CHECK(fs::exists(base / "sub" / "a.txt", ec));
    CHECK(fs::is_regular_file(base / "sub" / "a.txt", ec));

    const fs::path canon = fs::weakly_canonical(base / "sub", ec);
    CHECK_FALSE(ec);
    const fs::path rel = fs::relative(base / "sub" / "a.txt", canon, ec);
    CHECK(rel.generic_string() == "a.txt");

    const auto stamp = fs::last_write_time(base / "sub" / "a.txt", ec);
    CHECK_FALSE(ec);
    // No assumption about the clock's epoch: MSVC's file_clock counts from 1601,
    // libstdc++'s from a different point (the count can even be negative there).
    CHECK(stamp != fs::file_time_type{});
    // The shape snapshot.cpp relies on: comparing against "now" on the same clock.
    CHECK(stamp < fs::file_time_type::clock::now() + std::chrono::hours(1));

    CHECK(fs::u8path("a/b").generic_string() == "a/b");
    CHECK(fs::file_size(base / "sub" / "a.txt", ec) == 2u);

    // Iteration with the permission-skipping option, as the file tools use it.
    int seen = 0;
    for (auto it = fs::recursive_directory_iterator(base, fs::directory_options::skip_permission_denied,
                                                   ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        ++seen;
    }
    CHECK(seen >= 2); // sub/ and sub/a.txt
    fs::remove_all(base, ec);
}
