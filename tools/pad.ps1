# Developer tool: sends commands to the virtual controller (tools\pad.py, which
# must be running) and waits until they have run.
#   .\tools\pad.ps1 "down | down | a"
#   .\tools\pad.ps1 "stick l 0 1 800"
param([Parameter(Mandatory)] [string] $Commands, [int] $TimeoutSeconds = 30)
$logs = Join-Path $env:LOCALAPPDATA 'Satisfactory Access'
Remove-Item "$logs\pad-result.txt" -ErrorAction SilentlyContinue
[IO.File]::WriteAllText("$logs\pad-cmd.txt", $Commands, (New-Object System.Text.UTF8Encoding $false))
$t = 0
while ($t -lt ($TimeoutSeconds * 20) -and -not (Test-Path "$logs\pad-result.txt")) { Start-Sleep -Milliseconds 50; $t++ }
if (-not (Test-Path "$logs\pad-result.txt")) { 'pad not answering (is tools\pad.py running?)' }
