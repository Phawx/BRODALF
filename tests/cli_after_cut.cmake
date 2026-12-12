# The command line after a power cut or a crash: a job cut short is said
# as the catalog opens, kept by commands that only read (and with --json)
# and forgotten once a command that changes the catalog has saved; a save
# cut short before it got its name is finished when it is whole and left
# alone when it is not, and Recover does not make a catalog over it; a
# damaged catalog file says how to recover it from
# a drive, with no error report. Run as
#   cmake -DCLI=<brodalf-cli> -DWORK=<empty folder to use> -P cli_after_cut.cmake
# Everything it writes is under WORK, which is removed at the end.

if(NOT CLI OR NOT WORK)
    message(FATAL_ERROR "give -DCLI=<brodalf-cli> -DWORK=<folder>")
endif()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/src" "${WORK}/drive" "${WORK}/tmp" "${WORK}/state")
foreach(var TMPDIR TMP TEMP)
    set(ENV{${var}} "${WORK}/tmp")
endforeach()
set(ENV{BRODALF_LOG} "${WORK}/state/brodalf.log")
set(ENV{BRODALF_STATE} "${WORK}/state")
set(ENV{XDG_STATE_HOME} "${WORK}/state")
set(ENV{LOCALAPPDATA} "${WORK}/state")

set(failures 0)

function(bad what)
    message(SEND_ERROR "${what}")
    math(EXPR n "${failures} + 1")
    set(failures ${n} PARENT_SCOPE)
endfunction()

# run(<code> <what> <args>...): run the CLI, check its exit code; its
# output in OUT and ERR.
function(run code what)
    execute_process(COMMAND "${CLI}" ${ARGN}
                    WORKING_DIRECTORY "${WORK}"
                    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    set(OUT "${out}" PARENT_SCOPE)
    set(ERR "${err}" PARENT_SCOPE)
    if(NOT rc STREQUAL "${code}")
        message(SEND_ERROR "${what}: exit ${rc}, expected ${code}\n${out}${err}")
        math(EXPR n "${failures} + 1")
        set(failures ${n} PARENT_SCOPE)
    else()
        message(STATUS "${what}: exit ${rc}")
    endif()
endfunction()

# has(<text> <part> <what>) / lacks(...): a check on what was said. Functions,
# not macros: a macro's arguments are read again as code, and a text with a
# backslash in it (a recovery sheet, a Windows path) breaks that.
function(has text part what)
    string(FIND "${text}" "${part}" at)
    if(at EQUAL -1)
        message(SEND_ERROR "${what}: \"${part}\" not said in:\n${text}")
        math(EXPR n "${failures} + 1")
        set(failures ${n} PARENT_SCOPE)
    endif()
endfunction()
function(lacks text part what)
    string(FIND "${text}" "${part}" at)
    if(NOT at EQUAL -1)
        message(SEND_ERROR "${what}: \"${part}\" said in:\n${text}")
        math(EXPR n "${failures} + 1")
        set(failures ${n} PARENT_SCOPE)
    endif()
endfunction()
macro(there path what)
    if(NOT EXISTS "${path}")
        bad("${what}: ${path} is not there")
    endif()
endmacro()
macro(gone path what)
    if(EXISTS "${path}")
        bad("${what}: ${path} is still there")
    endif()
endmacro()

file(WRITE "${WORK}/src/a.txt" "alpha alpha")
file(WRITE "${WORK}/src/b.txt" "beta beta")
set(cat "${WORK}/c.brodalf")
run(0 "new catalog" new "${cat}" "${WORK}/src")
run(0 "first scan" scan "${cat}")
run(0 "set up a drive" drive "${cat}" "${WORK}/drive" Drive)
run(0 "backup" backup "${cat}" "${WORK}/drive")
gone("${cat}.job" "after a backup that ended")

# A backup cut short leaves the marker naming it (as written while it ran).
file(GLOB_RECURSE media "${WORK}/drive/BRODALF/*/BRODALF.media")
file(STRINGS "${media}" cline REGEX "^catalog_uuid=")
file(STRINGS "${media}" mline REGEX "^media_uuid=")
string(REPLACE "catalog_uuid=" "" cid "${cline}")
string(REPLACE "media_uuid=" "" mid "${mline}")
file(WRITE "${cat}.job" "BRODALF jobs running, format 1\ncatalog\t${cid}\njob\t1765100000000\tbackup\t${mid}\tDrive\t\n")

run(0 "status after a backup cut short" status "${cat}")
has("${ERR}" "A backup to \"Drive\"" "status")
has("${ERR}" "was cut short" "status")
has("${ERR}" "verify ${cat} \"Drive\" --unread" "status")
lacks("${OUT}" "cut short" "status's own output")
there("${cat}.job" "a command that only reads")
run(0 "status --json" status "${cat}" --json)
lacks("${OUT}" "cut short" "status --json's own output")
there("${cat}.job" "status --json")
run(0 "backup --json" backup "${cat}" "${WORK}/drive" --json)
there("${cat}.job" "a command with --json")
run(0 "backup" backup "${cat}" "${WORK}/drive")
has("${ERR}" "was cut short" "the backup")
gone("${cat}.job" "a backup that said it")
run(0 "status once it was said" status "${cat}")
lacks("${ERR}" "cut short" "status once it was said")

# A restore cut short: where it was writing, and to run it again.
file(WRITE "${cat}.job" "BRODALF jobs running, format 1\ncatalog\t${cid}\njob\t1765100000000\trestore\t\t\t${WORK}/out\n")
run(0 "check after a restore cut short" check "${cat}" "${WORK}/drive")
has("${ERR}" "A restore to ${WORK}/out" "check")
has("${ERR}" "same restore again" "check")
gone("${cat}.job" "a check that said it")

# The catalog file gone and its last save left whole: finished.
file(RENAME "${cat}" "${cat}.saving")
run(0 "status with the save cut short" status "${cat}")
has("${ERR}" "finished it" "status with the save cut short")
there("${cat}" "the save finished")
gone("${cat}.saving" "the save finished")

# A save that is not whole: left as it is, and how to recover.
set(cat2 "${WORK}/two.brodalf")
file(WRITE "${cat2}.saving" "BRODALF")
run(1 "a save cut short that is not whole" status "${cat2}")
has("${ERR}" "is not whole" "a save not whole")
has("${ERR}" "brodalf-cli recover <drive> <new database file>" "a save not whole")
there("${cat2}.saving" "a save not whole")
gone("${cat2}" "a save not whole")
# Recover does not make a catalog there: its first save would write over
# that save. Nothing is touched; another name works.
run(1 "recover over a save cut short" recover "${WORK}/drive" "${cat2}")
has("${ERR}" "two.brodalf.saving" "recover over a save cut short")
has("${ERR}" "another name" "recover over a save cut short")
gone("${cat2}" "recover over a save cut short")
file(READ "${cat2}.saving" left)
if(NOT left STREQUAL "BRODALF")
    bad("recover over a save cut short changed it: ${left}")
endif()
run(0 "recover to another name" recover "${WORK}/drive" "${WORK}/three.brodalf")
there("${WORK}/three.brodalf" "recover to another name")

# Damaged catalog files: how to recover, no error report.
file(WRITE "${WORK}/cut.brodalf" "BRODALF")
run(1 "a catalog cut short" status "${WORK}/cut.brodalf")
has("${ERR}" "is damaged" "a catalog cut short")
has("${ERR}" "brodalf-cli recover <drive> <new database file>" "a catalog cut short")
file(WRITE "${WORK}/empty.brodalf" "")
run(1 "an empty catalog file" status "${WORK}/empty.brodalf")
has("${ERR}" "brodalf-cli recover" "an empty catalog file")
lacks("${ERR}" "error report" "a damaged catalog")
file(GLOB reports "${WORK}/state/reports/*")
if(reports)
    bad("a damaged catalog saved an error report: ${reports}")
endif()
# Not a catalog at all (and not named as one): said so, not damaged.
file(WRITE "${WORK}/notes.txt" "some notes")
run(1 "a file that is not a catalog" status "${WORK}/notes.txt")
lacks("${ERR}" "recover" "a file that is not a catalog")

file(REMOVE_RECURSE "${WORK}")
if(failures GREATER 0)
    message(FATAL_ERROR "${failures} check(s) failed")
endif()
