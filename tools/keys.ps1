# Developer tool: presses keys in the game through the mod (real key presses,
# so the mod's own keyboard handling is exercised), one after another, then
# prints what the mod said meanwhile.
#   .\tools\keys.ps1 "down down enter"
param([Parameter(Mandatory)] [string] $Keys, [int] $DelayMs = 900)
$log = Join-Path $env:LOCALAPPDATA 'Satisfactory Access\access.log'
$before = (Get-Content $log).Count
Add-Type -Namespace SAKeys -Name U -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr h);' -ErrorAction SilentlyContinue
$p = Get-Process FactoryGameSteam-Win64-Shipping -ErrorAction SilentlyContinue
if ($p) { [void][SAKeys.U]::SetForegroundWindow($p.MainWindowHandle) }
foreach ($k in ($Keys -split '\s+' | Where-Object { $_ })) {
    $r = & (Join-Path $PSScriptRoot 'dev.ps1') "send $k"
    if ($r -notmatch '^sent') { "(${k}: $r)" }
    Start-Sleep -Milliseconds $DelayMs
}
Start-Sleep -Milliseconds 600
Get-Content $log | Select-Object -Skip $before | Where-Object { $_ -match ' (SAY|QUEUE|ERROR|PAD) ' }
