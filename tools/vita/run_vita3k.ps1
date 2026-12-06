# LOTR (Vita): install build\vita\LOTRTest.vpk into Vita3K (C:\vita3k), run it, optionally press keys, take
# screenshots, then print the app's own lines (sceClibPrintf, from C:\vita3k\vita3k.log).
# Adapted from an earlier port's run_vita3k.ps1 (+ shot / keys scripts).
# Usage (from the PowerShell tool / a PowerShell window, not "powershell -File" - execution policy):
#   & tools\vita\run_vita3k.ps1 [-Vpk <path>] [-Seconds 300] [-Keys "X"] [-KeysAfter "LEVELS DONE"]
#                               [-ShotDir <folder>] [-RunAfterKeys 8] [-Play "<play-through options>"]
#   The game program (build\vita\LOTR.vpk, title LOTR00002) instead of the test app:
#   & tools\vita\run_vita3k.ps1 -Game [-GameOpts "auto level-seconds 30"] [-ShotDir <folder>]
#      [-Keys "W*4000,X" -KeysAfter "LEVEL 1:"]   (key*ms: held that long). Its game.txt gets GameOpts;
#      the app's lines: build\vita\vita3k_game_log.txt; a picture per level 3 s after "LEVEL n:".
# Data: Vita3K's ux0\data\lotr must hold WORLDS\ (setup: -LinkData <disc>\ps2\files makes WORLDS a junction to
# the extracted disc, so nothing is copied). Output: build\vita\vita3k_app_log.txt.
param([string]$Vpk = '', [int]$Seconds = 300, [string]$Keys = '', [string]$KeysAfter = 'LEVELS DONE',
      [string]$ShotDir = '', [int]$RunAfterKeys = 8, [string]$LinkData = '', [switch]$Auto, [int]$WaitFree = 900,
      [switch]$MenuOnly,   # -Auto -MenuOnly: only the front end's part (autotest.txt "menu ...")
      [string]$Play = '',   # -Play "<options>": the automatic play-through (autotest.txt "play <options>", tests/playthrough.c)
      [switch]$Game, [string]$GameOpts = 'auto novideo',   # -Game: the game program (src/app/main.c)
      [string[]]$EmuArgs = @(),   # extra Vita3K arguments, e.g. -EmuArgs '-c','<file>.yml','-w' (a settings file for this run only, config.yml untouched)
      [switch]$Focus)   # -Focus: Vita3K's window gets the real keyboard focus while -Keys are pressed, then
                        # the window that had it gets it back (SDL in Vita3K ignores keys without it)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not $Vpk) { $Vpk = if ($Game) { "$repo\build\vita\LOTR.vpk" } else { "$repo\build\vita\LOTRTest.vpk" } }
$titleId = if ($Game) { 'LOTR00002' } else { 'LOTR00001' }
$vfs = "$env:APPDATA\Vita3K\Vita3K"
$data = "$vfs\ux0\data\lotr"
$app = "$vfs\ux0\app\$titleId"
$exe = 'C:\vita3k\Vita3K.exe'
$vlog = 'C:\vita3k\vita3k.log'

if ($LinkData) {
  New-Item -ItemType Directory -Force $data | Out-Null
  if (-not (Test-Path "$data\WORLDS")) { cmd /c mklink /J "$data\WORLDS" "$LinkData\WORLDS" | Out-Null }
  "data: $data\WORLDS -> $LinkData\WORLDS"
}
# the games' own tables the menus, HUD and loading screens are drawn from (src/platform/game_tables.c):
# the user's Default.xbe and SLUS_205.78, linked in from the discs
$discs = "$repo\disc"
foreach ($t in @(@("$data\xbox\default.xbe", "$discs\xbox\Default.xbe"), @("$data\SLUS_205.78", "$discs\ps2\files\SLUS_205.78"))) {
  if (-not (Test-Path $t[0]) -and (Test-Path $t[1])) {
    New-Item -ItemType Directory -Force (Split-Path $t[0]) | Out-Null
    New-Item -ItemType HardLink -Path $t[0] -Target $t[1] | Out-Null
  }
}

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.IO.Compression.FileSystem
Add-Type @"
using System; using System.Collections.Generic; using System.Runtime.InteropServices;
public class LV3K {
 public delegate bool EnumProc(IntPtr h, IntPtr l);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
 public struct RECT { public int L, T, R, B; }
 public static List<IntPtr> Find(uint pid) { var res = new List<IntPtr>(); EnumWindows((h,l)=>{ uint p; GetWindowThreadProcessId(h, out p); if (p==pid && IsWindowVisible(h)) res.Add(h); return true; }, IntPtr.Zero); return res; }
}
"@
[void][LV3K]::SetProcessDPIAware()

function Save-Shot($proc, $out) {
  foreach ($h in [LV3K]::Find([uint32]$proc.Id)) {
    $r = New-Object LV3K+RECT; [void][LV3K]::GetClientRect($h, [ref]$r)
    if ($r.R -lt 10) { continue }
    $bmp = New-Object System.Drawing.Bitmap $r.R, $r.B
    $g = [System.Drawing.Graphics]::FromImage($bmp); $hdc = $g.GetHdc()
    [void][LV3K]::PrintWindow($h, $hdc, 3); $g.ReleaseHdc($hdc); $bmp.Save($out); "screenshot: $out"; return
  }
}
# Vita3K default keys: X = Cross, C = Circle, Enter = Start, arrows = d-pad
$map = @{ 'X' = @(0x58, 0x2D, 0); 'C' = @(0x43, 0x2E, 0); 'Enter' = @(0x0D, 0x1C, 0);
          'Left' = @(0x25, 0x4B, 1); 'Right' = @(0x27, 0x4D, 1); 'Up' = @(0x26, 0x48, 1); 'Down' = @(0x28, 0x50, 1);
          # the left stick (W A S D), square (Z), triangle (V), L / R (Q / E)
          'W' = @(0x57, 0x11, 0); 'A' = @(0x41, 0x1E, 0); 'S' = @(0x53, 0x1F, 0); 'D' = @(0x44, 0x20, 0);
          'Z' = @(0x5A, 0x2C, 0); 'V' = @(0x56, 0x2F, 0); 'Q' = @(0x51, 0x10, 0); 'E' = @(0x45, 0x12, 0) }
function Press-Keys($proc, $list) {
  # posted WM_KEYDOWN / WM_KEYUP (no keyboard focus needed), to every window of the process, held 400 ms
  $wins = [LV3K]::Find([uint32]$proc.Id)
  foreach ($k in $list.Split(',')) {
    $hold = 400
    if ($k -match '^\s*(\w+)\*(\d+)\s*$') { $k = $Matches[1]; $hold = [int]$Matches[2] }
    $m = $map[$k.Trim()]; if (-not $m) { "unknown key $k"; continue }
    if ($Focus) {   # real key presses (keybd_event), only while Vita3K's window is the foreground one
      $fg = [LV3K]::GetForegroundWindow()
      if (-not ($wins -contains $fg)) { "not pressed ${k}: Vita3K is not the foreground window"; continue }
      [LV3K]::keybd_event([byte]$m[0], [byte]$m[1], [uint32]($m[2]), [UIntPtr]::Zero)
      Start-Sleep -Milliseconds $hold
      [LV3K]::keybd_event([byte]$m[0], [byte]$m[1], [uint32]($m[2] -bor 2), [UIntPtr]::Zero)
      Start-Sleep -Milliseconds 800
      "pressed $k (real key press)"
      continue
    }
    $lp = 1 -bor ($m[1] -shl 16) -bor ($m[2] -shl 24)
    foreach ($h in $wins) { [void][LV3K]::PostMessage($h, 0x0100, [IntPtr]$m[0], [IntPtr]$lp) }
    Start-Sleep -Milliseconds $hold
    foreach ($h in $wins) { [void][LV3K]::PostMessage($h, 0x0101, [IntPtr]$m[0], [IntPtr]($lp -bor 0xC0000000)) }
    Start-Sleep -Milliseconds 800
    "pressed $k"
  }
}

# -Auto: ux0:data/lotr/autotest.txt makes the app run its graphics test by itself and quit (posted key presses
# reach Vita3K only while its window has the keyboard focus)
# Vita3K is shared with the other ports on this PC and with this project's other sessions (they run
# the same title, LOTR00001): never stop someone else's run, and touch nothing on the emulator's
# memory card (the app, autotest.txt, the log) until it is free - wait (up to -WaitFree seconds),
# else give up. Installing before waiting replaced another session's app under its running test.
$waited = 0
while ($true) {
  while (Get-Process Vita3K -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe }) {
    if ($waited -ge $WaitFree) { "Vita3K is busy (another run) - not started; try again later"; return }
    if ($waited -eq 0) { "Vita3K is busy (another run): waiting until it is free..." }
    Start-Sleep 5; $waited += 5
  }
  # free for 10 s in a row: another run's script may be between its own wait and its start
  Start-Sleep 10; $waited += 10
  if (-not (Get-Process Vita3K -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe })) { break }
}
if ($Game) {   # the game program: every hero's levels and every menu bundle (hard links, no space used)
  foreach ($sub in @('Worlds', 'UI')) {
    New-Item -ItemType Directory -Force "$data\xbox\$sub" | Out-Null
    foreach ($f in Get-ChildItem "$discs\xbox\$sub" -File) {
      if (-not (Test-Path "$data\xbox\$sub\$($f.Name)")) {
        New-Item -ItemType HardLink -Path "$data\xbox\$sub\$($f.Name)" -Target $f.FullName | Out-Null }
    }
  }
  Set-Content -Path "$data\game.txt" -Value $GameOpts
}
if ($Play) { $Auto = $true; $MenuOnly = $false }
if ($Game) { }
elseif ($Play) { Set-Content -Path "$data\autotest.txt" -Value "play $Play" }
elseif ($Auto) {
  $what = if ($MenuOnly) { 'menu only (the front end)' } else { 'run the graphics test automatically' }
  Set-Content -Path "$data\autotest.txt" -Value $what }
else { Remove-Item "$data\autotest.txt" -ErrorAction SilentlyContinue }
if (Test-Path $app) { Remove-Item -Recurse -Force $app }
[System.IO.Compression.ZipFile]::ExtractToDirectory((Resolve-Path $Vpk).Path, $app)
Remove-Item $vlog -ErrorAction SilentlyContinue
if ($ShotDir) { New-Item -ItemType Directory -Force $ShotDir | Out-Null }
$p = Start-Process -FilePath $exe -ArgumentList (@('--frontend', 'sdl', '-r', $titleId) + $EmuArgs) -WorkingDirectory 'C:\vita3k' -PassThru
$t = 0; $keysDone = -not $Keys; $after = 0; $autoShot = $false; $galShot = $false; $worldShot = $false; $charShot = $false; $gateShot = $false; $rainShot = $false; $fadeShot = $false; $loadShot = $false; $vidShot = $false; $menuShot = $false; $mapShot = $false; $shopShot = $false; $optShot = $false; $saveShot = $false; $resShot = $false; $cueShots = @{}
while (-not $p.HasExited -and $t -lt $Seconds) {
  Start-Sleep 1; $t++
  $haveLog = Test-Path $vlog
  if (-not $keysDone -and $haveLog -and (Select-String -Path $vlog -Pattern $KeysAfter -SimpleMatch -Quiet)) {
    Start-Sleep 2
    if ($ShotDir) { Save-Shot $p "$ShotDir\1-text.png" }
    $before = [IntPtr]::Zero
    if ($Focus) {
      $before = [LV3K]::GetForegroundWindow()
      foreach ($h in [LV3K]::Find([uint32]$p.Id)) {
        [LV3K]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [LV3K]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)   # (Alt: allowed to take the foreground)
        if ([LV3K]::SetForegroundWindow($h)) { "Vita3K has the keyboard focus for the keys"; break }
      }
      Start-Sleep -Milliseconds 500
    }
    Press-Keys $p $Keys; $keysDone = $true; $after = $t
    if ($Focus -and $before -ne [IntPtr]::Zero) { [void][LV3K]::SetForegroundWindow($before); "focus given back" }
  }
  if ($keysDone -and $Keys -and $t -ge $after + $RunAfterKeys) {
    if ($ShotDir) { Save-Shot $p "$ShotDir\2-after-keys.png" }
    break
  }
  if ($Auto -and $ShotDir -and $haveLog -and -not $autoShot -and
      (Select-String -Path $vlog -Pattern 'GL selftest' -SimpleMatch -Quiet)) { Save-Shot $p "$ShotDir\gl.png"; $autoShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $galShot -and
      (Select-String -Path $vlog -Pattern 'texture gallery' -SimpleMatch -Quiet)) { Start-Sleep 1; Save-Shot $p "$ShotDir\textures.png"; $galShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $worldShot -and
      (Select-String -Path $vlog -Pattern 'showing the world' -SimpleMatch -Quiet)) { Start-Sleep 3; Save-Shot $p "$ShotDir\world.png"; $worldShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $charShot -and
      (Select-String -Path $vlog -Pattern 'showing the characters' -SimpleMatch -Quiet)) { Start-Sleep 3; Save-Shot $p "$ShotDir\chars.png"; $charShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $gateShot -and
      (Select-String -Path $vlog -Pattern 'showing the gates of Moria' -SimpleMatch -Quiet)) { Start-Sleep 3; Save-Shot $p "$ShotDir\gates.png"; $gateShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $rainShot -and
      (Select-String -Path $vlog -Pattern 'lens drops on' -SimpleMatch -Quiet)) { Start-Sleep 1; Save-Shot $p "$ShotDir\rain.png"; $rainShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $fadeShot -and
      (Select-String -Path $vlog -Pattern 'in-game fader half-way' -SimpleMatch -Quiet)) { Save-Shot $p "$ShotDir\fade.png"; $fadeShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $vidShot -and
      (Select-String -Path $vlog -Pattern 'VIDEO: video/' -SimpleMatch -Quiet)) { Start-Sleep 3; Save-Shot $p "$ShotDir/video.png"; $vidShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $menuShot -and
      (Select-String -Path $vlog -Pattern 'MENU: showing' -SimpleMatch -Quiet)) {
    Start-Sleep 1; Save-Shot $p "$ShotDir\menu_title.png"; Start-Sleep 2; Save-Shot $p "$ShotDir\menu.png"
    Start-Sleep 3; Save-Shot $p "$ShotDir\menu_difficulty.png"; $menuShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $mapShot -and
      (Select-String -Path $vlog -Pattern 'MENU: showing the map' -SimpleMatch -Quiet)) {
    Start-Sleep -Milliseconds 1500; Save-Shot $p "$ShotDir\map.png"; Start-Sleep -Milliseconds 1100
    Save-Shot $p "$ShotDir\map_hero.png"
    Start-Sleep 2; Save-Shot $p "$ShotDir\map_dialog.png"; $mapShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $shopShot -and
      (Select-String -Path $vlog -Pattern 'MENU: showing the shop' -SimpleMatch -Quiet)) {
    Start-Sleep -Milliseconds 1500; Save-Shot $p "$ShotDir\shop.png"; Start-Sleep -Milliseconds 1300
    Save-Shot $p "$ShotDir\shop_question.png"; $shopShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $optShot -and
      (Select-String -Path $vlog -Pattern 'MENU: showing the options' -SimpleMatch -Quiet)) {
    Start-Sleep -Milliseconds 2500; Save-Shot $p "$ShotDir\options.png"; $optShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $saveShot -and
      (Select-String -Path $vlog -Pattern 'MENU: showing the save screen' -SimpleMatch -Quiet)) {
    Start-Sleep -Milliseconds 1900; Save-Shot $p "$ShotDir\save.png"; $saveShot = $true }
  if ($Auto -and $ShotDir -and $haveLog -and -not $resShot -and
      (Select-String -Path $vlog -Pattern 'MENU: showing the results' -SimpleMatch -Quiet)) {
    Start-Sleep 4; Save-Shot $p "$ShotDir\results.png"; Start-Sleep 5; Save-Shot $p "$ShotDir\results_end.png"
    $resShot = $true }
  foreach ($cue in @(@('MENU: showing a gallery', 'gallery', 2000), @('MENU: showing the credits', 'credits', 3500),
                     @('MENU: showing the start-up', 'startup', 2500))) {
    if ($Auto -and $ShotDir -and $haveLog -and -not $cueShots[$cue[1]] -and
        (Select-String -Path $vlog -Pattern $cue[0] -SimpleMatch -Quiet)) {
      Start-Sleep -Milliseconds $cue[2]; Save-Shot $p "$ShotDir\$($cue[1]).png"; $cueShots[$cue[1]] = $true }
  }
  if ($Auto -and $ShotDir -and $haveLog -and -not $loadShot -and
      (Select-String -Path $vlog -Pattern 'LOADING: screen' -SimpleMatch -Quiet)) { Start-Sleep -Milliseconds 600; Save-Shot $p "$ShotDir\loading.png"; $loadShot = $true }
  # the game: the start-up, then one picture per level 3 s after "LEVEL n: mission file m <file>"
  if ($Game -and $ShotDir -and $haveLog) {
    if (-not $menuShot -and (Select-String -Path $vlog -Pattern 'START: the start-up' -SimpleMatch -Quiet)) {
      Start-Sleep 4; Save-Shot $p "$ShotDir\game_startup.png"; $menuShot = $true }
    $lv = Select-String -Path $vlog -Pattern 'LEVEL (\d+): mission file \d+ (\w+)' | Select-Object -Last 1
    if ($lv) {
      $name = "game_level$($lv.Matches[0].Groups[1].Value)_$($lv.Matches[0].Groups[2].Value)"
      if (-not (Test-Path "$ShotDir\$name.png")) { Start-Sleep 3; Save-Shot $p "$ShotDir\$name.png" }
    }
  }
  # part 8: one picture per level, two seconds after "LEVEL: showing <file>"
  if ($Auto -and $ShotDir -and $haveLog) {
    $lv = Select-String -Path $vlog -Pattern 'LEVEL: showing (\S+)' | Select-Object -Last 1
    if ($lv) {
      $name = $lv.Matches[0].Groups[1].Value -replace '\.bfa$', ''
      if (-not (Test-Path "$ShotDir\level_$name.png")) { Start-Sleep 2; Save-Shot $p "$ShotDir\level_$name.png" }
    }
  }
  if ($haveLog -and (Select-String -Path $vlog -Pattern 'ALL DONE' -SimpleMatch -Quiet)) { break }
  if (-not $Keys -and -not $Auto -and $haveLog -and (Select-String -Path $vlog -Pattern $KeysAfter -SimpleMatch -Quiet)) {
    Start-Sleep 2; if ($ShotDir) { Save-Shot $p "$ShotDir\1-text.png" }; break
  }
}
"seconds: $t, still running: $(-not $p.HasExited)"
if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
Start-Sleep 1
Get-Content $vlog | Select-String -Pattern '\|E\||\|C\|' |
  Where-Object { $_.Line -notmatch 'discordrpc|bootimage|sysmodule.skprx|preloaded module|Missing file' } |
  Select-Object -Last 10 | ForEach-Object { $_.Line.Substring(0, [Math]::Min(240, $_.Line.Length)) }
$out = if ($Game) { "$repo\build\vita\vita3k_game_log.txt" } else { "$repo\build\vita\vita3k_app_log.txt" }
if ($Game) { Remove-Item "$data\game.txt" -ErrorAction SilentlyContinue }
Get-Content $vlog | Select-String -Pattern '\[export_sceClibPrintf\]: ' |
  ForEach-Object { $_.Line -replace '^.*\[export_sceClibPrintf\]: ', '' } | Set-Content -Encoding utf8 $out
"--- the app's lines ($((Get-Content $out).Count)) saved to $out"
