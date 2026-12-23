# readme-pictures.ps1: takes the pictures README.md shows, from the app as
# it is now, into docs\images (or -Out). Test tool only: run it on a
# throwaway Windows machine as administrator (it makes virtual disks with
# diskpart, and the folder C:\Users\Anna), after building the app and
# shots.exe as .github/workflows/ui-screenshots.yml does:
#
#   python tools\ui-screenshots\ids.py gui\main.c gui\resource.h | Out-File -Encoding ascii ids.txt
#   .\shots.exe --resolution 1920 1080
#   tools\ui-screenshots\readme-pictures.ps1 -Exe build\Release\brodalf.exe `
#       -Cli build\Release\brodalf-cli.exe -Shots .\shots.exe -Ids ids.txt -Out docs\images
#
# The pictures are of a made-up family's backups: two backup roots, a drive
# that is plugged in, one that is at somebody else's home, an extra place,
# an encrypted folder, and a few files changed since the last backup. Look
# at them before they are committed.
param(
    [Parameter(Mandatory = $true)] [string] $Exe,
    [Parameter(Mandatory = $true)] [string] $Cli,
    [Parameter(Mandatory = $true)] [string] $Shots,
    [Parameter(Mandatory = $true)] [string] $Ids,
    [Parameter(Mandatory = $true)] [string] $Out,
    [string] $People = "C:\Users\Anna",
    [string] $VhdDir = "C:\BrodalfVHD"
)
$ErrorActionPreference = "Stop"
$env:BRODALF_TEST_IMAGE_AS_DISK = "1" # each virtual disk counts as a disk of its own
$Pass = "correct horse battery staple"
$Db = Join-Path $People "Family.brodalf"

function Run-Cli {
    & $Cli @args
    if (@(0, 2) -notcontains $LASTEXITCODE) { throw "brodalf-cli $($args[0]) failed with exit code $LASTEXITCODE" }
    $global:LASTEXITCODE = 0
}
$Rng = New-Object System.Random 20261224
function New-File {
    param([string] $Path, [int] $Bytes, [string] $When)
    New-Item -ItemType Directory -Force -Path (Split-Path $Path) | Out-Null
    $b = New-Object byte[] $Bytes
    $Rng.NextBytes($b)
    [System.IO.File]::WriteAllBytes($Path, $b)
    if ($When) { (Get-Item -LiteralPath $Path).LastWriteTime = [datetime]$When }
}
function Diskpart {
    param([string] $Name, [string[]] $Lines)
    $path = Join-Path $VhdDir $Name
    Set-Content -Path $path -Value $Lines -Encoding Ascii
    $o = & diskpart.exe /s $path
    if ($LASTEXITCODE -ne 0) { throw "diskpart $Name failed: $($o -join ' ')" }
}
function New-Disk {
    param([string] $Name, [string] $Label, [string] $Letter, [int] $MB)
    $v = Join-Path $VhdDir "$Name.vhdx"
    if (Test-Path $v) { & diskpart.exe /s (Join-Path $VhdDir "detach-$Name.txt") | Out-Null; Remove-Item -Force $v }
    Diskpart "create-$Name.txt" @("create vdisk file=`"$v`" maximum=$MB type=expandable", "select vdisk file=`"$v`"", "attach vdisk",
        "create partition primary", "format fs=ntfs quick label=`"$Label`"", "assign letter=$Letter")
    Set-Content -Path (Join-Path $VhdDir "attach-$Name.txt") -Encoding Ascii -Value @(
        "select vdisk file=`"$v`"", "attach vdisk", "select partition 1", "assign letter=$Letter noerr")
    Set-Content -Path (Join-Path $VhdDir "detach-$Name.txt") -Encoding Ascii -Value @("select vdisk file=`"$v`"", "detach vdisk noerr")
    for ($i = 0; $i -lt 40 -and -not (Test-Path "${Letter}:\"); $i++) { Start-Sleep -Milliseconds 500 }
    if (-not (Test-Path "${Letter}:\")) { throw "${Letter}: did not appear" }
}

$docs = Join-Path $People "Documents"; $pics = Join-Path $People "Pictures"; $cloud = Join-Path $People "OneDrive"
foreach ($d in $docs, $pics, $cloud) { if (Test-Path $d) { Remove-Item -Recurse -Force $d } }
if (Test-Path $Db) { Remove-Item -Force "$Db*" }
New-Item -ItemType Directory -Force -Path $People, $cloud, $VhdDir | Out-Null

# ---- The files --------------------------------------------------------------
foreach ($y in 2023, 2024, 2025) {
    foreach ($n in "Tax return", "Pay slips", "Bank statements") { New-File "$docs\Taxes\$y\$n $y.pdf" (300KB + $Rng.Next(900KB)) "$($y + 1)-03-14 18:05" }
}
foreach ($n in "Lease agreement", "Letter to the landlord", "Car insurance", "Job offer", "Reference from Anna") { New-File "$docs\Letters\$n.docx" (25KB + $Rng.Next(60KB)) "2026-05-0$($Rng.Next(1, 9)) 10:20" }
foreach ($n in "Pancakes", "Lentil soup", "Grandma's apple cake") { New-File "$docs\Recipes\$n.docx" (14KB + $Rng.Next(9KB)) "2025-11-02 17:40" }
New-File "$docs\Household inventory.xlsx" 48KB "2026-08-19 20:11"
New-File "$docs\Passport scan.pdf" 900KB "2024-06-01 09:30"
New-File "$docs\School timetable.docx" 31KB "2026-09-03 07:45"
foreach ($i in 1..40) { New-File ("$pics\2025 Holiday\IMG_{0:0000}.jpg" -f $i) (1MB + $Rng.Next(2MB)) ("2025-07-{0:00} 14:{1:00}" -f (1 + $i % 14), $i) }
foreach ($i in 1..24) { New-File ("$pics\2026 Garden\IMG_{0:0000}.jpg" -f (300 + $i)) (1MB + $Rng.Next(2MB)) ("2026-05-{0:00} 11:{1:00}" -f (1 + $i), $i) }
foreach ($i in 1..12) { New-File ("$pics\2026 Birthday\IMG_{0:0000}.jpg" -f (500 + $i)) (1MB + $Rng.Next(2MB)) ("2026-10-10 16:{0:00}" -f $i) }

New-Disk "blue" "BLUE WD" "B" 60000
New-Disk "red" "RED" "R" 30000

$env:BRODALF_PASSPHRASE = $env:BRODALF_NEW_PASSPHRASE = $Pass
Run-Cli new $Db $docs $pics
Run-Cli passphrase $Db
Run-Cli scan $Db
Run-Cli encrypt-folder $Db Documents Taxes
Run-Cli star $Db Documents Letters
Run-Cli drive $Db "B:\" "Blue WD" --location "Desk drawer"
Run-Cli drive $Db "R:\" "Red Seagate" --location "At my sister's"
Run-Cli place $Db $cloud "OneDrive on this PC" --limit 2GB
Run-Cli backup $Db "R:\" "B:\" $cloud
Run-Cli check $Db "R:\"
Run-Cli check $Db "B:\"
Diskpart "detach-red-now.txt" @("select vdisk file=`"$(Join-Path $VhdDir 'red.vhdx')`"", "detach vdisk")
# Since then: a letter and a table edited, one letter deleted, new photos.
New-File "$docs\Letters\Letter to the landlord.docx" 41KB
New-File "$docs\Household inventory.xlsx" 52KB
Remove-Item -LiteralPath "$docs\Letters\Job offer.docx"
foreach ($i in 13..18) { New-File ("$pics\2026 Birthday\IMG_{0:0000}.jpg" -f (500 + $i)) (1MB + $Rng.Next(2MB)) }
Run-Cli scan $Db
Remove-Item Env:\BRODALF_PASSPHRASE, Env:\BRODALF_NEW_PASSPHRASE

$tmp = Join-Path $VhdDir "readme"
if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
$list = @("--readme", "--exe", $Exe, "--db", $Db, "--ids", $Ids, "--out", $tmp, "--lang", "en", "--theme", "light", "--pass", $Pass, "--vhd-dir", $VhdDir)
$line = ($list | ForEach-Object { '"' + $_ + '"' }) -join " "
$p = Start-Process -FilePath $Shots -ArgumentList $line -PassThru -NoNewWindow
$null = $p.Handle # without this, PowerShell never learns the exit code
if (-not $p.WaitForExit(15 * 60000)) { $p.Kill(); throw "taking the pictures took longer than 15 minutes" }
Get-Content (Join-Path $tmp "failures.txt") | ForEach-Object { Write-Host $_ }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
Copy-Item (Join-Path $tmp "gui-*.png") $Out
foreach ($n in "blue", "red") { & diskpart.exe /s (Join-Path $VhdDir "detach-$n.txt") | Out-Null }
if ($p.ExitCode -ne 0) { exit $p.ExitCode }
exit 0
