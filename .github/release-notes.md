Run the installer (`brodalf-v0.20.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC or on real USB drives yet.** It was built and tested on Linux and by Windows CI, where a test run drives the window app as a person would. Please try it on a test folder first.

This build fixes what a review of 0.19.0's window app and command line found. Everything settled before still holds: nothing on a backup drive is ever overwritten or deleted, except the drive test's own test files, and the only thing ever moved is a damaged copy, set aside whole; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**Places and copies**
- Each separate physical drive is a place of its own. A file on two different drives has its 2 copies in 2 places; folders or partitions on one disk count once. Drives you set as kept in the same place (in their details) count as one place, and places never count for more than the copies. BRODALF never asks where a drive is kept.
- When every file has its copies but the drives are set as kept in one place, the header says so instead of asking for another drive.

**Safety**
- Esc no longer stops a running job: it asks first, and Stop it is not the default.
- The command line says "never read back yet" for copies never read back, instead of a write date that looked like a check.
- With no terminal (a script or a scheduled task), a command that needs the passphrase or the recovery key says which variable to set, prints no prompt and takes one piped line. `BRODALF_NEW_PASSPHRASE` sets a new passphrase. A command's arguments are checked before anything is asked.
- A recovery sheet with no key on it says "This sheet has NO recovery key" and how to get one, with one piece of advice on where to keep it.
- The window warns before saving a sheet with a key in a folder synced to OneDrive, Dropbox, Google Drive, iCloud or Box, starts in Downloads when Documents is synced, and offers to delete the file once it is printed. Every message now says the same about old keys: new copies of the database open only with the new key, and copies already on your drives still open with the old one, so keep the old sheet until every drive has had a backup since.
- The drive test names the risk of overwriting in its question, and the safe choice is the default when the drive already holds files.

**The window**
- German and Spanish users get the engine's messages in their language: every message the engine can give has a translation, and a test fails when one is missing.
- While a job runs, Files at risk, Status of every drive and Drive details (read only) can be opened.
- A job whose drive went away says "cut short", not "stopped", and a backup offers Back up again. After a backup to one removable drive, Eject it is offered.
- "Windows found a problem with X: repair it" for Windows' disk repair; "check" is kept for BRODALF's own read-back.
- The restore plan and every message box use buttons that say what they do, follow dark mode and the app's language.
- Translated text that is too long grows its box instead of being cut off. Numbers follow your language (2,5 Stunden), and a size like 1.000 is refused as ambiguous.
- Settings buttons that act at once say "(takes effect now)". Folders are chosen in Windows' current folder picker. Marking a drive lost is one question; the tick box moved to Forget, which cannot be undone. The recovery sheet is offered once after a first passphrase.
- Wording: goal (not target), version of the database (not revision), snapshot (not shadow copy), damage check (not silent damage), BitLocker recovery key, and "Don't keep the passphrase in memory; ask when needed".

**The command line**
- It says database, not catalog (`encrypt-database` is another name for `encrypt-catalog`; variable names and JSON keys are unchanged).
- `backup` says "nothing new since the scan of ..." and `backup --scan` scans first.
- `restore --path` takes ROOT/PATH as `search` prints it; a path in more than one root lists them and restores nothing. The passphrase is asked before a restore starts, with three tries.
- A drive pulled mid-backup gives one line and exit 4, not a line per file.
- Exit codes are one per situation and listed in the help; with `--json` every failure prints a JSON error.
- `--help` works anywhere, options can come before the database, each command refuses options it does not take, with the nearest match.
- `recover` says when a newer database copy is on a drive that was not used, and what an older copy lacks.
- Confirmations all want "yes". Search ignores accents (resume finds Résumé). Sizes are decimal (1.5 KB, no ".0").

**Changes for scripts:** a drive that went away exits 4 (was 1); `pending` exits 2 when files are short of copies, like `need`; JSON `drives` in `search` and `deleted` is a list; sizes are decimal; confirmations want "yes".

German and Spanish for the new texts are machine-translated and have not been checked by a speaker. The Spanish now says "copia de seguridad" for a backup and "copia" for a file's copy.

0.20.0 opens databases made by 0.19.0 and older, and the database format is unchanged: on Linux, 0.19.0's command line was seen scanning, checking and backing up a database 0.20.0 saved (encrypted, with an encrypted drive and a recovery key), and 0.20.0 then restoring every file as it was.

`brodalf-cli.exe` is the command-line version; run it with no arguments for help.
