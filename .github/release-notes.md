Run the installer (`brodalf-v0.16.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**What is new in this build has not been tried by a person on a real Windows PC yet.** It was built and tested on Linux and by Windows CI. Not tried yet: the power cut or a drive pulled in the middle of a backup or a restore, to an NTFS drive and to a FAT32 or exFAT stick; a real USB stick and an internal disk, for the speed; a drive locked by BitLocker; files Windows encrypts (EFS); sparse files on NTFS; the drive test on a real stick; and a database of 100,000 files or more in the window. Please try it on a test folder first.

This build is much faster, above all on Windows, and fixes what a review of 0.15.0 found. Everything settled before still holds: nothing on a backup drive is ever overwritten, moved or deleted, except the drive test's own test files; nothing starts by itself except the scan when a database opens.

**Faster**
On GitHub's Windows runner, with Defender on, for 20,000 small files:
- A backup takes 24 s instead of 167 s, and a restore 23 s instead of 164 s. Each group of up to 256 files (or 64 MB) now goes to the disk with one flush, instead of every file waiting on the disk alone, and no file takes its name before its data is on the disk.
- A first scan takes 0.9 s instead of 13 s, a scan that finds nothing changed 0.1 s instead of 7 s, and a scan after a folder is moved 0.3 s instead of 9 s.
- A check of the drive takes 2.3 s instead of 12 s.
- On Linux the whole run is 4x faster. The numbers, and what made each step slow, are in the README's Speed section.

**Big databases**
- On a database of 20,000 files a backup spent 74 s working out what to copy before it copied anything; it now takes 7 s, and 100,000 files grow in step.
- Opening a folder with 1,000 subfolders on a 100,000-file database took 30 s; it now takes under a second.
- The window no longer freezes while it works out what a backup would copy.

**Copies and drives**
- Copies written but not read back yet are shown striped, in a lighter shade, in the full-copy bars.
- A drive test finds drives that hold less than they say. It is offered when a whole drive is set up and in each drive's menu, never starts by itself, and removes its own test files.
- A drive locked by BitLocker is said to be locked, never taken for a wiped or new disk, and is read once you unlock it.
- Another copy of the database on a drive is noticed whatever its number, and you are offered to recover from it or keep the open one.
- BRODALF itself goes on every drive with the database copy, and a `checksums-r<number>.txt` beside each list lets you check plain copies with `b3sum --check`, without BRODALF.
- The room kept free on a drive also covers the lists, BRODALF itself and other databases' copies.
- A damaged database is not copied to drives, and recovering skips damaged copies.
- A new recovery key replaces the old one only once its sheet is written.
- Two files whose names differ only in letter case (from a WSL or network folder) no longer share one half-written copy on the drive.

**What is backed up**
- The backup roots' empty folders are made on the drive.
- Files with large holes keep them on NTFS drives.
- Files Windows encrypts (EFS) are noted, and the reason is given when they cannot be read.
- New default skip lines reach skip lists saved before them.
- What the last scan found (cloud files changed elsewhere, the disk each root is on, files that changed while copied) is kept in the database, so the command line counts the same as the window.
- A root waiting for its disk stays waiting and is never pointed at another folder.

**Restoring**
- A restore that cannot write a file says why (the disk is full, read-only or refused it) and stops when the disk is full or read-only, instead of blaming the backup copy.

**The command line**
- `scan`, `need` and `at-risk` exit 2 when something is left out: cloud files changed on another device, links that lead outside the backup roots, or a root that never finished a scan.
- Two drives that share a name: a command that changes a drive lists each one with its ID, and `--id` says which.
- `leftovers` lists the half-written files a stopped copy left on a drive, and removes them with `--remove` (only BRODALF's own, and only those older than an hour).
- `old-versions` lists the files whose older versions take the most space.
- `drive-test` tests a drive, and `status` and `sets` show copies read back apart from copies only written.

**The window**
- The questions are dark in dark mode, and the list in the "back up to every drive" question no longer indents its first line.
- German and Spanish cover the new window text.

**Testing**
- CI now times a scan, a backup, a check and a restore of 20,000 small files and 1 GB of big ones on every push, on Linux and Windows, and on Windows also profiles where the time goes. A test builds a 100,000-file database and fails if any step over the whole database takes more than 10 s.

0.16.0 opens databases made by 0.15.0 and older, and 0.15.0 can still open them afterwards: new facts go in new tables, and the database format number is unchanged.

`brodalf-cli.exe` is the command-line version; run it with no arguments for help.
