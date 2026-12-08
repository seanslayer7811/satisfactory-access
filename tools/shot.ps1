# Developer tool: captures the Satisfactory window (even behind other windows)
# to a PNG, scaled down, for checking what the screen shows.
param([string] $Out = (Join-Path $env:TEMP 'sf-shot.png'), [int] $Width = 1600)
Add-Type -AssemblyName System.Drawing
Add-Type -Namespace SFShot -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PrintWindow(System.IntPtr h, System.IntPtr dc, uint flags);
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[DllImport("user32.dll")] public static extern bool GetClientRect(System.IntPtr h, out RECT r);
public struct RECT { public int Left, Top, Right, Bottom; }
'@ -ErrorAction SilentlyContinue
$h = (Get-Process FactoryGameSteam-Win64-Shipping | Where-Object MainWindowHandle -ne 0 | Select-Object -First 1).MainWindowHandle
if (-not $h) { 'no game window'; exit 1 }
[SFShot.U]::SetProcessDPIAware() | Out-Null # real pixels, not the scaled size
$r = New-Object SFShot.U+RECT
[SFShot.U]::GetClientRect($h, [ref]$r) | Out-Null
$w = $r.Right - $r.Left; $hgt = $r.Bottom - $r.Top
$bmp = New-Object System.Drawing.Bitmap $w, $hgt
$g = [System.Drawing.Graphics]::FromImage($bmp)
$dc = $g.GetHdc()
# 1 = client area only, 2 = render full content (needed for DirectX windows).
[SFShot.U]::PrintWindow($h, $dc, 3) | Out-Null
$g.ReleaseHdc($dc); $g.Dispose()
$small = New-Object System.Drawing.Bitmap $bmp, $Width, ([int]($hgt * $Width / $w))
$small.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose(); $small.Dispose()
$Out
