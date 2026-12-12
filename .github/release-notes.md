Run the installer (`brodalf-v0.23.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC or on real USB drives yet.** It was built and tested on Linux and by Windows CI, where a test run drives the window app as a person would. Please try it on a test folder first.

This build fixes what a critique of 0.22.0's window app and command line found. Everything settled before still holds: nothing on a backup drive is ever overwritten or deleted, except the drive test's own test files, and the only thing ever moved is a damaged copy, set aside whole; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**Restore**
- A file put back to earlier contents and then changed again is restored as it was at the last backup. Before, a restore could bring back a version you had already thrown away, such as the output of a ransomware attack you had undone, and call it the latest. BRODALF now keeps, for each file, which version was current most recently, and a restore whose newest contents were never backed up falls back to that one.

**Drives on one disk, and drives where little fits**
- The full-copy bars count drives by disk: a second partition of a disk already counted is never named for a further copy, and each bar names the drive that really holds those copies.
- Setting up a drive on the same disk as a drive you already have asks first, with Choose another drive as the default. Such a drive reads "Same disk as ..." in amber, not a green "Up to date".
- The big button names the drive that gives the most files at risk a copy that counts, then the one where most fits, and says how much fits ("copies 1 of 97 files; 96 do not fit").
- A backup to every plugged-in drive leaves out a drive where nothing fits, with one line in the log, and asks no passphrase for it. Copies that did not fit count as problems only while files are still short of the copies you want, and every "drive is full" line names the drive. After a backup that ran out of room, BRODALF offers only a drive that would help.

**Backing up and checking**
- A crash just after the copies are written, before the database is saved, is now reported as a cut-short backup the next time. A full drive takes in whole copies already on it that the database did not know, after checking them.
- The forecast for an extra place counts files in the order the backup takes them.
- The warning about the space kept free for the database comes before files stop fitting, and says when no files fit any more.
- After Put it back or Keep both, the next scan no longer counts those files as new. A file a new skip rule leaves out is no longer reported as deleted from its folder.
- A drive's "Last seen" moves on at the end of every job while it is plugged in. Recovering the database names the drive by its BRODALF name.

**The command line**
- Extra words are refused (exit 1) instead of being dropped: `restore db out Documents/Résumé.docx` no longer restores everything, and an unquoted `Blue WD` is no longer named "Blue".
- Setting up a drive on a folder that already is that drive says there is nothing to do, and no longer suggests `--wiped`. A drive folder inside, or holding, a backup root is refused.
- `encrypt-database on` says that scripts now need `BRODALF_PASSPHRASE`. A wrong passphrase with `--json` gives kind `wrong_passphrase`.
- Repeated lines are said once, check results read "314 copies: 311 read back ok, 2 damaged, 1 missing", `restore-version` into the file's own folder gives no warning, and several wrong hints and plurals are fixed. On Linux, `--shadow-copy` says it works only on Windows, and a drive on a RAM disk gets a warning.

**The window**
- Changing the passphrase and encrypting the database file together lists both kinds of earlier copies; the lists keep their height at the smallest window size; "cannot be compressed" reasons are translated; an extra place's details say what uses its space; a deleted folder no longer offers Star or Encrypt; extra places are listed apart from drives; plurals read right; one drive setup writes one database copy.

**Changes for scripts:** extra positional words exit 1; `drive` on a folder that already is that drive exits 0 with `changed: false`; a drive folder inside or holding a backup root is refused; a wrong passphrase gives JSON kind `wrong_passphrase`; scan JSON has `files_left_out`, `files_back` and `files_same`, and a file left out by a skip rule is no longer in `files_deleted`.

German and Spanish for the new texts are machine-translated and have not been checked by a speaker.

0.23.0 opens databases made by 0.22.0 and older. It adds one column and two triggers to the database, which 0.22.0 ignores and keeps up: on Linux, 0.22.0's command line was seen scanning, checking and backing up a database 0.23.0 saved, and 0.23.0 then restoring every file as it was.

`brodalf-cli.exe` is the command-line version; run it with no arguments for its main commands, or `brodalf-cli help` for all of them.
