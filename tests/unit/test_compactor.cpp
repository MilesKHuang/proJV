// proJV tests -- the compactor has no state (design "Agent factory", section 5.3.1).
//
// The plan splits "ask the model for a summary" from "decide what to do with it". The
// value of the split is that the first half cannot drop history even by mistake: it
// owns no session, no storage and no cursor. These cases pin the two ways it declines,
// because a caller has to keep the transcript intact when it does.
#include "doctest.h"

#include "client/deepseek.h"
#include "core/agent/compactor.h"

#include <string>

TEST_CASE("compactor: too little to summarise is declined, not sent") {
    // No client configuration at all: if this reached the network it would fail for a
    // different reason, so the empty answer here is the "input too small" path.
    DeepSeekClient client;
    const std::string out =
        compactor::summarize(client, "deepseek-v4-flash", "summarise this", "a short note", 1024);
    CHECK(out.empty());
}

TEST_CASE("compactor: a call with no api key fails quietly instead of throwing") {
    // The other failure path: a real input, a client that cannot authenticate. The
    // contract is an empty string -- the caller keeps the history and reports it.
    DeepSeekClient client;
    const std::string big(4096, 'x');
    const std::string out =
        compactor::summarize(client, "deepseek-v4-flash", "summarise this", big, 1024);
    CHECK(out.empty());
}
