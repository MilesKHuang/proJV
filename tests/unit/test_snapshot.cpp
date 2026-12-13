// snapshot: the engine behind /undo.
//
// Two layers are tested here: SHA-256 (content addressing depends on it, so a
// wrong digest silently corrupts every restore) and one end-to-end turn that
// modifies, adds and deletes a file and then undoes all three.
#include "doctest.h"

#include "core/store/snapshot.h"
#include "platform/process/isystem_util.h"
#include "common/sha256.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

// snapshot::open() resolves projv_files through SystemUtil, which throws until
// Init() has run. main_tui does that at startup; a test binary has to do it here.
struct EnsureSystemUtil {
    EnsureSystemUtil() {
        try {
            SystemUtil::Init(CreateSystemUtil());
        } catch (...) {
            // already initialised by another translation unit -- fine
        }
    }
};
EnsureSystemUtil g_ensureSystemUtil;

fs::path makeTempDir(const std::string& tag) {
    std::error_code ec;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path p =
        fs::temp_directory_path(ec) / ("projv_snaptest_" + tag + "_" + std::to_string(stamp));
    fs::create_directories(p, ec);
    return p;
}

// A distinct mtime per write. The scanner decides "changed" from mtime + size, and some filesystems
// (WSL2's, for one) hand out the same stamp for several writes inside one tick -- measured, not
// assumed. A human edit is seconds apart, so this is what the code is expected to see.
void writeFile(const fs::path& p, const std::string& text) {
    static std::int64_t tick = 0;
    {
        std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
        ofs << text;
    }
    ++tick;
    std::error_code ec;
    fs::last_write_time(p,
                        fs::file_time_type(std::chrono::seconds(1700000000)) +
                            std::chrono::milliseconds(10 * tick),
                        ec);
}

std::string readFile(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

} // namespace

TEST_CASE("sha256: FIPS 180-4 vectors") {
    CHECK(sha256::hexOf("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256::hexOf("abc") ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256::hexOf("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST_CASE("sha256: chunked input matches one-shot") {
    const std::string a(1000, 'x');
    sha256::Hasher h;
    for (int i = 0; i < 100; ++i)
        h.update(a.data() + i, 10);
    CHECK(h.hex() == sha256::hexOf(a));
}

TEST_CASE("snapshot: undo restores modified, added and deleted files") {
    const fs::path ws = makeTempDir("ws");
    writeFile(ws / "a.txt", "line1\n");
    writeFile(ws / "b.txt", "keep\n");

    std::string err;
    const snapshot::Store store = snapshot::open(ws.string(), 7, 0, err);
    REQUIRE(store != snapshot::kNoStore);
    CHECK(snapshot::isAvailable(store));

    const int turn = snapshot::beginTurn(store, "test_session", err);
    REQUIRE(turn >= 0);

    writeFile(ws / "a.txt", "line1 changed\n"); // modified
    writeFile(ws / "c.txt", "new\n");           // added
    fs::remove(ws / "b.txt");                   // deleted

    REQUIRE(snapshot::endTurn(store, turn, err));
    CHECK(snapshot::lastTurn(store, "test_session") == turn);

    const snapshot::Report rep = snapshot::undoLast(store, "test_session", false);
    CHECK(rep.ok);
    CHECK(rep.turnSeq == turn);
    CHECK(rep.restored.size() == 2); // a.txt + b.txt
    CHECK(rep.removed.size() == 1);  // c.txt

    CHECK(readFile(ws / "a.txt") == "line1\n");
    CHECK(readFile(ws / "b.txt") == "keep\n");
    CHECK_FALSE(fs::exists(ws / "c.txt"));

    // An undone turn cannot be undone twice.
    CHECK(snapshot::lastTurn(store, "test_session") == -1);
    const snapshot::Report again = snapshot::undoLast(store, "test_session", false);
    CHECK_FALSE(again.ok);
    CHECK_FALSE(again.error.empty());

    snapshot::close();
    std::error_code ec;
    fs::remove_all(ws, ec);
}

TEST_CASE("snapshot: a file edited after the turn needs force") {
    const fs::path ws = makeTempDir("force");
    writeFile(ws / "d.txt", "one\n");
    writeFile(ws / "e.txt", "keep\n");

    std::string err;
    const snapshot::Store store = snapshot::open(ws.string(), 7, 0, err);
    REQUIRE(store != snapshot::kNoStore);
    const int turn = snapshot::beginTurn(store, "force_session", err);
    REQUIRE(turn >= 0);
    writeFile(ws / "d.txt", "two\n");
    writeFile(ws / "e.txt", "changed\n");
    REQUIRE(snapshot::endTurn(store, turn, err));

    // The user edits one of the two files by hand after the turn ended.
    writeFile(ws / "d.txt", "three\n");

    const snapshot::Report guarded = snapshot::undoLast(store, "force_session", false);
    CHECK_FALSE(guarded.ok);
    CHECK(guarded.needsForce);
    CHECK(readFile(ws / "d.txt") == "three\n"); // untouched
    // All-or-nothing: the file nobody touched must NOT have been restored,
    // otherwise the "not executed" message would be a lie.
    CHECK(readFile(ws / "e.txt") == "changed\n");

    const snapshot::Report forced = snapshot::undoLast(store, "force_session", true);
    CHECK(forced.ok);
    CHECK(readFile(ws / "d.txt") == "one\n");
    CHECK(readFile(ws / "e.txt") == "keep\n");

    snapshot::close();
    std::error_code ec;
    fs::remove_all(ws, ec);
}

TEST_CASE("snapshot: one store per workspace, the same folder shares it") {
    const fs::path wsA = makeTempDir("ws_a");
    const fs::path wsB = makeTempDir("ws_b");
    writeFile(wsA / "a.txt", "a0\n");
    writeFile(wsB / "b.txt", "b0\n");

    std::string err;
    const snapshot::Store sA = snapshot::open(wsA.string(), 7, 0, err);
    const snapshot::Store sB = snapshot::open(wsB.string(), 7, 0, err);
    REQUIRE(sA != snapshot::kNoStore);
    REQUIRE(sB != snapshot::kNoStore);
    CHECK(sA != sB);
    CHECK(snapshot::isAvailable(sA));
    CHECK(snapshot::isAvailable(sB));

    // The studio's second pane on the same folder: same handle, so one baseline
    // and one index.db, and no second scan.
    CHECK(snapshot::open(wsA.string(), 7, 0, err) == sA);

    const int turn = snapshot::beginTurn(sA, "sess_a", err);
    REQUIRE(turn >= 0);
    writeFile(wsA / "a.txt", "a1\n");
    REQUIRE(snapshot::endTurn(sA, turn, err));

    CHECK(snapshot::lastTurn(sA, "sess_a") == turn);
    // The other workspace does not contain that turn at all: before the fix the
    // store was process-wide, so it did.
    CHECK(snapshot::lastTurn(sB, "sess_a") == -1);

    const snapshot::Report r = snapshot::undoLast(sA, "sess_a", false);
    CHECK(r.ok);
    CHECK(readFile(wsA / "a.txt") == "a0\n");
    CHECK(readFile(wsB / "b.txt") == "b0\n");

    snapshot::close();
    std::error_code ec;
    fs::remove_all(wsA, ec);
    fs::remove_all(wsB, ec);
}

TEST_CASE("snapshot: two sessions in one workspace keep their own files") {
    const fs::path ws = makeTempDir("ws_two");
    writeFile(ws / "a.txt", "a0\n");
    writeFile(ws / "b.txt", "b0\n");

    std::string err;
    const snapshot::Store store = snapshot::open(ws.string(), 7, 0, err);
    REQUIRE(store != snapshot::kNoStore);

    // Both panes run a turn at the same time: A edits a.txt, B edits b.txt.
    const int ta = snapshot::beginTurn(store, "sess_a", err);
    REQUIRE(ta >= 0);
    writeFile(ws / "a.txt", "a1\n");

    const int tb = snapshot::beginTurn(store, "sess_b", err);
    REQUIRE(tb >= 0);
    writeFile(ws / "b.txt", "b1\n");
    REQUIRE(snapshot::endTurn(store, tb, err)); // B ends first, so b.txt is B's

    // A's turn saw b.txt change, but that change is B's work: A must not record
    // it, or A's /undo would offer to revert a file A never touched.
    REQUIRE(snapshot::endTurn(store, ta, err));

    const snapshot::Report rb = snapshot::undoLast(store, "sess_b", false);
    CHECK(rb.ok);
    CHECK(readFile(ws / "b.txt") == "b0\n");
    CHECK(readFile(ws / "a.txt") == "a1\n"); // A's file untouched by B's undo

    const snapshot::Report ra = snapshot::undoLast(store, "sess_a", false);
    CHECK(ra.ok);
    CHECK(readFile(ws / "a.txt") == "a0\n");

    snapshot::close();
    std::error_code ec;
    fs::remove_all(ws, ec);
}
TEST_CASE("snapshot: a build tree is not tracked, a folder that merely starts with 'build' is") {
    const fs::path ws = makeTempDir("ws_skip");
    fs::create_directories(ws / "build-e2e");
    fs::create_directories(ws / "cmake-build-debug");
    fs::create_directories(ws / "builder");
    writeFile(ws / "keep.txt", "k0\n");
    writeFile(ws / "builder/b.txt", "b0\n");
    writeFile(ws / "build-e2e/artifact.txt", "x0\n");
    writeFile(ws / "cmake-build-debug/out.txt", "y0\n");

    std::string err;
    const snapshot::Store store = snapshot::open(ws.string(), 7, 0, err);
    REQUIRE(store != snapshot::kNoStore);
    const int turn = snapshot::beginTurn(store, "skip_session", err);
    REQUIRE(turn >= 0);

    // One turn that touches both kinds: real files, and files inside a build tree. The
    // `builder/` directory is source and must stay tracked -- the prefix carries the
    // separator for exactly that reason.
    writeFile(ws / "keep.txt", "k1\n");
    writeFile(ws / "builder/b.txt", "b1\n");
    writeFile(ws / "build-e2e/artifact.txt", "x1\n");
    writeFile(ws / "cmake-build-debug/out.txt", "y1\n");
    fs::create_directories(ws / "build-e2e/sub");
    writeFile(ws / "build-e2e/sub/new.txt", "n\n");
    REQUIRE(snapshot::endTurn(store, turn, err));

    const snapshot::Report r = snapshot::undoLast(store, "skip_session", false);
    CHECK(r.ok);
    CHECK(r.restored.size() == 2); // keep.txt + builder/b.txt, nothing from a build tree
    CHECK(readFile(ws / "keep.txt") == "k0\n");
    CHECK(readFile(ws / "builder/b.txt") == "b0\n");
    // Never recorded, so the undo left them exactly as the turn left them: an /undo
    // must not be able to delete a build tree.
    CHECK(readFile(ws / "build-e2e/artifact.txt") == "x1\n");
    CHECK(readFile(ws / "cmake-build-debug/out.txt") == "y1\n");
    CHECK(fs::exists(ws / "build-e2e/sub/new.txt"));

    snapshot::close();
    std::error_code ec;
    fs::remove_all(ws, ec);
}
