#pragma once
#include "client/models.h"
#include <map>
#include <mutex>
#include <vector>
#include <string>
#include <set>

struct Session {
    // --- Message access (messages is private, all access through methods) ---

    // Thread-safe add a message
    void addMessage(const Message& msg);

    // Thread-safe read: returns a copy of all messages
    std::vector<Message> getContextMessages() const;

    // Thread-safe message count
    size_t messageCount() const;

    // Replace all messages (used by loadFromStorage)
    void loadMessages(std::vector<Message>&& msgs);

    // Clear all messages
    void clear();

    // Pop the last message if it is an assistant message without tool_calls.
    // Used by HTTP retry cleanup.
    void popLastAssistant();

    // Clear tool_calls from the last assistant message and append a rejection notice.
    void clearLastToolCalls(const std::string& prefix);

    // Strip orphaned tool_calls: find the last assistant with tool_calls,
    // set placeholder content, clear tool_calls. For error recovery.
    void stripOrphanedToolCalls();

    // Validate every tool message has a preceding assistant+tool_calls pair.
    // Logs WARNING with full details on violations. Call before buildRequestBody.
    void validateToolCallPairs() const;

    // Repair orphaned tool_calls and tool results (for HTTP 400 recovery).
    void repairOrphanedToolCalls();

    // --- Context window management ---
    void pruneForContext(size_t maxTokens);
    static size_t estimateTokens(const std::string& text);

    // Vision attachments: a flat per-image budget (docs: <=1024 tokens/image,
    // images are resized down to that bound before inference). The value lives in
    // image_input.h; this forwarder exists so the estimate and the constant cannot
    // drift apart (they used to be two separate 1024s).
    static size_t estimateImageTokens(size_t imageCount);

    // --- Request-side image budget (vision) ---------------------------------
    //
    // A request carries the WHOLE history, and an attachment is re-encoded from
    // its path on the way out (models.cpp imageUrlFor), so a pasted screenshot
    // rides along on every later turn. Sixteen references to one 5 MB shot build
    // a ~100 MB body and the gateway answers HTTP 413; the history cannot shrink,
    // so no retry and no fresh session message can recover -- the turn is dead.
    //
    // The fix is here because it is a fact about the wire format, not about the
    // transcript: these work on the REQUEST copy of the history
    // (Agent::buildChatRequest), never on what is stored. The bubble list keeps
    // its images, the DB keeps its rows, and only the outgoing body loses bytes.
    //
    // stripOldImages: the newest message that carries attachments keeps ALL of
    // them; every older message has them replaced by one text note. The rule keys
    // on "newest message WITH images", not "the last message": a turn interleaves
    // tool results after the user's screenshot, and keying on the last message
    // would drop the image the user just sent.
    //
    // Both return how many attachments were dropped, for the debug log.
    static size_t stripOldImages(std::vector<Message>& msgs);
    static size_t stripAllImages(std::vector<Message>& msgs);

    // Quick detection: returns true if orphaned tool messages exist (O(n) scan).
    // Does NOT modify messages. Diagnostic only: repairOrphanedToolCalls() is what the
    // request path calls, and this one exists for tests and for reading a broken log.
    bool hasOrphanedTools() const;

    // =================================================================
    // Context budget -- dynamic window-aware pressure management
    // =================================================================

    enum class PressureLevel { Low, Medium, High, Critical };

    struct ContextBudget {
        size_t windowTokens = 1'048'576; // model context window (default: 1M)
        size_t reservedOutput = 16384;   // space for model output
        size_t headroomTokens = 1024;    // safety margin
        size_t availableInput = 0;       // computed: window - reserved - headroom

        double compactionTrigger = 0.75; // 75% -> trigger LLM compaction
        double criticalTrigger = 0.90;   // 90% -> emergency pruning

        PressureLevel getPressure(size_t estimatedTokens) const;
    };

    // Compute a ContextBudget from window size and max tokens.
    // Returns sensible defaults for reserve/headroom.
    static ContextBudget computeContextBudget(size_t windowTokens, size_t maxTokens);

    // =================================================================
    // Compaction planning (LLM-driven semantic compression)
    // =================================================================

    struct CompactionPlan {
        std::vector<size_t> pinnedIndices;    // keep untouched
        std::vector<size_t> summarizeIndices; // send to LLM for summarization
    };

    // Working set: file paths extracted from recent messages to guide pinning.
    struct WorkingSet {
        std::set<std::string> filePaths;
        // The message a path was READ FROM (the newest one that mentions it). A
        // message is never pinned by a path it introduced itself: pinning the text
        // a path was copied out of is how every search result used to pin itself.
        std::map<std::string, size_t> pathOrigin;
        int maxPaths = 24;
    };

    // Plan which messages to compact: keep recent N + semantically important ones.
    CompactionPlan planCompaction(size_t keepRecent = 4) const;

    // Build the text input to send to the LLM for compaction summarization.
    std::string buildCompactionInput(const CompactionPlan& plan) const;

    // Replace summarized messages with a single system message containing
    // the LLM-generated summary. Returns the compaction CURSOR: the largest message
    // id that was summarized (0 when none carried an id). That cursor is what a later
    // session loads from, and what the state row stores (design 02, 3.3) -- the
    // summarized rows stay in the database, they are simply before the cursor.
    int64_t applyCompaction(const CompactionPlan& plan, const std::string& summary);

    // The system message a compaction leaves behind. One function for the live
    // compaction and for the rebuild after a restart, so the two can never word it
    // differently. Deliberately carries no "N messages" count: that wording read as
    // "the budget is tight" and made long tasks behave conservatively (design 02,
    // section 3.5); the count stays in the debug log.
    static std::string compactionMessage(const std::string& summary);

  private:
    // -- Working set helpers --
    WorkingSet deriveWorkingSet() const;
    bool shouldPinMessage(size_t msgIdx, const WorkingSet& ws) const;

    // -- Tool-call pair enforcement for compaction --
    void enforceToolCallPairs(CompactionPlan& plan) const;
    std::vector<Message> messages;
    mutable std::mutex mtx; // protects messages
};

// The label a session falls back to when the provider sent no title: the first
// user message, whitespace flattened, cut to 24 UTF-8 code points (a Chinese
// character is three bytes; a byte cut would end in half a glyph). "" when the
// conversation has no user message yet.
std::string sessionTitleFallback(const std::vector<Message>& messages);
