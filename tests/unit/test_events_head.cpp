// events::toolArgsHead: the argument head shown in a tool_call event.
//
// The bug this pins down: the head was cut at a byte count, which lands inside a
// multi-byte UTF-8 character when the arguments hold CJK text. The event then
// carried invalid UTF-8, and a strict serializer (nlohmann::json::dump, which is
// what the Android bridge uses) threw type_error.316 and aborted the process
// mid-reply.
#include "doctest.h"

#include "core/runtime/events.h"

#include <string>

namespace {

bool validUtf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t n = 0;
        if (c < 0x80)
            n = 1;
        else if ((c & 0xE0) == 0xC0)
            n = 2;
        else if ((c & 0xF0) == 0xE0)
            n = 3;
        else if ((c & 0xF8) == 0xF0)
            n = 4;
        else
            return false;
        if (i + n > s.size()) return false;
        for (size_t k = 1; k < n; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        i += n;
    }
    return true;
}

} // namespace

TEST_CASE("toolArgsHead: a short string is returned untouched") {
    CHECK(events::toolArgsHead("{\"q\":\"hi\"}", 400) == "{\"q\":\"hi\"}");
}

TEST_CASE("toolArgsHead: cutting a CJK argument never splits a character") {
    std::string args = "{\"q\":\"";
    for (int i = 0; i < 200; ++i)
        args += "\xE4\xB8\xAD"; // U+4E2D x200, 3 bytes each
    for (size_t head = 400; head <= 406; ++head) {
        const std::string h = events::toolArgsHead(args, head);
        const size_t cut = h.find(" ...");
        REQUIRE(cut != std::string::npos);
        CHECK(cut <= head);
        CHECK(head - cut <= 3); // backed off at most one character
        CHECK(validUtf8(h.substr(0, cut)));
        CHECK(h.find("chars)") != std::string::npos);
    }
}

TEST_CASE("toolArgsHead: the head stays serialisable after a cut") {
    std::string args = "{\"q\":\"";
    for (int i = 0; i < 200; ++i)
        args += "\xE4\xB8\xAD";
    events::Event e(events::Kind::ToolCall, 1);
    e.name = "web_search";
    e.text = events::toolArgsHead(args, 401);
    // toLine validates UTF-8 while dumping: before the fix this threw.
    CHECK_NOTHROW(events::toLine(e, false));
}
