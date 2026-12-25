#pragma once
#include "client/models.h"
#include <string>
#include <thread>
#include <atomic>
#include <functional>
#include <mutex>
#include <condition_variable>

// -- Retry configuration for HTTP requests ------------------------------------
struct RetryConfig {
    int maxRetries = 3;
    int initialDelayMs = 1000;
    int backoffMultiplier = 2;
    int maxDelayMs = 30000;

    int delayForAttempt(int attempt) const {
        int delay = initialDelayMs;
        for (int i = 0; i < attempt; ++i)
            delay *= backoffMultiplier;
        return std::min(delay, maxDelayMs);
    }
};

class DeepSeekClient {
  public:
    DeepSeekClient();
    ~DeepSeekClient();

    void setConfig(const AppConfig& cfg);

    bool streamBlocking(const ChatRequest& request, StreamCallbacks callbacks);
    void cancel();

    // Serialize one chat request to the JSON body we POST. Public so tests can
    // assert exactly which fields go on the wire (thinking, tool_choice, ...).
    std::string buildRequestBody(const ChatRequest& request);

    ChatResponse sendMessage(const ChatRequest& request, std::string* errorOut = nullptr);
    std::vector<ModelInfo> fetchModels(std::string* errorOut = nullptr);

    // -- Official Search / Fetch tools ------------------------------------
    // POST {baseUrl}/v1/tools/search  {query, count, need_content}
    // POST {baseUrl}/v1/tools/fetch   {url}
    // Both use the same Bearer key as chat. Billed per successful request.
    // Return a model-readable text block, or a string starting with "Error:".
    std::string searchWeb(const std::string& query, int count, bool needContent,
                          std::string* errorOut = nullptr);
    std::string fetchWeb(const std::string& url, std::string* errorOut = nullptr);

    // Pure response formatters (no network) -- exposed for unit tests.
    // Search: one block per results[] item. Empty string == no results.
    static std::string formatSearchResults(const std::string& jsonBody, bool needContent);
    // Fetch: "# title\n\n<markdown content>", truncated to 100KB.
    static std::string formatFetchPage(const std::string& jsonBody);
    // OpenAI-compatible error body -> "Error: HTTP <code> ...: <message>".
    static std::string formatApiError(long httpStatus, const std::string& body);

    // -- Speech recognition (design 06, part 3) -----------------------------
    // POST {baseUrl}v1/tools/asr: multipart/form-data, one "file" field carrying a
    // 16 kHz mono 16-bit WAV. Full audio in, full text out (no streaming).
    struct Transcript {
        std::string text;
        int durationMs = 0;
    };
    bool transcribeAudio(const std::string& wavBytes, Transcript& out, std::string& error,
                         long* httpStatus = nullptr, std::atomic<bool>* cancel = nullptr);
    // HTTP status -> the readable one-line reason (400/408/413/429/503/504 mapped).
    static std::string transcribeErrorMessage(long httpStatus, const std::string& body);

    // Exposed for SSE write callback
    size_t parseSSEChunk(const std::string& buffer, size_t startOffset, StreamCallbacks& callbacks);

  private:
    AppConfig config;
    std::atomic<bool> cancelFlag{false};
    std::atomic<bool> streaming{false};
    mutable std::mutex mutex;
    bool inToolCall_ = false;
    // DSML detection: once markers appear, suppress subsequent content chunks.
    bool dsmlDetected_ = false;
    RetryConfig retryConfig_;

    static bool isRetryableHttpStatus(unsigned long statusCode);

    // libcurl helpers
    void* createEasyHandle();
    void initLibcurl();
    // POST with the retry policy. `resetBody` (when given) is emptied before every
    // attempt: the write callback appends, so a retry must not glue the previous
    // attempt's error body to the new answer. `cancel` (when given) aborts the
    // retries and is handed to the progress callback so the transfer itself stops.
    int postWithRetry(void* curl, const std::string& url, const std::string& body,
                      long* outHttpStatus, std::string* resetBody = nullptr,
                      std::atomic<bool>* cancel = nullptr);

    // POST a JSON body to {baseUrl}{path} with Bearer auth + retry.
    // Returns a CURLcode (0 == CURLE_OK); the body and HTTP status are out params.
    int postJson(const std::string& path, const std::string& body, std::string& outBody,
                 long* outHttpStatus);
};
