# BRODALF

BRODALF keeps track of what has been backed up, and to where, from your
original folders. It is built for backups on external and removable disks
that spend most of their time unplugged in a drawer.

The **database** (a `.brodalf` file, also called the catalog) holds no file
data. It records every file and folder in your **backup roots** (the folders
you chose to back up, as many as you like), every version BRODALF has seen,
its checksum, and every drive a copy of each version was written to. In the
app, files stay greyed out until BRODALF can see a correct copy on a drive
that is plugged in right now.

On the drives, copies are plain files and folders you can open in Explorer.
BRODALF never overwrites or deletes anything it wrote to a drive, and it
writes nothing on your own files or folders but what you have it restore
there. The only thing it moves there
is a copy a check found damaged: the next backup to that drive sets it
aside, whole, under `.versions` and writes the good copy in its place (see
Checking a drive).

See [docs/DESIGN.md](docs/DESIGN.md) for the design.

## Install

Download BRODALF from its
[Releases](https://github.com/Phawx/BRODALF/releases/latest) page. It runs
on 64-bit Windows 10 and 11. Take one of:

- **`brodalf-v...-windows-x64-setup.exe`**, the installer. It installs for you
  only and needs no administrator rights: a Start menu entry, and a
  double-click on a `.brodalf` file opens it in BRODALF. Remove it under
  Windows' **Settings > Apps > Installed apps**; your databases and backups
  stay.
- **`brodalf-v...-windows-x64.zip`**, the programs alone. Unpack it anywhere
  and run `brodalf.exe`; nothing is installed. `brodalf-cli.exe` is the
  [command line](#try-it-from-the-command-line).

The programs are not signed, so Windows warns the first time: "Windows
protected your PC". Choose **More info**, then **Run anyway**, if you
downloaded it from the page above.

On Linux only the command line runs; see [Build](#build).

## Your first backup

You need at least one external drive; two are better, one of them kept in
another place.

1. Start BRODALF and choose **New database...**. Add the folders you want to
   back up, **Documents** and **Pictures** for instance, then choose where to
   save the **database**: a small file that lists your files and where their
   copies are. BRODALF looks through the folders at once.
2. Plug in the drive. BRODALF asks about it: choose **Set it up as a backup
   drive**, give it the name on its label, and **Back up now**. What is on the
   drive already stays as it is.
3. When it is done, unplug the drive with **Eject** and do the same with the
   second one. The top of the window says how many files do not have their two
   copies yet, and what to do next.
4. Choose **File > Save a recovery sheet to print...** and keep the page with
   your papers. It says how to get your files back if this PC is gone.
5. From then on: open BRODALF now and then, plug in a drive and press the big
   button. Nothing is scheduled, and nothing runs while BRODALF is closed.

To see that it works, pick a file on the **Files** tab, then **Restore what is
selected in Files...** on the **Restore** tab, into a folder of its own. Every
drive also holds a copy of the database: on a new PC, install BRODALF, plug a
drive in and choose **File > Recover the database from a backup drive...**.

![The window with a file selected: its copies and the drives they are on](docs/images/gui-files.png)

## Status

Version **0.29.1** (2027-01-01) fixes two serious and four medium faults that a
review of 0.29.0 found. They show after a lost PC, or with one database on two
PCs: a drive that was emptied could count as if it were full, and one disk under two
names. Databases made with 0.29.0 open in it.

0.29.0 (2027-01-01) is about getting files back. **Databases
made with 0.28.0 or earlier do not open in it, nor in 0.29.1**: make a new one and back up
again; the old backups on your drives stay as they are, and the version that
made them still opens them. It fixes the serious faults that independent
reviews of 0.28.0, and then of each round of fixes, found: files copied by a
backup that was cut off come back after a lost PC; **Restore everything**
brings everything, skipped folders too; drives that were wiped, moved,
copied to another one or look alike are told apart, and do not count while
that is in doubt; a backup in the window looks for changes first; encrypted
files with new names, or changed in small pieces, are recognised; and
warnings are fewer and end by themselves. The release notes name what is
still open. It was tested on Linux and on GitHub's Windows machines with
virtual disks, not with real USB drives.

0.28.0 (2026-12-23) reworks how BRODALF keeps its database and
works out what is safe. Databases made with 0.27.0 or earlier do not open
in it. It fixes 161 findings of four
rounds of independent reviews, all but part of one small one. Whether a file
is safe is answered in one place for the window and every command; the
`.brodalf` file is worked in directly, so a crash or power cut loses at most
the last moment; restoring to a date is exact; two copies of a database that
went separate ways can be brought together; and scans, lists, backups and
restores are much faster. It was tested on Linux and on GitHub's Windows
machines with virtual disks, not on a real Windows PC yet.

0.27.0 (2026-12-22) fixes all 111 findings of an independent
critique of 0.26.0 (5 high, 31 medium, 75 low), 3 fixes of 0.26.0 that
held only in part, and what a review of these fixes found: a changed file
or a folder that no scan could read no longer counts as backed up; files
cut short on a full disk are never counted as done; names of 244 to 255
characters are backed up; `restore --before` names what it is not sure
of; a drive test cut short does not pass; Recover opens the database copy
saved last and names any other line; a wiped drive stops counting; the
first scan and several lists are much faster; and German and Spanish were
read through. None of it has been tried on a real Windows PC yet.

0.26.0 (2026-12-22) fixes all 92 findings of an independent
review of 0.25.0 (6 high, 21 medium, 65 low): a disk with no serial number
is told apart by its partition table's ID, so its partitions, and a drive
on the files' own disk, count once; `--wiped` and `--same` refuse another
disk; skip lines follow a root moved several folders up, and a held root
is said everywhere; a recovery sheet inside a root or on a drive is always
asked about; "encrypted" is said only when something is; `restore
--changed` takes in an earlier burst; and "Put the good copy back" checks
the good copy before moving the damaged file. None of it has been tried on
a real Windows PC yet.

0.25.0 (2026-12-17) fixes the 50 findings that a check of
0.24.0's fixes found had held only in part or not at all: every per-path
setting follows a `root-move` and a renamed left-out file stays left out;
a file keeps its earlier names; two volumes of a disk with no serial are
told apart by their parent disk; a database copy cut short stays named
with its drive; `restore --before` brings back deleted files too, and
`restore --changed` passes over an earlier burst; and the window keeps
its lists' rows in German and Spanish. None of it has been tried on a
real Windows PC yet.

0.24.0 (2026-12-17) fixes what one full review pass of
0.23.0 found (235 findings: 233 fixed, 2 as far as the owner
decided): a drive is
told apart by its disk too, so a wiped disk, a clone or a drive at
another folder is named before anything changes; a copy on the same
disk as a file's root does not count for it; `need`, `preview` and the
big button weigh drives in backup order and read free space at the
time; stars, encrypted folders and skip rules move with their files;
failed saves say why and cut-short jobs give counts per drive; a
recovery sheet never replaces a file; restore never writes through a
link, and `restore --changed` and `--before` undo a mass change; and
the window says why a drive's copies do not count. None of it has been
tried on a real Windows PC yet.

0.23.0 (2026-12-12) fixes what a critique of 0.22.0 found:
a file put back to earlier contents and then changed again is restored
as it was at the last backup, not as a version already thrown away; the
full-copy bars and the big button count drives by disk and say how much
fits on a drive; a second partition of a disk already in use asks first
and reads "Same disk as" in amber; a backup to every drive leaves out a
drive where nothing fits; a crash between writing copies and saving the
database is reported as a cut-short backup; extra words on the command
line are refused instead of dropped; setting up a drive that already is
that drive no longer suggests `--wiped`; and many smaller fixes in the
window and on the command line. None of it has been tried on a real
Windows PC yet.

0.22.0 (2026-12-12) fixes what a critique of 0.21.0 found:
an extra place over its size limit says so instead of "Up to date", its
limit counts the database copies and the program that go there too, and
a backup to it gives a note instead of "the drive is full"; each drive
says how many database copies it holds and the space they take; turning
on the database file's encryption, or changing the passphrase, lists the
earlier copies on the drives that it leaves as they were; drive setup no
longer asks where a drive is kept, which is now only a note and never
makes two drives one place; a drive where nothing fits is no longer
offered for a backup that ends green; one drive's many-files-changed stop
no longer holds back the other drives; and many smaller fixes in the
window and on the command line. None of it has been tried on a real
Windows PC yet.

0.21.0 (2026-12-11) fixes what a review of 0.20.0 found:
after the first drive the window says to set up a second one instead of
leading to a dead end; a drive too small to hold anything past the space
kept for the database is called that at setup, in the preview, the
backup and `need`; a first recovery key no longer mentions an old one,
and the key and a new passphrase go to the drives plugged in; drive setup
backs up by default; dialogs name their buttons in the app's language;
fewer buttons, a one-question restore and text that is not cut off; and
the command line keeps "is plugged in at" off standard output and finds
plugged-in drives for `need` and `status`. None of it has been tried on a
real Windows PC yet.

0.20.0 (2026-12-11) fixes what a review of 0.19.0 found:
each separate physical drive is a place of its own (folders on one disk
count once, and BRODALF never asks where a drive is kept); Esc asks
before it stops a job; the command line no longer shows copies never
read back as read back, works from scripts with no terminal, and says
database; a recovery sheet with no key says so, and the window warns
before saving a key sheet to a synced folder and offers to delete it
once printed; engine messages come in German and Spanish; and many
smaller fixes to the window and the command line. None of it has been
tried on a real Windows PC yet.

0.19.0 (2026-12-11) fixes what a review of 0.18.0's window
app and command line found: a damaged copy on a drive is moved aside and
the good one put back in its place; encrypted drives with no recovery
key, copies never read back and two drives on one disk no longer look
safe; every message names a button, menu or tab that is there; questions
that came back after every scan or backup wait in the warning bar;
deleted files can be put back where they were; and the command line has
no dead ends (help, Ctrl+C at a question on Windows too, the real
database file in hints). None of it has been tried on a real Windows PC
yet.

0.18.0 (2026-12-10) is about power cuts, crashes and saves
that fail. A job cut short is said when the database next opens, with the
step that makes sure of what it did; a save cut short is finished; a
damaged database file or drive ID file is told from a missing one and
recovered or set aside, never deleted; each decision is saved before it
is said to be done; and on a drive Windows says needs a check, BRODALF
removes or replaces nothing it did not make. The power-cut test now also
runs on Windows CI, on virtual NTFS, ReFS, FAT32 and exFAT disks. No power
was really cut, and none of it has been tried on a real Windows PC or on
real USB drives yet: see
[Open items](#open-items-what-still-needs-trying-on-a-real-windows-pc).

0.17.0 (2026-12-07) checks drives about 3x faster and saves
the database with much less work (on Linux, a restore with every drive
away on 100,000 files takes 1 s instead of 11 minutes). A test that cuts the power under
BRODALF in a model of the disk, on Linux, runs on every CI push; it found
two ways a power cut could lose a counted copy on Linux and macOS, both
fixed, and on Windows a folder made new on a FAT32 or exFAT drive is now
made to last before anything in it counts. It also fixes what a review of
how each job runs found (`reviews/flow-critique-0.16.md` in the project's
files), among them a user's file named like a half-written copy
(`.brodalf-tmp`), which a backup could remove. The database file and its
copies on drives are 6 to 39% bigger (packed for speed), and a recovery
sheet printed before 0.17.0 describes the old way of finding the file list
on a drive. No power was cut on Windows (CI checked the flushes are made),
and none of it has been tried on a real Windows PC yet: see
[Open items](#open-items-what-still-needs-trying-on-a-real-windows-pc).

0.16.0 (2026-12-06) was much faster, above all on Windows:
for 20,000 small files a first scan takes 0.9 s instead of 13 s, a scan
that finds nothing changed 0.1 s instead of 7 s, a backup 24 s instead of
167 s and a restore 23 s instead of 164 s; see [Speed](#speed). It also
fixes what a review of 0.15.0 found (`reviews/still-missing-0.15.0.md` in
the project's files). The worst: on a big database every backup took
minutes before it copied anything (20,000 files: 74 s, now 7 s), and
folder lists and searches slowed the same way; a test with 100,000 files
now times them. Also: copies are shaded until they are read back, and a
drive can be tested for its real size; empty folders, files' holes and
files Windows encrypts are backed up and said; a drive BitLocker keeps
locked is said to be locked; two files whose names differ only in letter
case no longer share a half-written copy; the window's questions are dark
in dark mode and no longer freeze it on a big database; and the command
line's exit codes and shared drive names are fixed. None of it has been
tried on a real Windows PC yet, a power cut in the middle of a backup
included: what is left for a real PC is in
[Open items](#open-items-what-still-needs-trying-on-a-real-windows-pc).

0.15.0 (2026-11-27) fixed what an independent walk through every flow of
0.14.0 found: 40 findings, the worst of them ways a change could go
unbacked-up, a restore could quietly bring back an old version or a drive
could stop getting database copies, and five gaps in how BRODALF is
tested. It also fixed shadow copies, which failed in every Windows build
of 0.14.0.

0.14.0 (2026-11-27) took any set of folders as backup roots.
A folder typed from the current folder is kept as a full path, the command
line takes any number of folders at once, and one folder reached two ways
(a link, a mapped network drive and its network path, a `subst` drive)
counts as one root.

0.13.0 (2026-11-27) knew a backup root by its files, not by
where it was. A root whose folder is not there is looked for by its files
and carried on with where one folder holds them, and a folder at a root's
path that holds other files is no longer taken for the root. Nothing ties
a database to the computer it is opened on.

0.12.0 (2026-11-27) fixed the 21 gaps that walking real use
cases through 0.11.0 found: above all, an empty folder at a backup root's
path (as a fresh Windows makes) no longer marks every file deleted, copies count once per physical disk, and a
wiped drive, a cloud file changed elsewhere and a link that is not followed
are no longer silent. 0.11.0 (2026-11-27) redrew the window: the Primary
Database tab looks like Windows Explorer, and a file or folder that no
plugged-in drive holds is drawn faded, with the drives it is on named
beside it. 0.10.2 (2026-11-26) keeps an
encrypted database in memory while it is open, so nothing of it is ever
written to the disk unencrypted; 0.10.1 (2026-11-26) fixed twelve window
problems that screenshots of 0.10.0 showed, and 0.10.0 (2026-11-25) what
two independent reviews of 0.9.0 found; see [History](#history). Builds are
on the [Releases](https://github.com/Phawx/BRODALF/releases) page: an installer
that needs no administrator rights, and a zip with the two exes. Both are
unsigned, so SmartScreen warns.

The C core library, the Windows app (`brodalf.exe`) and a command-line tool
(`brodalf-cli`) work, with optional encryption. **No person has tried
anything new since 0.5.0 on a real PC.** CI builds it with MSVC and runs
every test on a Windows runner as an administrator: real disk details,
shadow copies, FAT32 and exFAT volumes, long paths, a network share, a
crash with an encrypted database open, and the window app driven through
its tabs, menus and dialogs (in English on every push that changed the
app or the code under it; in all three languages, light and dark, by
hand). See
[Open items](#open-items-what-still-needs-trying-on-a-real-windows-pc).

**0.3.0 was the first build tried on a real Windows PC** (2026-10-04): the
whole loop of scanning, backing up to a USB stick, checking, changing and
renaming files, keeping old versions and restoring worked first time.

## The Windows app

### Opening a database

Start BRODALF, or double-click a `.brodalf` file (the installer sets that up).
BRODALF offers the database you used last, which it remembers in
`%LOCALAPPDATA%\BRODALF\last-database.txt`. Until one is open, only **Open
database** and **New database** work: every other button and the **Tools**
menu are greyed out, the tabs stay on the first one (clicking them, Ctrl+Tab,
Ctrl+1 to Ctrl+6 and **View**'s tab items, greyed, do nothing), and **File**
has:

- **New database...**: first a checklist of the folders to back up (add as
  many as you like), then where to save the `.brodalf` file.
- **Open database...**
- **Recover the database from a backup drive...**: when you do not have
  the database file. BRODALF looks on every drive for its database copies, offers the
  newest, and asks where to save it. Plug a backup drive in first, or point
  it at a folder. A copy that does not open, or that SQLite's own check
  finds damaged inside, is passed over for the next newest one, on that
  drive or another one plugged in, and BRODALF says which it opened, and
  where the files backed up later are; one older than the database open
  now is opened only on your yes. The passphrase you enter is tried on
  every copy found; if it opens only an older one, BRODALF asks first. It
  names the drive by the name you gave it in BRODALF, not by its Windows
  label.

Opening a database starts a scan of the backup roots straight away. **That
scan is the one thing BRODALF starts by itself**, because a backup is only
as good as the last scan. The database is not tied to a computer: it keeps
where each backup root was last, but a root is its files. If a root's
folder is not there (another user name, another drive letter), BRODALF
looks for its files in the same folder under your user name and on your
other drive letters, and carries on there when one folder holds them. A
root's own disk is followed to any letter; a folder with the files on
*another* disk is only offered, never taken by itself, as it may be an old
copy. And when another disk stands where a root's disk was (a second USB
disk that got its letter), the scan leaves the root as it was: nothing is
marked changed or deleted, nothing of it is backed up, and the window and
`scan` (exit code 2) say so until the right disk is back. If you replaced
the disk, choose **Its files are on this disk now** in the window, or give
`brodalf-cli root-move` the same folder. A cloned disk, one formatted and
filled again, a new Windows disk or another USB case needs no answer when
the files are all there. Where a disk does not say which it is (network shares, some
USB boxes and virtual disks), nothing is held for this. It
does not search the PC for a folder that was renamed or moved elsewhere:
if none of those places has it, or
the folder there holds other files, BRODALF asks where it is now. If you
cannot find it, it offers to restore it from your backup drives instead,
and says which drives to plug in. When a folder's files are all gone with
about as many unknown ones in their place, as ransomware that renames what
it encrypts leaves it, BRODALF says that first: unplug the backup drives,
clean the PC, then restore the backup root into a new folder.

**The database file.** BRODALF works in the `.brodalf` file itself: what it
does is on the disk as it is done, so there is nothing to save, and a crash
or a power cut loses at most the last moment, never the database. While it
is open there are two small files beside it, `<name>.brodalf-wal` with the
newest changes and `<name>.brodalf.lock`; closing takes the changes in and
removes both. After a crash the `-wal` file stays: leave it there, the next
opening takes it in. When you put a recovered database in the place of the
old one, under its name, that file is the old one's: BRODALF sees that,
keeps it as `<name>.brodalf-wal-unused-1` and says so. To copy or move the database yourself, close BRODALF
first. It is several times as big as the copies of it on the drives, which
are packed. One BRODALF at a time can have it open to change it; commands
that only look (`status`, `search`, `need` and the like) can run side by
side, change nothing on any disk, and work from a folder that cannot be
written.

On a **network share** it works the same, only slower; when the share or the
USB disk it is on goes away, a running job stops, BRODALF says so, waits, and
starts the job again by itself once the disk is back: what was done before is
found and kept (the command line waits 10 minutes, then ends with exit 4). In a **synced folder** (OneDrive, Dropbox, Google Drive) keep it only
if one PC uses it, and close BRODALF before you expect it to be synced: the
sync program copies the file while it changes, so what it has meanwhile may
lack the newest changes. BRODALF tells such a copy when it opens it and says
which file is missing, rather than show an older state. Used on two PCs,
the sync program makes two databases of it, each knowing only its own
backups. A backup drive always gets a whole copy, wherever the database is.

### The main window

Along the top are the buttons **Scan now**, **Back up**, **Check
drive**, **Restore**, **Drives**, **Settings** and **Files at risk**.
**Add backup root...** is on the **Files** tab (and in the **Tools**
menu). The **Back up** menu says, for each plugged-in drive, how many
files a backup to it would copy (and, when not all of them fit, how many
do, with the room past the space kept free), and the **Check drive** menu how many
copies a check reads and when the drive was last checked, or how many of
them were never checked. A drive where
nothing fits reads "nothing fits (no room past the 512 MB kept free)",
with an amber mark under **Local backups**, and a backup to every
plugged-in drive leaves it out, with one line in the log, and asks no
passphrase for it. Copies that did not fit count as problems only while
files are still short of the copies you want, and every line about a drive
with no room names it. When files are at risk, the big button names the
drive that gives the most of them a copy that counts, then the one where
most fits, and says how much of it fits ("copies 1 of 97 files; 96 do not
fit"). After a backup that ran out of room, BRODALF offers only a drive
that would give the files still short of their copies one that counts. Beside them, one line says, for each drive that is plugged in, what
a backup to it would copy right now, or that it is up to date, and how
your extra places stand. Under them, one bar per full copy of your backup
roots: copy 1 is done when every file has at least one good copy, copy 2
when every file has two, and so on up to the number of copies you want.
Each bar has two shades: solid for copies already read back from the drive
by a check, striped and lighter for copies written but not read back yet
(their checksums were right as they were written). Each bar shows the
copies of the drives it is named for, as `sets` does on the command line:
a drive that holds every file is a full copy of its own, and **Check
drive** on it makes its bar solid. A written copy counts
toward its full copy either way; pointing at a bar says how many of each
there are, and **Check drive** turns the striped part solid.

The rest of the window is six tabs. BRODALF opens on the tab you used
last, and **View** lists them too. While a job runs, a tab you had not
opened yet says that it waits for the job to end. Tab and Shift+Tab go
through everything in the window, the links and buttons of the warnings and
the job panel included, and a tab or dialog with more on it than your
screen has room for scrolls.

- **Files**: your backup roots laid out as in Windows Explorer:
  the folders, the files in the folder you pick, and the details of what
  is selected, with a search box (below).
- **Next backup**: what the next backup copies, as a table.
- **Local backups**: every drive BRODALF knows, plugged in or not.
- **Starred files and extra places**: see
  [Starred files and extra places](#starred-files-and-extra-places).
- **Encryption**: see [Encryption](#encryption).
- **Restore**: see [Restoring](#restoring).

Each tab has its own buttons for everything it shows, so nothing needs a
menu.

**Files.** It looks like Windows Explorer: the folders of your
backup roots on the left, the files and folders in the one you pick in the
middle, with a line above them saying where you are, and the details of
what is selected on the right (under the list in a narrow window).
Double-click a folder to open it; Backspace goes up. The list has the
columns **Name**, **Status**, **Copies on**, **Date modified**, **Type** and
**Size**, where **Type** shows only when the list is wide enough (the icon
says it too); click a heading to sort by it. **Copies on** names the drives that
hold a copy of the newest version, in grey for those not plugged in. The
details say of a folder how many of its files have a copy that counts, and
how many more have one only on a drive whose copies do not count (one that
failed the drive test, say).

A file or folder that is not on this PC (its backup root is not here, or it
was deleted from its folder) and that no plugged-in drive holds is drawn
faded, the way Explorer shows a file kept offline, and its name is grey;
deleted ones are also struck through. A backup root that is not on this PC
has a red cross on its icon. What a line you added leaves out of backups
reads **Left out** and is grey; its details name the line and the list it is on.
So a database opened on a PC with none of its
files and no drive plugged in still shows every file and folder, faded,
with the drives each one is on: plug one in and what it holds comes back
to full colour. A folder's status says how many of its files are on a
plugged-in drive, how many of those only as an older version (changed
since their backup), and how many are not backed up. A file's status is
nothing when a good copy is plugged in, a grey **Drive not plugged in**, an
amber **Changed since backup**, **Not backed up**, **Copy does not count**
or **Only in an extra place**, or a red **Copy damaged**. Only the first two mean
that the file is backed up: a drive that counts holds it as it is now. Starred files and folders show a ★ after their name, and ones
you chose to encrypt a lock. Point at a name to read all of this in words.
**Help > What the file list shows** draws a sample of each, with what it
means beside it. Select a file to see every version and where each copy is,
even when none of those drives are plugged in, so you know which box to go
and get (each version with the file's own modified time as it was then, so
two edits can be told apart); its details also say whether it is on this PC and, when it is
not, which drive to plug in to get it back. Its details read
like a form: the name, the folder it is in, its state, size, version and
checksum, then one row for each drive with a copy, saying whether the copy
is good and where that drive is (plugged in, or last seen and where it is
kept). Right-click a row, or press Ctrl+C, to copy its value. The buttons
add a backup root, star or encrypt what is selected and change what to
leave out; **More** lists the deleted, damaged, in-use and largest files and
older versions, checks for silent damage, changes where a backup root is,
and exports the list as CSV.

![A file whose drives are in their boxes: which one to fetch](docs/images/gui-file-details.png)

**Next backup.** Pick a drive, an extra place, or **Any drive**. The table
lists the files the next backup would copy there (for Any drive: every
file short of the copies you want), with its size, whether that drive
already holds an older version of it, a column for each full copy saying
whether the file has it yet, how many copies and places it has, and
whether it is starred or encrypted. The buttons back up to that drive or
to every plugged-in drive, list the files changed on it, and say which
drive to plug in.

![The Next backup tab: the files short of the copies you want](docs/images/gui-next-backup.png)

**Local backups.** One row per drive, grouped by whether it is plugged in,
not plugged in, or marked lost or broken: its name, whether it is plugged
in, its copies, its space, its health (SMART, temperature, hours powered
on and SSD wear, where the drive passes them through) and when it was last
checked. A drive that is on the same disk as another drive says so under
its state, even when another state, such as **Nothing fits**, is shown.
The buttons set up a drive, back up to the selected drive or to
every plugged-in one (greyed for a drive where nothing fits, whose main
button is then **Set up a drive...**), check it, open it in Explorer, list what changed
since its last backup, change its name and where it is kept, mark it lost
or broken, show the status of every drive and the files at risk. **Back up to several drives at once** is
here too (see [Backing up](#backing-up)).

![The Local backups tab: a plugged-in drive and one kept elsewhere](docs/images/gui-local-backups.png)

Below the tabs, BRODALF shows the **job** that is running (scan, backup,
check or restore), with how many files and how much data, the data rate
and a **Stop** button, then the **file** being copied or read right now,
then the log. In a low window the log starts closed (**Show the log**
opens it) and the top area gets smaller: each drive card is one line.
Lower still, the warnings fold into their "N warnings" line, then the
drive cards make way (the **Local backups** tab has the drives), and in a
wide window the full-copy bars move up beside the verdict in their place;
only in a window that is both narrow and low do the bars fold away too.
Drag the strip between the tabs and the job to give the log more or less
room; BRODALF remembers both.

The menus are **File** (new, open, recover the database, the recovery
sheet, CSV export, exit), **View** (the six tabs, the status of every
drive, files at risk, the largest, deleted, damaged and in-use files, the
files that restores left alone, Refresh, **Appearance** and
**Language**), **Tools** (add a backup root,
scan, the bit-rot scan, change where a root is, back up, back up to every
plugged-in drive, check a drive, restore, set up a drive, add an extra
place, star or encrypt what is selected, every drive and extra place BRODALF
knows with its own submenu, and Settings) and **Help**. Right-click a file
or folder, in the folders or the file list, to open it in Explorer, restore it, star it or
encrypt it; right-click a backup root to stop or resume backing it up,
change what it leaves out, or say where it is now; right-click a version to
restore just that version or open its copy on the drive.

![The Back up menu: what a backup to each drive would copy](docs/images/gui-back-up-menu.png)

### Appearance and language

**View > Appearance** is **Like Windows** (light or dark, as Windows' app
mode is set), **Light** or **Dark**. Dark covers the title bar, menus, tabs,
lists, the tree, text boxes, buttons, tick boxes and choices (drawn with a
blue tick or dot, greyed flat when they can't be changed), the status bar
and BRODALF's own dialogs. Its questions (the ones whose buttons say what
they do) are dark too: Windows only draws them light, so in dark mode
BRODALF draws them itself, with the same words, buttons and keys, and falls
back to Windows' own where it can't. With high contrast on, BRODALF always
uses the high-contrast colours.

**View > Language** is **Like Windows** (its display language), English,
Deutsch or Español, and takes effect the next time BRODALF opens. The
German and Spanish text is a machine translation that a native speaker has
not checked yet. The app log shows the lines of a job in the window's
language too, with paths and names as they are. These stay in English:
error details from SQLite and the database itself; the app log's own notes
on BRODALF starting, closing and restarting, on snapshots of files in use
and on errors; the `(restored <day>)` added to the name of a file kept
beside one in the way; the list of every file (CSV), whose column names
and words scripts read; the command line, with the recovery sheet and the
READ ME.txt that it writes (they name the English menus, and in German
**Datei** for File and **Wiederherstellung** for the Restore tab, in
Spanish **Archivo** and **Restaurar**); and the installer. The recovery
sheet that the window app prints, and the READ ME.txt it puts on a drive,
are in the window's language as far as its translation goes, the sheet with
that language's dates and thousands separators too; a READ ME.txt
already on a drive is never written over, so it keeps the language it was
first written in. To add or correct a language, see `gui/lang/` and
`tools/lang.py`.

### Nothing else starts by itself

Apart from the scan when a database opens, BRODALF does what you press, and
only then. It schedules nothing, does not back up or check a drive because
it was plugged in, and does not care what else runs on the PC. When a drive
is plugged in it reads only the drive's `BRODALF.media` file, its free space
and its health data, so the tree can show what is reachable; when it was
last seen moves on at the end of each job and each look for drives while
it is plugged in. A plugged-in
drive that is due for a check offers one, which you can turn down. Close
BRODALF and nothing of it runs.

By default a running job lets other programs come first: it uses the
processor when they do not need it, so the PC stays usable (**Settings > Let
other programs come first while a job runs**).

**Settings** opens one window with every setting of the open database, in
four parts: **Copies** (how many copies of every file, each on a drive of
its own, and how many files that goal leaves short right now), **Checks** (when a
plugged-in drive offers a check, and what **Check copies not checked
lately** reads), **Backups** (one drive after another or several at once,
letting other programs come first, the space kept free on each drive, what
to leave out in every backup root) and **Passphrase**. OK applies what you
changed; Cancel leaves everything as it was. Appearance and language are
in the **View** menu. The goal line at the top of the window has a
**Change...** link to the same window.

### Backing up

Press **Back up** and pick a plugged-in drive, or **All N of them** to back
up to every plugged-in drive. A backup looks for changes first, however you
start it: it scans your backup roots (only names, sizes and dates where
nothing changed), then copies everything that drive does not hold yet. It
does not ask first: the line beside the buttons and the **Next backup** tab
already say what it will copy, as of the last scan. Only a scan that took
longer than ten seconds and ended less than a minute ago, while you stayed in
BRODALF, is not done again, as for a second drive right after the first. If you stop that scan, nothing
is backed up unless you then choose **Back up without a new scan**. A backup
root that is not there, or is held back, is left out and named, and the
others are backed up. If a file
changed since the scan, BRODALF reads it again and copies what is there now.
What changed since is in the next backup: a backup that ends more than a few
seconds after its scan says as of when it is.

The green line at the top says as of when too: "Every file has 2 copies, in
2 different places, as of the scan today at 9:34". An hour after that scan it
is no longer green, but "Every file known at the last scan has 2 copies",
with **Scan now**.

Nothing on a drive is ever overwritten or deleted, and nothing is moved
except a copy a check found damaged (set aside under `.versions`, kept, so
the good copy goes back to its place) and a damaged drive ID file (kept as
`BRODALF.media.damaged` when you set the drive up again). The one exception to
deleting is BRODALF's own scratch files: the half-written `.brodalf-tmp` files a
stopped copy leaves, the copy of the database a backup puts there before its
first file and its list of files edited since the scan (`read-again-*.list`),
once the copy from its end is there, and the drive test's test files
(see Testing a drive).
Some of the `.brodalf-tmp` files can be whole: those get their proper names and
count as copies as soon as BRODALF looks through the drive. The others are of
no use. The next
backup to that drive removes, without asking, those of the files it writes
again, and all of them when the drive is short of room; `leftovers
--remove` or Check drive removes them on your word. One that is, or may be, the
only whole copy of a version on that drive is never removed, and BRODALF says
so. Those a stopped restore
left in the folder it wrote to are removed when the database is next opened,
or, when that disk was unplugged, once a restore to it is done, and BRODALF
says so. On a drive that was not closed properly
(a power cut, or pulled out while in use) and that Windows has not checked
since, BRODALF removes and writes over none of those either, until you
check the drive in File Explorer (right-click the drive, Properties,
Tools, Check): a power cut on FAT32 or exFAT can leave two files sharing
one place on the disk, and removing one would spoil the other. It says so
once (in the warnings bar, or on the command line), and goes on backing
up as usual; see
[A drive that was not closed properly](docs/DESIGN.md#a-drive-that-was-not-closed-properly-fat-and-exfat).
Files go under
`BRODALF\<database id>\<backup root>\<path>`. When a file changes, the new
version goes alongside the old copy, under `.versions\<backup root>\...\`
as `name.v2.ext`, `name.v3.ext` and so on. Each copy is written under a
temporary name, checked against its checksum, flushed to the drive, and only
then given its real name, so a cut-off copy never looks like a real
one. A file whose checksum has not changed is never copied again, whatever
its date. Empty folders in a backup root are made on the drive too (not by a
backup where no file fitted), so a folder copied back off it by hand has
them; one gone from the PC stays on the drive. Drives that hide names and extra places get none: a restore
with BRODALF makes them from the database.

So a backup root's folder on a drive holds the first copy made of each
file: newer versions are in `.versions`, a moved or renamed file keeps its
old name there, and deleted files stay mixed in with the rest. To make the
drive usable without BRODALF, every database copy on a plain drive gets a
plain text list beside it, `newest-copies-r<number>-<letters>.txt`, naming each
file whose newest copy on that drive is somewhere else and where that copy
is (and which copies are sealed `.bdenc` files). None is ever written
over, and a backup writes a new list only when what it says changed: use
the one with the highest number that is not above that of the newest
database copy. A list that cannot be written is a problem for that drive,
as a database copy that cannot be written is: the backup says so, and the
next backup writes one. `checksums-r<number>-<letters>.txt`, the one with the
highest number in the same way, holds every copy on the drive that is not
sealed with its BLAKE3 checksum, in the form `b3sum --check` reads, so the
copies can be checked without BRODALF too. Encrypted drives, and drives
that hide names, get neither list.

Every drive also gets BRODALF itself, in its `BRODALF` folder:
`brodalf-<version>.exe` and `brodalf-cli-<version>.exe`, copied from the
folder BRODALF runs from, once for each version and never over a file
that is there. With them, a drive can be recovered and restored from on
any Windows PC without installing anything. A drive where nothing fits (it
has less free than the space kept free on it for the database's copies)
gets the database's copy but not the program, which would only take that
room; the first backup once there is room puts it there. Beside them goes a short
`READ ME.txt` saying how to get the files back, with BRODALF or without
it; one that is there already is never written over. A copy that cannot
be written does not fail the backup; BRODALF's log says so.

If many of the files whose copies on that drive were up to date have
changed and no backup has copied their new contents yet,
or are gone from their folder, BRODALF stops and asks first (an edit some drive has taken in does not count, so
a drive kept away from home does not trip it when it comes back, nor do copies lost with a drive), since that is what
ransomware encrypting your files looks like. **Show the changed files**
lists each one with what happened to it and when, and the files an
earlier, smaller burst rewrote in the week before (too few to warn about
then, and backed up as they are) and the files deleted earlier; if the
changes are yours, **Back up these changes** in that list goes ahead. If they are not,
unplug the backup drives at once, and plug one in only once the PC is clean.
Then **Restore all of these as they were...** brings back every one of them, as
it was before the change, into a folder you choose (`restore --changed` on
the command line), also files deleted before it that you have not marked as
seen; nothing is overwritten. It is every file that BRODALF asked about, whatever it looks like now: a
tool that changed the line ends in a whole folder breaks the pictures and leaves the texts readable, and
all of them come back. Files that look encrypted now and did not before belong to the
change however few a scan found, also the first ones, which were backed up before it was
noticed. A file that comes in an older version than the last scan before saw, as no backup had copied that yet, is named, and
the command line ends with 2. (`restore --before-change` brings everything, with what the change
hit as it was before.) What you encrypted yourself weeks before stays encrypted: undoing a change gives
each file as it was just before that. A backup root whose files are all gone, with
other files in their place, is not among them: the list and the restore
name it, before and after, and it is restored on its own. When some of them are on a
drive that is not plugged in, plug it in and choose it again, into the same
folder: this restore is not kept to continue. It says how many other files your drives hold that
are not in it.

The question is over when you answer it, or by itself when a scan finds that the change was undone: every file is
back as it was, has been changed again by you, or was thrown away. The scan says so, and nobody is said to have
made the change. One or two files deleted in those days and not put back, or one in ten of those that a change which encrypted
nothing had hit, do not keep it open: they are named. While a single file looks as an attack
left it, it stays. Encrypted files that came with an attack and that you clear away afterwards count for nothing: no scan warns of
them and no backup stops, and only `restore --deleted` brings them. **Back up
anyway** says how many files it copies, and the copies already on the
drive stay as they are.

The same counts for files that change while a backup runs, which it reads
again as it comes to them. Once they are many, it copies no more changed files, and asks as
above: also in the next backup, to whichever drive. No drive is named to be plugged in until you
say whether it was you. The few that it had copied by then are part of the
change; the versions from before stay on the drives, and the restore
brings those. In a first backup no drive has the files as they were before, and BRODALF says so.

"Many" means a quarter or more of the files whose copies on that drive
were up to date, counted over all your backup roots together and over
each root on its own, and only once there are at least 50 such files. Of 10 to
49 files it takes nine in ten that changed, nine in ten of which look
encrypted now: they were text or of a known type of file and are neither any
more, or are noise, as a whole or behind their first bytes. So editing, tagging or tidying a small
collection trips nothing, and fewer than 10 files never do. A drive that holds fewer than 50 of your files, such as a
new one, is counted over every drive instead. A file counts as changed
when its contents changed (by its checksum, not its date) or it is gone
from its folder. Only files found gone since the last backup to that drive
that went through count, so what you delete week by week never adds up to
a warning; a backup that was refused did not go through, so files that go
missing over several scans in a row do add up. Once you say the change is
yours (**Back up these changes**, or `--accept-changes`) its deletions are
settled for every drive. Files a skip rule leaves out never count, not even
when you delete them later. A smaller change than that is backed up without a
question, as any other edit is.

A backup never fills a drive to the last byte: it leaves room for the
database's own copies (512 MB by default; **Settings > Space kept free on
each drive for the database's copies**), and on top of that for the lists
beside them, for BRODALF itself when this version is not on the drive
yet, and for the next copy of every other database backed up to the same
drive (as big as its newest copy there). Files that don't fit wait for another drive, and each drive
gets whatever it is missing, so a big folder spreads across as many drives
as it needs. Before its first file, a backup puts a copy of the database onto
the drive as `catalog-r<number>-<letters>.brodalf`, next to the older ones,
once SQLite's own check of the database finds it sound, and reads it back;
at its end it puts another one, which has all that it did, and takes the one
from the start away again. So the drive alone gives back every file that is
whole on it, also when the backup is cut off and the PC is lost with it. None
goes there first when the newest one there knows every file to be copied, and
none at the end when nothing changed since. When the first one cannot be
written, the backup goes on and says what that means. The number
goes up with each change; the letters stay the same until a database is
recovered from a copy or used apart, so the copies of two that went separate
ways are told apart by their names. A database damaged
inside is not copied: the copies on the drive stay the last good ones, and
the backup says so, so you can recover from one of them.

Those copies add up, one per backup, as none but the one from a backup's start
is ever removed (a backup that is cut off leaves that one). A drive's
details (and `brodalf-cli drives`, `status` and `places`) say how many
there are and how much space they take, and warn when the free space is
getting near what is kept free for them. On an extra place they count
against the size limit you set, with the lists beside them and the
program, and the limit keeps room for the next one. The program goes to
an extra place with a limit only while it fits there beside the starred
files that still wait, so BRODALF itself never takes a small limit's room
from them.

A file that is mostly empty space that takes no room (a virtual machine's
disk, some databases: a *sparse* file) keeps that empty space out of its
plain copies too, on drives that allow it, and whether it fits is weighed
by the room it really takes. FAT32 and exFAT drives cannot leave space out,
so there it takes its full size. Its checksum is of every byte, and it
reads the same either way. A restore leaves the empty space out again where
the disk it goes to allows it, and weighs the room by the data alone. When a
file does not fit there, the ones after it that do are still restored.

### Backing up to several drives at once

With two or more drives plugged in, **Back up to every plugged-in drive**
backs up to each of them, one after another, as it starts. Tick **Back up
to several drives at once** (on the **Local backups** tab) or pick
**Settings > Several drives at once** and BRODALF instead reads each file once and writes it to all
the drives at the same time. That is quicker, but the PC works harder
while it runs: the USB ports, memory and processor are shared by every
drive at once, so other programs may be slower, and the backup goes at the
pace of the slowest drive. BRODALF says so before it turns the option on,
and Settings says so beside the choice.
A drive that fails to write a file does not stop the others, and neither
does one that is unplugged: the end says which drive went and how far each
of them got, with **Back up to ... again** for the one that is not done.

### Starred files and extra places

Star the files and folders that matter most (**Star it** on the **Files**
tab, or right-click in the tree). Starred files are backed up to
your drives like every other file, and also to your **extra places**: a
second, secondary kind of backup, such as your Dropbox, OneDrive or Google
Drive folder on this PC, a network share or a folder on another disk.

Add one on the **Starred files and extra places** tab with **Add an extra
place**: pick the folder and describe it well enough to tell it apart
later, in at least two words (like "Dropbox folder on the laptop"); BRODALF
refuses a description that is too short. You can give it a size limit, so
a small free account does not fill up, and have every copy there
encrypted. Back up to it like a drive (**Back up starred files to it**).
Only starred files go there, plain files in their folders, and nothing
there is overwritten or deleted either.

BRODALF only copies files into the folder; it talks to no cloud service,
and the folder's own app does any syncing. Copies in an extra place can be
restored, but they never count toward the copies you want or the full
copies, and BRODALF never suggests plugging one in to get there. The tab
lists what is starred, and for each extra place whether it is found now,
its limit, how many starred files are there as they are now, what is
waiting, what would go past the limit and the space it uses. **It is
gone** marks an extra place that is no longer there: BRODALF stops copying
to it, and your full copies do not change, since it never counted toward
them. Its details window is called **Extra place details** and asks for a
description instead of a name; it says what uses the place's space: the
copies of starred files, and BRODALF's own (copies of the database, their
lists and the program), which count against the limit too. A file's details
list extra places on a row of their own, apart from the drives plugged in.

A scan leaves out BRODALF's own copies when an extra place sits inside a
backup root (a Dropbox folder in your home folder, say), so they are not
backed up again as new files. Which of the two you set up first makes no
difference.

### Full copies and files at risk

You choose how many copies of every file you want (by default **2 copies**)
in **Settings** or the **Files at risk** window; they are kept in as many
different places. Each separate physical drive is a place of its own, so a
file on two different drives has 2 copies in 2 places. Folders or
partitions on one disk count once, as one copy and one place. Where a
drive is kept (its details, optional) is only a note for you: two separate
drives in the same drawer are still two places. BRODALF never asks where a
drive is kept, and setting up a drive does not ask it. A copy counts when BRODALF last
saw it good, whether or not the drive is plugged in right now.

Setting up a drive on the same disk as a drive already set up (another
partition of it) asks first, with **Choose another drive** as the
default; the command line says so as it sets one up. Under **Local
backups** such a drive reads **Same disk as** the other one, in amber, and
the full-copy bars never name it for a copy its disk already gave: each
bar names the drive that really holds those copies. Nor is it one of
**Every plugged-in drive** in the **Back up** menu, nor the drive the main
button suggests: the menu says why. It is both while it can give files a
copy that counts and the other drive on the disk cannot take as many (it
is unplugged, or too full). The **Next backup** tab for it says so
first, and how many of the files a backup would copy gain a copy that
counts; when none would, it says that instead of the usual count and its
**Back up to** button is greyed, as for a drive where nothing fits (a
drive on the same disk as your files is treated the same way). The disk is
looked for through what stands for it: a `subst` drive letter, a link, a
share of this PC (by any of its names, mapped to a letter or not), and a
disk in a file (a VHD or VHDX, also one inside another; on Linux a file
mounted through a loop device), which is on the disk that holds the file.
What cannot be seen through: a share of another computer, two drives in one
Storage Spaces pool, and, of a volume spread over several disks, all but
the first. Two drives plugged in
together are told by the device each is on, whatever their disks say of
themselves. Otherwise a disk is told by its serial number (with its model
and size), else by its partition table's own ID (the MBR disk signature or
GPT disk GUID, with the disk's size), else by the serial number of the
volume, so two of its partitions count once also when they were never
plugged in together, and a drive on the same disk as your files does not
count for them. In doubt two are taken for one, as a copy too few is safer
than one too many: a disk and its sector-by-sector copy count once until both
are plugged in at once. Two disks used one after the other that look alike (one
dock or USB case gives every disk in it the same number, sticks written from one
image have the same partition table ID) are asked about (below), and are two once
you said that the second is a new drive and the first was plugged in again. They stay two
when you format one and set it up again as the drive it was. A disk with the same
partition table ID but another serial number (one disk in two USB cases, or
a disk and its clone) counts as another one, and the window's headline,
`need`, `at-risk`, `status` and `drives` say that the two may be one
(`need` and `at-risk` end with 2) until both are plugged in at once for a
backup or a check. Where
a disk tells nothing of all this, `drives` says that a drive on another
partition of it cannot be told apart from one on another disk unless the two
are plugged in together. What was learnt once is kept.

Marking a drive lost or broken names the drives on the same disk: if the
whole disk went, they went with it, and their copies count until they are
marked too. The window app asks about marking them next; the command line
gives the `drive-lost` command for each, and `drives`, `need`, `at-risk`
and `status` keep saying so until they are marked.

The **Files at risk** button shows how many files fall short, or "none".
It opens a list of those files, fewest copies first, and the drives that
would help most, with where each is kept. **Files at risk** on the
**Next backup** and **Local backups** tabs opens the same list. **View > Largest files**
lists the biggest files, which BRODALF backs up like any other.

![Files at risk](docs/images/gui-files-at-risk.png)

### Drives

A drive is recognised by the `BRODALF.media` file on it, not by its letter.
When a disk BRODALF does not know is plugged in, it says its name, its size
and how much of it is used, and asks whether to set it up as a backup
drive: **Set it up as a backup drive**, **Not now**, or **Never ask about
this drive**. Setting it up asks for a name (the disk's own label to start
with), then makes BRODALF's own folder on it, touches
nothing else on the disk and backs up to it. For a whole drive it first asks
whether to test the drive (below): **Back up now** (the default; the
test can be run later from the drive's **More** menu) or **Test it
first**. Whether the drive is encrypted
is chosen then and cannot be changed later. **Settings > Ask again about
the drives you said never to ask about** (shown when there are any) undoes
**Never ask**.

Each time a drive is plugged in BRODALF reads what the disk says about
itself and keeps the latest reading in the database: make, model, serial
number, firmware, bus and size; the volume name, serial and file system;
and SMART health (the drive's own failure prediction, temperature, hours
powered on, power cycles, bad sectors and SSD wear), where the disk passes
it through. Every drive can also have a free-text **where it is kept**
note in its details, such as "Box 3, garage shelf"; the places other drives
already have are offered in a list. It is a note for you only and never
changes how copies or places are counted.

![Drive details](docs/images/gui-drive-details.png)

**Drives** (or a drive's submenu under **Tools > Backup drives and extra
places**) shows where each drive stands, from the database alone, so it
works with the drive in a box: what it holds, what changed since, its last
backup and check, copies found missing or damaged, and its total, free and
kept-free space. Its details window puts the name and where it is kept at
the top, then the facts as a form, one label and its value to a row, under
**This drive**, **Where it stands** and **The disk**; when the drive's own
health says to replace it, that advice is under them in the warning colour.
**View > Status of every drive** puts every drive in one
table, and the **Local backups** tab shows them all as a list. **File >
Export the file list (CSV)** writes every file and the drives holding it,
for a spreadsheet.

A drive that is lost or broken can be marked so (**Mark it lost or
broken**). BRODALF first shows what that does to each full copy, and how
many files then have no copy that counts on any other drive (one that is
lost, or looks wiped, has none); once
marked, its copies stop counting, and the current version of each file
it held is backed up again to the other drives; older versions that only it
held are not, since they are no longer in the backup roots. If it turns up
again, **Found it** makes its copies count again, and offers to check it.

A drive whose disk looks different from the one set up (another serial
number or size) is asked about before its copies count. A drive that was
wiped or reformatted keeps its name and place when it is set up again:
BRODALF offers to take it as the same drive, its old copies marked missing
(on the command line, `drive ... --wiped NAME`). A drive whose ID file
was lost or damaged, with its copies still on it, is set up again with
`drive ... --same NAME` on the command line: its ID file is written back
and its copies keep counting, each due to be read back (`verify ...
--unread`). Neither takes a disk that says it is another one: a serial
number or size other than the drive's as last read, for `--same` its
volume's serial number too, or the disk of another drive (its serial
numbers, or the copy of the database last put on that drive). Those are
refused, `--yes` or not, with what differs; a drive last seen at another
folder is only said. Which of the two it is, is not left to you to know:
with none of its copies left on the disk as they were written, only
"wiped" is offered, and with some left only "with its copies". Once a drive is set up again, an older ID file of it
(on the disk it was on before, or on a copy of it) is never taken for it,
and its copies are not counted again. In the window app the wiped question
comes before the name, and says that the old copies went with the wipe. Its
default is the drive that the disk is by its own numbers. Where nothing but its
make and size, or one number that other disks can have as well, speaks for one of
your drives, **No, set it up as a new drive** comes first and is the default, then **No, it is
another disk, not for backups**. Whatever you answer, the copies on the other drives that it may
be count again once each was plugged in: that alone shows that it is another disk, so a wrong
answer never has a file counted twice. A drive plugged in while
BitLocker keeps it locked is not taken for a wiped one, nor for a new disk:
nothing on it can be read, so the window says "Blue WD is locked by
BitLocker: unlock it in Explorer", watches for the unlock while that
message is up (and when you come back to BRODALF after closing it), and
then reads the drive as if just plugged in. The command line says the same
and does nothing with it (exit code 4), and no copy on it is marked missing.
Drive names are kept unique, and cannot be empty or hold a line break or
another control character.
A drive on which the files copied last are missing, while the newest copy of
the database on it is from before them, is an older copy of itself (a clone,
or an older image put back): its copies stop counting until a check has read
every one of them.

A drive letter or folder is only where a disk was last, never which disk
it is. When a camera card gets the letter your backup drive had, a folder on
it can be a backup root, and a new drive that gets the letter of a backup
root's disk can be set up as a backup drive; BRODALF compares the disks.

Before each backup to a drive, BRODALF looks whether every copy recorded on
it is still there, by name and size: it goes through the drive's folders once
and compares. So a file or folder you deleted, moved or cut short on the drive
by hand is found by the next backup to it at the latest. BRODALF says how many
copies are gone and from which folders, and the same backup copies those files
again. It cannot when a file is not on the PC any more, or for an older
version: when that was the only copy, it is named. A few small copies are read
through as well, others each time, for a second at most; all contents are read
only by a check.

The same look is made when a drive is plugged in, if its folders are listed
within a second and a half. On a drive with very many folders, or a slow one,
only a few dozen copies are looked for then, and all of them when one of these
is not right. Going through 10,000 folders takes less than a second once
Windows has them in memory and a few seconds on a drive just plugged in; a
slow USB hard disk may need a minute or two. When it takes a while, the
progress shows how far it is, and you can stop it: nothing is marked or copied
then.

`drives`, `status` and the window say when each drive was last looked through;
a check of every copy counts as that too. `need`, `sets`, `at-risk`, `status` and
`export` count the copies as they were then, and add a line with the time for a
drive that is plugged in and was not looked through since, and for one that is
away and was last looked through more than a day ago. In the window the card of
such a drive that is plugged in says "Up to date as of" that time, with no green
tick, also when the look is more than an hour old. What was deleted on a drive
since is not known before the next look.

A folder on the drive that cannot be listed says nothing about the copies in
it: they stay as they were, and BRODALF names the folder. Files you renamed or
moved on the drive are found by their contents and count again where they are;
nothing you put there is moved. Where they cannot be read (an encrypted drive with
no passphrase given) BRODALF says what a whole folder is called now, so that you
can give it its old name back. The newest copy of the database on the drive is
looked at too: when it is gone or was written over, BRODALF says so, and a
backup puts a new one there.
What a look finds stays in the database, also
when it was a command that only looks (`need`, `tree`). If that cannot be
written just then, as another BRODALF is using it, the command says so: check
the drive, or run it again later.

A copy that **could not be read** is not a damaged one: what it holds is not
known. Such copies do not count until they could be read again, and they have
their own count in `check`, `verify`, `status`, `drives` and the window. When
the drive answered with an error it **gives read errors**: do not rely on
it, and back up to another drive. `need`, `at-risk` and the window name
another drive instead of it. A loose cable or a bad port can cause this too:
try others, then check the drive; once a check could read every copy, the
drive is as good as before. A copy BRODALF has no permission to read, or that
another program has open, says nothing about the drive.

A drive on which many copies were encrypted, renamed or replaced by other
files, or most were cut short, **looks hit by ransomware**. Nothing on it counts any more, and
BRODALF writes nothing to it: a backup to every drive leaves it out and
goes on to the others. The window says so in a message as the drive is
plugged in, and in red above the tabs; `need`, `status`, `drives` and
`backup` name it (`need` and `backup` end with exit code 2).

That is not said of a drive that was emptied and filled again, or used on
another PC, since the open database last knew it: the copy of the database on
the drive tells what is there, and nothing is called missing, damaged or
replaced before it was asked. When that copy is damaged, or needs a passphrase
you did not give, BRODALF says that some copies there **may be newer or
damaged**, counts none of them, and neither moves nor writes over anything there.

When a drive does look hit:

1. Unplug the drive at once, and plug in none of your other backup drives
   until the PC is clean: what encrypted this one may still be running. The
   window's button does it; until you say **This PC is clean...** there, it
   starts no backup, check or restore, and brings in nothing from a drive.
   It is the same when a folder on the PC was hit.
2. Once the PC is clean, plug the drive in and check every copy on it
   (**Check every copy**; `check family.brodalf E:\`). The copies that are
   whole count again, and the next backup writes the others again, beside
   what is there now.
3. When its ID file is gone too, set it up again first (**Set it up
   again...**; the command line gives the command): as that drive with the
   copies it has left, or, with none left, as wiped.

A drive copied to another disk (cloned) has the same drive ID on both. With
both plugged in, or when the drive turns up on another disk than before,
BRODALF says so once and its copies stop counting, as the two may differ.
What was on the disk it was on before is not forgotten: that disk is listed
under the drive as its other disk ("Blue WD (other disk)", with its model,
serial number and when it was plugged in last), and what only it has is said
to be there, not lost. **Do not erase it or give it away** until BRODALF says that
what it put on it is on your drives too (it does not look at your other files there). It says so only when it is certain: this
database knew all that was on the disk when it was plugged in here last, nothing
tells that it was used with another copy of the database since, and a drive that
counts holds every version. After a PC was lost and the database recovered, or
when another PC works with it too, that is not known until you plug the disk in
again, and BRODALF says to keep it. Plug it in to get files back from it: with both plugged in
a restore looks for each file on both, and `--drive X:\` reads that folder.
It does not count as a second copy, and nothing is backed up to it, until you
make it a drive of its own (below). If you no longer have it, say so in the
window's warning, or with `drive-lost family.brodalf "Blue WD (other disk)" lost`.
A drive in another USB case, which gives it another serial number, is known
by its partition table and its volume and goes on counting; so does a
sector-by-sector copy plugged in instead of it, as long as the files copied
to the drive last are on it.
To keep one of them, unplug the other and check it. To keep both, make the
copy a drive of its own: the window offers it, and on the command line it
is `drive family.brodalf X:\ "Second drive" --new`. The copies on it are
not copied again: they count once they were read back (the window reads
them at once; `check "Second drive"` on the command line). Its old ID file
stays beside the new one as `BRODALF.media.copied`. The other disk goes on
as the drive it was, with what was recorded on it. A drive that hides file names cannot be split this
way.
After a wiped drive is set up again, its next backup writes each file's
current version at its own plain path again; an older version whose copy
went with the wipe is listed at its `.versions` name, still missing.
Nothing on the drive is overwritten. On the command line, a folder where a
drive was last seen but that holds none of its copies (a
wiped or reformatted drive) says which drive that was and gives the
`drive ... --wiped "NAME"` command, and so does the refusal of a name that
another drive has, and a drive named by its name whose last folder is
there with no drive ID of this database.
A drive whose own disk is found so, by two numbers that do not come from one
another (its own serial number, and its partition table's ID or its volume's
serial number), with none that speaks against it, without its BRODALF folder or with the folder and none of its copies in it, **looks
wiped**:
its copies stop counting, the window offers **Set it up again...**, and
`need`, `at-risk`, `status`, `drives` and `backup --plugged` name it with
the command. It ends `need`, `at-risk` and `backup --plugged` with 2 only
while a file is short of the copies you want. The drives plugged in are
looked at again before and after every scan, backup, check and restore, and
when you come back to the window, so one formatted or emptied while BRODALF
is open stops counting then. A drive whose ID file is damaged or missing
shows as not plugged in; while its disk is there a bar above the tabs says
so, with **Set it up again...**.
It makes no difference at which letter or folder the disk turns up, whether
the drive was set up in a folder that is gone now, or whether another drive's
BRODALF folder was copied over its own. When the disk looks like the drive's
but does not say for sure that it is, it may be the drive, wiped, or another
disk: one of the same make and size that says no serial number, one with the
same serial number and another partition table, as a second disk in the same dock,
USB case or card reader has, or one with the same partition table ID alone, as
sticks written from one image have. The drive then **may be wiped**: its copies do not
count for now, which does not mean that they are gone. If the drive is at hand, plug it
in: that settles it for good, and its copies count again. Else say what that disk is
(**Say what that disk is...** in the window): another disk, as a new drive (`drive ...
<name> --new`) or not for backups (`drive ... --not-for-backups`, or **Never ask about
this drive** in the window), or the drive itself, wiped (`drive ... --wiped NAME`). Told
that it is another disk, BRODALF does not ask again; the drive's copies count from when it
was plugged in once, and until then `need`, `drives` and the window say **Plug it in
once**. If it never turns up because that disk was it after all, mark it lost: its copies
did not count meanwhile. Where the disk there says nothing at
all of itself, such as a folder nothing is mounted at, BRODALF only asks, and
the copies count. A drive that turns up again with its
BRODALF folder counts again, as it did before.

Leave the BRODALF folder on a drive where it is. If you moved it into another
folder, or renamed it, BRODALF looks for it on that drive, two folders deep,
before it says that the drive looks wiped, and tells you where it is and where
it belongs (**Put it back...** in the window). Its copies do not count until
you moved it back, and the drive is not set up again meanwhile. A folder
renamed inside it is named too, with its old name: give it that name again, and
the copies in it count again. On the command line a folder moved as a
whole can also be used where it is (`restore ... --drive "E:\Backups"`).
If a drive was set up again as wiped and its old folder turns up after all, as
when another disk was taken for it, that disk is known as soon as it is plugged in:
the window asks at once whether its copies are to count again (**Have them
count**), says so in a bar above the tabs until they do, and asks before a restore
too, so that it can use them; a restore that waits for the drive then goes on. On
the command line `need`, `status`, `drives` and `backup` say it with the command
(`drive ... --new`), and `restore` and `take-in` use the folder without being
asked. It is a drive of its own from then on ("Red, older copies"), beside the
one that was set up in its place; a drive that hides file names becomes that
drive again instead, and the other disk one that is known besides, whose copies
count after a check. The folder can also be put back in place of the new one on
the same disk. Nothing in either folder is overwritten.
Nothing waits for a drive that looks wiped: a restore, `restore-plan`,
`tree`, `search` and `versions` say which files were only on it instead of
asking for it, and `preview` says that a backup copies its files again once
it is set up. If its disk is set up as a new drive instead, the old drive's
copies are gone for good; mark that one lost (`drive-lost`).

On Linux, as on Windows, a drive folder on the same file system as your
files counts as the same disk (its file system UUID, read from
`/dev/disk/by-uuid`, is its volume serial); where no UUID can be read, the
disk's serial number and model are used as before.

**Testing a drive** checks that it holds what it says. Some drives, mostly
cheap USB sticks and memory cards, say they are bigger than they are and
quietly lose what goes past their real size. The test is offered when a
whole drive is set up and from the drive's menu (**Test the drive**), and
never starts by itself. It fills the drive's free space, less what BRODALF
keeps free there, with test data: BRODALF's own files in a folder of its
own on the drive, never copies of your files, and not encrypted, so it
needs no passphrase. Then you unplug the drive and plug it in again, and
BRODALF offers to read the test data back and compare it; after the replug
what is read comes from the drive itself, not from what Windows or the
drive kept in memory. Afterwards BRODALF deletes its own test files and
their folder, and nothing else; **Remove the test data** in the drive's
menu does the same without reading them back. Both steps can be stopped,
and on a big drive the test takes hours. While test data waits to be read
back, nothing is backed up to the drive. A drive that fails (it refuses the
test data, reads it back wrong, or no longer shows up as itself once
plugged in again) is marked **Failed the drive test**: its copies stop
counting and nothing more is backed up to it, until it passes a new test
that covers as much of it as the one it failed (free up room on it first).
A test whose writing was cut short (the drive went away, or was full well
before its free space said) can fail a drive but not pass it: what is there
is read back, BRODALF says how much of the planned size that was, and an
earlier result stays until a full test. The test file it was still writing
is removed when the drive is plugged in again. When the drive was not
unplugged between the two steps, or the system does not tell, the result
says so: a pass then says less, as the drive may have answered from its own
memory.
On a drive that holds less than it says, the test data can overwrite what
was on it already, so test a drive before you rely on it.

**Compressing a drive** is optional and never starts by itself. **Compress
the copies on it** (a drive's menu, or **Compress copies** on the Local
backups tab) turns on Windows' own file compression for BRODALF's folder on
the drive. The copies stay ordinary files that any Windows PC reads without
BRODALF; they just take less room, and backups after that compress the
copies they write where that saves room. Documents often shrink to half or less; photos, videos, music and zip
files barely shrink. It takes about as long as reading and writing every
copy, and the same menu turns it off again. Encrypted drives are left out,
since encrypted copies cannot be made smaller, and so are exFAT and FAT32
drives, which cannot compress files.

### Checking a drive

Checksums are what BRODALF trusts, not file names or dates. **Check drive**
reads the copies on a plugged-in drive and compares each one's size, time
and checksum. It offers two choices:

- **Check every copy**: reads every copy. Takes a while on a big drive.
- **Check copies not checked lately**: the copies not checked in the
  last 30 days, and new ones, so a full check can be spread over time.

When a plugged-in drive's oldest check is older than **Settings > A
plugged-in drive offers a check of its copies** (every 6 months by default), BRODALF
offers a check. A copy never checked since it was written comes due a
week after it was written. After a backup, **Check what was just
written** reads just those copies. Before reading a copy, a check asks
Windows to drop what it still holds of that file in memory, so the read goes
to the drive; the drive's own cache can still answer, so unplugging the
drive and plugging it in again first is best. A copy a check read back and
found good counts as **read back**, solid in the full-copy bars. A copy
found damaged is written again by the next backup
to that drive, if there is room on it: the damaged file is moved aside,
whole and kept, under `.versions` with `.damaged` in its name, and the good
copy goes back to its usual place.

### Deleted, damaged and in-use files

When a scan finds files gone from your backup roots, BRODALF says so and
offers **View > Deleted files**, where you can keep tracking them (they
stay in the database, with the drives that still hold them) or forget them.
Forgetting changes the database only; their copies stay on the drives. No restore has
them any more, also none to a date when they were still there: that one says how many
were forgotten since and in which folder of the drives to look for their copies, and ends with 2.
Nothing is ever dropped from the database without your say. A deleted file
put back where it was is not counted as new at the next scan, which says
it is back; nor is a file kept beside another with **Keep both**: the scan
says its contents are backed up already, and it gets a copy under its own
name at the next backup.

**Tools > Check files for damage: read every file again...** (a bit-rot scan) reads every file again, including ones whose
size and time did not change. A file whose checksum changed anyway is
damaged on this PC's disk, or a program changed it and kept its dates (some
write their data files through the PC's memory, as scientific programs and a
few databases do); BRODALF cannot tell which. On exFAT and FAT32, where nothing would show that a
program did it, such a file is a new version instead, named by the scan, and
the earlier one stays restorable. **View > Damaged files** lists
them: **Back up this version** when the change is yours (`--accept` on the
command line), or restore the good copy from a drive; one no drive has a good copy of can only be kept. A
file such a scan could not read is listed apart (`scan --bitrot`): it was
not checked. **Put the good copy back in its place** restores the
good copy beside the damaged file first and checks it; only then is the
damaged file renamed (to "name (damaged date).ext", in the same folder) and
the good copy put where it was. If the restore fails, the damaged file stays
where it was, and the end of the restore says so.

A file that a program writes to all day (a log, a virtual disk) is backed up
as it is at each scan. A file another program keeps for itself, whole or in
part (as Outlook may its .pst), or that BRODALF has no permission to
read, cannot be read, so a scan or backup skips it. The database keeps
that until a scan reads it: such a file counts as short of its copies,
also when an older version of it is on every drive, and the verdict, the
bars, **Files at risk**, `need`, `at-risk`, `pending` and `status` say so
(no drive can help until it is read). So it is with a file a stopped scan
did not come to, and a folder a scan could not look into is named until
one can. A line in the warning bar above the tabs names the files, with,
for those in use, a button to read them from a
**shadow copy**: a snapshot of the drive that Windows takes and no program
holds open (**Don't show this again** stops the line; the x puts it away
until the database is opened again). It is only offered, never started by
itself. On the button, Windows
asks for administrator permission, BRODALF copies just those files out of
the snapshot, scans them, backs them up again where the backup was going,
and deletes its copies; Windows deletes the snapshot. Windows takes one only
of NTFS and ReFS disks of this PC: files in use on another (exFAT, FAT32, a
network folder) are named, to be closed first, and the rest are read. **View > Files that
were in use at the last scan** shows the list again and makes the same
offer.

### Backup roots

Add as many backup roots as you like, from any drive or network share, in
one command or one at a time. Each is kept as a full path, even when typed
from the current folder (`Documents`, `../Photos`). One folder reached two
ways counts as one root: through a link, a mapped network drive letter and
its `\\server\share` path, or a `subst` drive letter and the folder it
stands for. Adding it the other way says it is already backed up, and a
folder inside a root (or holding one) is refused whichever way it is
reached. A root can be **stopped** (right-click
it): it is not scanned or backed up any more, but its files stay in the
database and their copies still restore. **Back up this root again** resumes
it. A root on a USB disk or network share that is often unplugged can
**Wait for its disk or network share** (right-click it): while it is not
there, scans skip it without asking, nothing in it is marked deleted, and
it is never looked for anywhere else. This stays on, also after the disk
is back, until you turn it off the same way. If a root moves somewhere BRODALF does not find it by its files,
**Tools > Change where a backup root is** records the new place in the database; nothing on
the drives moves. To back up a different set of folders, make another
database: any number of databases can cover the same folders, each on its
own.

### What to leave out

Scans skip temp files, caches and things a program can rebuild, such as
`*.tmp`, `~$*` Office lock files, `Thumbs.db`, `$RECYCLE.BIN`,
`node_modules`, `__pycache__` and `.cache`. There are two lists: one for
every backup root (**Settings > What to leave out in every backup root**)
and one per root (right-click it). One pattern per line, `*` and `?` as
wildcards, a trailing `/` for folders only, and a `/` in the middle (like
`Photos/Exports/`) or at the start (like `/big.vhdx`) for a path inside a
backup root. A `**` folder stands for any folders, or none: `/Notes/**/n*.md`
is a name anywhere in Notes, and that is how a root taken in by a folder
above it (`add --take-in`) keeps its own name rules, to its own files only.
A list holds up to 16 KB; a longer one is refused whole, never cut. A
left-out file or folder that is renamed or moved inside its backup root
stays left out, again and again, when a line of yours says its name
(`/Taxes/`, `Docs/key.txt`, `Private/`): the scan finds it by what the file
system says about it (so on the same disk), says where it is now, and
changes the root's own line that names it. Where a line for that name in
any folder (`Private/`) or a line for every root left it out, the root's
own list gets a new line for it. That line goes with the one it came from:
take `Private/` off its list, or reset the list, and the folder is backed up
again under the name it has now, however often it was renamed. A line you
wrote yourself stays. If another line still leaves out something that the
line you took off left out before, BRODALF names it and that line when the list
is saved. While
the file is still at its old path too, the new one is a second name of it
(a hard link) and is backed up. Moved into another backup root, it is backed
up there: that is where files go that are to be backed up. A name with a wildcard (`*.part`, `*.wip`)
does not follow: such names are for files as they are worked on, and
`thesis.wip` that gets its real name, `thesis.docx`, is backed up. If a root is pointed somewhere with **Change where a backup root
is** (`root-move`) and its files are found in a folder inside the new one,
at any depth, its skip lines follow them; if its files are not found there
and its skip lines name things that are gone, the root is not scanned or
backed up until you point it at the right folder or change its list (and
scan), so a left-out file never reaches a drive under its new name, not
even one still at its old path in the new folder. Every backup, `need`,
`at-risk`, `roots` and the **Next backup** tab name the root as left out
until then; `scan --gone` is not the way on here, since its files are not
gone. Of a file that is newly left out the
scan says that it is left out by a skip rule, not that it was deleted; it
shows among the deleted files, with its copies, for you to keep or forget
(once the rule is gone, the scan says it is no longer left out, and it is
backed up like any other file).
Until you forget it, a restore brings it back as it was when the rule began
(see Restoring). Each scan looks whether the left-out files it knows are
still there, by their names alone; one that is gone counts as deleted from then on,
and `deleted` names the command that shows the rule (`skip --root NAME` for
a root's own list); drive details count such files apart from deleted ones.
`skip --add` can be given more than once, and a line that would leave
nothing out (`/`, or only spaces) is refused. When a newer BRODALF leaves out more by default,
opening a database adds those lines to its list for every backup root,
even one you changed, but never a line you took out, and says once how
many it added; a list you emptied stays empty. **Largest files** and **Older versions using the
most space** (View menu) can leave a file out for you.

Files in OneDrive or Dropbox are scanned like any other; one that is
online-only (in the cloud, not on this PC) is left alone until it is on the
PC: no drive, yours or a new one, can take it before, so the window's
headline asks you to set it to "Always keep on this device" and scan.
Symbolic links and junctions are left out. A disk that Windows shows in a
folder instead of under a drive letter (Disk Management, "Mount in the
following empty NTFS folder") is backed up with that folder, and can be a
backup root or a backup drive itself; while it is not plugged in, its files
stay in the database as they were.

### Restoring

Select a file or folder and press **Restore**, or use the **Restore** tab,
which restores what is selected, everything or the deleted files, shows
which drives a restore needs, and carries on one that waits for a drive.
A backup root that cannot be found is offered its old place first, by name;
in any other folder it gets a folder of its own name. BRODALF scans it there
afterwards by itself, or asks whether to back it up from the new place.
Restoring one backup root
puts its files straight into the folder you choose; restoring several gives
each its own folder there. **Nothing in the destination is overwritten**: a
file already there with the right contents is skipped, and one that differs
is left alone and listed on the **Restore** tab, with the backed-up and the
existing file's size and modified time side by side, and which is newer.
The list keeps what earlier restores left alone too, until those files are
restored or you press **Clear this list**; restores that ran one after
another are reported together.

When the files live on several drives, BRODALF first shows which drives it
needs, in order, with where each is kept, and restores what the plugged-in
drives hold. Plug in the next drive and press **Continue the restore** for
the rest. When the files go back into the backup root itself, those not back
yet do not count as deleted, however the restore ended: the top of the window
and `status`, `need` and `at-risk` say that they are not here yet, until the
same restore brings them, or you say that they are right as they are
(`catch-up --keep`). It does not wait for a drive marked lost or broken: files only on
such a drive are counted apart.
Each file is read back from the first good copy that checks out: a copy
that does not is marked damaged and the next drive's copy is tried. Copies
marked missing, damaged or unreadable before are tried again, on the drives
plugged in, before BRODALF falls back to an older version, asks for another
drive or says that no good copy is left; those that read right count again. That
no good copy is left, of a deleted file or an older version, is said only once every
drive was gone through for it, also for files that are in no list, as when you
copied one drive's files onto another by hand. Until then the drives not looked
through are named: plug them in before you give the file up. A check looks for such
files too, and takes them into the list. When a
file's newest contents were never backed up (after ransomware, say), the
newest version that was is restored, and the summary counts those files.
So it does when the newest is only on a drive marked lost or broken. When no
drive holds a file itself but one holds the same contents under another
name, those are restored. A restore also runs when the disk the database is
on is full or read-only: it then says that what it notes is not kept.
Files that a skip rule leaves out now, and that a drive holds from before, are
part of what is restored: they come back as they were when the rule began, and
BRODALF says how many they are and since when they are left out. The window asks
first whether you want them too; `--without-left-out` restores without them, and
says so. One that is there already is left as it is, whatever is in it now.
A restore does not bring back files that you deleted from their folders before: the window
asks about them, and the command line says how many there are.
**Restore deleted files** brings back deleted files as they were
last seen, all of them (**Restore all...**) or those you select (Ctrl+A
selects every one). One that no drive holds is named, and the command line
ends with 2. Right-clicking a version restores just that one.

After many files changed at once, as when ransomware renamed what it
encrypted, the files that are gone are not in a restore of what is in the
folders now. And files that were encrypted a few at first, and backed up like
that before there were many, would come back encrypted. Restore says so first, and **Restore
everything...** (or a backup root or folder, also one that cannot be found any more) offers all of it, with the files of that
change as they were before it and every other file as it was last (`restore --before-change`). **Restore the changed files as they were...** on the **Restore** tab brings
back those alone, and says how many others are not in it.

It can still be undone after such a change was backed up, as the drives keep
the older versions. The backup that took it in says how. **Restore
everything...** (or a folder) first says on which day many files changed at
once, and offers everything with the files that this hit as they were before it, and every
other file as it was last (`restore --before-change`); **Restore the changed files
as they were...** brings back only those that the change hit.

If you said that such a change was yours, it stays, unless a third of its files or more look encrypted: every
restore, `catch-up`, and a recovery bring the files as you left them, and say when you said so. If a few in it look
encrypted, they are named, and only those can be in question. Only
its own date undoes all of it (`--before-change --before "DATE"`, or that choice in the question), also when something
encrypted files the day after.

What the change hit is told file by file, by what the files hold. A file that was text
or of a known type and is noise since was encrypted, in whichever scan that was found: also
the first one or two, and the last. So was one that begins as it did and is noise where its type
has none, as many attacks leave the first bytes of a file, or every other block, down to pieces of a few
dozen bytes in texts, tables, office files and photos; and one that got
an ending of its own behind its name while the original went, whatever is in it.

So were files that came under quite other names (random ones, or with an ending in the place of the old one)
as about as many went from the same folders in the same scan, when they look encrypted and have something in
common that no file there had before: the ending, or names without one, or that they are not what their ending says. The originals
come back then, and the new files are left out and named. Your own encryption, packing, converted
photos, vaults, caches and downloads are not taken for that.

A file that is whole as far as its type can be followed may still be of the change, or your own
work: that goes by the scan that found it. What the scan (or the backup) that raised the warning found
comes as before the change too, and so does what a scan found that saw files get encrypted and a quarter
of all files changed. Your drives keep the newer versions: the restore names those files, and gives the command
that brings just these versions into another folder (`--before-change --before "DATE" --not-sure`), or
**Restore their newer versions...** in the window. A readable file that a smaller scan found
together with encrypted ones comes in its newest version, and is named. Only what other scans found, in which
nothing looked encrypted, is called your own work: it comes in its newest version, and is named.

Files that are gone from their folder since such a change began, with none of these
signs, may have been taken by it, or deleted by you. They are not in the restore, and are named, and the command line ends with 2; `restore --deleted` has them.
A file that you copied while it was being encrypted can come back under the name of the copy: then it is named with both names.
`deleted`, `changed` and the window never call the originals of such a change deleted by you: they say how many
went as files came that look encrypted.

Of some files it cannot be told by what they hold. Each of those is named too, with which version came, the drives keep the
others, and the command line ends with 2:

- files in which nothing says what they are: an encrypted vault, a file of a kind that BRODALF does not know;
- files that hold what is as random as noise where their first part was left: gzip, bzip2 and 7z archives,
  HEIC, AVIF, WebP and JPEG 2000 pictures, FLAC, and films whose index is at the start; ZIP archives, office
  files, PDFs and films of which only some blocks in the middle were encrypted, or stretches of a
  megabyte with as much left between them.

Files that you encrypted yourself, or a vault, look the same as what ransomware leaves. An attack is undone without
touching what you did weeks before it: each file comes back as it was just before the attack, your encrypted
ones too. Files that got the ending of a program for that behind their name (`.gpg`, `.7z`, `.age`, `.aes`, `.pcv`) are never taken
for part of an attack that does otherwise, however near. Files that you encrypted in place in the same week may be: they come back
as before that, and are named. Your own encryption is undone too only when you ask for a date before
it. Where several such changes are known, Restore names each, with its own date; and what a restore leaves as another change
left it, it says.

What is said of your drives goes by the copies on them: how many of the files they hold as they were before, which were
never backed up so, and which only a drive has that you marked as lost. A way back is offered where there is one. And
what a restore says is as it was before is in its place by then; what waits for a drive is said to.

Every restore counts: each file that was there in the state you asked for is restored, there already, waiting for a
drive, never backed up, or named as left out with the reason. Should one ever be none of these, BRODALF names it, says that this
is a fault of its own, and the restore does not count as done (the command line ends with 2).

If an attack hits nothing but such files and leaves their names, no scan calls it one by what they hold: then only
their number counts, a quarter of all. And one or two such files that a scan finds with no other are not spoken of. Where a change encrypted nothing (files deleted, or rewritten as what they were), it is
all that its scans found, and what scans in the week before found that hit fewer files at
once: ransomware can begin that way. On the command line `changed`, `restore` and
`restore-plan` give the command to use, and `--before` with a date for every file as it was then.
A restore to a date within a week of such a change also says how many files that were
there in the week before that date were gone by then, and offers the date before they
went: that may have been you, or the first few files of an attack. Files that were
moved, or whose contents are there under another name, are not among them.

Fewer than a quarter of the files stop no backup. But BRODALF finds what was rewritten or
replaced a few at a time and looks encrypted since, on this PC as on a new one that has the database from a drive:
10 files or more in one scan, or in several scans of a week. The home page, `status`, `need` and `changed` say how many
there were and since when, and Restore offers the files as they were before. A restore of what was backed up last that
holds such files says so in its result, with **Restore them as they were...**, and
ends with 2 on the command line.

Of fewer than 10 only Restore and `restore` speak, as you may have encrypted them yourself: when three or
more files that a restore brings look encrypted, though an earlier version of each does not, or they came as others went, it
says how many and which, and how to get them as they were; those of one week together, and those of up to
five weeks while no scan in between found that it was over, or with the same ending of their own; the command line
ends with 2. One or two such files are not spoken of. If it was you, `catch-up --accept-changes`, or **I made
that change** in the window, ends all this, and it is not asked again.

On the command line `restore --before` gives every file as the last scan or
backup before a date found it: under the name it had then, with its contents
and date then, files deleted since included. What no backup ever copied as
it was then is named. If the PC's clock was wrong around that date, it says
so.

**When a backup was cut off** (a power cut, the drive pulled out, BRODALF
ended), whole files can be on the drive that no list names yet. BRODALF looks
for them once: when the database is recovered from the drive, when what the
drive knows is brought in, and else when the drive is next plugged in. Those
that are a version of a file it knows count as backed up; so do those still
named `.brodalf-tmp`, which get their proper names. A drive that loses power can
lose what it was sent last, although it had said that it was written, and leave a file
with the right name, size and date and zeros in it. So the files written last are read
first, up to 128 MB of them (seconds; about half a minute on a slow stick), and one that is
not right does not count. Of the others BRODALF says how many were not read yet, and how
to have them read back (`verify --unread`, **Check drive...**).
A file that you edited between the scan and its copy comes back as it was
copied; once a later scan has seen the file, what that saw is its last version, and
what was copied then an older one. Files that match no version, and that no backup noted there, are never
taken for yours, as a person or ransomware may have changed them, or they are from
backups that this database does not know, and it cannot tell which is the newest: recover,
restore, `check`, `need` and `status` say how many there are and where, that a copy of
the database on the drive knows more, where one does (bring that in first), and
`leftovers` and **Show them** in the window name each with the file whose place
it has, until
you say that you have dealt with them (`catch-up --keep`; in the window
**Don't show this again**). No other file on the drive is changed. On an encrypted
drive with hidden names this needs the passphrase. Until each drive was gone
through, a file whose last version has no copy waits, and BRODALF names the
drives to plug in. And until what such a drive knows is brought in, BRODALF says
that "up to" so many files on it may be newer, and calls nothing safe.

**On a new PC** you may have only an older drive at hand, recover the
database and restore from it, and get to the newer drive later. Or two PCs
each go on with a copy of the database, and back up to the same drives. As
soon as a drive is plugged in whose copy of the database knows backups that
the open one does not, BRODALF says so and offers **Bring in what this drive
knows** (`take-in <database> <drive>`): the open database then knows every
backup, version, copy, drive and deletion that either of the two did, and the
copies that both made are in one list. What either found out about a drive (it was
emptied, set up again, is lost, or is well after all) comes along too, and the newest
news of each drive holds. Nothing on the PC or on a drive is
changed by that, and no drive asks about it again. The order does not matter:
restore first and bring in the rest later, or the other way round. If the files
are not back yet, a restore then brings each as it was last, with its last
name, and leaves out what was deleted. If they are, files on this PC can
be older than their last backup, or missing. BRODALF does not take those as changed or
deleted, backs none of them up, and the top of the window says that they are
**not brought up to date yet**. **Bring them up to date...** (`catch-up`)
puts the last versions in their folders from the drives plugged in, and gives
renamed files their last names. An older
file is first renamed to `<name>.brodalf-older`, and is taken away only once
the last version is in its place and a copy of the older one was read whole
from a drive plugged in just then; otherwise it stays beside, and BRODALF says
so and why. When the drives plugged in have only encrypted copies of some, it
asks for the passphrase, as a restore does; without it those stay as they are,
and BRODALF says how many wait for it. A file that is open in another program, is a link, or was never
backed up as it is now is left alone.

When the last backup of the lost PC was cut off, the database can know a file in
contents that never got to a drive. Then the last version that a drive has is
brought, BRODALF names the file and says that it is an older version, and
`catch-up` ends with 2, as a restore does. A file that no drive has in any version
is named as never backed up, for as long as it is not there, until you say that it is gone.
Neither is ever taken for one that you deleted.

When many files changed at once on the other PC, or before the PC was lost, bringing in
what the drive knows brings that in too, whichever drive came first. Then nothing of that
change is brought by itself: the files here stay, and BRODALF first says how many changed
and when. **Take the files as they were before...** (`catch-up --before-change`) is the first choice:
good files stay, those that the change hit, or that were found with it, come as they were last before
it, and your own work in its newest version. If you had said that the change was yours and nothing in it looks
encrypted, none of this is asked: it is brought like any other work, and that is said. What was new with it and looks like no known file is left out, and listed with the
deleted files. Only if the change was yours, **I made that change: bring the files as it
left them** (`catch-up --accept-changes`) brings them. A plain `catch-up` brings only the
files that the change did not touch, never one that looks encrypted since, and ends with 2 while others wait. A restore `--before`
such a change, back where the files were, settles it in the same way.

If the files are right as they are, say so there (`catch-up --keep`). The same goes for a
backup root you point at another folder.

A file changed in both places is named: yours stays, is backed up as it is,
and the other version is kept with its history; **Put the other version
beside mine** (`catch-up --both`) restores it next to yours. So are files
renamed or deleted in the other place that are here as they were; BRODALF
deletes none of them.

One thing it cannot do: two copies that were each set to encrypt only after
they went separate ways have different keys, so they stay two databases, and
BRODALF says so.

Working out what a restore needs can take a while with very many files. The
window stays usable meanwhile and says what it does, with a **Cancel**;
Ctrl+C stops it on the command line. Nothing is restored until it is done.

When the disk you restore to is unplugged partway, the restore stops and
says so; plug it in again and press **Continue the restore**.

A drive marked broken, one whose disk is failing and one that failed the
drive test are read only for what no other drive has; the plan says so
beside the drive.

A restored file gets back its modified and created times (from September
1677 to April 2262; an earlier or later one is held at that end) and, on Windows,
its read-only, hidden and system marks (on Linux, its permissions), as the
last scan found them; a folder the restore makes gets its marks too. Not kept are
who owns a file and who may open it on Windows, and *alternate data
streams*, extra data some programs attach to a file on an NTFS disk (such
as the mark that it was downloaded). The copies on a drive are ordinary
files: copied back by hand they are not hidden or read-only.

![What a restore says before it starts](docs/images/gui-restore-plan.png)

### Encryption

Encryption is optional, and nothing is encrypted unless you choose it.
There are four kinds, each on its own, all on the **Encryption** tab:

- **An encrypted drive**: tick **Encrypt the files on this drive** when you
  set up a new drive (or an extra place). Every copy on it is encrypted.
  Each drive is plain or encrypted from the day it is set up.
- **Encrypted folders**: pick files or folders (**Encrypt it** on the
  Files tab, or **Choose a folder to encrypt**). Their copies
  are encrypted on every drive and extra place, also the plain ones, and
  everything else stays plain files. Copies made before stay as they are,
  since nothing on a drive is overwritten; new copies and new versions are
  encrypted. While such plain copies are left, the tab says so in amber, with
  the drives they are on, and so do a file's and a folder's details: look
  there before you lend or give away a drive. A file moved or renamed into such a folder later gets an
  encrypted copy at the next backup to each drive, however old its plain
  copy there. **Stop encrypting it** makes the next new copies plain again.
- **The database file itself** (**Encrypt the database file**). Every page
  of it is encrypted before it is written, the `-wal` file beside it too,
  so nothing of it is on the disk unencrypted, not even after a crash or a
  power cut. The passphrase is asked for when it opens, and not again to
  keep what you do. Turning this on or off writes the file anew beside
  itself and swaps the two in one step. While the file is
  encrypted it also keeps your recovery key; when you stop encrypting it,
  the key goes from it, so keep the sheet the key is on. BRODALF's log
  on the PC (see [When something goes wrong](#when-something-goes-wrong))
  is not encrypted and still names files; **Export the file list (CSV)**
  into a backup root asks first, since the next backup would copy that
  list to the drives, and so does one onto a drive or into an extra place;
  on the command line `export` asks the same (`--yes` answers it).
- **The database copies on the drives**, which are always encrypted on an
  encrypted drive.

The first time, BRODALF asks you to choose a passphrase. File contents are
encrypted (XChaCha20-Poly1305, key from Argon2id). File and folder names
stay readable so you can still find things in Explorer, unless you choose
otherwise (below). Encrypted copies end in `.bdenc`. The **Encryption** tab's table says at a glance what is
encrypted and what is not: the passphrase and its recovery key, this database file, and each drive and
extra place (double-click one for its details). Under it are the folders you chose to encrypt, with how
far their encrypted copies got and what it costs in time. The tab also changes the passphrase, makes BRODALF
forget it until it is needed, makes a new recovery key and prints the
recovery sheet (**File > Save a recovery sheet to print**), which lists your drives
and a recovery key that opens your encrypted copies if the passphrase is
lost. A new key is written on the sheet first and replaces the old one
only once the sheet is saved, so a sheet that cannot be written leaves the
old key working. With a passphrase set but nothing encrypted yet (no
encrypted drive, extra place or folder, and a plain database file), the
sheet and the window say just that, not that your backups are encrypted.

Wherever BRODALF asks for the passphrase, it says under the field when it
is not right, and **Show** shows what you typed. A new passphrase is ticked
off as you type it: at least 8 characters, and the same twice. Changing it
is one window: the current passphrase (unless it is already entered), then
the new one twice, with **Use the recovery key** if you no longer know the
current one.

**What it costs in time.** BRODALF measures how fast this PC encrypts and
says what that means, for everything you chose and for each folder in the
list. Encrypting runs while each copy is written, so on a USB hard drive a
backup takes about as long as before; on a fast SSD, or a slow PC, it can
take longer, and the tab says how much. Checking and restoring an encrypted
copy decrypt it at about the same speed. Encrypted copies take about 0.1%
more space.

**Write the passphrase down somewhere safe.** Without it, nobody can read the
encrypted copies, including you. After you change it, keep the earlier one
too until every encrypted drive was backed up to again: with this PC lost,
a drive that was away still opens only with the earlier one. Until its next
backup that is said wherever the drive is shown (its details, the
Encryption tab, `status`, `drives`, `need`) and on the recovery sheet.

**Files Windows encrypts** (a file or folder with *Encrypt contents to
secure data* ticked in its properties) are readable only by you on this
PC, but their copies on a drive that is not encrypted are plain files that
anyone with the drive can read. A scan finds them, the file's details say
so, and a scan and a backup say how many there are; set their folders to
be encrypted by BRODALF to keep their copies encrypted too. Only the
Windows user a file is encrypted for can read it, so a scan or backup run
as another user says that this is why it cannot read the file.

**Hiding names** is a choice for an encrypted drive or extra place, made
when it is set up: tick **Also hide the names of the files and folders on
it**. Every file and folder on it then gets a name of 24 letters and digits
made from the real one with a key, so someone holding the drive sees how
many files there are and how big, but not what they are called. The real
names are in the database, whose copy on the drive is encrypted, so
BRODALF still shows and restores everything by its real name. It cannot be
changed later, and without BRODALF and the passphrase the copies cannot be
found by name. Once a drive hides names, BRODALF 0.8.0 and older can no
longer open the database.

![The Encryption tab with an encrypted folder](docs/images/gui-encryption.png)

### Search

Type in the box at the top right of the Files tab to find files
and folders by name anywhere in your backup roots (every word must match,
so `party 2024` works). The results take the place of the file list while
you search. Each result shows whether it is available and which drives
hold it, with where each drive is kept. Double-click a result to go to its
folder, with the file selected.

![Search](docs/images/gui-search.png)

### When something goes wrong

BRODALF keeps a log in `%LOCALAPPDATA%\BRODALF\brodalf.log` (the older
part moves to `brodalf.log.old` past about 1 MB). When a job stops with an
error, the database cannot be saved or opened, or the app crashes, BRODALF
shows the error and saves a report to
`%LOCALAPPDATA%\BRODALF\reports\brodalf-error-<date>-<time>.txt`. The
report starts with instructions for posting it as a new issue at
https://github.com/Phawx/BRODALF/issues, then gives the error, the BRODALF
version and build, the Windows version and the end of the log. Your user
name, computer name, email addresses and sign-in tokens are replaced before
the file is written. Nothing is sent anywhere. The command line does the
same, printing where the report went.

## Try it from the command line

```sh
brodalf-cli new   family.brodalf "C:\Users\me\Pictures"   # a database with its backup roots
brodalf-cli scan  family.brodalf
brodalf-cli tree  family.brodalf                      # everything greyed out
brodalf-cli drive family.brodalf E:\ "Blue WD 4TB" --location "Box 3"
brodalf-cli preview family.brodalf E:\                # what a backup would copy, doing none of it
brodalf-cli backup family.brodalf E:\
brodalf-cli sets   family.brodalf                     # progress toward each full copy, read back or only written
brodalf-cli tree  family.brodalf --drive E:\          # backed-up files light up
brodalf-cli versions family.brodalf Pictures "2024/IMG_0412.jpg" --drive E:\
brodalf-cli check family.brodalf E:\                  # read every copy back
brodalf-cli verify family.brodalf E:\                 # only copies not read back in 30 days
brodalf-cli verify family.brodalf E:\ --unread        # only copies never read back
brodalf-cli restore family.brodalf D:\restored --drive E:\

brodalf-cli drive family.brodalf F:\ "Red Vault" --encrypt --location "Label A"
brodalf-cli drives family.brodalf                     # make, model, serial, health, where kept
brodalf-cli status family.brodalf                     # where each drive stands
brodalf-cli drive-lost family.brodalf "Red Vault" broken   # its copies stop counting
brodalf-cli drive-test family.brodalf E:\ write        # fill its free space with test data
brodalf-cli drive-test family.brodalf E:\ read         # after unplugging it and plugging it in again
brodalf-cli encrypt-database family.brodalf on       # the database file encrypted (encrypt-catalog works too)
brodalf-cli passphrase family.brodalf                 # change it

brodalf-cli target  family.brodalf 2                  # 2 copies of everything, each on a separate disk
brodalf-cli at-risk family.brodalf                    # what falls short, and which drive to plug in
brodalf-cli need    family.brodalf                    # what needs backing up, and the drive to plug in
brodalf-cli search  family.brodalf party 2024         # find a file and the drive (and box) holding it
brodalf-cli deleted family.brodalf --new              # files gone since you last looked
brodalf-cli deleted-ack family.brodalf --all          # keep tracking them
brodalf-cli scan    family.brodalf --bitrot           # find files damaged on this PC
brodalf-cli skip    family.brodalf --root Pictures --add "Exports/"   # leave a folder out of one root
brodalf-cli root-move family.brodalf Pictures "D:\Pictures"           # the root is somewhere else now
brodalf-cli take-in family.brodalf E:\                 # bring in the backups that another copy of this database on E: knows
brodalf-cli catch-up family.brodalf                   # after that or a recovery: files here that are older than their last backup
brodalf-cli catch-up family.brodalf --before-change   # ... as they were before many files changed at once there
brodalf-cli restore-plan family.brodalf --root Pictures --dest D:\restored   # which drives, in which order
brodalf-cli restore family.brodalf D:\restored --deleted --drive E:\    # deleted files, as last seen
brodalf-cli option  family.brodalf reserve_mb 1024    # keep 1 GB free on every drive
brodalf-cli recover E:\ F:\ D:\new.brodalf            # start again from the newest database copy
brodalf-cli export  family.brodalf files.csv          # every file and its drives, for a spreadsheet

brodalf-cli backup  family.brodalf E:\ F:\ --parallel  # both drives at once, each file read once
brodalf-cli pending family.brodalf "Blue WD 4TB"      # what the next backup to that drive copies
brodalf-cli star    family.brodalf Pictures 2024      # star a folder
brodalf-cli place   family.brodalf "C:\Users\me\Dropbox" "Dropbox folder on the laptop" --limit 2GB
brodalf-cli backup  family.brodalf "C:\Users\me\Dropbox"   # starred files to the extra place
brodalf-cli places  family.brodalf                    # how each extra place stands
brodalf-cli encrypt-folder family.brodalf Pictures Taxes   # only that folder's copies are encrypted
brodalf-cli encrypted-folders family.brodalf          # what is encrypted, and what it costs in time

brodalf-cli drive family.brodalf G:\ "Grey Vault" --encrypt --hide-names   # names on it are hidden too
brodalf-cli compress family.brodalf E:\ on            # Windows' own file compression for the copies on E:
brodalf-cli scan  family.brodalf --shadow-copy         # as administrator: read files in use from a shadow copy (Windows only)

brodalf-cli backup  family.brodalf --plugged          # every drive of the database that is plugged in (not one where nothing fits)
brodalf-cli backup  family.brodalf "Blue WD 4TB" --scan   # scan first, then back up (by name: where it was last seen)
brodalf-cli restore family.brodalf D:\restored --path "Pictures/2024"   # one folder, as search prints it
brodalf-cli backup  family.brodalf E:\ --accept-changes   # back up even when many files changed at once
brodalf-cli restore family.brodalf D:\restored --changed  # only the files changed at once, as they were before
brodalf-cli restore family.brodalf D:\restored --before-change   # everything: what that change hit as before it, all else newest
brodalf-cli restore family.brodalf D:\newer --before-change --before "2026-12-01 14:30" --not-sure   # ... the newer versions of those of which it cannot be told
brodalf-cli restore family.brodalf D:\restored --before "2026-12-01 14:30"   # every file as the last scan before then found it, under the name it had
brodalf-cli drive family.brodalf E:\ --not-for-backups   # another disk than the drive it looks like: not asked about again
brodalf-cli wait    family.brodalf Pictures on        # a root on a network share or USB disk waits for it, until "off"
brodalf-cli add     family.brodalf "C:\Users\me" --take-in   # the roots inside it become part of it
brodalf-cli restore family.brodalf D:\restored --keep-both --drive E:\   # keep both when a file is there
brodalf-cli restore family.brodalf D:\restored --without-left-out   # not the files a skip rule leaves out of backups now
brodalf-cli recover E:\ D:\new.brodalf --recovery-key  # open the copy with the recovery key
brodalf-cli passphrase family.brodalf --drive E:\ --drive F:\   # change it, and put copies with it on E: and F:
brodalf-cli drive family.brodalf E:\ "Blue WD 4TB" --wiped "Blue WD 4TB"   # wiped: the same drive again
brodalf-cli drive family.brodalf E:\ "Green 2TB" --new         # not the drive it looks like: a new one
brodalf-cli drive family.brodalf E:\ "Blue WD 4TB" --same "Blue WD 4TB"   # its ID file lost, its copies still there
brodalf-cli old-versions family.brodalf               # the files whose older versions take the most space
brodalf-cli leftovers family.brodalf E:\ --remove      # remove half-written files a stopped copy left (only those, and no whole copy)
brodalf-cli drive-lost family.brodalf "Blue WD 4TB" lost --id 3   # two drives share the name: the one with ID 3
```

The command line starts nothing by itself: each command runs once, when you
run it (it does not scan on open, unlike the app). A backup copies the files
as the last scan found them, and says when that scan was unless it was just
now; `backup --scan` scans first. So do `need`, `at-risk`, `status`, `sets`,
`pending` and `changed`: files changed since that scan are not in what they
count. What the last scan found
out is kept in the database: which drives are on the same disk as your
files and which cloud files changed on another device, so `need`,
`at-risk` and `status` count as the scan did, in a later command too. So is
which files another program kept writing while a backup copied them. Ctrl+C stops a long one
between files and keeps what it finished. `--json` prints a command's result
as one JSON value: a list (an array) for a command that lists things, like
`roots` or `drives`, and an object for the others. When a command fails, it
prints an object holding `"error"` with the exit code, the kind of failure
(such as `wrong_passphrase`) and the message. A question the command asks
at a terminal is not part of that message, and no answer (Ctrl+D) is a no.
In JSON, the drives holding a file (`search`, `deleted`) are a list of
names, and `state` says of a file what `tree` says in brackets: only
`available` and `offline` mean that a drive that counts holds it as it is
now.

A database may be on a USB stick or a share. While that disk is not there,
BRODALF says so and asks for it (exit 4; the window has **Try again**)
rather than offer to recover the database, which would go on from an older
copy. When it goes away during a job, the job stops there, is started again
once the disk is back, and finds what it had copied on the drives. On
Windows, a virus scanner or sync program that reads the database, or a copy
just written, does not stop a change or a backup: BRODALF waits a few
seconds for it, then says that another program has the file open (exit 4).
Damage met in the database file is always said, also by a command that only
looks: it then ends with 1, as its list may be too short.

Options may come anywhere, also before the database, and `--help` (or
`-h`) after a command shows what that command takes. A mistyped command or
option is refused with the nearest match, an option the command does
not take with the ones it does, and words after the last one a command
takes (often a name with spaces not put in quotes) are refused too, exit
1, with nothing done. A database given after the drive or folder instead
of right after the command is named, with the command as it should be. Before a step that cannot easily be undone
(forgetting deleted files, marking a drive lost, a new recovery key over
the old one), a command asks you to type `yes`; without a terminal it does
nothing unless given `--yes`. Sizes are counted as Windows Explorer
counts them (1 KB is 1,024 bytes, 1 GB is 1,024 MB), in the window app and
on the command line alike, and so are sizes you type, like `place-limit`'s
and `reserve_mb`'s: the 512 MB kept free reads as 512 MB. `search`
finds a name with or without its accents (`resume` finds `Résumé.docx`).

Passphrases are asked for on the terminal, or read from `BRODALF_PASSPHRASE`
(and `BRODALF_NEW_PASSPHRASE` when setting one). On a terminal a wrong
passphrase, or a new one that is too short or typed differently the second
time, is asked for again, three tries in all; from the environment it
fails at once. With `--recovery-key`,
the recovery key is asked for, or read from `BRODALF_RECOVERY_KEY`. Without
a terminal or either variable, as in a task you schedule, a backup copies
what needs no passphrase and says what it left (exit 2); a wrong one backs
up nothing (exit 1). So `encrypt-database ... on` says, when it is done,
that from then on a script or scheduled task needs `BRODALF_PASSPHRASE`
set. A restore asks for the passphrase before it starts,
when files are only on encrypted copies, and lets you try three times;
Enter leaves those files out.

The exit code says how it went, for scripts and the Task Scheduler:

| Code | Meaning |
| ---: | --- |
| 0 | done, and nothing was left undone |
| 1 | an error: a mistyped command, a wrong passphrase, a name or file that is not there |
| 2 | done, with problems to look at: files not read, copied or restored, files that did not fit on the drive while a file is short of the copies you want, files restored only as an older version (their newest contents were never backed up), files restored as a change of many at once left them that nobody said was theirs, three or more restored files that look encrypted though an earlier version of each does not, files of which it cannot be told whether such a change hit them, files that such a change keeps `catch-up` from bringing, encrypted drives left out without the passphrase, a drive named that is not plugged in or went away while others were backed up, a drive left out because many files changed or no room was left while the others were backed up and files are still short of the copies you want, a backup to a drive whose copies do not count until a check, as its ID is on two disks or it is an older copy of itself, copies missing or damaged, files short of the copies you want (`need`, `at-risk`, `pending`), a `restore-plan` whose restore will leave files or bring some back only as an older version, `--before` a date from before the first scan, or from before files were forgotten that were there then |
| 3 | stopped with Ctrl+C; what it finished is kept |
| 4 | not possible now: the drive is not plugged in, it went away during the job (what was copied first is kept, and the command says how many files that was), the database is open elsewhere, or the disk or share the database is on is not there |
| 5 | many files changed at once, before the backup or while it ran, and nothing more was backed up to any drive (look at them, then use `--accept-changes`); with several drives, only the drives it trips for are left out, each named with why, and the others are backed up (exit 2). Until you accept the change, it holds for every drive that would take the changed files, also one that holds none of them yet; a change large only on the drive left out holds for that drive, and `changed` and `restore --changed` keep listing and undoing it, though the other drives took it in |
| 130 | Ctrl+C (or the terminal closed) while a question waited for an answer, such as a yes or a passphrase: nothing more was done |

A scan also ends with 2 when cloud files changed on another device or
links lead outside the backup roots, a backup with 2 when files or folders
could not be read, by it or by the last scan, and `need` and `at-risk` when a
backup root has never finished a scan, since their files are not counted
yet, when another disk is where a root's disk was, or when the last scan held a root back because most of the files it
knows there were gone from its folder. Nothing in such a root is backed
up, new files included, until you say what happened: `root-move` if it is
somewhere else now, or, if its files really were deleted, `scan --gone
ROOT`, which marks them deleted (their copies stay on the drives) and
takes in what the folder holds now. A root held because `root-move`
pointed it where its files are not as they were (see What to leave out)
counts the same, but there `root-move` to the right folder, or a changed
skip list, is the way on. `brodalf-cli help` lists every command and these codes; run with no
arguments, it names only the few commands most people need.

`drive` on a folder that already is a drive of the database says so and
does nothing (with another name it says how to rename the drive); it
refuses a folder that is a backup root, is inside one or holds one, since
its copies would be lost with the files they back up. On Linux, a drive
on a RAM disk (tmpfs) is set up with a note that everything on it is gone
when the computer restarts, and `--shadow-copy` notes that it works only
on Windows. `drive-lost` on an extra place says that no file has fewer
copies that count, since its copies never counted.

Two drives may share a name from before names had to differ. `drives`
then shows each one's ID, and `--id` with the name says which one is
meant. While two share the name, a command that changes a drive
(`drive-lost`, `drive-found`, `drive-rename`, `drive-location`,
`place-limit`, `drive --wiped` or `--same`) changes neither of them
until `--id` says which one is meant.

A command that takes a drive's folder also takes its name, when the drive
is plugged in where it was last seen; one that takes a drive's name also
takes the folder it is plugged in at, and says the drive by its name. One
that takes a backup root and a path apart also takes the file as the lists
print it (`root/folder/file`, one argument), or the full path the file has
on this PC. On Windows the letter case of a root's name does not matter,
and a quoted folder may end in a backslash (`"G:\"`). `restore --path`
takes a file in these ways too, or a path inside `--root`; a path in more than one root
restores nothing and lists them. A restore of `--root`, or of everything
when there is one backup root, puts the files straight into the
destination, in their folders. With several roots, each root's files go
into a folder of its own name there, also for one `--path ROOT/PATH`
without `--root`, so one destination never holds two layouts. To put a
file back at its own place, give its root's folder with `--root`:
`restore family.brodalf ~/Documents --root Documents --path Letters/a.txt`.
The command says which before it starts, and warns when the destination is
inside a backup root but is not the file's own place (what is restored
there would be backed up again as new files), with that command.

On the command line, `scan --bitrot` lists each damaged file with the
restore command that puts its good copy back. Nothing is overwritten, so
move the damaged file aside first (or add `--keep-both` to put the good
copy beside it); a restore that finds the damaged file in the way says
that it is the damaged one.
A number that is not one (`verify_days abc`, `largest 10x`) is refused,
never saved as another number; `reserve_mb` also takes a size (`2GB`).
`recovery-key` on a database that has one asks before replacing it
(`--yes` without a terminal), since the old key stops working. A sheet
with a key (`recovery-key --sheet`, or `sheet` for an encrypted database's
kept key) inside a backup root, on a backup drive or in an extra place
puts the key where others can read it: that is asked apart, with the file
taken as the one it names (a relative path, a link or another drive letter
on the way), and `--yes` does not answer it; without a terminal only
`--key-in-backups` does. The window app warns the same way.
`recover` takes the newest copy of the database in the folders and on the
drives given, by which was made from which (each copy says so itself; no
clock is asked): after a recovery from an older copy that is not always the
one with the highest number. When copies of the
database that were used apart are there, it says so and names the others;
`take-in` then brings in what they know.
`take-in` and **Bring in what this drive knows** do the same with a damaged one:
they go on to the newest copy on the drive that opens.
When the newest copy on a drive is damaged and an older one was used, files
backed up after that may be on the drive although the database does not list
them. BRODALF goes on saying so, and where they are, until it knows them all, or
until you say that you have what you want of them (`catch-up --keep`; in the
window **Don't show this again**).
It asks for the passphrase (or recovery key) before it makes anything, so
Ctrl+C there leaves nothing, and tries it on every different one the copies
have.
`recover` says when a newer copy of the database is on a drive it was not
given, or which drives it could not look at, and what an older copy lacks;
when a later copy was damaged, also the folder and the list that name the
files backed up after it. A damaged copy older than the one taken is named
as not needed.
When the newest copy does not open with the passphrase (or recovery key)
given, as after a change, and only an older one does, it makes nothing and
says which revision needs the newer one; to take the older copy all the
same, give its file to `recover`;
given one copy file, it reads that copy's revision and save time from the
copy, and the passphrase command it prints after `--recovery-key` names the
new database.
A drive name that is no drive's and no folder (a typo) is refused with
exit code 1 and the nearest name ("did you mean"); exit code 4 is for a
drive that is not plugged in.
While a backup runs, its progress line starts with the drive's name (or
how many drives at once) and names the file being copied; when it ends,
the full-copy bars (as `sets` shows them) follow.
`need` and `at-risk` count apart the files in folders set to be encrypted
that wait for the passphrase: plugging in a drive alone backs none of them
up. Apart too are the files no drive can take yet: those a scan could not
read, and those in a backup root that is not there now. A drive they name is
one with room for the files, plugged in or not; a sparse file (one with
holes) counts by the data it holds where the drive's file system keeps the
holes. A name with a line break or tab in it is printed with `\n` or `\t`,
and `--path`, `versions` and the like take it as printed. A restore plan takes copies that need no passphrase first, while it is
not entered, and a restore asks for it only for the files that only
encrypted copies plugged in hold.

## Speed

Measured on GitHub's runners by `tests/bench_many.c` (CI's **Benchmark**
step): 20,000 small files (a line of text each, 100 to a
folder), then 1 GB in four files of 256 MB, scanned, backed up to a
folder standing in for a drive, checked and restored. On Windows
Defender is on, as on a PC. Before is 672e568 (0.15.0 and the fixes
after it), after is fab6ea5 (the code of 0.16.0). Runners differ from
run to run by up to about a third, more for the big files, whose disk
slows once much has been written to it.

| 20,000 small files | Windows before | Windows after | Faster | Linux before | Linux after | Faster |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| First scan | 13.2 s | 0.89 s | 15x | 0.59 s | 0.33 s | 1.8x |
| Scan again, nothing changed | 7.2 s | 0.11 s | 65x | 0.21 s | 0.10 s | 2x |
| Scan after a folder is moved | 8.8 s | 0.26 s | 33x | 0.40 s | 0.20 s | 2x |
| Back up | 167 s | 24 s | 7x | 8.0 s | 1.7 s | 4.6x |
| Check the drive | 11.9 s | 2.3 s | 5x | 3.6 s | 1.7 s | 2.1x |
| Restore everything | 164 s | 23 s | 7x | 7.9 s | 0.85 s | 9x |
| All of it, with writing the files | 381 s | 59 s | 6.5x | 21 s | 5.3 s | 4x |

Big files, in MB/s on Windows: back up 97 before, 111 to 134 in the last
three runs; check 116 before, 274 and 431 in two of them; restore 111
before, 132 and 134. In the third the runner's disk slowed after the
small files, and its check and restore of the big files fell to 41 and
54 MB/s; the run on 5,000 files just after, on the same runner, read 207
and 154. On Linux: back up 184 and 274, restore 176 and 261. Writing
through to the disk is the limit there.

On exFAT and FAT32, the usual formats of USB sticks, small files take
longer than on NTFS with any program. 10,000 files of 8 KB on average on
Windows, on virtual disks of one machine; `robocopy` leaves its files in
the PC's memory, so the time to get them onto the disk is given with it:

| 10,000 small files | `robocopy`, then a flush | BRODALF, back up | BRODALF, restore onto it |
| --- | ---: | ---: | ---: |
| NTFS | 6 s + 2 s | 7 s | 8 s |
| exFAT | 4 s + 2 s | 9 s | 10 s |
| FAT32 | 10 s + 3 s | 12 s | 11 s |

Where the time went, and what changed (see the
[design notes](docs/DESIGN.md#speed)):

- **Every file waited on the disk alone.** A backup flushed each copy and
  then renamed it written through, two waits on the disk per file, and a
  restore did the same. Now each group of up to 4,096 files (or 64 MB, or
  5 seconds) is
  written, then its data goes to the disk with one full flush (on Windows
  each file written out without the drive's cache flush, by up to eight
  threads), then the files take their names and one more flush makes the
  names last. No file takes its name before its data is on the disk, and
  none is counted before its name lasts.
- **A scan rewrote every file's row.** A scan that found a file where it
  was and as it was still wrote its row to note when it saw it: for an
  unchanged root, 20,000 rows and a 2.65 MB log each time. Now it writes
  nothing for such a file (16 KB of log).
- **SQLite wrote its log 4 KB at a time.** On Windows each write is a
  system call that costs about as much as the data, so the catalog's log
  now goes through a layer that gathers it into large writes
  (`src/pagefile.c`), and 64 MB of the catalog stays in memory.
- **Each file got a 1 MB buffer.** Reading a file to hash or copy it took
  a fresh 1 MB of memory from the system each time, which on Windows cost
  more than reading a small file. A file now starts with 64 KB.
- On Windows, a sampling profiler (`tests/prof_win.c`, `BRODALF_PROFILE=1`)
  prints where each step spends its time; CI runs it on 5,000 files, once
  a week and when started by hand.

Nothing about what is kept changed: the catalog, the layout on the drive
and the copies are as before, and a drive backed up by 0.15.0 carries on.

### Small files on Windows

A job that lets other programs come first (the default) gives way to them
for the processor. It no longer runs in Windows' background mode, where each
read and write waits until the disk is idle: on a slow disk that was most of
a backup's and a restore's time. And eight files are written at a time, not two.
100,000 files of 8 KB on average, on GitHub's Windows runner:

| 100,000 small files | Before | Now | `robocopy /MT:8`, then a flush |
| --- | ---: | ---: | ---: |
| Back up from D: to a virtual disk on C: | 135 s | 65 s | 55 s |
| Restore from it to C: | 399 s | 133 s | 80 s, read from D: |
| Back up from D: to D: | 39 s | 33 s | 28 s |
| Restore from D: to D: | 42 s | 35 s | 28 s |

`robocopy` copies each file under its own name at once; BRODALF writes it
under another, has it on the disk, and then names it, so that no file under
its own name is ever half there. That is the rest of the difference.

### Since 0.16.0

Measured on the same runners, 0.16.0 (10e907e) and the new code run one
after the other in the same job, three times each, in two jobs:

| 20,000 small files | Windows 0.16.0 | Windows now | Linux 0.16.0 | Linux now |
| --- | ---: | ---: | ---: | ---: |
| First scan | 0.93 to 1.74 s | 0.73 to 1.22 s | 0.55 to 0.71 s | 0.48 to 0.59 s |
| Check the drive | 2.19 to 3.92 s | 0.74 to 1.43 s | 2.86 to 6.05 s | 1.06 to 1.79 s |

- **A check read one copy at a time.** Now up to four threads read copies
  back at once (64 files or 16 MB at a time), and what they find is taken
  in order as before. A drive unplugged in the first few files is still
  noticed after a few: the first rounds are of 1, 2, 4 ... files.
- Backing up and restoring small files on the Windows runner take what
  they took in 0.16.0 (about 25 s each): the runner's disk writing each
  file out is the limit. Copying several files at once, and settling a
  group on a thread of its own while the next one is copied, were both
  tried and measured, and gained nothing there, so neither is in.

After the flow review, on Linux in memory (tmpfs, so the disk is not
what is timed), 20,000 small files, three runs each, before and after:

| | Before | After |
| --- | ---: | ---: |
| Back up | 1.9 s | 0.95 s |
| Save the catalog | 133 ms | 31 ms |
| Scan again, nothing changed | 150 ms | 80 ms |
| Database copy and list on a drive, 100,000 files | 1.2 s | 0.46 to 0.6 s |
| Save the catalog, 100,000 files | 0.72 s | 0.24 s |
| Restore with every drive away, 100,000 files | 11 min | 1 s |

## Build

You need CMake 3.16+ and a C compiler. Everything else is bundled in
`third_party/`.

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release
```

On Windows this works with Visual Studio (open the folder, or use the commands
above from a Developer Prompt) or MinGW-w64. To build a Windows `.exe` from
Linux:

```sh
cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake
cmake --build build-win
```

## Layout

| Path | What |
| --- | --- |
| `include/brodalf.h` | Public API of the core library |
| `src/catalog.c` | Opening, counting and closing the database, its schema |
| `src/pagefile.c`, `src/dbheader.c`, `src/fastseal.c` | The `.brodalf` file: a SQLite file layer with a check and, if wanted, encryption on every page, packed copies, headers |
| `src/dbcopy.c`, `src/lineage.c` | Copies of the database on the drives, and which copy comes from which |
| `src/jobcut.c` | Which job was cut short |
| `src/unlisted.c` | Whole files on a drive that no list names, after a backup that was cut off |
| `src/reread.c` | The list on the drive of files that a backup read again, as they were edited after the scan |
| `src/scan.c` | Scanning backup roots, versions, moves, the bit-rot scan |
| `src/media.c` | Drive IDs, connecting drives, lost and broken drives, checks and read-back |
| `src/backup.c` | Backup (never overwriting), restore, one version restored |
| `src/crypto.c` | Passphrase, master key, encrypted file streams |
| `src/store*.c`, `src/store.h` | Storage interface: local drives and folders |
| `src/query.c` | Ghost-tree state, deleted files, search |
| `src/pass.c` | One pass over the files with all their copies, folder sums, what is kept while nothing changes |
| `src/survey.c` | What all files together come to: at risk, full copies, what each drive holds |
| `src/queue.c` | The files each drive has yet to get, for the preview and what fits |
| `src/risk.c` | Full copies, files at risk, which drive would help, space tracking |
| `src/marks.c` | Starred files, extra places, encrypted folders and what they cost |
| `src/names.c` | Hidden names on an encrypted drive |
| `src/compress.c` | The compression helper for a backup drive |
| `src/shadow.c` | Copying files in use out of a shadow copy (Windows) |
| `src/status.c` | Where each drive stands, CSV export |
| `src/drive_hw.c` | Disk make, model, serial and SMART health |
| `src/rootdisk.c` | Which disk a backup root was on, and whether it is the one there now |
| `src/recover.c` | Finding database copies on drives, backup roots that moved |
| `src/sheet.c` | The recovery sheet |
| `src/newest.c` | The list of each file's newest copy, written beside each database copy on a drive |
| `src/report.c` | The app log and error reports |
| `src/hashfast.c`, `src/hashjoin.c` | BLAKE3 on several threads, and of many small files at once |
| `src/known.c` | What the catalog has of a backup root, in memory while it is scanned |
| `src/walk.c` | A folder tree read by several threads, told in one order |
| `src/platform_*.c` | Windows and POSIX file system layer |
| `gui/` | The Win32 app, `brodalf.exe` |
| `gui/lang/` | Its translations (`de.po`, `es.po`) and the text to translate (`brodalf.pot`) |
| `tools/lang.py` | Makes `brodalf.pot`, updates the `.po` files, checks them (run in CI) |
| `cli/main.c` | `brodalf-cli` |
| `tests/test_core.c` | End-to-end test |
| `tests/test_crypto.c` | Encryption test |
| `tests/test_memory.c` | An encrypted database is never on the disk unencrypted |
| `tests/test_pagefile.c`, `tests/r2_rE_db.py`, `tests/r2_rE_open.c` | The database file cut, refused and damaged at every place; reading side by side, a full disk, copies and lines through the command line |
| `tests/r3_m4_twopcs.c`, `tests/r3_m4_cli.py`, `tests/r3_m4_gui.py` | Two PCs with a copy of one database each and drives they share, at random: what one knows is brought into the other |
| `tests/test_blake3.c` | Checksum test vectors |
| `tests/test_gaps.c`, `tests/test_flow_*.c` | The gaps found in 0.11.0, and the flows walked in 0.15.0 |
| `tests/test_still_missing.c`, `tests/test_read_back.c`, `tests/test_drive_content.c` | What the review of 0.15.0 found |
| `tests/test_big.c` | A 100,000-file database: whole-database steps must stay quick |
| `tests/test_windows_volumes.c` | FAT32, exFAT, long paths and a share, on the Windows CI runner |
| `tests/test_needs_check.c`, `tests/needs_check_hook.c` | A drive that needs a check: nothing left there removed or written over (a test hook, no Windows needed) |
| `tests/cli_*.cmake`, `tests/cli_fixture.c` | The command line: exit codes and the flows (the fixture makes what the command line cannot) |
| `tests/r1_e4_busy.c`, `tests/r1_e4_cli.py` | BRODALF's own files while other programs hold them, the database's lock and disk, which passphrase opens a drive, files named by full path |
| `tests/test_pagefile.c` | The database file: a cut at every write, every write refused, every block damaged, and long random stories of commits, kills, failed flushes and cuts (`BRODALF_PAGEFILE_STORIES`, `BRODALF_PAGEFILE_SEED`) |
| `tests/r3_m3_*` | The database's disk pulled out in any job, damage met by any command, cuts that lose any block not flushed, a database under another's name |
| `tests/r2_rS_copy.c` | Files copied one at a time and many at once give the same database, drive, counts and messages |
| `tests/crashfs/` | Power cuts in a model of the disk: a recorder put in front of `brodalf-cli` and the script that cuts and checks (`power_cut_*`) |
| `tests/bench_many.c` | Many files: timings and counts (`bench_many 1000000` by hand); see [Speed](#speed) |
| `tests/bench_copy.c` | Copying alone: backup, check and restore of files of any size against a plain copy loop, and ways to flush a group |
| `tests/bench_cmds.py` | How long every command of `brodalf-cli` takes on a database of many files (Linux and Windows) |
| `tests/golden/` | What every listing command says on 24 made databases; `golden.py --update` keeps a change that is meant |
| `tests/prof_win.c` | A sampling profiler for `bench_many` on Windows (`BRODALF_PROFILE=1`) |
| `tools/ui-screenshots/` | Drives the window app through its tabs, menus and dialogs on the Windows CI runner |
| `installer/brodalf.nsi` | The NSIS installer |

## Third-party code

`third_party/` holds unmodified copies of
[SQLite](https://sqlite.org) 3.45.0 (public domain),
[BLAKE3](https://github.com/BLAKE3-team/BLAKE3) 1.8.9 (CC0 / Apache-2.0) and
[zstd](https://github.com/facebook/zstd) 1.5.6 (BSD, single-file build) and
[Monocypher](https://monocypher.org) 4.0.2 (CC0 / BSD-2-Clause).

## Where the project stands

This section is the hand-off: everything a person or a Claude Code session
on a local machine needs to pick the work up without the chat history.

### History

- The original BRODALF was a Rust tool (egui GUI, catalog in SQLite, BLAKE3
  hashes, copies to a local folder). It no longer compiled and had no cold
  storage, no versioning and no cloud. It was used as a reference only; the
  Rust source is not in this repo.
- Before that there was a Go/Fyne prototype. Its files were removed from
  the repo in 0.6.0 (they are in git history).
- On 2026-09-28 the design below was agreed and the C rewrite started
  (plain C11 + CMake, vendored dependencies). It landed as PR #1 the same
  day; everything since has gone straight to `master`.
- v0.2.0 was released 2026-09-29, v0.3.0 on 2026-10-04.
- On 2026-10-04 the released 0.3.0 was run on a real Windows 11 PC for the
  first time, against a USB stick; see
  [What the first real-PC test showed](#what-the-first-real-pc-test-showed).
- v0.4.0 (2026-10-07) took the OneDrive and Dropbox storage out again and
  fixed the four bugs below that the code review and that test turned up.
- v0.5.0 (2026-11-24): faster checksums (BLAKE3's SSE2/SSE4.1/AVX2/AVX-512
  paths), overlapped copies, hashing on several cores during a scan, fewer
  fsyncs; Stop for a running job; original modified times kept;
  case-insensitive paths on Windows (schema 6); every item of the
  2026-10-04 known-issues list fixed; backlog 1 to 6 built (recovery on a new
  PC, a recovery key, deleted files, replacing a drive, the recovery sheet,
  an installer); the scheduled check created through the Task Scheduler COM
  API so it runs on battery. None of it has run on a real Windows PC yet.
- v0.6.0 (2026-11-25): nothing starts by itself (owner's call, 2026-11-24).
  Taken out: the scheduled check (its task is removed), backing up and
  reading back when a drive is plugged in, the quick check on plug-in, the
  rescan on open, check reminders, a restore carrying on by itself, the
  ransomware guard and shadow copies. Added: a backup preview before Start
  (with a warning, and old versions kept, when many files changed at once),
  where each drive stands, a job history, a CSV export of the file list,
  online-only cloud files left alone, Ctrl+C in the command line.
- v0.7.0 (2026-11-25, built on the `reconcile-answers` branch first):
  the owner answered 178 yes/no questions about what BRODALF should do, and
  the build was reworked to match. Nothing on a drive is ever overwritten,
  moved or deleted (no pruning of old versions, no moves on the drive, no
  Replace drive); a new version goes alongside under `.versions`. A copy of
  the database goes on every drive as `catalog-r<revision>.brodalf`, never
  over an older one, with space kept free for it. The app scans when a
  database opens (the one automatic step), asks where a moved backup root
  is, and offers a restore when it cannot be found. New: backup roots that
  can be stopped and resumed, a skip list per root, deleted-files triage,
  the bit-rot scan and damaged-files list, lost and broken drives, progress
  toward each full copy, the largest files, restoring one version or the
  deleted files, restores that never overwrite and list what they left
  alone, recovering the database from the newest copy on any drive,
  `--json` output, and the File, Database, Local backups, Restore, View and
  Help menus with right-click menus. Taken out: the job history, restoring
  as of a date, `--continue-from`, the old-versions rule and quick checks
  (a check always compares size, time and checksum). Backups run at low
  priority by default. Releases are made only by hand.
- v0.8.0 (2026-11-25, built on the `four-features` branch first): the four
  features the owner picked from what 0.7.0 left for later. Tabs in the
  window (Files, Next backup, Local backups, Starred files and
  extra places, Encryption, Restore), with the menus now File, View, Tools
  and Help. Starred files and folders, copied to extra places (a Dropbox
  or OneDrive folder, a network share) that must be described, can have a
  size limit and never count toward the copies wanted. Encrypting only the
  folders you choose, on every drive, with what it costs in time on this
  PC. Backing up to several drives at once, reading each file once, as an
  option that is off by default. A scan leaves out BRODALF's own copies
  inside a backup root. Schema 8. The command line gains `star`, `unstar`,
  `stars`, `place`, `place-limit`, `places`, `encrypt-folder`,
  `plain-folder`, `encrypted-folders`, `pending` and `backup` to several
  drives (`--parallel`).
- v0.9.0 (2026-11-25, built on the `six-features` branch first): the six things
  0.8.0 left for later, picked by the owner on 2026-11-25. Dark mode in the
  window (View > Appearance). The window in German and Spanish as well as
  English (View > Language), machine-translated, with every piece of text
  going through one lookup and `tools/lang.py` checking the translations in
  CI. Hiding file and folder names on an encrypted drive or extra place, as
  an option when it is set up (schema 9 once one exists). An optional
  compression helper for backup drives, using Windows' own NTFS
  compression. Reading files in use from a shadow copy again, offered after
  a scan or backup and never started by itself. The last database kept in
  `%LOCALAPPDATA%\BRODALF`, with only Open and New working until a
  database is open. The command line gains `compress`, `drive --hide-names`,
  `place --hide-names` and `scan`/`backup --shadow-copy`.
- v0.10.0 (2026-11-25, built on the `review-fixes` branch first): two
  reviewers, each blind to the other and to the design answers, went
  through 0.9.0, and what they found was fixed. Engine: a drive that
  drops out mid-job stops that job (`BD_ERR_DRIVE_GONE`) instead of
  marking its copies missing; restores try every good copy and fall back
  to the newest version that has one; copies never read back are due for
  a check after a week (`verify --unread`); the drive status query is no
  longer quadratic; the catalog is saved every 5 minutes during a backup
  and not when nothing changed; folder listings that fail part way are
  reported and mark nothing deleted; the mass-change warning counts
  renamed-and-deleted files; nested backup roots are refused; FAT32's
  4 GiB limit is planned for; bit-rot results are kept (`damaged_files`,
  no schema change); stale working copies are removed; stored paths are
  checked; UNC paths get the long-path prefix and `.`/`..` are resolved
  first; the shadow helper checks the caller's access; CLI exit codes 0,
  1, 2, 3. Window: keyboard access and shortcuts, problems first in job
  results, slow figures read off the window thread, room for the warnings
  and for German and Spanish, states in words and high contrast,
  per-monitor DPI, a save on shutdown, sortable tables, an icon, and a
  read-back offer after a backup. Installer: asks to close a running
  BRODALF. Not built, as they go against the design answers: restoring as
  of a date, and reading back automatically after every backup.
- v0.10.1 (2026-11-26, built on the `ui-fixes` branch first): screenshots
  of every window, tab, menu and dialog in English, German and Spanish,
  light and dark, taken by a driver on a Windows CI runner (the
  `ui-screenshots` branch), showed twelve problems, now fixed. During a
  backup the line names the drive being written and how many are left,
  and the full-copy bars move as each drive finishes
  (`bd_progress.recorded`); each bar names its drives
  (`bd_backup_set_drives`) and gives one measure. The ransomware warning
  counts changed and deleted files apart and opens the list on a click;
  backing up to every drive asks with Show the changed files. A damaged
  file shows in the tree, the header and the Damaged files count. Drives
  marked lost or broken say so and are left out of search, Deleted files
  and the export. Drive details no longer contradict themselves about
  reading back (`oldest_unread_ms`). Damaged files, Changed since the copy
  and Left alone by the last restore restore the right version
  (`bd_restore_version`). Recovering the database also looks in the open
  database's drives and asks with Look again and Choose the folder. Tab
  buttons no longer break into pieces, and a wrapped warning is no longer
  printed over. Dark list headers are readable, and the encryption
  question, file filters and leave-out comments are translated. No
  change to the database format.
- v0.10.2 (2026-11-26, built on the `encrypted-in-memory` branch first):
  an encrypted database is unpacked into memory (`sqlite3_deserialize`)
  instead of a working copy in the temp folder, and saved straight from
  memory instead of from a `VACUUM INTO` snapshot, so nothing of it is
  written to the disk unencrypted, while it is open or after a crash.
  Turning encryption on moves an open database into memory and deletes
  its working copy. SQLite keeps its scratch data in memory for every
  database (`temp_store=MEMORY`). The key's memory is locked out of the
  page file, and Windows Error Reporting's dumps leave out the heap while
  a database is in memory. `tests/test_memory.c` checks that SQLite opens
  no file and the temp folder stays empty, also after a crash. No change
  to the database format: 0.10.1 opens the files 0.10.2 saves.
- v0.11.0 (2026-11-27, built on the `ui-judge` and `explorer-view` branches
  first): the window redrawn. The header says at a glance whether every
  file has its copies, with a card for each drive and extra place, and a
  low window keeps the log closed until asked. Local backups groups the
  drives by plugged in, not plugged in and lost or broken; the details
  pane, a drive's details and Settings (now one window) read like forms;
  Next backup, Restore, Search, Files at risk and the Encryption tab say
  plainly what they hold; the Back up and Check drive menus say what each
  choice does; an error on opening offers the way out; dark mode covers
  tick boxes and choices. The Files tab is laid out as Windows
  Explorer: the folders, the file list (Name, Status, Copies on, Date
  modified, Type, Size) and the details. A file or folder that is not on
  this PC and that no plugged-in drive holds is drawn faded with a grey
  name, a backup root that is not here gets a red cross, and Copies on
  names each one's drives, so a database opened with none of its files
  still shows where everything is. The engine says where the copies are
  (`copies_on`, `copies_on_plugged`, `older_on` and `files_backed_up` in
  `bd_node_info` and `bd_source_info`) and counts each folder's
  subfolders; a drive marked lost or broken is named among a file's
  drives only while it is plugged in. BRODALF's own log lines are
  translated into German and Spanish. The main window clips its children
  (`WS_CLIPCHILDREN`), so nothing paints over the folder pane. Seen in
  automated screenshots in English, German and Spanish, light and dark,
  on a Windows CI runner, with a database opened with no local data and
  its drives unplugged. No change to the database format: 0.10.2 opens
  the files 0.11.0 saves.
- v0.12.0 (2026-11-27, built on the `use-case-gaps` branch first): the 21
  gaps that walking real use cases through 0.11.0 found. A new PC, or a reinstalled Windows,
  no longer marks every file deleted: a backup root holding a tenth or
  less of the files it had is held as it was and offered for restore, and
  a root on an unplugged disk can wait for it. Copies count once per
  physical disk; a drive on the same disk as your files, or one whose
  health data says it is failing, does not count. A wiped drive is
  recognized by its model, serial and size; a drive holding another
  database's backups offers to recover that database; Recover falls back
  to an older catalog copy when the newest is damaged, and opening a copy
  on a drive offers Recover instead. A cloud file changed on another
  device, a link that is not followed and a file that changes during
  every copy are no longer silent. The mass-change warning comes up for a
  new drive too. Changing the passphrase or the recovery key says what
  the old one still opens. The open database is left out of the scan.
  New: files bigger than every drive, Older versions using the most
  space, Leave it out from either view, a free-space check before a
  restore, half-written `.brodalf-tmp` files listed and removed on a yes
  at Check drive, the release page and version on the recovery sheet, and
  "Not on this PC" in the Status column for screen readers. A skip line
  starting with `/` is now a path from the top of the root. No change to
  the database format: 0.10.2 and 0.11.0 open the files 0.12.0 saves, and
  their command-line tools were seen reading, backing up to and recovering
  one.
- v0.13.0 (2026-11-27, built on the `portable-roots` branch first): a backup root is
  known by its files. A folder at a root's path counts as the root by
  what it holds: the files the catalog knows there (where it has them, or
  moved inside it), not how many files it has, so a folder of other files
  with the same path is held as it was instead of having the root's files
  marked deleted. A root whose folder is not there is looked for by its
  files (under this user's folder, other drive letters, the same disk
  mounted for this user) and pointed where one folder holds them; the
  missing-root choices offer that folder, and `roots` names it. Nothing
  about the computer is used or kept, and no text guesses at a new PC any
  more. No change to the database format: 0.10.2 and 0.11.0 open the files
  0.13.0 saves, and their command-line tools were seen reading and scanning
  one.
- v0.14.0 (2026-11-27, built on the `any-folders` branch first): any set of
  folders as the backup roots. A folder typed from the current folder is
  kept as a full path (0.13.0 kept `Documents` as typed, so a scan run
  from elsewhere could not find it; such a root is now found by its files
  and given its full path). `brodalf-cli new` and `add` take any number of
  folders (0.13.0 silently dropped those past the 20th) and say which ones
  were already backed up. One folder reached two ways (a link, a mapped
  network drive and its network path, a `subst` drive) is one root, and a
  database kept inside a root reached another way is still left out of
  it. No change to the database format: 0.10.2 and 0.11.0 open the files
  0.14.0 saves, and their command-line tools were seen reading, scanning
  and checking one.
- v0.15.0 (2026-11-27, built on the `flow-review-fixes` branch first, in
  five parts on their own branches): what an independent walk through
  every flow of 0.14.0 found (40 findings, in
  `reviews/flow-review-0.14.0.md` in the project's files) and five gaps in
  how BRODALF is tested. Scanning: a change that keeps a file's size and
  modified time is caught by its change time; a missing root asks before
  anything is marked deleted; a stopped scan keeps what it did; the
  default skip list leaves out Windows' busy profile files. Drives: two
  copies of one database that reach the same revision both go on the
  drive (the later one with a tag in its name); a drive that looks
  different, a wiped drive and a full drive are asked about or counted;
  passphrase and recovery key changes reach the plugged drives; each
  database copy on a plain drive has a list of where the newest copy of
  each file is beside it. Restoring: what is already there is compared,
  both files can be kept, and the drive that holds a good copy is waited
  for. Command line: exit codes 4 and 5, `--plugged`, `--accept-changes`,
  `wait`, `--recovery-key`, `drive --wiped` and `--take-in`; unknown
  options are refused. Testing: the window app is driven on CI, the
  checks that skipped on Windows run, and real FAT32 and exFAT volumes and
  a share are made on the Windows runner. That found that shadow copies
  failed in every MSVC build of 0.14.0 (the order a call's arguments are
  worked out in); they work again. No change to the database format: new
  facts go in new tables and settings, and the 0.10.2 and 0.11.0
  command-line tools were seen reading, scanning and searching a database
  0.15.0 saved.
- v0.16.0 (2026-12-06): what a review of 0.15.0
  found (`reviews/still-missing-0.15.0.md` in the project's files), and
  speed. Big databases: a backup no longer spends minutes working out
  what to copy, folder lists and searches are quick, and a test with
  100,000 files times them. Drives: copies not read back yet are shaded,
  a drive test finds drives that hold less than they say, a drive locked
  by BitLocker is said to be locked, another copy of the database on a
  drive is noticed, BRODALF itself and a checksum list go on each drive,
  and a damaged database is not copied. Backing up: empty folders, files'
  holes and files Windows encrypts; two files whose names differ only in
  letter case no longer share a half-written copy. Speed: each group of
  copies goes to the disk with one flush, a scan writes nothing for a
  file it finds as it was, and the catalog's log is written in large
  pieces (see [Speed](#speed)). No change to the database format: new
  facts go in new tables, and 0.15.0's command-line tool was seen
  scanning, backing up, checking and restoring a database that 0.16.0
  saved, and the other way round.
- v0.17.0 (2026-12-07): a test that cuts the power
  under BRODALF in a model (`power_cut`, see
  [Power cuts](docs/DESIGN.md#power-cuts-and-crashes)), run on every CI
  push. It found two ways a power cut could lose what a backup had
  counted, on Linux and macOS only (Windows writes its renames through
  already); both are fixed. On Windows, a folder a backup or a restore
  makes new on a FAT32 or exFAT drive is now made to last (its volume
  flushed whole, once) before anything in it counts, and the volumes of a
  group are told apart by their device, not by serial number alone.
  A check reads copies back a few at once (about
  3x faster for small files), and the catalog's working copy no longer
  waits on the disk (a first scan about a fifth faster). Copying small
  files several at once, and settling a group while the next is copied,
  were tried and left out: no gain on the Windows runner. No change to
  the database format or to the drive's layout.
  Then what a review of how each job runs found (`reviews/flow-critique-0.16.md`
  in the project's files): the database is saved with less work (zstd
  level 1, the saved file copied to the drives instead of written again,
  no second save at the end of a backup in the window app, none for
  commands that only read, lists on the drives only when they changed),
  a scan that found nothing changed is no save of its own, a restore
  with drives away no longer takes minutes on a big database, the window
  app's bars, drive lists and plug-in no longer hold it up, and a drive
  just plugged in is looked at again before it is offered as a new disk.
  What makes a copy count did not change: every copy is still flushed
  before it counts, and the database is still saved, flushed, and then
  put in place of the old file in one step. The database file and its
  copies on drives are 6 to 39% bigger (zstd level 1 instead of 9), and
  a recovery sheet printed before 0.17.0 says to open the list with the
  newest database copy's own number, where now it is the highest number
  not above it. The power was cut only on Linux; on Windows, CI checked
  that the new flushes are made. 0.16.0's command-line tool was seen
  scanning, checking and backing up a database 0.17.0 saved, and 0.17.0
  then restoring every file as it was.
- v0.18.0 (2026-12-10): power cuts, crashes and saves that fail, by
  design (see [Power cuts](docs/DESIGN.md#power-cuts-and-crashes)). A job
  cut short is recorded in `<catalog file>.job` and said when the
  database next opens; a save cut short is finished on opening; a damaged
  database leads to recovery from the drives, trying older copies; a
  damaged drive ID file is moved aside as `BRODALF.media.damaged` and the
  drive set up again as itself (`--same`); a waiting restore is saved
  before it starts; a save the disk did not confirm is told apart from a
  failed one; decisions in the window are saved before they are said to
  be done; on a volume Windows marks as needing a check nothing BRODALF
  did not make in this run is removed or replaced, and a database saved
  there sets the old file aside as `.keptN`. On Windows, FAT32 and exFAT
  are flushed whole before copies in folders an earlier run made count,
  and the light flush is used only on NTFS on a disk of this PC. A new
  disk is asked about once, and a restore that needs no drive says so.
  Tests: the Linux power-cut test covers 19 commands, drives that ignore
  flushes and a second cut; a new one records `brodalf-cli.exe` on
  Windows CI on NTFS, ReFS, FAT32 and exFAT virtual disks. A release now
  waits for the long runs of both. The database format is unchanged:
  0.17.0's command-line tool was seen scanning, checking and backing up a
  database 0.18.0 saved, and 0.18.0 then restoring every file as it was.
- v0.28.0 (2026-12-23): 161 findings of four rounds of independent judges
  (76, 35, 46 and 4; one small one, c5-11, in part) and a rebuild of the
  core. Schema 102 and page format 3: older databases do not open. A file's
  kind and what it is worth in one place (src/facts.c, queue.c, with pass.c
  as the check on it); history in `past` and `root_scans` (history.c); disks
  as rows (disks.c, drivelook.c); the database used in place with checked or
  sealed pages (pagefile.c, dbheader.c, fastseal.c); lines of database
  copies (lineage.c, dbcopy.c); take-in (takein.c) and catch-up (behind.c);
  files a restore has yet to bring (`restore_waits`); a change time not
  known means that the file is read (BD_CTIME_READ_AGAIN). Speed: a walk and
  hashing on several threads (walk.c, hashfast.c, BLAKE3 1.8.9), copies,
  restores and checks in groups. Tests: r1_*, r2_*, r3_* and r4_*, golden
  outputs of every listing command, and the power-cut test in a part for
  each command.
- v0.27.0 (2026-12-22): the fixes for all 111 findings of the independent
  critique of 0.26.0 (brodalf/reviews/critique-0.26.0.md), K1-K3 of the
  0.26.0 fix check, and the faults four reviewers found in the merged
  change. Files and folders no scan could read (unread_files,
  unread_folders; BD_SQL_UNREAD, BD_SQL_NOT_CURRENT); restore to a moment
  in src/then.c; left-out items by file identity (left_out_items);
  media_suspect why 3 (older image) and 4 (wiped, with was_why); temp
  tables maybe_wiped and temp.uncounted why 5; media_test.failed_bytes;
  media.through_ms for the mass-change guard; the window's swprintf groups
  numbers (raw_swprintf for keys and file names). Tests: cli_fixes_026a-e,
  g, h, k, gui_text_026*, test_fixes_026c, f, h, i.
- v0.26.0 (2026-12-22): the fixes for all 92 findings of the independent
  review of 0.25.0 (brodalf/reviews/critique-0.25.0.md: numbers 1-62 and
  W1-W30). Lasting disk ID for disks with no serial (media_hardware.disk_id,
  tag "g:<id>"; roots' disk tags in root_disks.disk_tag); setup generation
  (media.setup_ms, ID file created_ms) so an old ID file is never taken;
  bd_media_setup_again_check for --wiped/--same; held root-move kept in the
  setting held_move.<id> (BD_ROOT_SKIP_AWAY); merge_left_out in a
  savepoint; bd_key_sheet_risk and --key-in-backups; bd_catalog_encrypts_any;
  bd_mass_change_hold_drive and bd_list_earlier_burst; put-back through
  .brodalf-good-copy and bd_damaged_good_at. Tests: cli_fixes_025a-e, g,
  l1-l5 and gui_text_025*, test_gui_counts_025l4.c, and cli_fixture's new
  `sql` command for failure injection.
- v0.25.0 (2026-12-17): the fixes for the 50 findings of the 0.24.0 fix
  check (48 partly held, U189 and U210 not fixed; U166 needs a real
  Windows PC and U175 stays as the owner decided). Root-move rebasing of
  skip lines and marks (scan.c root_shift, rebase_marks; settings
  root_moved.<id>, skip_there.<id>); earlier names kept in node_names
  (first and latest 31); nodes.gone_ms for `restore --before`; parent-disk
  tags (drive_hw.c bd_drive_hw_read_dev, "blk:<disk>@<volume>"); cut
  database copies kept per drive (bd_media_note_cut_copies, job detail
  "list <revision>"); recovery-sheets.txt in the state folder. Tests:
  cli_fixes_024h1, h2, p, d, fg, abi and gui_text_024*, with the hooks
  tests/hw_hook.c (BRODALF_TEST_SYSFS, SYSDEV), fail_io.c (SLOW_AT_OPEN)
  and kill_at_rename.c. 0.24.0's command line was seen scanning, backing
  up, searching and restoring a database 0.25.0 had used.
- v0.24.0 (2026-12-17): the fixes from one full review pass of 0.23.0
  (five rounds, 235 findings in families A to M: 233 fixed, U142 and
  U175 as far as the owner decided). Drive identity by disk tag
  (media_hardware.disk_tag, bd_drive_root_check, bd_drive_nest_check);
  same-disk copies uncounted per root (temp.same_disk, BD_SQL_COUNTS);
  backup order starred, short of the goal, no counting copy, smaller
  first; marks that move with their files (merge_moves, nodes.moved_from);
  failed writes named (media.write_refused) and read-only databases;
  restore that does not follow links, `restore --changed` and `--before`.
  Tests: cli_fixes_023a, b, f, h, i, j, l, m, cli_critique_023c, d, e, g,
  gui_text_023i, l and gui_layout_023k, with the hooks tests/hw_hook.c,
  fail_io.c and kill_at_rename.c. 0.23.0's command line was seen scanning, checking,
  setting up a drive and backing up a database 0.24.0 made, and both
  versions then restoring every file as it was.
- v0.23.0 (2026-12-12): the fixes from the 0.22.0 critique that the
  owner said yes to (all 30; the three points the critique left to the
  owner stay as they are). Restore: versions.current_seq, kept by the
  triggers versions_current and versions_current_new on nodes, orders a
  file's versions by when each was last current (BD_SQL_RECENT_FIRST), so
  the restore fallback is the last good version, not the highest number
  (tests/cli_critique_022.py). Drives by disk in bd_backup_set_drives,
  bd_media_same_disk and bd_backup_fit for the bars, the big button and
  setup; the job marker stays until the save; a full drive adopts whole
  unknown copies; extra positional words refused; the low findings in
  both apps (tests/cli_critique_022a.py, 022b, 022d; test_read_back,
  test_misc, test_flow_drives, test_open_recovery). 0.22.0's command line
  was seen scanning, checking and backing up a database 0.23.0 saved,
  keeping current_seq up through the triggers, and 0.23.0 then restoring
  every file as it was.
- v0.22.0 (2026-12-12): the fixes from the 0.21.0 critique that the
  owner said yes to (all 39; keyboard and screen-reader reach of the
  painted panels stays declined, and no step asks where a drive is kept).
  Extra places: over-limit starred files are a warning and a note, never
  "Up to date", no room or problems; the limit counts BRODALF's own files
  (bd_media_own_get) and keeps room for the next database copy; no
  same-disk warning for them. Database copies: how many and their size on
  each drive and place, a warning near the reserve; encrypting the
  database file or changing the passphrase lists earlier copies, none
  removed. "Where it is kept" is a note only (BD_SQL_PLACE is the disk)
  and setup no longer asks it. A drive where nothing fits: Set up a bigger
  drive..., Nothing fits, a warning ending. Many-files-changed stops only
  the drives it trips for (exit 2); wiped drives get current versions at
  plain paths; progress names drive and file; `need` and restore know the
  passphrase; bit-rot restore commands; "did you mean" (exit 1); recover
  from one copy reads its revision; Linux volume UUIDs; and the window's
  and command line's low findings 19 to 39 (tests/cli_critique_021a.py,
  021b, 021c). media_catalog gains own_* columns; 0.21.0's command line
  was seen scanning, checking and backing up a database 0.22.0 saved, and
  0.22.0 then restoring every file as it was.
- v0.21.0 (2026-12-11): the fixes from the 0.20.0 UX review that the
  owner said yes to (all 20; keyboard and screen-reader reach of the
  painted panels stays declined, and no step asks where a drive is
  kept). After one drive: Set up another drive... when no drive you have
  would help; Files at risk without the goal (Change goal... opens
  Settings). A drive whose free space is at or below reserve_mb: told at
  setup, "nothing will fit" in the preview, "nothing fits after the space
  kept for the database" in a backup, skipped by `need` and Which drive
  to plug in. Recovery key: a first key's own message; key and new
  passphrase written to plugged-in drives; recover says when a copy is
  from before the key. The window: back up by default after setup, the
  test second; task dialog buttons in the app's language; four buttons
  on Local backups with More; wrapping and tooltips for cut text; one
  restore question with Keep both; "copies; N not checked yet"; the new
  language announced in itself with Restart now; no Which database
  question at the very first start; a short Encryption intro. The
  command line: bare `brodalf-cli` lists six commands and exits 0; "is
  plugged in at" on standard error; `need` and `status` find plugged-in
  drives; the many-files-changed warning once, naming the drive; ROOT/PATH
  restore under the root's name; folder counts, "in 1 place", "will back
  up" (tests/cli_ux_020.py). German says "Mit Stern" for starred files.
  The database format is unchanged: 0.20.0's command line was seen
  scanning, checking and backing up a database 0.21.0 saved, and 0.21.0
  then restoring every file as it was.
- v0.20.0 (2026-12-11): the fixes from the 0.19.0 UX review that the
  owner said yes to (all but keyboard and screen-reader reach of the
  painted panels). Places: each separate physical drive is a place, by
  its disk; folders on one disk count once; drives set as kept in one
  place counted as one (no longer since 0.22.0: a shared "kept in" text
  never merges separate drives, so the places are always the copies);
  places never count for more than the copies; no
  step asks where a drive is kept. Esc asks before stopping a job. The
  command line: copies never read back say so; no-terminal passphrase
  and recovery key messages, BRODALF_NEW_PASSPHRASE, arguments checked
  first; "database" in its words; backup --scan; ROOT/PATH in restore;
  one line and exit 4 when a drive goes away; one exit code per
  situation and JSON errors; --help anywhere, options anywhere, per
  command options; recover names a newer copy elsewhere; "yes" for every
  confirmation; accent-free search; decimal sizes. The window: key
  sheets warned off synced folders and deleted after printing; one
  sentence on old keys; engine messages translated (tools/lang.py
  checks every format); read-only views during a job; "cut short" with
  Back up again; Eject; named buttons on the restore plan and every
  message box (dark mode); text that grows instead of being cut off;
  locale numbers; Windows' folder picker; plainer words. Spanish says
  "copia de seguridad" for a backup. The database format is unchanged:
  0.19.0's command line was seen scanning, checking and backing up a
  database 0.20.0 saved, and 0.20.0 then restoring every file as it was.
- v0.19.0 (2026-12-11): the fixes from the 0.18.0 UX review that the
  owner said yes to. A damaged copy is moved aside under `.versions` and
  the good one written back to its place; an encrypted database keeps the
  recovery key, sealed, and says when encrypted drives have none; copies
  never read back and drives on one disk (told apart by volume serial)
  no longer look safe. The window: Files tab with a More menu, Check for
  silent damage, a drive menu on a right click everywhere, messages that
  name real buttons and tabs (`tests/message_targets.py`), files in use,
  links and files too big as warning-bar lines, deleted files put back
  where they were, a clearer database recovery, the passphrase asked
  before an encrypted restore, a list of drives to set up, check results
  that offer the repair, Failed told from Stopped, named buttons on
  questions, Settings on OK, File > Close database, READ ME.txt on each
  drive. The command line: help and version, Ctrl+C at a question ends
  the command (exit 130, also on Windows: tested on CI), a drive's
  folder taken for its name, ROOT/PATH taken back, numbers checked, the
  real database path in hints, plurals, a warning when many files change
  at once. The database format is unchanged but for one added column:
  on Linux, 0.18.0's command line was seen scanning, checking and
  backing up a database 0.19.0 saved, and 0.19.0 then restoring every
  file as it was.
- v0.29.0 (2027-01-01): the serious faults of nine rounds of reviews after
  0.28.0, and most of the medium ones. Older databases do not open. Files of
  a cut-off backup found on the drive (unlisted.c, jobcut.c); disks that look
  alike, wiped, moved and copied drives (drivefind.c, drivenews.c, drivelook.c, drivesays.c,
  otherdisk.c, rootdisk.c); copies that are nowhere else (gone.c); what
  encryption leaves in a file (looks.c, changes.c); files read again in turns
  (reread.c). Tests: r5_* to r18_*.
- v0.29.1 (2027-01-01): what two copies of a database know of a drive is joined by one
  rule, the newest news holds (drivenews.c): an emptied drive, or one disk under two
  names, no longer counts twice after a lost PC or with two PCs. 0.29.0's databases
  open. Tests: r19_drive_news.

### Design decisions (agreed 2026-09-28, still binding)

The owner's answers of 2026-11-25 (in the project's files as
`brodalf-answers.md`) refine these; where they differ, the answers win.

- **Not resident, and nothing automatic** (since 0.6.0, owner's call
  2026-11-24). BRODALF never runs in the background and schedules nothing.
  It does not care what else runs on the PC. The one exception (2026-11-25):
  opening a database starts a scan, since a backup is only as good as the
  last scan. Its point is keeping track of
  what has been backed up, and to where, from the original folders. The
  person chooses when to scan, back up, check and restore, and sees where
  each job and each drive stands. On open and on plug-in it only reads which
  drives are present, with their free space and health data. Free space per drive is recorded on plug-in and
  before and after every backup. A tray icon or always-on mode was rejected.
- **Checksums are the truth.** Whether data is safely held is decided by
  BLAKE3 checksums, everywhere: quick and full checks, read-back, move and
  rename detection.
- **Offline removable drives.** A drive is identified by the
  `BRODALF.media` file on it, never by its letter.
- **No cloud storage for now** (owner's call, 2026-10-07). OneDrive and
  Dropbox as secondary storage were built in 0.3.0 (OAuth with PKCE, tokens
  in Windows Credential Manager, app-folder access, chunked uploads) and
  removed in 0.4.0. The code is in git history at tag `v0.3.0`:
  `src/cloud.c`, `src/http_*.c`, `src/secrets.c`, `tests/test_cloud.c`,
  `tests/mock_cloud.py` and the cJSON dependency. A catalog written by
  0.3.0 that lists a cloud account still opens: the account is shown as
  unsupported, nothing can be backed up to it, and the copies it holds
  still count towards the number of copies you want, as a place of their own.
- **The catalog holds no file data**, only where the bits live. A file's
  first copy stays in its backup root's folder on the drive, and later
  versions stay browsable beside it in a `.versions` folder.
- **Encryption is optional**, and off unless chosen: per drive, per
  folder (since 0.8.0) and for the database file. It encrypts file
  contents; file and folder names stay readable so a drive is still
  browsable, unless the person chooses to hide them on an encrypted drive
  (since 0.9.0).
- **Extra places are secondary** (since 0.8.0): a folder that gets a
  second copy of the starred files only. It must be described, its copies
  never count toward the copies wanted, and BRODALF talks to no cloud
  service.
- **Windows is the platform, the GUI is the interface**: native Win32 in C,
  with standard menus (File, View, Tools, Help), tabs for the database,
  the next backup, local backups, starred files, encryption and restoring
  (since 0.8.0), and a prominent progress area. POSIX builds exist for tests and the CLI. A
  cross-platform GUI waits until after 1.0.
- **Startup flow**: open BRODALF; until a database is open only New, Open
  and Recover are available. A new database asks for its backup roots first,
  then where to save the file. Opening one reads which drives are plugged
  in and scans the backup roots, and the ghost tree stays greyed out until a
  copy is verified on connected storage. Clicking an entry shows its
  details in a second pane.
- **A copy of the database goes onto each drive** at the end of every
  backup to it, as `catalog-r<number>-<letters>.brodalf`, never over an older
  copy. Space is kept free on
  every drive so it always fits (512 MB by default).
- **Never overwrite, move or delete on a drive** (2026-11-25). Old versions
  are never pruned; a new version goes alongside the old under `.versions`.
  A moved file or root is recorded in the database only; the copy on the
  drive stays where it is. Restores never overwrite either.
- **Nothing is dropped from the database without the user's say**: deleted
  and newly left-out files are listed for the user to keep tracking or
  forget, and forgetting leaves the copies on the drives.
- **Ransomware**: before a backup, if many files changed at once, stop and
  ask, with the list of changed files (the automatic pause of 0.3.0 to 0.5.0
  was taken out in 0.6.0).
- **One database is one set of backup roots.** To back up a different set,
  make another database; databases are never merged, and BRODALF writes
  nothing on the files it backs up.

The original design write-up lives at
https://claude.ai/artifact/RMxcPVGY6unWn917nXnJ8w, but everything that
matters from it is in this section and in [docs/DESIGN.md](docs/DESIGN.md),
which describes the current implementation.

### How it is built and tested

- `cmake -S . -B build && cmake --build build && ctest --test-dir build`.
  Tests in `tests/`: `core` (end to end), `crypto` (about 50 s under ASan
  because of Argon2, 2 s in Release), `blake3`, `misc`, `memory`, `gaps`;
  the flows walked in 0.15.0: `flow_main`, `flow_scan`, `flow_drives`,
  `flow_restore`, `flow_cli`; `flow_tests` (real disk details),
  `flow_shadow` (shadow copies), `windows_volumes` (Windows only: FAT32,
  exFAT, long paths, a share); `needs_check` (a drive Windows says needs
  a check: nothing left there removed or written over); the command line:
  `cli_exit_codes`, `cli_flow`, `cli_flow_drives`, `cli_restore`,
  `cli_needs_check` (GCC and Clang, not Windows); `many_files`;
  `big_database` (100,000 files: every whole-database step a backup or
  the window takes must stay under 10 s); the review of 0.15.0:
  `still_missing`, `read_back`, `drive_content`; `power_cut_*` (Linux:
  power cuts and kills in the middle of a backup, restore, check, a
  drive's setup and a recovery, in a model of the disk, see
  [Power cuts](docs/DESIGN.md#power-cuts-and-crashes); a test for each
  command, 8 points, about 18 minutes in all; `BRODALF_POWER_CUT_POINTS`
  and `BRODALF_POWER_CUT_SEEDS` set others);
  and `version_match` (the window app's version in `gui/brodalf.rc` and
  `gui/brodalf.manifest` is the one in `CMakeLists.txt`). A check
  that cannot be set up says "not tried", and fails on CI.
- The disk under many a virtual computer says nothing of itself, and then
  what BRODALF does on a disk that does (it finds a folder that was renamed,
  say) is not tested there. `-DBRODALF_TEST_DISK="Disk|SERIAL-1|volume-1|gpt:table-1|1"`
  (model, serial number, volume serial, partition table ID, partitions;
  Linux) builds the tests, and the programs they run, with those details for
  every real disk that leaves them out, and has that disk be a volume that is
  plugged in, as the one a test runs on is on Windows. Run the quick tests
  once like that, and once with the serial and volume numbers left empty and 4
  partitions, as GitHub's computers have it. Never for a build people use.
- CI is `.github/workflows/c-core.yml`: on every push to any branch and
  every pull request it builds and tests on ubuntu-latest and
  windows-latest (MSVC, as an administrator). On Windows it first makes
  1 GB FAT32 and exFAT virtual disks and a share of the runner, and tests
  them every time. It uploads `brodalf.exe` and `brodalf-cli.exe` as the
  `brodalf-windows` artifact. What a push or pull request changed
  (`.github/changed.sh`, plain git, everything when it cannot tell)
  decides the slow parts: `power_cut_*`, in jobs of their own side by
  side, run short (4 points beside the points they always cut) unless
  `src/` (but `platform_win32.c`), `cli/`, `third_party/`,
  `tests/crashfs/`, `cmake/` or `CMakeLists.txt` changed, and then at 8
  points with a second cut, about 5 minutes; the **Benchmark**
  step runs only when the code, the build or the benchmark changed. Once
  a week (Mondays, 03:17 UTC) everything runs, the profile too, and
  `power_cut_*` at 100 points and 2 seeds; a release runs that too and is
  not published unless it passed.
- `.github/workflows/ui-screenshots.yml` (**Window app**) drives the
  window app with `tools/ui-screenshots/` through its tabs, menus, dialogs
  and jobs: in English, light, on every push that changed `gui/`, `src/`,
  `cli/`, `third_party/`, the build, the screenshot tool or that
  workflow; in all three languages, light and dark, by hand. It fails on
  a crash, a hang, an error in the
  app's log, or a step that does not get its window, dialog or job. The
  screenshots are kept as an artifact, and a run started by hand also puts
  them on the `ui-screenshots-images` branch.
- The pictures in this README are taken by the same tool:
  `tools/ui-screenshots/readme-pictures.ps1` on a throwaway Windows machine
  makes a small database and writes `docs/images/`. Run it again when the
  window changes.
- `tests/bench_many.c` times a scan, a backup, a check and a restore of
  many small files and of a few big ones, and checks the counts; ctest
  runs it with a small number, and CI's **Benchmark** step with 20,000
  files on Linux and Windows when the code, the build or the benchmark
  changed, and weekly (and, on Windows, weekly and by hand, again on 5,000
  files with the sampling profiler on). The numbers are in [Speed](#speed).
- Until 0.3.0, Windows testing was done from Linux: cross-compile with
  `cmake/mingw-w64-x86_64.cmake` (`gcc-mingw-w64-x86-64`) and run under
  `wine64` with `LANG=C.UTF-8`; GUI screenshots were taken with Xvfb,
  xdotool and ImageMagick. Note that the released zip is the MSVC build
  from CI, not the MinGW build that ran under Wine. Wine has no VSS, no real disk model or SMART data and no real plug-in
  notifications.
- Vendored in `third_party/`: SQLite 3.45.0, BLAKE3 1.8.9 (with its SSE2,
  SSE4.1, AVX2 and AVX-512 assembly and C files), zstd 1.5.6
  (single file) and Monocypher 4.0.2. Nothing is downloaded at build time.

### Releasing

Releases are made only by hand, on the owner's word. Every push to any
branch builds and tests; nothing is published because of a push or a
version number. To ship: merge to `master`, set the version in
`CMakeLists.txt` (`project(brodalf VERSION x.y.z)`, the VERSIONINFO in
`gui/brodalf.rc` and the assembly version, x.y.z.0, in
`gui/brodalf.manifest`; the `version_match` test fails until the three
agree), update `.github/release-notes.md`, then **Actions > C
core > Run workflow** on `master` with **release** ticked. Once the
builds, their tests and the long power-cut run have passed, that publishes
`vx.y.z`, if it does not exist yet, with the zip of the two exes plus this
README and THIRD-PARTY-NOTICES.txt, the NSIS installer built from
`installer/brodalf.nsi`, and the release notes. The exes are unsigned.

### What the first real-PC test showed

On 2026-10-04 the released 0.3.0 was run on a Windows 11 laptop with a
29 GB SanDisk USB stick (FAT32) as the drive, the protected folder inside
OneDrive, 13 bogus files (5.6 MB) with a `.tmp`, an empty file, a one-byte
file and an accented name among them. Everything in the loop worked first
time and no error report was produced:

- scan (12 files, the `.tmp` left out, nothing skipped as a link);
- setting up the drive and backing up (12 copies, all identical to the
  originals by SHA-256; `BRODALF.media` and `catalog-backup.brodalf` on
  the stick);
- the file details and **Drives...** with the real hardware: make, model,
  serial, firmware, bus, volume, free space and the "does not pass SMART
  through" note;
- a full check (12 good); editing, renaming and removing files, then
  backing up again (the old version under `.versions`, the renamed file
  moved on the drive instead of copied, the removed file kept);
- restoring the folder (identical to the source);
- the **At risk** window; closing (catalog saved, lock released).

Also seen: the first launch had
been left at the catalog chooser while a second was started, so two
instances ran at once (the lock file kept them apart). The four bugs fixed
in 0.4.0 came from the code review of the same day and this test:

1. OneDrive and Dropbox placeholder files carry the reparse-point
   attribute, and the scanner treated every reparse point as a link to
   skip (`src/platform_win32.c`). It did not bite in the test because the
   files were freshly created, but a synced folder could have gone
   entirely unprotected. Only name-surrogate reparse points (symbolic
   links, junctions) are links now.
2. A copy found damaged by a full check was marked good again by the next
   quick check when its size and time had not changed, which is what bit
   rot looks like (`src/media.c`). A copy found missing or damaged now
   stays so until a re-read matches its hash.
3. The shadow-copy helper (`brodalf.exe --shadow-copy`) was started after
   the GUI's `CoInitializeEx(COINIT_APARTMENTTHREADED)`, so VSS ran in a
   single-threaded apartment with a blocking wait, the classic hang. The
   helper now runs before COM is initialised (`gui/main.c`).
4. The **At risk** list said "changed since its last backup" for a file
   whose newest version was already backed up (`src/risk.c`).

### Open items: what still needs trying on a real Windows PC

Everything new in 0.15.0 (built by CI, tested on Linux, and on the Windows
runner as an administrator with real FAT32 and exFAT volumes and a share on
the runner itself). On a real PC: a VeraCrypt container, or another file
whose modified time a program puts back, caught by its change time, and
whether FAT32, exFAT and real network shares keep a change time at all; a
missing backup root found on another drive letter; Windows' own busy
profile files skipped in a real user folder; a root on a slow or
disconnected network share waiting for it; a drive whose disk really
reports another serial number (a USB bridge or enclosure swapped) and a
real USB bridge; a drive reformatted in Explorer and set up again as the
same drive; a mapped network drive letter against its `\\server\share`
path, and a disconnected letter that is slow to answer; how far Explorer
opens the copies counted as having long paths; OneDrive online-only files
where a restore writes, and a restore into a folder it may not write to;
a backup root reached by a short 8.3 name (`PROGRA~1`); the passphrase
prompts and menus in a real console, and `--plugged` with real drive
letters; USB drives plugged in and pulled while BRODALF is open; the
administrator prompt for the shadow-copy helper; the installer; and every
new dialog in the three languages, with the keyboard, a screen reader,
high DPI and a second monitor. The two small faults the CI screenshots
showed in 0.15.0 are fixed in 0.16.0: the list in the "back up to every
drive" question no longer indents its first line more than the rest, and
the questions are dark in dark mode (the dark ones show only in the
screenshot run started by hand).

Everything new in 0.16.0 (built by CI, tested on Linux and on the
Windows runner, none of it on a real PC yet): a drive locked by BitLocker plugged in, unlocked in
Explorer, and plugged in already when BRODALF opens; the questions in
dark mode, in the three languages, with the keyboard and a screen reader;
a file encrypted by Windows (EFS) in a backup root, read by its own user
and by another; a sparse file on NTFS backed up with its holes left out
of the copy, and restored; the drive test on a real USB stick and on one that holds less than
it says; and the window on a database of 100,000 files or more, with
nothing freezing while a backup is worked out. From the speed work: a
backup, a check and a restore of many small files to and from a real USB
stick and an internal disk, to see the [Speed](#speed) there; a drive
pulled, and the power cut, in the middle of a backup and of a restore to
an NTFS drive and to a FAT32 or exFAT stick (no file may be left looking
backed up or restored that is not); a restore into a folder where another
drive is mounted; two files whose names differ only in letter case (a
WSL or network folder) backed up to an NTFS drive and an exFAT stick; and
the catalog of a big database after the app is closed while a scan runs.

Everything new in 0.17.0 (built by CI, the power cut only on Linux in a
model of the disk, none of it on a real PC yet): the power cut, or a
drive pulled, in the middle of a backup and of a restore into new
folders on a real FAT32 or exFAT stick (the volume is flushed whole
before anything in them counts), and how long that flush takes on a
slow stick; two drives cloned from one another (a copied card) in one
backup; a check of a real USB stick and of a spinning disk, now that it
reads a few copies at once; a first scan of a big folder stopped by a
crash after more than five minutes, and the next scan carrying on; a
drive plugged in while the window is open, not offered as a new disk;
and a recovery sheet printed by 0.17.0, followed by hand to find the
file list on a drive.

Everything new in 0.24.0 (built by CI; much of the window app checked
only by building it or under Wine, never on a real PC): a wiped, cloned
and moved drive on real USB disks; a virtual disk file (VHD) as a drive;
a restore into very deep folders; the window's new drive cards and
Problems column with real same-disk, read-only and full drives; and the
new texts read in German and Spanish by a speaker.

Everything new in 0.23.0 (built by CI; the window app driven by its
test run on a CI runner, never on a real PC): two partitions of one real
disk set up as drives, with the setup question and the full-copy bars; a
real USB stick where little fits beside bigger drives, with the big
button and a backup to every drive; a real power cut between the copies
and the database save; Last seen on real drives; and the window's new
texts read in German and Spanish by a speaker.

Everything new in 0.22.0 (built by CI; the window app driven by its
test run on a CI runner, never on a real PC): a real extra place such as
a Dropbox folder filling to its size limit; the database-copy space and
the reserve warning on a real drive that has many copies; the list of
earlier copies after turning on the database file's encryption with
drives in a drawer; a real drive too small for BRODALF plugged in; the
many-files-changed stop on one of several real drives; and the window's
new texts read in German and Spanish by a speaker.

Everything new in 0.21.0 (built by CI; the window app driven by its
test run on a CI runner, never on a real PC): a real USB stick smaller
than the space kept for the database, set up in the window; Restart now
after a language change; the task dialogs' renamed buttons in a German or
Spanish Windows; the one-question restore with Keep both over real files;
and the window's new texts read in German and Spanish by a speaker.

Everything new in 0.20.0 (built by CI; the window app driven by its
test run on a CI runner, never on a real PC): Eject after a backup to a
real USB drive; the warning before saving a key sheet to a real
OneDrive, Dropbox or Google Drive folder; a real drive pulled during a
command-line backup (the engine's own test pulls one just before a
group is written); text that grows to fit in German and Spanish on a
real screen; locale numbers typed into the extra place's size limit;
and the window's new texts read in German and Spanish by a speaker.

Everything new in 0.19.0 (built by CI; the window app driven by its
test run on a CI runner, never on a real PC): a check of a real drive
that finds a damaged copy, then the backup that moves it aside and puts
the good one back; the warning-bar lines for files in use, links and
files too big, and their buttons; Set up a drive... listing real USB
drives; two drives on one real disk told apart; Ctrl+C typed at a
command-line question in a real console window (CI sends it as a
console event); and the window's new texts read in German and Spanish
by a speaker.

Everything new in 0.18.0 (built by CI; power cuts simulated from what
BRODALF recorded, on Linux and on Windows virtual disks, never a real
cut; none of it on a real PC yet): a real power cut, and a drive pulled,
during each job, then opening the database to see the job cut short
said and its step offered; the exFAT top-folder flush on real sticks
(CI's virtual disk was probed, Microsoft does not publish the driver);
USB bridges and drives that may not honour flushes; a damaged drive ID
file moved aside in the window and the drive set up again as itself;
the new questions and warnings in the window, in the three languages.

A drive that was not closed properly (in 0.18.0, tested on Linux
through a test hook only): a real FAT32 or exFAT stick pulled out
while in use, then plugged in again, to see that Windows marks it as
needing a check and that BRODALF says so (in the warnings bar and on the
command line), removes nothing on it and still backs up, also with the
database on it; the same after a power cut; the warning gone once the stick is
checked in File Explorer; and a drive on NTFS, whose mark should behave the same way.

Since 0.15.0 the Windows runner does these items from the lists below for
real: a FAT32 volume with a file of 4 GB or more, exFAT and FAT32 modified
times, a network-share backup root (the runner's own share), the
shadow-copy helper's access check and a shadow copy of a file in use, the
disk details of the runner's disks, a `subst` drive, and a crash with an
encrypted database open. The rest of each list still needs a real PC.

Everything new in 0.14.0 (built by CI, tested on Linux
through links, and on the CI runner through a `subst` drive and, where it
can be mapped, a drive mapped to the runner's own share): a real mapped
network drive and its `\\server\share` path added as one root, with the
network up and down; a `subst` drive; a folder typed from the current
folder in the command line.

Everything new in 0.13.0 (built by CI, tested on Linux
only): a root found by its files on another drive letter and under another
user name; the missing-root choices offering that folder; a folder of other
files at a root's path held as it was.

Everything new in 0.12.0 (built by CI, tested on Linux only): Windows' empty Documents after a reinstall held as almost
empty; a root on an unplugged USB disk waiting for it; disk serials of two
partitions of one USB disk and of a disk behind a USB bridge; a drive on
the system disk; SMART saying a disk is failing; a drive reformatted in
Explorer and plugged back in; OneDrive files edited on another device;
junctions and symbolic links inside a root and chosen as a root; an
Outlook .pst open while backing up (the shadow-copy offer); free space on
a restore folder; every new dialog and table in the three languages; and
a screen reader on the file view.

1. Everything new in 0.11.0, seen only in automated screenshots on a
   Windows CI runner and never used by a person: the Explorer-style tab
   with real files (double-click, Backspace, sorting, right-click in both
   panes, a large database), faded files with a real USB drive unplugged
   and plugged back in, a database opened on a PC without its files, the
   low-window log and its strip, Settings in one window, dark mode on a
   real display, and the German and Spanish log.
2. The encrypted database in memory (0.10.2), tested on Linux and by the
   Windows CI build only: **Encrypt the database file** turned on and off
   while a database is open, with `%TEMP%` holding no `brodalf-*.db`
   files meanwhile; a backup and a save of a large encrypted database,
   and the memory it takes; a crash report (Windows Error Reporting) with
   an encrypted database open.
3. Everything new in 0.10.1: it was seen only in automated screenshots
   on a Windows CI runner, never used by a person. In particular a real
   USB drive for Recover the database (the screenshots used folder
   drives), the restore buttons in Damaged files, Changed since the copy
   and Left alone by the last restore, and the bars during a backup to
   several drives.
4. Everything new in 0.10.0, which was only compiled and tested by the
   Windows CI build and never run on a PC: the keyboard (Tab order, the &
   letters in German and Spanish, the shortcuts), job results with
   problems and Show what went wrong, the window staying responsive on a
   large database, the drives line and warning line, the wider dialogs,
   high contrast and the legend, a second monitor at another scaling, a
   shutdown during a job, sorting the tables, the icon, the read-back
   offer; pulling a USB drive during a check and a backup (it should say
   the drive went away and mark nothing missing); a restore with a
   damaged copy on one of two drives; a FAT32 stick with a file of 4 GB
   or more; a network-share backup root; the shadow helper's access
   check; the installer's question with BRODALF open.
5. Everything new in 0.9.0, none of which has run on Windows (it was built
   for Windows and the Windows CI build passes, but the window has not been
   looked at): dark mode in every tab and dialog, and switching while
   BRODALF is open; the German and Spanish window, above all whether longer
   text is cut off in the dialogs and buttons, which are laid out for
   English; the hide-names boxes and a drive set up with them, backed up,
   checked and restored; the shadow-copy offer, the administrator prompt
   and the backup that follows; compressing and uncompressing a real USB
   drive from the window (the engine part runs in the Windows CI tests),
   and the refusal on exFAT; the start-up choice with the last
   database from `%LOCALAPPDATA%`, and the window greyed out until one is
   open.
6. Everything new in 0.8.0, none of which has run on Windows, and the
   window has not been looked at since the tabs went in: the six tabs and
   their buttons and tables, the File, View, Tools and Help menus, the tab
   remembered between runs; starring and encrypting from the tree, ★ and
   [encrypted] in the tree; adding an extra place (a real Dropbox or
   OneDrive folder, and a network share), its size limit and backing up
   to it; an encrypted folder on a plain drive, and the time it says
   encrypting takes against a real backup; backing up to two or more USB
   drives at once against one after another.
7. Plugging in a known disk while BRODALF is open: the device-change
   notification should only add a line to the log ("... is plugged in") and
   light up its files; nothing else should start. The test had the stick
   plugged in before launch, so this never fired.
8. Everything new in 0.7.0, none of which has run on Windows: the menus
   and right-click menus; New database, Open and Recover from a drive; the
   scan on open and the question about a backup root that moved; the line
   beside the buttons and the three kinds of progress bar; backing up with
   nothing overwritten (`.versions`, `catalog-r<revision>.brodalf`, the
   space kept free, a full drive); the many-files-changed question and its
   list; marking a drive lost or broken, and Found it; stopping and
   resuming a backup root and its own skip list; the deleted-files triage;
   the bit-rot scan and damaged files; restores that never overwrite, Files
   the last restore left alone, restoring one version and the deleted
   files; backups at low priority; the installer's desktop shortcut.
9. From 0.6.0: Status of every disk, the CSV export opened in Excel (the
   accented names, the leading-quote guard against formulas), and OneDrive
   online-only files left alone.
10. **Drives...** with internal disks: SMART from NVMe and SATA, the admin
   fallback (whose reading is currently replaced by the next unprivileged
   one), and RAID-mode laptops. The USB stick path is confirmed. Since 0.5.0
   the temperature comes from property 52 and the ATA table is only read
   from ATA disks.
11. Everything new in 0.5.0, none of which has run on Windows:
    - speed: the AVX2/AVX-512 paths in the MSVC build, the copy writer
      thread, and how much the scan pool and batched fsyncs gain on real
      disks (spinning disks especially; `NtFlushBuffersFileEx(NO_SYNC)` on
      NTFS, FAT32 and exFAT);
    - Stop while a job runs, and Close during a job and during end-of-job
      questions;
    - modified times on copies and restores (NTFS, FAT32, exFAT);
    - a case-only rename (Photo.JPG to photo.jpg) on NTFS and exFAT;
    - a second BRODALF on the same catalog is refused, and the catalog opens
      again after a crash (named mutex);
    - the recovery sheet in a browser and printed, unlocking with the
      recovery key;
    - the installer: install, Start menu entry, uninstall, the Installed apps
      entry.

### Known issues

Everything on the 2026-10-04 code-review list was fixed in 0.5.0. Known
limits of the new work:

- Every copy is synced to the drive before it gets its name (in groups of
  256 files or 64 MB). That is what makes a cut-off copy impossible to
  mistake for a good one, but it costs time on drives with slow syncs.
- Copies of the database pile up on each drive, one per backup, since none
  is ever overwritten or deleted. The space kept free is for the newest;
  `drives` and the drive's details warn once the free space comes near
  it, and say when no files fit any more. Remove old `catalog-r*.brodalf` files by hand if a drive needs the room.
- Two PCs that use a copy of one database each know the other's backups only
  once a drive the other backed up to was plugged in and brought in. Two
  copies that were each set to encrypt after they went separate ways cannot
  be brought together.
- The list of newest copies beside a database copy is only written on
  plain drives: on an encrypted drive it would show what the encryption
  hides.
- Reading each copy back straight after writing it is left out: Windows
  would usually serve the read from its cache, so it would not prove the
  drive holds the data. A check asks Windows to drop each file from its
  cache before reading it, which Windows does not always manage (when
  another program has the file open, say), and the drive's own cache is out
  of its reach. The read-back offer after a backup says to unplug and
  replug the drive first; Check drive's read back on a later day does
  prove it. Until a copy is read back, the full-copy bars show it striped.
- Nothing of an encrypted database is on the disk unencrypted, but Windows
  may write what is in memory to its page file, or to `hiberfil.sys` when
  the PC hibernates. BitLocker on the system drive covers both. Encrypting
  a database that was plain writes it anew and deletes the plain file, but,
  as with any deleted file, does not overwrite the space it took.
- Case-insensitive matching keys (`nodes.rel_fold`) are only written by
  Windows builds, so files added to a catalog by a POSIX build have none.
- The files are encrypted with one key that never changes. After a
  passphrase change or a new recovery key, BRODALF writes a new copy of
  the database to each drive that is plugged in (on the command line, to
  each `--drive ROOT` given). The copies already on the drives, plugged
  in or not, still open with the old passphrase for good, as nothing on a
  drive is overwritten, and since they hold the files' key, so does every
  encrypted copy, those made after the change too (the command line and
  the window say so); BRODALF lists which drives hold them and how many,
  going by the key in each copy, whichever copy of the database wrote it,
  and leaves removing them to you. In the same way, turning on **Encrypt
  the database file** leaves the earlier plain copies on the drives as they
  were, and BRODALF lists them. A new key for later copies would make the database unreadable
  by 0.11.0 and older, so it is not done.
- A change that keeps a file's size and modified time is caught by its
  change time, which NTFS keeps. A backup root that was copied to another
  folder or PC is therefore read once in full at its next scan; one that was
  moved, or whose drive got another letter, is not. Where a file system or
  share keeps no change time (exFAT, FAT32), a scan cannot see such a
  change by itself, so it reads files again in turns: encrypted containers
  and virtual disks every time (known by what is in them, not only by their
  name), files in folders where something changed lately first, and every
  file within 30 days if you scan about once a week or more often. That is at least 256 MB a scan, some 10
  seconds on a slow stick, and never more than a quarter of the files unless
  that is less; a 1 TB disk full of files takes about 33 GB a day, some 5
  minutes on a USB disk. Until a file's turn comes, such a change is not
  seen; the scan and the root's details (`brodalf-cli roots`) say how many
  files were compared by size and date only. A change found this way becomes
  a new version, the earlier one stays restorable, and BRODALF names the
  file, since it cannot tell an edit that kept the date from damage on the
  disk. **Check files for damage** (`scan --bitrot`) reads them all at once.
- Some programs change a file through the PC's memory (a memory map: NumPy's
  `memmap`, some databases, scientific programs). On NTFS that moves
  neither its date nor its change time, even once it is closed. A scan finds
  it all the same where Windows keeps a journal of what is written to the
  disk (it does on its own disk, usually `C:`; not always on others), as
  long as the journal goes back to the last scan: the busier the disk, the
  shorter it lasts, so scan often. While a program keeps such a file open, only
  its first change is sure to be seen until it closes the file. When the
  journal was of no use, the scan says so once, and the backup root's details
  (`brodalf-cli roots`) until it no longer matters: then, when the size stays
  too, only **Check files for damage** finds such a change. For folders with
  such files on another disk, run
  that now and then, or have an administrator turn the journal on:
  `fsutil usn createjournal m=33554432 a=8388608 D:`.
- The default skip list leaves out Windows' own busy profile files
  (`NTUSER.DAT`, `UsrClass.dat`) and the caches and temporary files in
  `AppData`. In a backup root scanned before 0.15.0 with the default list,
  those files are marked deleted at the next scan; their copies stay.
- A backup root is looked for by its files in a few places only: under
  your user folder (when it was under another user's), the same disk
  mounted for you on Linux, and on Windows the same folder on every other
  local drive letter (not network drives). A root moved anywhere else is
  asked about. A scan points the root at a folder found there without
  asking only when it is the one such folder, at least 15 of 16 of up to
  64 of the root's files are in it at their path with their size, and the
  smallest few of them hold the contents the catalog has, and it is not on
  another disk than the root was; otherwise the
  window offers every folder found (at least half of the files checked)
  and the root stays missing until the user picks. A root set to wait for
  its disk follows that disk to another letter and is pointed nowhere else.
  If the disk a root was on before comes back later, under any letter,
  BRODALF says so and asks which folder is the real one, since only one of
  the two is backed up.
- Which disk a root is on is known by the disk's serial number, partition
  table and volume number. A disk that says none of them, or only what other
  disks say too, cannot be told from another: then only the files count, as
  for a folder of other files at a root's path (next point).
- A folder at a root's path counts as the root while more than a tenth of
  the files the catalog knows are in it as the catalog has them (or
  moved inside it), or more of them changed than went missing. Until the
  user answers, a folder of other files at that path is read (and its new
  files hashed) at every scan, then left as it was.
- A USB bridge that reports one serial for several disks makes them count
  as one copy (the safe side). Links whose target is inside a backup root
  are not listed, since what they lead to is backed up anyway.
- A skip line starting with `/` is a path from the top of the root. A
  line like `/huge.bin`, with no other `/`, is read by 0.11.0 and older
  as that name anywhere in the root, so they leave out more with it.
- "Bigger than every drive" compares with each drive's whole size, not
  its size less the space kept free.
- One folder reached two ways is known as one root only where Windows or
  the link says so without asking the network: `\\localhost\C$` and
  `C:\`, or two names for one server, still count as two folders. A
  backup root inside another stays refused, whichever way it is reached.
- A disk that says no serial number is told apart by its partition
  table's ID. A sector-by-sector copy of a partitioned disk has the same
  one, and so has a volume copied with its serial number: they count once
  until both are plugged in at once, and from then on apart. Two disks used
  in turn in a dock or USB case that gives each the same serial number are two
  once the second was set up as a new drive, its partition table's ID is another,
  and the first was plugged in again; where no such ID is read, they count once
  until both are plugged in at once. Disks written from one image and used in one
  such dock look like one disk that was formatted: the first is said to look wiped
  until it is plugged in again. A disk with no partition table (most "superfloppy"
  sticks) and no serial number is told only while plugged in with another
  drive, as `drives` says. Windows reads the partition table without
  administrator rights; on Linux it comes from udev's database
  (`/run/udev/data`).

### Backlog: suggested but not yet asked for

Ideas offered to the owner and not picked up. Pick by number.

1. ~~Recovery on a new PC~~ (0.5.0).
2. ~~A printable recovery key for the encryption passphrase~~ (0.5.0).
3. ~~A deleted-files view~~ (0.5.0).
4. ~~Replace a drive~~ (0.5.0; see the known limits).
5. ~~A printable drive list~~ (0.5.0, with the recovery key on one sheet).
6. ~~An installer~~ (0.5.0, NSIS, per user).
7. Code signing (needs a paid certificate), so SmartScreen stops warning.
8. An update check.
9. Cloud storage again (OneDrive, Dropbox), starting from the 0.3.0 code
   in git history. Before bringing it back: a Microsoft Entra app
   registration, listing-based quick checks instead of one request per
   copy, local `quickXorHash` and Dropbox `content_hash` so uploads are
   verified, and resumable chunked uploads.

10. Left for later from the 2026-11-25 answers: a cross-platform GUI
    (after 1.0). (Tabs, encrypting only some folders, starred folders
    copied to extra places and copying to several drives at once were
    built in 0.8.0; dark mode, translations, hiding names, the compression
    helper, shadow copies and the last database in AppData in 0.9.0.)
11. More languages, a native speaker's review of the German and Spanish,
    and translating the command line, the installer and the error
    messages that come from inside BRODALF.

Rejected: a tray icon or always-on mode, Windows notifications, merging
databases, and (since 0.6.0) anything that starts by itself, such as
backups or checks on plug-in, or reminders.

### Working conventions

- Build and run the tests before pushing and keep CI green. Work that
  waits for the owner's word goes on a branch (as 0.7.0 did on
  `reconcile-answers`, 0.8.0 on `four-features` and 0.9.0 on
  `six-features`); CI builds every
  branch.
- Ship a release only when the owner says so, started by hand (see
  [Releasing](#releasing)).
- Every piece of text the window shows goes through `T()` (or `TN()` for
  text with a count, `N_()` in a table that `T()` is applied to when
  shown). After changing any, run `python3 tools/lang.py update` and
  translate what it marks missing; CI runs `tools/lang.py check`. It
  also fails when an engine message or its cause has no pattern in the
  window, when Spanish does not quote a button or tab that German quotes,
  and on a second word for one thing (`ONE_WORD`). A
  translation must keep the English %-codes in the same order.
- Write user-facing text (menus, dialogs, this README) in plain language,
  no jargon; the user of the app is not a developer. Say "back up", not
  "protect", and "backup root" for a folder being backed up.
- Say plainly in notes and release text what has only been exercised under
  Wine.
