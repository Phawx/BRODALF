Run the installer (`brodalf-v0.17.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC yet.** It was built and tested on Linux and by Windows CI. The new power-cut test cut the power only on Linux, in a model of the disk: on Windows, CI checked that the new flushes are made, but no power was cut. Please try it on a test folder first.

This build checks drives about 3x faster, saves the database with much less work, closes two ways a power cut could lose a counted copy, and fixes what a review of how each job runs found. Everything settled before still holds: nothing on a backup drive is ever overwritten, moved or deleted, except the drive test's own test files; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**Two things to know first**
- The database file, and each copy of it on a drive, is 6 to 39% bigger: it is now packed with zstd at level 1 instead of 9, which makes each save about four times faster. A database of 100,000 files is 15.2 MB instead of 14.3 MB; one of 20,000 files 2.9 MB instead of 2.1 MB.
- A backup now writes a new file list beside the database copy on a drive only when what the list says changed. A recovery sheet printed before 0.17.0 still says to open the list with the same number as the newest database copy; from now on, open the one with the highest number that is not above it. A sheet printed by 0.17.0 says so.

**Power cuts**
- A new test cuts the power under BRODALF in a model of the disk (ext4 and FAT) at many points of a first backup, a later backup, a restore, a check, setting up a drive, recovering a database and an encrypted backup, and checks that nothing counted as backed up is lost. CI runs it on every push (in full when the code changed), and a release is published only after its long run passes.
- It found two ways a power cut could lose what a backup had counted, on Linux and macOS only (Windows already writes its renames through). Both are fixed.
- On Windows, a folder a backup or a restore makes new on a FAT32 or exFAT drive is now made to last (the volume is flushed whole, once) before anything in it counts. Before, a power cut could lose copies with their new folder.
- Two drives cloned from one another, which share a serial number, each get their own flush now.
- A long scan saves what it has read every five minutes, so a crash an hour into a first scan no longer loses the hour.

**Fixes**
- A file of yours whose name ends like BRODALF's half-written copies (`.brodalf-tmp`) is never removed by a backup, a restore or Remove leftovers.
- A file backed up between a stopped scan and the next one is no longer taken for a moved file, which dropped the record of its copy.
- On FAT32 and exFAT, a file changed within two seconds of being read is read again at the next scan; before, that change could go unseen.
- Copies a backup finds already on the drive after a crash, and takes as they are, count as read back.
- `backup --shadow-copy` to several drives ignored the shadow copy; one shadow copy now serves them all, and only the files in use are read again afterwards, not every backup root.
- Right after a drive is plugged in, the window app no longer offers one of the database's own drives as a new disk to set up.
- `preview`, `search`, `tree`, `versions` and `restore-plan` no longer save a new revision of the database each time they are given a drive.

**Faster**
On GitHub's runners, 20,000 small files, 0.16.0 and 0.17.0 run one after the other:
- A check of the drive takes 0.7 to 1.4 s on Windows instead of 2.2 to 3.9 s, and 1.1 to 1.8 s on Linux instead of 2.9 to 6.1 s: it reads up to four copies back at once.
- A first scan takes 0.7 to 1.2 s on Windows instead of 0.9 to 1.7 s.
- Backing up and restoring small files on Windows take what they took in 0.16.0 (about 25 s): the runner's disk is the limit there. Copying several files at once was tried and left out, as it gained nothing.

On Linux in memory, so that the disk is not what is timed:
- Saving the database of 100,000 files takes 0.24 s instead of 0.72 s, and a backup of 20,000 small files 0.95 s instead of 1.9 s.
- On a database of 100,000 files, a restore with every drive away takes about 1 s instead of 11 minutes.

In the window app, a scan that found nothing changed is no longer a save of its own, and the full-copy bars, the drive lists, searches and a drive plugged in no longer hold the window up.

**The window**
- A stopped scan is said in the job panel, and a drive due for a check in the warnings, instead of in a box you must close.

0.17.0 opens databases made by 0.16.0 and older, and drives backed up by them carry on. The database format is unchanged, and 0.16.0 can still open a database 0.17.0 saved: 0.16.0's command line was seen scanning, checking and backing up one, and 0.17.0 then carrying on and restoring every file as it was.

`brodalf-cli.exe` is the command-line version; run it with no arguments for help.
