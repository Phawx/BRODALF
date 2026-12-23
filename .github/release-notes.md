**Databases made with 0.27.0 or earlier do not open in this version.** BRODALF says so and leaves the old file as it was. To move on, make a new database and back up again: your drives keep the old backups untouched, beside the new ones, so a drive needs room for both. The files in an old backup that is not encrypted can be copied back with Explorer; for the rest, keep [0.27.0](https://github.com/Phawx/BRODALF/releases/tag/v0.27.0), which still opens its own databases. Until 1.0, later versions may ask for this again.

**Install:** run `brodalf-v0.28.0-windows-x64-setup.exe`. It needs no administrator rights, adds BRODALF to the Start menu and opens `.brodalf` files with it. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**How it was tested:** on Linux and on GitHub's Windows machines, with virtual disks that were pulled out, filled up and cut off mid-write. It has not been tried on real USB drives. Four rounds of independent reviews found 161 problems since 0.27.0. All but part of one small one are fixed; the fixes of the last four have tests of their own, but no new reviewer has looked at them.

**Safer**
- What makes a file safe is worked out in one place, so the window and every command give the same answer.
- BRODALF works in the `.brodalf` file itself, and what it does is on the disk as it is done. A crash or power cut loses at most the last moment, and damage to the file is noticed.
- A changed file that keeps its size and date is no longer missed after its folder moved or its disk got another drive letter.
- After a restore that still waits for another drive, the files not back yet are no longer taken for deleted, and the same restore brings them.
- Before a backup, BRODALF looks whether copies on the drive are gone or were changed there.
- Files replaced all at once, on the PC or on a drive, are called possible ransomware, with the steps to take.
- Copied (cloned), wiped and swapped drives are told apart better, and stop counting until that is settled.
- `restore --before` gives every file as it was on that date, deleted ones included.

**New**
- **Bring in what this drive knows** (`take-in`): two copies of a database that went separate ways become one again.
- **Bring them up to date** (`catch-up`): on a new PC, files older than their last backup are brought up to date, not taken for changed.
- The README starts with how to install BRODALF and make a first backup.

**Faster:** with 200,000 small files on Linux, compared with 0.27.0, scans took about 8 to 23 times less time, backups and restores 2 to 5 times less, and most lists 20 to 200 times less. Copying is held back by the drive.

**Known limits**
- On a FAT or exFAT disk used as a backup root, a changed file that keeps its size and date is found only by a scan that reads every file (`scan --bitrot`). Containers and disk images there are read at every scan.
- Before a backup only a few dozen copies on the drive are looked at, so files deleted or changed on it elsewhere may be noticed late. **Check drive** finds them all.
- After Recover opened an older copy of the database, copies found damaged since count again until the next check. BRODALF says so.
- `catch-up` says that everything is up to date also when the backup roots can't be reached.
- `restore --before` does not name files you had BRODALF forget since (`deleted-forget`).
- With a folder of 50,000 files open, the window's list pauses for about half a second when something changes.
- For a new database, BRODALF may suggest a hidden folder (AppData). You can choose another place.

German and Spanish are machine-translated and have not been checked by a speaker.
