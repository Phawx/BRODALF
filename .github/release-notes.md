Run the installer (`brodalf-v0.22.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC or on real USB drives yet.** It was built and tested on Linux and by Windows CI, where a test run drives the window app as a person would. Please try it on a test folder first.

This build fixes what a critique of 0.21.0's window app and command line found. Everything settled before still holds: nothing on a backup drive is ever overwritten or deleted, except the drive test's own test files, and the only thing ever moved is a damaged copy, set aside whole; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**Extra places**
- An extra place whose starred files are over the size limit you set no longer says "Up to date": its card says how many starred files are over the limit, and so do Next backup, the preview and `places`.
- A backup to an extra place no longer says its copies do not count and to use a drive on another disk. Starred files over the limit are a note ("N starred files are over the limit you set for it, so they were not copied there"), not "the drive is full" or problems.
- The limit now counts BRODALF's own files there too (the database copies, their lists, the program and READ ME.txt) and keeps room for the next database copy. Setting up an extra place says that each backup also puts a copy of the database and of BRODALF there, and that a database copy that is not encrypted names every file in your backup roots.

**The database's copies**
- A drive's or extra place's details (and `drives`, `status` and `places` on the command line) say how many copies of the database are on it and how much space they take, with a warning when its free space nears what is kept free for them. Nothing removes them; removing old ones stays up to you.
- Turning on **Encrypt the database file** lists the drives and extra places that still hold earlier copies that are not encrypted, and how many. Changing the passphrase lists the copies that still open with the earlier passphrase, for good. Neither removes or changes them.

**Drives**
- Setting up a drive no longer asks where it is kept. That stays in a drive's details as a note for you only: two separate drives in the same drawer are two places.
- When nothing fits on a drive (its free space is below what is kept free for the database), the window no longer offers "Back up to" it or ends with a green "Backup finished": it offers Set up a bigger drive..., the card says Nothing fits, and the question when it is plugged in says first that it is too small for BRODALF.
- A drive marked lost or broken that is plugged in again says so on its card and asks whether to count its copies again; the full-copy bars keep each piece with its own drive; a drive with a bad copy shows a red mark in Local backups, not a green check.

**Backing up and restoring**
- The many-files-changed stop counts a changed file only while no drive holds its new contents, so a drive kept away is not stopped by edits already backed up elsewhere. A backup to several drives leaves out only the drives it stops and backs up the rest (exit 2; exit 5 only when it is every drive).
- After a drive is wiped and set up again, the current versions are at their plain paths on it again.
- Command-line progress names the drive and the file, and ends with how far each full copy is.
- `need` says when what is missing is the passphrase, not a drive; restore takes copies that need no passphrase first.
- A damaged file found by a bit-rot scan comes with the command that restores it; a single-file restore in place no longer makes a stray folder. The window says "No damaged files found" after a check, and when it ran.
- A restore that brings a file back as an older version exits 2; each file a full drive could not take says why.

**The command line**
- After recovering with the recovery key, the command it prints for a new passphrase works.
- A drive name that matches no drive says which drive you may mean and exits 1, not "not plugged in" (exit 4).
- Recovering from one database copy file reports its revision and date, not "revision 0, 1970".
- On Linux, folders on one disk count as one copy, and a wiped drive's vanished copies stop counting.
- A renamed folder is one line; `status` after `--wiped` no longer shows the old disk's check; `drive-test write` says there is no room before asking; a passphrase gets three tries on a terminal; sizes are 1024-based everywhere (the 512 MB kept free reads 512 MB); hints are real commands; `deleted --new` says deleted files are still tracked; `--drive` finds the other drives plugged in.

**The window**
- Save dialogs start outside your backup roots; the lists stay usable at 800×600; plurals and "(location: ...)" read right; the Encryption tab says to set a passphrase first; places cannot go above copies in Settings; less cut-off text in German and Spanish; and a few small mismatches in what cards and banners say are fixed.

**Changes for scripts:** a multi-drive `backup` where the many-files-changed stop holds back one drive exits 2, not 5; `restore` exits 2 when files came back as older versions; a drive name that matches no drive exits 1, not 4; starred files over an extra place's limit are in the new `files_over_limit` and `bytes_over_limit` JSON fields, no longer in `files_no_room`; `places`, `drives` and `status` JSON have `own_bytes` and `database_copies` fields; `at-risk` no longer adds "on drives set as kept in the same place" (`same_place` is always false); sizes are 1024-based.

German and Spanish for the new texts are machine-translated and have not been checked by a speaker.

0.22.0 opens databases made by 0.21.0 and older. It adds columns to one table, which 0.21.0 ignores: on Linux, 0.21.0's command line was seen scanning, checking and backing up a database 0.22.0 saved (encrypted, with an encrypted drive and a recovery key), and 0.22.0 then restoring every file as it was and recovering the database from the drive.

`brodalf-cli.exe` is the command-line version; run it with no arguments for its main commands, or `brodalf-cli help` for all of them.
