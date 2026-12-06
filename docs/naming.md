# Renamed fields and functions

Many fields and functions were first named after their offset or address in the original
(`f304` = the field at +0x304, `rain_set_4b890` = the function at 0x4b890), because their
meaning was not known yet. Once it became clear, they were renamed. This list maps the old
names to the new ones, so that older notes in `RECON.md` and `docs/` still make sense.
The address comments (`/* 0x4b890 */`, `+0x304`) stay in the code next to the new names.

Names that are still offsets are fields whose meaning is not certain yet. Their comments say
what is known.

## `Obj` (src/game/world/object.h)

| Old | New | Offset (PS2 / Xbox) | Why |
|---|---|---|---|
| `f304` | `arrow_count` | +0x308 / +0x304 | The HUD shows it as the arrows left; `SetProjectiles` caps it (`max_arrows`); survival mode refills it. |
| `f334` | `melee_range0` | +0x334 / +0x330 | Set from the enemy record's `melee_range[0]` (actor_create.c). |
| `range_330` | `attacker_range` | +0x330 / +0x32c | Set from the enemy record's `attacker_range`. |
| `range_338` | `melee_range1` | +0x338 / +0x334 | Set from `melee_range[1]`. |
| `range_33c` | `melee_range2` | +0x33c / +0x338 | Set from `melee_range[2]`. |
| `f464` | `script_controlled` | +0x464 | Set while a cinematic holds the character (0x86a30 / 0x86a90, bard_game.c). |
| `f4ee` | `blast_launched` | +0x4ee | Set when an explosion throws the character (StruckByExplosion, 0x834b0); cleared by Ressurect. |
| `f4f0` | `burn_started` | +0x4f0 | Set when gradual burning begins (gradual_burn.c). |
| `f4f8` | `burn_lit` | +0x4f8 | How many of the burning bones are lit so far. |
| `f500` | `on_hud_meter` | +0x500 | Set by `IncHelmsDeepHUD`, cleared by `DecHelmsDeepHUD` / `ObjectDie`: counted on Helm's Deep's meter. |
| `timer528` | `fall_timer` | +0x528 | `Fall(name, t)`: when it runs out the character falls (flags +0x49c bit 6). |
| `timer52c` | `stand_up_timer` | +0x52c | `StandUp(name, t)`: when it runs out the character stands up again. |

Kept as offsets for now (meaning not certain): `f3b0`, `f440`, `f465`, `f466`, `f498`,
`struck_i40`, `struck_b44`, and the flag bytes and words `flags100`-`flags102`, `flags110`,
`flags114` and `flags49c`, whose bits are described where they are used.

## `GameCamera` (src/game/camera/camera.h)

| Old | New | Offset (Xbox) | Why |
|---|---|---|---|
| `b18a` | `allow_hero_cam` | +0x18a | Set by the script command `AllowHeroCam` (cameraobj.c); on after `initialize`. |
| `b18c` | `allow_arrow_cam` | +0x18c | Set by `AllowArrowCam`; off after `initialize`. |

Kept as offsets: `b188` (its role in the solve is described in the header), `q314`, `q31c`
(only cleared), `dbg8d`, `dbg8e`.

## Looked at, nothing renamed

- `src/game/world/actor.h`: no offset names left.
- `src/game/world/service.h`: `f18`, `u1c`, `o20` of the Helm's Deep damage service are stored
  but never read by the game, so there is nothing to name them after.
- `src/game/player/player.h`: `f0e8`-`f0f8`, `f104`, `f111`, `f1d4` are only cleared by
  `initialize`; their use is not known yet.

## `PfxCamera` (src/game/fx/pfx.h)

| Old | New | Offset (Xbox ClCamera) | Why |
|---|---|---|---|
| `m670` | `view` | +0x670 | The view matrix: billboards take their depth from it, and the port builds it from the eye and its right / up / forward axes (pfxdraw_gl.c). |

Kept: `m430` (which matrix the Xbox keeps there is not confirmed), `unk90` (only zeroed), and
the `c60`..`c70` names in comments, which are the Xbox's vertex shader constant registers.

## Also looked at, nothing renamed

- `src/game/hud/hud.h`: `fbc`, `fc0` of `HudControl` are never read; `pad25` is padding.
- `src/game/frontend/frontend.h`: `f21c` (only cleared), `f224` (set to 1.0 when the character
  select opens; its use is not known), `f598` (only cleared).

## `RainData` (src/game/world/weather.h) and its functions

Checked against the PS2 executable's named `ClRain` setters, which write the same words of
`ClRain::smData` (PS2 0x55d640, Xbox 0x40f830).

| Old | New | Xbox | Why |
|---|---|---|---|
| `f838` | `drop_interval` | 0x40f838 | `setDropsPerSecond(n)` stores 1 / (n x 1666.67): the seconds between drops. |
| `f83c` | `drop_speed` | 0x40f83c | `setDropVelocity`; `getDefaultDropVelocity` is 30, the rain's value. |
| `f840` | `drop_alpha_top` | 0x40f840 | `setDropAlphaRange`'s first argument; `wSetRainDropAlphaFactor` passes the default top alpha there. |
| `f844` | `drop_alpha_bottom` | 0x40f844 | Its second argument, the default bottom alpha. |
| `f888` | `spawn_radius` | 0x40f888 | `setSpawnRadius`; `getDefaultDropSpawnRadius` is 60, the rain's value. |
| `rain_set_4b890` | `rain_set_drop_alpha_range` | 0x4b890 | It is `setDropAlphaRange`. |

Kept: `f858`, `f85c`-`f864` and `rain_set_4b910` (the Xbox's own setter for them has no PS2
counterpart with a name), `f878`, `f87c`, `f88c`, `f8ac`, `f8b0`, `f8e0`, and the wind's
`f9dc`-`f9e4`.

## More fields (checked in the PS2 executable's decompiled code)

| Old | New | Where | Why |
|---|---|---|---|
| `Obj.f465` | `is_flocker` | +0x465 | Only `CAnimObj::setIsFlocker` writes it. |
| `Obj.f466` | `weapon_on` | +0x466 | A data trigger of kind 4 in the animation sets / clears it, `SetNextAnim` clears it, and Weapon2World only tests the weapon while it is set. |
| `Brain.b242` | `targets_player` | +0x242 | `ClTargetDetector::PickTargets` sets it to "the target is the player". |
| `ProjectileObj.f538` | `blocked` | Xbox +0x538 (PS2 +0x548) | `ClProjectileObj::block` sets it when the projectile glances off a blocking character. |

Looked at and kept: `Obj.f440` (stores the collision message's +0x14 word, which every ported
sender sets to 0), `f3b0` and `f498` (only set or cleared, never read), `Brain.f11c`, `b120`,
`b247`, `ProjectileObj.f53a` and `f5b0` (their comments now say what they do).

## Numbers that became names

- **Messages** (`MSG_*`, `world/object.h`): numbers 0x00-0x18 are the script events (the
  `event_names` table in `world/scriptobj.c`), the higher ones are named after the PS2's
  `MessageManager` function that sends them or what every handler does with them. Numbers
  without a certain meaning (0x19-0x1b, 0x1d-0x1f, 0x21, 0x24, 0x26, 0x27, 0x2a, 0x2c, 0x2f,
  0x32, 0x35, 0x37 and up) are still numbers.
- **What an object is** (`OBJ_IS_*`, `flags114`): the PS2's `CEngineObj::isA(kind)` tests bit
  `kind` of +0x114; each name follows the constructor that sets the bit.
- **Animation and brain inputs** (`INP_*`, `world/inputs.h`): the game's own names from the PS2
  executable (`gAnimInputNames`, `gBrainInputNames`).
- **Character flags** (`ACTOR_BLOCKING`, `ACTOR_ON_GROUND`, `ACTOR_ON_SCREEN`, `flags49c`): the
  three bits whose meaning is certain; the others are still numbers.

## Files

`world/actor_bindings.c` (3,467 lines) was split by topic, without changing any code:
`actor_bindings.c` (general commands, shared helpers, the install table),
`actor_bindings_combat.c`, `actor_bindings_brain.c`, `actor_bindings_anim.c` and
`actor_bindings_bosses.c`. The helpers they share are declared in
`actor_bindings_internal.h`.
