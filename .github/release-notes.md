Run the installer (`brodalf-v0.25.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC or on real USB drives yet.** It was built and tested on Linux and by Windows CI, where a test run drives the window app as a person would. The window-app changes in this build were checked by building them, by tests that read the app's source and by that CI run, not under Wine. Please try it on a test folder first.

This build fixes the 50 findings that a check of 0.24.0's fixes found had held only in part (48) or not at all (2). Each fix has a test that fails on 0.24.0. Everything settled before still holds: nothing on a backup drive is ever overwritten or deleted, except the drive test's own test files and BRODALF's own half-written files, and the only thing ever moved is a damaged copy, set aside whole; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**Moves, renames and per-folder settings**
- After `root-move` one folder up or down, every per-path setting follows the files: skip lines at the root's top, lines for a folder that holds only left-out files, stars and encrypted folders. What falls outside the new root is set aside, said, and comes back if the root is moved back.
- A left-out file or folder renamed, or a folder above it that holds only left-out files, stays left out, or the scan says so. A renamed folder of empty files is one move, whatever order the scan meets them in.
- A path that changed kind (file to folder) does not count toward the emptied-root guard.
- A file keeps its earlier names (its first one and the latest 31), so `versions`, `search` and `restore --path` find it after more than one move.
- A root whose folder, or a folder above it, was renamed on a disk that is there is named with `root-move`, instead of waiting for the disk.
- A star that matches nothing is named in `places`, in the backup to a place (exit 2) and in the window app.
- A file left out by a skip rule is shown as left out, not deleted, in the Files tab too.

**Drives and the database copy**
- `recover` takes the later-saved line of a database and names the other one, also when the only drive plugged in holds an encrypted copy.
- Two volumes of one disk that names no model or serial are told apart by their parent disk, also under LVM, LUKS and RAID.
- A database copy, or its list of newest copies, cut short stays named with that drive until a backup to it, also after other changing commands.
- `recover` stops at once when the folder it recovers into has no room.
- A backup makes its lists on the drive when the temporary folder has no room.
- A drive's folder renamed by hand, under any name, is read for its real database ID and is not taken for another database or a wiped drive; `need` names a plugged-in drive with a damaged ID file as plugged in, with the fix.
- A drive or extra place cannot be another drive's BRODALF folder itself.
- A drive plugged in at two folders names the folder it was on before as seen first.
- A drive that failed its drive test is marked in `deleted` and in the window app.

**Restore**
- `restore --before` brings back the files deleted in the change too.
- `restore --changed` takes a file back past an earlier, smaller burst of the same change, keeps what that burst wrote as an older version, and says so.
- Which earlier version was current last no longer depends on which drive is plugged in first.
- A restore into a link that leads into a backup root or a drive warns as a restore into the root does.
- A file only on a drive marked broken reads the same in `restore`, `tree` and `deleted`; a damaged newest copy is told apart from one never backed up.
- `recover` says to check each drive also when it opens the newest copy.
- A folder where a restored file must go is named as a folder.

**Cut-short jobs and failed writes**
- A check cut short by an unplug says to run the check again.
- A database file that will not be replaced is said with its cause, with no error report.
- A root left as an empty folder by an unplug is said once, as a gone root.
- `preview`, the Back up menu and the cards count the room half-written files take.
- The backup's progress leaves out files that fit no drive, also with several drives, and Stop says what is not copied yet.
- A recovery sheet's leftover temporary file goes once a sheet with that key is saved under any name, and is never backed up. The first encrypted drive or extra place asks for the recovery sheet once it is set up, so the sheet lists it.

**The window**
- The window's least height is what the tabs' lists need in the language shown, so German and Spanish keep three rows.
- The recovery sheet's Save dialog opens outside every backup root, also when Documents is one.
- With no database open, View's tab items are greyed and Ctrl+Tab and Ctrl+1 to 6 do nothing.
- Every count has its own singular and plural; an extra place is not called a drive; the German extra-place label and the "Same disk as" chip fit.
- The Back up menu and Next backup tab do not call a drive up to date while a root waits for its disk, and say why nothing goes to an extra place; an extra place where no starred file fits gets no database copy.
- The header, `status` and `need` name a stopped root's files where the counts leave them out.

**Hints that run as printed:** a typed drive name holding `"`, `` ` `` or `$` gets no command, only the reason; `passphrase --recovery-key` no longer prints a hint to run itself; on Windows a drive root is quoted so cmd takes it; `compress`, `wait` and `encrypt-database` name a wrong word where on or off goes; `deleted-ack` of a folder marks each deleted file under it.

**Changes for scripts:** a backup to an extra place exits 2 when a star matches nothing (`stars_lost` in `places --json`); `need --json` has `drives_copy_behind`; search JSON has `left_out`.

**Known limits:** a file left out by a skip line and renamed before any scan has seen it is warned about (exit 2) but still backed up; a drive on the same disk as your files, when that disk names no model or serial, is not yet told apart on macOS or when its disk cannot be read.

German and Spanish for the new texts are machine-translated and have not been checked by a speaker.

0.25.0 opens databases made by 0.24.0 and older. It adds a column, a table and a few settings, which 0.24.0 ignores: on Linux, 0.24.0's command line was seen scanning, backing up, searching and restoring a database 0.25.0 had used, and 0.25.0 then going on with it.

`brodalf-cli.exe` is the command-line version; run it with no arguments for its main commands, or `brodalf-cli help` for all of them.
