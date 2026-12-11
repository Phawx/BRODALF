Run the installer (`brodalf-v0.21.0-windows-x64-setup.exe`): it needs no administrator rights, adds BRODALF to the Start menu and, if you tick it, the desktop. Or unzip the zip anywhere and run `brodalf.exe`.

**Windows SmartScreen** will warn that the app is from an unknown publisher, because it is not code-signed. Click **More info**, then **Run anyway**.

**Nothing new in this build has been tried on a real Windows PC or on real USB drives yet.** It was built and tested on Linux and by Windows CI, where a test run drives the window app as a person would. Please try it on a test folder first.

This build fixes what a review of 0.20.0's window app and command line found. Everything settled before still holds: nothing on a backup drive is ever overwritten or deleted, except the drive test's own test files, and the only thing ever moved is a damaged copy, set aside whole; nothing starts by itself except the scan when a database opens; every copy is still flushed before it counts.

**After the first drive**
- With one drive set up and nothing more it can add, the banner says to set up a second drive, and its button is Set up another drive... instead of Which drive to plug in..., which led to a window saying no drive would help. Which drive to plug in... stays for when another drive you have would help.
- Files at risk is now only about which files are short and which drive helps. The goal (copies and places) is set in Settings, which its Change goal... button opens.

**A drive too small to hold anything**
- BRODALF keeps some space free on each drive for its database copies (537 MB unless you change it). A drive with less free than that is still set up, but you are told at once that nothing will fit on it, with both sizes, in the window and on the command line.
- The preview says nothing will fit instead of showing more kept free than the drive has, a backup says nothing fits after the space kept for the database instead of "the drive is full", and Which drive to plug in and `need` no longer suggest such a drive.

**Recovery key**
- A first recovery key no longer mentions an old key or an old sheet.
- On the command line, the key and a new passphrase go to the drives that are plugged in at once; drives that are not get them at their next backup, and until then their copies open only with the passphrase. The window says the same.
- Recovering with the key from a copy made before the key says so, and that a drive backed up since then, or the passphrase, will open it.

**The window**
- Setting up a drive backs up by default; the hours-long drive test is the second choice, with a line on when it is worth it (cheap USB sticks and memory cards).
- OK, Cancel, Yes, No and Close in questions are in the app's language, not Windows'.
- Local backups has four buttons, with a drive's rarer commands under More; Next backup has one way to back up.
- Long text wraps or shows whole when the mouse rests on it, instead of being cut off at the default size.
- A restore asks one question after the folder, with a Keep both tick for files already where restored ones would go; Choose another folder... goes back to the picker. Nothing is ever overwritten.
- A drive "holds X of copies; N not checked yet", not "good copies".
- Choosing a language says so in the new language and offers Restart now.
- The very first start shows the start screen alone, not the same question twice.
- The Encryption tab opens with three sentences on what encryption protects and what to keep; how long encrypting takes is under Help.

**The command line**
- Run with nothing after it, `brodalf-cli` lists the six main commands and exits 0; `brodalf-cli help` lists every one.
- "is plugged in at" goes to standard error, so it no longer mixes with a command's output.
- `need` and `status` find drives that are plugged in where they were last, so they no longer say a plugged-in drive is not; `status` shows "[plugged in at ...]".
- The many-files-changed warning is said once, and its restore command names the drive.
- `restore --path ROOT/PATH` with several roots puts the file under the root's name, as a whole restore does, and says where.
- The scan counts every folder; the goal reads "in 1 place"; `new` and `add` say "will back up". Confirmations still want "yes".

**Changes for scripts:** "is plugged in at" lines are on standard error; bare `brodalf-cli` exits 0; `restore --path ROOT/PATH` with several roots and no `--root` restores into a folder named after the root.

German now says "Mit Stern" for starred files everywhere. German and Spanish for the new texts are machine-translated and have not been checked by a speaker.

0.21.0 opens databases made by 0.20.0 and older, and the database format is unchanged: on Linux, 0.20.0's command line was seen scanning, checking and backing up a database 0.21.0 saved (encrypted, with an encrypted drive and a recovery key), and 0.21.0 then restoring every file as it was and recovering the database from the drive.

`brodalf-cli.exe` is the command-line version; run it with no arguments for its main commands, or `brodalf-cli help` for all of them.
