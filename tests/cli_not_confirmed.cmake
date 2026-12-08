# The command line when the disk does not confirm the catalog's save (a
# rename whose flush failed, BD_ERR_NOT_CONFIRMED): the save is made once
# more, and then it says that the catalog file holds what the command did.
# A change of keys is never taken back then: the new passphrase opens the
# catalog, and a new recovery key is said and its sheet kept. Run as
#   cmake -DCLI=<brodalf-cli> -DSHIM=<libno_dir_flush.so> -DWORK=<folder> -P cli_not_confirmed.cmake
# (Linux: the shim, loaded with LD_PRELOAD, fails the flush of the folder
# named by NO_DIR_FLUSH.) Everything it writes is under WORK, removed at the end.

if(NOT CLI OR NOT SHIM OR NOT WORK)
    message(FATAL_ERROR "give -DCLI=<brodalf-cli> -DSHIM=<shim> -DWORK=<folder>")
endif()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/src" "${WORK}/k" "${WORK}/sheets" "${WORK}/tmp" "${WORK}/state")
foreach(var TMPDIR TMP TEMP)
    set(ENV{${var}} "${WORK}/tmp")
endforeach()
foreach(var BRODALF_PASSPHRASE BRODALF_NEW_PASSPHRASE BRODALF_RECOVERY_KEY)
    unset(ENV{${var}})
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
# output in OUT and ERR. With UNCONFIRMED set, the catalog's folder does
# not confirm a rename.
function(run code what)
    if(UNCONFIRMED)
        set(pre ${CMAKE_COMMAND} -E env LD_PRELOAD=${SHIM} NO_DIR_FLUSH=${WORK}/k)
    else()
        set(pre)
    endif()
    execute_process(COMMAND ${pre} "${CLI}" ${ARGN}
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

file(WRITE "${WORK}/src/a.txt" "alpha alpha")
set(cat "${WORK}/k/c.brodalf")
run(0 "new catalog" new "${cat}" "${WORK}/src")
run(0 "first scan" scan "${cat}")

# A plain change: in the file, and said so, not "cannot save".
set(UNCONFIRMED 1)
run(1 "skip list not confirmed" skip "${cat}" --add "*.tmp")
unset(UNCONFIRMED)
has("${ERR}" "the disk did not confirm the catalog's save" "skip list not confirmed")
has("${ERR}" "A scan saves the catalog again" "skip list not confirmed")
lacks("${ERR}" "error report" "skip list not confirmed")
lacks("${ERR}" "cannot save catalog" "skip list not confirmed")
if(EXISTS "${cat}.saving")
    bad("skip list not confirmed: ${cat}.saving left")
endif()
run(0 "the skip list is in the file" skip "${cat}")
has("${OUT}" "*.tmp" "the skip list is in the file")

# The first passphrase: kept, and it opens the catalog.
set(ENV{BRODALF_NEW_PASSPHRASE} "first passphrase")
set(UNCONFIRMED 1)
run(1 "passphrase not confirmed" passphrase "${cat}")
unset(UNCONFIRMED)
unset(ENV{BRODALF_NEW_PASSPHRASE})
has("${ERR}" "the disk did not confirm the catalog's save" "passphrase not confirmed")
has("${ERR}" "has the new passphrase" "passphrase not confirmed")
lacks("${ERR}" "no passphrase was set" "passphrase not confirmed")
set(ENV{BRODALF_PASSPHRASE} "first passphrase")
run(0 "the new passphrase opens it" status "${cat}")

# A changed passphrase: both are to be kept; the new one opens it.
set(ENV{BRODALF_NEW_PASSPHRASE} "second passphrase")
set(UNCONFIRMED 1)
run(1 "a change of passphrase not confirmed" passphrase "${cat}")
unset(UNCONFIRMED)
unset(ENV{BRODALF_NEW_PASSPHRASE})
has("${ERR}" "keep both" "a change of passphrase not confirmed")
lacks("${ERR}" "the earlier one still opens it" "a change of passphrase not confirmed")
set(ENV{BRODALF_PASSPHRASE} "second passphrase")
run(0 "the changed passphrase opens it" status "${cat}")

# A recovery key: said, its sheet kept, and it opens the catalog.
set(sheet "${WORK}/sheets/sheet.html")
set(UNCONFIRMED 1)
run(1 "recovery key not confirmed" recovery-key "${cat}" --sheet "${sheet}" --json)
unset(UNCONFIRMED)
has("${ERR}" "keep the new sheet" "recovery key not confirmed")
lacks("${ERR}" "was removed" "recovery key not confirmed")
if(NOT EXISTS "${sheet}")
    bad("recovery key not confirmed: the sheet was removed")
endif()
string(REGEX MATCH "\"recovery_key\":\"([A-Z0-9-]+)\"" found "${OUT}")
set(key "${CMAKE_MATCH_1}")
if(NOT key)
    bad("recovery key not confirmed: the key was not said:\n${OUT}")
else()
    file(READ "${sheet}" sheet_text)
    has("${sheet_text}" "${key}" "the sheet kept")
    unset(ENV{BRODALF_PASSPHRASE})
    set(ENV{BRODALF_RECOVERY_KEY} "${key}")
    run(0 "the new recovery key opens it" status "${cat}" --recovery-key)
    unset(ENV{BRODALF_RECOVERY_KEY})
endif()

file(REMOVE_RECURSE "${WORK}")
if(failures GREATER 0)
    message(FATAL_ERROR "${failures} check(s) failed")
endif()
