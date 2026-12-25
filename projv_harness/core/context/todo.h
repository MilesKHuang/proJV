#pragma once
#include <string>
#include <vector>
#include <mutex>

class ToolRegistry;

// --- Todo tool state ------------------------------------------------
// Holds the TODO list and overview history for the current session.
// Points to Agent members so the tool can mutate agent state directly.
struct TodoData {
    std::string pendingTodo;                  // Current TODO markdown
    std::vector<std::string> pendingBriefs;   // Briefs for current round
    std::vector<std::string> overviewSummary; // Permanent overview history

    // Latest user prompt (set by Agent::sendMessage before each API call).
    // Atomic snapshot -- only valid during the tool execution triggered by that sendMessage.
    std::string incomingUserPrompt;

    // Saved user prompt from when TODO was initialized.
    // Present as long as a TODO is active; cleared on action=done.
    std::string activeUserPrompt;

    // Decisions taken on the user's behalf in /wish mode (wish_decide). Kept here
    // rather than in Wish so they survive the wish ending -- they are the record
    // the user reads afterwards, and the raw material for reports.
    std::vector<std::string> decisions;

    // Set by the first update_todo(done) that finds open items: the second one
    // archives anyway. Cleared by init/update, so it never carries over to a new
    // checklist (design 08.7, section 5).
    bool doneConfirmed = false;
};

// Lines still marked [*] or [ ] in a checklist. Only those two count: init()
// writes bare lines and a "Tasks:" title, and treating those as unfinished work
// would refuse every honest done.
size_t countOpenTodoItems(const std::string& todo);

// Register the update_todo tool
// data and mtx are from Agent; the tool executor locks mtx when mutating data.
void registerTodoTool(ToolRegistry& registry, TodoData* data, std::mutex* mtx);

// Build system message content for [USER REQUEST ON-GOING] injection
std::string buildUserRequestSystemMessage(const TodoData& data);

// Build system message content for TODO injection
std::string buildTodoSystemMessage(const TodoData& data);

// Build system message content for Overview injection
std::string buildOverviewSystemMessage(const TodoData& data);
