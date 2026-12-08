# Developer tool: sends commands to the running mod through dev\devcmd.txt
# and prints the result. Several commands can be separated by ";;".
#   .\tools\dev.ps1 focus
#   .\tools\dev.ps1 "dump"            (writes dev\dump.txt)
#   .\tools\dev.ps1 reload
param([Parameter(Mandatory)] [string] $Command, [int] $TimeoutSeconds = 8)
$dev = Join-Path $PSScriptRoot '..\dev'
New-Item -ItemType Directory -Force -Path $dev | Out-Null
Remove-Item "$dev\devresult.txt" -ErrorAction SilentlyContinue
$text = ($Command -split ';;' | ForEach-Object { $_.Trim() }) -join "`n"
[IO.File]::WriteAllText("$dev\devcmd.txt", $text, (New-Object System.Text.UTF8Encoding $false))
$t = 0
while ($t -lt ($TimeoutSeconds * 10) -and -not (Test-Path "$dev\devresult.txt")) { Start-Sleep -Milliseconds 100; $t++ }
if (Test-Path "$dev\devresult.txt") { Get-Content "$dev\devresult.txt" -Encoding UTF8 }
else { Remove-Item "$dev\devcmd.txt" -ErrorAction SilentlyContinue; 'no result (is the game running and the mod ready?)' }
