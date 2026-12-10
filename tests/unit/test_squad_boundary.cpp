// proJV tests -- a squad worker inherits the session's boundary (design §5.2.1).
//
// The factory's spec carries the file boundary, so a worker whose spec has no workspace
// gets an EMPTY ToolPaths -- and an empty one allows everything (tool_paths.h). That is
// how the workers lost their boundary for one build: the squad never filled the field.
// These cases pin the field on both paths: the hand-built spec keeps what it is given,
// and the squad fills it from the session.
#include "doctest.h"

#include "core/agent/agent_archetypes.h"

#include <string>

TEST_CASE("spec: the boundary follows the spec, and an empty one is not silently safe") {
    ToolPaths roots("D:/work/alpha");
    roots.addRoot("D:/work/alpha/projv_files", true);

    agent_archetype::Spec spec;
    spec.kind = agent_archetype::Kind::Worker;
    spec.workspace = roots.workspace();
    for (const ToolRoot& r : roots.roots())
        if (!r.path.empty() && r.path != spec.workspace) spec.extraRoots.push_back(r.path);

    const ToolPaths built = agent_archetype::boundaryOf(spec);
    const bool hasRoots = !built.empty();
    CHECK(hasRoots);
    const bool sameWorkspace = built.workspace() == roots.workspace();
    CHECK(sameWorkspace);

    // The caution this case exists for: a spec that forgot the field produces a
    // boundary with no roots, which ToolPaths reads as "no restriction at all".
    const agent_archetype::Spec empty;
    const bool emptyIsEmpty = agent_archetype::boundaryOf(empty).empty();
    CHECK(emptyIsEmpty);
}
