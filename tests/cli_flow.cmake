# The command line from a task you schedule, and when things go wrong: the
# 0.14.0 flow review's command-line findings. Exit codes: 0 done and clean,
# 1 an error or a mistake, 2 done with problems to look at, 3 stopped,
# 4 not possible now (nothing done), 5 many files changed (nothing backed
# up). Run as
#   cmake -DCLI=<brodalf-cli> -DWORK=<empty folder to use> -P cli_flow.cmake
# Everything it writes is under WORK, which is removed at the end.

if(NOT CLI OR NOT WORK)
    message(FATAL_ERROR "give -DCLI=<brodalf-cli> -DWORK=<folder>")
endif()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/tmp" "${WORK}/state")
foreach(var TMPDIR TMP TEMP)
    set(ENV{${var}} "${WORK}/tmp")
endforeach()
set(ENV{BRODALF_LOG} "${WORK}/state/brodalf.log")
set(ENV{BRODALF_STATE} "${WORK}/state")
set(ENV{XDG_STATE_HOME} "${WORK}/state")
set(ENV{LOCALAPPDATA} "${WORK}/state")
foreach(var BRODALF_PASSPHRASE BRODALF_NEW_PASSPHRASE BRODALF_RECOVERY_KEY)
    unset(ENV{${var}})
endforeach()
# No terminal: what a scheduled task gets.
file(WRITE "${WORK}/no-input.txt" "")

set(failures 0)

function(fail_check msg)
    message(SEND_ERROR "${msg}")
    math(EXPR n "${failures} + 1")
    set(failures ${n} PARENT_SCOPE)
endfunction()

function(report_count out)
    file(GLOB reports "${WORK}/state/reports/*")
    list(LENGTH reports n)
    set(${out} ${n} PARENT_SCOPE)
endfunction()

# run(<code> <what> <args>...): run the CLI, check its exit code, and keep
# what it printed in OUT (stdout and stderr). An error report may be saved
# only for a real fault (code 1 and NOT "mistake").
macro(run code what)
    report_count(before)
    execute_process(COMMAND "${CLI}" ${ARGN}
                    WORKING_DIRECTORY "${WORK}" INPUT_FILE "${WORK}/no-input.txt"
                    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    set(OUT "${out}${err}")
    report_count(after)
    if(NOT rc STREQUAL "${code}")
        fail_check("${what}: exit ${rc}, expected ${code}\n${OUT}")
    elseif(NOT after EQUAL before)
        fail_check("${what}: saved an error report for something that is not a fault\n${OUT}")
    else()
        message(STATUS "${what}: exit ${rc}")
    endif()
endmacro()

macro(expect_text what pattern)
    if(NOT OUT MATCHES "${pattern}")
        fail_check("${what}: expected to read \"${pattern}\" in\n${OUT}")
    endif()
endmacro()

# ---- A drive not there, a mistake, a catalog open elsewhere ----------------
file(WRITE "${WORK}/src/a.txt" "alpha alpha")
file(WRITE "${WORK}/src/b.txt" "beta beta")
file(MAKE_DIRECTORY "${WORK}/E" "${WORK}/F")
set(cat "${WORK}/c.brodalf")
run(0 "new catalog" new "${cat}" "${WORK}/src")
run(0 "scan" scan "${cat}")
run(0 "set up drive E" drive "${cat}" "${WORK}/E" E)
run(0 "set up drive F" drive "${cat}" "${WORK}/F" F)
run(0 "target of one copy" target "${cat}" 1 1)

run(1 "an option mistyped" backup "${cat}" "${WORK}/E" --paralel)
expect_text("an option mistyped" "there is no option --paralel .did you mean --parallel")
# Options may come before the database (UX review 0.19.0, 22).
run(0 "the database after the options" backup --plugged "${cat}")
run(1 "a catalog that is not there" scan "${WORK}/nothing.brodalf")
run(1 "a new catalog over one" new "${cat}")
run(4 "backup to a drive not plugged in" backup "${cat}" "${WORK}/not-plugged")
run(4 "check of a drive not plugged in" check "${cat}" "${WORK}/not-plugged")
# 0.14.0: nothing on either drive, exit 1 and an error report.
run(2 "backup to two drives, one not plugged in" backup "${cat}" "${WORK}/E" "${WORK}/not-plugged")
file(GLOB_RECURSE on_e "${WORK}/E/BRODALF/*/a.txt")
if(NOT on_e)
    fail_check("the drive that was there was not backed up")
endif()

# --plugged: every drive of the catalog that is there.
run(0 "backup --plugged" backup "${cat}" --plugged)
expect_text("backup --plugged" "\"F\" (is plugged in )?at")
file(GLOB_RECURSE on_f "${WORK}/F/BRODALF/*/a.txt")
if(NOT on_f)
    fail_check("backup --plugged did not back up F")
endif()
# Away, or with folders of another name on a disk that is there: none is there
# to back up to either way.
file(RENAME "${WORK}/E" "${WORK}/E-away")
file(RENAME "${WORK}/F" "${WORK}/F-away")
run(4 "backup --plugged with none there" backup "${cat}" --plugged)
file(RENAME "${WORK}/E-away" "${WORK}/E")
file(RENAME "${WORK}/F-away" "${WORK}/F")

if(NOT CMAKE_HOST_WIN32)
    # On Windows the window holds a mutex; elsewhere the lock file says it.
    # One left by a process that has ended is taken over (test_core), so
    # this one names a process on another computer, which never is.
    file(WRITE "${cat}.lock" "12345 another-computer-entirely\n")
    run(4 "the catalog open elsewhere" backup "${cat}" "${WORK}/E")
    file(REMOVE "${cat}.lock")
endif()

# need and at-risk: exit 2 when files are short of the copies wanted.
# Where this PC tells the disk of the backup root apart (one with a serial
# number), E and F, folders on that same disk, rightly do not count, so
# every file is short; kept from the scan, so these runs know it too.
run(0 "drives" drives "${cat}")
if(OUT MATCHES "on the same disk as your files")
    message(STATUS "E and F are on the backup root's disk here: their copies do not count")
    run(2 "need with the drives on the root's disk" need "${cat}")
else()
    run(0 "need with every file backed up" need "${cat}")
endif()
file(WRITE "${WORK}/src/c.txt" "gamma")
run(0 "scan a new file" scan "${cat}")
run(2 "need with a file short" need "${cat}")
run(2 "at-risk with a file short" at-risk "${cat}")
run(0 "preview" preview "${cat}" "${WORK}/E")
run(0 "backup it" backup "${cat}" "${WORK}/E")
run(0 "preview of a drive up to date" preview "${cat}" "${WORK}/E")
expect_text("preview of a drive up to date" "up to date as of the scan of")

# restore: a --path that matches nothing is refused (0.14.0: exit 0, nothing restored).
run(1 "restore of a path that is not there" restore "${cat}" "${WORK}/out" --path no/such/file.txt --drive "${WORK}/E")
run(0 "restore of a path that is there" restore "${cat}" "${WORK}/out" --path a.txt --drive "${WORK}/E")

# A drive's copy of the catalog is never opened (0.14.0: scan saved over it).
file(GLOB copies "${WORK}/E/BRODALF/*/catalog-r*.brodalf")
list(GET copies 0 copy)
file(SHA256 "${copy}" before_hash)
run(1 "open a drive's copy of the catalog" scan "${copy}")
expect_text("open a drive's copy of the catalog" "recover")
file(SHA256 "${copy}" after_hash)
if(NOT before_hash STREQUAL after_hash)
    fail_check("the drive's copy of the catalog was changed")
endif()

# ---- Missing roots and wait ------------------------------------------------
# The root on a disk of its own (a folder here), unplugged by moving the
# disk away: a root whose folder alone is gone, its disk there, does not
# wait (U205).
file(MAKE_DIRECTORY "${WORK}/disk")
file(RENAME "${WORK}/src" "${WORK}/disk/src")
run(0 "the root on a disk" root-move "${cat}" src "${WORK}/disk/src")
file(RENAME "${WORK}/disk" "${WORK}/disk-away")
run(0 "roots with a root not found (not scanned this time)" roots "${cat}")
expect_text("roots with a root not found" "not found: left out of backups")
run(2 "backup with the root not found" backup "${cat}" "${WORK}/E")
expect_text("backup with the root not found" "left out of this backup: its folder cannot be found")
run(0 "wait for its disk" wait "${cat}" src on)
run(0 "roots with a root waiting" roots "${cat}")
expect_text("roots with a root waiting" "waits for its disk")
# A root that waits for its disk is no problem to look at.
run(0 "backup with the root waiting" backup "${cat}" "${WORK}/E")
run(1 "wait with a mistake" wait "${cat}" src maybe)
file(RENAME "${WORK}/disk-away" "${WORK}/disk")
# Found again: scanned as usual, and it still waits the next time.
run(0 "scan with the waiting root back" scan "${cat}")
run(0 "roots with the waiting root back" roots "${cat}")
expect_text("roots with the waiting root back" "waits for its disk when it is unplugged")
file(RENAME "${WORK}/disk" "${WORK}/disk-away")
run(0 "scan with the waiting root gone again" scan "${cat}")
expect_text("scan with the waiting root gone again" "1 backup root waits for its disk")
file(RENAME "${WORK}/disk-away" "${WORK}/disk")
# Its folder renamed, the disk there: not found, and root-move named.
file(RENAME "${WORK}/disk/src" "${WORK}/disk/src-renamed")
run(2 "scan with the waiting root renamed" scan "${cat}")
expect_text("scan with the waiting root renamed" "root-move")
file(RENAME "${WORK}/disk/src-renamed" "${WORK}/disk/src")
run(0 "wait off" wait "${cat}" src off)
run(0 "roots after wait off" roots "${cat}")
if(OUT MATCHES "waits for its disk")
    fail_check("roots after wait off: still says it waits\n${OUT}")
endif()
file(RENAME "${WORK}/disk/src" "${WORK}/src")
run(0 "the root back where it was" root-move "${cat}" src "${WORK}/src")
# What a folder holds that a root was pointed at is compared with the
# database first: it may be older than what is backed up.
run(2 "a backup before that scan" backup "${cat}" "${WORK}/E")
expect_text("a backup before that scan" "scan it first")
run(0 "scan with the root back where it was" scan "${cat}")

# ---- Many files changed at once --------------------------------------------
set(mc "${WORK}/mc.brodalf")
foreach(i RANGE 1 60)
    file(WRITE "${WORK}/mc-src/f${i}.txt" "file ${i} as it was")
endforeach()
file(MAKE_DIRECTORY "${WORK}/mc-drive")
run(0 "many: new catalog" new "${mc}" "${WORK}/mc-src")
run(0 "many: scan" scan "${mc}")
run(0 "many: set up drive" drive "${mc}" "${WORK}/mc-drive" M)
run(0 "many: first backup" backup "${mc}" "${WORK}/mc-drive")
foreach(i RANGE 1 20)
    file(WRITE "${WORK}/mc-src/f${i}.txt" "file ${i}, encrypted by someone else")
endforeach()
run(0 "many: scan the changes" scan "${mc}")
# 0.14.0: copied the 20 and exited 0.
run(5 "many: backup stops" backup "${mc}" "${WORK}/mc-drive")
expect_text("many: backup stops" "--accept-changes")
run(0 "many: the preview still has them to copy" preview "${mc}" "${WORK}/mc-drive")
expect_text("many: the preview still has them to copy" "to copy: 20 files")
run(0 "many: backup with --accept-changes" backup "${mc}" "${WORK}/mc-drive" --accept-changes)
run(0 "many: preview after" preview "${mc}" "${WORK}/mc-drive")
expect_text("many: preview after" "to copy: 0 files")

# ---- Passphrase, recovery key, encrypted folders -----------------------------
set(pc "${WORK}/pc.brodalf")
file(WRITE "${WORK}/pc-src/open/a.txt" "open text")
file(WRITE "${WORK}/pc-src/secret/b.txt" "secret text")
file(MAKE_DIRECTORY "${WORK}/pc-drive")
run(0 "pass: new catalog" new "${pc}" "${WORK}/pc-src")
run(0 "pass: scan" scan "${pc}")
run(0 "pass: set up drive" drive "${pc}" "${WORK}/pc-drive" P)
set(ENV{BRODALF_NEW_PASSPHRASE} "first passphrase")
run(0 "pass: set the passphrase" passphrase "${pc}")
unset(ENV{BRODALF_NEW_PASSPHRASE})
set(ENV{BRODALF_PASSPHRASE} "first passphrase")
run(0 "pass: encrypt a folder" encrypt-folder "${pc}" pc-src secret)
run(0 "pass: make a recovery key" recovery-key "${pc}" --json)
string(REGEX MATCH "\"recovery_key\":\"([A-Z0-9-]+)\"" found "${OUT}")
set(key "${CMAKE_MATCH_1}")
if(NOT key)
    fail_check("no recovery key in\n${OUT}")
endif()
unset(ENV{BRODALF_PASSPHRASE})

# No passphrase at hand (a scheduled task): the plain files are backed up,
# the rest waits (0.14.0: nothing backed up, exit 1 and an error report).
run(2 "pass: backup without the passphrase" backup "${pc}" "${WORK}/pc-drive" --json)
expect_text("pass: backup without the passphrase" "\"files_need_passphrase\":1")
file(GLOB_RECURSE plain_copy "${WORK}/pc-drive/*.txt")
list(FILTER plain_copy INCLUDE REGEX "/open/a\\.txt$")
if(NOT plain_copy)
    fail_check("the plain file was not backed up without the passphrase")
endif()
set(ENV{BRODALF_RECOVERY_KEY} "${key}")
run(0 "pass: backup with the recovery key" backup "${pc}" "${WORK}/pc-drive" --recovery-key --json)
expect_text("pass: backup with the recovery key" "\"files_copied\":1")
unset(ENV{BRODALF_RECOVERY_KEY})

set(ENV{BRODALF_PASSPHRASE} "first passphrase")
run(0 "pass: encrypt the catalog file" encrypt-catalog "${pc}" on)
unset(ENV{BRODALF_PASSPHRASE})
run(1 "pass: open the encrypted catalog with nothing at hand" status "${pc}")
set(ENV{BRODALF_RECOVERY_KEY} "${key}")
run(0 "pass: open it with the recovery key" status "${pc}" --recovery-key)
set(ENV{BRODALF_RECOVERY_KEY} "AAAAA-BBBBB-CCCCC-DDDDD-EEEEE-FFFFF")
run(1 "pass: a wrong recovery key" status "${pc}" --recovery-key)
# A forgotten passphrase: a new one, with the recovery key.
set(ENV{BRODALF_RECOVERY_KEY} "${key}")
set(ENV{BRODALF_NEW_PASSPHRASE} "second passphrase")
run(0 "pass: a new passphrase with the recovery key" passphrase "${pc}" --recovery-key)
unset(ENV{BRODALF_NEW_PASSPHRASE})
unset(ENV{BRODALF_RECOVERY_KEY})
set(ENV{BRODALF_PASSPHRASE} "second passphrase")
run(0 "pass: open with the new passphrase" status "${pc}")
# UX review 3: the catalog file is encrypted now, so a new recovery key is
# kept in it, and the sheet can be written again with that same key.
run(0 "pass: a recovery key kept in the encrypted catalog" recovery-key "${pc}" --json --yes)
string(REGEX MATCH "\"recovery_key\":\"([A-Z0-9-]+)\"" found "${OUT}")
set(kept_key "${CMAKE_MATCH_1}")
run(0 "pass: the sheet again" sheet "${pc}" "${WORK}/pc-sheet.html")
expect_text("pass: the sheet again" "the same key as before")
file(READ "${WORK}/pc-sheet.html" sheet_text)
if(NOT kept_key OR NOT sheet_text MATCHES "${kept_key}")
    fail_check("the sheet written again does not carry the kept recovery key ${kept_key}")
endif()
# Turned off, the plain file keeps no key: the sheet has none.
run(0 "pass: the catalog file no longer encrypted" encrypt-catalog "${pc}" off)
run(0 "pass: the sheet from a plain catalog" sheet "${pc}" "${WORK}/pc-sheet2.html" --json)
expect_text("pass: the sheet from a plain catalog" "\"recovery_key_on_sheet\":false")
file(READ "${WORK}/pc-sheet2.html" sheet_text)
if(sheet_text MATCHES "${kept_key}")
    fail_check("a plain catalog put its recovery key on the sheet")
endif()
unset(ENV{BRODALF_PASSPHRASE})

# An encrypted drive and no recovery key: status says what that means.
file(WRITE "${WORK}/nk-src/a.txt" "a")
file(MAKE_DIRECTORY "${WORK}/nk-drive")
run(0 "no key: new catalog" new "${WORK}/nk.brodalf" "${WORK}/nk-src")
set(ENV{BRODALF_NEW_PASSPHRASE} "a passphrase here")
run(0 "no key: passphrase" passphrase "${WORK}/nk.brodalf")
unset(ENV{BRODALF_NEW_PASSPHRASE})
set(ENV{BRODALF_PASSPHRASE} "a passphrase here")
run(0 "no key: encrypted drive" drive "${WORK}/nk.brodalf" "${WORK}/nk-drive" Red --encrypt)
run(0 "no key: status warns" status "${WORK}/nk.brodalf")
expect_text("no key: status warns" "a drive is encrypted and there is no recovery key yet")
run(0 "no key: make one" recovery-key "${WORK}/nk.brodalf")
run(0 "no key: status no longer warns" status "${WORK}/nk.brodalf")
if(OUT MATCHES "no recovery key yet")
    fail_check("status still warns once a recovery key is made\n${OUT}")
endif()
unset(ENV{BRODALF_PASSPHRASE})

# ---- Recover: every copy, newest first, on every drive ----------------------
# E holds the older copies, F the newest; F's are all damaged.
run(0 "recover: backup to E" backup "${cat}" "${WORK}/E")
run(0 "recover: backup to F" backup "${cat}" "${WORK}/F" --accept-changes)
file(GLOB f_copies "${WORK}/F/BRODALF/*/catalog-r*.brodalf")
foreach(c ${f_copies})
    file(WRITE "${c}" "damaged")
endforeach()
# 0.14.0: tried only F's newest copy, failed, and left a damaged file there.
run(0 "recover: falls back to E" recover "${WORK}/F" "${WORK}/E" "${WORK}/recovered.brodalf")
expect_text("recover: falls back to E" "trying an older copy")
run(0 "recover: the recovered catalog opens" roots "${WORK}/recovered.brodalf")
file(GLOB e_copies "${WORK}/E/BRODALF/*/catalog-r*.brodalf")
foreach(c ${e_copies})
    file(WRITE "${c}" "damaged")
endforeach()
run(1 "recover: no copy opens" recover "${WORK}/F" "${WORK}/E" "${WORK}/recovered2.brodalf")
if(EXISTS "${WORK}/recovered2.brodalf")
    fail_check("a failed recover left a file where the new catalog was to go")
endif()

# C5: widening a root. The folder that holds a root is refused with a hint;
# with --take-in the root becomes part of it and nothing is copied again.
file(WRITE "${WORK}/wide/U/Pictures/a.jpg" "picture")
file(WRITE "${WORK}/wide/U/b.txt" "letter")
file(MAKE_DIRECTORY "${WORK}/wide/drive")
run(0 "widen: new" new "${WORK}/wide/db.brodalf" "${WORK}/wide/U/Pictures")
run(0 "widen: scan" scan "${WORK}/wide/db.brodalf")
run(0 "widen: drive" drive "${WORK}/wide/db.brodalf" "${WORK}/wide/drive" Wide)
run(0 "widen: first backup" backup "${WORK}/wide/db.brodalf" "${WORK}/wide/drive")
run(1 "widen: refused without --take-in" add "${WORK}/wide/db.brodalf" "${WORK}/wide/U")
expect_text("widen: refused without --take-in" "--take-in")
run(0 "widen: --take-in" add "${WORK}/wide/db.brodalf" "${WORK}/wide/U" --take-in)
expect_text("widen: --take-in" "nothing is copied again")
run(0 "widen: scan again" scan "${WORK}/wide/db.brodalf")
run(0 "widen: backup copies only the new file" backup "${WORK}/wide/db.brodalf" "${WORK}/wide/drive")
expect_text("widen: backup copies only the new file" "1 copied")

# Commands that only read, given a drive, do not save the database: what
# plugging the drive in read off it (where it is, its free space) is read
# again next time.
set(wdb "${WORK}/wide/db.brodalf")
set(wdrive "${WORK}/wide/drive")
file(SHA256 "${wdb}" saved)
run(0 "read only: tree" tree "${wdb}" --drive "${wdrive}")
run(0 "read only: search" search "${wdb}" b.txt --drive "${wdrive}")
expect_text("read only: search" "b.txt")
run(0 "read only: versions" versions "${wdb}" U b.txt --drive "${wdrive}")
run(0 "read only: restore-plan" restore-plan "${wdb}" --drive "${wdrive}")
run(0 "read only: preview" preview "${wdb}" "${wdrive}")
file(SHA256 "${wdb}" after)
if(NOT after STREQUAL saved)
    fail_check("a command that only reads saved the database")
endif()
run(0 "read only: status" status "${wdb}")
expect_text("read only: status" "Wide")
file(COPY "${wdrive}/" DESTINATION "${WORK}/wide/clone")
# (What a check makes of it: the clone block of tests/r1_e2_drives.py.)
run(0 "read only: a clone plugged in too" tree "${wdb}" --drive "${wdrive}" --drive "${WORK}/wide/clone")
expect_text("read only: a clone plugged in too" "most likely a copy")
file(SHA256 "${wdb}" after)
# What was found of what counts is kept, also by a command that only looks:
# the next one finds the clone unplugged, and is to say the same.
if(after STREQUAL saved)
    fail_check("a command that only looks forgot that the drive has a clone")
endif()
file(REMOVE_RECURSE "${WORK}/wide/clone")
run(0 "read only: the clone unplugged" status "${wdb}")
expect_text("read only: the clone unplugged" "until a check")

file(REMOVE_RECURSE "${WORK}")
if(failures GREATER 0)
    message(FATAL_ERROR "${failures} command-line flow check(s) failed")
endif()
