# How to play (The Two Towers on the Vita and the PC)

The game program is **LOTR.vpk** (the bubble "The Two Towers") on the Vita and **lotr.exe** on the
PC. It is separate from the test app (LOTRTest.vpk, "LOTR Test").

## Putting it on the Vita

1. On the PC, the project's `for-vita` folder is filled by `tools\vita\make_for_vita.ps1`. It holds
   `LOTR.vpk`, `LOTRTest.vpk`, a folder `lotr` and a "READ ME - how to copy" note.
2. On the Vita start VitaShell, press SELECT, connect the PC (USB or FTP).
3. Copy `LOTR.vpk` to `ux0:` and the folder `lotr` into `ux0:data` (so that
   `ux0:data/lotr/xbox/Worlds/01weat1.bfa` exists). It is large and takes a while.
4. In VitaShell highlight `ux0:LOTR.vpk`, press CROSS, choose Install.
5. Start the bubble "The Two Towers".

The game needs the shader compiler `ur0:data/libshacccg.suprx` like the test app
(docs/vita-testing.md says how to get it).

## Starting the PC version

`build\pc\lotr.exe` (or `lotr.exe C:\path\to\disc`) - the data folder is the one holding
`xbox\default.xbe`; by default the program looks for `disc` next to it or a few folders up. Saved
games go to `lotr-saves` beside the data folder.

## The buttons

The game reads the Xbox controller. Every button is where it is on the Xbox pad, and what each
one does comes from the game's own controller table (read from your Default.xbe), so it is the
original layout:

| Xbox button | Vita | PC keyboard | PC game pad (Xbox layout) | in a level |
|---|---|---|---|---|
| left stick | left stick | W A S D | left stick | walk / run |
| right stick | right stick | I J K L | right stick | the view round the hero (the port's; on the Xbox it attacks: `stick-attack` in game.txt) |
| A | CROSS | X or Space | A | speed attack; fires while L is held; menus: choose |
| B | CIRCLE | C | B | physical (knock-back) attack; menus: back |
| X | SQUARE | Z | X | block / parry |
| Y | TRIANGLE | V | Y | fierce attack (breaks shields); held: the devastating attack, once bought |
| left trigger | L | Q | left trigger | ranged attack (bow, throwing axes) |
| right trigger | R | E | right trigger | killing move (on an enemy that is down) |
| Black | D-PAD DOWN (the port's) | O, or arrow down | right shoulder | jump back |
| White | - | U | left shoulder | block, as X |
| Start | START | Enter | Start | pause menu |
| Back | SELECT | Right Shift or Backspace | Back | the frames-per-second number on / off (the port's; remembered) |
| d-pad | d-pad | arrow keys | d-pad | menus (down, in a level: jump back) |

(The attack names are the game's own texts: "Fire/Speed Attack", and the devastating attack is Triangle held. The
source's PBTN_SPEED and PBTN_FIERCE are the wrong way round. Handlers: Xbox 0x9A8E0-0x9AF00. The combos
are the game's own: they are bought in the shop between levels and shown there.)

On the menus: the d-pad or left stick moves, CROSS chooses, CIRCLE goes back, START also chooses.
On a PS TV with a DualShock, L1 / R1 are White / Black and L3 / R3 the stick clicks. The Vita's back panel does nothing
(until 2026-12-03 its right half was the jump back, and fingers resting there made the hero leap); `back-touch` in game.txt
brings it back.

The right stick turns the view round the hero; walls pull it in. Let go, it stays while the hero stands and glides back to the
game's own view when he runs on. The levels were made for that view: turned far round, the scenery ends in places (Fangorn).

## How a game goes

The start-up screens, then the main menu ("press start"), New Game, the difficulty, then the
prologue (Isildur at Mount Doom; on the very first start, without a saved game, it starts at once).
After each level: the results, the shop (buy new moves and upgrades with the experience), the map
of Middle-earth (choose the next place and, later, the hero: Aragorn, Legolas or Gimli), the level.
The results and the shop ask whether to save; saved games go to `ux0:data/LOTR00002` (Vita).
Load Game on the main menu loads them.

Before each level its film plays (the cut-scenes in `ux0:data/lotr/video`), CROSS, CIRCLE or
START skips it. CIRCLE also skips the cut-scenes that play inside a level. Between the menus and a level the screen shows the PS2 loading picture for a
moment.

## Settings (game.txt)

A text file `ux0:data/lotr/game.txt` (PC: in the data folder, or on the command line with `-`)
can hold words that change how the program runs. Normally there is none. `novideo` skips the
films, `mute` keeps it silent, `log-hero` writes the hero's position to the log every second. `no-blur` switches
off the motion blur in cut-scenes (only for comparing).
`auto` makes it play by itself (for tests: every level for 60 s, then the next).

Smoothed edges (Vita): the picture is drawn with 4 samples a pixel (measured in one level: 58 frames a second against 60 plain).
`LOTR_MSAA=0` in game.txt draws it plain, `LOTR_MSAA=2` with 2 samples.

Language: the title asks for it (left / right, CROSS or START) when the data folder has `lang/` (`index.txt` and each language's `<code>.txt` and `<code>.glyphs`:
`python -I tools/lang_files.py out/lang <TooTawersRecomp>`, then to `ux0:data/lotr/lang/`; 38 languages beside English, the row shows
the one pointed at and its neighbours, a language with letters of its own under its English name until it is chosen); CIRCLE on the main menu comes back to it. All texts and subtitles
and the spoken lines in the levels and their scenes; the films speak English (with subtitles). Some words are pictures and stay English
("perfect", "upgrade points", "Level").

Films: in the options from the main menu or the map, "Extras", "Films": all of them, in the story's order, then the disc's extras.

The language, the volumes and the subtitles chosen in the options are remembered when the game is closed; the difficulty is in the saved game.

Impossible: the fourth difficulty, right of Expert on the new game's row and in the options. It is the game's Expert with one rule more: a blow on a hero
with more than half his health leaves him half at most (and never fells him), a blow on a hero with half or less fells him. So any enemy's second blow
is the end, until a potion brings him over half again. The saved game knows three difficulties only, so Impossible is kept with the options: while it is on,
every saved game of Expert plays on Impossible (the options' Difficulty row shows it and changes it). Three trophies are for it; none of them is needed for the platinum.

Characters: in the options from the main menu or the map, "Extras" (where the Xbox has the vibration), RIGHT to "Characters", CROSS.
All 49 of the game's characters with what they hold, going through their movements one after the other. LEFT / RIGHT: who. UP / DOWN:
the movement before or after, which then goes round and round; CROSS: all in a row again. The left stick turns him and goes up and down
him, the right one brings him nearer. CIRCLE: back.
(Until 2026-12-06 TRIANGLE here put one of 17 of them into Aragorn's place. That is gone: the extra heroes below took its place.)

Extra heroes: on the character select (a place on the map chosen, from the Gates of Moria on), once Isildur is unlocked (the last level and
the secret one done): RIGHT from Isildur goes on to Boromir, Gandalf, Frodo, Lurtz, Elrond, the Berserker and Sauron, then to Gimli; LEFT the other way.
Each is a hero of his own, as in the Extra Heroes mod of TooTawersRecomp: he plays as the fourth hero (Isildur's levels, moves to buy and strength), starts at
level 1 with nothing bought and keeps his own experience, upgrades and finished levels. Theirs are kept in `HEROES.SAV` beside the saved games, one set
for all saved games, written when a game is saved; a saved game itself always holds Isildur's, so it is the same with or without them.
He is drawn with his own model, weapons, stance, walk and blows, in a level's scenes too. Gandalf and Sauron have no bow: their shot is a bolt of light, blue and red
(it strikes as an arrow does). Frodo and the Berserker have no bow either: they throw stones (the level's thrown rock; they too strike as arrows do). Lurtz shoots with his own bow.
Not yet as the mod: their own lines on the select, their shots (Gandalf's and Sauron's bolt, Frodo's stones), their names in the shop, Frodo's smaller moves.
`heroes` in game.txt offers them (and Isildur) from the start; `level N extra K` goes straight into a level as one (tests).

Survival: in the options from the main menu or the map, "Extras", "Survival", CROSS. Waves of enemies without end on the ground floor of the
tower of Orthanc, each bigger and tougher, every fifth with a troll; after a wave some health and arrows come back. From the map with your
hero's own upgrades, from the main menu with all skills. The best result is kept. Experience from it is not.

Versus (work in progress): on the main menu, "Versus", CROSS. Its set-up: Mode (Deathmatch; Find the Shield: a shield lies somewhere on the map - the line under the banner says how far
and which way from player 1, the word SHIELD stands over it - and no blow counts until somebody walks onto it; its carrier, with SHIELD over
his mark, deals a third more; felling the carrier is a point and the shield lies somewhere new, the carrier felling the other is two points,
the first to the "Rounds to win" number wins; Troll Battle (2) or (4): cave trolls with more health, two or four each for himself,
in Balin's Tomb or on Amon Hen; Team Deathmatch: players 1 and 3, orange, against 2 and 4, red; Free-for-all of three or of four, each for
himself - players 3 and 4 have a "Player 3" and "Player 4" row for their figure and are the third and fourth controller when connected, else the bot; every hero has his health under his mark, a round ends when one side is left), Player 1 and Player 2 (the four heroes and seventeen of the game's other characters; the other
players are player 1's hero again, any other of the four heroes or any of those seventeen, beside any hero; they move and strike as
player 1's hero does, with their own figure and weapons. Players 3 and 4 have a smaller health sword under players 1 and 2's, each with a small gauge beside it; player 2's gauge is at the bottom right), Arena (twelve levels, without their story), Rounds to win (3, 5, 7) and "Player 2 is": Automatic (a second
controller when one is connected, else the bot), Bot, Controller. With three or four players there is a "Player 3 is" and a "Player 4 is" row too, the same choices for
the third and fourth controller (Controller with none connected: he stands still); the Co-op screen has the same two rows. LEFT and RIGHT change a row, CROSS on "Start Match" or START begins. On Amon Hen, in Fangorn Forest, on the
Plains of Rohan, the Breached Wall and in the Hornburg Courtyard a few of the level's orcs and Uruk-hai are in the arena (other ones each match, eight at most, never in a
Troll Battle): they fight whoever is near, their blows count only in a round, the slain stay so for the match and count for whoever stood nearest. The "Orc with shield" has a shield that halves every
blow on him until it breaks (six blows; one of 100 or more counts twice); it is whole again each round. A round
begins with a countdown and ends when one's health is gone; "P1" and "P2" stand over the heroes, player 2's health sword is at the top right.
After the match its results stay until a button is pressed; then the main menu and the game in progress are back as they were. Nothing of a
match is saved and its level gives no story trophies (a match has its own: rounds and matches won, as whom, in which mode). `p2pad=N` in game.txt takes controller port N for player 2.

Co-op (work in progress): on the main menu, "Co-op", CROSS; then "New Game" or "Load Game" with CROSS. "Players" is 2, 3 or 4 (with 3 or 4 a
"Player 3" / "Player 4" row for each one's figure; they are the third and fourth controller when connected, else the bot). A second hero plays the levels beside
the first: a bot that keeps by player 1 and fights the enemies near, or a second controller ("Player 2 is"). "Player 2" makes him somebody else
of the cast where the hero in play allows it (Aragorn, Isildur, the extra heroes); "Player Icons" puts P1 / P2 over the heroes; "Camera Zoom"
lets the camera draw back as the two part. When he falls he stands again beside player 1 after eight seconds with half his health; left far
behind, he is put beside player 1. The level is lost when player 1 falls, as alone. A game begun or loaded from the main menu's own rows is for one.

Cheats: in the options, "Extras", "Cheats", CROSS. The first five are switches and stay on until they are switched
off or the game is closed; the others (health, arrows, experience, skills) need a level: pause it, Options, Extras. What they give is
saved with the game. The sixth, "Replay finished levels", is no cheat but the map's and is remembered: on the Xbox a level that is done can be chosen
again only once Orthanc, the last one, is done (the Prologue and Weathertop not at all before; the others with a hero who has not done
them). With it on, at once.

## When something goes wrong

(The public download is built with `LOTR_RELEASE`: it writes no log and takes none of the tests' words in game.txt; build it yourself without that for a log.)
The program writes `ux0:data/lotr/game-log.txt` (the one before is kept as
`game-log-previous.txt`). Copy it to the PC (`from-vita\<date>\`) with photos of what looked wrong.
The log's last lines say how fast each level ran ("FPS ..."), and in automatic runs (`auto`) every 10 s in a level a
"TIME" line says where the time goes (game, level, characters, particles).

## What is not there yet

- No rumble (the Vita has no motors).
- A first start goes straight into the prologue, as on the Xbox. With a saved game there, it opens the main menu.
