Run the installer (`brodalf-v0.18.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC or on real USB drives yet.** It was built and tested on Linux and by Windows CI. No power was really cut anywhere: on Linux, and on Windows on virtual NTFS, ReFS, FAT32 and exFAT disks, the tests record every change and flush BRODALF makes and check each state a power cut could have left, as a model of each file system says it may. Please try it on a test folder first.

This build is about power cuts, crashes and saves that fail. BRODALF now says when a job was cut short, finishes a save that was cut short, tells a damaged file from a missing one, saves each decision before it says it is done, and touches nothing it did not make on a drive Windows says needs a check. Everything settled before still holds: nothing on a backup drive is ever overwritten, moved or deleted, except the drive test's own test files; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**After a power cut or a crash**
- A job cut short (a backup, restore, check, drive test or compression) is said when the database next opens, in the window and on the command line, with the step that makes sure of what it did: read back what a backup wrote, check the drive, test it again or continue the restore. Nothing starts by itself. A file `<database>.job` beside the database records which jobs are running.
- A database save cut short is finished when the database opens, and said once. A database file that is damaged or cut short leads to recovering it from the copies on the drives, and recovery goes on to the next older copy when one is damaged inside.
- A restore is saved as the one that waits before it starts, so after a cut it can be continued.
- A drive whose ID file was cut short or damaged is said to be damaged, not taken for another database's drive or for a wiped disk. On a yes, the damaged file is moved aside as `BRODALF.media.damaged` (kept, never deleted) and the drive is set up again as itself, its copies still counting and each to be read back (`drive ... --same NAME` on the command line).
- A copy found on a drive under its half-written name, whose contents match, is put in place instead of being marked missing.

**Drives that need a check**
- When Windows marks a drive as not closed properly (a stick pulled out, a power cut), BRODALF says so in the warnings and on the command line, and on that drive removes, replaces or cuts short nothing it did not make in this run. A database saved onto such a drive sets the old file aside as `.kept1`, `.kept2` and so on; the next save, once the drive is checked, removes them.
- A disk that says its write cache is on and cannot be written out gets a warning.

**Saves**
- A save that fails says plainly that nothing is saved yet and offers to try again; it is never called "kept". A save the disk did not confirm is said as that, not as failed or done.
- Marking a drive lost or broken, a failed drive test, encrypting a folder and stopping a backup root are saved before the window says they are done, and a shutdown while the question is up saves nothing.
- A new passphrase, recovery key or file encryption whose save fails is taken back whole. A recovery sheet is written whole beside its place, then renamed into it, and never written over one already there.
- BRODALF and a database are saved before they close, and stay open if that fails. On the command line, a change is saved before it is said, and Ctrl+Break, closing the console, signing out and shutting down stop a job between files as Ctrl+C does.

**Flushing on Windows**
- On FAT32 and exFAT drives, copies found in folders an earlier run made count only after the volume is flushed whole. How each kind of volume is flushed is told from its handle, and the light flush (data without the disk's cache) is used only on NTFS on a disk of this PC.
- Compression flushes each file it changed, makes the changed copies due for a check, and stops if the drive is pulled out.
- The drive test saves the database before its test files change, and test data gone from the drive is no failure: testing it again is offered.

**The window**
- Plugging in a disk BRODALF does not know asks "Use this drive for backups?" once, not twice.
- A restore whose only file left was in the way no longer says it "needs these drives: (none)"; it says it needs no drive and which files are left alone.
- Copies of files in use that a BRODALF cut short left in the temporary folder are offered for removal.
- German and Spanish for the new messages.

**Tests**
- The power-cut test on Linux now covers 19 commands, a drive that ignores flushes, and a second cut. A new one on Windows CI records what `brodalf-cli.exe` does on NTFS, ReFS, FAT32 and exFAT virtual disks and checks the states a cut could leave there. A release is published only when the long runs of both passed on its commit.

0.18.0 opens databases made by 0.17.0 and older, and drives backed up by them carry on. The database format is unchanged, and 0.17.0 can still open a database 0.18.0 saved: 0.17.0's command line was seen scanning, checking and backing up one, and 0.18.0 then restoring every file as it was.

`brodalf-cli.exe` is the command-line version; run it with no arguments for help.
