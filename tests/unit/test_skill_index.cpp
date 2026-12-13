#include "doctest.h"

#include "core/context/skill_index.h"

namespace {

const char* kPdf = "---\n"
                   "name: pdf-extract\n"
                   "description: Extract text and tables from PDFs; use when the user asks "
                   "to read or convert a PDF.\n"
                   "---\n"
                   "\n"
                   "Use scripts/extract.py. One page per call.\n";

const char* kRelease = "---\n"
                       "name: release-notes\n"
                       "description: Turn a git log into release notes; use when writing a "
                       "changelog or a release note.\n"
                       "---\n"
                       "\n"
                       "Group by area, newest first.\n";

} // namespace

TEST_CASE("skill index: the frontmatter is the contract") {
    bool ok = false;
    const skill_index::Doc d = skill_index::parse(kPdf, "folder-name", "/tmp/x/SKILL.md", &ok);
    CHECK(ok);
    CHECK(d.name == "pdf-extract");
    CHECK(d.description.find("Extract text") == 0);
    CHECK(d.body.find("Use scripts/extract.py") != std::string::npos);
    // The frontmatter is metadata, never part of what gets injected.
    CHECK(d.body.find("description:") == std::string::npos);
}

TEST_CASE("skill index: no frontmatter, or no description, is not a skill") {
    bool ok = true;
    skill_index::parse("just a readme\n", "readme", "/tmp/readme/SKILL.md", &ok);
    CHECK_FALSE(ok);

    ok = true;
    skill_index::parse("---\nname: x\n---\nbody\n", "x", "/tmp/x/SKILL.md", &ok);
    CHECK_FALSE(ok);
}

TEST_CASE("skill index: the folder name is the fallback name") {
    bool ok = false;
    const skill_index::Doc d = skill_index::parse("---\ndescription: something useful\n---\nbody\n",
                                                  "folder-name", "", &ok);
    CHECK(ok);
    CHECK(d.name == "folder-name");
}

TEST_CASE("skill index: a missing directory is not an error") {
    CHECK(skill_index::scan("/definitely/not/here").empty());
    CHECK(skill_index::scan("").empty());
}

TEST_CASE("skill index: a UTF-8 BOM in front of the frontmatter does not hide the skill") {
    // A SKILL.md downloaded from a repository often starts with EF BB BF. The parser
    // required the text to start with "---", so the whole file looked like it had no
    // frontmatter and the skill was skipped without a word -- found on a real skill
    // (EasyEDA) that simply never appeared in /skill.
    const std::string bom = "\xEF\xBB\xBF";
    const std::string text = bom + "---\n"
                                   "name: easyeda-eprj3\n"
                                   "description: Create and verify EasyEDA Pro projects.\n"
                                   "---\n"
                                   "\n"
                                   "Body.\n";
    bool ok = false;
    const skill_index::Doc d = skill_index::parse(text, "folder", "/x/SKILL.md", &ok);
    CHECK(ok);
    CHECK(d.name == "easyeda-eprj3");
    CHECK(d.description.find("EasyEDA") != std::string::npos);
    CHECK(d.body.find("Body.") != std::string::npos);
}
