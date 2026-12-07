#pragma once
#include <string>
#include <vector>

// The read-only tool set a dispatched sub-agent may use (design 12, stage 3c).
//
// The main agent can hand a question to a helper that reads and reports, and that
// helper must not be able to change anything. The list is explicit rather than
// derived from a "write" flag on each tool because the two exceptions matter:
//
//   * `exec_shell` is out even though a given command may be harmless -- it can write
//     anything the user can, so a read-only agent holding it is a lie;
//   * `task_output` is out because a sub-agent owns no background tasks; the table it
//     would read belongs to the session.
//
// A tool that is not in this list is simply absent from the role's whitelist, and
// `Agent::runRoleTurn` already refuses anything outside that whitelist. So this
// function is the whole permission model for 3c: no new mechanism, one table.
namespace readonly_tools {

// The names, in the order the capability map lists them.
const std::vector<std::string>& names();

// True for exactly the names above.
bool has(const std::string& toolName);

} // namespace readonly_tools
