# Checks mod\main.lua and mod\core.lua without starting the game: each must
# parse and touch no global it doesn't mean to (a misspelt local shows up here
# as a global).
$luac = Join-Path $PSScriptRoot "luac\luac.exe"
$allowed = '^"(_G|assert|debug|error|next|ExecuteInGameThread|FindAllOf|FindFirstOf|FName|io|ipairs|Key|load|loadfile|LoopAsync|LoopInGameThreadWithDelay|math|ModifierKey|os|package|pairs|pcall|print|RegisterKeyBind|RegisterLoadMapPostHook|RegisterLoadMapPreHook|select|setmetatable|StaticConstructObject|StaticFindObject|string|table|tonumber|tostring|type|utf8)"$'
$failed = $false
foreach ($name in 'main.lua', 'core.lua', 'world.lua') {
    $file = Join-Path $PSScriptRoot "..\mod\$name"
    & $luac -p $file
    if (-not $?) { "$name does not parse"; $failed = $true; continue }
    $globals = & $luac -l -p $file | Select-String '[GS]ETTABUP.*_ENV "' | ForEach-Object { ($_ -split '_ENV ')[1] } | Sort-Object -Unique | Where-Object { $_ -notmatch $allowed }
    if ($globals) { "Unexpected globals in ${name}:"; $globals; $failed = $true }
}
if ($failed) { exit 1 }
"Lua files parse; no unexpected globals"
exit 0
