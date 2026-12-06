# LOTR (Vita): fill the folder the user copies to the memory card.
#   <project>\for-vita\LOTR.vpk                     the game (install with VitaShell)
#   <project>\for-vita\LOTRTest.vpk                 the test app
#   <project>\for-vita\lotr\WORLDS\*.BF?            -> ux0:data/lotr/WORLDS (hard links to the disc files: no extra space;
#                                                    without the test app only 00ISUL1.BFA, the tutorial's DualShock buttons)
#   <project>\for-vita\lotr\xbox\Worlds\01weat1.bfa -> one Xbox level for the texture test (hard link)
#   <project>\for-vita\READ ME - how to copy.txt
# The folder holds game data: never share it. Its own .gitignore ("*") keeps it out of git in every checkout.
# Usage (PowerShell tool): & tools\vita\make_for_vita.ps1 [-Vpk <path>] [-Out <folder>] [-Disc <ps2 files folder>]
# Without a build (a downloaded LOTR.vpk) it fills only the data folder lotr\.
param([string]$Vpk = '', [string]$Out = '', [string]$Disc = '', [string]$XboxDisc = '', [string]$GameVpk = '')
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not $Vpk) { $Vpk = "$repo\build\vita\LOTRTest.vpk" }
if (-not $Out) { $Out = "$repo\for-vita" }
if (-not $Disc) { $Disc = "$repo\disc\ps2\files" }
if (-not $XboxDisc) { $XboxDisc = "$repo\disc\xbox" }
$haveTest = Test-Path $Vpk   # (the test app is optional: a downloaded LOTR.vpk needs only the data)
New-Item -ItemType Directory -Force "$Out\lotr\WORLDS" | Out-Null
Set-Content -Path "$Out\.gitignore" -Value '*' -Encoding ascii
if ($haveTest) { Copy-Item $Vpk "$Out\LOTRTest.vpk" -Force } else { "(no test app - only the game's data, and LOTR.vpk if built)" }
if (-not $GameVpk) { $GameVpk = "$repo\build\vita\LOTR.vpk" }   # the game (src/app)
if (Test-Path $GameVpk) { Copy-Item $GameVpk "$Out\LOTR.vpk" -Force } else { "(no ${GameVpk} - the game is not in the folder)" }
$n = 0
# the PS2 levels: all of them for the test app (0.9 GB); the game itself reads only the prologue's (main.c ps_buttons)
$ps2Levels = if ($haveTest) { Get-ChildItem "$Disc\WORLDS" -File } else { Get-ChildItem "$Disc\WORLDS\00ISUL1.BFA" -File }
foreach ($f in $ps2Levels) {
  $dst = "$Out\lotr\WORLDS\$($f.Name)"
  if (-not (Test-Path $dst)) { New-Item -ItemType HardLink -Path $dst -Target $f.FullName | Out-Null }
  $n++
}
New-Item -ItemType Directory -Force "$Out\lotr\xbox\Worlds" | Out-Null
foreach ($lv in (Get-ChildItem "$XboxDisc\Worlds\*.bf?" | ForEach-Object Name)) {   # every hero's levels (the game)
  if (-not (Test-Path "$Out\lotr\xbox\Worlds\$lv")) {
    New-Item -ItemType HardLink -Path "$Out\lotr\xbox\Worlds\$lv" -Target "$XboxDisc\Worlds\$lv" | Out-Null }
}
New-Item -ItemType Directory -Force "$Out\lotr\xbox\UI" | Out-Null   # the game's fonts (the HUD test)
if (-not (Test-Path "$Out\lotr\xbox\UI\startup.BFF")) {   # the Xbox fonts
  New-Item -ItemType HardLink -Path "$Out\lotr\xbox\UI\startup.BFF" -Target "$XboxDisc\UI\startup.BFF" | Out-Null }
foreach ($ui in (Get-ChildItem "$XboxDisc\UI\*.BFF" | ForEach-Object { $_.BaseName })) {   # every front-end bundle (the game)
  if (-not (Test-Path "$Out\lotr\xbox\UI\$ui.BFF")) {
    New-Item -ItemType HardLink -Path "$Out\lotr\xbox\UI\$ui.BFF" -Target "$XboxDisc\UI\$ui.BFF" | Out-Null }
}
# the games' own tables the menus, HUD and loading screens are drawn from (src/platform/game_tables.c)
if (-not (Test-Path "$XboxDisc\Default.xbe")) { throw "no $XboxDisc\Default.xbe - the Xbox disc's files are needed" }
if (-not (Test-Path "$Disc\SLUS_205.78")) { throw "no $Disc\SLUS_205.78 - the PS2 disc's files are needed" }
if (-not (Test-Path "$Out\lotr\xbox\default.xbe")) {
  New-Item -ItemType HardLink -Path "$Out\lotr\xbox\default.xbe" -Target "$XboxDisc\Default.xbe" | Out-Null }
if (-not (Test-Path "$Out\lotr\SLUS_205.78")) {
  New-Item -ItemType HardLink -Path "$Out\lotr\SLUS_205.78" -Target "$Disc\SLUS_205.78" | Out-Null }
New-Item -ItemType Directory -Force "$Out\lotr\xbox\SOUND" | Out-Null   # the courtyard's sounds (part 7)
foreach ($sf in (Get-ChildItem "$XboxDisc\SOUND" -File | ForEach-Object Name)) {   # every level's sounds (the game)
  if (-not (Test-Path "$Out\lotr\xbox\SOUND\$sf")) {
    New-Item -ItemType HardLink -Path "$Out\lotr\xbox\SOUND\$sf" -Target "$XboxDisc\SOUND\$sf" | Out-Null }
}
$videos = "$repo\out\video"   # the cut-scenes as MP4 (tools/formats/video.py)
if (Test-Path $videos) {
  New-Item -ItemType Directory -Force "$Out\lotr\video" | Out-Null
  foreach ($v in Get-ChildItem "$videos\*.mp4") {
    if (-not (Test-Path "$Out\lotr\video\$($v.Name)")) {
      New-Item -ItemType HardLink -Path "$Out\lotr\video\$($v.Name)" -Target $v.FullName | Out-Null }
  }
}
$langs = "$repo\out\lang"   # the other languages' texts and letters (tools/lang_files.py)
if (Test-Path $langs) {
  New-Item -ItemType Directory -Force "$Out\lotr\lang" | Out-Null
  foreach ($l in Get-ChildItem $langs -File) { Copy-Item $l.FullName "$Out\lotr\lang\$($l.Name)" -Force }
}
New-Item -ItemType Directory -Force "$Out\lotr\UI" | Out-Null   # the PS2 strings and loading screens (DualShock)
foreach ($ui in @('STARTUP', 'UPGRADEA', 'LOADL2', 'LOADL3', 'LOADL4', 'LOADL5', 'LOADL6')) {
  if (-not (Test-Path "$Out\lotr\UI\$ui.BFF")) {
    New-Item -ItemType HardLink -Path "$Out\lotr\UI\$ui.BFF" -Target "$Disc\UI\$ui.BFF" | Out-Null }
}
$built = if ($haveTest) { (Get-Item $Vpk).LastWriteTime.ToString('yyyy-MM-dd HH:mm') } else { (Get-Date).ToString('yyyy-MM-dd HH:mm') }
$readme = @"
LOTR Two Towers - for the Vita (built $built)

This folder holds the game (LOTR.vpk: the bubble "The Two Towers") and the test app (LOTRTest.vpk:
"LOTR Test"). It contains your own game files: keep it to yourself.

1. On the Vita start VitaShell and press SELECT to connect it to the PC (USB cable, or FTP over Wi-Fi).
2. Copy the files  LOTR.vpk  and  LOTRTest.vpk  to  ux0:   (the top of the memory card).
3. Copy the folder  lotr  into  ux0:data   so that you get  ux0:data/lotr/xbox/Worlds/01weat1.bfa  and so on
   (all of it: the Xbox levels for every hero, the menus, the sounds, the cut-scenes in video/, the PS2
   files that name the Vita's buttons; a few GB, it takes a while. If a folder ux0:data/lotr is already
   there, let it be merged/overwritten.)
4. Disconnect. In VitaShell highlight ux0:LOTR.vpk, press X, choose Install. Do the same for
   ux0:LOTRTest.vpk. Then leave VitaShell.

PLAYING: start the bubble "The Two Towers". The buttons are the Xbox controller's, in the same places:
   left stick = move, right stick = camera, CROSS = Xbox A (menus: choose), CIRCLE = Xbox B (menus: back),
   SQUARE = Xbox X, TRIANGLE = Xbox Y (the four attack / action buttons), L / R = the Xbox triggers,
   START = pause, SELECT = Xbox Back, touching the back panel left / right = Xbox White / Black.
   More in docs\how-to-play.md in the project. The game writes ux0:data/lotr/game-log.txt; saved games
   go to ux0:data/LOTR00002. Please copy game-log.txt to the PC (from-vita\<date>\) after playing,
   with photos of anything that looks wrong.

THE TEST APP (only when asked): start the bubble "LOTR Test". Wait for the table; the last line should say "all loaded and started".
   Take a photo. Press X: the screen stays black for up to a minute or two (the app prepares the
   game's graphics programs), then a turning chequered square appears. Take a photo.
   Press X again: pages of the Weathertop textures (stone, earth, trees); LEFT / RIGHT turn the pages.
   Take a photo. Press X again: Weathertop itself - d-pad moves / turns, R / L up / down, SQUARE faster.
   Walk around for a minute, take a photo. Press X again: Frodo, a Ringwraith and Aragorn moving;
   LEFT / RIGHT change their animation. Take a photo. Press X again: the Gates of Moria with falling
   snow and the rippling lake (d-pad as in Weathertop). Take a photo. Press X again: rain in the
   courtyard of Helm's Deep; wait a few seconds for a gust of wind (drops on the lens). Take a
   photo. Press X again: every level in turn, starting where the player starts; TRIANGLE =
   next level (the d-pad walks as before). Take a photo of any that looks wrong. Press O to quit.
6. Connect again and copy  ux0:data/lotr/log.txt  to the PC, into the project folder under
   from-vita\<today's date>\  together with the photos. If the app crashed, also any  ux0:data/psp2core...  file.

More detail and what to do if something goes wrong: docs\vita-testing.md in the project.
"@
Set-Content -Path "$Out\READ ME - how to copy.txt" -Value $readme -Encoding utf8
"for-vita: $Out (app built $built, $n level files)"
