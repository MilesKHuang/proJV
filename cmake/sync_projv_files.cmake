# Copy the parts of projv_files/ a developer edits into the build tree, so a run
# from the build directory sees theme/, pytool/ and skills/ without a
# `cmake --install` (design 11, P1).
#
# Called as a POST_BUILD step with -DSRC=<repo>/projv_files -DDST=<exeDir>/projv_files.
#
# What is deliberately NOT copied:
#   config.toml  the developer's API key. The build tree is where it is configured.
#   sessions/    chat history, and snapshots/ is derived from it.
#   logs/
#   prompts/     seeded and edited next to the exe; a copy from the repo (which
#                carries no prompts) would only be able to overwrite those edits.
# So this script only ever writes into theme/, pytool/, skills/ and squads/.
if(NOT SRC OR NOT DST)
    message(FATAL_ERROR "sync_projv_files.cmake needs -DSRC=<projv_files> -DDST=<target>")
endif()

foreach(dir theme pytool skills squads)
    if(IS_DIRECTORY "${SRC}/${dir}")
        file(COPY "${SRC}/${dir}" DESTINATION "${DST}")
    endif()
endforeach()
