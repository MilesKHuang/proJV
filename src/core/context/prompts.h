#pragma once
#include <string>
#include <vector>

// Scan projv_prompts/ directory, create default .md files if missing.
// Returns list of .md filenames found in the directory (e.g. {"assistant.md", "reviewer.md"}).
// Presets: assistant.md (the one role seed), compactor.md (internal).
//
// `dir` empty means the install's own projv_files/prompts (getPromptsDir()). An
// embedded session passes its own folder (design "SDK", 6.4) -- and skips the call
// entirely when it has none, which is how "no prompts" stays a supported state
// instead of seeding a directory next to somebody else's binary.
std::vector<std::string> ensureDefaultPrompts(const std::string& dir = std::string());

// Load a prompt file from projv_prompts/<filename>.
// Returns empty string if file does not exist or cannot be read.
std::string loadPromptFile(const std::string& filename, const std::string& dir = std::string());

// Upgrade a seeded prompt to the current default when it is still untouched
// (anchored, idempotent, returns the text unchanged when nothing applies).
// Exposed for unit tests; ensureDefaultPrompts() applies it on startup.
std::string upgradeSeededPrompt(const std::string& filename, std::string content);

// Apply upgradeSeededPrompt() to one file on disk: no-op when nothing applies, and
// the previous text is kept as <path>.bak before a rewrite. Returns true when the
// file changed. The daily pane uses it for projv_files/daily/prompt.md, which lives
// outside prompts/ but is seeded the same way.
bool upgradePromptFileInPlace(const std::string& filename, const std::string& path);

// The role prompt seeded on first launch and selected at startup. One place, so
// a rename cannot leave a stale literal behind in the UI.
const char* defaultPromptFile();

// Index of defaultPromptFile() inside a role list: its own position when
// present, 0 for a non-empty list without it, -1 when the list is empty.
int defaultPromptIndex(const std::vector<std::string>& list);

// Seed text of defaultPromptFile(), exposed for unit tests.
std::string defaultPromptSeedText();

// Parse the "tools available:" line out of a system prompt text. This is the only
// reader of that line, and it is what the tool allowlist is built from -- it lives
// next to the prompts it parses rather than in a file of its own (design 11, P4).
// Returns the allowed tool names, or an empty vector when the line is absent.
std::vector<std::string> parseAvailableTools(const std::string& promptText);
