# The command line with a drive that needs a check (Windows marks a FAT or
# exFAT drive so when it was not closed properly, until it is checked):
# said once a command, for the drive that holds the catalog and for a
# drive used, and nothing left there is removed or written over: the
# catalog still saves, setting the file it would replace aside. Run as
#   cmake -DCLI=<brodalf-cli-needs-check> -DWORK=<folder> -P cli_needs_check.cmake
# brodalf-cli-needs-check is brodalf-cli with a test hook
# (tests/needs_check_hook.c): the folders listed in BRODALF_TEST_NEEDS_CHECK
# need a check. Everything it writes is under WORK, removed at the end.

if(NOT CLI OR NOT WORK)
    message(FATAL_ERROR "give -DCLI=<brodalf-cli-needs-check> -DWORK=<folder>")
endif()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/src" "${WORK}/k" "${WORK}/D" "${WORK}/out" "${WORK}/tmp" "${WORK}/state")
foreach(var TMPDIR TMP TEMP)
    set(ENV{${var}} "${WORK}/tmp")
endforeach()
unset(ENV{BRODALF_TEST_NEEDS_CHECK})
set(ENV{BRODALF_LOG} "${WORK}/state/brodalf.log")
set(ENV{BRODALF_STATE} "${WORK}/state")
set(ENV{XDG_STATE_HOME} "${WORK}/state")
set(ENV{LOCALAPPDATA} "${WORK}/state")
file(WRITE "${WORK}/no-input" "")

set(failures 0)

# run(<code> <what> <args>...): run the CLI with no terminal and check its
# exit code; its standard output in OUT, its errors in ERR.
macro(run code what)
    execute_process(COMMAND "${CLI}" ${ARGN}
                    WORKING_DIRECTORY "${WORK}" INPUT_FILE "${WORK}/no-input"
                    RESULT_VARIABLE rc OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR)
    if(NOT rc STREQUAL "${code}")
        message(SEND_ERROR "${what}: exit ${rc}, expected ${code}\n${OUT}${ERR}")
        math(EXPR failures "${failures} + 1")
    else()
        message(STATUS "${what}: exit ${rc}")
    endif()
endmacro()

# Functions, not macros: a macro's arguments are read again as code, and a
# text with a backslash in it (a Windows path) breaks that.
function(has what text part)
    string(FIND "${text}" "${part}" at)
    if(at EQUAL -1)
        message(SEND_ERROR "${what}: \"${part}\" not said in:\n${text}")
        math(EXPR n "${failures} + 1")
        set(failures ${n} PARENT_SCOPE)
    endif()
endfunction()

function(lacks what text part)
    string(FIND "${text}" "${part}" at)
    if(NOT at EQUAL -1)
        message(SEND_ERROR "${what}: \"${part}\" said in:\n${text}")
        math(EXPR n "${failures} + 1")
        set(failures ${n} PARENT_SCOPE)
    endif()
endfunction()

# How often part is said in text, in N.
macro(times text part)
    string(REPLACE "${part}" "\n@@@\n" _marked "${text}")
    string(REGEX MATCHALL "\n@@@\n" _all "${_marked}")
    list(LENGTH _all N)
endmacro()

macro(same what file text)
    file(READ "${file}" _got)
    if(NOT _got STREQUAL "${text}")
        message(SEND_ERROR "${what}: ${file} holds \"${_got}\", not \"${text}\"")
        math(EXPR failures "${failures} + 1")
    endif()
endmacro()

macro(there what file)
    if(NOT EXISTS "${file}")
        message(SEND_ERROR "${what}: ${file} is not there")
        math(EXPR failures "${failures} + 1")
    endif()
endmacro()

macro(gone what file)
    if(EXISTS "${file}")
        message(SEND_ERROR "${what}: ${file} is there")
        math(EXPR failures "${failures} + 1")
    endif()
endmacro()

set(not_closed "was not closed properly (a power cut, or it was pulled out while in use), and Windows has not checked it since. Check it in File Explorer: right-click the drive, Properties, Tools, Check. Until then BRODALF removes nothing on it")

file(WRITE "${WORK}/src/a.txt" "alpha alpha")
set(cat "${WORK}/k/c.brodalf")
set(drive "${WORK}/D")
run(0 "new catalog" new "${cat}" "${WORK}/src")
run(0 "first scan" scan "${cat}")
run(0 "drive set up" drive "${cat}" "${drive}" Stick)
run(0 "first backup" backup "${cat}" "${drive}")
lacks("clean drive" "${ERR}" "not closed properly")

# A half-written file left on the drive, an hour old and more.
file(GLOB uuid_dirs LIST_DIRECTORIES true "${drive}/BRODALF/*")
list(FILTER uuid_dirs EXCLUDE REGEX "-drive-test$")
list(FILTER uuid_dirs EXCLUDE REGEX "/READ ME\\.txt$")
list(GET uuid_dirs 0 dir)
set(left "${dir}/src/gone.txt.brodalf-tmp")
file(WRITE "${left}" "half a copy")
execute_process(COMMAND touch -t 202001010000 "${left}" RESULT_VARIABLE touched)
if(NOT touched EQUAL 0)
    message(FATAL_ERROR "cannot make ${left} old")
endif()

# The drive needs a check: said once, and nothing is removed.
set(ENV{BRODALF_TEST_NEEDS_CHECK} "${drive}")
run(0 "leftovers on a drive that needs a check" leftovers "${cat}" "${drive}")
has("leftovers told" "${ERR}" "brodalf: drive \"Stick\" (${drive}) ${not_closed}.")
times("${ERR}" "not closed properly")
if(NOT N EQUAL 1)
    message(SEND_ERROR "leftovers: the drive was said ${N} times, not once:\n${ERR}")
    math(EXPR failures "${failures} + 1")
endif()
has("leftovers counted and kept" "${OUT}" "1 half-written file (11 bytes) from a copy that stopped is on \"Stick\"")
has("leftovers counted and kept" "${OUT}" "It stays until the drive is checked; then, to remove it (and nothing else): add --remove")
run(1 "leftovers --remove refused" leftovers "${cat}" "${drive}" --remove --yes)
has("leftovers --remove refused" "${ERR}" "brodalf: nothing was removed: the drive was not closed properly")
same("leftover kept" "${left}" "half a copy")

# A backup there still writes its copies, and says so once.
file(WRITE "${WORK}/src/b.txt" "bravo bravo")
run(0 "scan" scan "${cat}")
run(0 "backup to a drive that needs a check" backup "${cat}" "${drive}")
times("${ERR}" "not closed properly")
if(NOT N EQUAL 1)
    message(SEND_ERROR "backup: the drive was said ${N} times, not once:\n${ERR}")
    math(EXPR failures "${failures} + 1")
endif()
same("copy written" "${dir}/src/b.txt" "bravo bravo")
same("leftover kept by the backup" "${left}" "half a copy")
run(0 "check the drive" check "${cat}" "${drive}")
has("check: copies good" "${OUT}" "2 copies: 2 read back ok, 0 damaged, 0 missing")
has("check: leftover kept" "${OUT}" "1 half-written file (11 bytes) from a copy that stopped is on it; it stays until the")
lacks("check: no --remove offered" "${OUT}" "--remove")

# Jobs that would remove or write over: refused, each saying why.
run(1 "drive-test write refused" drive-test "${cat}" "${drive}" write --yes)
has("drive-test write refused" "${ERR}" "the drive was not tested: the drive was not closed properly")
gone("no test data" "${dir}-drive-test")

# The drive that holds the catalog needs a check: the catalog still saves,
# the file it replaces set aside beside it.
set(ENV{BRODALF_TEST_NEEDS_CHECK} "${WORK}/k;${drive}")
file(WRITE "${WORK}/src/c.txt" "charlie")
run(0 "scan with the catalog's drive needing a check" scan "${cat}")
has("catalog told" "${ERR}" "brodalf: the drive that holds the database (${cat}) ${not_closed}: the database files it saves over are kept beside it (as ${cat}.kept1 and on).")
times("${ERR}" "not closed properly")
if(NOT N EQUAL 1)
    message(SEND_ERROR "scan: said ${N} times, not once:\n${ERR}")
    math(EXPR failures "${failures} + 1")
endif()
there("catalog saved" "${cat}")
there("old catalog kept" "${cat}.kept1")
gone("no second kept" "${cat}.kept2")
gone("no save left over" "${cat}.saving")
# Files short of copies: exit 2, as need gives (UX review 0.19.0, 21).
run(2 "the scan's change is in the catalog" pending "${cat}" --all)
has("c.txt pending" "${OUT}" "c.txt")

# A new run: the file there is not its own, so it is set aside again.
run(0 "backup, the catalog's drive and the drive needing a check" backup "${cat}" "${drive}")
times("${ERR}" "not closed properly")
if(NOT N EQUAL 2)
    message(SEND_ERROR "two drives: said ${N} times, not twice:\n${ERR}")
    math(EXPR failures "${failures} + 1")
endif()
there("set aside again" "${cat}.kept2")

# The catalog on the drive itself: the drive is said once, as the
# catalog's.
file(COPY_FILE "${cat}" "${drive}/c.brodalf")
set(ENV{BRODALF_TEST_NEEDS_CHECK} "${drive}")
run(0 "backup with the catalog on the drive that needs a check" backup "${drive}/c.brodalf" "${drive}")
times("${ERR}" "not closed properly")
if(NOT N EQUAL 1)
    message(SEND_ERROR "one drive: said ${N} times, not once:\n${ERR}")
    math(EXPR failures "${failures} + 1")
endif()
has("one drive: as the catalog's" "${ERR}" "the drive that holds the database (${drive}/c.brodalf)")
there("set aside on the drive" "${drive}/c.brodalf.kept1")
set(ENV{BRODALF_TEST_NEEDS_CHECK} "${WORK}/k;${drive}")

# A list of the files over one on a drive that needs a check: refused;
# under a new name it is written.
set(ENV{BRODALF_TEST_NEEDS_CHECK} "${WORK}/out")
file(WRITE "${WORK}/out/list.csv" "the user's own list")
run(1 "export over a file refused" export "${cat}" "${WORK}/out/list.csv")
has("export refused" "${ERR}" "does not write over it")
same("list kept" "${WORK}/out/list.csv" "the user's own list")
run(0 "export to a new file" export "${cat}" "${WORK}/out/list2.csv")
there("new list written" "${WORK}/out/list2.csv")

# Checked: nothing said, and the next save removes the files set aside;
# leftovers go when asked.
unset(ENV{BRODALF_TEST_NEEDS_CHECK})
run(0 "scan once checked" scan "${cat}")
lacks("checked: not said" "${ERR}" "not closed properly")
gone("kept removed" "${cat}.kept1")
gone("kept removed" "${cat}.kept2")
run(0 "leftovers removed once checked" leftovers "${cat}" "${drive}" --remove --yes)
gone("leftover removed" "${left}")
same("copy still there" "${dir}/src/b.txt" "bravo bravo")

file(REMOVE_RECURSE "${WORK}")
if(failures GREATER 0)
    message(FATAL_ERROR "${failures} check(s) failed")
endif()
message(STATUS "all checks passed")
