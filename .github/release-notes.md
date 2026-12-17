Run the installer (`brodalf-v0.24.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC or on real USB drives yet.** It was built and tested on Linux and by Windows CI, where a test run drives the window app as a person would. Many window-app changes were checked only by building them or by running the app under Wine. Please try it on a test folder first.

This build fixes what one full review pass of 0.23.0 found: 235 findings, of which 233 are fixed in full and 2 are fixed as far as the owner decided (listed at the end). Everything settled before still holds: nothing on a backup drive is ever overwritten or deleted, except the drive test's own test files and BRODALF's own half-written files, and the only thing ever moved is a damaged copy, set aside whole; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**Drives: which drive is which**
- A drive is told apart by its disk as well as its volume, so a wiped or re-formatted disk, a clone plugged in beside the drive, a drive found at another folder and a setup that was cut short are each named and handled, and nothing is changed until it is clear which drive it is. `--wiped` is refused while the drive's ID file or its copies are still on the disk.
- A folder cannot be a backup root if it is, holds or sits inside a backup drive or an extra place, and a drive cannot sit inside BRODALF's own folder on another drive.
- Letters compare equal however they are stored (Latin, Greek, Cyrillic, Korean and other scripts), in drive names, file lookups and skip rules.
- The drive test is not offered on the disk that holds your files or on a RAM disk (`drive-test ... --anyway` runs it all the same), and a drive that takes no test data is reported as read-only or write-protected, not as failed.

**Counting copies and room**
- A copy on a drive that sits on the same disk as a file's backup root does not count for that file, root by root.
- `need`, `preview`, `pending` and the window's best-drive button weigh each drive in the order a backup fills it, read its free space at the time, never pick a RAM disk, and say when nothing fits because the room left is too small for any file.
- An extra place no longer keeps the `reserve_mb` setting free; it keeps room only for BRODALF's own files there. A database copy is not written past a place's size limit, and starred files that do not fit a place are said not to.
- Files the scan could not read (in use, or no permission) count as never backed up, and `backup` and `pending` list them.
- A drive that failed its drive test is left out of a backup with its reason, and the other drives are still backed up.
- `pending` marks each file the next backup will not copy (too big for any drive, or over a place's limit).

**Moves, renames and per-folder settings**
- A star, an encrypted folder or a skip rule moves with its files when they move. A file that turned into a folder, a root that turned into a link and a root whose disk is there but whose folder is gone are each reported, with nothing marked deleted.
- `versions`, `search` and `restore --path` find a file by the name it had before its last move, and show when it moved. A stopped root shows when it was stopped.
- A file renamed since the last backup restores from a copy of the same contents.
- Adding a folder inside, or holding, a stopped backup root is refused.

**Cut-short jobs and failed writes**
- A save that fails says why (disk full, read-only, no permission). A database whose folder cannot be written opens read-only.
- Ctrl+C or an unplugged drive during a backup, check, verify or restore gives counts per drive, and the next command says the job was cut short. A backup short of room removes BRODALF's own half-written files and reads the room again.
- A restore into very deep folders on Windows now confirms its writes.

**Encryption and the recovery key**
- Saving a recovery sheet never replaces a file already there. A recovery key whose making was cut off is made again, and the sheet says so.
- A check that cannot read encrypted copies, as no passphrase was given, is recorded as such and exits 2.
- After a new passphrase, the drives plugged in get a database copy under it, and the window names the drives that were not plugged in.

**Restore**
- Restore writes nothing through a link or junction inside the folder chosen.
- Files with no good copy left are counted apart from files never backed up. Restore names a drive with a good older version. A database made by 0.22.0 learns from a drive's database copies which version was current last.
- The tree and search count only the version a restore would give.
- A file the disk did not confirm after a restore is said to be back but not confirmed.
- Put the good copy back keeps the damaged file beside it as "name (damaged YYYY-MM-DD).ext".
- After many files changed at once, `restore --changed` and `restore --before "YYYY-MM-DD HH:MM"` bring back what was there before, and the window's warning opens a review of the changed files.
- A deleted file no drive ever held is left out of `restore --deleted`.
- Deleted files has a Back it up again button that takes away the skip rule that left a file out.

**The window**
- Drive cards, tooltips and the Local backups list say when a drive's copies do not count and why (same disk, failed or waiting drive test, failing health, read-only, full), and a backup that left drives out ends in amber naming them.
- The verdict names a root that waits, is held, was not scanned or was not found, with Scan now.
- The Files tab shows more rows at the smallest window size; menus grey out what a lost or broken drive cannot do; renaming a drive to another drive's name says so and keeps the dialog open; Save and scan with no edit does nothing.
- Lists on Starred files, Encryption and Restore keep three rows at the smallest window size (now 730 pixels high, or the screen's height if smaller); long texts fold, with a tooltip.
- Buttons and labels fit their German and Spanish text.
- Several roots on one unplugged disk are asked about in one dialog, and "cannot be found" goes as soon as the disk is plugged in.
- The summary and log count files the scan could not read; a place limit below what it uses is said; Damaged files and place details speak of an extra place in its own words.
- READ ME.txt and the recovery sheet follow the window app's language.
- Many texts, plurals and German and Spanish labels are fixed.

**Changes for scripts:** `export` needs `--replace` to write over a file; `sheet` takes `--yes`; `check` and `verify` exit 2 when encrypted copies were left unread; `preview`, `need`, `at-risk` and `restore-plan` exit 1 on a wrong `BRODALF_PASSPHRASE`; `scan` and `backup` exit 2 when files could not be read or a star or encryption setting was lost; `backup --plugged` exits 2 for a BRODALF folder it cannot tell which drive it is; `target` takes one number (places always equal copies); a place limit of 0 is refused; new `restore --changed`, `restore --before`, `drive-test --anyway`; scan JSON has `settings_moved` and `settings_lost`; restore JSON has `files_no_good_copy`; search JSON has `older_version_on`.

**Left as decided:** the mass-change warning still counts a newly left-out file among the deleted ones, and a full-copy bar is still one full copy that may be spread over several drives.

German and Spanish for the new texts are machine-translated and have not been checked by a speaker; some button labels may not fit.

0.24.0 opens databases made by 0.23.0 and older. It adds a few columns, which 0.23.0 ignores: on Linux, 0.23.0's command line was seen scanning, checking, setting up a drive and backing up a database 0.24.0 made, and both 0.23.0 and 0.24.0 then restoring every file as it was.

`brodalf-cli.exe` is the command-line version; run it with no arguments for its main commands, or `brodalf-cli help` for all of them.
