$ErrorActionPreference = "Stop"
$dir = Join-Path $env:RUNNER_TEMP "brodalf-volumes"
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$used = (Get-PSDrive -PSProvider FileSystem).Name
$free = @([char[]](90..70) | ForEach-Object { [string]$_ } | Where-Object { $used -notcontains $_ })
function New-Volume([string] $name, [string] $fs, [string] $unit, [string] $letter) {
  $vhd = Join-Path $dir "$name.vhdx"
  $script = Join-Path $dir "$name.txt"
  Set-Content -Path $script -Encoding Ascii -Value @(
    "create vdisk file=`"$vhd`" maximum=1024 type=expandable",
    "select vdisk file=`"$vhd`"", "attach vdisk", "create partition primary",
    "format fs=$fs quick label=$name unit=$unit", "assign letter=$letter")
  $out = & diskpart.exe /s $script
  Write-Host ($out -join "`n")
  if ($LASTEXITCODE -ne 0) { throw "diskpart $name failed with exit code $LASTEXITCODE" }
  for ($i = 0; $i -lt 60 -and -not (Test-Path "${letter}:\"); $i++) { Start-Sleep -Milliseconds 500 }
  if (-not (Test-Path "${letter}:\")) { throw "${letter}: did not appear" }
}
New-Volume "BDFAT32" "fat32" "4096" $free[0]
New-Volume "BDEXFAT" "exfat" "32K" $free[1]
$share = Join-Path $dir "share"
New-Item -ItemType Directory -Force -Path $share | Out-Null
New-SmbShare -Name BrodalfTest -Path $share -FullAccess Everyone | Out-Null
Get-Volume -DriveLetter $free[0], $free[1] | Format-Table DriveLetter, FileSystem, Size, SizeRemaining, AllocationUnitSize
Add-Content -Path $env:GITHUB_ENV -Value @(
  "BRODALF_TEST_FAT32=$($free[0]):\", "BRODALF_TEST_FAT32_UNIT=4096",
  "BRODALF_TEST_EXFAT=$($free[1]):\", "BRODALF_TEST_EXFAT_UNIT=32768",
  "BRODALF_TEST_SHARE=\\localhost\BrodalfTest", "BRODALF_TEST_SHARE_DIR=$share")
