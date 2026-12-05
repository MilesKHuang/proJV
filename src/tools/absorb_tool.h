#pragma once
#include <string>

// absorb_report: the one report-removing operation in the binary.
//
// Why a tool of its own instead of a generic delete_file: the daily pane runs
// unattended, so nothing may open an approval dialog it cannot answer, and a
// capability the model can misuse is not made safe by a sentence in a prompt.
// This tool IS the permission: it can only remove files under the daily reports
// folder, and only after the parent report it names exists and is not empty.
// The driver that used to delete them (daily::Driver::finishAbsorb) is gone.
//
// `reportsRoot` is projv_files/daily/reports of the install this pane belongs to.
// Empty = not available (the tool then refuses every call instead of guessing).
void registerAbsorbTool(class ToolRegistry& registry, std::string reportsRoot);
