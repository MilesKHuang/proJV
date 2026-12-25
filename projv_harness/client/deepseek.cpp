#include <curl/curl.h>
#include "client/deepseek.h"
#include "client/curl_error.h"
#include "json.hpp"
#include "common/debug_log.h"

// -- Tool-call filter markers (moved from prompts.h) --------------------
static constexpr const char* TOOL_CALL_START_MARKERS[] = {"[TOOL_CALL]", "<tool_call", "<invoke ",
                                                          "<function_calls>", nullptr};
static constexpr const char* TOOL_CALL_END_MARKERS[] = {"[/TOOL_CALL]", "</tool_call>", "</invoke>",
                                                        "</function_calls>", nullptr};
static constexpr int TOOL_CALL_MARKER_COUNT = 4;
#include <sstream>
#include <algorithm>
#include <thread>
#include <chrono>
#include <fstream>
#include <cstring>
#include <cstdio>
#include <cstdlib>

// -- Timeouts ----------------------------------------------------------------
static constexpr int kStreamTotalTimeoutSec =
    0; // 0 = no total cap; idle timeout governs long reasoning
static constexpr int kStreamLowSpeedLimit = 1; // bytes/sec (very low -- tolerate API pauses)
static constexpr int kStreamLowSpeedTime =
    120; // 2 min below limit -> timeout (was 120s; give thinking models more time)
static constexpr int kConnectTimeoutSec = 30;
static constexpr int kSendTimeoutSec = 60; // sending large POST body

// -- SSE write-callback context -----------------------------------------------
struct StreamContext {
    DeepSeekClient* client;
    StreamCallbacks* callbacks;
    std::atomic<bool>* cancelFlag;
    std::string sseBuffer;
    size_t totalBytes = 0;
    long httpStatus = 0;
    bool finished = false;
    bool headerDone = false;
    bool anyContent = false;
    std::string errorBody; // captured on HTTP error
};

// -- libcurl write callback (receives SSE chunks) ----------------------------
static size_t streamWriteCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<StreamContext*>(userdata);
    size_t bytes = size * nmemb;

    // If we haven't checked HTTP status yet, skip data until headers are done
    if (!ctx->headerDone) {
        // Defer -> data before status check means we need to read status
        ctx->headerDone = true;
    }

    if (ctx->cancelFlag && ctx->cancelFlag->load(std::memory_order_acquire))
        return 0; // abort transfer

    if (ctx->httpStatus != 200) {
        // Capture error body instead of discarding it --
        // so Agent can distinguish context-overflow vs other 4xx causes.
        ctx->errorBody.append(ptr, bytes);
        return bytes;
    }

    ctx->sseBuffer.append(ptr, bytes);
    ctx->totalBytes += bytes;
    ctx->anyContent = true;

    // Process complete SSE events inline
    size_t offset = 0;
    while (offset < ctx->sseBuffer.size()) {
        size_t newOff = ctx->client->parseSSEChunk(ctx->sseBuffer, offset, *ctx->callbacks);
        if (newOff == SIZE_MAX) {
            ctx->finished = true;
            if (offset > 0) ctx->sseBuffer = ctx->sseBuffer.substr(offset);
            return 0;
        }
        if (newOff == offset) break;
        offset = newOff;
    }
    if (offset > 0) ctx->sseBuffer = ctx->sseBuffer.substr(offset);

    return bytes;
}

// -- libcurl header callback (capture HTTP status) ---------------------------
static size_t headerCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<StreamContext*>(userdata);
    size_t total = size * nmemb;
    std::string line(ptr, total);

    if (line.rfind("HTTP/", 0) == 0) {
        auto sp = line.find(' ');
        if (sp != std::string::npos) {
            auto sp2 = line.find(' ', sp + 1);
            std::string codeStr = line.substr(sp + 1, sp2 - sp - 1);
            ctx->httpStatus = std::strtol(codeStr.c_str(), nullptr, 10);
        }
    }
    return total;
}

// -- libcurl progress callback (frequent -> used for cancel detection) --------
static int progressCallback(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    auto* ctx = static_cast<StreamContext*>(userdata);
    if (ctx->cancelFlag && ctx->cancelFlag->load(std::memory_order_acquire))
        return 1; // non-zero -> abort transfer
    return 0;
}

// The same abort for the blocking calls that pass a bare flag (ASR): returning
// non-zero makes libcurl stop the transfer (upload or wait) within a second.
static int flagProgressCallback(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    auto* flag = static_cast<std::atomic<bool>*>(userdata);
    return (flag && flag->load(std::memory_order_acquire)) ? 1 : 0;
}

// -- Blocking (non-streaming) write callback context -------------------------
struct BlockContext {
    std::string body;
    std::atomic<bool>* cancelFlag;
};

static size_t blockWriteCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<BlockContext*>(userdata);
    if (ctx->cancelFlag && ctx->cancelFlag->load()) return 0;
    ctx->body.append(ptr, size * nmemb);
    return size * nmemb;
}

// -- libcurl init (called once) -----------------------------------------------
static bool g_curlInitialized = false;
void DeepSeekClient::initLibcurl() {
    if (!g_curlInitialized) {
        curl_global_init(CURL_GLOBAL_ALL);
        g_curlInitialized = true;
    }
}

DeepSeekClient::DeepSeekClient() {
    initLibcurl();
}

DeepSeekClient::~DeepSeekClient() {
    cancel();
}

// -- Create a curl easy handle with per-call defaults ------------------------
void* DeepSeekClient::createEasyHandle() {
    CURL* curl = curl_easy_init();
    if (!curl) return nullptr;
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, (long)kConnectTimeoutSec);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, (long)kSendTimeoutSec);
    // Certificate verification stays at the libcurl default (VERIFYPEER=1,
    // VERIFYHOST=2). Never set it back to 0, and do not add a config switch:
    // "off" means "accept anyone impersonating api.deepseek.com", which hands
    // the bearer token and the user's code to whoever answers the DNS. A proxy
    // that re-signs traffic is fixed by installing its root CA in the OS trust
    // store (Schannel on Windows already reads it), not here.
    //
    // PROJV_CA_BUNDLE: a PEM bundle the host trusts, for platforms whose store
    // libcurl cannot read -- Android: mbedTLS has no CA store and the NDK ships
    // none, so the app hands its bundle over this variable. An explicit bundle
    // is a trust list, not a switch: a certificate outside it still fails.
    if (const char* ca = std::getenv("PROJV_CA_BUNDLE"); ca && *ca)
        curl_easy_setopt(curl, CURLOPT_CAINFO, ca);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "proJV/1.0");
    return curl;
}

std::string DeepSeekClient::buildRequestBody(const ChatRequest& request) {
    nlohmann::json body;
    body["model"] = request.model;
    body["stream"] = request.stream;
    body["max_tokens"] = request.maxTokens;
    body["temperature"] = request.temperature;

    nlohmann::json msgs = nlohmann::json::array();
    for (const auto& msg : request.messages) {
        nlohmann::json m;
        to_json(m, msg); // delegates to models.cpp -> handles content=null for tool_calls, etc.
        msgs.push_back(m);
    }
    body["messages"] = msgs;

    if (!request.tools.empty()) {
        nlohmann::json tools = nlohmann::json::array();
        for (const auto& td : request.tools) {
            nlohmann::json t;
            to_json(t, td);
            tools.push_back(t);
        }
        body["tools"] = tools;
    }

    // Thinking mode is ON by default at the API. Only send the field when it
    // must be turned off (forced tool_choice, a role that asked for "off", or
    // reasoning_effort = "none", which is the documented "do not think" value).
    const bool thinkingOff = !request.thinking || request.reasoningEffort == "none";
    if (thinkingOff) {
        body["thinking"] = {{"type", "disabled"}};
    } else if (!request.reasoningEffort.empty()) {
        // Effort control, only valid while thinking is on: the docs spell out
        // that conflicting controls must not be sent together.
        body["reasoning_effort"] = request.reasoningEffort;
    }

    if (!request.toolChoice.empty()) {
        // String tokens ("auto"/"none"/"required") are sent verbatim;
        // anything else is treated as a forced function name. Note: thinking
        // models reject the forced-function form ("Thinking mode does not
        // support this tool_choice") -- see the forced tool_choice retry in the turn loop.
        if (request.toolChoice == "auto" || request.toolChoice == "none" ||
            request.toolChoice == "required") {
            body["tool_choice"] = request.toolChoice;
        } else {
            body["tool_choice"] = {{"type", "function"},
                                   {"function", {{"name", request.toolChoice}}}};
        }
    }

    // DeepSeek extension: ask for a short conversation title. For this ONE request
    // the server picks the sampling parameters itself (temperature, top_p,
    // parallel_tool_calls ...) and waits up to five seconds for the title after
    // the answer, which is why only the first request of a session sets it.
    if (request.title) body["title"] = {{"enabled", true}};

    return body.dump(2);
}

int DeepSeekClient::postWithRetry(void* curl, const std::string& url, const std::string& body,
                                  long* outHttpStatus, std::string* resetBody,
                                  std::atomic<bool>* cancel) {
    auto cancelled = [cancel]() {
        return cancel && cancel->load(std::memory_order_acquire);
    };
    int retries = 0;
    while (true) {
        if (cancelled()) return (int)CURLE_ABORTED_BY_CALLBACK;
        // The write callbacks append their body: without this, a retried request
        // (e.g. 429 with a JSON body, then 200) would hand back both bodies glued
        // together and the caller's JSON parse would fail on a successful answer.
        if (resetBody) resetBody->clear();
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)body.size());

        CURLcode res = curl_easy_perform(curl);

        if (outHttpStatus) {
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, outHttpStatus);
        }

        if (res == CURLE_OK) {
            if (*outHttpStatus == 200 || *outHttpStatus == 0) return (int)res;
            if (isRetryableHttpStatus(*outHttpStatus) && retries < retryConfig_.maxRetries &&
                !cancelled()) {
                ++retries;
                debugLogWarnf("[DeepSeek] HTTP %ld retryable, attempt %d/%d", *outHttpStatus,
                              retries, retryConfig_.maxRetries);
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(retryConfig_.delayForAttempt(retries - 1)));
                continue;
            }
            return (int)res;
        }

        // Network-level error -> retry if we haven't exceeded limit
        if (retries < retryConfig_.maxRetries && !cancelled()) {
            ++retries;
            debugLogWarnf("[DeepSeek] curl_easy_perform error %d, retry %d/%d", (int)res, retries,
                          retryConfig_.maxRetries);
            std::this_thread::sleep_for(
                std::chrono::milliseconds(retryConfig_.delayForAttempt(retries - 1)));
            continue;
        }
        return (int)res;
    }
}

// -- Cancel: set flag -> write/progress callbacks will abort ------------------
void DeepSeekClient::cancel() {
    auto tid = std::this_thread::get_id();
    debugLogf("[DeepSeek] cancel called (thread=%08X)", *(unsigned int*)&tid);
    cancelFlag.store(true, std::memory_order_release);
    streaming.store(false, std::memory_order_release);
}

// -- streamBlocking (synchronous, runs on calling thread) --------------------
bool DeepSeekClient::streamBlocking(const ChatRequest& request, StreamCallbacks callbacks) {
    debugLog("[DeepSeek] streamBlocking (synchronous)");
    cancelFlag.store(false, std::memory_order_release);
    streaming.store(true, std::memory_order_release);
    inToolCall_ = false;
    dsmlDetected_ = false;

    StreamContext ctx;
    ctx.client = this;
    ctx.callbacks = &callbacks;
    ctx.cancelFlag = &cancelFlag;

    int transparentRetries = 0;
    static constexpr int MAX_RETRIES = 3;

    bool success = false;
    while (true) {
        CURL* curl = (CURL*)createEasyHandle();
        if (!curl) {
            if (ctx.anyContent) {
                if (callbacks.onFinish) callbacks.onFinish();
                success = true;
                break;
            }
            if (transparentRetries < MAX_RETRIES && !cancelFlag.load(std::memory_order_acquire)) {
                ++transparentRetries;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
            if (callbacks.onError) callbacks.onError("Failed to init curl");
            break;
        }
        struct CurlGuard {
            CURL* h;
            ~CurlGuard() {
                if (h) curl_easy_cleanup(h);
            }
        };
        CurlGuard guard{curl};

        std::string body = buildRequestBody(request);
        std::string url = config.baseUrl;
        if (!url.empty() && url.back() != '/') url += '/';
        url += "v1/chat/completions";

        std::string auth = "Authorization: Bearer " + config.apiKey;
        curl_slist* headers = nullptr;
        headers = curl_slist_append(headers, "Content-Type: application/json");
        headers = curl_slist_append(headers, "Accept: text/event-stream");
        headers = curl_slist_append(headers, auth.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

        ctx.sseBuffer.clear();
        ctx.totalBytes = 0;
        ctx.httpStatus = 0;
        ctx.finished = false;
        ctx.headerDone = false;

        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)body.size());
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, (long)kStreamTotalTimeoutSec);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, (long)kStreamLowSpeedLimit);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, (long)kStreamLowSpeedTime);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, streamWriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, headerCallback);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &ctx);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progressCallback);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);

        CURLcode res = curl_easy_perform(curl);
        curl_slist_free_all(headers);

        long httpStatus = ctx.httpStatus;
        if (res != CURLE_OK && !ctx.finished) {
            if (ctx.anyContent) {
                if (callbacks.onFinish) callbacks.onFinish();
                success = true;
                break;
            }
            const char* es = curl_easy_strerror(res);
            if (transparentRetries < MAX_RETRIES && !cancelFlag.load(std::memory_order_acquire)) {
                ++transparentRetries;
                std::this_thread::sleep_for(std::chrono::milliseconds(
                    retryConfig_.delayForAttempt(transparentRetries - 1)));
                continue;
            }
            debugLogf("[DeepSeek] stream curl error %d: %s", (int)res, es);
            if (callbacks.onError) callbacks.onError(curl_error::describe((int)res, es));
            break;
        }
        if (httpStatus != 200) {
            if (isRetryableHttpStatus(httpStatus) && !ctx.anyContent &&
                transparentRetries < MAX_RETRIES && !cancelFlag.load(std::memory_order_acquire)) {
                ++transparentRetries;
                int d = (httpStatus == 429) ? 2000
                                            : retryConfig_.delayForAttempt(transparentRetries - 1);
                std::this_thread::sleep_for(std::chrono::milliseconds(d));
                continue;
            }
            std::string errMsg = "HTTP " + std::to_string(httpStatus);
            if (!ctx.errorBody.empty()) errMsg += ": " + ctx.errorBody;
            if (callbacks.onError) callbacks.onError(errMsg);
            break;
        }
        if (!ctx.sseBuffer.empty()) parseSSEChunk(ctx.sseBuffer, 0, callbacks);
        if (ctx.anyContent && !ctx.finished && callbacks.onFinish) callbacks.onFinish();
        success = true;
        break;
    }
    streaming.store(false, std::memory_order_release);
    return success;
}

bool DeepSeekClient::isRetryableHttpStatus(unsigned long statusCode) {
    // DeepSeek docs: retry 408 / 429 / 5xx. 408 = "reading the request body
    // timed out" -- safe to retry for chat and for Search/Fetch alike.
    if (statusCode == 408) return true;
    if (statusCode == 429) return true;
    if (statusCode >= 500 && statusCode < 600) return true;
    return false;
}

// -- sendMessage (non-streaming) ----------------------------------------------
ChatResponse DeepSeekClient::sendMessage(const ChatRequest& request, std::string* errorOut) {
    ChatResponse resp;
    CURL* curl = (CURL*)createEasyHandle();
    if (!curl) {
        if (errorOut) *errorOut = "Failed to init curl";
        return resp;
    }
    struct CurlGuard {
        CURL* h;
        ~CurlGuard() {
            if (h) curl_easy_cleanup(h);
        }
    };
    CurlGuard guard{curl};

    // A previous cancel() leaves cancelFlag set. streamBlocking() resets it
    // before every streaming request; sendMessage() must do the same,
    // otherwise the block write callback aborts the response immediately and
    // curl reports CURLE_WRITE_ERROR (23) after the server has already
    // processed the whole prompt.
    cancelFlag.store(false, std::memory_order_release);

    BlockContext blockCtx;
    blockCtx.cancelFlag = &cancelFlag;

    std::string body = buildRequestBody(request);
    std::string url = config.baseUrl;
    if (url.back() != '/') url += '/';
    url += "v1/chat/completions";

    std::string auth = "Authorization: Bearer " + config.apiKey;
    curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, auth.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, blockWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &blockCtx);

    long httpStatus = 0;
    int rc = postWithRetry(curl, url, body, &httpStatus, &blockCtx.body, &cancelFlag);
    curl_slist_free_all(headers);

    if (rc != CURLE_OK) {
        if (errorOut) *errorOut = curl_error::describe(rc, curl_easy_strerror((CURLcode)rc));
        return resp;
    }
    if (httpStatus != 200) {
        if (errorOut) *errorOut = "HTTP " + std::to_string(httpStatus) + ": " + blockCtx.body;
        return resp;
    }

    // Parse JSON response
    try {
        auto j = nlohmann::json::parse(blockCtx.body);
        if (j.contains("choices") && j["choices"].is_array() && !j["choices"].empty()) {
            const auto& choice = j["choices"][0];
            Message msg;
            msg.role = "assistant";
            msg.content = choice["message"].value("content", "");
            resp.messages.push_back(msg);
        }
        if (j.contains("usage")) {
            auto& u = j["usage"];
            resp.promptTokens = u.value("prompt_tokens", 0);
            resp.completionTokens = u.value("completion_tokens", 0);
        }
    } catch (...) {
    }
    return resp;
}

std::vector<ModelInfo> DeepSeekClient::fetchModels(std::string* errorOut) {
    std::vector<ModelInfo> models;
    debugLog("[DeepSeek] fetchModels called");

    CURL* curl = (CURL*)createEasyHandle();
    if (!curl) {
        if (errorOut) *errorOut = "curl init failed";
        return models;
    }
    struct CurlGuard {
        CURL* h;
        ~CurlGuard() {
            if (h) curl_easy_cleanup(h);
        }
    };
    CurlGuard guard{curl};

    BlockContext blockCtx;
    blockCtx.cancelFlag = nullptr;

    std::string url = config.baseUrl;
    if (url.back() != '/') url += '/';
    url += "v1/models";

    std::string auth = "Authorization: Bearer " + config.apiKey;
    curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, auth.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, blockWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &blockCtx);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);

    CURLcode res = curl_easy_perform(curl);
    curl_slist_free_all(headers);
    if (res != CURLE_OK) {
        if (errorOut) *errorOut = curl_error::describe((int)res, curl_easy_strerror(res));
        return models;
    }

    try {
        auto j = nlohmann::json::parse(blockCtx.body);
        if (j.contains("data") && j["data"].is_array()) {
            for (const auto& m : j["data"]) {
                ModelInfo mi;
                mi.id = m.value("id", "");
                mi.label = m.value("id", "");
                models.push_back(mi);
            }
        }
    } catch (...) {
        if (errorOut) *errorOut = "JSON parse error in models response";
    }
    debugLogf("[DeepSeek] fetchModels: got %zu models", models.size());
    return models;
}

// ============================================================================
//  Official Search / Fetch tools (POST /v1/tools/search, /v1/tools/fetch)
// ============================================================================

// Output caps. One search call used to be able to return 25 KB of text (about 7K
// tokens): four of them exceed any mobile context window and leave compaction
// nothing it may drop. The totals are what the budget is sized around.
static constexpr size_t kSearchItemChars = 1200;        // one result entry
static constexpr size_t kSearchTotalChars = 6000;       // one web_search call
static constexpr size_t kSearchContentTrunc = 2000;     // need_content=true per item
static constexpr size_t kFetchContentTrunc = 4000;      // page markdown

// Cut to at most maxBytes without splitting a UTF-8 sequence.
static std::string utf8Head(const std::string& s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s;
    size_t n = maxBytes;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n);
}

// Trim ASCII whitespace.
static std::string trimWs(const std::string& s) {
    auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// Read a string field; null / wrong type / missing -> empty.
static std::string strField(const nlohmann::json& j, const char* key) {
    if (!j.contains(key)) return "";
    const auto& v = j[key];
    if (v.is_string()) return v.get<std::string>();
    return "";
}

std::string DeepSeekClient::formatApiError(long httpStatus, const std::string& body) {
    std::string detail;
    try {
        auto j = nlohmann::json::parse(body);
        if (j.contains("error")) {
            const auto& e = j["error"];
            if (e.is_object())
                detail = strField(e, "message");
            else if (e.is_string())
                detail = e.get<std::string>();
        }
        if (detail.empty()) detail = strField(j, "message");
    } catch (...) {
    }
    if (detail.empty()) {
        detail = trimWs(body);
        if (detail.size() > 300) detail = detail.substr(0, 300) + "...";
    }

    std::string hint;
    switch (httpStatus) {
    case 400:
        hint = " (invalid request)";
        break;
    case 401:
        hint = " (missing or invalid API key)";
        break;
    case 402:
        hint = " (insufficient balance -- top up before retrying)";
        break;
    case 403:
        hint = " (rejected by the provider's security policy)";
        break;
    case 404:
        hint = " (no usable page content could be retrieved)";
        break;
    case 408:
        hint = " (request body read timed out)";
        break;
    case 413:
        hint = " (request body too large)";
        break;
    case 429:
        hint = " (rate limit exceeded)";
        break;
    default:
        if (httpStatus >= 500) hint = " (provider error)";
        break;
    }

    std::string out = "Error: HTTP " + std::to_string(httpStatus) + hint;
    if (!detail.empty()) out += ": " + detail;
    return out;
}

std::string DeepSeekClient::formatSearchResults(const std::string& jsonBody, bool needContent) {
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(jsonBody);
    } catch (...) {
        return "Error: malformed JSON from the search API";
    }
    if (!j.contains("results") || !j["results"].is_array())
        return "Error: malformed search response (no results array)";
    const auto& results = j["results"];
    if (results.empty()) return ""; // caller turns this into "No results found"

    std::string out;
    int idx = 0;
    for (const auto& r : results) {
        if (!r.is_object()) continue;
        if (out.size() >= kSearchTotalChars) {
            out += "... (more results omitted)\n";
            break;
        }
        ++idx;
        std::string entry;
        double score = 0.0;
        if (r.contains("rerank_score") && r["rerank_score"].is_number())
            score = r["rerank_score"].get<double>();
        int authority = -1;
        if (r.contains("authority") && r["authority"].is_number_integer())
            authority = r["authority"].get<int>();

        char head[128];
        snprintf(head, sizeof(head), "%d. [score=%.1f][authority=%d] ", idx, score, authority);
        entry += head;
        entry += strField(r, "title");
        entry += "\n   ";
        entry += strField(r, "url");
        entry += "\n";

        std::string date = strField(r, "date");
        if (date.empty()) date = strField(r, "publish_time"); // older field name
        if (!date.empty()) {
            entry += "   date: ";
            entry += date;
            entry += "\n";
        }
        std::string site = strField(r, "site_name");
        if (!site.empty()) {
            entry += "   site: ";
            entry += site;
            entry += "\n";
        }

        std::string summary = strField(r, "summary");
        if (!summary.empty()) {
            entry += "   ";
            entry += summary;
            entry += "\n";
        } else {
            std::string snippet = strField(r, "snippet");
            if (!snippet.empty()) {
                entry += "   ";
                entry += snippet;
                entry += "\n";
            }
        }

        if (needContent) {
            std::string content = strField(r, "content");
            if (content.size() > kSearchContentTrunc) {
                content = utf8Head(content, kSearchContentTrunc);
                content += "\n... (content truncated)";
            }
            if (!content.empty()) {
                entry += "   --- content ---\n";
                entry += content;
                entry += "\n";
            }
        }
        entry += "\n";
        if (entry.size() > kSearchItemChars) entry = utf8Head(entry, kSearchItemChars) + " ...\n";
        out += entry;
    }
    return out;
}

std::string DeepSeekClient::formatFetchPage(const std::string& jsonBody) {
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(jsonBody);
    } catch (...) {
        return "Error: malformed JSON from the fetch API";
    }
    std::string content = strField(j, "content");
    if (content.empty()) return "Error: fetched page has no extractable content";
    if (content.size() > kFetchContentTrunc) {
        content = utf8Head(content, kFetchContentTrunc);
        content += "\n... (page truncated)";
    }
    std::string title = strField(j, "title");
    if (title.empty()) return content;
    return "# " + title + "\n\n" + content;
}

int DeepSeekClient::postJson(const std::string& path, const std::string& body, std::string& outBody,
                             long* outHttpStatus) {
    CURL* curl = (CURL*)createEasyHandle();
    if (!curl) return (int)CURLE_FAILED_INIT;
    struct CurlGuard {
        CURL* h;
        ~CurlGuard() {
            if (h) curl_easy_cleanup(h);
        }
    };
    CurlGuard guard{curl};

    cancelFlag.store(false, std::memory_order_release);

    BlockContext blockCtx;
    blockCtx.cancelFlag = &cancelFlag;

    std::string url = config.baseUrl;
    if (!url.empty() && url.back() != '/') url += '/';
    if (!path.empty() && path.front() == '/')
        url += path.substr(1);
    else
        url += path;

    std::string auth = "Authorization: Bearer " + config.apiKey;
    curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "Accept: application/json");
    headers = curl_slist_append(headers, auth.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, blockWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &blockCtx);

    long status = 0;
    int rc = postWithRetry(curl, url, body, &status, &blockCtx.body, &cancelFlag);
    curl_slist_free_all(headers);

    outBody = std::move(blockCtx.body);
    if (outHttpStatus) *outHttpStatus = status;
    return rc;
}

std::string DeepSeekClient::transcribeErrorMessage(long status, const std::string& body) {
    std::string detail;
    const nlohmann::json j = nlohmann::json::parse(body, nullptr, false);
    if (!j.is_discarded() && j.is_object()) {
        if (j.contains("error") && j["error"].is_object())
            detail = j["error"].value("message", std::string());
        else if (j.contains("message") && j["message"].is_string())
            detail = j["message"].get<std::string>();
    }
    auto with = [&detail](const std::string& what) {
        return detail.empty() ? what : what + ": " + detail;
    };
    switch (status) {
    case 400:
        return with("the audio was rejected (400)");
    case 408:
        return with("upload timed out (408)");
    case 413:
        return with("the recording is too large (413) -- try a shorter one");
    case 429:
        return with("too many speech requests (429) -- try again later");
    case 503:
        return with("the speech service is busy (503)");
    case 504:
        return with("recognition timed out (504)");
    default:
        return detail.empty() ? ("HTTP " + std::to_string(status)) : detail;
    }
}

bool DeepSeekClient::transcribeAudio(const std::string& wavBytes, Transcript& out,
                                     std::string& error, long* httpStatus,
                                     std::atomic<bool>* cancel) {
    out = Transcript{};
    error.clear();
    CURL* curl = (CURL*)createEasyHandle();
    if (!curl) {
        error = "curl init failed";
        return false;
    }
    struct CurlGuard {
        CURL* h;
        ~CurlGuard() {
            if (h) curl_easy_cleanup(h);
        }
    };
    CurlGuard guard{curl};
    if (!cancel) {
        cancelFlag.store(false, std::memory_order_release);
        cancel = &cancelFlag;
    }

    // The multipart body is built in memory: boundary + one "file" field.
    const std::string boundary = "----projv-asr-boundary-7d3a9c1f";
    std::string body;
    body.reserve(wavBytes.size() + 256);
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"file\"; filename=\"speech.wav\"\r\n";
    body += "Content-Type: audio/wav\r\n\r\n";
    body += wavBytes;
    body += "\r\n--" + boundary + "--\r\n";

    BlockContext blockCtx;
    blockCtx.cancelFlag = cancel;

    std::string url = config.baseUrl;
    if (!url.empty() && url.back() != '/') url += '/';
    url += "v1/tools/asr";

    std::string auth = "Authorization: Bearer " + config.apiKey;
    curl_slist* headers = nullptr;
    headers = curl_slist_append(
        headers, ("Content-Type: multipart/form-data; boundary=" + boundary).c_str());
    headers = curl_slist_append(headers, "Accept: application/json");
    headers = curl_slist_append(headers, auth.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, blockWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &blockCtx);
    // Upload + recognition can take longer than the default 60 s send timeout.
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 180L);
    // `cancel` aborts the transfer itself (upload or wait), not just the retries.
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, flagProgressCallback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, cancel);

    long status = 0;
    const int rc = postWithRetry(curl, url, body, &status, &blockCtx.body, cancel);
    curl_slist_free_all(headers);
    if (httpStatus) *httpStatus = status;
    if (rc != CURLE_OK) {
        error = curl_error::describe(rc, curl_easy_strerror((CURLcode)rc));
        return false;
    }
    if (status != 200) {
        error = transcribeErrorMessage(status, blockCtx.body);
        return false;
    }
    const nlohmann::json j = nlohmann::json::parse(blockCtx.body, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        error = "cannot read the speech response";
        return false;
    }
    out.text = j.value("text", std::string());
    out.durationMs = j.value("duration_ms", 0);
    return true;
}

std::string DeepSeekClient::searchWeb(const std::string& query, int count, bool needContent,
                                      std::string* errorOut) {
    if (trimWs(query).empty()) {
        const std::string err = "Error: Missing 'query' argument";
        if (errorOut) *errorOut = err;
        return err;
    }
    if (count < 1) count = 1;
    if (count > 50) count = 50;

    nlohmann::json body;
    body["query"] = query;
    body["count"] = count;
    body["need_content"] = needContent;

    std::string respBody;
    long status = 0;
    int rc = postJson("v1/tools/search", body.dump(), respBody, &status);
    if (rc != CURLE_OK) {
        const std::string err =
            "Error: " + curl_error::describe(rc, curl_easy_strerror((CURLcode)rc));
        if (errorOut) *errorOut = err;
        return err;
    }
    if (status != 200) {
        const std::string err = formatApiError(status, respBody);
        if (errorOut) *errorOut = err;
        return err;
    }

    std::string formatted = formatSearchResults(respBody, needContent);
    if (formatted.empty()) {
        return "Error: No results found for \"" + query + "\"";
    }
    debugLogf("[DeepSeek] searchWeb: %zu bytes, %d results requested", formatted.size(), count);
    return formatted;
}

std::string DeepSeekClient::fetchWeb(const std::string& url, std::string* errorOut) {
    std::string u = trimWs(url);
    if (u.empty()) {
        const std::string err = "Error: Missing 'url' argument";
        if (errorOut) *errorOut = err;
        return err;
    }
    if (u.rfind("http://", 0) != 0 && u.rfind("https://", 0) != 0) {
        const std::string err = "Error: URL must start with http:// or https://";
        if (errorOut) *errorOut = err;
        return err;
    }

    nlohmann::json body;
    body["url"] = u;

    std::string respBody;
    long status = 0;
    int rc = postJson("v1/tools/fetch", body.dump(), respBody, &status);
    if (rc != CURLE_OK) {
        const std::string err =
            "Error: " + curl_error::describe(rc, curl_easy_strerror((CURLcode)rc));
        if (errorOut) *errorOut = err;
        return err;
    }
    if (status != 200) {
        const std::string err = formatApiError(status, respBody);
        if (errorOut) *errorOut = err;
        return err;
    }

    std::string formatted = formatFetchPage(respBody);
    debugLogf("[DeepSeek] fetchWeb: %zu bytes", formatted.size());
    return formatted;
}

// ======================================================================
//  Functions below are ported from the original WinHTTP implementation.
//  They are HTTP-layer-agnostic and work identically with libcurl.
// ======================================================================

// -- Tool-call filter: find earliest marker -------------------------------
static std::pair<size_t, size_t> findFirstMarker(const std::string& text,
                                                 const char* const* markers, int count) {
    size_t bestIdx = std::string::npos;
    size_t bestLen = 0;
    for (int i = 0; i < count; ++i) {
        size_t pos = text.find(markers[i]);
        if (pos != std::string::npos && (bestIdx == std::string::npos || pos < bestIdx)) {
            bestIdx = pos;
            bestLen = std::strlen(markers[i]);
        }
    }
    return {bestIdx, bestLen};
}

// -- Tool-call filter: strip wrapper markers -------------------------------
static std::string filterToolCallDelta(const std::string& delta, bool& inToolCall) {
    if (delta.empty()) return {};
    std::string output;
    size_t pos = 0;
    while (pos < delta.size()) {
        std::string tail(delta.c_str() + pos, delta.size() - pos);
        if (inToolCall) {
            auto [idx, len] = findFirstMarker(tail, TOOL_CALL_END_MARKERS, TOOL_CALL_MARKER_COUNT);
            if (idx == std::string::npos) break;
            pos += idx + len;
            inToolCall = false;
        } else {
            auto [idx, len] =
                findFirstMarker(tail, TOOL_CALL_START_MARKERS, TOOL_CALL_MARKER_COUNT);
            if (idx == std::string::npos) {
                output.append(tail);
                break;
            }
            output.append(tail, 0, idx);
            pos += idx + len;
            inToolCall = true;
        }
    }
    return output;
}

void DeepSeekClient::setConfig(const AppConfig& cfg) {
    std::lock_guard<std::mutex> lock(mutex);
    config = cfg;
}

// -- buildRequestBody (fallback for malformed JSON) -------------------------
// Already defined above; this comment documents the split point.

// -- SSE Parser (unchanged) ------------------------------------------------

size_t DeepSeekClient::parseSSEChunk(const std::string& buffer, size_t startOffset,
                                     StreamCallbacks& callbacks) {
    auto eventEnd = buffer.find("\n\n", startOffset);
    if (eventEnd == std::string::npos) return startOffset;

    std::string event = buffer.substr(startOffset, eventEnd - startOffset);
    size_t consumed = eventEnd + 2;

    std::string data;
    size_t pos = 0;
    while (pos < event.size()) {
        auto nl = event.find('\n', pos);
        if (nl == std::string::npos) nl = event.size();
        std::string line = event.substr(pos, nl - pos);

        if (line.substr(0, 6) == "event:") {
        } else if (line.substr(0, 6) == "data: ") {
            data += line.substr(6);
        } else if (line.substr(0, 5) == "data:") {
            std::string payload = line.substr(5);
            if (payload.find("[DONE]") != std::string::npos) {
                debugLog("[DeepSeek] SSE: received [DONE] -- stream ended");
                return SIZE_MAX;
            }
            data += payload;
        }
        pos = nl + 1;
    }

    if (data.empty()) return consumed;

    if (data.find("[DONE]") != std::string::npos) {
        debugLog("[DeepSeek] SSE: [DONE] in accumulated data -- stream ended");
        return SIZE_MAX;
    }

    try {
        auto j = nlohmann::json::parse(data);

        // The conversation title (DeepSeek extension) rides in the LAST chunk's
        // delta, on the same chunk that carries finish_reason -- so it has to be
        // read before the finish_reason branch below returns. The top-level form is
        // accepted too: a title-only chunk may carry no choices at all, and the
        // early return right after this would drop it.
        if (j.contains("title") && j["title"].is_string()) {
            const std::string title = j["title"].get<std::string>();
            if (!title.empty() && callbacks.onTitle) callbacks.onTitle(title);
        }

        if (!j.contains("choices") || !j["choices"].is_array() || j["choices"].empty())
            return consumed;

        const auto& choice = j["choices"][0];

        if (!choice.contains("delta") || !choice["delta"].is_object()) {
            if (choice.contains("finish_reason") && !choice["finish_reason"].is_null()) {
                std::string finishReason = choice["finish_reason"].is_string()
                                               ? choice["finish_reason"].get<std::string>()
                                               : "";
                debugLogf("[DeepSeek] SSE: finish_reason=%s (no delta)", finishReason.c_str());
                if (callbacks.onFinishReason) callbacks.onFinishReason(finishReason);
                if (callbacks.onFinish) callbacks.onFinish();
            }
            return consumed;
        }

        const auto& delta = choice["delta"];

        // Same read on the documented path: the last chunk's delta.title. Placed
        // BEFORE the finish_reason branch (which returns) and outside the content
        // check (a title chunk usually carries no content).
        if (delta.contains("title") && delta["title"].is_string()) {
            const std::string title = delta["title"].get<std::string>();
            if (!title.empty() && callbacks.onTitle) callbacks.onTitle(title);
        }

        if (delta.contains("content") && delta["content"].is_string()) {
            std::string content = delta["content"].get<std::string>();
            if (!content.empty() && callbacks.onText) {
                // -- DSML filtering (copied from CodeWhale) ----------
                if (!dsmlDetected_) {
                    static const char* dsmlMarkers[] = {
                        "<|DSML|>",
                        "<|tool_calls_begin|>",
                        "\xEF\xBD\x9C"
                        "DSML"
                        "\xEF\xBD\x9C"
                        ">",
                        "\xEF\xBD\x9C"
                        "tool"
                        "\xE2\x96\x81"
                        "calls"
                        "\xE2\x96\x81"
                        "begin"
                        "\xEF\xBD\x9C"
                        ">",
                        "\xEF\xBD\x9C"
                        "tool"
                        "\xEF\xBD\x9C"
                        "calls"
                        "\xEF\xBD\x9C"
                        ">",
                        "</"
                        "\xEF\xBD\x9C"
                        "tool"
                        "\xE2\x96\x81"
                        "calls"
                        "\xEF\xBD\x9C"
                        ">",
                        "</"
                        "\xEF\xBD\x9C"
                        "tool"
                        "\xEF\xBD\x9C"
                        "calls"
                        "\xEF\xBD\x9C"
                        ">",
                        "</tool_calls>",
                        "</"
                        "\xEF\xBD\x9C"
                        "DSML"
                        "\xEF\xBD\x9C"
                        ">",
                        "<"
                        "\xEF\xBD\x9C"
                        "DSML"
                        "\xEF\xBD\x9C"
                        ">",
                    };
                    size_t early = std::string::npos;
                    for (const char* m : dsmlMarkers) {
                        size_t p = content.find(m);
                        if (p != std::string::npos && (early == std::string::npos || p < early))
                            early = p;
                    }
                    if (early == std::string::npos && !content.empty()) {
                        unsigned char c = (unsigned char)content[0];
                        if (c == '<' && content.size() > 1) {
                            unsigned char c2 = (unsigned char)content[1];
                            if (c2 == '|' || c2 == 0xEF || c2 == 0xE2) early = 0;
                        }
                    }
                    if (early != std::string::npos) {
                        content = content.substr(0, early);
                        while (!content.empty() &&
                               (content.back() == ' ' || content.back() == '\t' ||
                                content.back() == '\r' || content.back() == '\n'))
                            content.pop_back();
                        dsmlDetected_ = true;
                        debugLog("[DeepSeek] DSML marker detected, suppressing further content");
                    }
                } else {
                    content.clear();
                }
                if (!content.empty()) {
                    std::string visible = filterToolCallDelta(content, inToolCall_);
                    if (visible != content) debugLogf("[DeepSeek] Tool-call wrapper stripped");
                    if (!visible.empty()) callbacks.onText(visible);
                }
            }
        }

        if (delta.contains("reasoning_content") && delta["reasoning_content"].is_string()) {
            std::string reasoning = delta["reasoning_content"].get<std::string>();
            if (!reasoning.empty() && callbacks.onThinking) {
                callbacks.onThinking(reasoning);
            }
        }

        if (delta.contains("tool_calls") && delta["tool_calls"].is_array() &&
            callbacks.onToolCall) {
            for (const auto& tcItem : delta["tool_calls"]) {
                ToolCall tc;
                if (tcItem.contains("index") && tcItem["index"].is_number_integer())
                    tc.index = tcItem["index"].get<int>();
                if (tcItem.contains("id") && tcItem["id"].is_string())
                    tc.id = tcItem["id"].get<std::string>();
                if (tcItem.contains("function") && tcItem["function"].is_object()) {
                    const auto& fn = tcItem["function"];
                    if (fn.contains("name") && fn["name"].is_string())
                        tc.name = fn["name"].get<std::string>();
                    if (fn.contains("arguments") && fn["arguments"].is_string())
                        tc.arguments = fn["arguments"].get<std::string>();
                }
                callbacks.onToolCall(tc);
            }
        }

        if (j.contains("usage") && j["usage"].is_object() && callbacks.onUsage) {
            int prompt = 0, completion = 0;
            const auto& usage = j["usage"];
            if (usage.contains("prompt_tokens") && usage["prompt_tokens"].is_number_integer())
                prompt = usage["prompt_tokens"].get<int>();
            if (usage.contains("completion_tokens") &&
                usage["completion_tokens"].is_number_integer())
                completion = usage["completion_tokens"].get<int>();
            if (prompt > 0 || completion > 0) {
                callbacks.onUsage(prompt, completion);
            }
        }

        if (choice.contains("finish_reason") && !choice["finish_reason"].is_null()) {
            std::string finishReason = choice["finish_reason"].is_string()
                                           ? choice["finish_reason"].get<std::string>()
                                           : "";
            debugLogf("[DeepSeek] SSE: finish_reason=%s", finishReason.c_str());
            if (callbacks.onFinishReason) callbacks.onFinishReason(finishReason);
            if (callbacks.onFinish) callbacks.onFinish();
            return consumed;
        }
    } catch (const nlohmann::json::parse_error& e) {
        debugLogWarnf("[DeepSeek] SSE: JSON parse error: %s", e.what());
    } catch (const std::exception& e) {
        debugLogf("[DeepSeek] SSE: unexpected exception: %s", e.what());
    }

    return consumed;
}
