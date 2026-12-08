# Removes Satisfactory Access from the game folder (close the game first).
param([string] $GameDir = "C:\Program Files (x86)\Steam\steamapps\common\Satisfactory")
$ErrorActionPreference = 'Stop'
$bin = Join-Path $GameDir 'Engine\Binaries\Win64'
if (Get-Process -Name 'FactoryGameSteam-Win64-Shipping' -ErrorAction SilentlyContinue) { throw 'Close Satisfactory first.' }
Remove-Item (Join-Path $bin 'dwmapi.dll') -ErrorAction SilentlyContinue
Remove-Item (Join-Path $bin 'SatisfactoryAccess') -Recurse -ErrorAction SilentlyContinue
'Satisfactory Access removed. (Steam''s "Verify integrity of game files" also restores a clean install.)'
