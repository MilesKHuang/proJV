// P1: asking DeepSeek for a conversation title.
//
// Three things are locked here, in the order they happen on the wire:
//   1. the request carries {"title":{"enabled":true}} only when the rule says so
//      (first request of a session, and the session has no title yet);
//   2. the title is read out of the LAST chunk's delta -- the same chunk that
//      carries finish_reason, which returns early, so a read placed after it
//      would lose the title;
//   3. a title-only chunk yields a title and no text.
#include "doctest.h"

#include "client/deepseek.h"
#include "core/agent/agent.h"

#include <json.hpp>

#include <string>
#include <vector>

namespace {

struct TitleSink {
    std::string text;
    std::string title;
    bool finished = false;
    std::string finishReason;
    int titleCalls = 0;

    StreamCallbacks callbacks() {
        StreamCallbacks cb;
        cb.onText = [this](const std::string& t) { text += t; };
        cb.onTitle = [this](const std::string& t) {
            title = t;
            ++titleCalls;
        };
        cb.onFinish = [this]() { finished = true; };
        cb.onFinishReason = [this](const std::string& r) { finishReason = r; };
        return cb;
    }
};

std::vector<Message> firstRequest() {
    std::vector<Message> m;
    m.push_back(Message::System("role"));
    m.push_back(Message::User("hello"));
    return m;
}

} // namespace

TEST_CASE("title: only the first request of a titled-less session asks for one") {
    const auto fresh = firstRequest();
    CHECK(requestWantsTitle(true, fresh));
    // The database already has a title (a session reopened tomorrow): never ask.
    CHECK_FALSE(requestWantsTitle(false, fresh));

    // Same turn, round 2: the model has answered something (even a tool call),
    // so the reply already exists and asking again would change this round's
    // sampling and add up to five seconds.
    auto answered = fresh;
    answered.push_back(Message::Assistant("working on it"));
    CHECK_FALSE(requestWantsTitle(true, answered));

    auto toolRound = fresh;
    Message call = Message::Assistant("");
    ToolCall tc;
    tc.id = "c1";
    tc.name = "read_file";
    tc.arguments = "{}";
    call.toolCalls.push_back(tc);
    toolRound.push_back(call);
    CHECK_FALSE(requestWantsTitle(true, toolRound));
}

TEST_CASE("title: the flag is the only thing the body shows") {
    DeepSeekClient client;
    ChatRequest req;
    req.messages = firstRequest();

    req.title = false;
    auto plain = nlohmann::json::parse(client.buildRequestBody(req));
    CHECK_FALSE(plain.contains("title"));

    req.title = true;
    auto titled = nlohmann::json::parse(client.buildRequestBody(req));
    REQUIRE(titled.contains("title"));
    CHECK(titled["title"]["enabled"].get<bool>());
    // Nothing else moved: the same model, stream flag and messages.
    CHECK(titled["model"] == plain["model"]);
    CHECK(titled["stream"] == plain["stream"]);
    CHECK(titled["messages"].size() == plain["messages"].size());
}

TEST_CASE("title: read from the last chunk's delta, before the finish_reason return") {
    DeepSeekClient client;
    TitleSink sink;
    auto cb = sink.callbacks();

    // The documented shape: the title rides with finish_reason and no content.
    std::string last = "data: {\"choices\":[{\"delta\":{\"title\":\"Beijing weather\"},"
                       "\"finish_reason\":\"stop\"}]}\n\n";
    client.parseSSEChunk(last, 0, cb);

    CHECK(sink.title == "Beijing weather");
    CHECK(sink.titleCalls == 1);
    CHECK(sink.text.empty()); // a title is not answer text
    CHECK(sink.finished);
    CHECK(sink.finishReason == "stop");
}

TEST_CASE("title: a chunk with no choices still delivers the title") {
    DeepSeekClient client;
    TitleSink sink;
    auto cb = sink.callbacks();

    std::string event = "data: {\"title\":\"Beijing weather\"}\n\n";
    client.parseSSEChunk(event, 0, cb);
    CHECK(sink.title == "Beijing weather");
    CHECK(sink.text.empty());
}

TEST_CASE("title: an empty title is not passed on") {
    DeepSeekClient client;
    TitleSink sink;
    auto cb = sink.callbacks();

    std::string event =
        "data: {\"choices\":[{\"delta\":{\"title\":\"\"},\"finish_reason\":\"stop\"}]}\n\n";
    client.parseSSEChunk(event, 0, cb);
    CHECK(sink.titleCalls == 0);
    CHECK(sink.finished);
}
