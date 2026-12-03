// proJV -- classify an API failure from the client's "HTTP <status>: <body>" text.
//
// Why this is a file of its own: DeepSeek documents no error code for "the
// request is over the context window". Its error table lists 400 as "Invalid
// Format" and nothing else, and the body it actually returns for an overflow is
// the legacy OpenAI wording with code "invalid_request_error" -- the same code a
// malformed body gets. So the body text is the only discriminator there is, and
// a substring guess ("token") misreads an expired key as a full context. These
// helpers are pure and unit-tested (tests/unit/test_api_errors.cpp).
#pragma once

#include <cstddef>
#include <string>

namespace api_errors {

// "HTTP 400: {...}" -> 400. 0 when the text carries no 3-digit status.
int statusOf(const std::string& err);

// A 400 whose body says the request is bigger than the model accepts.
// The real DeepSeek wording is
//   This model's maximum context length is 131072 tokens. However, you
//   requested 131079 tokens (...). Please reduce the length of the messages
//   or completion.
// Production traffic also reports it as "Input token exceed the limit" with
// code "quota_limit_reached". The other markers cover OpenAI-compatible
// proxies in front of the same models, which cost nothing to match.
bool isContextOverflow(const std::string& err);

// The window the API itself names in an overflow body, 0 when absent.
// 1048576 is what we assume; when the account's model turns out to be 131072,
// every long turn fails the same way. Adopting the number the server printed
// ends that class of bug, and it needs no config.
size_t windowFrom(const std::string& err);

// 413: the gateway's body limit, not the model's window. A different repair --
// drop the attachments, keep the text.
bool isBodyTooLarge(const std::string& err);

// 400 that is neither an overflow nor about images: our own bug (a malformed
// body, an orphaned tool pair). One repair pass can fix it; compaction cannot.
bool isRepairableBadRequest(const std::string& err);

} // namespace api_errors
