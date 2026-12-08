# Developer tool: prints the game window's UI Automation tree (what a screen
# reader sees), and the element that has keyboard focus.
param([int] $Depth = 6, [int] $Max = 400)
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$p = Get-Process FactoryGameSteam-Win64-Shipping -ErrorAction SilentlyContinue | Where-Object MainWindowHandle -ne 0 | Select-Object -First 1
if (-not $p) { 'game not running'; exit 1 }
$root = [Windows.Automation.AutomationElement]::FromHandle($p.MainWindowHandle)
$walker = [Windows.Automation.TreeWalker]::RawViewWalker
$script:n = 0
function Show-Node($e, $level) {
    if ($script:n -ge $Max -or $level -gt $Depth) { return }
    $script:n++
    $i = $e.Current
    $flags = @()
    if ($i.HasKeyboardFocus) { $flags += 'FOCUSED' }
    if ($i.IsKeyboardFocusable) { $flags += 'focusable' }
    if ($i.IsOffscreen) { $flags += 'offscreen' }
    ('  ' * $level) + "$($i.ControlType.ProgrammaticName -replace 'ControlType\.','') '$($i.Name)' $($flags -join ',')"
    $c = $walker.GetFirstChild($e)
    while ($c) { Show-Node $c ($level + 1); $c = $walker.GetNextSibling($c) }
}
Show-Node $root 0
$f = [Windows.Automation.AutomationElement]::FocusedElement
if ($f) { "FOCUS: $($f.Current.ControlType.ProgrammaticName) '$($f.Current.Name)'" }
