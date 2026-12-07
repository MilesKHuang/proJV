// proJV tests -- classifying an API failure from the text the client keeps.
//
// The case that matters: DeepSeek returns the SAME error code for a context
// overflow and for a malformed body (both "invalid_request_error"), and its error
// table documents 400 only as "Invalid Format". So the wording is the only
// discriminator, and matching the wrong word is expensive: the old code tested
// err.find("token"), which classifies "401 invalid access token" as a full context
// and answers an expired key with three compactions.
#include "doctest.h"

#include "client/api_errors.h"

#include <string>

using namespace api_errors;

namespace {

// Copied verbatim from a real DeepSeek 400 (the wording is the legacy OpenAI one).
const char* kOverflow =
    "HTTP 400: {\"error\":{\"message\":\"This model's maximum context length is 131072 "
    "tokens. However, you requested 131079 tokens (131079 in the messages, 0 in the "
    "completion). Please reduce the length of the messages or completion.\",\"type\":"
    "\"invalid_request_error\",\"param\":null,\"code\":\"invalid_request_error\"}}";

// The other shape DeepSeek production traffic reports (quota_limit_reached).
const char* kOverflowProd =
    "HTTP 400: {\"message\":\"Input token exceed the limit (request id: abc)\",\"type\":"
    "\"api_error\",\"param\":\"\",\"code\":\"quota_limit_reached\"}";

const char* kInvalidToken =
    "HTTP 401: {\"error\":{\"message\":\"Authentication Fails: invalid access token\"}}";
const char* kBalance = "HTTP 402: {\"error\":{\"message\":\"Insufficient Balance\"}}";
const char* kRateLimit = "HTTP 429: {\"error\":{\"message\":\"Rate Limit Reached\"}}";
const char* kBadBody = "HTTP 400: {\"error\":{\"message\":\"Messages must not be empty\",\"code\":"
                       "\"invalid_request_error\"}}";
const char* kTooLarge = "HTTP 413: request body too large";

} // namespace

TEST_CASE("api_errors: the status is read from the client's own prefix") {
    CHECK(statusOf(kOverflow) == 400);
    CHECK(statusOf(kInvalidToken) == 401);
    CHECK(statusOf(kBalance) == 402);
    CHECK(statusOf(kRateLimit) == 429);
    CHECK(statusOf(kTooLarge) == 413);
    CHECK(statusOf("stream failed") == 0);
    CHECK(statusOf("HTTP 4") == 0); // a fragment is not a status
}

TEST_CASE("api_errors: an overflow is recognised by its wording, not its code") {
    CHECK(isContextOverflow(kOverflow));
    CHECK(isContextOverflow(kOverflowProd));
    // Every one of these carries the word "token" or a 4xx status.
    CHECK_FALSE(isContextOverflow(kInvalidToken));
    CHECK_FALSE(isContextOverflow(kBalance));
    CHECK_FALSE(isContextOverflow(kRateLimit));
    CHECK_FALSE(isContextOverflow(kBadBody));
}

TEST_CASE("api_errors: the overflow body states the real window") {
    CHECK(windowFrom(kOverflow) == 131072u);
    // No number, or a number too small to be a window: nothing to adopt, so the
    // caller keeps the value it has instead of shrinking itself to nonsense.
    CHECK(windowFrom(kOverflowProd) == 0u);
    CHECK(windowFrom("HTTP 400: maximum context length is 512 tokens") == 0u);
    CHECK(windowFrom(kBadBody) == 0u);
}

TEST_CASE("api_errors: only a body error is repairable, an overflow is not") {
    CHECK(isBodyTooLarge(kTooLarge));
    CHECK_FALSE(isBodyTooLarge(kOverflow));
    CHECK(isRepairableBadRequest(kBadBody));
    CHECK_FALSE(isRepairableBadRequest(kOverflow));
    CHECK_FALSE(isRepairableBadRequest(kInvalidToken)); // a 401 is not repairable here
}

TEST_CASE("api_errors: a size error is an overflow too, whatever the language") {
    // DeepSeek answers an over-long prompt with 413 and the bytes for "request
    // body too large" rather than a context message. The repair is the same (drop
    // attachments, shrink, resend), so one classifier takes both shapes instead of
    // two paths that can drift.
    CHECK(isContextOverflow("HTTP 413: {\"error\":{\"message\":\"\xe8\xaf\xb7\xe6\xb1\x82"
                            "\xe4\xbd\x93\xe8\xbf\x87\xe5\xa4\xa7\"}}"));
    CHECK(isContextOverflow("HTTP 400: Request Too Large"));
    CHECK(isContextOverflow("HTTP 413: Request Entity Too Large"));
    CHECK(isContextOverflow("HTTP 413: payload too large"));
    CHECK(isBodyTooLarge("HTTP 413: anything at all"));
}

TEST_CASE("api_errors: case and provider variants still match") {
    CHECK(isContextOverflow("HTTP 400: Context_Length_Exceeded"));
    CHECK(isContextOverflow("HTTP 400: this model's Maximum Context Length is 8 tokens"));
    CHECK(isContextOverflow("HTTP 400: input length exceeds: exceeds the context window"));
    CHECK(isContextOverflow("HTTP 400: Range of input length should be [1, 1000000]"));
}
