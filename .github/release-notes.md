Run the installer (`brodalf-v0.27.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC or on real USB drives yet.** It was built and tested on Linux, by Windows CI (where a test run drives the window app as a person would), and partly under Wine. Please try it on a test folder first.

This build fixes all 111 findings of an independent critique of 0.26.0 (5 high, 31 medium, 75 low), 3 fixes of 0.26.0 that held only in part, and what a review of these fixes found. Everything settled before still holds: nothing on a backup drive is ever overwritten or deleted, except the drive test's own test files and BRODALF's own half-written files; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**After updating, more may be shown as not safe than before.** That is most often a file or folder BRODALF could not read, which older versions counted as backed up.

**Files a scan could not read**
- A changed file that is in use, not permitted or only online no longer counts as backed up with its old contents. `need`, `at-risk`, `status`, `restore` and the window app name it, and folders that could not be opened too.
- Online-only cloud files get their own advice instead of "set up another drive".
- Missing or held backup roots are shown wherever BRODALF says how safe your files are.
- A left-out file or folder stays left out when it is renamed, where the line names that one item. A line with a wildcard in the name, like `*.part`, does not follow the new name.

**Backing up and restoring**
- On a full disk, a restore or backup could count files that were cut short as done (also in 0.26.0). They are now named as failed, and the cut files removed.
- File names of 244 to 255 characters are backed up and restored.
- `restore --before` names the files it can't be sure of and exits 2.
- A restore goes on past files with no room, keeps the holes of sparse files, and says when a file comes back as an older version and why.
- **Restore all of these as they were...** in the list of changed files brings back every file of a mass change, deleted ones included.
- The mass-change warning no longer counts files you left out, or deletions from before the last backup. A PC clock that was wrong for a while does not switch it off.

**Drives**
- A drive test that was cut short no longer passes, and a smaller test does not clear a failed one. If you ever stopped a drive test, run it again.
- A drive that looks wiped stops counting until it is set up again. `--wiped` refuses a disk that is not that drive.
- A clone or an older image of a drive stops counting until every copy on it was checked.
- Two drives that may share a disk are named, and `need` and `at-risk` exit 2 until that is settled.
- Marking a drive lost says how many files have no other copy that counts.

**Recovery and encryption**
- Recover opens the copy of the database saved last and names any other line of it. If you recovered twice with 0.26.0, look at the note about another copy on your drives.
- If the newest copy is damaged, every drive is searched, and a copy older than the open database is opened only after a question.
- BRODALF asks for the passphrase when a save needs it, and names the drives that still open with the earlier one.
- `encrypt-database off` says that the kept recovery key goes.

**Speed:** the first scan of a big folder, renamed big folders, `deleted`, `at-risk`, `sets`, `status` and `drives` are much faster with many files.

**The window app:** the headline names everything that is wrong, the most serious first. The full-copy bars are shown per drive. German and Spanish were read through and corrected, numbers and dates are written one way, and cut texts fit.

**Changes for scripts**
- `need`, `at-risk` and `backup` can exit 2 where they exited 0: files or folders not read, a wiped drive, or drives that may share a disk.
- `verify` with nothing due records no check, and exits 2 while damage stands. `drive-test read` exits 2 for a test cut short.
- `export` asks first; use `--yes` in scripts. `backup --json` always prints one array.
- `restore` exits 2 when a file comes back as an older version because no scan could read the newest.
- Drive names can't be only blanks or hold control characters. Impossible dates and empty restore folders are refused.
- JSON output has new fields; none were renamed.

**Database:** only new tables, columns and an index, added when an older database opens. 0.26.0 can still open a database this build used.

**Known limits:** a file put back with its old date before a scan saw the change stays "not sure" for `restore --before`. A drive that an older version wrongly set up as wiped can't be taken back with `--same`. A sector-by-sector copy of a partitioned disk with no serial number is taken for the original when each is plugged in alone.

German and Spanish are machine-translated and have not been checked by a speaker.
