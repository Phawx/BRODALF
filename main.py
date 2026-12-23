from lab import *
S=HERE/"src-app"
print(ps(fr"""cd '{S}'
$csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
& $csc /nologo /platform:x64 /r:System.Drawing.dll /out:shots.exe tools\ui-screenshots\Shots.cs
python tools\ui-screenshots\ids.py gui\main.c gui\resource.h | Out-File -Encoding ascii ids.txt
.\shots.exe --resolution 1920 1080 | Select-Object -Last 1
powershell -ExecutionPolicy Bypass -File tools\ui-screenshots\readme-pictures.ps1 -Exe '{EXE}' -Cli '{CLI}' -Shots "$PWD\shots.exe" -Ids "$PWD\ids.txt" -Out '{OUT}' 2>&1 | Out-String -Width 300
"""))
import shutil
for p in Path(r"C:\BrodalfVHD\readme").glob("*"):
    if not p.name.startswith("gui-"): shutil.copy(p, OUT)
