# BRODALF design

Agreed with the project owner on 2026-09-28, brought in line with the
owner's answers of 2026-11-25 in 0.7.0, and extended in 0.8.0 with the four
features the owner picked from what 0.7.0 left for later (tabs, starred
files and extra places, encrypted folders, several drives at once) and in
0.9.0 with the six 0.8.0 left (dark mode, translations, hidden names, a
compression helper, shadow copies when asked, the last database in
AppData).

## What it is

BRODALF keeps track of what has been backed up, and to where, from the
original folders. The `.brodalf` file (the database, also called the
catalog) holds no file data. It records every file and folder in the
backup roots (the folders the user chose to back up), every version BRODALF
has seen, and every place a copy of each version was written. The targets
are external and removable disks that are usually offline. Windows is the main platform and the GUI is the main way to use
it. Encryption is optional, per drive or per folder (see below).

The owner's answers of 2026-11-25 to 178 yes/no questions (kept with the
project as `brodalf-answers.md`) set what 0.7.0 and later do. Three rules from them
shape everything below: nothing on a drive is ever overwritten or deleted
(BRODALF's own scratch files aside: half-written `.brodalf-tmp` files,
removed on a yes, by the next backup that writes those files again or finds
the drive short of room, and, where a restore wrote, when the database is
next opened; the copy of the database from a backup's start, once the one from
its end is there; and the drive test's test files, which the owner said on
2026-12-06 can always be deleted), and nothing there is moved except a copy
a check found damaged, set aside whole under `.versions` so the good copy
goes back to its place (approved in the 0.18.0 review), and a damaged drive
ID file, kept as `BRODALF.media.damaged`; nothing is dropped from the database without the user's say; and
nothing starts by itself except the scan when a database opens.

## Flow

1. Open BRODALF. Until a database is open, only New, Open and Recover are
   available.
2. A new database asks for its backup roots first (any number), then where
   to save the `.brodalf` file.
3. Opening a database scans the backup roots: path, size, modified time and
   a BLAKE3 checksum for every file. This scan is the one thing BRODALF
   starts by itself. A root whose folder is not there is left as it was and
   the user is asked where it is now; one that cannot be found is offered a
   restore from the drives instead.
4. Show the ghost tree. Everything starts greyed out.
5. Plug in a drive and back up. Files light up once a correct copy is on a
   connected drive.
6. Plugging a known drive in reads its `BRODALF.media`, free space and
   health data and lights up the matching files; unplugging greys them out.
   A drive whose oldest read-back is older than "check_days" offers a check.
   Otherwise nothing happens until the user presses a button.
7. BRODALF is not resident, schedules nothing and does not care what else
   runs on the PC.

## Nothing automatic

`brodalf.exe` takes one argument, a database to open; an argument that
starts with `--` makes it exit with 1 without a window. The options
"auto_backup", "guard_percent", "keep_versions" and "keep_days" of earlier
versions are gone; `bd_option_get` returns -1 for them. The options left are
"check_days" (180), "verify_days" (30), "reserve_mb" (512),
"low_priority" (1) and "parallel_copies" (0, since 0.8.0), plus the skip
lists and the copies wanted.

A backup started in the window scans the backup roots first, whichever
button, menu or question started it (`scan_then`): the backup, or the
reading of what it would copy, hangs on the scan job (`job.after`) and
follows it when it ends, so the question about many files changed at once
is asked of what is there now. One scan does for several drives. It is left
out only when a whole scan that took over ten seconds ended less than a
minute ago and no other program was in front since (`scan_is_fresh`). A scan the user stops takes the backup
with it, unless they then ask for one without it; one that fails does not
hold it up. The end of a backup, the green headline and the drives' cards
say as of when that scan was (`bd_oldest_scan_ms`), and an hour after it
nothing is green (`SCAN_OLD_MS`). The command line's `backup` scans only
with `--scan`; it, `need`, `at-risk`, `status`, `sets`, `pending` and
`changed` name the scan they speak of once it is a minute old.

There is no preview window before a backup (answer 92). The GUI keeps one
line beside its buttons up to date with `bd_backup_preview` for every
plugged-in drive: what `bd_backup` would copy, how much, and whether it
fits. It reads only the catalog and the drive's free space. The backup and
the preview count the block each new folder takes too, where the drive's
file system gives a folder one. The preview also
counts the files whose copy on the drive is good and how many of them
changed or were deleted since (moves aside); a changed file counts only
while no backup ever copied its contents now, so neither a drive kept away
from home nor copies that are lost or damaged since trip it; a quarter or
more of at least 50, over all the backup roots together or over any one
root on its own, is `mass_change`, and the GUI then asks before backing up,
with a list of the changed files (`bd_list_changed`). Of 10 to 49 files, nine in ten
have to have changed or be gone, and as many have to look encrypted now
(`small_hit`, by [what contents look like](#what-contents-look-like)). A deleted file counts
when the job that found it gone (`nodes.since`) came after the last backup
to that drive that went through (`media.through_job`; a refused, stopped or
cut one did not) and after the user last accepted a change
(`alarms.accepted_job`), so ordinary deletions do not add up over weeks;
over every drive, after the last one that went through to any drive holding
the file, but one found in a mass change as long as a drive holding it has
not taken it in (`GONE_COUNTS`). One a skip rule left out never counts, nor when a
scan finds it gone later.
That is for the warning alone: `restore --changed` also brings back the
files deleted earlier, until they are marked as seen or a change is
accepted (`GONE_COMES_BACK`), and `changed` and the window's list name them
apart (`bd_list_gone_before`), as an attack may delete a few files first.
All of it goes by the order of the jobs, never by a time. A mass
change is remembered until the user accepts it (a row in `alarms`: the first
job of it, the job that found it, the root or every one; `bd_mass_change_hold`,
set by a scan, a preview and any refused backup; `bd_mass_change_accept`, by
`--accept-changes` or "Back up anyway"): until then a drive or extra place
that would copy those contents trips too (`held_waiting`), also one that
holds none of the changed files and would take them in as new ones, and
a copy of them made without the user's word never makes them count as
backed up. The command line's `backup` to several drives leaves out only
the drives it trips for, says which and why, and backs up the others
(exit 2); exit 5 when it trips for every drive, whatever extra places
would take. A change that trips one drive only (over the files it holds,
not over every drive) is held for that drive too
(`bd_mass_change_hold_drive`), once the drives that go ahead are known:
they take the contents in, and over every drive a copy of held contents
is not counted as what a drive holds, so the scan still warns, `changed`
lists them, `restore --changed` brings back what was there before, and
that drive stops again until the change is accepted. The GUI also asks before a backup
when nothing has been scanned yet, and says after a stopped scan that a
backup works from what the scans so far found.

`bd_media_status_get` says where a drive stands from the catalog alone:
live files whose current version, an older version or no version is on it
(with sizes), deleted files whose last version is on it, old versions in
`.versions`, bad and never-read-back copies, the last backup job and the
last check job. The `jobs` table keeps those (there is no job history to
browse any more). `bd_export_csv` writes every file with its drives as
UTF-8 CSV with a BOM; every text field is quoted and a leading
`= + - @`, tab or CR gets a `'` so a spreadsheet does not run it as a
formula.

Free space is tracked in `space_log(media_id, at_ms, total_bytes,
free_bytes, event)`, written when a drive is plugged in and before and
after every backup to it (the last 100 for each drive); `media` carries the latest reading.

With "low_priority" (the default) a job's threads run at the lowest
priority for the processor on Windows (`bd_thread_low_priority`), so the PC
stays usable. Not in Windows' background mode: there each read and write
also waits until the disk is idle, which on a slow disk made a restore of
small files three times as long, and other programs, which had to
share the disk with it for that long, waited no less for theirs. Every job keeps the PC awake while it
runs.

## Moves and renames

Versions belong to paths, so a renamed folder looks like deleted files plus
new files with the same checksums. After every backup root is scanned, a
file new to the catalog whose hash and size match exactly one file that went
missing, and no other new file, is that file moved or renamed: the old node,
with its versions, its past and its copies wherever they are on the drives,
takes the new one's place, and the new node goes. The names it had are in
its past (see History), so each finds it.
A file and a folder have a node each, also of one path, so a file that is
moved into a folder of its own name takes nothing of that folder with it.
Files with the same contents as others are matched by the folder that moved
with them; those are found by contents and the end of the path in one index
(`temp.mv_new`), so the time grows with the files, not with their square.
After matching, as many files must be in the catalog as before, and after
each root's walk as many as the walk met; else it is undone and said. Ctrl+C
stops the matching too: the scan's files stay as new and deleted, and the
next scan matches them (`moves_left`).
Nothing on a drive is moved (answer 74): the copy keeps its old path on the
drive and the catalog records it, so nothing is copied again. Pairs that are
not unique are left as a delete plus a new file.

The scan does not count as new a file it finds again where it was deleted
(`files_back`: put back by a restore or by hand), nor a new file whose hash
and size match a version that has a good copy on a drive (`files_same`: a
copy kept beside another with Keep both, answer 97). Such a file still gets
a copy of its own at the next backup, since copies belong to one version of
one path; the count only keeps it out of the new files (critique 0.22.0, 30).

On Windows names ignore letter case, so a path that only differs in case
from one the catalog knows (Photo.JPG that is now photo.jpg) is that same
file, renamed: the scan looks it up by `nodes.rel_fold` (the path folded
with Windows' own case mapping, indexed, and only looked at for paths the
catalog does not know exactly) and renames the node, keeping its versions
and copies. Elsewhere paths stay case sensitive and the key is not stored.

A backup root's folder on a drive sits next to `.versions`, `BRODALF.media`
and the catalog copies, so a root with one of those names (in any case)
gets a name with `_` in front (`_versions`).

A root is its folder structure: the files the catalog records at their
paths inside it. `sources.path` is only where it was last, and nothing
about the computer is kept but which disk that was (below). A root that moved as a whole (another user
name, another drive letter) is pointed at its new place with
`bd_source_relocate`, which changes only `sources.path`. What the folder there holds may be older
than the last backup, so a backup leaves the root out until a scan has
compared the two (see Files behind their last backup).

### Finding a root by its files

Before a scan walks its roots, each root whose folder is not there is
looked for (`bd_source_find`): the same folder under this user's home
folder when it was under another user's home folder next to it, the same
disk mounted for this user (`/media/<user>`, `/run/media/<user>`), and on
Windows the same folder on every other local drive letter (fixed,
removable and RAM disks; not network drives, which can hang). A folder
counts when at least half of the root's files the catalog checks are in it
at their path in the root with their size: up to 64 files with contents,
picked by checksum so the same ones are checked each time (a root without
any is checked by the names of its folders and empty files). When exactly
one folder counts, and it is not on another disk than the root's (below),
the root is relocated there, the scan goes on there and
`roots_found` counts it; when several do, or it is on another disk, the log
names the best and nothing is picked: it may be an old copy. A root whose folder is there is never moved by this:
when the folder is held (below) and another folder holds its files, the
log says so and the user decides.

### Is the disk at the path the root's disk?

`src/rootdisk.c`. A drive letter goes to whichever disk is plugged in, so
before a root is walked the disk there is compared with the one it was on at
its last scan (`sources.disk_ident`: model, serial number, size, partition
table ID, volume number; `bd_disk_compare`, as for drives). `bd_root_disk_at`
says one of:

| Verdict | When | Then |
| --- | --- | --- |
| own | the same disk and volume, or the same volume and size with another serial number (a dock, another USB case) and the partition table not against it | scanned |
| untold | one side says nothing that tells disks apart (shares, some USB boxes, virtual disks) | scanned; the files decide, as below |
| unclear | the volume of a clone on another disk, the same disk formatted anew, another volume where nothing else is told, a share where a disk was; also another disk that Windows runs from | by the files (`as_left`) |
| other | another disk | held |

`as_left` looks at the newest 48 files and 48 others picked by checksum: with 15
of 16 there in their size and none older than the catalog has it, the disk
took the root's place (cloned, restored, replaced) and is noted as its own;
else the root is held. A held root is not walked: it is in
`temp.missing_sources` with `other_disk` set, `roots_other_disk` counts it, and
`bd_source_info.other_disk` is read anew each time. First its own disk is looked
for on the other volumes (`root_on_volume.<id>`: where on its volume the root is;
`bd_root_follow`), and the root follows it, also one that waits for its disk.
`bd_source_relocate` to any folder, the same one too, is the user's word that
the files are there (`bd_root_disk_accept`), as is a restore into it.

A root that went on on another disk while its own was away, by its files or
because the user said so, keeps where it was (`moved_from.<id>`: path, disk,
place on the volume) until the user chooses between the two. When that disk is seen again under any
letter, `bd_source_come_back` says so and the user picks. The disk decides,
so it is asked even when the folders in it were reorganised since.

### Is the folder at the path the root?

After the walk, the files the catalog knew in the root are sorted into
kept (where the catalog has them as it has them, or moved inside the root:
their checksum and size are those of a file new in this scan of it,
`temp.scan_new_hash`), changed (at their path, other contents) and lost
(neither). Files new in the root do not decide whether it is held. When `lost > 0`,
`kept * 10 <= known` and `lost > changed`, the scan of that root is rolled
back and it is listed like a missing root (`roots_emptied`,
`bd_source_info.files_gone` = lost) until the user says where it is,
restores it, or says the files were deleted (`bd_source_accept_gone`). An
empty folder made under the same name and a folder of other files with the
same path are both held; a folder whose files were all edited is not.
How many unknown files stand in a held root is kept beside the hold
(`held_new.<id>`, `files_new_there`): five or more, and at least half as
many as are gone, is what ransomware that renames leaves
(`bd_root_replaced`): the ransomware alarm is raised (see
[Ransomware](#ransomware)), and the restore goes into another folder first.
Its files are not changed ones: the mass change list and
`restore --changed` name the root as not included. Files a restore has yet to
bring back do not count here, and are not marked deleted (see
[Files behind their last backup](#files-behind-their-last-backup)).

## What a folder's listing says

A folder keeps a size and times of each file in it, and NTFS, ReFS, FAT and
exFAT bring those up to date only when a program closes or flushes the file
(on NTFS and ReFS, for a file with several names, only under the name it was
written through). A log or a virtual disk that stays open would look
unchanged for as long. So on those the walks (`bd_walk`, and `src/walk.c`
for scans) ask each file of a listing for its own (`own_batch`,
`src/platform_win32.c`; `ask_some`): on NTFS and ReFS with
`NtQueryInformationByName`, elsewhere with `NtQueryFullAttributesFile`, by a
few threads. No file is opened. It is most of what a scan with nothing
changed takes. A share of a Windows PC is asked too,
by more threads, but each file is a question over the network (some 6 seconds
for 50,000, where the listing takes 1); a NAS makes its listings from the
files, and is taken at its word.

A write through a memory map moves neither the modified nor the change time on
NTFS, not when the file is flushed or closed either. The disk's change (USN)
journal has it, as a data overwrite, once the pages are written, without a
name or a date being touched. It has one such record for all the writes from
the first until every program has closed the file: of a file kept open, the
first write after a scan's place in the journal may be in it, later ones are not
until the file is closed. So a scan notes where the journal is as it
begins (`bd_journal_now`; the setting `journal.<root>`: volume, journal and
place, written when the scan went through the whole root), and the next one
asks for the files written over since, by their numbers
(`bd_journal_rewritten`, `FSCTL_READ_UNPRIVILEGED_USN_JOURNAL`, which needs no
administrator). One whose times are as they were is read as if its change time
had moved; the same checksum is no new version. One that could not be read
gets the mark that has the next scan read it. Reading a full journal of 32 MB
takes some 10 ms; opening each of 100,000 files to ask for its last USN took 1.1 s,
where the whole unchanged scan of them takes 0.6 s.

Where the disk has no journal, or it no longer goes back to the last scan, only
a bit-rot scan sees such a change; it, and a backup that meets it, cannot tell
it from damage and say both. That the journal was of no use is kept for each
root on a disk that can have one, NTFS or ReFS on this PC (the setting
`journal_gap.<root>`, `bd_source_journal`): off, for as long as it is; not going
back far enough, until a bit-rot scan of the whole root, as what was written in
the gap stays unknown to every other scan. The scan says it in one line when it
is new, and the root's details (`roots`) for as long as it holds.

A name on Windows may hold half an emoji (a UTF-16 surrogate alone). It is
kept as the three bytes UTF-8's scheme gives that half, so it goes to the
drives and back like any other name (`bd_wide`, `bd_utf8`); the command line
prints and reads it as `\uD83D`.

## Links and reparse points

The scan never follows links. On Windows only a reparse point that stands
in for another path (a symbolic link or a junction, the "name surrogate"
tags) is a link. A folder a volume is mounted in has a junction's tag, but
its data name a volume and not a folder (`mounted_volume`): it is a folder,
walked, and good as a backup root or a drive, as on Linux. A walk that is in
that volume already does not go in again and hands it over as a link, or a
disk mounted inside itself would never end. With its disk not plugged in,
`bd_stat` cannot look at it, and what the catalog knows in it stays. Every
other reparse point is an ordinary file or folder
with extra plumbing behind it, above all OneDrive and Dropbox placeholders,
which carry the attribute even when fully downloaded. `bd_walk` reads the
tag from `WIN32_FIND_DATA.dwReserved0`; `bd_stat` asks `FindFirstFile` for
it when a path has the attribute. (Until 0.3.0 every reparse point was
skipped, which would have left a synced folder unprotected.)

## Read-back (verify) pass

Every copy row remembers when it was last fully read back (a copy written
again starts as never read back). Between checks, `bd_media_look_copies`
looks at names and sizes alone when a drive is connected and before a
backup to it: one copy from each folder near the top (found by skipping
through the index on `path_on_media`) and some others, 64 at most. One
gone, or one met missing by a check, a restore or a backup since
(`look_due:<drive>`), makes it look for every good copy and mark those gone
`missing` and those of another size `bad`, never when the drive itself
went. One it could not read is marked `unreadable`, never `bad`. A drive in
doubt (`bd_media_suspect`) is looked through too, once what was recorded of the
disk it was on before is kept apart (The other disks of a drive); its copies
count after a check. A check (`bd_media_check`) reads every
copy and compares its size, time and checksum; there is no quick check any
more. A read back (`bd_media_verify`) does the same for the copies not read
back in "verify_days" days (default 30; 0 every copy), so a full check can
be spread over time. A copy found missing, damaged or unreadable stays so
until a re-read matches its hash: a check's, a restore's or a backup's. `bd_media_connect` identifies the drive, records
its free space and health data, and looks at a few of its copies (What a
drive still holds).

## Restoring

`bd_restore` writes files as they are now, or with `deleted_only` the
deleted ones as last seen. Restoring one backup root puts its files straight
into the destination; restoring everything when there is more than one root
gives each root its own folder (`<dest>/<root>/<path>`). Nothing in the
destination is ever overwritten: a file there with the right size and hash
counts as already there, and any other file is left alone and recorded in
`temp.restore_conflicts`, which `bd_list_restore_conflicts` lists until the
next restore; the window keeps the lists of its earlier restores under it
(`keep_conflicts`), each file with the restore that left it, until that one
runs again or the person clears the list. The restore and its plan take the drives in one order
(`BD_SQL_READ_RANK`): the plugged-in ones, then the others, each time those
that count and extra places before those that do not count but read as any
other; last those whose disk is in doubt (marked broken, failing, failed the
drive test), which give only what no other drive has. Copies marked `missing`,
`bad` or `unreadable` come before all that is no good copy of the wanted version
on a drive plugged in: `marked_retry` reads against their checksum, before the
restore starts, those on plugged-in drives of the files that have no such
copy (none are read where one has), and those that are right count again. The
plan and catching up do the same, the plan for at most 15 seconds; how many
it left, for want of time or of the passphrase, is `bd_restore_counts.copies_untried`. A file whose good copies all fail
in the run itself tries its marked ones too. Restored files are written and checked under temp names and
flushed in groups like a backup's copies (`bd_settle_new`, 4,096
files, 64 MB or 5 seconds), so no restored file takes its name before its data is on
the disk; Stop between files flushes and names what was written, and a full
or read-only disk found at the flush stops the restore. `bd_restore_version`
restores one version of one file; it looks for a copy of it before it names
a file in the way, says when no drive holds it, and names the drives not
plugged in that do. With `before_ms` (`--before`) every file comes back as
the last scan or backup that began before then left it, at the name, with
the contents and the date it had then (`bd_state_at`, see History); files
deleted since come too, those found since do not. One whose contents then
no backup copied comes back as the last ones it had before that, counted in
`files_older_version`, else it is one never backed up as it was then: both
the restore and its plan name those and end with 2.
A backup root that cannot be found is offered its old place first, named; when
that is under another user name, the same folder under this one is offered
too. Any other folder gets a folder of the root's name in it, so two roots
never mix. After it, the window scans the root at its old place by itself, or
asks whether to back it up from the new one and scans it there. A root whose
files were replaced goes into a new folder beside the old one.
Files that were forgotten since (`bd_deleted_forget`) are in no restore. The table `forgotten` has
how many there were that a drive had, by folder and by the days on which they were there, so a restore or plan to such a day says how many, when they were
forgotten and where to look for the copies (`bd_forgotten_get`), and ends with 2.
With `changed_only` (`--changed`)
the files a mass change counts come back as they were before it, also
files found deleted while the change waits for the user's word and marked
as seen since, and files whose contents now came from an earlier, smaller
burst: a scan in the week before that rewrote at least 10 of the changed
files, or, while a mass change is found or held, at least 10 other files
and a twentieth of all of them (`bd_list_earlier_burst` lists those). It takes every file
that the question was about, whatever `src/changes.c` makes of it: nothing is left out as the person's own
work. A file that the change hit comes as just before the change; where an earlier burst, which may have been the person's
own work, found it, it comes so too (`files_after_burst`, `temp.restore_late`); one that is still as the burst
left it, or that an earlier scan of the same change found with files that turned (`KEPT_ONCE`), comes as before that (`files_before_burst`, `files_unsure`). All are named, and `files_burst_unsure` ends the command with 2. So does one
that a scan had found in a newer version before the change, which no backup copied (`files_older_version`). A
restore plan orders the drives a restore needs, plugged-in ones first, then
by how many files each covers; while the passphrase is not entered, copies
that need none come first at each of those two steps, and each step counts
the files only an encrypted copy covers (`bd_restore_step.files_sealed`), so
the passphrase is asked for those alone. A file found in the way of a
restore is checked against what a bit-rot scan read
(`bd_conflict_info.damaged`), so the list says when it is the damaged one.
A file with no copy of its own that can be read, whose contents another
file's copy holds, comes back from that one, also when its own copies turn
out damaged in that very run; the plan, `search`, `tree` and
`versions` count it too (`BD_SQL_RESTORABLE`, `temp.same_now`). Which drives
hold the same contents is worked out once for all files alike
(`temp.same_on`), never by going from each file to every other. These TEMP
tables are made for the first restore, plan or view that needs them and go
with the last (`restore_tables_begin`), so a plan made in the window while a
restore runs takes nothing from under it. Picked files and folders are one
plan and one restore for each root (`bd_restore_opts.picks`,
`temp.restore_pick`), and a plan stops when `bd_restore_opts.stop` says so.
Giving back the contents of a file alike is for
the version a restore is to give, never for falling back to an earlier one:
a file caught empty for a moment is not taken for every other empty file. A file that
comes back older because good copies of its newest contents are only on
drives marked lost or broken is counted in `files_older_retired`, not as
damaged. Holes of a sparse file are left out again where the destination
keeps them (`bd_hash_copy_holes`), and the room is weighed without them. A
file with no room there is counted and the ones after it that fit are still
restored; the restore then ends as failed and says how many had none. A
destination that is empty, a file, below a file, or on a drive that is not
there is refused before anything else (`bd_restore_dest_ok`), and its folder
is made at the start, so one that cannot be made is said once, with why.
The folder is held open (`bd_hold_folder`), so when the disk it is on goes away
(its folder is not there, or is another one: `restore_dest_gone`, asked before
each group's flush, before a folder is made, as soon as a file is made and
after a failed write) nothing lands on the disk under its mount point: folders
are made from the one held, never that one itself or above it, and a file made
elsewhere goes at once. The restore stops there, says so
once and waits to be continued, as for a full disk. What half-written files it left is noted
(`restore_left_in`) and they are removed once a restore to that folder is
done. A file's marks (read-only, hidden, system on Windows; the permission
bits elsewhere) are read by every scan into `nodes.attrs` and set on the
restored file once it has its name; a folder the restore made gets them at
the end, those inside others first. The copies on a drive do not get them,
so nothing makes them hard to read or remove by hand. A restore that matches no file says
why (`bd_restore_nothing_get`), in `restore`, `restore-plan` and `--json`. A
database that cannot be saved (its disk full or read-only) does not stop a
restore. A destination is compared with the backup roots as a full path, so a
relative one inside a root is warned about too.

While a mass change waits for the user's word, a restore of what is in the
folders now, its plan and the Restore tab say first how many files are gone in that
change and on the drives, how many it changed in place, and how many such a
restore brings back as they are now, since a backup copied them so: those of an
earlier, smaller burst above all. They point to `--changed` and `--before-change`; in the window
the first choice is all of what was asked for, with `before_change` (`ask_restore_hit`)
(`bd_restore_hit_get`). Files that came in it (`*.locked`) are counted
apart (`files_came_since`), not as files without a copy.

A mass change that was accepted stays in `alarms` with the jobs that found it
(`first_job` to `accepted_job`), and accepting one that nothing had looked for
yet records it first, and `answered_ms` when that was. An answered change of whose files less than a third look encrypted
since (`parts_find`, `YOURS_SHARE`) is *theirs* (`change_ev.yours`, `bd_mass_past.yours`,
`BD_SQL_YOURS`): `bd_change_since` never picks it, `src/behind.c` takes its files like any other, the window's
first choice leaves it, and only its own date undoes it. The few in it that do look encrypted are a change of their own beside it
(`few_find`), named, and at most those are undone without its date. Also within a week of a change that encrypted it stays one of its own
(`answered_apart`), and its scans are no earlier burst of another change (`BD_SQL_YOURS_JOB`). `bd_list_mass_past` lists them for as long as the drives
hold 10 or more files as they were before it that are otherwise now (3 where it encrypted): those
within a week of one another as one, each with the date for a restore
(`before_ms`), which is from before the first file of it. For a restore to any date within a week of an alarm,
`bd_restore_went_get` counts the files that went in the week
before that date and are not back by then, and gives the date from before the first went; files
moved, or whose contents another file has, never (`WENT_CTE`, over `past`).

**When a change is over** without the user's word is told at the end of each scan, before it looks for a new one
(`bd_change_clear` in `src/changes.c`). For each alarm that waits, `left_find` puts into `temp.change_left` the files that are still as the change left them, by
`temp.change_ver`, `temp.change_went` and what they look like now. *Sure* ones keep the alarm, be it a single one: files that turned, that were found by the scan that raised it or were
hit before and look encrypted, or that others are in the place of; of a change that encrypted nothing, files that cannot be read from end to end. The *rest* is what
nothing can be told of: files that went by that scan with nothing in their place, those of a type of which a part could be encrypted unseen, and
readable ones where nothing was encrypted. Fewer than `FEW_MIN` of them, or in a change that encrypted nothing one in ten of its files, do not keep it (`is_over`); the log names
each. What the very scan is the first to find is not of the old change unless it looks encrypted: right after, it is weighed by itself like after any other scan.
Encrypted files left beside their originals do not keep it either, as no backup stops for new files; the row stays, so a restore still tells them.
The row of a change that encrypted gets `accepted_job` with no `answered_ms` and `deletions` 0, so it is nobody's and settles no deletion; the row of another goes, as its scans tell nothing of its files.
An alarm raised later begins where the files changed last (`mass_first_job` goes by `past`), not at the one before.
Such an old change is spoken of (`past_of`) only for files that turned, or three that cannot be read from end to end.

Files that came with a change that encrypted, by a hand that is not the person's, look encrypted and never held anything else are junk when they
are gone from their folder: the scan sets `nodes.deleted_ack` to 2. So they count toward no mass change (`GONE_COUNTS`, `DELETED_IN_HELD_CHANGE`), ask nothing,
and no restore but one of the deleted files has them.

**Which files a change hit** is told in one place, `src/changes.c`, for restores, catch-up, `changed`,
the lists and the window. `bd_change_jobs` goes through the versions once per state of the database
and fills TEMP tables: `change_ver` (versions that came with a change, and how), `change_went`
(files that went with one), `change_ev` (the changes: 0 is the one that waits).

- A change *encrypted* when 3 or more files that its own scans found turned (below), or 10 were noise
  before and after and those are most. Then it is told file by file. It begins with the first file
  that turned, and takes in the files that turned before and after it as far as one hand went on (`goes_on`):
  within a week of one another; or within 35 days, unless the first was over: somebody had said that it was right, or a
  scan on a later day had found nothing more of it (`around_give`; `events_join` for two changes, `few_find` below).
  Where new names share an ending of their own (`event.mark`), all that has it is of one hand, however long between (`marks_claim`).
- Whose hand: files that got an ending which a person's program gives (`bd_ending_usual`: gpg, 7z, age; `bd_ending_person`: also aes, p7m, pcv,
  and enc where the contents begin as OpenSSL's do, these only behind the whole name) are never in one
  event with files encrypted in place or under an ending of its own, not even where one scan found both
  (`event.mine`, `its_event`); nor where that ending took the place of the old one (`own_in_alarms`). So what the person encrypted stays when an attack after it, or before it, is undone.
- **Undoing a change skips what came with it, and nothing else.** `temp.change_pick` has what is undone, and every question goes
  by it (`BD_SQL_HIT`, `BD_SQL_BEFORE_CHANGE`): what an older event left is what the file held just before, and comes
  back, whatever it looks like. With a date (`before_ms`) all since then is undone, an older own encryption too if
  the date is from before it; but not what the person encrypted after an attack, when the date is that of the attack.
  A version noise before and after that a scan of a later event found is of that one (`again_settle`), and `CHANGE_UNSURE`.
- What a file was before is the version that it held last before that, by `past`: a restore may have put an older one
  there since. Names, too, are those it had then.
- `<name>.<more>` in the place of `<name>` is that file (`PAIR_NAME`), also when the folder was moved in the
  same scan, or the contents of `<name>` are there under another name too (a twin), or that `<name>.<more>` had been there
  before and was gone (`hit_row.back`); and it turned whatever it holds, unless a program or a person gives that ending
  (`bd_ending_person`) and it holds something. That a file has an ending that others got (`pairs_by_mark`) is asked last, after
  the next point: by itself it says of no file that went that it came back so.
- **Files under quite other names** (`names_find`, `PAIR_SCAN`). Which came for which cannot be told, and need not be: all that went from there
  comes back, and none of the new ones. That the person deleted some and got others is as likely, though, so the scan as a whole has to
  bear it out. Evidence is a new file that looks encrypted, in a folder that others went from (or that came as theirs went), and either
  has an ending that is always text or a known type (`bd_ending_typed`), or a mark, an ending or a kind of name without one, that three or more
  such files have, or that stands behind the name of one that went (`name_marks`); not an ending that files
  in that folder had before, nor a kind of name without one that files anywhere had (`marks_home`: caches, a program's own), nor what programs and people make (`bd_ending_usual`,
  `bd_ending_own`, a vault by its folder: `in_vaults`). A scan *stands* when for at least half of its evidence as many files went from the
  same folders, a quarter of them text or of a known type, and, in one folder alone, half of them fit in name or size (`fits`).
  A mark found once in a scan that stands counts everywhere. In a scan that raised an alarm, looking encrypted is enough.
  What else came there and cannot be told is of the attack too where its name is made like that of one that is evident by its type (as long
  before the ending, hex digits or not) and none that went has such a name (`shapes_find`); else it is named (`hit_row.maybe`, `maybes_find`). Where three or more have it, so is
  what came with such a name in other scans within 35 days (`hands_find`).
- In place, a file with a `bd_ending_typed` ending that became something that is no type at all (`TURN_OTHER`) turned.
- **What was found with a change belongs to it, whatever it looks like.** The scan or backup that raised the alarm, and each
  other of that alarm in which files turned (`job_hit`), is of the change as a whole (`whole_event`): a file in it that did not turn
  is `CHANGE_UNSURE`. So it is in any other scan in which files turned, if that found 10 changed files or more and a quarter of
  those that were there (`job_sum.large`). In a smaller one, that nobody was asked about, it is `CHANGE_KEPT`. The person's own
  work (`BD_CHANGE_OWN`) is said only of what another scan found, in which nothing turned, and which is whole by its contents.
- `CHANGE_HIT`: it turned. `CHANGE_UNSURE`: found with those that did (above), or noise before too, or not looked at, or of a type of which some
  could be encrypted unseen (`TURN_UNTOLD`), in a scan in which others turned: taken with the change, and
  named. `BD_CHANGE_TAKEN` lists them; `bd_restore_opts.not_sure` (`--not-sure`, **Restore their newer versions...**) brings the
  versions they had before they were taken back, those alone, where a drive has them. `CHANGE_KEPT`: a new file that is noise in the place of none, or one untold by a change that leaves
  nothing of the files it encrypts (`event.by_all` and not `by_parts`): stays as it is, and is named;
  and an untold one that a scan found in which nothing turned, between the first and the last such scan or within a week of
  them. A restore with `UNSURE` or `KEPT` ones ends with 2.
- Who deleted a file nothing here can tell. So each that was there when a change began or while it went on, that a drive holds, that went since and that the
  change did not take by the evidence above is `BD_CHANGE_GONE` (`GONE_SINCE`): not undone, never called the person's work or
  deletion, and named with the way to have it (`--deleted`).
- A copy that was made as the change began, while the original got encrypted, looks to the scan like the original under a new name.
  `still_find` sees that something came in its place all the same (`temp.change_still`): evidence like any other, and the restore names the original with
  the name that its contents have now (`temp.restore_renamed`).
  `bd_gone_with_change` counts those and the originals of a change, for the lists of what was deleted.
- A change that encrypted nothing is all that its scans found (`CHANGE_ALL`), and what `past_earlier` finds
  in the week before: scans that rewrote fewer files at once, picked as `bd_list_earlier_burst` picks them, or that
  found files gone and as many new ones in the same folder. Whether those are of the change nobody can tell:
  they are `UNSURE`, except while the change still waits, where all of it comes back without a word for each. Files
  that turned among those are taken by the change that encrypted.
- Files that turned and are of no alarm: 3 or more of one hand, as far as it went on, are a change that nobody was asked about
  (`few_find`); there can be several. It is found anew from the scans each time and written nowhere, so this PC and one that recovered the
  database say the same. With `BURST_MIN_FILES` in a week it is listed with the alarms (`bd_mass_past.unasked`), else, or with a program's
  ending, it is *a few* (`change_ev.few`, `bd_few_turned`), of which a restore alone speaks. A file that was noise before too counts with them if it got the ending
  that 3 or more that turned got (`hit_row.marked`), or if one scan found a tenth of all files so for the first time (`job_sum.tenth`). Three, as one or two are
  most often the person's: ordinary work (photos edited, tagged or converted, office files saved, archives, builds,
  checkouts, vaults) turned none in the measurement, but encrypting by hand and packing into a format without a mark do.

`changed_only` with `before_ms` brings back only what the change hit; `before_change` everything, with
that as it was before (`restore_back_fill`, `temp.restore_back`). `bd_change_since` says which change is
meant when none is named: one that waits, then the newest that encrypted, then the newest that did not; never one with the
endings of a person's programs, which is undone only by its own date. What a change left that is not undone is said with the result, each file by
name (`bd_change_undoes`; `BD_CHANGE_CAME`: those that were new with it), also the one that still waits for an answer where a later date was asked for (`bd_mass_past_waits`),
and the command line ends with 2 unless somebody had said that it was right.

**The net below every restore** (`restore_net`, `restore_outcomes`) does not trust any of this. Each file that the restore
goes through has to end as one of the counts of `bd_restore_stats` or on its way there, checked after each file and after each
group is flushed. And each file that the database has as there in the state asked for, by a condition of its own beside
`RESTORE_WHERE`, has to have been gone through, or is named as left out. There are two reasons for that. It
was new with the change that is undone, which its versions have to bear out (`restore_back.came`:
none is older). Or it was there when one that is undone began, or came while that went on, a drive holds it, and it is gone since
(`temp.restore_gone`, by `past` and the copies alone, before anything is restored): `files_gone_since`, exit 2, no green tick, whatever
the change was told to have done. A file given in an older version than it held when the change began counts as such by `past` alone. Anything
else is `files_unaccounted`: named, said to be BRODALF's fault, exit 2. A restore of the changed files alone counts the
others that are there and on a drive (`files_others`): it says so, and gets no green tick.
Tests make the mistakes on purpose (`bd_test_restore_forgets`, `bd_test_restore_picks_not`).
The window names them in the question and the log. The window asks with that list
before it restores everything, a root or a folder; `changed`, `restore`,
`restore-plan` and `backup --accept-changes` print the command. Such a
restore is kept to continue like any other, as its date says which files it
is of (`restore_pending`).

**What is said goes by the copies and by the outcome.** What drives hold as before a change is counted over the versions that can
be restored (`HELD_AS_BEFORE`; a drive marked lost has none): `bd_mass_past.files_held`, older only, on lost drives only, never backed
up. A way back is offered only where there is something to bring back (`files_back`). In a restore, "as it was before"
is said of a file, and counted, once it is in its place (`restore_say_before`); one that waits for a drive, or of which no
drive has it so, is counted as that.

### What contents look like

`src/looks.c` tells what a file looks like as its bytes go by for its
checksum (`bd_follow_feed`), and `versions.looks` keeps it. No file is read for it alone. The
first 4096 bytes say text, a known type (by its mark), something else with a structure, or
noise, as encrypted contents are; compressed ones of an unknown type look so too. A mark of only two
bytes before noise proves no type (`BD_LOOKS_WEAK`). Then, bounded in memory and work:

- The type is followed by its own structure: the segments and the entropy-coded data of a JPEG, the chunks of a PNG with
  their CRC, ZIP entries, boxes (MP4, MOV, HEIC), RIFF, frames (MP3, AAC, OGG, FLAC), EBML, the pages of an SQLite file, the
  sectors of an OLE file, TIFF directories, the objects and the end of a PDF. Where the next part has to be and noise is, the file is
  `BD_LOOKS_PART`, or `BD_LOOKS_MARK` where nothing but the mark was right.
- Blocks of 4 KB are tested for noise: all of the first 64 KB, one in 64 KB of the first MB, one in each MB after it.
  Noise in text is `BD_LOOKS_PART`; in what is not packed (WAV, BMP) too; in a file of no known type it is
  `BD_LOOKS_MIXED`. In a packed type it says nothing.
- Pieces too small for that are found in cells of 16 bytes: text in a quarter of them, and in the others the bytes that no
  text has, each as often as any other (`is_pieced`); a program's binary data has some of them again and again. That is `BD_LOOKS_PART` too.
- `BD_LOOKS_ODD`: of a known type whose structure is broken somewhere, with no noise to be shown there. By itself that is a
  damaged file. It counts as turned only where the version before was right and as long, or up to 1 KB shorter.
- `BD_LOOKS_WHOLE`: followed to the end, with no stretch over 512 bytes or a quarter of the file of which nothing is known, or no 512
  bytes of noise in any block tested. Else a known type stays `BD_LOOKS_KNOWN`: something in it could be encrypted.

`bd_looks_turned` compares two versions. One *turned* when it was text or of a known type and is neither, or
had a structure and is noise, or began right and is now `PART`, `MARK` or `ODD` and no shorter: cut short, a file
ends in the middle of its data, and that is no encryption. An editor, a tagger,
a converter or a checkout turns none. Where both were noise it cannot be told; then
it takes a tenth of all files as well. Versions recorded before with only the first look are judged by that.

### Changes at once that nobody was asked about

`alarms.how` says where a row comes from: this database asked
(`BD_ALARM_HERE`), or it was in the copy that was recovered or taken in
(`BD_ALARM_BROUGHT`). What no alarm covers has no row: `few_find` (above) finds it from the versions, until
`bd_mass_past_mine` writes the person's answer as one.
`alarms.deletions` is 0 where accepting it settles no deletion of this database.

- A take-in brings the other side's alarms (`alarms_take`), with their jobs and roots
  as they are numbered here; one that both have is one row.
- A backup reads files again that changed since the scan. Those count with what the scan had found against the
  same limits, per root and over all, with what they look like (`mass_watch` in `src/backup.c`). When they
  trip, the alarm is raised with the backup's own job, `BD_SQL_HELD` holds the versions it took, the rest of the changed files are not copied
  (`files_held_back`), the job ends as `partial`, and drives still to come are not begun. Fewer count on: the
  next scan adds them to its own (`bd_mass_change_hold_scan`). Nothing is taken off a drive.
- A backup refused for a mass change writes nothing to the drive, not even that it
  was refused. The program that encrypts may still run, the advice is to unplug at
  once, and the drive's newest database copy is to be from before. What it would
  say is found from the versions.

`src/behind.c` holds what waits to be brought up to date against `temp.change_ver` and
`temp.change_went`. `bd_catch_up` leaves the files whose last version or deletion is of a change as they are
here (`temp.behind_leave`) and brings the rest. `bd_catch_up_ex` takes the person's word: with
`BD_CHANGE_UNDO` each such file gets, as of an `edit` job, the last version it had that
did not come with the change, one that a drive has if there is one (`change_undo`), and
is then brought like any other that is older here or missing; one that has none counts as deleted and
seen, and the log names them. Where several wait, one is undone at a time: one that encrypted first, and of those the
newest (`ASKED_FIRST`). With `BD_CHANGE_TAKE` they are brought as they are, and the change
is accepted (`bd_mass_past_mine`). The history keeps both states. A
`restore --before` into the folder of a root of which nothing is known yet does the
same first (`bd_behind_before`), or the next scan would call the good files older than their last backup.

`tests/r9_x3_changes.py` has a story for each of these, and ordinary work that is to raise nothing;
`tests/r10_y1_byfile.py` has the change told file by file; `tests/r9_x3_stories.py` goes through random lives of a PC with and without
an attack, and with `--files` follows every file through one that hits a few at a time while the person works on;
`tests/r12_a1_own.py` and `tests/r12_a1_stories.py` have what a person encrypted, and vaults, weeks or days
before, after and between, and the net;
`tests/r12_b1_whole.py` has tools that rewrite a folder by mistake, and changes that were answered; `tests/r12_b1_against.py` goes through random
lives with every way to restore, and checks that no file is missing or wrong without being named; with `--old` it compares with
another version of the program. `tests/r13_c2_names.py` has files encrypted under other names and in small pieces, too few for a warning,
and the ordinary work that looks like it and is to raise nothing; `tests/r13_c2_stories.py` goes through random lives with both.
`tests/r14_d2_whole.py` and `tests/r14_d2_stories.py` hold what a restore brings, and every number and name that it and `changed` say, against
what is true: an ending used in two ways, an attack that comes back, twins, folders renamed, files that no drive has, drives away or lost, and
a big job of the person's with a few files in it that they encrypted.

## History

`src/history.c` keeps how every file was after every scan. The clock is the
number of a job (`jobs.id`), which only goes up, whatever the PC's clock
says.

- `nodes.since` is the job since which a file or folder is as its row says.
  For each time it was otherwise `past` has a row: from which job until
  which, whether it was there, read or left out, its version, dates and,
  where the place changed, its root and path.
- TEMP triggers on `nodes` write `past`, so no code that changes a file can
  forget to. `bd_job()` in SQL gives the job; a change outside a job is
  refused. What is done by the user's word and is no scan or backup gets a
  job of its own, kind `edit` (`bd_edit_begin`). Two changes in one job leave
  no row for what was in between.
- `versions.first_job` is the job that found a version, `copies.job` the one
  that wrote a copy, `versions.taken_job` the first that did, kept when the
  copies are forgotten. `root_scans` says which roots a scan went through,
  and whether to the end.
- `bd_state_at` puts how everything was after a job into `temp.then_state`.
- A date becomes a job in one place, `bd_then_get`: the last job that began
  before it. Since the clock may have been wrong for a while, the longest
  run of jobs whose times go upward is taken to have the right time, and
  one later than now never has. When a job beside the one chosen has a wrong
  time and changed something, the answer is `unsure`, and the restore says
  so and ends with 2.
- A time is only shown. "Old" and "due" ask `bd_is_old`, for which a time in
  the future is not known, so old: the scan is old, the check is due.
- Jobs are dropped once there are 2,000 later ones, but none that changed a
  file. The empty folders of the past are not kept once files that were in
  them moved away, nor the marks (read-only, hidden) a file had.

`bd_history_audit` (part of `bd_audit`) checks that the past of each file has
no gap, and that no file that is there is marked left out or seen as deleted, now or
in its past. `tests/r2_h1_history.c` makes random edits, moves, stopped scans and
wrong clocks, notes what each scan saw and restores to each of them.

## Files in use

BRODALF's own files (the catalog, its marker and lock, what it writes on a
drive) are waited for when another program holds them: on Windows a virus
scanner, an indexer or a sync client opens a new file for a moment, and a
rename, delete, flush or open of it then fails. `platform_win32.c` tries
again for up to 6 seconds, only while the reason is a file held open or
deleted and not gone yet; a read-only file or a denied folder is refused at
once, and for a minute after a wait ran out the next ones are short
(0.3 s), but for the files a save writes. `bd_rename_replace` first renames
with POSIX semantics (`FileRenameInfoEx`, NTFS), which replaces a file that
others are reading. `bd_fopen_own` is `bd_fopen(path, "rb")` with that
wait; the scan's own opens do not wait.

Opening a file for reading shares read, write and delete. A sharing or lock
violation is reported through `bd_open_was_in_use()`, also when the file opens and
only a part of it is locked (`bd_note_read_error`), the scan or backup
records the path in the temp table `in_use` and leaves the catalog as it
was; `bd_list_in_use` lists them and the GUI says to close the program that
holds them and scan again. That table goes with the session, so what a scan
could not read is kept in the database as well, until a scan reads it:
`nodes.unread` (why, `bd_unread_why`: in use, no permission, or a scan was
stopped before it), `unread_size` and `unread_ms` (the size it has now, when
it was found), and `nodes.cloud` (1 online-only, 2 changed since it was
read). On a folder's row `unread` says that it could not be listed; one that
the database does not know yet is noted on the nearest folder above it that
it does, a root that has no row in `sources.unlisted_ms`. A file with one of
these has no copy that counts, whatever its older versions have, in every
view ([One answer](#one-answer-to-is-this-file-safe)); `bd_files_unread`,
`bd_folders_unread` and `bd_unseen_get` say what is there. The tree and the
search never show such a folder as available. (0.5.0 read such files from a VSS shadow copy
through an elevated helper; 0.6.0 took that out, and 0.9.0 brings it back
as an offer, below.)

Since 0.9.0 the app then offers a shadow copy (`src/shadow.c`), never
starting one by itself. On yes it writes the list of files in use to a
new folder under `%TEMP%`, hashes it with BLAKE3 and starts itself
elevated (`ShellExecuteEx` with `runas`) as `brodalf.exe --shadow-copy
<out> <list> <hash>`. The helper runs before COM is initialised, checks
the list against the hash on its command line, accepts only plain
`X:\...` paths inside the backup roots the list names (no `.`/`..`, no
streams, no links or junctions leading elsewhere), makes a shadow copy of
just the volumes involved that can have one (NTFS and ReFS; one that is
refused is left out and named, and when the set fails, each volume is tried
on its own), copies the files into a folder of its own that
only administrators can write, writes a result file and lets VSS delete
the snapshot. The app then reads those files again, and only those, each
from its copy (`bd_substitute_add`, `bd_scan_opts.in_use`: each file's
folder is listed, not walked, so nothing else is looked at, nothing is
marked deleted and the roots keep when they were last scanned), backs up
again where the backup was going, and deletes the copies. The CLI's `scan
--shadow-copy` and `backup --shadow-copy` do the same in-process when run
as administrator; with several drives, one shadow copy serves them all.

OneDrive "online-only" files (`FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS` or
`RECALL_ON_OPEN`) are not read, so they are not downloaded: the scan counts
them in `files_online_only` and leaves the file's catalog entry as it was,
and a file first seen online-only gets its first version once it is on the
PC. A backup does not copy them either.

## Progress

Long jobs report through `bd_catalog_set_progress`: phase (scan, backup,
verify, check, restore), files done and expected, bytes done and expected,
and the current path, about ten times a second; the hash loop adds bytes
as it reads. The GUI shows a job bar with a percentage (each file counted as
its bytes and 1 MiB more, `bd_eta_percent`; files alone when the bytes are
not known, else a marquee), the counts, a data rate over the last few
seconds, the time left, and a second bar for the file being copied or read.
The time left (`bd_eta`, also on the command line's progress line) is what a
file and a megabyte have cost this job, fitted by least squares to its
progress, times the files and the bytes left; until the job has shown both,
usual costs stand in, and nothing is said in its first five seconds. Bytes
alone gave hours for thousands of small files before a few big ones. The
data rate is left out among many small files, where it says nothing.

## Stopping a job

`bd_catalog_cancel` sets a flag on the catalog that any thread may set; each
job clears it when it starts and returns `BD_ERR_CANCELLED` when it saw it.
Scan, backup, check, read-back and restore look at it between files, and a
copy or hash looks at it between 1 MiB blocks (the scan's hashing threads
too). Stopping keeps everything already done: a scan drops only what it
found in the backup root it was in, which reads as it did before; a backup
still syncs, renames and records the copies already written, and a copy cut
off halfway is removed, never renamed into place; a check keeps the results
so far and leaves the copy it was reading as it was; a restore removes the
file it was writing. The job is recorded as `stopped`. The GUI's Stop button
and Close (which asks first) set the flag and drop the queued jobs, and the
GUI asks again from the progress callback, so a request made between two
steps of a job is not lost when the next step clears the flag.

## Speed

- BLAKE3 is built with its SSE2, SSE4.1, AVX2 and AVX-512 code on x86-64
  (BLAKE3 1.8.9's assembly, or its C intrinsics files where there is no
  assembler) and picks the best the CPU has at run time; other targets use the
  portable code. `tests/test_blake3.c` checks the official test vectors and
  every path against the portable one.
- `src/hashfast.c` hashes blocks of 1 MiB
  and more on the threads of a pool that many callers may share (used for
  files of 64 MB and more, not in low-priority mode). BLAKE3 is a
  tree and calls a hook where its two halves could be done side by side
  (`src/hashjoin.c`, where BLAKE3 would have Intel's TBB); the result is the
  same hash. Below 1 MiB waking a thread costs what it gains.
  `bd_hashfast_many` hashes small files together: the first KiB of each at
  once, then the second, so files of 1 to 12 KiB fill the wide SIMD paths they
  are too small for alone.
- `src/walk.c`, which scans use, reads a tree on several
  threads and tells it folder by folder, always in one order (a folder, then
  each folder in it, by name), with what `bd_walk` tells and each file's ID,
  names and room on the disk too. Every folder not told yet is in one list in
  that order; threads take the first that nobody has read, so what is read
  ahead is what is told next, and stop at 32 MiB read ahead. Asking each file
  of a big folder for its own size and times is shared out among them. An SSD
  gets 4 to 8 threads, a hard disk 2, a network folder 8.
- Small files (up to 1 MiB) are backed up and restored in three steps at
  once. Threads (`bd_crew`, `src/crew.c`) read and hash the next files, eight
  to a hand-over, as far ahead as 24 MB; the job's own thread decides file by file,
  in order, what becomes of each (already there, a name taken, no room), the
  only one that touches the catalog; other threads, eight for each drive on
  Windows, where NTFS makes files side by side, and two elsewhere (four
  when it is encrypted), write the copies under their temp names, up to
  64 files or 24 MB behind. A file that turns out not to be plain (it
  changed while it was read, a file is at the name, a write fails) goes down
  the one-at-a-time path, which says what is wrong.
  `BRODALF_TEST_ONE_BY_ONE` turns the threads off, and `tests/r2_rS_copy.c` has the
  same backup, check and restore run both ways and compares the database, the
  drive, the counts and the messages.
- A copy is written in a few calls: made new, written, given its time and
  attributes and measured through one handle (`bd_write_new`), which on Windows stays open for
  the flush and the rename. What a folder on the drive holds is listed once
  (`store_local.c`), so a name nothing is at is not asked for again; that
  list is only a hint, and the rename that never replaces decides.
- When everything surely fits, files up to 1 MiB are copied folder by folder,
  as they lie on the disk, and only bigger ones by size.
- A big file is read by one thread, hashed on the caller's and written by
  one thread for each copy (`stream_rest`), through four buffers of 4 MB. On
  Linux each block's writing begins at once and what is written leaves the
  cache, so the flush at the end has little left to do; an error there counts
  as a failed write.
- Memory: a backup holds at most 24 MB read ahead and 24 MB waiting to be
  written, a restore 12 and 24, a check 1 MB for each file it is reading (16 at
  most), a big file 16 MB.
- A scan holds each folder against the catalog in memory. The rows of the
  root are read once (`bd_known_load`, `src/known.c`: about 80 bytes and the
  name for each file, on a thread of its own while the first folders are
  read) and put in order folder by folder, by name, which is the order the
  walk (`bd_walk_folders`) tells a folder in, so the two are gone through
  side by side (`scan_folder`). A file found where it was and as it was
  costs no statement, and is only marked in memory: its row is left as it
  is, and `last_seen_ms` keeps the scan that last found it changed (it is
  written for those files only when a scan is stopped, for the next one to
  carry on from). It is a mark that only goes up (`sources.scan_mark`), not
  a time to show: when a deleted file was last there follows from its past
  and `root_scans` (`BD_SQL_LAST_SEEN`). What is not marked at the end is what is gone
  (`find_gone`). So a scan of an unchanged root writes almost nothing. When
  only the files in use are read again (`bd_scan_opts.in_use`), the catalog
  is asked for each instead. Everything is applied by the scanning thread in
  the walk's order; the threads that read ahead only decide whether a folder
  is to be entered (`enter_folder`), from what does not change meanwhile.
- A scan hashes new and changed files on a few worker threads (one fewer
  than the processors, at most four, at least one; on an SSD up to 16, one
  more each time the scan has to wait while files are left to read), started
  with the first file that needs hashing. Files go to them, and are taken,
  up to 32 at a time through a ring of 1,024; a worker reads its small ones
  (to 64 KB) whole and hashes them together. Results come back in walk order
  and only the scanning thread writes the catalog, so it ends up exactly as a
  one-at-a-time scan leaves it. Workers pass their byte counts to the
  scanning thread (`bd_io_redirect`), which alone calls the progress
  callback.
- A file new to the catalog gets its row and its first version once it is
  read, with 2,047 others: one `INSERT ... SELECT` for each table goes
  through them as the rows of a table that is not in the database
  (`bd_fresh`, `fresh_flush` in `src/scan.c`). Its kind is known without
  reading the row again (`bd_kind_fresh`). What is still gathered is written
  before anything else of the scan asks for it: at a checkpoint, and when
  the walk ends or is stopped. A new file that could not be read gets its row
  at once, with why.
- A long scan keeps what it has read every five minutes, as a stopped scan
  does (`scan_checkpoint`): it commits, leaves the setting that tells the
  next scan to carry on, and saves the catalog. Nothing is marked deleted
  and the root is not counted as scanned until its walk ends, so after a
  crash the next scan reads only what was not read yet and marks deleted
  only what its own full walk did not find. A file such a scan found new
  that was backed up or changed before the next scan is never taken for
  another file moved (its version and copies stay). Moves across roots
  are matched within one run only: after a crash, a file moved from one
  root to another is copied again and the old one stays deleted with its
  copies.
- The database's log is gathered into large writes by the layer the file is
  reached through (`src/pagefile.c`): one write and one flush a commit. On
  Windows each write is a system call that costs about as much as the data
  it carries. A job commits in batches, and within a batch the flush waits
  for the batch's end (`bd_pf_lazy`); a frame of the log says how many
  before it a flush made sure of, so that one of those broken is damage and
  any other is what a cut leaves. Whatever waits, the log is flushed before a
  page is written in its place in the file. The connection keeps up to 64 MB of
  pages in memory (`cache_size=-65536`).
- A file to hash or copy is first read into a buffer of 64 KB, and gets
  one of 1 MB only when it fills that. A buffer of 1 MB comes from the
  system each time (on Windows a fresh mapping, given back on free),
  which cost more than reading a small file: on CI a check of 20,000
  small files on Windows took 7 to 9 s with it and 2.3 s without.
- A read-back with nothing due is no check: it is not recorded as one, and
  copies known to be damaged or missing still count as problems (exit 2).
- A check reads copies back several at once (`check_read`) and takes what was
  found in the catalog's order, one by one, as if each had just been read;
  only the calling thread touches the catalog. How many at once depends on the
  drive: a hard disk begins with 1 and gets 4 at most, FAT and exFAT (USB
  sticks) 2 and 8, any other 4 and 16; the number doubles while that reads at
  least 15% faster, and goes back when it does not. At most eight files for
  each (32 at least) are under way or wait their turn, and never more than
  one more than were done, so a drive unplugged in the first few files is noticed
  after a few; whether the drive is still there is asked once for all under way.
  Copies up to 64 KB go to a thread in runs of up to eight and are hashed
  together (`bd_hashfast_many`), since waking a thread takes longer than such
  a file; when they take 20 microseconds each or less, being in the system's
  memory, the calling thread reads them itself.
  A file over 1 MiB is read on its own but on an SSD. On Windows a small copy
  is read in one unbuffered read, so it comes from the drive and not from
  the PC's memory.
- No view goes through the files to count them: they are counted by kind as
  they change ([below](#one-answer-to-is-this-file-safe)). What was worked
  out is kept while nothing changes: `bd_memo_key` is SQLite's count of
  changed rows less BRODALF's own notes in TEMP tables (`bd_own_begin`), and
  a transaction taken back counts as a change. `bd_list_source_rows` looks a
  root up without counting its files.
- What a backup would copy and what fits is asked for every drive after each
  job. The files some drive has yet to get are read once, in the order a
  backup takes them, with a bit for each drive that lacks them
  (`src/queue.c`), and each drive's figures are added up from that list in
  memory; it is kept until something changes. Twelve drives take little more
  than two (`tests/r2_g3_figures.c`).
- `tests/golden` keeps what every listing command says, as text and as
  JSON, on 24 made databases; `tests/bench_cmds.py` times every command on
  one of many files.
- Tried and left out, as they gained nothing on the Windows runner:
  settling each group, or parts of it, on a thread of its own while the
  next files are written (the flush of the volume and the new files wait for
  each other: 9.0 s in place of 6.8);
  writing copies unbuffered or written through (85 to 100 files/s against
  about 1,000 with one flush for the group); giving a new file its size or
  its room before it is written (a fifth more writes to the disk); groups of
  more than 4,096 files; renaming on several threads.
- `tests/bench_copy.c` times a backup, a check and a restore of files of any
  size, a plain copy loop beside them, and the ways to settle a group.
- Measured by `tests/bench_many.c` on CI (20,000 small files; on Windows
  with Defender on, as a runner has it), before the speed work
  (672e568) and after (fab6ea5): see the README's
  [Speed](../README.md#speed).

## One answer to "is this file safe"

Every view, every headline number and every exit code that says whether
files are safe asks `src/facts.c`.

- Each file has a kind, `nodes.kind`. The table `kinds` has a row for each
  combination there is: the root, `situation` (deleted, left out, seen,
  unread, in the cloud, never read, behind, held, copied once: `BD_KIND_*`), `held` (the copies
  of the version it has now: `1gr,2gs` is a good copy on drive 1 that was
  read back and a good, encrypted one on drive 2; `b` damaged, `m` missing)
  and `older` (the same of each other version that has copies, the one
  current last first), with how many files and bytes are so. 200,000 files
  are a few dozen kinds.
- TEMP triggers on `nodes`, `versions` and `copies` note each file whose kind
  may change. `bd_commit` works those out again, and then commits. A change
  to these tables is made between `bd_txn_begin` and `bd_txn_end`, with
  `bd_step_change` for one statement, or through `bd_exec`. A commit by any other way with files
  still noted is refused (SQLite's commit hook), so a number cannot be left
  behind.
- What depends on the drives as they are now (plugged in, lost, wiped, on
  the same disk) is not kept: `bd_facts_get` works it out for each kind
  (`bd_pass_settle` in `src/pass.c`), once, until something changes.
  `bd_held_get` gives what follows for a kind; `bd_held_file` for one file,
  which differs only when another file's copy has what it holds now. In SQL,
  `bd_fact(kind, what)` and `json_each(list of kinds)` do the same.
- `src/survey.c` adds the kinds up into the figures the views show: files at
  risk, full copies, what each drive holds, the mass change check.
  `bd_safety_get` is the verdict: `problem` when a file is short of copies or
  something in the folders is not known, `to_do` unless all of that only
  waits for its root's disk.
- `bd_audit` counts again file by file from the rows (`bd_pass_files`, a way
  of its own) and compares. With `BRODALF_AUDIT=1` in the environment, as in
  every test, each database is audited as it is closed, and the program
  stops at the first difference.

## Ghost tree states

`bd_state_of` (a file) and `bd_state_of_folder` in `src/facts.c` give the
state from the kind; the tree, search, their JSON and the window all show
that one, and the window's words for each are one table (`says_of`). Only
the first two say "backed up", and both mean that a drive that counts holds
the contents the file has now.

| State | Meaning |
| --- | --- |
| Available | A good copy of the current version, on a drive that counts, and one is plugged in |
| Offline | The same, but none of those drives is plugged in; one to plug in is named |
| Older version available | The file changed since its last backup; an older version is on a plugged-in drive |
| Changed | The same, with the drives of the older versions not plugged in |
| Not counted | The current version is only on drives that do not count: marked lost or broken, failing, failed the drive test, or the disk the file is on |
| Extra place only | The current version is only in an extra place |
| Same | No copy of its own; another file's copy holds the same contents, and a restore takes it from there |
| No copy | Never backed up |
| Missing or damaged | The drive is plugged in but the copy is gone, fails its check or could not be read |
| Deleted | Gone from the source folder; its copies are still tracked |
| Partly available | Folders only |

A folder is available when every file in it is, partly available when some
are, else what most can be had from: an older version on a plugged-in drive,
then a drive to plug in; how many files in it are not backed up is said
beside it.

A version number is shown only when a file has more than one version.

## Drives

Each drive gets `BRODALF/<catalog id>/BRODALF.media`, holding a random drive
ID. Drives are recognised by that ID, not by drive letter.

The ID file is written once, when the drive is set up (or set up again):
as a new file, written and flushed under a temp name, then given its name
without replacing anything. Renaming a drive changes only the catalog
(replacing the file on FAT and exFAT is a delete and a rename, and a power
cut between would leave the drive with none); the name in the file is read
only when the catalog has lost the drive. One that is there but does not
read (torn or garbled) is told from one that is not there
(`bd_media_id_damaged`): the drive cannot be told, and connecting it, setting
it up or setting it up again as wiped say so plainly and change nothing.
On the person's yes (`brodalf-cli drive ... --new`, `--wiped NAME` or
`--same NAME`; the window calls `bd_media_id_set_aside`) it is moved aside
as `BRODALF.media.damaged` (`.damaged-2` and on: never over a file), never
deleted, and the setup goes on as for a disk with none.

Setting up a drive refuses a folder that is a backup root, is inside one
or holds one (`bd_drive_root_check`, active roots only): its copies would
be lost with the files they back up, and every scan would find them. Adding
a backup root refuses the same three seen from the other side
(`bd_root_drive_check`). An extra place may sit inside a backup root such
as the home folder, set up before the root or after it (a scan leaves its
copies out), but no root sits inside an extra place. A path is where a disk
was last, not which disk it is: the drives (`bd_media_is_there`: plugged
in, or its ID file or its own disk at that place) and the roots
(`bd_source_is_there`: its disk is the one there, or a file of it is) are
only weighed against the new one when they are there now. A root whose path
lies in the path of a root on a disk that is away is refused with that
said, as two roots never nest. On the command line,
`drive` on a folder whose ID file already reads as a drive of this
catalog (`bd_media_at`) says it already is that drive and that there is
nothing to do, or names the drive and how to rename it when another name
was given; `--wiped` is offered only for a folder with no ID file, when
the name asked for is taken (critique 0.22.0, 5 and 28). On Linux a
drive set up on a RAM disk (tmpfs) gets a note that everything on it is
gone at the next restart.

Marking an extra place lost or broken changes no count of copies, since
its copies never counted; `drive-lost` says so instead of saying files are
left with one copy fewer.

Copies carry the original file's modified time, and so do restored files
(the catalog's time for that version). The time recorded for a copy is
always the one read back from the drive after it was renamed into place, so
a check compares the drive with itself: it works the same on drives that
round times (FAT keeps 2 seconds).

A drive can be marked lost or broken (`bd_media_mark_lost`, `media.standing`
and `media.retired_ms`; a drive retired by 0.5.0's Replace drive opens as
broken). Its copies stop counting (`BD_SQL_COUNTS`), so the full copies
drop and the files it held are backed up again to other drives; nothing is
backed up to it, and its copies still restore if it is plugged in.
`bd_media_found` undoes it. Replace drive was taken out in 0.7.0.

The GUI offers to set up a disk it does not know when one is plugged in
(not the system disk); "Never ask about this disk" keeps the volume serial
under `HKCU\Software\BRODALF\IgnoredDisks`, and is the answer for every drive
that the disk may be ("A disk that looks like a drive").

A disk the user says is a known drive, wiped or reformatted
(`bd_media_erased`), has every copy recorded on it marked missing and the
catalog saved so before its ID file is written back: a power cut in
between leaves a disk not yet known again (set it up again), never the
drive known again with copies that count but are gone.

A disk the user says is a known drive whose ID file was lost or damaged
but whose folder for this catalog is still on it (`bd_media_id_rewrite`,
`brodalf-cli drive ... --same NAME`) gets its ID file written back. Its
copies keep counting, but every one is due for a read back, as if never
read back since it was written (`copies.last_full_check_ms` cleared), and
the catalog is saved so before the ID file is written: a power cut in
between leaves the disk not known (as before) with copies due for a read
back, never the drive known again with copies counted as read back that
were not since. The command line says to read them back with `verify
<catalog> <root> --unread`. It is refused, with nothing changed, on a
disk without this catalog's folder (`BD_ERR_NOT_FOUND`: that is a wiped
drive or another disk), on one with an ID file (`BD_ERR_EXISTS`), and
while the drive is plugged in elsewhere with its ID file
(`BD_ERR_EXISTS`: the disk is another one, a copy). A disk whose serial
number is not the drive's is told when its hardware is read, as when a
drive is plugged in: its copies stop counting until a check of every
copy on it. With none of the drive's copies on the disk as they were
written it is refused too, as `--wiped` is with some of them there, and
each says that the other is the way. A disk with this catalog's folder, copies of the catalog in
it (as every backup leaves) and no ID file is not set up as a new drive
unasked, as its copies would then count twice: the command line says to
give `--same NAME` or `--new`. One whose folder holds no copy of the
catalog, as a setup cut short leaves, is set up as before.

### A drive that is not where it was

`src/drivefind.c` looks for each drive that is not plugged in, for all who ask
(`bd_media_note_wiped` before and after every job and command). Its disk is
looked for where the drive was last (`last_root`, or for a drive in a folder the
volume that folder was on) and on every other volume plugged in, also where
another drive's ID file stands. `likeness` says how sure it is:

- **2, surely**: two numbers that do not come from one another agree, and none
  speaks against it: the drive's own serial number, shared with no other drive, and
  the same partition table's ID (formatted; elsewhere than at its own place only on a
  disk with one partition) or the same volume serial (emptied). The table's ID and the
  volume serial without the serial number are not two: an image written to two disks
  brings both along, and so do cheap sticks from one factory image.
- **1, maybe**: one number, or the same make and size, and nothing that says it is
  another disk: the same serial number with another table (partitioned anew, or a
  second disk in one dock, USB case or card reader, which gives every disk in it its
  own number); the same table's ID alone, also with another serial number (formatted in
  another case, or a twin); no serial number on either.
- **0**: another size, model or serial number; the volume of another drive or
  of a backup root; a volume whose size is not known.

A volume that is locked (BitLocker) on such a disk changes nothing, a card
reader without a card is passed over, and the drive's ID file found anywhere
(`bd_media_find_any`) ends it: it is there. Where another drive's ID stands on
the disk, it is the drive's wiped disk only when it is the same volume and that
other drive is known to be on another disk than its own.

Then, on a disk that is or may be the drive's, this catalog's folder is looked
for (`moved_look`): in the folders of the top and those in them, breadth first,
under any name, two levels more in folders named like BRODALF's own; 2.5 seconds
and 5,000 folders at most (10 seconds when a person asks: `drive`, the window's
setup, recover). The Recycle Bin, System Volume Information and names with a dot
first are passed over. A folder is the drive's when its `BRODALF.media` names
this catalog and that drive, as last set up. The drive then stands as one of:

- `BD_STAND_MOVED`: `media.seen_at` is where the folder (or the one above it
  that was moved) is, `belongs_at` where it belongs. Setting the disk up, as new
  or as wiped, is refused with both (`bd_fail_moved`).
- `BD_STAND_WIPED`: surely its disk, and no folder.
- `BD_STAND_LIKELY_WIPED`: a disk may be it (`seen_at`; `belongs_at` too while that
  disk is plugged in), and has no folder. With `BD_STAND_TOLD_APART` the person said of
  each such disk that it is another one.
- `BD_STAND_MAYBE_WIPED`: at its own place, on a disk that says nothing of
  itself at all.

Only the last still counts. The drive plugged in with its ID file ends each.

#### A disk that looks like a drive

One table decides what a disk without copies means for a drive that is away, at the
command line, in the window and in every hint (`src/drivefind.c`, "The disks that look
like a drive's"; each row in `tests/r17_g1_alike.py`):

| How alike | Said of the disk | Drive plugged in since | The drive's copies |
|---|---|---|---|
| other | - | - | count; nothing is said |
| may be | nothing yet | no | do not count, "not sure", never "gone"; it is asked what the disk is |
| may be | another disk: a new drive, some other drive wiped, or not for backups | no | do not count until the drive was plugged in once; nothing is asked again |
| may be, surely | anything but "that drive, wiped" | yes | count; that disk is never taken for the drive again |
| may be, surely | that drive, wiped | no | are gone; the disk is the drive, and for every other drive it may be it is another disk |
| may be, surely | that drive, wiped | yes | the answer was wrong: found on the disk that turned up (below) |
| surely | nothing, or another disk | no | are gone (`BD_STAND_WIPED`) |

What was said never makes copies count: only the drive itself does. So a wrong answer
leaves a copy too few, never one too many, and costs one plugging in. "May be" is one
row whether a number or only make and size agree: a dock's number is no more than make
and size, and a drive with no serial number, partitioned anew and set up as a new one,
would else be counted twice for good.

The disks are kept for each drive with all their numbers and what is known of each
(`alike_disks:<id>`: asked, told, apart). A disk is known again by any number that is
not the drive's own too, so also formatted; a disk with the drive's own volume serial
only when all its numbers are the same. `alike_settle` makes them all "apart" when the drive is
plugged in (`bd_media_found_there`); one seen beside the drive is apart at once
(`seen_together`); a drive just set up starts with the disks known for the others
(`bd_media_told_begin`). `bd_media_another_disk` is the one place where the person's
answer goes in: `bd_media_init` and `bd_media_erased` (for all drives but the one set up
again), `drive ... --not-for-backups`, and the window's answers. `alike_stand` puts the drive's standing
in accord with the list. `bd_media_maybe_erased` leaves out the drives a disk was told
apart from; `bd_media_match_disk` names a drive only where it is sure, else the question
has the new drive first. Set up as a new drive, the disk is told from those that it shares a number
with (`bd_disk_apart`). While a drive is asked about or to be plugged in, that is the
first advice, before another drive is set up.

With 200,000 files or many folders on a drive nothing of this grows but the
look for a moved folder, which is bounded, and is made once for each disk that
turns up.

A drive set up again as wiped although it was not: its old ID file is stale
(`media.setup_ms`). Put back in its place on the volume it was set up on again
(`bd_volume_of_its_own`), with the
newer folder nowhere in place, the drive takes it back (`other_folder_back`):
the records of its copies go, and those in the folder are found as on a drive
whose backup was cut off (`bd_unlisted_look`: by place, size and date, else by
checksum). Put together with the newer folder, the copies that went with the
wipe are looked for the same way (`look_for_those_back`). Anywhere else another
disk was taken for the drive: `bd_media_older_folders` finds such folders on every
volume plugged in, at the top and where each drive that was set up again is and was
(`place_before:<id>`), for the command line's note and the window's question and
bar. `restore`, `take-in`, `drive ... --new` and the window make each a drive of its
own (`bd_media_split`, "*name*, older copies"), on a disk of its own
(`bd_disk_apart`). With hidden names, whose key is made of the drive's ID, it is that
drive again (`hidden_older_back`), which is then on two disks as after a copy of the
whole disk (`src/otherdisk.c`). No file on the drive is written over in any of these;
the ID file is set aside. No restore says "never backed up" while what is on a drive
plugged in is not all known (`unlisted_due`). `tests/r16_f1_docks.py` has the cases,
`tests/r16_f1_stories.py` and `tests/r17_g1_stories.py` random ones, held against the bytes.

Recover looks at the top of each drive (`bd_find_catalog_copies`) and, only where
that finds nothing, for a moved folder (`bd_find_moved_catalog_copies`). The
catalog it opens takes the place where the copy was as the drive's
(`bd_media_copy_was_at`), so that a restore uses it there, or, where the folder
cannot be used as it is (renamed), notes the drive as moved, from where it was
set up: the folder that holds `BRODALF`, else the one that copy of the catalog
has as the drive's place on its volume.

A folder of copies renamed inside BRODALF's folder: where a look finds a
folder gone (`look_renamed`, `src/drivelook.c`), up to five of its copies are
asked for, by name, size and date, in the other folders there, 1.5 seconds at
most. What it is called now is kept (`renamed_inside:<id>`) and said by the look,
`status`, `deleted` and a bar in the window, instead of "the only copy was among
them". Nothing counts on it: the copies count again once they are back and were
found as above.

The drive test (`src/drivetest.c`: test data written, the drive plugged in
again, read back) saves the catalog itself at each step where the drive
changes for it, so a power cut never leaves a saved catalog that the drive
contradicts: a new test's seed, and that no earlier test waits, before its
first test file is written (a catalog still waiting for the earlier test
would read the new data with the old seed and fail a good drive); how much
was written once it is; a result (read back, or the drive refusing the
data) before its test files are removed; a test forgotten, and saved so,
before any of its files is removed, by hand or by a new test (a save that
fails leaves every test file there). Only test data that is there and
reads back wrong or short fails a drive. When the test folder, or some
or all of its files, are gone from a drive that is plugged in and those
there read back right, or none was recorded as written (a cut during
the write), there is nothing to read back: `bd_drive_test_read` says the
test data is gone, test it again (`BD_ERR_NOT_FOUND`, `data_gone`), and
forgets the test, so the drive is as before it. Files gone from a drive
that is no longer there are the drive gone (`BD_ERR_DRIVE_GONE`). The window app says so
as no failure (the job panel: "The test data is gone from the drive")
and asks whether to write the test data again; the command line says to
run `drive-test ... write` again. Test files that no test waits for (the one
half written when the drive was unplugged or the power went, and all of a
test cut short in its first file) are removed as the drive is next plugged
in, and said (`bd_drive_test_tidy`).

Each test is a row of `drive_tests`, made before its first file is, with
what it means to write (`planned`) and its seed, and never written over by
a later one: `result` is `passed` or `failed` for a complete test, `short`
for one that read back right but was cut short, `dropped` for one never
read back, NULL while its data waits (one of a drive at most). How the drive
stands goes by the last complete one (`stand_by_tests`). When less was
written than planned, because the drive went away or was full before that,
the part that reads back right proves nothing about the rest: the read ends
with `cut_short`, leaves an earlier FAILED or passed as it was, removes the
test files and asks for a new test. A part that reads back wrong still fails
the drive. A test that passes but wrote less than any test the drive failed
since it last passed one (over 1% less, or not up to the last one's first
fault) ends the same way, with `failed_covered`: the drive stays FAILED.
`plug` tells on Linux whether the drive was unplugged in between (the boot's
ID and the disk's `diskseq`); Windows has no such number, so nothing is said
there. The free space is
read again after each step, so what the test files took is not taken for
the drive being full.

### What a drive still holds

What is found on a disk decides what counts, not that BRODALF's folder is
there. One look does it (`src/drivelook.c`), as a drive is connected, before
each backup to it, and for a disk with this catalog's folder and no ID file
that reads:

1. Every copy the catalog has as good, by name and size (`look_every`), held
   against what the drive's folders list. `src/drivelist.c` goes through this
   catalog's folder once with the walker of the scans and keeps 8 bytes for each
   file, a hash of its path and size; the copies are looked up in that. Only
   one that is not listed as it should be is asked for by itself, or its
   highest folder that is gone, so names in another case, and sizes that a
   Windows folder lists late (`bd_walk_opts.as_listed`: no file is asked for its
   own), do no harm. A copy in a folder that cannot be listed or asked is
   neither there nor gone: it is not marked, and the folder is named.
2. Eight small ones of them (16 MB at most each) read through against their
   checksum, for a second at most, so contents written over at the same
   size show; when one is wrong, up to 48 more for 4 seconds. An encrypted
   copy without the key is only looked at for its header.
3. Those gone are marked `missing`, those of another size or wrong contents
   `bad`, in one savepoint; not when the drive went away meanwhile. It is said
   how many, in which folders (`say_where`), and which of them no backup copies
   again, as neither the PC nor another copy has those contents (`say_no_more`).
4. Files nobody recorded in the folders of the copies that are gone. Those of
   the size and date of a copy that is gone, with its contents where a few of
   them are read, are that copy under another name (`beside_moved`), and no sign
   of ransomware.

Listing 200,000 files in 10,000 folders took 0.25 s with the folders in memory
(ext4, NTFS) and 0.65 s on exFAT; cold, on virtual disks, about 1 s on ext4, 3.5 s
on NTFS and 2.5 s on exFAT. A hard disk seeks
for most folders: at 6 to 12 ms each, 10,000 of them would take one to two
minutes there (reckoned, not measured). A backup
looks through each drive before its first file, with progress (phase `look`)
once that takes 0.7 s, and `bd_catalog_cancel` stops it with nothing marked.
As a drive is connected the listing may take `LOOK_LIST_MS`; past that, or when
it took longer the last time, a sample is looked for instead: up to 64 copies,
one from each of up to 40 folders and the others spread. When one of the sample
is not right, or a copy was found missing elsewhere (`bd_look_due`), every one
is looked for, however long that takes. A disk without an ID file gets the
sample too: it needs a check anyway. The
command line's `backup` connects drives with the sample alone
(`bd_catalog_backup_follows`), so that their folders are not gone through twice.

When every copy was last looked for, and how long the listing took, is kept in
the setting `looked:<drive>` (`bd_looked_through`), as a reading that needs no
save of its own; a check of every copy sets it too. It is
`bd_media_info.looked_ms`, and what the window and the command line say of
copies names it once it is old: for a drive plugged in, when that was not since
it was (`looked_since_plugged`, a column of `temp.connected`) or, in the window,
an hour ago; for one that is away, a day ago.

The drive may know better than the open database what is on it: it was
emptied and filled again, and the database was then recovered from another
drive, or two PCs use it. So what is not as the open one has it is held
against every list there is of the drive (`src/drivesays.c`), by the look, by
a check and by a read-back alike:

- each copy of the database on the drive whose save this one does not hold
  (`bd_drive_copies_not_held`), unpacked among the temp files and asked over a
  connection of its own;
- what a backup that was cut off had read again (`read-again-*.list`);
- this one, for another version than the one it has at that place.

Other contents that one of them has there, by size and date or by their
checksum (up to 48 files are read for it, for 4 seconds; after that the size of another version of
the same file will do, while none of those read was strange), or a place that is empty as the drive was set up
again as wiped since, are no damage. The open database's row for that copy goes
(`BD_COPY_NOT_ITS_PLACE`): it is neither missing nor to be repaired, so no
backup moves aside what is there now, and the drive is due to be gone through
([files no list names](#files-no-list-names)). With such a list there, all rows that the two differ in
are settled first (`look_apart`, one pass over both in the order of the
places), and then that list is looked at the same way as the open one's, so
files that only it knows are looked at for ransomware too.

A copy of the database there that wants its passphrase, or is damaged and was
not put there from here (its name says so, or it was saved after ours), says
only that there is more to know. An encrypted copy that opens with the key, or
without a key one that begins as such a copy does, is BRODALF's; any other file
may be. Those copies are marked `missing`, never `bad`, and it is said that they may be newer or
damaged. Only when half of those looked at are like that does it look like
ransomware. The same holds for a copy that a restore finds not as recorded on such a
drive (`bd_copy_marks_apply`).

Unpacking takes about a second at 200,000 files, and nothing is unpacked
on a drive whose copies of the database are all held. `tests/r8_w4_refilled.py` has the stories.

A copy that could not be read is neither right nor wrong
(`copies.state` `unreadable`): it does not count, and it is left out of the
look for ransomware below. `bd_copy_why_unreadable` tells why. No permission,
or open in another program, says nothing about the drive; an error of the drive
sets `BD_STAND_READ_ERRORS`. The drive's good copies go on counting, but
`need`, `at-risk` and the window name it last and never as the drive to back
up to next. `bd_media_check` of every copy clears it when all could be read.

With at least 3 copies replaced (gone with unknown files beside them, or
longer than they were) that are 20 or a tenth of all, or at least 3 of the
ones read wrong and a tenth of those, it looks hit by ransomware
(`bd_looks_replaced`): `BD_STAND_HIT`. A few shorter copies and zeros are not
that: a disk pulled out while it was written leaves those. But at least 20
spoilt in any way that are half of those looked at are held the same way,
and the message says that a failing disk can look like that too. A drive that
stands so counts for nothing (`uncounted` 6) and nothing is written to it:
no backup (`bd_backup_many` leaves it out and goes on; `went` is
`BD_DRIVE_HIT`), no copy of the catalog, no test data. A check of every copy
clears it, as does setting it up again as wiped. It is said before a doubt
about the drive's identity, since replaced files are no older image.

A command that only looks (`need`, `status`, `tree`) has the database open
to read, and what it writes there stays in memory. The look reads other
copies each time, so what it found is kept all the same (`src/looked.c`):
the rows it wrote are noted by SQLite's update hook, and once the command
has said its answer and closed the database, that is opened for writing for
a moment and the rows go into it (`bd_catalog_close_keeping`). Only when
something was found that bears on what counts, only into the very state that
was read (its save id), and without waiting for another BRODALF: when it
cannot be written, the command says that what it found is not kept and that
the drive needs a check. Nothing goes into a database that was met damaged:
the command says so and ends with 1. So a damaged copy, a drive found wiped or one
plugged in with its clone counts for no later command either.

A command that is refused changes nothing either: names, folders and paths
are looked up before the drives are, as a look at a drive plugged in notes
when it was seen and how much is free on it. Two things are written all the
same. The first command that opens the database to change it after a job was
cut short takes in the log beside it and closes that job, whatever becomes of
the command. And `drive-lost` asks its question with what the drives hold
now, so a no to it leaves that note.

Whole files that no list names, which a backup cut off leaves, are looked for
separately (see [Files no list names](#files-no-list-names)).

The newest copy of the catalog on the drive is looked at with them: gone, or
not a catalog any more, `media_catalog.revision` is emptied, so the next
backup writes one though nothing else is new.

A disk with the folder and no ID file (`bd_media_unnamed`) is told by its own
numbers, then by the copies on it, then by its place; `known` when the disk
says so itself or no other drive has a copy on it. With none of its copies
right the drive stands as wiped (`bd_media_note_unnamed`), and hit too when
other files are in their place; with some left, those that are not right
are marked. The command line and the window offer only the way on that is
true: `--wiped` or "set it up again" with none left, `--same` with some, and
a check after it when it was hit.

### Ransomware

Ransomware on this PC encrypts every drive plugged in, so the steps have one
order everywhere: unplug the backup drives, clean the PC, and only then plug
a drive in, check it and restore. The alarm is the setting `ransom`
(`bd_ransom_raise`): the drive hit, or 0 for a backup root. It is raised when
a drive newly stands as hit, as it is plugged in, before a backup, or by the
quick look at the start of a check (`replaced_since`), and when a scan finds
a root replaced or more of its files gone. It stays, over restarts, until the
person says that the PC is clean (`bd_ransom_clean`); a new finding raises it
again. While it stands the window starts no backup, check, restore,
compression or drive test, takes in nothing a drive's copy of the database
knows and brings no file up to date: each asks for the clean PC first
(`clean_first`, and `enqueue` as the last gate), and a drive plugged in is
asked to be unplugged again. The command line tells the same order in its warnings and
starts what it is told to.

A mass change may be the person's own work, so it does not close that gate:
its question has "I changed these files myself", the unplugging, and the
review of the files; a restore of them asks for the clean PC.

## Layout on a drive

```
X:\BRODALF\<catalog id>\BRODALF.media
X:\BRODALF\<catalog id>\<root name>\<path>              first copy of a file on this drive
X:\BRODALF\<catalog id>\.versions\<root name>\<dir>\<stem>.v<N><ext>   later versions
X:\BRODALF\<catalog id>\catalog-r<number>-<line>.brodalf           copies of the database
X:\BRODALF\<catalog id>\newest-copies-r<number>-<line>.txt         where each file's newest copy is (plain drives)
X:\BRODALF\<catalog id>\read-again-<16 hex digits>.list             files a backup found edited after the scan, until its end
```

A root's folder holds the first copy made of each file on that drive; a
version that finds its path taken goes to `.versions`, a moved or renamed
file keeps its copies under the old name, and deleted files stay where they
were. `bd_catalog_copy_to_media` therefore also writes
`newest-copies-r<number>-<line>.txt` (src/newest.c; the 8 hex digits of the
database's line, as in the copy's name) on a drive that is neither
encrypted nor hides names: UTF-8 text with CRLF line ends, a short
explanation, then per backup root a heading with its file counts and one
line per file whose newest good copy on the drive is not at
`<root name>/<path>` (a newer version, moved or renamed, sealed `.bdenc`, or
an older version when the newest is not on this drive), then the root's
deleted files with copies there, and a count of its files with no copy on
the drive. It is written like the database copy (temp name, then a rename
that never replaces), skipped when that revision's list is there or when,
made on the PC first, it says what the newest list of the same line there
before it says (its first five lines aside: number, date, database copy), and a
failure to write it is not an error. `checksums-r<number>-<line>.txt` is
skipped the same way, when it is the same as the one before it. So the
list that goes with a database copy is the one with the highest number not
above it. Root names matching the list's name
are escaped like other reserved names.

Files stay browsable without BRODALF, unless the drive hides names (an
encrypted drive set up so, since 0.9.0): then each part of the copies'
paths below `<catalog id>`, `<root name>` and `.versions` included, is 24
letters and digits (see Encryption), while `BRODALF.media` and the
database copies keep their names. Nothing on a drive is ever
overwritten or deleted (answers 95 and 97), and nothing is moved but a copy
a check found damaged (see below) and a damaged drive ID file; the one
exception to deleting is BRODALF's own scratch files: half-written `.brodalf-tmp` files (removed on a yes, or without
asking by the next backup that writes the same files again or finds the
drive short of room, `bd_media_leftovers_clear`; never one that may be the only whole
copy of a version, `bd_whole_temp`), the copy of the database
that a backup put there before its first file, once its one from the end is
there (below), the list of files that a backup read again, once a copy of the database there knows them
([Files no list names](#files-no-list-names)), and the drive test's files (`test-00001.bin` and on, in
`BRODALF/<catalog id>-drive-test`), removed with their folder once read
back or when the user removes the test data. Answer 67 says BRODALF
deletes nothing; the owner's follow-up of 2026-12-06 makes the exception:
"Anything that is "test" can be deleted". A version goes to the
file's usual path when nothing is there; otherwise (an older version's copy,
or a file this catalog does not know) it goes alongside, under
`.versions` as `<stem>.v<N><ext>`, or `<stem>.v<N>-2<ext>` and so on if
that is taken, by a file or a folder; a folder there whose name a file has
(the copy `plan.v2` of a file `plan`, beside a folder `plan.v2`) gets `-2`
after its name in the same way (`versions_place`). A name can also turn out
taken only as the group's copies get theirs: two files whose names differ
only in letter case, on a drive that ignores it, or a file put there
meanwhile. The first keeps the name, and the others go alongside in the
same backup (`sync_group`); the copy another file has under such a name is
never taken for a file the catalog does not know. Where what BRODALF adds (`.v<N>`, `.damaged`, `.bdenc`, or a
restore's ` (restored <day>)`) would make a name longer than 255 bytes (255
characters on Windows), the stem is cut and marked with `~` and 8 hex digits
made from the whole name (`bd_name_with`); the list of newest copies names
such a copy. When what is there is this version's own copy and a check
found it damaged, the damaged file is moved aside, whole and never
changed, to `.versions` as `<name>.damaged<ext>`, and the good copy goes
back to the path it had (the usual one, or a newer version's under `.versions`), where anyone copying the drive by hand finds it; if
that move cannot be done, the good copy goes alongside as above. A copy
row whose file has gone from the drive is kept and marked missing. A file
already at the path that the catalog does not know about is adopted if its
hash matches (for example after a crash before the catalog was saved), or,
if it is an earlier version of the file that has no copy on the drive (the
file changed since that crash), adopted as that version's copy, the new
version going alongside; otherwise it is left alone. When nothing is at
the path but the catalog has an older version's copy recorded there as
missing (a drive wiped and set up again with `--wiped`), that record is
moved to the older version's `.versions` name, still missing, and the
current version is written at the path (critique 0.21.0, 8). A copy left alongside
is adopted the same way when it is the version being backed up (an earlier
version's copy left alongside is not looked for). It is read as a check
reads a copy, what the system cached of it dropped first, so a copy adopted
(or one marked missing that is back) counts as read back. Such a copy may
still be in memory only (the run that wrote it stopped before its flush),
so it is recorded, or counts again, only once its data, its name and the
folders above it are flushed, the found copies gathered and flushed in
groups of up to 256 as a group's copies are; one the drive does not
confirm is not recorded (and not counted as backed up), and the next backup
finds it again. The folders above a found copy were most likely made by
the run that was stopped, which this run's own record of folders made new
(Windows, below) does not hold, so before a group of found copies is
recorded a volume that keeps no log of new names (FAT, exFAT, any but
NTFS on a disk of this PC) is flushed whole once (`bd_fsync_volume`); on
NTFS the full flush of the files writes out its log, folder names in it;
elsewhere than Windows each folder up to the drive's folder is written out
(`bd_fsync_dir`), whoever made it. A restore does the same with a file it finds already where
it goes: it counts once flushed, the volume where it goes flushed whole
the same way (one that cannot be opened to write, read-only or in use,
counts as it is), and one the disk does not confirm is counted as failed
and compared again next time. A file whose size or time changed since the scan
is read again, and its new version is recorded and copied.

A drive (or extra place) where the fit check finds that nothing more fits,
because it is full or at its limit, is still looked at for copies already
there whole: each file waiting for it whose usual path on the drive holds
a file the catalog does not know, with the hash of the version being
backed up, is adopted as above instead of being counted as no room
(`adopt_unknown_at_place`, critique 0.22.0, 7: a backup whose catalog save
was lost left whole copies that the next backup, finding the drive full,
never took in). Nothing on the drive is removed or replaced.

Every copy is written to `<path>.brodalf-tmp` while it is hashed, checked
against the hash, synced, and only then renamed into place, so a failed
write never leaves a file that looks good (kept against answer 102, which
suggested writing directly: a cut-off direct write looks like a real file).
Where that temp name would be too long, or the drive says it is, it is a
short one, `~<24 hex digits>.brodalf-tmp`, made from the file's name
(`bd_temp_name`); the last 8 digits check the 16 before them, so what
follows holds for it too: the clean-up knows it by its name alone.
A temp file is always made new (`bd_fopen_new`, exclusive create), never
opened over one there: where names ignore letter case (Windows, exFAT,
macOS) `Makefile` and `makefile` are one name, and a copy still waiting in
its group under that temp name would be written over and then recorded as
the other file. A name taken by a copy still waiting (`bd_same_file`) makes
the next copy take `<path>.1.brodalf-tmp`, and so on. One left
by a copy that stopped before (a power cut, an unplugged drive) can be whole: up to a
group's worth waits under these names for its flush. On a drive such a file gets its
name and counts ([Files no list names](#files-no-list-names)). One that is not whole, or whose version has a good copy
on that drive, is
BRODALF's own and is removed and the name used, but only when no copy row has that path and no file the catalog
knows has that name, nor that of a copy of it kept alongside, in any
letter case where names ignore it (`bd_case_key`: folded as Windows folds
names, and past ASCII too, so `É.brodalf-tmp` and `é.brodalf-tmp` are one
name; the copies' paths on the drive, folded, are kept per drive and read
again only for rows added since): a user's
file named `x.brodalf-tmp` is backed up like any other, and the file there
may be its copy, recorded or not (`bd_media_remove_leftovers` leaves those
too). Forgetting deleted files keeps their copies on the drives, so the
names of forgotten files named like temp files are kept in `settings`
(`kept_tmp_name:<name>`, `bd_tmp_names_keep_forgotten`) and still count as
names the catalog knows (`bd_tmp_names_load`). One forgotten before these
names were kept left none: a copy of it older than an hour can still be
taken for a temp file. A temp file at `<path>.brodalf-tmp` whose `<path>` a copy row names
while nothing is there is kept too, by leftovers and by a backup: the
copy's rename into place may not have lasted (a power cut where a
folder's new entry was not written out), and a check, finding the copy
missing, puts that file in place when it is BRODALF's own (as above) and
reads back as that very version: renamed, never over a file, data and
name flushed (`bd_settle_files`), and the copy counts as read back. Where a restore writes, nothing at a temp name is removed (it
may be the user's own file); the next name is taken. A file named like a
temp file is copied, or restored, in a group of its own, the group before
it flushed first, so its name is never the temp name of a copy still
waiting.

Copies are flushed in groups (up to 4,096 files, about 64 MB or 5 seconds
of copying, whichever comes first) by `bd_settle_new` (`bd_settle_files` where only
the names are known), several drives at the same time: every temp file of the group is written and
checked; then the data of the whole group goes to the disk; then each copy
is renamed into place, never over a file there; then the new names go to
the disk; only then is each recorded. No copy takes its name before its
data is on the disk, and none is recorded before its name lasts. With as
few waits on the disk as the system allows:

- Windows: what a volume is, is told from a handle to the file, never
  from the path's text (a drive letter or a folder may lead to a share
  through a link): the device Windows names for it
  (`GetFinalPathNameByHandle`) and the file system it reports. A copy's
  handle is kept open from its writing on (any other file is opened again);
  up to 8 threads flush, as the disk takes several at once, and one renames.
  Per volume:
  - NTFS on a disk of this PC (the device is `\Device\HarddiskVolume<n>`,
    and the volume says it can keep an update sequence journal, as
    Windows' own NTFS does): for 32 files and more the volume is first flushed through
    its top folder, which writes many small files in a few big writes (4,096
    files of 8 KB: 2.8 to 4.2 s with what follows, 17 to 24 s without). NTFS does that but promises it
    nowhere, so nothing rests on it but the time (if it fails, the group is not
    counted). Then each file is written out without the disk's cache flush
    (`NtFlushBuffersFileEx` with `FLUSH_FLAGS_NO_SYNC`, which NTFS
    documents), then one full flush (`FlushFileBuffers`) has the disk
    write out its cache. The files are renamed through their open
    handles without write-through, and one more full flush makes every
    name last: NTFS writes its log of changes to names in order, so
    writing it out to the last rename writes every rename before it. Two
    waits on the disk a group. A write-out without the cache flush that
    fails is done again in full only when Windows says it does not do it
    (`STATUS_INVALID_PARAMETER`, `STATUS_NOT_SUPPORTED`,
    `STATUS_INVALID_DEVICE_REQUEST`, `STATUS_NOT_IMPLEMENTED`); any other
    failure fails that file, since a write that failed may have left
    nothing in the cache for a full flush to find.
  - FAT, FAT32 and exFAT on a disk of this PC: no log. Nothing is done per
    file: the volume is flushed whole, once, through a handle to its top
    folder (`\\?\Volume{...}\`, opened to add files, no administrator
    rights), which has the driver write out every file, every folder and
    the allocation table, then the disk its cache. Each file is then
    renamed through its open handle, as on NTFS, and the volume is
    flushed whole once more, which writes out the folders with the new
    names in them, those made new included. Two waits on the disk a group.
    (Written through, each rename waited on the disk, 4 to 8 ms each on
    Windows' own drivers, and lasted no better: Microsoft documents it for
    renames only loosely, and many USB bridges ignore the writes forced
    through to the disk.) Nothing is counted before that second flush. A drive that says it cannot be flushed whole
    (`ERROR_INVALID_FUNCTION`, `ERROR_NOT_SUPPORTED`,
    `ERROR_INVALID_PARAMETER`, or a top folder that cannot be opened to
    write) gets a full flush of each file for the data, renames written
    through (`MOVEFILE_WRITE_THROUGH`) and a full flush of the last file
    renamed for the names, and its new folders are left to it, as
    before, and counted.
  - Any other file system on this PC, or a device that is not a disk
    volume or is not told: ReFS, UDF, file systems of other makers, a
    program that calls itself NTFS. Each file gets a full flush of its
    own, is renamed written through, and then a full flush of the last
    file renamed has the disk write out its cache. ReFS is among these
    until it is tried on real hardware: that one flush there makes every
    rename before it last is not known.
  - A network share: a full flush of each file, renamed written through;
    what lasts after that is the server's to keep.

  A group of one gets a full flush of its own for its data. A flush that
  fails: the files it was for are not counted (their data: not renamed;
  their names: -2, kept and adopted by the next backup if their hash
  matches). A single rename (`bd_rename_replace`, `bd_rename_noreplace`:
  the catalog's save, the drive's ID file, the lists on a drive) is
  written through and then, on this PC, the file is flushed by its new
  name (on FAT and exFAT the volume whole). A file that cannot be opened
  to write (read-only, or in use without sharing) is not taken as
  flushed: its folder is flushed instead (on NTFS that writes out the log
  with the rename in it; on FAT and exFAT the volume whole). If that
  fails the rename gives -2 (errno `EIO`): renamed, but not confirmed to
  last. Every caller tells that from -1 (not renamed): the file has its
  new name, so nothing that waited for it is removed as if it had none.
  Folders made new: a file's flush or rename writes out its own name in
  its folder, but not the name of a folder made new above it, and on FAT
  and exFAT a flush of any folder but the top one does nothing. So
  `bd_mkdirs` notes the volume when it made a folder on a volume of this
  PC that is not NTFS on a disk (also when a folder below it then could
  not be made). On FAT and exFAT the group's last flush, the volume
  whole, makes them last. Elsewhere, before anything in such a folder
  counts (the group's last step, a single rename, `bd_fsync_dir`), the
  volume is flushed whole through its top folder too; threads share that
  flush, one begun after the folders were made serving them all. A
  folder made that cannot be noted (it cannot be opened just after) may
  still be used by the next file, so it is kept as lost, and nothing
  counts on a volume whose new folders are flushed on their own (any but
  NTFS, FAT and exFAT), since that folder may be on it, until it is no
  longer lost: each such flush looks at it again first, and noted then,
  or gone with every folder above it (the drive unplugged), it stops
  nothing more. Before, it stopped them for the rest of the run, which in
  the window app lasts until it is closed. A folder gone already when it
  is noted (another thread removed it, empty, after a move) is not lost:
  the nearest folder above it, which may have been made with it, is
  noted instead. On FAT and exFAT the volume flushed whole for every
  group and rename makes it last. A flush of a file's data alone
  (`NtFlushBuffersFileEx`, NTFS) that fails gives the error Windows maps
  its status to, so a write-protected or full disk says so.
  NTFS logs new folders and needs none of this. Folders made by another
  run (one that was stopped before they were written out) are not noted;
  copies found in them are recorded only after `bd_fsync_volume` (above).
  `windows_volumes` checks on CI that a backup and a restore into new
  folders on FAT32 and exFAT, a backup into folders already there, and a
  backup that adopts a copy in a folder BRODALF did not make, flush the
  volume whole, and that the flush works there.
  A group that spans volumes (a drive mounted in a folder) is flushed
  volume by volume, each its own way. Volumes are told apart by serial
  number and by the device Windows names (`\Device\HarddiskVolume5`, a
  share's server and share), since a volume cloned from another keeps
  the other's serial number.
  What this takes on trust from Windows, untested by any power cut: that
  a full flush has the disk write out its cache and the disk does
  (a drive that says its write cache is on and cannot be written out on
  request is warned of when it is set up or plugged in; see Drive
  hardware); that NTFS's log
  is written in order; that a flush of a FAT volume's top folder writes
  out the whole volume, as the FAT driver's published source does it,
  and that exFAT's driver, whose source is not published, does the same.
  For exFAT, CI's power-cut job asks Windows itself before it tests
  (`power_cut_win.py --exfat-top probe`): it writes a file in a new
  folder, reads the disk under the volume raw (around the file system),
  flushes the top folder and reads again. On the Windows runner of
  December 2026 the flush wrote the file's data and both new entries, 3
  times of 3, so exFAT is tested as FAT32 is; were it ever to find less,
  the job tests the worst case (the flush does nothing) and fails. What
  no probe can see is whether a USB drive then writes out its own cache.
- Linux on ext4, XFS or btrfs with Linux 5.8 or later: one `syncfs` for
  the data and one for the names, through a handle opened before the first
  copy of the group is written, so it reports any write since that failed. There `syncfs` has the disk write out
  its cache and reports a write that failed; before 5.8 it reported
  nothing, and FAT, exFAT and NTFS through FUSE leave the disk's cache or
  the FUSE program as they are. Elsewhere: an fsync of each file, then of
  each folder that got a new name and of each folder above it on the same
  file system (`fsync_up`): a folder the copy made new lasts only once its
  own name, in the folder above, lasts too, and FAT and exFAT keep no log
  that would write that out with the file. A folder above that cannot be
  opened to read is where it stops; nothing of BRODALF's is made in one.
  A single rename on Linux and macOS (`bd_rename_replace`,
  `bd_rename_noreplace`: the catalog's save, the drive's ID file) writes
  out the new name's folders and the old name's folder before it returns,
  as Windows does with `MOVEFILE_WRITE_THROUGH`.

A file whose data could not be written out, or whose rename failed, is
not recorded and its temp file goes; one renamed whose name the disk did
not confirm stays, is not recorded, and the next backup finds it there and
adopts it if its hash matches. A group's catalog rows are committed in one
transaction once every drive's copies of it are settled.

A backup never writes into the last "reserve_mb" of a drive (default
512 MB), which keeps room for the database's own copies; a file that
doesn't fit is counted as "no room" and skipped, and waits for another
drive. Every drive gets whatever it is missing, so a large set of folders
spreads across drives with no follow-up mode.

At the end of every backup a copy of the database goes to the drive as
`catalog-r<number>-<line>.brodalf`, never over an existing one, and not when
the newest there already is this number (`bd_catalog_copy_to_media`; see
[The .brodalf file](#the-brodalf-file) for numbers and lines). An encrypted
drive always gets an encrypted copy. Its list of newest copies has the same
number and line in its name.

One goes there before the first file too, by the same code
(`bd_catalog_copy_first`: checked, flushed, named, read back), so that the
drive alone tells what each file on it is, wherever the backup is cut. All
drives of a backup get theirs at once.

- `media_catalog.known_job` is the last job whose findings the drive's copy
  has. None goes there first when there is nothing to copy, or when the newest
  copy there is this line's own, sealed as one would be now, and knows every
  version to be copied (a backup that was cut off and goes on). Where the
  database has been used apart, one always does: that is how the other one
  sees that the drive was written to.
- The one from the end takes its place: once that is there, flushed and read
  back, the one that this run put there first is removed, by its exact name and
  save id. It is the only copy of a database that is ever removed. One that a
  cut backup left stays, as the only one that knows what that backup copied.
- It comes out of the space kept free (`reserve_mb`), but for the room that the
  one from the end needs; an extra place with a limit gets it only when it fits
  under the limit, and may hold one copy more while the backup runs.
- When it cannot be put there, the backup goes on and says that the drive alone
  would not give back what is copied until the end.

`bd_media_copy_misses` counts the copies on a drive that the copy of the
database there does not have (a drive that was pulled out in the middle):
`status`, `need`, `drives` and the drive's details say so while the PC is there.

A scan also leaves out BRODALF's own store inside a backup root: a folder
named `BRODALF` that holds this catalog's `BRODALF.media` (an extra place
inside a backed-up Dropbox folder, say). Any other folder of that name is
scanned as usual.

Scans apply two skip lists: the catalog's ("skip_list", default: temp
files, system files and rebuildable caches such as `node_modules/`) and
each root's own (`bd_source_skip_set`). Patterns are case-insensitive globs
matched against each name, or against the path from the backup root when
they contain a `/`; a trailing `/` means folders. In a path, `*` also
stands for folders, except in a line `Folder/**/name`, which is the name
(its `*` and `?` inside the name) in Folder at any depth, or anywhere in
the root for `**/name`: `add --take-in` writes a taken-in root's name rules
that way. A list is at most 16 KB (`SKIP_MAX`); a longer one is refused
whole. A file that a list newly
leaves out is marked `deleted` and `left_out`, for the user to keep tracking or
forget. Until then a restore of anything it was in brings it back, as it was backed
up last (`RESTORE_WHERE`; one that no drive has a good copy of is not in it, as
nobody waits for it), unless `without_left_out` is set;
`bd_restore_left_out_get` says how many there are and since when. With `before_ms`
that goes by `past.state`. Another file at its place is not counted as a
conflict (`files_left_out_there`), as no backup followed it. A walk does not meet
what is left out, so at the end of a scan `look_left_out` looks for the names of
these files, a folder that is gone once for all in it: one that is gone is a
deleted file from then on (`left_out=0`), marked as seen, so that it is no part of
a mass change; one that is there again is left out again. What a restore has yet to
bring back is in `restore_waits` and is not looked for. No view says that a left-out
file is in its folder but the scan that just saw it.

What a scan leaves out it keeps in `left_out_items`: a key of the path (no
name in the clear), the file system's own number for it with when it was
made (`bd_file_ident`; where no time is given, its modified time), and the
line that left it out. A file or folder no line leaves out and the catalog
does not know, with the same number, is one of these renamed or moved: it is
not backed up, and at the end of the root's scan (`follow_renamed_out`) the
root's own line that names its path is changed, or its new path is added to
the root's own list. The default list's lines (`*.part`, `~$*`) are not
followed. If the list is full, the file is still not backed up, and every
scan says so.

A line added so is kept with the line it came from and the list that one is on
(setting `skip_followed.<root>`), through a chain of renames too. When the person
takes the origin off (`bd_skip_list_set`, `bd_source_skip_set`, a reset too), it goes
with it; one the person writes on the list as well is theirs from then on. Every save
of a list notes for `bd_skip_list_told` which lines went too, and what is still left
out by another line, on either list, although the line taken off left it out: the
command line and the window say so at once. A line whose origin is not known (`?`) is never
taken off, only named so.

`deleted`, `deleted_ack` and `left_out` belong together: the last two mean something
only of a file that is not there. Every place that finds a file there sets
all three with `BD_SQL_IS_THERE`, and `bd_there_repair` puts a database right that
has them otherwise, now or in the past: once when it is opened (meta `put_right`), and
for each one taken in. Before a scan, files whose rule is gone stop being
left out (`left_out_over`); the walk then finds them, or finds them deleted. In a
folder this PC has not been known to hold (`catch_up`), a left-out file that is not there
is not deleted but waits like the others (`unread` 6), so that taking the line off
brings it back.

`bd_tree_children` lists what the person's own lines leave out from `left_out_items`
too (what is not a file of the catalog has a negative id), and `bd_left_out_why_get` names
the line, its list and its origin. A folder left out by a line with a wildcard
is kept there with no number: shown, not followed. What the default lines
leave out is not shown.

## Power cuts and crashes

`tests/crashfs/` cuts the power under BRODALF, in a model, on Linux (the
`power_cut_*` tests of ctest, one for each command, run by CI on every
push, see below for how many points):

- `crashfs.c` is put in front of `brodalf-cli` (`LD_PRELOAD`) and records,
  in order, every change it makes in the folders watched (the drive, a
  restore's destination, the `.brodalf`'s folder): files made, written,
  truncated, renamed, linked and removed, folders made and removed, times
  set, and every `fsync`, `fdatasync` and `syncfs`. Each call and its
  record happen under one lock, so threads still give one order. With
  `CRASHFS_FSTYPE=fat` it says the drive is FAT, so the path for file
  systems without a log runs.
- `power_cut.py` runs a scenario once with the recorder, then picks points
  in the record: always the start, the end and the moment right after
  each barrier (each flush in the catalog's folder, so after each commit,
  each group's new names flushed), where a flush left
  out shows and a sampled point rarely lands; and `--points` more,
  sampled (each moment a file got its real name in the catalog's folder
  or a destination, then moments around flushes and names on the drive).
  For each it builds what the disk could hold had the power gone there: every change made so far (`kill`: the program was
  killed, the system kept what it wrote); only what an `fsync`, an `fsync`
  of the folder or a `syncfs` made last (`power`, the worst a file system
  without a log may do); every change of names and folders but only the
  data that was flushed (`names`); everything up to the last flush and, in
  order, a random number of the changes after it, with data not flushed
  kept, lost, torn or left as zeros (`journal`); and `drive-power` and
  `drive-journal`, with only the drive cut so. Two more cut a drive that
  says a flush is done without writing out its cache, so flushes count
  for nothing on it, while the PC's own disk keeps what it was given:
  `drive-liar` keeps any in-order part of the drive's changes of names
  and folders, and of each write to it, kept, lost, torn or zeros;
  `drive-liar-zeros` keeps every name and no data. Each state is then
  checked as a user would after the power came back: the catalog opens;
  a check finds every copy it counts, whole (on a drive that ignored
  flushes it may find copies missing or damaged, exit 2, but every copy
  the catalog still counts afterwards gives its file back whole); no file
  under its real name is torn; the command run again (after a drive that
  ignored flushes, the check and then the command) ends as it did when
  nothing went wrong; after that a check is clean, the drive holds every
  file and a restore gives the roots back byte for byte; nothing that was
  on the drive or in the destination before is gone or changed (BRODALF
  deletes only its own scratch files: `.brodalf-tmp`, and beside the
  database `.lock`, `-wal` and `.new`); and cut at its very end, every file
  the run made is there for good, and the database lists what it listed at
  the end of the run. (The recorder sees SQLite's writes and flushes as any
  other: the database file is cut in the middle of them too, plain and
  encrypted.)
- The second cut: for a few of the first cuts (`BRODALF_POWER_CUT_SECOND`,
  2 by default, spread over the barriers; `all` for every one) under
  `power`, `journal` and `drive-liar`, the state is rebuilt and the
  command run again in it is recorded with that state as its start, then
  cut at its end and after each of its barriers under `power` and
  `journal`: the catalog opens, every copy it counts after the last save
  is whole, nothing is torn under its real name, nothing there at the
  cut goes, and what the run again finished lasts.
- The scenarios, each with the drive as ext4 and as FAT: a first backup,
  a backup of changes, an encrypted backup, a restore and one with
  `--keep-both` into a folder with files in the way, a check and
  `verify --unread`, adding a drive and setting one up again with
  `--wiped`, or with `--same` (its ID file gone, its copies there),
  recovering the catalog from a drive, a scan (only the
  catalog's folder may change), `leftovers --remove --yes` (only
  `.brodalf-tmp` files older than an hour go, never a copy of a file so
  named), the drive test writing and reading (`CRASHFS_FREE_BYTES` has
  the recorder tell it the drive has 23 MB free), a new passphrase, a new
  recovery key with `--sheet`, encrypting the catalog file, and a backup
  to an extra place. For a new passphrase or recovery key the catalog
  must open with exactly one of the old and the new secret, a catalog
  recovered from the drive with one the person has, and with a new
  recovery key only when a sheet holding it is there, whole.
  ctest samples 8 points, 1 seed (random states per point for the
  journal and drive-liar kinds) and 1 second cut, or what
  `BRODALF_POWER_CUT_POINTS`, `BRODALF_POWER_CUT_SEEDS` and
  `BRODALF_POWER_CUT_SECOND` say: about 18 minutes in all on a 4-core
  Linux machine. CI shares it out (`--shard K/N`) over four machines,
  about 5 minutes each; unless the C core, the command line, third-party
  code, the test or the build changed, at 4 points, no seeds and no
  second cut (the barriers and a few more). Once a week, and before a
  release, which is not published unless it passed, it runs at 100
  points, 2 seeds and 4 second cuts on five machines, about half an hour each. `--points 0` takes
  every point.
- What makes it quick, without a state less: the recorder says a flush
  worked and does not pass it on to the disk the test runs on
  (`CRASHFS_QUICK`; the states come from the record, so nothing rests on
  that disk); a passphrase costs little to try (`brodalf-cli-cut`, with
  `cut_hook.c`); of states that are alike, one is given to BRODALF, while
  the checks that need only the model are made for each; and a file that
  is as the next state has it stays where it is.

What it found in 0.16.0, both on Linux and macOS only (Windows renamed
written through already; that turned out not to be enough for folders
made new on FAT and exFAT, see the copies above, which the model, being
Linux, cannot show): on FAT, the folders a backup made new on the
drive were never written out, so a power cut after the catalog's save
could lose every copy it counted (a check found 0 of 304); and adding a
drive could save a catalog that knew the drive while the drive's ID file
was not yet there for good, after which the drive could neither be added
again nor backed up. Both are fixed (`fsync_up`, and renames that last,
above). A change made on purpose to break it is caught: with a group's
data no longer flushed, copies and restored files turn up whole-named but
empty (78 states of a first backup and a restore fail); with the catalog's
save no longer flushed, 116 states of a drive's setup and of backups fail.
With the points after each barrier always cut, CI's short run catches
both gaps it found when they are put back: a group's data not flushed
before its renames (102 states fail) and `fsync_up` not walking up (50
fail).

What it found next, with a drive that ignores flushes and the second
cut: a backup meeting a temp file kept because a check may yet put it in
place gave up on that copy ("cannot copy ... to the drive", with no
reason) instead of taking the next temp name, on every backup until the
file was cleared, as the look at whether the file was a leftover
overwrote `errno`; setting a drive up again after a cut that left the ID
file's temp name as a second name of the ID file wrote the new ID file
through it, over the damaged one just set aside to keep; and a new
recovery key whose `--sheet` named a sheet already there, the one holding
the key that worked, left that key with no sheet when cut between the
sheet and the catalog's save. All three are fixed, the last by never
writing a new key's sheet over a file.

What it cannot show: a drive that reorders what it keeps, a PC's own disk
that ignores flushes, NTFS, and Windows itself. Beyond the drive that
ignores flushes, the model trusts that a flush the disk confirms has
happened.

### Jobs cut short

While a job that writes or marks runs (a backup, a restore, a check, a
read back, compressing or uncompressing a drive, the drive test, a copy of
the database to a drive; not a scan, which is simply run again), a row in
the table `jobs_open` names it (`src/jobcut.c`): kind, drive, when it
started, and for a restore the folder it writes to. The row is on the disk
before the job does anything and goes when the job ends, however it ended,
so only a power cut, a crash, the program being ended or the disk with the
database going away leaves one; a job that goes on when that disk is back
clears it. In an encrypted database it is encrypted with the rest.

A row found as the database is opened is marked as cut. The first one is
`bd_catalog_job_cut` (with how many there are), the others
`bd_catalog_job_cut_at`, so each is named with its own step (a backup cut
short with the copy of the database it was putting on the drive names both,
and the window counts only backups as more drives). They stay told until
`bd_catalog_job_cut_seen`, so a job started before the person is told does
not wipe them out. A database opened only to read tells them and leaves
them. The command line says which job, when it started and what to run (a
backup: read back what it wrote with `verify --unread`, as a drive that
ignores flushes can lose what it was sent last; compressing: run it again,
then `check`; a check or read back: run it again; a restore: the same
restore, which leaves the files already there whole as they are; the drive
test: where its test stands), and forgets it with the next command that
changes the database, but not one with `--json`.

What a commit means for a job: a copy is in the database only once its data
and its name are flushed on the drive. A backup, a check and a restore
commit in batches as they go, so Ctrl+C, a kill, a crash or a full disk
keeps what the batches before it recorded, and the next backup finds the
copies of the last batch on the drive and takes them up by their hash. When
a batch cannot be written (the database's disk is full), the job waits up
to half a minute for room (`bd_test_db_wait_ms`), then stops and says so;
nothing on the drive is lost by it. A read, write or flush of the
database's file that fails as when its disk is pulled out (not: full, no
right, in use) is kept in mind (`bd_pf_away`): the handle may never work
again, also when the disk is back. From then on `bd_cancelled` says stop, so
every job ends at its next file, no drive is called gone, and the failure of
the job is the database's (`bd_fail_away`), whatever failed first. The
command line and the window ask `bd_catalog_lost` before they say how a job
ended, say only that, wait for the disk (`bd_catalog_reopen`: the same file,
the same database id, the key kept) and start the job again (`run_through`
in the command line, `job_lost_database` in the window; not more than three
times in a row while the disk was there all along). A command that cannot write the database says so
before it starts anything (`bd_catalog_can_write`: the log is opened;
`bd_catalog_can_save` before a long job looks at the room too).

The command line makes sure of the disk (`bd_catalog_save`) before it says
what a command changed, so a change said is never lost; a recovery key is
shown only once the database has it, marked `recovery_key_unshown` until it
was shown, so that a cut between the two is told. On
Windows Ctrl+Break, the console closing, signing out and shutting down
stop a job between files as Ctrl+C does, and what it finished is saved.
The handler reaches the open catalog under a lock that closing takes
too, so it never stops a catalog being closed or freed.

### Files no list names

A copy counts once the database has its row. A backup that is cut off leaves
whole files without one: those of its last batch in the database on the PC, and
all of them in the drive's copy of the database, which knows the versions but
not where they went; and some that are whole still have their temp name. `bd_unlisted_find` (`src/unlisted.c`) goes through the
drive's folder of the database once and tells what each file there is that no
row names: by its place (the usual one, or `.v<N>` under `.versions`, for every
name the file had, sealed or not, hidden names with the key), its size and its
date. Where these fit no version, or more than one, it is read and told by its checksum. What
is told gets a row: written, not read back yet; what was read counts as read
back. The drive is flushed first.

Place, size and date do not show that the data is there: a stick that calls data written before it is
leaves zeros in it when the power goes. So the files made last on the drive are read whatever
those say (`late_pick`): the newest up to 128 MiB and 8192 files, which is two groups of a backup
(`SYNC_BYTES`, `GROUP_FILES`), so the time has a bound. One bigger than what is left of that is passed over.
One that is not right matches no version, and the next backup copies the file again beside it. How
many were not read (`bd_unlisted.unread`) is said each time, with `verify --unread`.

- *Under a temp name.* Told by its checksum alone. Whole, it is flushed and gets the name
  a backup would give it, or, where a file has that, the one alongside: never over a
  file. Where the version has a good copy there already, it stays a leftover. A file of
  the person's own that is named like one is told by its place first, as any copy.
- *Contents of no version, on the list of files read again.* A backup copies a file that was
  edited after the scan as it is then, which the copy of the database from its start
  does not know. So before such a copy gets its name, the backup writes a line for it into
  `read-again-<job>.list` on the drive (`src/reread.c`: root and path, checksum, the checksum it had,
  size, date; sealed on an encrypted drive) and flushes it. The list goes once a
  copy of the database from a backup's end is there. A file whose checksum is on that list
  becomes a version, with that date, of the file that had the name when it was read (`file_then`), whatever
  has that name now; where another file has that place and these contents now, the copy is that one's.
- *Contents of no version, and on no list.* Never taken in. On a plain drive anyone can have
  written it (a person, a program, ransomware). On an encrypted drive BRODALF did, but in any
  backup that this database does not know: a later one, or one of another line of it. Which is the
  newest cannot be told from the files, and a cut-off backup's own are on the list. It is counted
  (`unlisted:<drive>` in `settings`) and named with the file whose place it has
  (table `unlisted_files`; with hidden names the numbers past the last one known are tried, three past the
  last found), in `status`, `leftovers` and the window, until
  it is gone or the person says it is dealt with (`bd_unlisted_seen`). Where the drive has a copy of the
  database that knows more, that is what is said to be done first. A restore of a file
  whose place such a one has ends with 2 where it may be newer than what came back: the drive's copy of
  the database knows more, or it is dated later than that version and than the backup that wrote the copy
  (`bd_unlisted_newer`).

Whether contents from the list are the file's last is one rule, `bd_seen_since`: a file's last contents
are those that were seen last. A finished scan that began after that backup and could list the folder
saw the file, also when it found nothing changed (`root_scans`); so did each job that recorded something
else of it, and another backup that read it again (by the time of that reading: the note of the job it is
recorded in says which backup that was). Then the contents from the list are an older version, placed
before what was seen, and their copy goes under `.versions`. With nothing after it, they are the
last. The order is that of the jobs; the clock counts only where the database does not know
the backup. The rule is asked for a recovery, for a drive that is plugged in, for a copy that is taken in, and as
that is held against this database. A file marked as not read, changed in the cloud or behind stays marked where a scan
said so after the backup. Contents that the file on the PC may still hold unseen are read by
the next scan (`BD_CTIME_READ_AGAIN`). A backup puts a copy of the database first also where only such a list is new on the drive:
else a recovery from it would know of the list, and not of the scan after it.

A version from the list goes straight into the database only where the files on the PC cannot be older
than it: in a recovery, in the database that ran that backup, or where the file here has these contents.
Else the drive is offered to be taken in
(`unlisted_apart:<drive>`), and the file here is then behind like any other: it is replaced only by
the usual step that brings files up to date.

A command that only reads neither reads nor renames temp files: it says that
some may be whole copies, and the drive stays due. `leftovers --remove`, Check drive and a backup short of
room go through the drive first when it has any, and leave those that are the only whole copy of a
version there, or of which that cannot be told (no key, a copy of the database not taken in).

It is done when `unlisted_due:<drive>` is set (and, for files copied there by hand,
as What is said to be gone has it), as the drive is connected and
before each backup, restore and check:

- in a recovery, for the drive that the copy comes from, before the new database
  has its name; every other drive becomes due;
- in a take-in, for the drive of the copy, in the copy itself (`theirs`), before
  the two are held against each other; drives that come with it, that are due
  there, or that had files of no version, become due;
- for a drive whose backup was cut off, with the PC there, or that went away;
- for a drive with a copy of the database that this one holds already though it
  did not write it; and, while a recovered database has put no copy of its own
  on a drive, when that has less free space than it was left with.

Until then `bd_catalog_copy_lacks` counts, of a copy whose backup did not end, the
versions that no drive is known to have, as "up to N files": nobody knows yet how many got
there. While that is open or was declined, `need` and the window's headline say so and
do not call the files safe.

A drive whose copy of the database knows more is taken in first. A command that
only reads keeps the rows it added (`src/looked.c`); a version that has a row
of another state waits for one that writes.

Until every drive that is not lost was gone through, a version without a copy may
still be on one. So a file waits for its last version then (`MAY_BE_ON_A_DRIVE` in `src/behind.c`,
`bd_behind.unlisted`), also when an older one was brought meanwhile.

`tests/r7_u1_cut.py`, `tests/r7_u2_cut.py`, `tests/r5_q1_newpc.py` (random stories, most with the last
backups cut, some to a drive that was wiped or emptied, or of files edited after the scan) and the scenarios `backup-pc-lost`, `encrypted-backup-pc-lost`,
`recover-cut` and `take-in-cut` of `tests/crashfs/power_cut.py` hold what comes
back against what is whole on the drives.

### A drive that was not closed properly (FAT and exFAT)

On FAT32 and exFAT a rename is not one step on the disk: a new directory
entry is written and the old one removed, and a rename over a file
removes that file first. A power cut, or a drive pulled out while in
use, between those steps can leave two names pointing at the same space
on the disk (cross-linked). Removing or truncating either name then frees
space the other still uses: the next file written there takes it, and
the other file is spoiled with nothing to say so. Windows marks a volume
that was not closed properly ("dirty") and keeps the mark until the
volume is checked (File Explorer: the drive's Properties, Tools, Check;
`chkdsk`), which mends such names.

`bd_volume_needs_check(path)` reads that mark for the volume holding path:
1 it needs a check, 0 it does not, -1 not known (Windows:
`FSCTL_IS_VOLUME_DIRTY` on the volume, opened with `FILE_TRAVERSE`: that
opens its file system, which answers, where no access at all opens only
the device, and an ordinary user has it also on the system's drive;
elsewhere always -1, taken as not). The rule, `bd_needs_check`
asked at each step: on a volume that needs a check BRODALF removes,
truncates or writes over none of its own leftovers or scratch files,
and makes no rename that replaces a file, unless this same run made
that file. A new file, and a rename that replaces nothing, free nothing
and go on as usual. So:

- Half-written `.brodalf-tmp` files on a drive are counted as before and
  kept: `bd_media_remove_leftovers` refuses, saying why, and a copy, the
  drive's ID file, the catalog's copies and the newest list on the drive
  take the next free temp name (`x.1.brodalf-tmp` and on). A backup writes
  its copies as usual, and they count once written and checked; a folder
  on the drive that a move leaves empty stays.
- The database goes on as usual: it is written in place, its log is its own,
  and nothing is renamed or removed but the log at closing, which this run
  made. The `.lock` file is empty, holds no space, and is left as it is.
- The drive test (write and remove), compressing or uncompressing a drive,
  the recovery sheet and the list of files over a file already there, and
  removing test data or the shadow copy's leftover list are refused,
  saying why. The app's own files: the last-database note is written only
  when there is none, the log is not rotated, an error report is a new
  file.

The command line says it once a command for the drive that holds the
catalog and once for each drive used (`brodalf: drive "Stick" (E:\) was
not closed properly ...`), on stderr like a job cut short; the window
puts it in its warnings bar, once a session for each drive, and in the
log. Neither stops anything else: backups, checks and restores go on.

What this cannot do: a new file may still be given space a stale name
points at, as Windows only knows which space is in use once the volume is
checked; that is why the check is asked for, and why nothing is removed
meanwhile. A drive pulled out and back during a run is asked again at
the next step. Whether a FAT32 or exFAT drive keeps the mark after being
pulled and plugged in again, and what `FSCTL_IS_VOLUME_DIRTY` answers on
a real stick, needs a real PC. Tests set `bd_test_volume_needs_check`
(`tests/test_needs_check.c`, and `tests/cli_needs_check.cmake` with
`brodalf-cli-needs-check`, a test-only build of the command line).

## The .brodalf file

A SQLite database behind two 4 KB headers, used in place; the bytes are
described in the next section. While it is open `<file>-wal` holds the
newest changes and `<file>.lock` says who has it.

`bd_catalog_open` takes the file for itself; `bd_catalog_open_read` is for
looking: it writes nothing on any disk, works from a folder that cannot be
written and beside other readers, takes in a log a crash left without
touching it, and keeps what the views note in memory. One that changes the
database and one that reads do not go together ("in use", exit 4). On
Windows a named mutex, `Local\BRODALF-catalog-<hash>` (the first 16 bytes
of the BLAKE3 hash of the catalog's full path, made long, upper-cased and
without the `\\?\` prefix), keeps a second BRODALF on the same PC from
opening it, and `<file>.lock` is held open without sharing and deleted on
close, which also keeps out a BRODALF on another PC when the catalog is on a
share. Windows drops both when the process ends, so a crash leaves no stale
lock. On other systems `<file>.lock` is held with `flock()` and given the
process ID and host name ("pid host"); it is removed on close. On a disk with
no room for that it stays empty, held all the same, so a database on a full
disk opens and restores. A process
killed outright leaves the file behind, which is harmless: `flock()` ends
with the process, and where the file system has no `flock()` the process ID
and host name tell a live holder from a gone one (another computer's lock is
not taken).

A change is in the file when its transaction commits. `bd_catalog_save`
gives what changed since the last call a number: `meta` gets `revision`,
`save_id` and `saved_ms` in one transaction, then the header gets the same
(`bd_pf_set_header`), then the file is flushed. After opening, a header a
cut left behind is set again from `meta`. Notes (when a drive was seen, its
free space, that a scan ran and found nothing) do not count
(`bd_catalog_noted`), so the number stands for what a copy on a drive should
hold. A commit that failed where nobody looked makes the next
`bd_catalog_save` fail.

**Lines** (`src/lineage.c`). A database is one line of numbers with a random
id (table `lines`), and each save has a random id of its own (`saves`). A
recovered database, and one found to have been used apart (a copy on a drive
has a number of this line that this database did not put there), begins a new
line. For each line it came from it knows up to which number it holds
everything (`sure`), and the last save it holds with its id (`last`), which
may be one of two with the same number. The header has the nearest 32 of
those. So the headers of two copies say which holds the other, or that both
went on apart (`bd_dbh_order`); no clock and no file date is asked, and no
copy has to be opened. After a take-in (below) the lines of both are lines it
came from, and each of the other's saves is noted as held.

A copy on a drive whose save the open database does not hold
(`bd_line_holds`) is looked into once (`bd_catalog_copy_lacks`): when it
knows nothing that is not here, as a copy that a clone or a recovery left
without a change of its own, its save is noted as held and nobody is asked.
Else the drive "knows backups that the open database does not" until it was
taken in. `recover` itself, which
says whether a newer copy than the one taken is around, calls a later copy
of the line it recovered from newer, until a copy of the new line is on some
drive (`bd_catalog_copy_line`).

**Copies on the drives** (`src/dbcopy.c`): packed, sealed with the database's
own key when it is encrypted (no passphrase is needed for that) or with the
master key on an encrypted drive. `bd_catalog_copy_to_media_all` holds the
folding of the log (`bd_pf_freeze`), packs once, writes to all drives at the
same time, lets go, and reads each copy back whole before it gets its name.
None is made for a drive whose newest copy has the database's number and
save id. The key block in the copy's header says which passphrase opens it.

A database that meets damage as it is read or written stops and says so
(`bd_catalog_damaged`); the window offers to recover from the newest copy on
a drive plugged in. When the catalog cannot be opened or written and
`bd_disk_gone` finds that the disk or share it is on is not there, that is
the error (`bd_catalog_failed_on_disk` gives `ENODEV`), with no error report.
SQLite keeps its scratch data in memory (`temp_store=MEMORY`), and a process
with an encrypted catalog leaves the heap out of Windows Error Reporting's
dumps (no core files elsewhere). A file with a second name (a hard link) is
not opened, as turning encryption on or off would part the two.

An open that fails because of the file itself says so
(`bd_open_damaged`): both headers damaged, a page that fails its check,
empty, or a beginning that is not BRODALF's though it is named `.brodalf`; a
log that does not belong to the file or that is missing though the header
says it is needed is told apart, with what to do. Not there, open
elsewhere, a wrong passphrase, a newer format and memory running out are
not damage. The way back from damage is a copy on a drive (below): the
command line says how, and makes no error report for it.

The tables are in `SCHEMA_SQL` in `src/catalog.c`, each with what it holds.
There is one schema, with one number: a file with another number, or in the
format of another version, is refused with one sentence and left as it is.

The database is kept small: no file data, only paths, sizes, times,
checksums and where each copy is, so a search works with the database on its
own.

### The file as a database in place

`src/pagefile.c` and `src/dbheader.c` open a `.brodalf` where it is.

The file is two 4 KB headers and a SQLite database behind them, in blocks of 4 KB. The headers can be
read without a key: catalog, save and line ids, number in the line, ancestry (up to 32 lines), time,
key blocks, and a BLAKE3 of it all (encrypted: a keyed one too). `bd_dbh_order` tells from two of them
which file is newer, or that both went on apart; no clock is asked.

SQLite reaches the file through a layer of its own (a VFS over the system's). 64 bytes of each page are
kept from it: 40 hold the check, BLAKE3 or (encrypted) nonce and tag of XChaCha20-Poly1305, bound to
the kind of block, its number and the file's id. Every 252 pages have a guard page with the first 15
bytes of each one's check, every 252 guard pages one above them, and the header holds the checks of
those: so also a page that is whole but old is seen. A guard page has two places and is written to the
one that does not count yet, and so is the header.

A commit goes to `<file>-wal`, one flush. That is SQLite's log, a block for each frame, sealed as pages
are, with a random id that ties it to the state of the file it goes on from. The frame that belongs to
an earlier log, another file or another place is none. Folding (every 16 MB, and at closing) flushes the
log, writes the pages in place, then guards and header, and flushes once; until then the log stays, so
whatever a cut leaves half written is in the log whole. Opening after a cut takes the newest header
whose guards are all there. After closing there is one file. When the first commit of a log is on the
disk the other header is marked "needs its log" (not flushed), so that a file copied while it was in
use, or whose log was removed after a crash, says so instead of showing an older state.

A flush that fails may be the only word on what it was to write: a system can take those blocks for
written and say nothing of them at the next one. So after one the log is written again from the last
good flush on, and after a crash the header, guards and log that count are written once more where they
are before anything is built on them. A log begun anew over an old one has its head flushed before its
frames. A log of another file altogether, beside one that says it needs none (a recovered database
given the old one's name), is set aside as `<file>-wal-unused-<n>`.

On FAT and exFAT the volume is flushed too when a file is new or got longer (`bd_fsync_volume`). The
log is used the same way everywhere, on a share too: SQLite's rollback journal is never used, since the
log needs no shared memory while one process has the file alone (`locking_mode=EXCLUSIVE`, the lock is
taken at opening and kept). A second process gets "busy" at once, for reading too; several can read
together. Reading only writes nothing, also when a crash left a log: the layer reads it itself.
SQLite's temporary files are sealed under a random key that is never kept.

The key block wraps the master key, so a new passphrase writes only the headers (both). Turning
encryption on or off writes every page into `<file>.new`, which then takes the file's place. A packed
copy (for a drive) is one header and pieces of up to 256 pages, each a zstd frame, sealed, bound to its
number and to the header; free pages are left out. It is read from the file while folding is held off,
so the database goes on being used beside it.

`src/fastseal.c` gives the bytes Monocypher gives for XChaCha20-Poly1305, with AVX2 or AVX-512 where the
processor has them: about 1.1 GB/s for 4 KB pages against 0.47. A plain page's BLAKE3 goes about twice as
fast. Opening a file of 200 MB and reading a table of it through takes 0.15 s with SQLite alone, 0.20
plain, 0.27 encrypted.

What it cannot see: a whole file put back as it was, for which the header's number is there, and in a
log left by a crash whether its very end was never written or was damaged afterwards.
`tests/test_pagefile.c` makes the files a power cut could leave at every write, refuses every write,
flips, swaps, cuts off and puts back every block, and tells random stories: commits that wait for the
disk and such that do not, folding, freezing, kills in the middle of anything, flushes that fail, and
cuts that lose any of what was not flushed, each story going on from what the last cut left.

## Recovering a lost database

`bd_find_catalog_copies` lists, for each catalog folder on a drive, its
`catalog-r<number>-<line>.brodalf` with the highest number. That is not always the
newest: a catalog recovered from an older copy and used on made copies with
lower revisions. So the CLI and the GUI give every copy of the catalog
found (`bd_find_catalog_revisions`, in each folder and on each drive looked
at) to `bd_catalog_copies_pick`, which goes by their headers: a copy that
another one comes from is older than it, and of lines that went apart the
newest copy of each is named, the one saved last taken. A passphrase or recovery key
is tried once on each different key block among the copies; the first that
opens gives the master key, which reads them all, since a new passphrase
wraps the same one. No line is judged that no key opens: then the encrypted
copy with the highest revision stands until there is one, and a copy whose
file is dated after the best readable one is told (`unread`). When the
secret opens only an older copy than the one saved last (`newer_locked`),
nothing is made without the person's word. Nothing is written before a copy
is known to open.

When a later copy did not open, `recover_lacks` ("<saved ms><TAB><that
copy>") keeps that files backed up after the one recovered may be on that
drive without the catalog knowing, and `bd_recover_lacks` gives the folder
and the plain list there: the newest one written with that copy or before it, as
those of later backups name only what this database knows. It is one line for
each folder of copies, told of one after another. A take-in writes it too. It is said after every scan and restore, by `need`
and `status`, and in the GUI's warnings, until the database knows the contents
of every file in the list of checksums written with that copy
(`bd_recover_lacks_known`, after a scan or a take-in), or the person says that
it is dealt with (`catch-up --keep`, "Don't show this again"). That the backup
roots are here says nothing: they may have been restored from that same
database. The GUI's "Recover the
database from a backup drive" looks on every drive letter (C: to Z:, not
CD drives), offers the newest copy of each catalog, or a folder the user
picks, and `bd_catalog_recover` copies it to a new file the user names
(never over an existing one, nor among a drive's catalog copies, through a
link either; made as `<name>.new`). There it is opened, begun as a new line, and
gets the notes that the files on this PC may be older than it
(`bd_behind_begin`) and that a later copy did not open (`recover_lacks`), and the
drive is gone through for [files no list names](#files-no-list-names); only
then does it get its name. So a recovery that is stopped or cut leaves either
nothing under that name or a database that knows it was recovered. The
passphrase or recovery key of the copy opens it. It is then opened as usual (passphrase asked if the copy is
encrypted), which scans the backup roots.

A backup root whose folder is not there, and is not found by its files, is
left as it was by the scan (its files are not marked deleted) and recorded
in `temp.missing_sources`, which `bd_source_info.missing` reports. The
GUI asks where it is now (offering the folder `bd_source_find` gives, with
how many of the files it checked are there); `bd_source_relocate` changes only
`sources.path`, so the root keeps its name on the drives and its files keep
their versions and copies. "I cannot find it" offers a restore of that root
from the drives, with the drives it needs in order. Tools > "Change where
a backup root is" does the same at any time.

### Taking in another copy of the database

Two copies of one database that each know backups the other lacks (two PCs
with drives they share, or a database recovered from an older copy and the
drive that has the newer one) are made one again by `bd_take_in`
(`src/takein.c`): `take-in` on the command line, "Bring in what this drive
knows" in the window, offered as the drive is plugged in and in a warning
until it is done.

The copy on the drive is unpacked among the temp files (sealed when it was
sealed there) and attached as `theirs`. All is one transaction; no file on the
PC or a drive is touched, and a stop leaves the database as it was. What is the same in both is known by
what never changes: jobs by `jobs.uid`, drives by their id, roots by when they
were added or by name, files by the job that found them first and where (else by
their place), contents by checksum.

- Jobs that this database lacks get numbers between its own: after those they
  came after there, and by time beside those of here. So a file's history is
  one list, in which each step is what the last job until then found, on
  either PC. Restoring to a date gives that.
- What this database says is on this PC stays so. Of each file they changed it
  is asked how it was when both last had it alike. Changed only there: its row
  takes their last version, and it is behind (below), older here or missing.
  Changed in both: this one's version stays the last, theirs is a version of the
  same file, and `parted` names it. (Contents that one side has only from the list of files a cut-off backup
  read again are no change of that side, where the other saw the file later on the same PC (`bd_seen_since`): what the other
  has is the later one then, also when it is what the file held before.) Moved or deleted only there: `parted` says
  so. A file that is not here at all is as it is there: its name, its contents,
  or deleted. So is every file of a root whose folder no scan went through yet
  (`catch_up.<root>`, below): nothing is known of it here, so nothing is said.
- Of each thing that the two know of a drive, the newest holds
  ([below](#the-newest-news-about-a-drive)).
- Its alarms come along, or a change of many files there would be news of the ordinary
  kind here ([changes at once](#changes-at-once-that-nobody-was-asked-about)).
- Files get their places last, all at once (`places_give`), as one may get the
  name that another leaves. Where a file on this PC has a name that another file
  has now, or belongs in another root, its row goes to the new place, as not here; the file under
  the old name is an older one of the file that has the name now, or one still
  here though it is gone from there.
- A file that no drive has in any version is left out, unless a drive may have it that was
  not gone through yet ([files no list names](#files-no-list-names)), or its folder was not looked
  into here yet: then it is a file of the lost PC. A file whose last version no drive
  has, but an older one, gets that last version as its last one all the same, so that what is brought in its place is
  named as older. Either is named in the log.
- A file whose place another one had, so that it kept its own when an earlier copy was taken in
  (`held_here`), gets it once that one leaves; and one that is deleted there, in a root nobody looked into yet, leaves
  a place that a scan of another folder gave it by its contents. Else the file that belongs there would be said to be one to
  delete.
- Two contents that the two say are at one place on a drive: neither counts, and the drive is gone
  through again for what is there. That this one found its own not to be there says nothing against
  theirs, whenever it was: theirs is taken, and read first when something was there that was not right.
  Afterwards every copy on the drive is looked for by name and size.
- Copies, drives with what was found of them, stars and folders set to be
  encrypted: those of both. Settings and skip lists are this database's; a root
  that it did not have comes with its own.

`bd_take_in_drive` does so with every copy on a drive that knows more, for the
command line and the window. One that is damaged, or cannot be read while its
drive is there, is noted (`damaged_db_copies`) and passed over; the one before it
on the drive comes next, and `recover_lacks` keeps what may be missing. A copy
whose header is damaged is found at the end, by its date.

A warning that many files changed at once stands: what the other copy had
backed up before that is no part of it any more, all else still is. Only the very
same one, answered in the other copy, is answered here too, when no file of it changed
or went on this PC alone.

Not taken in: two copies with different master
keys (each set to encrypt after they parted), since what one sealed the other's key
does not open. That is said, and nothing is changed. When only the other has
a passphrase, this database gets it with its key.

`tests/r3_m4_twopcs.c` goes through random stories of two PCs and three
drives, in any order, and holds what comes out against the versions, copies and files
that each of them made.

### The newest news about a drive

Each of two copies that parted learns things of the drives that the other does not:
that a disk was found emptied, that the drive is well again, that it is lost, or was
found. Taken over one way only, a drive that was emptied goes on counting, or one that
is well stays given up; taken over each time, what was settled here comes back with
each exchange of two PCs. So one rule joins them (`src/drivenews.c`), in whichever
direction: of each thing what was seen or said last holds, and the drive itself,
plugged in, ends what was supposed of its disk before.

- **When.** A trigger on `media.standing` keeps when lost or broken, hit by ransomware,
  read errors, a doubt about the disk, and moved changed last, set or ended
  (`stood_lost:<drive>` and so on, in `settings`), whoever wrote it. Wiped has its own
  time, and each disk that looks like the drive has the day it was first met, at the end
  of its line in `alike_disks`. Where a database from before 0.29.1 has no time, the day
  the drive was last seen, or given up, stands in.
- **Look-alikes** are joined line by line, one for each disk: another one stays another
  one, and a question does not take back what was said. One met before the drive was
  seen, at either PC, is another disk.
- **Set up again** (the job `wiped`) at one of the two: what the drive held before is
  gone in the other as well, whatever its disk says of itself since, and the disk as it
  was read then is the drive's (`set_up_again`, before rows are matched by their disks).
- **A drive one of them did not know** when the other set up a disk: it may have been on
  that disk. Whoever knew both asked that then; else it is asked now, by the same table as
  for a disk plugged in ([a drive that is not where it was](#a-drive-that-is-not-where-it-was)),
  against the last readings of the two (`drives_held`). Surely that disk: the drive is
  wiped, also where the two volumes together are larger than the disk. It may be: its
  copies count once it was plugged in. So too when a drive that another PC set up is
  plugged in before anything is taken in (`connect_at`, by the day in its ID file).

A backup that has no file to copy still puts a copy of the database on the drive, and
that copy may be the only one that knows of a drive found emptied. So a copy has something
to bring in also when it knows of no new file, but taking it in would change how a drive
stands, or a copy was found gone or damaged there later than it was found good here
(`bd_drives_news`, asked by `bd_catalog_copy_lacks`). `tests/r19_drive_news.py` has each
case, with disks that tell a serial number, a dock's, or none.

### Files behind their last backup

On a new PC the files may come from the drive at hand and the database from
the one backed up last. What the first drive did not have is then neither
changed nor deleted by anyone. `src/behind.c`: a row of `nodes` says how a file
was backed up last, wherever that was. How the files of a root are on this PC
is not known from when the database was recovered (`bd_behind_begin`), or the
root pointed at another folder, until a scan went through the whole folder; the
setting `catch_up.<root>` says so meanwhile, no backup takes the root, and
nothing is said of its files (`bd_behind_unknown`), nor of those of a root
whose folder is not there.

What a scan finds in such a folder is kept apart by the job that found it:
`folder_looks` has the scans that read it, written with the first change each
makes. Only what those changed was found on this PC; what a take-in, a restore,
a catch-up or a recovery wrote never is. When a scan ends, each file it
changed is held against how it was before the first of them. One that is now an
older version, or missing, is not brought up to date yet: its row is again as it was backed up
last, and `nodes.unread` says `BD_UNREAD_OLDER` or `BD_UNREAD_MISSING`. That
goes by what is here alone, not by which versions have a copy: a database from
the start of a backup knows versions that never got one, and that says nothing
about the person. Only a file that is here in an older version, with no later one on a
drive, is taken as it is, and the log names it. Older
are the file's own earlier versions, and what a file that had this name before
had in it; contents known from any other file only are a change made here.
After a whole scan only the files marked are looked at so (`look_waits`); one
the user edits is a changed file like any other. A root now the folder above or
inside the one it was is left out of this. A scan that was killed is judged
when the database is opened next. No version that a drive has, or had, is ever
taken out of the database by any of this.

Files whose only copies plugged in are encrypted, while the passphrase was not
given, are counted (`bd_behind.need_passphrase`): the command line and the window
ask for it first, as for a restore, and `bd_catch_up` leaves them as they are
without it, with nothing put aside.

No backup copies such a file, nothing calls its copies missing, and
`bd_unseen` counts it, so no view says that all is well. `bd_catch_up`
restores the last versions into the root itself, the one thing that writes in
the person's own folders; where a folder was not gone through yet, the command line scans first. An older file is read (an earlier version of it, or of a file that had its name,
no link, open nowhere else: `bd_open_elsewhere`, a write lease on Linux, an
open that shares nothing on Windows) and renamed to `<name>.brodalf-older`,
which lasts before anything else is done. The restore gives the last version
the name, over nothing, once it is read back and flushed. Then the older one is
read again, and removed only if a copy of the same contents is read whole from
a drive plugged in now (`bd_read_back_somewhere`); else it stays, and the log
says why. What was not restored gets its older file back. So at every moment
what was there is there under one of two names, or was just read from a drive;
the scenario `catch-up` of `tests/crashfs/power_cut.py` cuts it everywhere.
What a stop left aside, or half written, the next run finishes; a scan in between
leaves the file put aside out. `catch_up.<root>` goes along when a root becomes part of a larger one. `bd_behind_keep` says that they
are right as they are, and the next scan counts them as changed and deleted.

A restore into a backup root's own folder (one root, all of them into the
folder they are in, or some files of one) notes the files it was asked for in
the table `restore_waits` and saves that before it writes the first one
(`restore_waits_note`). When it ends, however it ends, `bd_waits_settle` looks
where each belongs: one that is there waits no more, one that is not and that
a drive has, or that waited before, is marked `BD_UNREAD_MISSING`. After a restore that was killed the
next scan does that first. The scan leaves those not here yet, and the folders
they are in, as they are, and still finds every other file that was deleted. A
file stops waiting when a scan, a restore or `bd_catch_up` finds or puts it
there, or when the person says that it is gone (`bd_behind_keep`,
`bd_source_accept_gone`).

What is brought to a file that waits is what a restore gives: the last version,
or where no drive has that, the last one that a drive has (`BD_SQL_RESTORE_VERSION`; which was
last when goes by `versions.current_seq`, which is set again by the file's history after a scan
took an older one for its last). `bd_list_behind` says which (`bd_behind_last`) and lists those first.
Once the older one is there it is the file's version, as of an `edit` job; while a drive that was not gone
through may have the last one, the file goes on waiting for that instead.
What is here is never replaced by something older. One that no drive has in any version
(`bd_behind.no_copy`) waits, named, until it is put there or the person says that it is gone.

What a person has to settle, and not BRODALF, is in the table `parted`: a file
changed here from an older version than its last (`BD_PARTED_CONTENTS`, with the
last one's id), one that has an earlier name here (`BD_PARTED_NAME`; its older
contents are found at that name, and it is that file, not a new one), and one
deleted later that is here, or left under a name that its file no longer has (`BD_PARTED_DELETED`). Backups take them as they are.
`bd_catch_up` gives renamed files their last names, `bd_behind_beside` restores
the other version beside, and `bd_behind_keep` clears the marks; each goes by
itself once it no longer says anything. Names that wait for one another are
given in turn. A file deleted there gives way where a folder is to come: it is
put aside like an older version; one worked on here stays, and the folder waits.
Files so deleted, once they are gone here too, are no news, and do not count
when a scan asks whether a folder is still the root.
`tests/r2_h1_behind.c` tries it on random PCs. `tests/r5_q1_newpc.py` loses
random PCs with two or three drives and goes through recover, take-in,
root-move, scan, restore, catch-up and backup on the new one in random orders,
some killed: every file ends as the lost PC's last backup had it, nothing false
is said on the way, and the database knows every version that a drive holds. In
most of them the last backups before the loss are cut off, and the files must come
back that are whole on some drive, under a temp name too, else an older version that is; in some, part of
the files is on the new PC before the database is, or the lost PC's database was put back from an earlier copy
and went on as a line of its own. `tests/r7_u3_lines.py` recovers from any copy of the database on a drive,
of either of two lines and with the passphrase of then, and holds that no file comes back as a version which that
copy does not know. `tests/r7_u3_back.py` has the single cases.

## Copies wanted and full copies

The catalog's settings hold a target of N copies in M places (default 2 and
2). M is always N since 0.23.0 (critique U179): each copy that counts is on a
separate physical disk, which is a place of its own, so a smaller M asked for
nothing; `bd_target_get` gives M = N whatever an older catalog stored. For every live file in a root still backed up, the current version's
good copies are counted by distinct physical disk (drives marked lost or broken do
not count; "where it is kept" is only a note). A file is at risk when copies < N. Offline copies count: the target is about what exists, not what
is plugged in.

`bd_backup_sets` gives the progress toward each full copy: copy k is done
when every live file, as the last scan found it, has at least k good copies
that count. A new or changed file lowers every one until it is backed up
again. The GUI shows one bar per full copy, up to N.
`bd_backup_set_drives` names the drives each full copy is on, and how many
of its copies each has not read back yet; the window's bars and `sets` both
go by it. It takes a file's copies in one order of the drives for all
files, the drive that holds most files first, then the oldest, so a drive
that holds every file is a full copy of its own and a check does not move
its name to another bar (critique 0.21.0, 10; 0.26.0, 17). Copies count by
disk: of two drives on one physical disk (two partitions) only one copy is
taken, the one read back, else the oldest drive's, so a partition whose
disk already gave a file its copy is never named for a further full copy
(critique 0.22.0, 2).
Which disk a folder is on (`bd_drive_hw_read`, `drive_hw.c`) goes by the
folder as opened, not as written: `bd_volume_here` asks for the volume of
the open folder, which sees through subst letters and links. A network path
is a folder of this PC when a volume here has its serial number and either
the server named is this PC or the folder is found on it by its file ID,
with the same creation time and free space. A disk that is a virtual disk
file (`GetStorageDependencyInformation`) is taken for the disk of the volume
that holds the file, and so on down; on Linux, `/sys/dev/block` is followed
through LVM, LUKS and RAID (`slaves`) and loop devices (`backing_file`), and
a btrfs folder by the device it is mounted from. The volume's name and
serial number stay the drive's own. Not seen through: Storage Spaces (a
pool's disks), and, of a volume spread over disks, all but the first.
Tests that make their drives as image files on one disk set
`BRODALF_TEST_IMAGE_AS_DISK=1`, which takes each for a disk of its own.
`bd_media_info.same_disk_id` names the drive set up first on the same disk;
the window shows a drive set up after it as "Same disk as ..." in amber,
and `bd_media_same_disk` lets it ask before a second partition is set up.
Its Next backup tab takes `bd_backup_fit`'s `files_short` for such a drive
(and one on your files' own disk): none means a backup there adds no copy
that counts, said in place of "copies N files", with the button greyed
(critique 0.25.0, W5).

`bd_backup_fit` takes what `bd_backup_preview` found for one drive and
works out, in the order a backup copies, about how many of those files fit
in the room past the space kept free, and how many files short of the
target would get a copy there that counts (the drive counts and none of the
file's counting copies is on its disk). The window's verdict names the
drive that helps the most such files, then the one where most fits, and
says what fits when not all of it does; after a backup that ran out of
room it offers only a drive that helps (critique 0.22.0, 3 and 13).

`bd_list_pending` lists what the next backup would copy, for one drive (or
extra place) or, with no drive, every file short of the target, with its
copies and places, whether it is starred or in an encrypted folder. The
GUI's Next backup tab shows it with one column per full copy.

## Starred files and extra places

The `stars` table holds starred files and folders by backup root and path
(`''` is the whole root; a folder covers everything under it).
`bd_starred` says whether a path is starred itself (1) or through a folder
above it (2).

An extra place is a `media` row with `secondary = 1`
(`BD_MEDIA_SECONDARY`): a folder such as a Dropbox or OneDrive folder, a
network share or a folder on another disk (answer 54). `bd_place_add` sets
it up like a drive (`BRODALF/<catalog id>/BRODALF.media`, plain copies in
their folders, the catalog's own copy at the end of a backup) and refuses
a description that is too short to tell places apart: at least two words
and 10 characters, 9 of them not spaces. `limit_bytes` caps the space
starred files may use there (`bd_place_set_limit`); a file that would go
past it is counted as over the limit and waits. A place can be encrypted
like a drive. BRODALF talks to no cloud service (answer 13): the folder's
own app syncs it.

A backup to an extra place copies only starred files. Its copies restore
like any other, but they never count toward the copies wanted or the full
copies (`BD_SQL_COUNTS` leaves secondary media out), and no "which drive
would help" suggestion points at one. `bd_place_status_get` says, from the
catalog, how many starred files are there as they are now, what is
waiting, what would go past the limit and the space used. It counts the
waiting files in the order a backup copies them (files with no copy that
counts first, then smallest first), so what it says would go past the
limit is what a backup then leaves waiting (critique 0.22.0, 9).

## Compressing a drive

Optional, and only when the person asks (0.9.0, `src/compress.c`):
`bd_media_set_compression` turns Windows' own NTFS compression on or off
for `<drive>/BRODALF/<catalog uuid>` and every folder and file in it
(`FSCTL_SET_COMPRESSION`). The copies stay ordinary files any Windows PC
reads. NTFS sets the room of the whole file aside besides what it takes
for one that is written while it is compressed, and gives it back only when
the drive is plugged in again; writes fail for lack of it. So a backup
to a compressed folder writes each copy uncompressed and compresses it once
it is whole, when samples of it say that this saves room (`bd_data_packs`,
`bd_file_packs`), which keeps nothing aside. It walks the folder twice, once
to count for the progress bar, then to change and measure each file
(size on disk), and records a "compress" or "uncompress" job. A file
another program holds open is counted as failed and left as it was. It
is refused on an encrypted drive (sealed copies cannot be made smaller),
on exFAT or FAT32 (`bd_fs_can_compress`) and outside Windows; making an
encrypted drive's files whole again is allowed. `bd_media_compression`
says whether it can be and is on. Window: a drive's menu and the Local
backups tab; CLI: `brodalf-cli compress`.

Changing a file's compression rewrites its data on the drive, which a
power cut can tear. So the counting walk also clears the read-back time
(`last_full_check_ms`) of every copy whose file is to change, and the
catalog is saved before any is rewritten: each is then due for a check,
which reads it. Each file changed is flushed as it is changed, through
the handle that changed it (`bd_fs_set_compressed`: `FlushFileBuffers`
before it is closed, -2 when that fails), so a read-only copy, which
cannot be opened to write once its flag is back, is flushed too. One the
drive does not confirm is said and counted as failed (its copy is due for
a check already). A folder the drive does not flush (it says it does not
do that) is left to it: a folder holds no data. When BRODALF's own folder
on the drive cannot be changed or is not confirmed, it stops before any
copy is rewritten. When a file cannot be done and the drive is no longer
there (`bd_media_present`), it stops with `BD_ERR_DRIVE_GONE`. The drive's
ID file is left as it is (tiny, and torn the drive could not be told). A
flush for each file costs more than one for a group on a drive of many
small files; it is the only flush that reaches a read-only copy.

## Several drives at once

`bd_backup` backs up to one drive. `bd_backup_many` (up to 16 connected
drives or extra places) reads each file once and writes it to every drive
that needs it at the same time (`bd_hash_copy_multi`, with one writer
thread per drive for a big file); each drive gets the
same rules as `bd_backup` (space kept free, never overwriting, the
catalog's copy at the end) and its own stats. A drive that fails to write
a file does not stop the others. It loads the PC more while it runs (the
USB bus, memory and processor are shared) and goes at the pace of the
slowest drive, so the app uses it only when "parallel_copies" is on
(answer 86); otherwise "Back up to every plugged-in drive" calls
`bd_backup` for one drive after another, stopping on Stop or a passphrase
error. The command line does the same with `backup <catalog> <drive>...`,
and `--parallel` turns it on for one run.

## Deleted files

A file removed from its backup root keeps its node (`deleted<>0`), its past
and its versions and copies.
Nothing is dropped from the database without the user's say (answer 17).
After a scan the GUI says how many files went since the user last looked
(`nodes.deleted_ack=0`) and offers the deleted-files list, where the user
can keep tracking them (`bd_deleted_ack`) or forget them
(`bd_deleted_forget`, which removes them from the database only; their
copies stay on the drives). A file that comes back clears its mark.
`bd_list_deleted` lists them with the drives that hold them. Restoring with
`deleted_only` brings back only deleted files, each as it was last seen: from
its own copy, or from another file's with the same contents (`same_as`, which
the list names too). One with no good copy is counted and named as in any
restore; only one a skip rule leaves out is not.

A scan takes a file for unchanged when its size, modified time and change
time (`nodes.ctime_ns`) are those it had when it was read. A change time that
is not known on one side only means "read it", never "unchanged": so a root
that was moved, or whose disk has another letter, keeps its change times and
is not read again, and a copy of it is read once. `BD_CTIME_READ_AGAIN` there
has the next scan read the file whatever else it finds: files of which an
older version is or was here (`behind.c`, `takein.c`), and on FAT and exFAT
those read within two seconds of their modified time.

With no change time on either side (FAT, exFAT, some shares) size and modified
time prove nothing, so such files are read again in turns (`turns_plan`).
`ctime_ns` holds when a file was last read there, as a number below -1 (minus
the milliseconds). Each scan reads what 30 days (`TURN_DAYS`) of scans at the pace since the last one
need, the longest unread first: at least 256 MB and at most a quarter of the
root, a file counted as 256 KB more than its size for the opening; and 64 MB
more of files in folders where something changed lately. Containers and
virtual disks are read by every scan (`is_container`: by name, else from 128
KB on by a header, a boot mark, or contents that look random and are no
packed format known). A file found changed this way is a new version like any
other and is listed in `temp.same_date` (`bd_list_same_date`): it was edited by
a program that keeps the date, or the disk damaged it, and both contents stay
restorable. How many were taken by size and date alone is `files_by_date`
(`bd_source_by_date` for a root).

A bit-rot scan (`bd_scan_ex` with `bitrot`) also reads files whose size and
time did not change. One whose hash changed anyway is not taken as a new
version; it is listed in `damaged_files` (`bd_list_damaged`) for the user to
restore from a drive or accept as changed on purpose (`bd_damaged_accept`).
Unless a program is changing it: its size or times moved since the walk, or a
program has it open to write (`bd_open_to_write_elsewhere`); then it is a
changed file like any other. Where no change time is known (FAT, exFAT) there
is nothing to say that no program wrote it, so it is a new version, named as
above.
Those it could not read are in `temp.bitrot_unread` (`bd_list_bitrot_unread`).
A backup that reads other contents than the catalog has from a file whose
size and dates are still those of the last scan does not call it in use by a
program: it says the file is probably damaged on the PC and counts it in
`files_damaged` (critique 0.26.0, 14).

A backup root can be stopped (`bd_source_set_active`, `sources.active`): it
is not scanned or backed up and its files do not count toward the full
copies, but they stay in the database and their copies restore.

## Drive hardware

A disk with no serial number has another volume once it was formatted. Where the
partition table's ID says that it is the same disk (`bd_disk_formatted`), and a copy
of the database on it, one that this database does not hold, read the drive on it as
it is now (its `media_hardware`, `bd_disk_read_by`), the drive was set up again there
and nothing is in doubt. A copy that wants its passphrase settles it as it is taken in
(`disk_settled`). That such a copy knows the disk says nothing more: the disk the
drive was on here may be another one, with files of its own, so its row is kept
like any other's (below), and the drive counts after a check.

`media.location` holds the optional "where it is kept" text, a note only:
it does not change how places are counted. How a drive stands is one number,
`media.standing`, bits that can hold at once (`BD_STAND_...`,
`src/disks.h`): lost, broken, looks wiped, its ID on two disks at once (the
first one it was on stays in `doubt_other` and stays the one used while both
are plugged in), on another disk than before, an older copy of itself,
failing, failed the drive test, hit by ransomware, its BRODALF folder moved,
likely wiped, told apart from the disk that looked like it, maybe wiped (which counts; "A drive that is not where it was").
Only
`src/disks.c` says what they mean: `bd_drive_counts` in C, and for SQL the
functions `drive_counts`, `drive_gone`, `drive_uncounted`, `drive_doubt`,
`drive_lost_why`, `drive_wiped`, `drive_moved` over it. `BD_SQL_COUNTS` and
`BD_SQL_USABLE` (`src/internal.h`) and the view `temp.same_disk` (drives on
the disk of a backup root) ask those as they are read, so
nothing is kept twice. `bd_media_split` makes the copy a drive of its own: its ID
file is renamed to `BRODALF.media.copied`, a new one written, and the
records of the other drive's copies that are on it too (name and size) are
given to it as `missing`, so a check or the next backup counts each once it
read back right. The disk the drive was on before, or is on as well, goes on as
the drive, with what was recorded on that disk. It counts again at once when only its disk is
the one read last time, else after a check. The ID file of each connected
drive is read again (`bd_media_look_all`) before and after every job, at
the end of a scan, when the window is activated and once a minute while it
is in front, never from the list of what was plugged in; a drive that is
not itself any more is disconnected and, where its disk is still there,
noted as wiped (`bd_media_note_wiped`: no folder of this catalog, or one
with none of the drive's copies). A job that loses a drive asks the
same (`bd_media_look`, `bd_fail_drive_gone`), so it says "looks wiped" and
"set it up again", not "plug it in again", when the drive was formatted.
The window also looks at its drives as soon as a running job says that one
stopped answering (`WM_APP_LOOK`), so the header, the list and the details
under Local backups say it is not plugged in while the job goes on.
Found wiped is said
before any doubt, which holds again if the drive turns up. `media_hardware`
holds the last reading of each drive, taken whenever it is plugged in
(`src/drive_hw.c`): on Windows the volume is mapped to its physical disk
(`IOCTL_STORAGE_GET_DEVICE_NUMBER`), then `IOCTL_STORAGE_QUERY_PROPERTY` gives
vendor, model, firmware, serial and bus; `IOCTL_DISK_GET_DRIVE_GEOMETRY_EX`
the size; the temperature property (`StorageDeviceTemperatureProperty`, 52)
the temperature; `IOCTL_STORAGE_PREDICT_FAILURE` the failure prediction and,
for ATA and SATA disks only, the ATA SMART attribute table (ids 5, 9, 12,
190/194, 197, 198, 231; other buses put something else in those bytes); for
NVMe disks only the NVMe health log page through the protocol-specific query; and, as a fallback that needs
administrator rights, `SMART_RCV_DRIVE_DATA`. Health is "failing" when the
drive predicts failure, "warning" with any reallocated, pending or
unreadable sectors, NVMe critical-warning bits or 100% wear, else "good".
The write-cache property (`StorageDeviceWriteCacheProperty`, 4) is read
too: a drive that says its write cache is on and that it cannot write it
out on request (`FlushCacheSupported` false) is warned of in the log when
it is set up or plugged in, since a power cut or pulling it out right
after a backup can lose its last copies. That reading is not kept in the
database (`bd_drive_hw.cache_no_flush`).
On Linux the volume serial is the file system's UUID, found by matching the
folder's device number against `/dev/disk/by-uuid` (critique 0.21.0, 16), so
two folders on one file system count as one disk as they do on Windows;
model and serial come from `/sys/dev/block`. With no such list (no udev),
two folders on one block device (the same device number in
`/sys/dev/block`) count as one disk too (critique 0.25.0, 28); a folder on
none (tmpfs, overlay) has no identity, as before.
The drive's identity stays the `BRODALF.media` UUID; a serial number that
changes under the same UUID is logged.

### The other disks of a drive

A drive that was copied whole to another disk (cloned, put back from an image,
its folder copied by hand) has its ID on both. Only one of them is the drive:
the one it is plugged in as, with the row of `media` that has its name and
settings. What was recorded on the other is kept in a row of its own
(`src/otherdisk.c`): `secondary` 2 (`BD_OTHER_DISK`), as `uuid` the drive's ID, a
`~` and a number made of what the disk says of itself, as name the drive's with
"(other disk)", and its own `copies`, hardware reading, notes and settings.
`BD_SQL_OTHER_DISK` joins the two.

- **It turns up on another disk** (`note_disk`): what is recorded of the drive
  goes to such a row before anything is looked for on the new disk
  (`bd_other_disk_keep`). If the disk that turned up has a row already, the two
  rows change places in what they record, only the copies that differ being
  written. So the drive's row always describes the disk it is on now.
- **It is an older copy of itself**, or in another USB case than before
  (`BD_DISK_CASE`: a sector copy reads the same): kept too, marked
  `BD_STAND_MAYBE_OTHER`, as it may be one disk. The end of a check of every copy
  drops the row if it has nothing that the drive lacks
  (`bd_other_disks_settle`), and the lists leave it out until then. When a look
  finds that the disk is another one it knows (alike disks, told apart by the
  newest copy of the database on them), it starts again: what it had missed by then
  was the other's (`look_at`).
- **The ID is on two disks plugged in at once**: the one that is not taken for the
  drive is connected as the other disk (`bd_other_disk_beside`). Which one is the
  drive goes by the last time, unless the command names a folder: then it is that
  one (`bd_media_stay`); with both folders named it is told as ever. A disk that was never the drive (`BD_STAND_PARTLY`) gets
  only the copies that the drive has no good one of, looked for by name and size
  where the drive, or another of its disks, had them. The same is looked for when
  the drive itself is on a disk not seen before; and where that disk was another
  drive's, whose folder this one's was copied over, so are that one's copies.
- **No serial number says which disk it is**, or another one than last time while all
  else is the same: it is taken for the same disk, unless it has copies that only
  another of its disks is on record for, or, with the other serial number, that were
  gone from it before (`bd_other_disk_tells`). A serial number that one of its other
  disks has is that disk's (`bd_other_disk_known`).
- **Every copy on the drive was checked**: what it lacks and another of its disks
  has was that one's, no copy that this one lost: it leaves the drive's list
  (`bd_other_disks_settle`).
- **Another copy of the database is taken in**: its rows are matched with those here
  by disk, not by ID (`bd_other_disks_join`). A doubt it has of a disk (`BD_STAND_DOUBT`)
  comes along: the disk does not count here either until a check.
- **Its disk is found without its copies**: it is wiped only when the disk is told from
  the drive's own (`other_disk_look`, drivefind.c). Of two that say the same, as an image
  and its original do, either may be the one that was found.

For all that asks where a copy is, such a row is a drive like any other: plugged in
or not, with a place, a state, a name to plug in. It never counts
(`uncounted` 9), nothing is written to it, and the lists of drives leave it out;
`bd_list_other_disks` gives them, with how many versions no drive has. A restore
reads from it after the drives that count, each copy against its checksum. On a
disk that was only seen beside, it also tries the places of copies that are
recorded elsewhere (`FIND_COPY_SQL`). Two disks with one ID are two copies only
once one of them was made a drive of its own (`bd_media_split`). That one's copies
count once each was read back; until then one of a deleted file or an older version
that no other drive has is on record as being there, not as gone
(`bd_given_copies_told`, asked for at each scan too).

A file whose only good copy is on such a disk is not called gone:
`bd_deleted_info.other_disk_only`, `only_on_another_disk_of_a_drive` in JSON. The
lists name the disk, say to keep it, and do not suggest to forget the file.
That it can go is said only when that is certain (What is said to be gone). A
person who no longer has the disk marks it lost (`drive-lost "NAME (other disk)"`,
or the button in the window's warning); plugged in, it is found. One found wiped
gives nothing back any more. A backup to a drive in doubt ends with 2 and does not
say that a copy of every file is on record there.

`tests/r13_c1_clones.py` has each case, `tests/r13_c1_stories.py` random ones, with
what is said held against the bytes on all disks.

### What is said to be gone

"No good copy left" makes a person forget a file, and "what is on it is on your
drives too" makes them erase a disk. Both are said only when nothing speaks against
it (`src/gone.c`); else what is not known is said, and what to do.

- **`media.known`**, asked of another disk of a drive (`bd_other_disk_can_go`): as it was
  plugged in here last, no copy of the database on it was unknown here, nothing on
  it was in no list, and it was in no doubt (`bd_disk_note_known`). It is taken back
  for every disk that is not plugged in when another copy of the database is met or
  taken in, and for all in a recovery (`bd_disks_unknown`): whoever has that copy
  may have used the disk. No clock is asked. A disk that was only seen beside the
  drive (`BD_STAND_PARTLY`) never is. With it, each version recorded there must have
  a good copy on a drive that counts, on another disk (`only_there`, `not_counted`),
  and no other drive may be on the disk (`also`).
- **`gone_versions`**: the older versions, and those of deleted files, that no usable
  drive has a good copy of, each with a number that goes up as they come
  (`bd_gone_note`, from the kinds of `src/facts.c`, so it costs nothing where there are
  none). `media.gone_looked` is the number up to which a drive was gone through
  for files that no list names (`src/unlisted.c`). A drive that is behind is gone
  through as it is plugged in; until all were, `bd_gone_places` names those left,
  for one file or for any.
- **`media.strays`**: how many files a drive's folders list that no list here names, as
  it was last gone through. A look that lists the folders (drivelook.c) and finds
  more has the drive gone through again. So has the end of each check.

Going through a drive for these is lighter than for one that is due
(`unlisted_due`): copies marked missing are read only if they are of such a version,
and so are files at the place of a damaged copy, as another version may have been
copied over it. On another disk of a drive no file gets another name. Copies
that are there under other names or in renamed folders are found by their contents,
and count again where they are; `beside_moved` then has nothing to advise. Files of
one size are told apart by the start of their checksum in memory (`ver.sum`).

`tests/r14_d1_certain.py` has each case; in `tests/r14_d1_stories.py` two PCs use one set
of drives, PCs are lost, drives are copied onto each other, and disks are erased on
the program's word.

### Which disk a drive is on

A physical disk is a row of `disks`; `media.disk_id` and `sources.disk_id`
point at it, and two of them are on one disk when those are equal.
`bd_disk_resolve` (`src/disks.c`) is the only place that sets them, when a
drive is connected and at each scan that finds a root (a root held back
because its files are gone keeps its disk). It goes by the first of these
that tells:

1. The device each is on now (`bd_drive_hw.disk_now`), against every other
   drive whose ID file reads and every root there: one device is one disk,
   and the rows of all on it are merged; two devices are two disks, and if
   they had one row, or have one number, they are told apart for good
   (`disks.twin`: that number tells neither from now on).
2. The row it is on, while its disk reads as at its last reading. Set up again on a
   formatted disk (`--wiped`), a drive alone on its row stays there too, unless the disk
   has another maker's number or size, or the numbers of another drive's disk
   (`bd_disk_read_anew`): what told it from the disks that look like it was not formatted
   away.
3. The serial number with model and size, unless several disks were seen to
   have it. A drive set up as a new one on a disk with the number of another drive's
   is on another disk when the two cannot be one side by side (`bd_disk_apart`): two
   partition tables or, where those are not told, volumes too big for one disk or a
   disk with a single partition. The two are told apart for good (`disks.twin`).
4. The partition table's ID (`bd_drive_hw.disk_id`: the MBR disk signature or
   GPT disk GUID from `IOCTL_DISK_GET_DRIVE_LAYOUT_EX`, udev's
   `ID_PART_TABLE_UUID` on Linux) with the size, which may differ by a
   thousandth, 64 MB at most, as a USB case keeps or rounds it.
5. The volume's serial number (`disks.sure` 0 when nothing else says so).
6. A new row.

How doubtful pairs are decided (`tests/test_disks.c` has them all, each
alone and together, in either order):

| Read one after the other | Decided | Said |
|---|---|---|
| one table ID, no serial number: partitions, or a sector copy | one | same disk as |
| one volume number and nothing else | one | shares a volume serial number |
| one serial number, model and size, two table IDs: two disks in one dock, or one re-partitioned | two, as the second was set up as a new drive | |
| one serial number, model and size, no table ID: two disks in one dock, or two partitions | one, until both are plugged in | same disk as |
| one table ID, two serial numbers: one disk in two cases, or a clone set up as a new drive | two (`disks.maybe`) | may be on the same disk; `need` and `at-risk` end with 2 |
| nothing that tells | two | cannot be told apart unless plugged in together |

A drive whose own reading changed: with another serial number but the same
table ID or volume number, size and nothing against it, it is in another USB
case (or is a sector copy, which holds the same) and counts, unless the
files copied last are missing on it (`bd_note_older_disk`). Any other number
that changed (size; volume or table ID with no serial number to go by; both of
them with the same serial number: its files on another disk in one dock) is
another disk: it stops counting until a check.

Only the identity of a root's disk is read (`bd_drive_hw_identity`: no health
data). A disk that says its serial number is read once per volume while the
catalog is open; a volume that is not as it was then (another disk at the
same drive letter: its mount point, GUID or serial number differ) is read
again, and one that says none at each scan. A drive set up
again (`--wiped`, `--same`) keeps when (`media.setup_ms`, the new ID file's
`created_ms`): an ID file written before is an old one and is never taken
for the drive.

## Encryption

Optional and off unless chosen (answer 78), and it encrypts file contents:
names and folders stay readable so a drive can still be browsed (Phawx's
call, 2026-09-28), unless the drive hides names (answer 79, built in
0.9.0, an option and off unless chosen).
Built on [Monocypher](https://monocypher.org) 4.0.2, two vendored files.
There are four kinds, each on its own: an encrypted drive or extra place,
encrypted folders (since 0.8.0), the `.brodalf` file, and the database
copies on an encrypted drive.

- A catalog can have one passphrase. It protects a random 32-byte master key:
  Argon2id (64 MiB, 3 passes) turns the passphrase into a key that wraps the
  master key with XChaCha20-Poly1305. The wrapped key (the 96-byte "key
  block": salt, cost, nonce, MAC, wrapped key) is in the header of the
  database file. A wrong
  passphrase fails to unwrap. Changing the passphrase rewraps the same master
  key, so nothing on the drives needs rewriting.
- A drive set up as encrypted (`media.encrypted`, and `encrypted=1` in
  `BRODALF.media`) stores every copy as `<name>.bdenc`. Older versions in
  `.versions` become `<stem>.v<N><ext>.bdenc`. This can't be changed later.
- An encrypted file is a 40-byte header (`BRDLFENC`, version, chunk size,
  random 24-byte nonce), then 64 KiB chunks, each with a 16-byte MAC. Every
  chunk is authenticated with the header and a "last chunk" flag, and the
  stream rekeys after each chunk, so tampering, reordering and truncation all
  show up as a damaged copy.
- Encrypted folders (0.8.0): the `encrypt_paths` table holds files and
  folders, by backup root and path, whose copies are sealed on every drive
  and extra place, plain ones included (`bd_encrypt_path_set`,
  `bd_encrypt_marked`). Each copy records whether it is sealed in
  `copies.encrypted`; a sealed copy on a plain drive is `<name>.bdenc`
  like one on an encrypted drive. Copies written before a folder was
  chosen stay plain, since nothing on a drive is overwritten; new copies
  and new versions are sealed. A file moved or renamed into a chosen folder
  after it was chosen (its place is from a job after `encrypt_paths.after_job`)
  gets a sealed copy whatever the age of its plain one
  (`SQL_PLAIN_NOT_ENOUGH`). Taking a folder off the list makes the next
  new copies plain. A backup that would seal a copy needs the passphrase.
- Hidden names (0.9.0, `src/names.c`): an encrypted drive or extra place
  set up with `BD_MEDIA_HIDE_NAMES` (`media.hide_names`, and
  `hide_names=1` in `BRODALF.media`) stores every path under
  `BRODALF/<catalog uuid>/` with each part replaced by 24 base32
  characters: the first 15 bytes of BLAKE3 keyed by a drive key, over the
  hidden path of the folder above, a 0 byte and the real name. The drive
  key is BLAKE3 keyed by the master key over "BRODALF hidden names v1" and
  the drive's UUID, so two drives never share names, and a file always
  gets the same name, which is how a backup finds what is already there. A
  file keeps `.bdenc` at the end. The real names stay in the catalog, whose copy
  on the drive is encrypted. Only an encrypted drive can hide names, and
  it is fixed when the drive is set up. Check and backup messages show the
  real names.
- What it costs (answer 77): `bd_crypto_speed` measures once, for about a
  quarter of a second, how many bytes a second this PC seals, and
  remembers it. `bd_encrypt_cost_text` turns that into a few sentences for
  a given size: sealing overlaps the write, so against a typical USB hard
  drive (taken as 120 MB/s) a backup takes about as long as before unless
  the PC seals slower than that, in which case it says how much it adds;
  checking and restoring decrypt at about the same speed; sealed copies
  take about 0.1% more space. `bd_encrypt_stats_get` gives the files and
  bytes chosen, sealed and plain copies of them, files with no sealed copy
  yet and the encrypted drives in use. The GUI shows both on the
  Encryption tab, for everything and per folder.
- Hashes in the catalog are always of the plaintext, so a copy on an
  encrypted drive and one on a plain drive are the same version.
- The key is needed to write, check or restore an encrypted copy, not to
  see it in the tree.
- The `.brodalf` file can be encrypted too: every page and every frame of the
  log is sealed (see [the file in place](#the-file-as-a-database-in-place)).
  Turning that on or off writes the file anew and swaps it in one step, so a
  cut leaves the one or the other whole. The database copy on an encrypted
  drive is always written encrypted.
- The master key, salts and nonces come from the system's random source
  (BCryptGenRandom, getrandom). If it fails, nothing is made or written: no
  key block is stored, the old one stays, a sealed copy or catalog file is
  not started, so a predictable key or a repeated nonce can never happen.
- A key block's Argon2 settings are checked before any work: memory 8 MiB
  to 1 GiB and 1 to 16 passes (BRODALF writes 64 MiB and 3; it always uses
  one lane, which the block does not store). Anything else is refused as a
  damaged catalog instead of trying to allocate 4 GiB or run for hours.
- A recovery key is a second way to unlock: 30 characters from
  `23456789ABCDEFGHJKLMNPQRSTUVWXYZ` (no 0, 1, I or O; 150 bits) in groups of
  five, made only when asked for (the recovery sheet). A plain database file
  never keeps it, so there it is shown once; while the database file itself
  is encrypted, the key is kept in it too, sealed with the encryption key, and
  `sheet` (or the window app's recovery sheet) prints it again on a new sheet
  once the database is unlocked. Turning the file's encryption off takes the
  kept key out, which the CLI and the GUI say. It wraps
  the same master key the same way as the passphrase (Argon2id with its own
  salt, then XChaCha20-Poly1305); the block is in the
  header beside the passphrase's, so it opens a database copy when the
  passphrase is lost.
  Typed keys ignore case, dashes and spaces. A new recovery key replaces the
  old one; changing the passphrase keeps it.
- `bd_media_opens_with_earlier`: whether what is encrypted on a drive opens
  only with an earlier passphrase, by the key block in its newest catalog
  copy, as read there or as noted when it was put there. Nothing marks it, so a change cut short or refused by a
  drive shows too. `bd_media_status` carries it to every view of a drive,
  and the same of the recovery key (`opens_with_old_key`): until its next
  backup the sheet from before is needed for that drive.
- A new passphrase or recovery key writes only the two key blocks, in one
  header that counts whole or not at all; when it cannot be written, the
  earlier ones still hold, in the file and in memory. Before a new recovery
  key's block is written, `recovery_key_unshown` notes the start of it, and
  the note goes once the key was shown or is on its sheet: after a cut in
  between, `sheet` and `recovery-key` say that this key was never shown.

## Recovery sheet

`bd_write_recovery_sheet` writes one self-contained HTML page (no scripts,
images or links; every catalog string HTML-escaped): what to do when the catalog file is lost,
each drive with where it is kept, size, free space as last seen, the
backup roots it holds current versions of with file counts and sizes,
and its last backup (from `jobs`), the backup roots, and the recovery
key when one was just made. The passphrase is never written. It is
written whole to `<file>.brodalf-tmp` (or `<file>.1.brodalf-tmp` and on,
never over a file already there), flushed and only then renamed over the
file chosen, so a cut leaves the old file or nothing, never half a sheet;
a new key is kept in the catalog only once its sheet is in place. The GUI saves
it where the user chooses, opens it in the browser for printing and says to
delete the file afterwards; making a key also puts a new database copy
on every plugged-in drive so they know the new key. Before a sheet with a
key is written, `bd_key_sheet_risk` says whether the file, taken as the
one it names (made full, links and another drive letter on the way
followed), is inside a backup root, on a backup drive or in an extra
place; the GUI and the CLI ask about it, and the CLI's `--yes` never
answers it (only `--key-in-backups` does).

## GUI

Native Win32 in `gui/main.c`, with comctl32 v6 and a DPI-aware manifest.

- Menus (answer 152: standard menus, and tabs for the rest): File (new,
  open, recover the database, recovery sheet, CSV export, exit), View (the
  six tabs as radio items, status of every drive, files short of your
  copies, largest, deleted, damaged and in-use files, what
  restores left alone, refresh), Tools (add a backup root, scan, bit-rot
  scan, change where a root is, back up, back up to every plugged-in drive,
  check a drive, restore, restore deleted files, set up a disk, add an
  extra place, star, encrypt, a submenu of every drive and extra place with
  its own submenu, settings) and Help (log, reports, about). The drives
  submenu is filled on `WM_INITMENUPOPUP`. File is greyed out while a job
  runs; Tools without a database or while a job runs; View and Help never,
  though View's lists are greyed without a database or during a job.
  Right-click menus on the tree (Explorer, restore, star, encrypt; for a
  root: stop or back up again, its skip list, where it is) and on the
  versions list (restore this version, open its copy in Explorer).
- Tabs (0.8.0): a tab control below the buttons and full-copy bars, with
  one page window per tab (class `BrodalfPage`, `WS_EX_CONTROLPARENT`). A
  page forwards `WM_COMMAND`,
  `WM_NOTIFY` and `WM_CONTEXTMENU` to the main window. The last tab shown
  is kept in `HKCU\Software\BRODALF\LastTab`. Pages are filled from the
  catalog only when no job runs (the catalog belongs to the worker then)
  and are marked stale when a job ends, a database opens or closes, or the
  selection changes. A page not filled yet for this database while a job
  runs is covered by a line that says so (`page_waits`), so its empty lists
  are not taken for "nothing is encrypted"; one filled before keeps what it
  showed. Their buttons are greyed without a database and
  during a job, like the main buttons.
- Laying out: `layout` places the window's parts, `layout_pages` each
  page's. They move controls only with `put_at` and `put_shown`, between
  `place_begin` and `place_end` (and not at all between `hold_begin` and
  `hold_end`, around the start and the end of a job): the moves copy no pixels and paint
  nothing, and `place_end` then paints what holds them at once, whole.
  While that lasts (some 20 ms), a picture of the window as it was lies
  over it (`curtain_down`), so that no screen shows half of each. A
  plain `MoveWindow` copies a control's pixels to its new place while the
  rest waits for the next idle moment, which left pieces of the old layout
  on the screen for as long as the end of a job kept the window busy. A
  page lower than `page_min_height` (its lists at three rows, its texts
  folded) gets a scroll bar, and the keyboard brings the control it moves
  to into sight.
- The headline (`header_refresh`) is one sentence, a line under it and one
  button. The button does what the sentence says, nothing the sentence warns
  of is a click away, and a step only hands can do (plug in, unplug by hand)
  has no button of another kind. A long sentence takes two lines, so that what
  to do is never cut off. The first state that holds is shown:

  | The sentence | The button |
  | --- | --- |
  | No database is open | none: the start page has Open and New |
  | Reading where your files stand... | none |
  | Nothing to back up yet | Add a folder to back up... |
  | *X* looks hit by ransomware: unplug it / your backup drives now | Unplug *X* / the backup drives |
  | *root* may have been hit by ransomware: unplug your backup drives now | the same |
  | the same two, no drive plugged in: clean this PC first | This PC is clean... |
  | No backup drive yet | Set up a drive... |
  | BRODALF could not tell how many copies your files have | Scan now (works them out again) |
  | Files on *X* were replaced: check every copy on it | Check every copy |
  | Files on *X* were replaced: set it up again (none of its copies is right) | Set it up again... |
  | The files of *root* were replaced: restore it into a new folder | Restore it... |
  | The files of *root* were replaced: say where they are now (no drive has any) | Where is it now?... |
  | Many files changed since the last backup: look at them first | Review the changed files... |
  | The restore of *root* is not finished: continue it | Continue the restore... |
  | Many files had changed on your drives: say what is right (files here wait for a change that came from there) | Look at them... |
  | N files on this PC are not brought up to date yet | Bring them up to date... |
  | N backup roots are not scanned yet | Scan now |
  | No files found yet | Scan now |
  | N files are not read yet, so they are not backed up | Scan now |
  | N files could not be read (close the program or give the permission, then scan) | Scan now |
  | N files are online-only (keep them on this device, then scan) | Scan now |
  | *X* has / may have up to N files newer than here | Bring in what it knows |
  | N folders could not be looked into (give the permission, then scan) | Scan now |
  | N backup roots are left out of backups | Restore it or say where it is... / Where is it now?...; Scan now when it is there again |
  | Plug in *X* and *Y* at once to be sure of your copies | none: it is done by hand |
  | Every file known at the last scan has N copies (that scan is over an hour old) | Scan now |
  | Every file has N copies, as of the scan at T | none; Check *X* when copies on it were never read back |
  | ... is encrypted and there is no recovery key yet | Make the recovery sheet... |
  | N files have no copy / not N copies yet, and the line under it: | |
  | - A backup to *X* copies N files | Back up to *X* |
  | - They are in *root*, left out of backups | as for a root left out |
  | - No drive can take them as things are (not read, online-only) | Scan now |
  | - BRODALF's folder on *X* was moved: where it is, where it belongs | Put it back... |
  | - *X* looks wiped, or may be. Set it up again | Set it up again... |
  | - The test data on *X* waits to be read back | Read back the test data |
  | - Files on *X* were replaced; plug it in, then check it | none until it is plugged in |
  | - *X* would help, but its copies do not count until checked | Check every copy; none until it is plugged in |
  | - Nothing more fits on *X*. Plug in *Y*: it has room | Which drive to plug in... |
  | - Nothing fits on *X*, as more is kept free than this database needs | Keep less free... |
  | - Nothing fits on *X*. Set up a bigger drive | Set up a bigger drive... |
  | - Their only copies are on a drive that does not count | Set up a drive... |
  | - None of your drives would add a copy | Set up another drive... |
  | - Your backup drives are not plugged in / have them already. Plug in one | Which drive to plug in... |

  A warning bar never repeats the headline's button. A new state gets a row
  here.
- The Files list is virtual (`LVS_OWNERDATA`): it holds a reference per row
  and makes text, colour and tooltip as a row is shown, so a folder of 50,000
  files opens in under half a second.
- Dialogs: every dialog procedure calls `theme_dialog` first, which
  translates it, themes it and, as it is first shown, makes it fit
  (`dialog_fit`): cut-off text gets its room, then, if the dialog is larger
  than the monitor's work area, it is narrowed, its lists give up rows, and
  what is still too tall scrolls, with the bottom row of buttons always in
  sight. The same again when the monitor or its scaling changes.
- The keyboard: Tab goes through the buttons along the top, the header, the
  warnings, the tabs and the page, the job panel and the log (`tab_move`).
  Links and closing crosses are owner-drawn buttons (`draw_link_button`),
  not painted text, so that Tab and screen readers reach them.
  - Files: the tree, search, results and detail panel, with
    buttons for the database's lists and tools. Starred and encrypted
    entries show "★ starred" and "[encrypted]" after their names.
  - Next backup: a drive, an extra place or any drive in a combo box, a
    summary line, and `bd_list_pending` as a table with a column per full
    copy (answer 93), plus starred and encrypted columns.
  - Local backups: every drive with size, free, BRODALF's copies, other
    files, kept free, health, temperature, hours on, wear, oldest
    read-back, copies and problems (answer 66), and buttons for every
    drive action, plus the "parallel_copies" tick box.
  - Starred files and extra places: the stars, the extra places with
    their status, and the "Extra place for starred files" dialog
    (description, limit, encrypt), which refuses a description that is
    too short.
  - Encryption: passphrase, forgetting it, recovery key and sheet, an
    encrypted drive, the database file, and the encrypted folders with
    what each costs in time; plain copies of those left on drives are said
    in amber above them (`bd_encrypt_plain_media`), and for one file or
    folder in its details (`bd_encrypt_plain_media_in`).
  - Restore: restore what is selected, everything, deleted files, carry on
    a restore that waits for drives, the plan, and the files
    restores left alone beside the backed-up size and time (answer 116).
- "Back up" offers every plugged-in drive and, with two or more, "All N of
  them", which calls `bd_backup_many` with "parallel_copies" on and
  `bd_backup` drive by drive otherwise, then one log line per drive.
- Beside the buttons, one line per plugged-in drive says what a backup to
  it would copy and how the extra places stand. Under them, one bar per
  full copy; under the tabs, the job bar with Stop and its counts, the file
  bar, then the log.
- Startup: the last database, another one, a new one or recovery. The last
  database is kept in `%LOCALAPPDATA%\BRODALF\last-database.txt`
  (`bd_last_database`, since 0.9.0) and still in
  `HKCU\Software\BRODALF\LastCatalog`, where 0.8.0 and older look; the
  file wins. With no database open only Open database and New database
  (and File's recovery) work; every other button, the tab pages and Tools
  are greyed out. A path on the command line opens directly. A database
  open in another BRODALF window is refused with a message naming it.
- Appearance (0.9.0): View > Appearance is like Windows (its app mode,
  `AppsUseLightTheme`), Light or Dark, kept in
  `HKCU\Software\BRODALF\Appearance` (0, 1, 2). Dark uses the
  undocumented uxtheme exports that Explorer uses (ordinals 133, 135, 136,
  looked up at run time and skipped when absent), `DwmSetWindowAttribute`
  for the title bar, the `DarkMode_Explorer`/`DarkMode_CFD`/
  `DarkMode_ItemsView` themes for the common controls, and BRODALF's own
  colours for dialogs, static text, tabs and the status bar. Message boxes
  and the common question dialogs stay light. High contrast always uses
  the system's colours, and a change of the Windows setting applies while
  BRODALF runs.
- Languages (0.9.0): every piece of text the window shows goes through
  `T(L"...")`, `TN(n, L"one", L"many")` for text with a count, or `N_()` in
  a table whose entries get `T()` where they are shown. Translations are
  gettext `.po` files in `gui/lang/` (German and Spanish so far, machine
  translated), embedded in the exe as RCDATA and read at start: entries
  marked fuzzy or with a context are skipped, the plural rule must be
  `(n != 1)` or `(n > 1)`, and an entry whose %-codes differ from the
  English in number, order or kind is dropped and the English shown, so a
  bad translation cannot crash a format call. Dialogs from `brodalf.rc`
  are translated control by control when they open. The language is View
  > Language, kept in `HKCU\Software\BRODALF\Language` (empty: Windows'
  display language), and applies at the next start. `tools/lang.py` makes
  `brodalf.pot` from the source, updates the `.po` files, and checks them
  and every format call's argument count (CI). The engine's own messages,
  the CLI and the installer stay English.
- The tree loads folders lazily and draws each state with custom draw: grey
  italic for no reachable copy, amber for older version only, red bold for a
  bad copy, strikethrough for deleted. Folder and root rows show "x of y
  available" and, when offline, the drive that holds the copies.
- The detail panel lists every version and each copy: drive, state, last
  checked, size and path on the drive.
- Scan, backup, check and restore run one at a time on a worker thread, which
  reports progress. What a job did is in the database file as it goes; at its
  end `bd_catalog_save` counts it and makes sure of the disk. What plugging a
  drive in read off it, and a scan that found nothing changed, are kept too
  but not counted (`bd_catalog_noted`). The tree is
  refreshed when a job ends and cannot be expanded while one runs, since the
  catalog belongs to the worker then. The reverse holds too: while the UI
  thread is in a command or in what follows a job (its end-of-job prompts),
  no job starts; a drive plugged in meanwhile is queued and handled when the
  UI is done.
- Power cuts, crashes and a database that cannot be written:
  - Opening: a file the engine calls damaged or cut short
    (`bd_open_damaged`) leads to recovering it from the copies on the
    drives, and recovery goes on to the next older copy when one is
    damaged inside (`BD_ERR_DB`).
  - A job cut short (`bd_catalog_job_cut`) is said once as the database
    opens, in the log and on the warnings bar, with the step that makes
    sure of what it did: read back what a backup wrote, check a drive whose
    check or compression was cut short, test a drive again, continue the
    restore. The button shows only while that drive is plugged in, and
    nothing starts by itself. `bd_catalog_job_cut_seen` marks it told, and
    the note the registry keeps after a Windows shutdown is not told again
    for it. The drive is found by its ID (`bd_job_cut.media_id`, looked
    up in the database as it is read); only when the database does
    not know that ID (an older copy of it) by the name it had, ignoring
    case, and then only when no other drive has that name. Opening another
    database tells that database's own job cut short, if it has one.
  - A restore is kept as the one that waits (`bd_restore_pending_set`) and
    saved before it starts, so a power cut during it leaves it to continue.
    The database keeps one waiting restore: while one waits, another
    restore runs without being kept, and never writes over the record of
    the one that waits; the log says so, and to continue that one first.
    Files only on drives marked lost or broken do not make it wait. While
    files wait for a drive, the job panel and the message say "Restore not
    finished", for which drive, with Continue as the main button. "Restore
    all of these as they were..." in the changed files' list
    (`bd_restore_opts.changed_only`) is not kept waiting: which files it
    means changes with the next scan.
  - The database's disk away (`WM_APP_DB_LOST`, `database_trouble_ui`): the
    window says which disk, and goes on by itself once it is there again,
    with the passphrase it was opened with, and with the job it cut short;
    or the person closes the database. Windows' word that the disk went
    stops a running job at once. The figures such a job read are not shown. Damage met in it offers the newest copy on a drive plugged in.
  - When the end of a job cannot be written (the disk is full), the job panel
    says so with Try again; a decision (a drive lost, a folder encrypted)
    is written before the log says it is done, with "Saving..." in the status
    bar when that takes long. Closing BRODALF or the database with something
    not written asks first.
  - Marking a drive lost and encrypting a folder work out what they mean
    with the change made in a transaction that is taken back before asking
    (`bd_catalog_try`), so nothing of it reaches the file until the yes.
  - A passphrase set or changed, a new recovery key, and the database file
    encrypted or not, happen whole or not at all (see
    [Encryption](#encryption)); the window says that nothing was changed
    when it could not be written, and removes the sheet of a key that did
    not become one.
  - A new recovery sheet is removed only if it is still the very file
    written: its volume serial number and file index are noted as it is
    written; to remove it, the path is opened for delete without following
    a link (`FILE_FLAG_OPEN_REPARSE_POINT`), the handle's numbers are
    compared, and the file is deleted through that handle
    (`FileDispositionInfo`). Any other file there is left as it is, and
    the window says where the sheet was and that its key opens nothing.
  - `%TEMP%\brodalf-shadow-<process>` folders left by a BRODALF that no
    longer runs are offered for removal on the warnings bar; only a folder
    laid out as BRODALF makes it is offered, and only its own files are
    deleted. Removal goes by handles, not paths: each folder is opened
    without following a link and checked to be where it should be
    (`GetFinalPathNameByHandleW`), each entry is opened relative to its
    folder's handle (`NtCreateFile` with `RootDirectory` and
    `FILE_OPEN_REPARSE_POINT`), listed from that handle, and deleted
    through its own handle. A folder swapped for a link meanwhile, or one
    that holds anything BRODALF does not make there, stops the removal,
    and a message names it and says to look at it first.
  - Text formatted into a fixed buffer goes through one wrapper
    (`swprintf` and `vswprintf` are defined to it): msvcrt leaves a buffer
    unended when the text does not fit, so the wrapper always ends it and
    ends a cut text with an ellipsis. Report lines (`wadd`) are sized from
    their text, and a question about a drive with a path in it has room
    for the whole path.
- Drives: on startup and on `WM_DEVICECHANGE`, drives that disappeared are
  disconnected and every drive letter with a `BRODALF.media` for this
  database is connected (read only: identity, free space, health data). A
  drive due for a check offers one, once a session; a disk BRODALF does not
  know offers to be set up. Nothing is started without the user. A letter
  that Windows said arrived is waited for, up to two seconds, when its turn
  comes (`letter_type`): it may be gone again for a moment while the volume
  is given it once more, and no second word need come.
  A `BRODALF.media` for this database that is damaged
  (`bd_media_id_damaged`) leaves the disk unused: the log says so once a
  session, and a disk just plugged in is asked about. Setting such a disk
  up, or a backup or a setup that stops at it (`BD_ERR_FORMAT` from
  `bd_media_init` or `bd_media_erased`, `BD_ERR_NOT_FOUND` from
  `bd_media_connect`), asks whether to move the file aside; only on a yes
  is it moved (`bd_media_id_set_aside`: renamed, kept as
  `BRODALF.media.damaged`). The disk still has this database's folder with
  its copies, so it is then asked about as a disk with that folder but no
  ID file, the same question a disk gets whose ID file is simply missing:
  which drive is it? Only drives that could be it are listed: those
  `bd_media_maybe_erased` names, and drives not plugged in, not lost and
  not secondary, with the disk's name, or within 2% of its size or of the
  same hardware size, with no serial number that differs, and whose last
  place holds no ID file. For a drive there are three choices: it is that
  drive with its copies (`bd_media_id_rewrite`: the ID file is written
  back, its copies keep counting, each due for a read back, and "Read back
  now" is offered, never started by itself), it is that drive but wiped (its copies
  stop counting, asked twice, as for a wiped disk), or it is another disk,
  set up as a new drive (the copies in the folder stay, counting for no
  drive). Cancel leaves the disk as it is. A job that stops because a
  drive was unplugged or stopped answering (`BD_ERR_DRIVE_GONE`,
  compressing included) names it in the job panel, as in its message; with
  several drives the end says what each got. Which disks have a damaged or
  missing ID file is kept from each look for drives (`g_unread_id`), for a
  warning bar while they are plugged in.

## Installer

`installer/brodalf.nsi` (NSIS 3, `makensis -DVERSION=x.y.z`) installs
brodalf.exe, brodalf-cli.exe and THIRD-PARTY-NOTICES.txt for the current
user into `%LOCALAPPDATA%\Programs\BRODALF` with no administrator rights
(`RequestExecutionLevel user`), adds a Start menu shortcut, a desktop
shortcut if the user ticks it on the components page, and an uninstall
entry under `HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\BRODALF`.
It makes `.brodalf` files open in the window app, for this user only
(`HKCU\Software\Classes\.brodalf` and `...\BRODALF.Database`).
The uninstaller removes only those files, the shortcuts and those keys (a
`.brodalf` that another program has taken over since is left as it is):
databases, the app log and `HKCU\Software\BRODALF` are left, since they
belong to the user's databases. The installer is not signed.
