# OSF Defeat

OSF Defeat is a native **defeat framework** for Starfield, inspired by Skyrim's Acheron model and built on [CommonLibSF](https://github.com/Starfield-Reverse-Engineering/CommonLibSF).

When a lethal Health hit would kill the player, OSF Defeat keeps them down while their companion and the fight around them determine what happens next. The framework includes `OSFDefeatCore.esm`, three stock consequences and recovery. An encounter pack can take over when its conditions match. NPC defeat is available through the Papyrus API and opt-in automatic defeat for hostile NPCs.

## Features

- Lethal-damage clamp at the verified `ActorValueOwner::ModActorValue` hook site (`HookTrigger.md`), on the **Health** gauge.
- Player defeat: down/recovery state with combat suppression, JSON-selected consequence, and co-save recovery.
- NPC defeat: the live-validated per-actor down/recover recipe via the `DefeatActor`/`RecoverActor` verbs, plus opt-in auto-defeat for hostile NPCs (`npcAutoDefeat`).
- Aggressor attribution, including the script/null path via `currentCombatTarget`.
- 3D-reload re-assert (`Actor::Set3D`) so defeat state survives cell change / save load / `coc`.
- Robot/turret + hostility classification (`ClassifyActor`, `IsNonFlesh`, `IsHostile`) for NPC routing.
- **Defeat cause** (`GetDefeatCause` / `GetLastPlayerDefeatCause`): Health-down vs scripted,
  persisted — content can route a scripted/capture defeat differently from a beaten one.
- **Struggle primitives**: `OnPlayerDefeatImminent` fires below a configurable health fraction;
  `ResistDefeat` opens a no-defeat grace window (vanilla lethality) for QTE/struggle content.
- Defeat/recovery, AI-suspension, captive-faction, capture, and defeat-lease verbs backed by `DefeatRegistry` and OSF shared persistence.
- **Defeat lease + watchdog**: content acquires a held down-state under a stable holder ID with a deadline
  (`AcquireDefeatLease` / `ReleaseDefeatLease`, or `recoveryMode: "held"` in consequence JSON); a lapsed
  lease force-recovers and logs the defaulting consumer so broken content cannot strand the player.
- **Emergency escape / safe uninstall**: `cgf "OSFDefeat.ForceRecoverAll"` recovers resolvable
  actors, resumes framework-suspended AI, removes owned captive-faction memberships, and reports unresolved records to retry.
- **Legible death boundary**: every deliberate player passthrough (processing disabled, in-scene,
  resist window…) logs its reason; `explainDecisions` adds NPC passthroughs and full
  consequence-selection detail (per-consequence filter reasons + the priority/weight roll).
- Player defeated/recovered/consequence-started Papyrus events.
- Framework settings and player consequences under `Data/SFSE/OSFDefeat/` (`"version": 1`, with
  stable `id` separate from `displayName`).
- Central `Overrides.json`: users tune any installed consequence (enabled/weight/priority) by stable ID
  in one file, without editing pack files.
- `ReloadJSON` Papyrus helper to hot-reload settings/consequence/override JSON without a restart.
- The optional [Basic Consequences pack](pack/README.md) adds six outcomes in a separate ESM. The core works with its documented runtime dependencies and supplies its own outcomes.

## A defeat with the core installed

1. The lethal hit leaves you down. The framework remembers who hit you, your cell and the eligible encounter before it pacifies combat. A nearby active companion gets a short chance to reach you once the fighting clears. A successful rescue gets you back up at 40% Health.
2. If a verified hostile attacker controls the site, the reserved encounter gets its turn. With only core content, security with a valid bounty can send you to vanilla jail. A human attacker can take 10% of your credits, capped at 2,500, directly into their inventory. Other encounters end in a wounded retreat. If the fight remains contested or the attacker cannot act, the core skips captor outcomes.
3. Wounded recovery restores 25% Health with a 30-second truce. The core looks for a safer nearby position and can try a verified nearby home-ship hatch after a repeat down. If it cannot verify a destination, you wake where you fell. A warning appears when you wake. Attack during wounded withdrawal and the next lethal hit in that fight can kill you. Once combat ends, a later fight can trigger defeat again. Companion rescues retain their usual recovery protection.

Turn **Fatal re-engagement** off in the OSF Defeat gameplay options to allow repeated wounded recoveries after attacking. The setting applies when you next wake. You can also turn companion rescue or wounded retreat off. Turning wounded retreat off gives an ordinary full-Health wake for stock rescue and retreat.

**Adding an encounter.** A pack can reserve a site-specific opportunity through its normal conditions and priority. After the companion check, its quest gets eight seconds to inspect the actual site and accept. A missing quest, refusal, timeout or load during preparation gives you the wounded recovery in place. The framework selects once per defeat and spends a rule's cooldown only when it commits. The [Papyrus API guide](docs/papyrus-api.md#author-a-quest-that-can-decline) includes a working quest pattern.

With the shipped priorities, verified airlock admission (15) outranks the broad Shadows aftermath (11), core robbery (1) and wounded retreat (0). Core security custody (21) takes priority at an eligible security defeat. If its quest finds no live bounty, it declines to wounded recovery. Players can change these priorities in `Overrides.json`.

## Current Architecture

| Layer | Purpose |
|---|---|
| `Core/PlayerDefeat` | ModActorValue clamp (player + opt-in NPC), attribution, and player consequence orchestration. |
| `Core/PlayerAftermath` | Companion assessment, quest offers, committed ownership, and protected recovery after a failed handoff. |
| `Core/Recovery` | Automatic recovery timers, recovery holds, defeat leases, and a direct post-Main-update watchdog tick every 500 ms. |
| `Core/Decision` | Robot/turret classification + hostility, for NPC routing and the auto-defeat gate. |
| `Core/Reattach` | `Actor::Set3D` hook that re-asserts down-state on 3D reload. |
| `Core/Consequence` | Loads and selects player consequence JSON. |
| `Core/Config` | Loads global framework settings from `SFSE/OSFDefeat/Settings`. |
| `Core/Eligibility` | Decides whether an actor pair may enter defeat. |
| `Core/DefeatRegistry` | Thread-safe active-defeat store. |
| `Core/Defeat` | Defeat/recovery and AI-suspension verbs. |
| `Core/Capture` | Persistent captor-to-captive relationships layered over defeat. |
| `Core/Persistence` | OSF Animation persistence client (`OSFD`), including automatic-recovery and lease deadlines. |
| `Core/RuntimeMutation` | Coordinates mutations with persistence snapshots, exposes the engine task queue, and invalidates work from a prior save. |
| `Core/Events` | Player defeated/recovered/consequence Papyrus event registration. |
| `Engine/Engine` | Starfield primitives for player and NPC down/recovery state. |
| `Papyrus/Functions` | Native bindings for `OSFDefeat.psc`. |

Worker/VM callbacks submit actor mutations through `RE::BSService::TaskQueue::AddTask`.
This is the engine's queue; Defeat has no command buffer or polling thread. The queue can execute
inline on its drain owner, so damage hooks submit defeat only **after the original health write
returns**, and the 3D hook submits re-assertion after the original attach. Early-boot submissions
are rejected while native queueing is disabled. Recovery runs directly after Main update.

## JSON

Default files ship in `dist/SFSE/OSFDefeat` and deploy to `SFSE/OSFDefeat`.
At runtime, settings, consequences, and overrides use `<Starfield.exe directory>/Data/SFSE/OSFDefeat`.
MO2 supplies installed mod content through that game's virtual `Data` directory.

Framework settings example (`Settings/default.json`). The shipped file comments these keys out so an
update never overwrites a user's choices; remove the `// ` prefix from keys you want to set:

```json
{
  "version": 1,
  "processingEnabled": true,
  "disableInScenes": false,
  "defaultAutoRecoveryDelaySeconds": 8.0,
  "npcAutoDefeat": false,
  "npcAutoDefeatIncludeRobots": false,
  "applyCaptiveFactionOnPlayerDefeat": false,
  "recentHostileAttackerRadius": 4096.0,
  "explainDecisions": false,
  "watchdogSeconds": 600.0,
  "excludedLocations": [],
  "excludedQuests": []
}
```

Player consequence example:

```json
{
  "version": 1,
  "id": "example.down_then_recover",
  "displayName": "Down Then Recover",
  "priority": 0,
  "weight": 1,
  "autoRecoveryDelaySeconds": 8.0,
  "recoveryHealthFraction": 1.0,
  "recoveryMode": "automatic",
  "enabled": true,
  "cooldownSeconds": 0.0,
  "oncePerLocation": false,
  "domain": "onfoot"
}
```

A defeat ends one of two ways: `RecoverActor` brings the actor back on `recoveryHealthFraction` of
their maximum Health (`1.0` = full, the default), and `KillDefeatedActor` is the **fatal exit** that
releases death prevention and lets the engine commit the death the clamp stopped — for executions,
hazard deaths and any ending the victim is not meant to survive.

Selection filters first (disabled, off-domain, cooldown, once-per-location, conditions), then the
highest `priority` tier wins with weighted random among ties. A legacy rule dispatches its
resolvable quest and broadcasts the started event. A rule with `"requiresAcceptance": true`
broadcasts that event after the quest accepts. `"domain": "ship"` is schema-reserved
for the ship-defeat milestone. `Overrides.json` (root of `SFSE/OSFDefeat/`) lets users override
`enabled`/`weight`/`priority` per consequence ID in one place.

`excludedLocations`, `excludedQuests`, and consequence `locations`/quest-state gates are reserved
schema fields. This CommonLibSF build does not yet expose proven safe engine seams for them, so
non-empty authored gates are warned and parked; they never call the known-unmapped location thunk.

## Papyrus API

The declarations live in `dist/Scripts/Source/OSFDefeat.psc`, with compiled output in `dist/Scripts/OSFDefeat.pex`.

Actor mutations use the native engine queue. A true return confirms dispatch, so check the
corresponding state or callback before a dependent action. `ResolvePlayerAssessment`,
`AcceptPlayerConsequence` and `DeclinePlayerConsequence` decide ownership synchronously.
A true result authorizes that decision immediately.

```papyrus
Bool Function DefeatActor(Actor akVictim, Actor akAggressor = None) global native
Bool Function RecoverActor(Actor akActor, Bool abResumeAI = True) global native
Bool Function ScheduleAutomaticRecovery(Actor akActor, Float afDelaySeconds) global native
Bool Function HoldRecovery(Actor akActor) global native
Float Function GetAutomaticRecoverySecondsRemaining(Actor akActor) global native
Bool Function SuspendActorAI(Actor akActor) global native
Bool Function ResumeActorAI(Actor akActor) global native
Bool Function AcquireDefeatLease(Actor akActor, String asHolderId, Float afTimeoutSeconds = 0.0) global native
Bool Function ReleaseDefeatLease(Actor akActor, String asHolderId) global native
String Function GetDefeatLeaseHolder(Actor akActor) global native
Bool Function ForceRecoverAll() global native
Int Function GetDefeatCause(Actor akActor) global native
Int Function GetLastPlayerDefeatCause() global native
Bool Function ResistDefeat(Actor akActor, Float afSeconds) global native
Bool Function IsResistingDefeat(Actor akActor) global native
Int Function RegisterForPlayerDefeatImminent(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerDefeatImminent(Int aiToken) global native
Bool Function IsDefeated(Actor akActor) global native
Bool Function IsActorAISuspended(Actor akActor) global native
Actor[] Function GetDefeated(Bool abLoadedOnly = False) global native
Int Function ClassifyActor(Actor akActor) global native ; 0 = flesh, 1 = robot, 2 = turret
Bool Function IsNonFlesh(Actor akActor) global native
Bool Function IsHostile(Actor akActor, Actor akTarget) global native
Function DisableProcessing(Bool abDisable) global native
Bool Function IsProcessingDisabled() global native
Int Function RegisterForPlayerDefeated(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerDefeated(Int aiToken) global native
Int Function RegisterForPlayerRecovered(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerRecovered(Int aiToken) global native
Int Function RegisterForPlayerConsequenceStarted(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerConsequenceStarted(Int aiToken) global native
Actor Function GetLastPlayerAggressor() global native
String Function GetLastPlayerConsequenceId() global native
String Function GetLastPlayerConsequenceQuest() global native
Float Function GetLastPlayerAutoRecoveryDelaySeconds() global native
Bool Function IsLastPlayerRecoveryHeld() global native
Actor[] Function GetLastPlayerRecentHostileAttackers() global native
Function ReloadJSON() global native
```

Registered receivers should implement `OnPlayerDefeated()`, `OnPlayerConsequenceStarted()`, and/or `OnPlayerRecovered()`. Consequence receivers should use the `GetLastPlayer*` functions to read the selected consequence context. OSF Defeat is pre-release and ships no compatibility aliases: one name per verb, every authored format at `"version": 1`. See [the vocabulary contract](docs/VOCABULARY.md) and `docs/papyrus-api.md`.

## Automated tests

```powershell
pwsh -NoProfile -File tools/test-smoke.ps1          # Native tests, payload checks, production build
pwsh -NoProfile -File tools/test-smoke.ps1 -RunGame -Interactive # Also run a fresh local game smoke session
pwsh -NoProfile -File tools/test-smoke.ps1 -Plan    # Coverage and stage inventory
pwsh -NoProfile -File tools/test-airlock-handoff.ps1  # Native integration with the Surrender rule
pwsh -NoProfile -File tools/test-core-game.ps1 -Case CoreOnly     # Isolated Starfield session
pwsh -NoProfile -File tools/test-core-game.ps1 -Case Accepted
pwsh -NoProfile -File tools/test-core-game.ps1 -Case CannotStart
```

See [the testing guide](tests/README.md) for the nine native suites, isolated game setup,
JSON reports, missing-dependency preflight and remaining acceptance boundaries. Test builds
stay in private staging directories; game automation uses the sibling OSF Test Harness.
The live suite includes real save/load and sidecar validation, NPC capture/transfer/release,
Papyrus callbacks, input restoration and Basic Consequences effects. It privately builds
the sibling Animation dependency; carry its dynamic save-path fix when moving PCs.

## Build

```bat
xmake f -p windows -a x64 -m debug -y
xmake build
```

Set `XSE_SF_MODS_PATH` to your mod-manager `mods` folder, or `XSE_SF_GAME_PATH` to the game install, to auto-deploy the DLL/PDB, `OSFDefeatCore.esm`, Papyrus files, and `SFSE/OSFDefeat` JSON. Set `OSF_DEFEAT_SKIP_DEPLOY=1` for a compile-only verification build.

To compile Papyrus manually:

```bat
"C:\Program Files (x86)\Steam\steamapps\common\Starfield\Tools\Papyrus Compiler\PapyrusCompiler.exe" OSFDefeat -i="dist\Scripts\Source;C:\Program Files (x86)\Steam\steamapps\common\Starfield\Data\Scripts\Source" -f="C:\Program Files (x86)\Steam\steamapps\common\Starfield\Data\Scripts\Source\Starfield_Papyrus_Flags.flg" -o="dist\Scripts"
```

## Limitations

Not yet supported: NPC consequence content (what happens to a defeated NPC beyond down/recover), follower-specific bleedout, Hunter Pride-style UI, authored teleport capture scenes, complex Acheron condition grammar, and interaction-menu options. Player consequence quest handoff is implemented. NPC auto-defeat is opt-in; its worker-thread classification reads are sandbox-confirmed safe, with broader in-game validation still recommended.

## License

GPL-3.0.
