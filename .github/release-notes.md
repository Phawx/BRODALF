This version fixes two serious and four medium faults that a review of 0.29.0 found. They show after a lost PC, or when two PCs use one database. BRODALF could then say that a file has more copies than it has. If you use 0.29.0, please update.

**Databases made with 0.29.0 open in this version.** Those made with 0.28.0 or earlier do not: BRODALF says so and leaves the old file as it was. To move on, make a new database and back up again: your drives keep the old backups untouched, beside the new ones, so a drive needs room for both. [0.28.0](https://github.com/Phawx/BRODALF/releases/tag/v0.28.0) still opens its own databases. Until 1.0, later versions may ask for this again.

**Install:** run `brodalf-v0.29.1-windows-x64-setup.exe`. It needs no administrator rights, adds BRODALF to the Start menu and opens `.brodalf` files with it. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**How it was tested:** on Linux and on GitHub's Windows machines, with virtual disks, and with over 500 made-up histories of lost PCs and of two PCs. No independent reviewer has looked at these fixes yet. It has not been tried on real USB drives, so keep a second backup.

**Fixed**
- A drive that was emptied no longer counts as if it were full after a lost PC. If a newer drive knows it, **Bring in what this drive knows** is offered, also when that drive has no new file.
- A disk that was emptied and set up under another name no longer counts under both names, also when the new PC, or the other PC, never knew the old name.
- A drive that was set up again as itself no longer counts the copies that it held before.
- News that a drive is well again, or was found, is taken over too, so its files are not given up.
- With two PCs, a question that you settled, or a mark that you took back, no longer returns with each exchange.
- With two PCs, the database no longer grows with each exchange when a look-alike disk was met.

What 0.29.0 brought is in [its own notes](https://github.com/Phawx/BRODALF/releases/tag/v0.29.0).

**Known limits**
- When one drive is lost, a restore asks for it, but does not say that another drive has an older version of the file.
- After a lost PC, a drive that you had marked lost can count again until you back up to its replacement.
- On a new PC, a restore to an earlier date into the old folder is undone if you then use **Bring them up to date**.
- On a new PC, a newer drive that the older one does not know, and whose BRODALF folder was moved, is called no backup drive. Use `recover` on it before you set it up as new.
- After a lost PC, two disks in a dock that gives both one serial number may be called one disk until each was plugged in again, or both at once.
- Two disks in one dock that give no partition number can stay one disk for BRODALF. It then shows too few copies, never too many.
- A file that you edit directly on the backup drive is called damaged. It stays there.
- One or two files that ransomware hit before a backup can come back encrypted without being named. The good versions stay on the drive.
- On a FAT or exFAT disk, a changed file that keeps its size and date is found only when its turn to be read comes, or by `scan --bitrot`.

German and Spanish are machine-translated and have not been checked by a speaker.
