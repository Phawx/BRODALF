Run the installer (`brodalf-v0.19.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC or on real USB drives yet.** It was built and tested on Linux and by Windows CI, where a test run drives the window app as a person would. Please try it on a test folder first.

This build fixes what a review of 0.18.0's window app and command line found: places where BRODALF looked safer than it was, messages that pointed to things that are not there, dead ends, and questions that came back every time. Everything settled before still holds: nothing on a backup drive is ever overwritten or deleted, except the drive test's own test files, and the only thing ever moved is a damaged copy, set aside whole; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**Copies that only looked safe**
- A copy a check found damaged is moved aside, whole, under `.versions` as `<name>.damaged<ext>`, and the next backup puts the good copy back in its usual place. Before, the good copy went under `.versions` and the damaged one stayed where a person would look first.
- An encrypted database keeps the recovery key, sealed with its own key, so the recovery sheet can be printed again with the same key. Status, the header and the Encryption tab say when encrypted drives have no recovery key, and setting up an encrypted drive offers the sheet.
- Copies never read back no longer show a plain green or "Never": the header and Local backups say so, with a Check button.
- A drive on the same disk as your files, or as another drive, no longer counts as a separate copy, also where the disk gives no serial number (the volume's serial is used). BRODALF says so when the drive is set up and after a backup.

**The window**
- The first tab is Files, with four buttons for what is selected and the lists and rarer tools under More. The bit-rot scan is Check for silent damage. Messages say database, not catalog.
- Every message that names a button, menu or tab names one that is there. Drives have their own menu on a right click in Local backups and the extra places, and Local backups has Test the drive... beside Check.
- Files in use, links to folders no backup root holds, and files bigger than every drive are a line in the warning bar with their action, not a window after every scan or backup. The x puts one away until the database is opened again; Don't show this again or Don't ask again stops it.
- Deleted files can be put back where they were, without choosing a folder.
- Recovering the database says which copy it uses, from which drive and how old it is, proposes a name that is free, and says afterwards what changed since that copy.
- A restore from an encrypted drive asks for the passphrase before it starts, not after failing.
- Set up a drive... lists the plugged-in drives with their size and free space. Checks and tests name the drive; a test that was stopped shows Test not finished; encrypted drives show a lock.
- Check results name the drives, show a warning mark beside bad copies and offer Back up to <drive> now to repair them.
- A failed job says Failed and why; Stopped is only for a job you stopped. Engine errors come in the window's own words, with what to do next.
- Buttons that cannot do anything yet are off. Questions name what each button does instead of Yes and No. Settings act on OK, and Cancel changes nothing.
- The recovery sheet is "Save ... to print" and starts in Documents. File > Close database, and a setting to open the last database at start. Counts use your locale's thousands separators.
- Each drive's BRODALF folder gets a READ ME.txt on how to get files back, with or without BRODALF.

**The command line**
- Ctrl+C at a question (a passphrase, typing a drive's name back) ends the command with exit 130, saves nothing and lets the database go, on Windows too.
- `--help`, `help <command>` and `--version` work; an unknown command is named, with the nearest known one; wrong arguments say what the command takes.
- Hints name your real database file instead of `<catalog>`. Counts are singular or plural as they should be, and lines that only said nothing happened are no longer printed.
- Commands that take a drive's name also take its folder, and `root-move` takes a root's folder as well as its name. Paths as the lists print them (ROOT/PATH) are taken back.
- A scan that finds many files changed at once warns, names the drive with the most copies, and gives the commands to see and restore them.
- After the first passphrase, the command line suggests making a recovery key and its sheet. Forgetting deleted files says that copies on an encrypted drive can then no longer be restored.
- Numbers are checked instead of read loosely. A failed `new` removes what it made. A drive set up twice, a wrong passphrase and similar mistakes are said plainly, with no error report.

**Tests**
- A new test runs `brodalf-cli.exe` in a console of its own on Windows CI and checks that Ctrl+C at a question ends it. The window app run on Windows CI now checks the warning bar's three new lines and their buttons, putting a deleted file back, and the repair offered after a check that found a damaged copy. Another test checks that every button, menu and tab a message names exists.

German and Spanish for the window app's new texts are included but have not been checked by a speaker.

0.19.0 opens databases made by 0.18.0 and older, and drives backed up by them carry on. 0.18.0 can still open a database 0.19.0 saved: on Linux, 0.18.0's command line was seen scanning, checking and backing up one (encrypted, with an encrypted folder and a recovery key), and 0.19.0 then restoring every file as it was.

`brodalf-cli.exe` is the command-line version; run it with no arguments for help.
