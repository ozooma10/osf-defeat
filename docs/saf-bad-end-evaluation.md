# SAF Bad End — Evaluation & Coexistence with OSF Defeat

Static audit of **SAF Bad End 1.0** (downloaded archive: `SAF_Bad_End.esm`, `SAFBE_MainQuestScript.psc`
2648 lines, `SAFBE_BoardingQuestScript.psc` 359 lines, 86 SAF `.glb` clips) and how it interacts with
OSF Defeat. No in-game coexistence test was run; every claim below is traced to a line in the shipped
source or in this repo. Companion doc: [`saf-surrender-evaluation.md`](saf-surrender-evaluation.md),
which covers the *other* SAF-adjacent mod (NAF Surrender) and the framework/content split.

Line references: `BE:<n>` = `SAFBE_MainQuestScript.psc`, `BQ:<n>` = `SAFBE_BoardingQuestScript.psc`.

## What it is

A **monolithic Papyrus surrender mod**, same shape as NAF Surrender: one quest script owns detection,
pacify, scene state machine and outcomes. Masters: `Starfield.esm` only; it imports `SAFScript` for
animation and has no OSF Defeat handoff.

| | SAF Bad End | OSF Defeat |
|---|---|---|
| Trigger | Below **30 %** of real max health (10–50 %, `SAFBE_GPO_HealthThreshold`), plus a living hostile human within 80 m. Enabled by default. A fall mid-firefight qualifies (BE:344, BE:462) | A Health hit that *would* reach zero; clamped before death. `imminentHealthFraction` (0.25) is a separate pre-lethal signal (`PlayerDefeat.cpp:152`) |
| Pacify | `tgm` for the whole scenario (BE:369, BE:2395), `StopCombat`, docile list, `SetRestrained` | Captive faction + target-list drop + AI suspension; no console toggles |
| Participants | Player only as captive; nearest eligible male humans, randomized; followers and friendly crew restrained (BE:2278) | Player and NPCs via API; NPC auto-defeat opt-in |
| Endings | Release (health → 10 %, enemies re-armed, 120 s survival window), scripted fatal finale, or standing/kneeling execution (BE:1400) | Consequence pack: timed recovery or held lease with watchdog |
| Extras | **Hostile Environment** (default on: skips paired scenes, takes the suit, rolls release-into-hazard vs two fatal poses). **Enemy Boarding** (default off: 3–8 boarders at the ship hatch, BQ:62) | `ship` consequence domain is reserved (`dist/SFSE/OSFDefeat/Consequences/Player/default.json`) |

## Audit findings

1. **Surviving Bad End can cost the player their inventory permanently.** Both capture routes call
   `player.RemoveAllItemsEx(None, False, False, True)` — no destination container (BE:555, BE:903) —
   and `RecoverAfterSurvival` (BE:2240) has no item-return step. NPC weapon theft remembers only the
   base form and creates a replacement (BE:2054), so instance mods are lost. OSF Basic robbery moves
   credits/digipicks into the aggressor's inventory, where they are recoverable.

2. **Release restores control before it restores the encounter.** `EnableControls()` fires first
   (BE:1408); followers can stay restrained and saving stays blocked through the 120 s window. Enemy
   restoration saves Assistance but sets survivors to very aggressive and restores crime factions to
   enemy relations without recording the original bilateral relationship (BE:862) — changes that can
   outlast a survived encounter.

3. **Reload cleanup is unconditional, but narrow.** `ReloadCleanup` (BE:2259, default on) stops SAF
   animation on the player and current followers and clears follower restraint without checking who
   established it. *Correction to the original audit:* it touches only SAF's graph, its own follower
   list and its own toggles — it does not reach OSF Animation or OSF Defeat state. The cross-mod risk
   is to other SAF-based mods, not to OSF.

4. **The nonhuman attacker gate can be bypassed — the 0.3 s wait is dead by construction.** When the
   health event arrives first, `TryTrigger` sets `bBusy = True` (BE:337) *before* waiting 0.3 s for
   `OnHit` to name the attacker (BE:350). But `OnHit` returns at `If bBusy || bSpent` (BE:317) before
   it reaches `lastAggressor = ...` / `fLastHitTime = ...` (BE:321). After the wait, `age` is
   recomputed from the unchanged `fLastHitTime`, so `ag` stays `None`; `humanAttacker = !akAggressor`
   is then `True` (BE:473) and the nonhuman qualification check is skipped entirely. A creature hit
   near human enemies starts a capture whenever the health event wins the race.

## Running them together — verified mechanics

**Nothing in OSF suppresses defeat handling during a Bad End scenario.** OSF's only "another system
owns the victim" gate is `a_victim->GetCurrentScene()` behind `disableInScenes`
(`src/Core/Eligibility.cpp:32`), which **defaults to `false`** (`src/Core/Config.cpp:16`,
`dist/SFSE/OSFDefeat/Settings/default.json:8`). Bad End never uses a vanilla SCEN — it drives SAF
clips, pose furniture and input layers — so the gate would not fire even if enabled. Symmetrically,
Bad End's own guard (`GetCurrentAnimation(player) != ""`, BE:459) reads SAF's graph, not OSF
Animation's, so it cannot see an OSF consequence scene either. Neither side detects the other.

**God mode probably hides OSF's hook for most of the scenario.** Bad End holds `tgm` from trigger to
ending (BE:369). Its own comment — "tgm blocks `DamageValue`" (BE:2163) — is evidence that god mode
suppresses the AV damage write itself, and OSF's detour keys on `kDamage` with a negative delta
(`src/Core/PlayerDefeat.cpp:300`). **Unverified at runtime**: whether the engine's god-mode check sits
before or after `ModActorValue` decides whether the windows below are the *only* overlap or merely the
worst of it. One log line in a coexistence test settles it.

The overlap windows are exactly where Bad End deliberately turns `tgm` off:

| Window | What Bad End does | What OSF does |
|---|---|---|
| **Release** (BE:1410–1426) | `tgm` off → health to 10 % → enemies re-armed → `While !player.IsDead()` for 120 s | Clamps the next lethal hit and starts a consequence. Bad End's loop never sees death, times out, and runs `RecoverAfterSurvival` (BE:2240) — `EnableControls()`, `ReleaseFollowers()`, trigger re-armed — on a player OSF is still holding down |
| **Pre-shot health drops** (`ExhaustPlayer` BE:2167, `SetHealthFraction` BE:2176) | `tgm` off 0.3 s, `DamageValue` loop to ~1 % | Crosses `imminentHealthFraction` → `OnPlayerDefeatImminent` fires mid-scene (`OSFDefeat.psc:106`). A struggle/QTE consumer gets its callback while Bad End owns the input layer |
| **Pose execution** (BE:1459+) | `tgm` off, health ~1 %, executioner fires, `Kill()` as last-resort safety | Clamps the shot, so the player survives the execution — then Bad End's `Kill()` runs. `Kill()` is not an AV-damage path, so OSF cannot clamp it |

**The clean fix is ~30 lines, and both mods already expose the hooks for it.** Bad End publishes
`Bool Function IsBusy()` with the comment "other scripts must not push combat on the player" (BE:304);
OSF publishes `OSFDefeat.DisableProcessing(Bool)` / `IsProcessingDisabled()`
(`dist/Scripts/Source/OSFDefeat.psc:148`), which fails eligibility as `kApiDisabled` ahead of every
other check. A bridge quest that polls or wraps `IsBusy()` and gates OSF processing for its duration
removes all three windows without patching either mod. That is the recommended coexistence answer and
it belongs in a compatibility pack, not in the framework.

## If the beats are adapted for OSF

What is distinctive here and worth having: **the visible hands-up opening** (its own SAF clip rather
than vanilla furniture, so the engine's camera sweep is avoided — BE:490), **attackers walking into
position**, **the environmental/no-partner branch**, and **the independent boarding encounter**.

The encounter body fits OSF's existing held-consequence API unchanged — `recoveryMode: "held"`, lease,
watchdog, `RecoverActor` — as described in [`osf-surrender-port.md`](osf-surrender-port.md). The only
real design decision is **when surrender happens**:

- **Lethal-hit anchored (recommended).** A consequence selected after OSF clamps a would-be-lethal hit.
  Normal combat rules stay intact, the player can still win a fight they are winning, `ResistDefeat`
  remains the agency primitive, and one system owns both the transition and the recovery.
- **Pre-lethal surrender (opt-in).** `RegisterForPlayerDefeatImminent` plus an explicit
  `DefeatActor(player, aggressor)` — `GetDefeatCause` then reports `2 = scripted`, so content can route
  it distinctly. This reproduces Bad End's early surrender, but it takes over fights the player could
  have won, so it belongs behind a content-pack setting that is off by default.

Either way the framework keeps death prevention, the down-state, recovery and the handoff; the pack
keeps the threshold policy, the scenes, stripping and the outcome tree.
