**Databases made with 0.28.0 or earlier do not open in this version.** BRODALF says so and leaves the old file as it was. To move on, make a new database and back up again: your drives keep the old backups untouched, beside the new ones, so a drive needs room for both. The files in an old backup that is not encrypted can be copied back with Explorer; for the rest, keep the version that made it ([0.28.0](https://github.com/Phawx/BRODALF/releases/tag/v0.28.0) for its own databases), which still opens it. Until 1.0, later versions may ask for this again.

**Install:** run `brodalf-v0.29.0-windows-x64-setup.exe`. It needs no administrator rights, adds BRODALF to the Start menu and opens `.brodalf` files with it. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**How it was tested:** on Linux and on GitHub's Windows machines, with virtual disks that were pulled out, filled up and cut off mid-write, and with thousands of made-up histories compared file by file. Independent reviewers looked at each round of fixes. What the last of them found most serious is fixed too, and has tests of its own. It has not been tried on real USB drives, so keep a second backup.

This version is about getting your files back. It fixes the serious faults that reviews of 0.28.0 and of these fixes found.

**Restoring**
- A backup that was cut off (the drive pulled out, the PC stopped) no longer hides the files it had already copied. After the PC is lost they come back, also from encrypted drives.
- **Restore everything** brings everything, and a restore that leaves files out says how many.
- Folders that you skip now come back too when they were backed up before, and BRODALF says since when they were skipped.
- On a new PC, an older version never replaces a newer one, and nothing is called changed that was only missing.
- Copies that were once called damaged or lost are tried again before BRODALF gives them up.
- If you recover from the older of two drives, `recover` and `restore` name the other one, which may hold newer files.

**Drives**
- A drive that was wiped, or whose BRODALF folder was deleted or moved, is noticed under any drive letter and stops counting. If the folder was only moved, BRODALF says where it is and where to put it back.
- Before each backup, the names and sizes on the drive are compared with the database, so files that are gone are copied again.
- Two alike disks used one after the other, such as sticks of one make or disks in one dock, are told apart. Where BRODALF cannot tell, it asks, and it does not count copies that it is not sure of.
- A disk that was emptied and set up under another name never counts twice, also after a lost PC.
- If you copy a drive to a new one, BRODALF remembers the old one and says which files only it has.
- A drive with read errors is called that, not hit by ransomware.

**Backing up**
- **Back up** in the window looks for changes first.
- Another disk that got the letter of a folder you back up is noticed, and the folder is found again under any letter.
- On exFAT and FAT32 disks, where a change can keep a file's size and date, scans read all files again in turns.

**Many files changed at once**
- Encrypted files are recognised also when they got new names, or were changed only in small pieces, and **as before the change** brings the good versions.
- The warning ends by itself once your files are back. In made-up stories of ordinary use it came less than half as often as before.

**Known limits**
- When one drive is lost, a restore asks for it, but does not say that another drive has an older version of the file.
- After a lost PC, a drive that you had marked lost can count again until you back up to its replacement.
- On a new PC, a restore to an earlier date into the old folder is undone if you then use **Bring them up to date**.
- On a new PC, a newer drive that the older one does not know, and whose BRODALF folder was moved, is called no backup drive. Use `recover` on it before you set it up as new.
- After a lost PC, two disks in a dock that gives both one serial number may be called one disk until each was plugged in again, or both at once.
- A file that you edit directly on the backup drive is called damaged. It stays there.
- One or two files that ransomware hit before a backup can come back encrypted without being named. The good versions stay on the drive.
- On a FAT or exFAT disk, a changed file that keeps its size and date is found only when its turn to be read comes, or by `scan --bitrot`.

German and Spanish are machine-translated and have not been checked by a speaker.
