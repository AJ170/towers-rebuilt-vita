# Script system: engine <-> scripts

Status (2026-11-20): VM + C API ported and verified (docs/verification.md). This page is the
map for the next steps: how the engine calls scripts, what the scripts call back, and the
order to port it in.

## Engine -> scripts: ClScriptVM (PS2 0x1ce030-0x1cf260)

- `SetScriptData(uchar*)` 0x1ce9a0 - loads the level snapshot (asset tag 400, docs/lua-vm.md):
  pointer fix-ups, `L+0x18 = 500`, `L+0x1c = m_aLibFunctions`; optional remote debugger.
- `RegisterEventHandlers(ClScriptObj*)` 0x1cf160 - `obj+8` = the object's name (char*). The
  global of that name is the object's Lua table; for each of the 25 event names
  (`scaEventHandlerNames`) it checks whether the table holds a function there and returns a
  bit mask (bit n = event n handled).
- `CallEventHandler(ClScriptObj*, ushort event, CMsg*)` 0x1ceba0 - sets `mpCurrentObj`
  (`GetCurrentObject` 0x1ceb90, used by the bindings), looks up `table[handler name]`, pushes
  `self` (the table again, by name) and the event's arguments from the CMsg, then
  **`lua_call(L, n, 0)`** (protected); on an error prints the message (simErrStrs ring) and
  a call-stack trace. Event 9 (anim callback) / 10 (brain callback) take the handler name
  from `scaAnimCallbackHandlerNames` / `scaBrainCallbackHandlerNames` indexed by `msg+0x1c`.
- `tick(float ms)` 0x1ce890 - per-frame statistics only (ops/s, calls/s), resets counters.

Events (`scaEventHandlerNames`, index = event number) and the arguments pushed after `self`:

| # | handler | args (CMsg offsets) |
|---:|---|---|
| 0 | OnTrigger | number(int +0x0c) |
| 1, 2 | OnSpawn, OnDie | - |
| 3 | OnWeaponCollide | string(name of obj +0x04, or 0x371b48 if none), number(int +0x18) |
| 4 | OnRecoil | (not handled: default case, prints an error) |
| 5-8 | OnAlert, OnUnalert, OnInitAnimMachine, OnInitBrainMachine | - |
| 9 | OnAnimStateEnter / anim callbacks | by +0x1c: 2 -> name, n(+0x18); 0/1 -> name, n(+0x18), 0, n(+0x20), f(+0x24), name(+0x30) or nil |
| 10 | OnBrainStateEnter / brain callbacks | by +0x1c: 2 -> name, n(+0x18); 0/1 -> name, n(+0x18), 0, n(+0x20) |
| 11-15 | OnObjectCollide (x2), OnObjectEnter, OnObjectExit, OnObjectRemained | string(name of obj +0x04) |
| 16, 17 | OnCinematicEnd, OnPrepProjectile | - |
| 18 | OnFireProjectile | number(int +0x0c) |
| 19 | OnLandProjectile | f(+0x14), f(+0x18), f(+0x1c) |
| 20-22, 24 | OnHideProjectile, OnInit, OnKillingBlow, OnBreakShield | - |
| 23 | OnNPCDroppedOff | string(name of obj +0x04) |

(ClScriptObj / CMsg layouts to be confirmed when the object system is ported.)

## Scripts -> engine: the bindings

`tools/formats/bindings_survey.py` -> `out/bindings.tsv` (static: every LIBCALL of every
level's bytecode, binding index resolved by a stack simulation; 0 unresolved sites).

- **383 of the 500 bindings are called** by the shipped scripts (78,165 call sites over the
  15 PS2 levels); ~100 KB of MIPS. 117 are never called - not ported.
- They are thin wrappers (typically 100-400 bytes): `GetObj(name)` or
  `ClScriptVM::GetCurrentObject()`, argument checks, then one engine call. The real work
  sits in a few engine classes:

| engine side | used by (examples, call sites) |
|---|---|
| `CAnimMachine` / `CBrainMachine` (+ `CStateRule`) | AddAnimRule 13,241, AddBrainRule 10,295, AddState 5,768, AddBrainState 4,081, AddTransition 2,739, masks, branches - the per-object animation and AI state machines, built by OnInitAnimMachine / OnInitBrainMachine |
| `EventManager::Event*` | PassBrain, SetMotionState, Lock/UnlockHeading, Activate/Deactivate, Attack, StandUp, Fall, Wait, Bump, StopActor ... |
| `MessageManager` | Trigger 1,953, FlagAttacking (DeferMessage) |
| object queries | ObjGetPosition, ActorGetTarget, Probe, GetGlobal ... |
| `ClPlayer` / `CActor` | WeaponCollisionOn (1.8 KB), CauseDamage, Bleed, ReportCurrentStance |

## Port order (Phase 1 continued)

1. Object model + names: `CObj` / `CEngineObj` / `ClScriptObj`, `GetObj`, object lists of
   a level (needed by every binding and by the dispatch).
2. `ClScriptVM` dispatch (above) + `MessageManager` (Trigger, DeferMessage) - first
   end-to-end: a level loads, objects register handlers, OnInit runs.
3. `CAnimMachine` / `CBrainMachine` / `CStateRule` construction bindings (the bulk of the call
   sites run once per object at init) - then their per-frame evaluation.
4. `EventManager` events by frequency, then the remaining bindings by call-site count.

Every step is verified like the VM: oracle tests on the Xbox code with real level data.
