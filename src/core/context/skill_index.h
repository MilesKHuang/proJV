#pragma once
#include <string>
#include <vector>

// Market-style skills: a folder with a SKILL.md, injected into a turn only when the
// request matches its description (design 13, stage D).
//
// This is a different species from a squad. A squad (projv_files/squads/) is a
// multi-agent orchestration with a config.json; a skill is one markdown file that
// tells a single agent how to do one job. They never share an engine: a folder with
// a SKILL.md has no config.json and a squad folder has no SKILL.md, so scanning one
// cannot pick up the other.
namespace skill_index {

struct Doc {
    std::string name;        // frontmatter `name`, else the folder name
    std::string description; // frontmatter `description` (what matching reads)
    std::string body;        // everything after the frontmatter
    std::string path;        // the SKILL.md path, for diagnostics
};

// Parse one SKILL.md. A file with no `---` block, or none with a description, is
// not a skill: `ok` comes back false and the caller skips it. Never throws.
Doc parse(const std::string& text, const std::string& nameFallback, const std::string& path,
          bool* ok);

// Scan <dir>/*/SKILL.md. Missing directory (or one that cannot be read) gives an
// empty list -- a fresh install ships no skills and must pay nothing for it.
std::vector<Doc> scan(const std::string& dir);

// The same block for a list that was chosen by hand (`/skill <name>`), where no
// matching happens. Empty list -> empty string, so the caller has one rule.
std::string blockForDocs(const std::vector<Doc>& docs);

} // namespace skill_index
