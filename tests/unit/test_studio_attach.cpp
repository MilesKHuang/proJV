// Design 06, parts 2 + 3: the pure pieces a unit test can reach without a window --
// the attachment serialization, the image-path passthrough, findFileRefs and the
// WAV builder, and the ASR error mapping.
#include "doctest.h"

#include "client/deepseek.h"
#include "studio/studio_audio.h"
#include "studio/studio_paths.h"
#include "studio/studio_voice.h"
#include "view/bubble_model.h"
#include "view/view_model.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace fs = std::filesystem;

namespace {

std::string writeTemp(const fs::path& p, const std::string& content) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    f << content;
    return p.generic_string();
}

} // namespace

TEST_CASE("composeInput: attachments are quoted @ for images, bare paths for files") {
    view_model::Pill img;
    img.kind = "image";
    img.target = "C:/my folder/pic.png";
    img.label = "pic.png";
    view_model::Pill file;
    file.kind = "file";
    file.target = "C:/proj/notes.md";
    file.label = "notes.md";
    view_model::InputView in;
    in.text = "what is this?";
    in.attachments = {img, file};
    CHECK(view_model::composeInput(in) ==
          "@\"C:/my folder/pic.png\" C:/proj/notes.md what is this?");
}

TEST_CASE("imagePaths travel from Message.images through the bubble to the ChatRow") {
    Message m = Message::User("what is this?");
    ImageAttachment att;
    att.path = "C:/tmp/a.png";
    m.images.push_back(att);
    const auto bubbles = bubble_model::deriveBubbles(m);
    REQUIRE(bubbles.size() == 1);
    REQUIRE(bubbles[0].imagePaths.size() == 1);
    CHECK(bubbles[0].imagePaths[0] == "C:/tmp/a.png");
    // The TUI text keeps the "[Image] a.png" line; only imagePaths is new.
    CHECK(bubbles[0].content.find("[Image] a.png") != std::string::npos);
    view_model::Source src;
    src.bubbles = bubbles;
    const view_model::Screen s = view_model::build(src);
    REQUIRE(s.chat.size() == 1);
    REQUIRE(s.chat[0].imagePaths.size() == 1);
    CHECK(s.chat[0].imagePaths[0] == "C:/tmp/a.png");
}

TEST_CASE("findFileRefs: absolute, relative, quoted, code and URL") {
    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / "projv_test_refs";
    fs::remove_all(root, ec);
    const std::string a = writeTemp(root / "a.txt", "a");
    const std::string spaced = writeTemp(root / "my folder" / "b.txt", "b");
    const std::string wsFile = writeTemp(root / "ws" / "notes.md", "n");
    fs::create_directories(root / "adir", ec);
    const std::string ws = (root / "ws").generic_string();

    // Plain absolute path, relative path against the workspace, duplicate removed.
    const std::string text = "see " + a + " and ./notes.md and again " + a + " end";
    const auto refs = studio::findFileRefs(text, ws);
    REQUIRE(refs.size() == 2);
    CHECK(refs[0].find("a.txt") != std::string::npos);
    CHECK(fs::path(refs[1]) == fs::path(wsFile).lexically_normal());

    // Quoted and bare paths with spaces; a directory is not a reference.
    CHECK(studio::findFileRefs("\"" + spaced + "\"", ws).size() == 1);
    CHECK(studio::findFileRefs("open " + spaced + " now", ws).size() == 1);
    // A path glued to CJK / ASCII punctuation with no space still hits.
    CHECK(studio::findFileRefs("构建脚本在 " + a + "（说明）。", ws).size() == 1);
    CHECK(studio::findFileRefs("see " + a + ".", ws).size() == 1);
    CHECK(studio::findFileRefs("\"" + (root / "adir").generic_string() + "\"", ws).empty());

    // Code spans, code blocks and URLs do not count.
    CHECK(studio::findFileRefs("`" + a + "`", ws).empty());
    CHECK(studio::findFileRefs("```\n" + a + "\n```", ws).empty());
    CHECK(studio::findFileRefs("https://example.com/" + a, ws).empty());
    // A URL token is skipped as a whole (the '/' after "https:" never becomes a
    // "//host" candidate) and the text after it is still scanned.
    CHECK(studio::findFileRefs("see https://example.com/x and " + a, ws).size() == 1);
    CHECK(studio::findFileRefs("(http://example.com/x)," + a, ws).size() == 1);
    CHECK(studio::findFileRefs("https://example.com/x，见 " + a, ws).size() == 1);
    CHECK(studio::findFileRefs("http://example.com/./notes.md", ws).empty());
    // A missing path and a bare word are not references.
    CHECK(studio::findFileRefs(a + ".missing", ws).empty());
    CHECK(studio::findFileRefs("notes.md", ws).empty());
    fs::remove_all(root, ec);
}

TEST_CASE("buildWav: 16 kHz mono 16-bit PCM, capped at 120 s and under 8 MiB") {
    std::vector<int16_t> pcm(16, 0x1234);
    const std::string wav = studio::audio::buildWav(pcm.data(), pcm.size());
    REQUIRE(wav.size() == 44u + 32u);
    CHECK(wav.compare(0, 4, "RIFF") == 0);
    CHECK(wav.compare(8, 4, "WAVE") == 0);
    CHECK(wav.compare(12, 4, "fmt ") == 0);
    CHECK(wav.compare(36, 4, "data") == 0);
    auto u32 = [&wav](size_t off) {
        return static_cast<unsigned>(static_cast<unsigned char>(wav[off])) |
               (static_cast<unsigned>(static_cast<unsigned char>(wav[off + 1])) << 8) |
               (static_cast<unsigned>(static_cast<unsigned char>(wav[off + 2])) << 16) |
               (static_cast<unsigned>(static_cast<unsigned char>(wav[off + 3])) << 24);
    };
    auto u16 = [&wav](size_t off) {
        return static_cast<unsigned>(static_cast<unsigned char>(wav[off])) |
               (static_cast<unsigned>(static_cast<unsigned char>(wav[off + 1])) << 8);
    };
    CHECK(u16(20) == 1);         // PCM
    CHECK(u16(22) == 1);         // mono
    CHECK(u32(24) == 16000);     // 16 kHz
    CHECK(u16(34) == 16);        // 16-bit
    CHECK(u32(40) == 32u);       // data size
    // A longer buffer is truncated to exactly 120 s: 16000 * 120 * 2 bytes.
    std::vector<int16_t> big(studio::audio::kMaxSamples + 1000, 0);
    const std::string wavBig = studio::audio::buildWav(big.data(), big.size());
    CHECK(wavBig.size() == 44u + studio::audio::kMaxSamples * 2u);
    CHECK(wavBig.size() < studio::audio::kMaxWavBytes);
}

TEST_CASE("transcribeErrorMessage: every documented status has a readable line") {
    using C = DeepSeekClient;
    CHECK(C::transcribeErrorMessage(400, "").find("400") != std::string::npos);
    CHECK(C::transcribeErrorMessage(408, "").find("408") != std::string::npos);
    CHECK(C::transcribeErrorMessage(413, "").find("shorter") != std::string::npos);
    CHECK(C::transcribeErrorMessage(429, "").find("later") != std::string::npos);
    CHECK(C::transcribeErrorMessage(503, "").find("busy") != std::string::npos);
    CHECK(C::transcribeErrorMessage(504, "").find("504") != std::string::npos);
    CHECK(C::transcribeErrorMessage(418, "").find("418") != std::string::npos);
    CHECK(C::transcribeErrorMessage(400, "{\"error\":{\"message\":\"bad file\"}}").find("bad file") !=
          std::string::npos);
}

TEST_CASE("voice rules: the start preconditions and the 120 s ceiling") {
    using namespace studio::voice;
    Preconditions p;
    CHECK(startRefusal(p).find("no pane") != std::string::npos);
    p.haveRuntime = true;
    CHECK(startRefusal(p).find("API key") != std::string::npos);
    p.hasKey = true;
    CHECK(startRefusal(p).empty());
    p.busy = true;
    CHECK(startRefusal(p).find("busy -- finish the current turn first") != std::string::npos);
    p.busy = false;
    p.modalOpen = true;
    CHECK(startRefusal(p).find("dialog") != std::string::npos);
    p.modalOpen = false;
    p.available = false;
    CHECK(startRefusal(p).find("not available") != std::string::npos);
    CHECK_FALSE(autoStop(119.9f));
    CHECK(autoStop(120.0f));
    CHECK(autoStop(180.0f));
}

TEST_CASE("transcribeAudio against the real endpoint (opt-in: PROJV_ASR_KEY)") {
    const char* key = std::getenv("PROJV_ASR_KEY");
    if (!key || !*key) return; // no key in the environment: the live check is skipped
    DeepSeekClient client;
    AppConfig cfg;
    cfg.apiKey = key;
    if (const char* base = std::getenv("PROJV_ASR_BASE"); base && *base) cfg.baseUrl = base;
    client.setConfig(cfg);
    std::vector<int16_t> pcm(static_cast<size_t>(studio::audio::kSampleRate), 0); // 1 s silence
    const std::string wav = studio::audio::buildWav(pcm.data(), pcm.size());
    DeepSeekClient::Transcript tr;
    std::string err;
    long status = 0;
    const bool ok = client.transcribeAudio(wav, tr, err, &status);
    MESSAGE("status=", status, " err=", err);
    CHECK(status == 200);
    CHECK(ok);
    CHECK(tr.durationMs >= 0);
}

TEST_CASE("transcribeAudio: cancel aborts an in-flight request (opt-in: PROJV_ASR_SLOW_KEY)") {
    // Needs PROJV_ASR_BASE pointing at a server that accepts the upload and never
    // answers: the flag is set after 400 ms and curl's progress callback must abort
    // the transfer long before the 180 s timeout.
    const char* key = std::getenv("PROJV_ASR_SLOW_KEY");
    if (!key || !*key) return; // not pointed at a slow server: skipped
    DeepSeekClient client;
    AppConfig cfg;
    cfg.apiKey = key;
    if (const char* base = std::getenv("PROJV_ASR_BASE"); base && *base) cfg.baseUrl = base;
    client.setConfig(cfg);
    std::vector<int16_t> pcm(static_cast<size_t>(studio::audio::kSampleRate), 0); // 1 s silence
    const std::string wav = studio::audio::buildWav(pcm.data(), pcm.size());
    std::atomic<bool> cancel{false};
    std::thread flagger([&cancel] {
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        cancel.store(true, std::memory_order_release);
    });
    DeepSeekClient::Transcript tr;
    std::string err;
    const auto t0 = std::chrono::steady_clock::now();
    const bool ok = client.transcribeAudio(wav, tr, err, nullptr, &cancel);
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    flagger.join();
    MESSAGE("elapsed_ms=", ms, " err=", err);
    CHECK_FALSE(ok);
    CHECK(ms < 4000.0); // aborted by the progress callback (about 1 Hz), not the timeout
}

TEST_CASE("classifyDrop: image by header, file, directory, duplicates, limits, pill lock") {
    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / "projv_test_drop";
    fs::remove_all(root, ec);
    fs::create_directories(root / "dir", ec);
    const fs::path png = root / "pic.dat"; // a PNG by its bytes, with a non-image name
    {
        std::ofstream f(png, std::ios::binary);
        const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        f.write(reinterpret_cast<const char*>(sig), 8);
        f << "junkjunk";
    }
    writeTemp(root / "note.txt", "hello");
    writeTemp(root / "fake.png", "not really an image"); // .png name, text bytes
    studio::DropContext ctx;
    const auto d = studio::classifyDrop(png.string(), ctx);
    CHECK(d.kind == studio::DropKind::Image);
    CHECK(d.label == "pic.dat");
    CHECK(studio::classifyDrop((root / "note.txt").string(), ctx).kind == studio::DropKind::File);
    CHECK(studio::classifyDrop((root / "fake.png").string(), ctx).kind == studio::DropKind::File);
    CHECK(studio::classifyDrop((root / "dir").string(), ctx).kind == studio::DropKind::File);
    const auto miss = studio::classifyDrop((root / "nope.txt").string(), ctx);
    CHECK(miss.kind == studio::DropKind::Skip);
    CHECK(miss.error.find("not found") != std::string::npos);
    // a duplicate is ignored silently
    ctx.targets.push_back(d.target);
    ctx.isImage.push_back(true);
    const auto dup = studio::classifyDrop(png.string(), ctx);
    CHECK(dup.kind == studio::DropKind::Skip);
    CHECK(dup.error.empty());
    // a live command pill locks attachments out
    studio::DropContext locked;
    locked.hasPill = true;
    const auto lk = studio::classifyDrop(png.string(), locked);
    CHECK(lk.kind == studio::DropKind::Skip);
    CHECK(lk.error.find("chip") != std::string::npos);
    // eight images already: the ninth is refused, a plain file still goes in
    studio::DropContext full;
    for (int i = 0; i < 8; ++i) {
        full.targets.push_back((root / ("nope" + std::to_string(i) + ".png")).string());
        full.isImage.push_back(true);
    }
    const auto ninth = studio::classifyDrop(png.string(), full);
    CHECK(ninth.kind == studio::DropKind::Skip);
    CHECK(ninth.error.find("at most 8") != std::string::npos);
    CHECK(studio::classifyDrop((root / "note.txt").string(), full).kind == studio::DropKind::File);
    // one image over 30 MiB is refused
    const fs::path big = root / "big.img";
    {
        std::ofstream f(big, std::ios::binary);
        const unsigned char sig[3] = {0xFF, 0xD8, 0xFF};
        f.write(reinterpret_cast<const char*>(sig), 3);
    }
    fs::resize_file(big, 30u * 1024u * 1024u + 1u, ec);
    const auto tooBig = studio::classifyDrop(big.string(), studio::DropContext{});
    CHECK(tooBig.kind == studio::DropKind::Skip);
    CHECK(tooBig.error.find("30 MiB") != std::string::npos);
    // two 13 MiB images exceed the 32 MiB encoded budget (4/3 of 26 MiB)
    const fs::path a13 = root / "a13.img", b13 = root / "b13.img";
    for (const fs::path& p : {a13, b13}) {
        std::ofstream f(p, std::ios::binary);
        const unsigned char sig[3] = {0xFF, 0xD8, 0xFF};
        f.write(reinterpret_cast<const char*>(sig), 3);
    }
    fs::resize_file(a13, 13u * 1024u * 1024u, ec);
    fs::resize_file(b13, 13u * 1024u * 1024u, ec);
    studio::DropContext one;
    one.targets.push_back(a13.string());
    one.isImage.push_back(true);
    const auto second = studio::classifyDrop(b13.string(), one);
    CHECK(second.kind == studio::DropKind::Skip);
    CHECK(second.error.find("32 MiB") != std::string::npos);
    fs::remove_all(root, ec);
}

TEST_CASE("voice helpers: joined prompt text and the result generation gate") {
    using namespace studio::voice;
    CHECK(joinInput("", "hello") == "hello");
    CHECK(joinInput("type this", "hello") == "type this hello");
    CHECK(joinInput("type this ", "hello") == "type this hello");
    CHECK(joinInput("line\n", "hello") == "line\nhello");
    CHECK(joinInput("abc", "") == "abc");
    CHECK(acceptsResult(State::Transcribing, 3, 3));
    CHECK_FALSE(acceptsResult(State::Transcribing, 2, 3)); // cancelled: generation moved on
    CHECK_FALSE(acceptsResult(State::Idle, 3, 3));          // already left the flow
    CHECK_FALSE(acceptsResult(State::Recording, 3, 3));
}
