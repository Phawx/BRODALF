Run the installer (`brodalf-v0.26.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC or on real USB drives yet.** It was built and tested on Linux, by Windows CI (where a test run drives the window app as a person would), and partly under Wine. Please try it on a test folder first.

This build fixes all 92 findings of an independent review of 0.25.0 (6 high, 21 medium, 65 low). Each fix has a test that fails on 0.25.0. Everything settled before still holds: nothing on a backup drive is ever overwritten or deleted, except the drive test's own test files and BRODALF's own half-written files; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**Which disk a drive is on**
- A disk that names no serial number is told apart by its partition table's own ID (the MBR signature or GPT disk GUID) and its size, so two partitions of it count as one place even if they were never plugged in together.
- A drive on the same disk as your backup roots no longer counts as a copy when that disk names no serial number, and the drive test is refused there.
- `drive --wiped` and `--same` refuse a disk whose serial number or size is not the drive's, or that holds another drive's copies, and say what differs. An ID file older than the drive's latest setup is never taken for the drive.
- Marking a drive lost names the drives on the same disk and offers to mark them too; until then they are pointed out in `drives`, `need`, `at-risk` and the window app.
- The window app asks "Is this disk your drive below, wiped?" before asking for a name, defaults to the matching drive, and shows a wipe as a wipe, not as bad copies.
- A drive on the same disk as another drive is left out of "every drive" and the main button, and Next backup says its copies add nothing and greys its button.

**Files you left out**
- After `root-move` any number of folders up, skip lines follow. If the files can't be found in the new folder, the root is held, said everywhere (`need`, `at-risk`, the window app), and not backed up until it is pointed at the right folder.
- A left-out file stays left out however many times it, or its folder, is renamed.
- `skip --set` refuses a list over 16 KB with its size, instead of cutting it. Every `skip --add` is kept.
- `add --take-in` writes one `/Folder/**/name` line, so it leaves out no more than the root's own rule did.

**The recovery key and encryption**
- A recovery sheet saved inside a backup root, on a drive or on an extra place gets a question, whatever path or drive letter you use. `--yes` no longer answers it; `--key-in-backups` does.
- "Your backups are encrypted" is said only when something is; otherwise "nothing is encrypted yet".
- A file moved into an encrypted folder gets its encrypted copy.
- `recover` with an old passphrase no longer falls back silently to an older database copy: it stops and gives the command to take the older copy anyway.
- Changing the passphrase or recovery key says plainly that the old one still opens copies made from now on too (the key of the files does not change).

**Mass changes and restore**
- `restore --changed` also brings back files of an earlier, smaller burst, and names them. The 25% guard with its 50-file minimum is unchanged, and the README now says what it counts.
- A mass change refused for one drive is held for that drive.
- `restore --before` puts files where they were at that time and says when it gives an older version.
- `restore-version` names an unplugged drive, and says when no drive holds the version.
- "Put the good copy back" restores and checks the good copy before setting the damaged file aside; if that fails, the damaged file is left where it was.

**Room on drives and extra places**
- A drive with no room past what is kept free helps no file, not even an empty one, in `need`, `at-risk` and the window app.
- BRODALF's own program goes to an extra place only while it fits under the limit, and to a drive only when something fits there.
- A root emptied and refilled can be accepted with `scan --gone ROOT`.

**The window app:** the full-copy bars stay at the default size; the verdict and the end panel wrap instead of cutting; "no copy of their current version" where older versions exist; "too small", not "full"; the extra-place limit is kept to the byte; versions show their own modified time; the recovery sheet uses German and Spanish number formats; several translations made consistent.

**Hints that run as printed:** every hint printed after `pending`, `check`, `verify`, a kill mid-backup or a cut job is a command that works as printed. `passphrase --drive` and `recovery-key --drive` exit 4 for an unplugged drive.

**Changes for scripts:** new flag `--key-in-backups`; `recover` exits 1 with kind `newer_passphrase`; `need`/`at-risk` exit 2 while a root is held (`roots_held`); new JSON fields include `mass_change`, `skip_lines_away`, `files_only_plain`, `plain_copies_on`, `drives_not_counting`, `scripts_need_passphrase`, `plain_copies_to`, `there_is_link`, `files_older_version`.

**Database:** two new columns (`media.setup_ms`, `media_hardware.disk_id`), added when an older database opens. 0.25.0 can still open a database this build used, but would again accept an out-of-date drive ID file.

**Known limits:** a sector-by-sector copy of a partitioned disk with no serial number is taken for the original when each is plugged in alone (their copies count once, never twice). Setting a drive up again with `--same` is refused when its serial number or size reads differently, for example in a new USB enclosure: set it up as a new drive then.

German and Spanish for the new texts are machine-translated and have not been checked by a speaker.
