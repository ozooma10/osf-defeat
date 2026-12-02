# OSF Defeat Papyrus API

`OSFDefeat.psc` is the public alpha API. Calls that mutate game state use the native engine task queue. They may execute inline when already on its drain owner; otherwise they run in a later drain. Their `Bool` return value means the request was accepted for dispatch, not that the operation succeeded. Confirm state with the matching query/callback before starting a dependent transition (for example, wait until `IsDefeated(actor)` is false before handing the player to another quest pipeline).

## Verbs

```papyrus
Bool Function DefeatActor(Actor akVictim, Actor akAggressor = None) global native
Bool Function RecoverActor(Actor akActor, Bool abResumeAI = True) global native
Bool Function KillDefeatedActor(Actor akActor, Actor akKiller = None) global native
Bool Function SuspendActorAI(Actor akActor) global native
Bool Function ResumeActorAI(Actor akActor) global native
```

`DefeatActor` records the actor as defeated and persists that state. `RecoverActor` ends the defeat and restores framework-owned actor state. `SuspendActorAI` records the actor's prior AI-processing state before disabling it; `ResumeActorAI` restores that exact state.

## Fatal exit — ending a defeat in death

A defeat has exactly two endings. `RecoverActor` is the one the actor walks away from.
`KillDefeatedActor` is the **fatal exit**: it hands back every engine property the framework
borrowed — essential flags, ghost, bleedout, AI, captive faction — drops the registry record, defeat
lease and capture relationship, then opens the framework's own vanilla-lethality window and drives
Health past zero, so the engine commits the death the clamp prevented, attributed to `akKiller`.

This is how a consequence pack authors an execution, a hazard death, or any ending whose point is
that the victim does not survive it, without improvising flag surgery in Papyrus. It is refused for:

- an actor that is not currently defeated — vanilla `Actor.Kill` is the verb for that,
- an actor that is already dead,
- a **non-player** actor that was essential before its defeat. The engine would route it to bleedout
  rather than kill it, and the framework will not clear a protection flag it never set.

**No recovery callback fires.** `OnPlayerRecovered` and `OnActorRecovered` mean the actor came back;
a fatal exit is not a recovery. Watch the vanilla actor death events for it.

## Recovery health fraction

```papyrus
Bool  Function SetRecoveryHealthFraction(Actor akActor, Float afFraction) global native
Float Function GetRecoveryHealthFraction(Actor akActor) global native
```

The share of permanent maximum Health that `RecoverActor` hands the actor back: `1.0` is full Health
and the framework default, `0.1` releases them still bleeding. Seeded from the selected consequence's
`recoveryHealthFraction` and writable for as long as the actor is down, so a held consequence can
choose its ending once it knows which one it is playing.

Health is lowered as well as raised to reach the share, so the fraction holds even if your scene
healed the victim, and it never lands below 1 — a recovery cannot commit the death it exists to
prevent. `Set` is refused outside `(0, 1]` or for an actor that is not defeated; `Get` returns `0.0`
for an actor that is not defeated. **The recovery watchdog and `ForceRecoverAll` reset it to `1.0`**:
a scene that never reached its ending, or a user reaching for the unstick verb, gets a whole actor
back rather than a tuned one. For an ending at zero Health, use the fatal exit above.

## Post-recovery truce

```papyrus
Bool Function RecoverActorWithTruce(Actor akActor, Float afSeconds = 30.0) global native
Bool Function IsRecoveryTruceActive(Actor akActor) global native
Bool Function EndRecoveryTruce(Actor akActor) global native
```

`RecoverActorWithTruce` recovers a defeated actor and resumes framework-suspended AI
while atomically retaining captive-faction non-hostility. It requires a finite positive
duration up to 3,600 seconds and available pacification. A refused operation leaves
the defeat for normal recovery/watchdog handling. Its return means dispatch acceptance;
wait for `!IsDefeated(actor) && IsRecoveryTruceActive(actor)` before relying on it.

Truce provides no damage immunity. The timer uses a saved game-day deadline, so reload
does not renew it and advancing game time can expire it. Attributed outgoing health
damage, native weapon discharge (including `Weapon.Fire`), and an accepted hostile
`Spell.RemoteCast` with an explicit blame actor end that actor's truce. A new defeat,
`EndRecoveryTruce` or `ForceRecoverAll` also ends it. The native attack observers are
gated against the verified game code; a failed gate is logged and leaves other paths
available. Shadows additionally watches player fire, `WeaponFire`, `HitFrame` and
hostile `OnSpellCast` callbacks to cover attack misses and `DoCombatSpellApply`.
Incoming NPC attacks and healing preserve the player's truce.

Anonymous `DamageValue` carries no attacker identity. Such producers, and custom
attack paths outside these observations, must explicitly call `EndRecoveryTruce`
before their attack. Do not infer player responsibility from damage alone. Only framework-owned faction
membership is removed; pre-existing membership is preserved. `TRC0` v1 and the
existing `CPT0` record retain truce and ownership across saves.

## Actor reservation checks

```papyrus
Bool Function HasQuestAlias(Actor akActor) global native
Bool Function HasProtectionOverride(Actor akActor) global native
```

Conservative exclusion queries for content that wants to reserve an actor. They return
true for None. Alias metadata can remain after an alias clears; protection metadata can
remain after a reference override is cleared. These functions report presence, not the
current quest list or effective protection value. Also check base essential/protected/
unique flags and any other content-specific eligibility rules.

## Inventory reservation check

```papyrus
Bool Function IsSingleInventoryItemUnreserved(Actor akOwner, Form akItem) global native
```

Returns true only when the current inventory contains exactly one copy and its
stack has no alias metadata. Returns false for missing inputs, absent items,
duplicates, or any alias metadata, including non-quest aliases and cleared retained
entries. It reads under the inventory and extra-data locks without creating an
inventory reference. This is a snapshot, not a reservation or transfer operation.
The caller must still observe the result of its subsequent transfer.

## Recovery Handshake

```papyrus
Bool Function ScheduleAutomaticRecovery(Actor akActor, Float afDelaySeconds) global native
Bool Function HoldRecovery(Actor akActor) global native
Float Function GetAutomaticRecoverySecondsRemaining(Actor akActor) global native
```

This is how a content mod schedules or holds recovery. `HoldRecovery` creates a **recovery hold**: automatic recovery skips the actor until you call `RecoverActor`, release a lease, or schedule it again. `ScheduleAutomaticRecovery` requires a positive real-time delay and ends any lease. `GetAutomaticRecoverySecondsRemaining` returns the remaining real seconds (`-1` = held awaiting explicit recovery, `0` = not defeated).

A consequence JSON can use `"recoveryMode": "held"` so the player enters the down-state already held, with no race against an automatic timer.

## Defeat Lease + Watchdog

```papyrus
Bool Function AcquireDefeatLease(Actor akActor, String asHolderId, Float afTimeoutSeconds = 0.0) global native
Bool Function ReleaseDefeatLease(Actor akActor, String asHolderId) global native
String Function GetDefeatLeaseHolder(Actor akActor) global native
```

The exclusive form of the recovery handshake. `AcquireDefeatLease` holds the down-state under your
mod's stable holder ID with a **watchdog deadline** (`afTimeoutSeconds <= 0` uses the configured
`watchdogSeconds`, default 600). If the deadline lapses, the framework force-recovers the actor
and logs the holder ID as the defaulter,
so a broken consumer can never strand the player. Rules:

- Acquire with the **same** holder ID again to extend the deadline before it lapses.
- Acquisition by a **different** holder is refused. Calls are queued to the game thread; confirm with `GetDefeatLeaseHolder`.
- `ReleaseDefeatLease` (holder ID must match) ends the lease and resumes the default recovery timer.
- `RecoverActor` always works, lease or not.
- A consequence with `"recoveryMode": "held"` automatically leases under `consequence:<id>`, with
  `"leaseTimeoutSeconds"` (or the settings default) as its deadline, so JSON packs get watchdog
  protection without writing a line of script.
- The player's held down-states are **always** watchdog-protected, even without a lease. NPC
  held entries are deadline-checked only when leased; a held NPC captive is a legitimate
  long-term state.

## Emergency Escape / Safe Uninstall

```papyrus
Bool Function ForceRecoverAll() global native
```

Requests recovery for every resolvable defeated actor (overriding any lease), resumes AI for every
resolvable actor whose AI the framework suspended, and removes captive-faction memberships it created.
Unresolved AI-suspension/faction ownership records are retained and logged so they can be cleaned if the
actor becomes resolvable later. Verify the log/state, then save; once no records remain, the next
co-save is empty and the DLL can be removed. Users can run it from the
console any time they feel stuck:

```
cgf "OSFDefeat.ForceRecoverAll"
```

## Captive-Faction Non-Hostility (surrender-to-base)

```papyrus
Bool Function ApplyCaptiveFaction(Actor akActor) global native
Bool Function RemoveCaptiveFaction(Actor akActor) global native
Bool Function IsCaptiveFactionApplied(Actor akActor) global native
```

Adds the actor to the configured `captiveFaction` (default: vanilla `0x0003E0C8`) so **all** hostiles treat them as non-hostile. This is distinct from AI suspension and is independent of `applyCaptiveFactionOnPlayerDefeat`. Membership is added at most once, never over a pre-existing membership, and removal deletes only membership the framework created. It is removed automatically on ordinary recovery; `RecoverActorWithTruce` retains it until truce ends. Tracking survives save/load via the co-save.

## Queries

```papyrus
Bool Function IsDefeated(Actor akActor) global native
Bool Function IsActorAISuspended(Actor akActor) global native
Actor[] Function GetDefeated(Bool abLoadedOnly = False) global native
Int Function GetDefeatCause(Actor akActor) global native
Int Function GetLastPlayerDefeatCause() global native
```

`GetDefeatCause` says **how** an actor went down, so content can route a scripted/capture defeat
differently from a beaten one: `0` none/not defeated, `1` lethal Health damage, `2` scripted (the
`DefeatActor` verb / capture). Persisted in the co-save.
`GetLastPlayerDefeatCause` is the same value in the player consequence handoff context.

## Struggle Primitives (defeat imminent + resist)

```papyrus
Int  Function RegisterForPlayerDefeatImminent(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerDefeatImminent(Int aiToken) global native
Bool Function ResistDefeat(Actor akActor, Float afSeconds) global native
Bool Function IsResistingDefeat(Actor akActor) global native
```

The framework exposes the *moment*; content builds the minigame. `OnPlayerDefeatImminent` fires
once when a Health hit takes the player below `imminentHealthFraction` × max health (settings
JSON, default `0.25`, `0` disables); it re-arms after healing back above the threshold, and after
a defeat. Use it for struggle QTEs, surrender prompts, or last-stand effects.

`ResistDefeat(actor, seconds)` opens a **no-defeat grace window**: while active, would-be-lethal
hits pass through the clamp untouched — **vanilla lethality returns**, the actor fights on and
can genuinely die. That is the intended tension of a successful struggle roll. `afSeconds <= 0`
clears the window; calling it on an already-defeated actor is refused (a resist window is not a
recovery — use `RecoverActor`). Works on NPCs too (e.g. a boss that shrugs off the first defeat).

## Processing Gate

```papyrus
Function DisableProcessing(Bool abDisable) global native
Bool Function IsProcessingDisabled() global native
```

Use this around scripted scenes or other content that wants vanilla death/behavior to proceed without OSF Defeat handling.

## Events are callbacks

Starfield Papyrus cannot deliver *events* to non-native scripts, so OSF Defeat uses **callbacks** (the same mechanism as OSF Animation): you register your script plus the name of a regular `Function` to call, and get back an `Int` token to unregister with. Your handler is an ordinary `Function`, not an `Event`.

```papyrus
Int  Function RegisterForActorDefeated(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForActorDefeated(Int aiToken) global native
```

## Player Events

```papyrus
Int  Function RegisterForPlayerDefeated(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerDefeated(Int aiToken) global native
Int  Function RegisterForPlayerRecovered(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerRecovered(Int aiToken) global native
```

The callbacks take no arguments:

```papyrus
Event OnInit()
    OSFDefeat.RegisterForPlayerDefeated(Self, "OnPlayerDefeated")
EndEvent

Function OnPlayerDefeated()
EndFunction

Function OnPlayerRecovered()
EndFunction
```

## Classification

```papyrus
Int Function ClassifyActor(Actor akActor) global native ; 0 = flesh, 1 = robot, 2 = turret
Bool Function IsNonFlesh(Actor akActor) global native
Bool Function IsHostile(Actor akActor, Actor akTarget) global native
```

`ClassifyActor` reads the actor's ActorType keywords; `IsHostile` checks combat hostility. Safe to call inline.

## Utilities

```papyrus
Function ReloadJSON() global native
```

`ReloadJSON()` reloads settings, consequence, and override files without restarting the game.
Pair it with `"explainDecisions": true` (settings JSON) for a live authoring loop: edit JSON,
reload, defeat, and read the selection log — every filtered consequence logs its reason (disabled,
off-domain, cooling down, spent for this location, aggressor/victim conditions failed) plus the
final priority/weight roll.
## Player Consequence Handoff

```papyrus
Int  Function RegisterForPlayerConsequenceStarted(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerConsequenceStarted(Int aiToken) global native
Actor Function GetLastPlayerAggressor() global native
Weapon Function GetLastPlayerEquippedWeapon() global native
String Function GetLastPlayerConsequenceId() global native
String Function GetLastPlayerConsequenceDisplayName() global native
String Function GetLastPlayerConsequenceQuest() global native
Float Function GetLastPlayerAutoRecoveryDelaySeconds() global native
Bool Function IsLastPlayerRecoveryHeld() global native
Actor[] Function GetLastPlayerRecentHostileAttackers() global native
```

The callback takes no arguments:

```papyrus
Function OnPlayerConsequenceStarted()
EndFunction
```

Use this for content mods such as OSF Surrender. The callback has no direct parameters; content reads the payload through the `GetLastPlayer*` functions so the broadcaster stays simple and stable.

`GetLastPlayerEquippedWeapon` returns the owned primary weapon base captured before
down presentation changes equipment. Copy it at handoff; the context clears on load
and changes with the next consequence handoff. None means unarmed, unavailable or no owned equipped
weapon. It is not an instance/stack identifier: consumers must handle multiple copies
and quest items conservatively.

`GetLastPlayerConsequenceId` is the stable machine identity; `GetLastPlayerConsequenceDisplayName` is the user-facing label, which may be changed or localized and is never used for matching. `GetLastPlayerRecentHostileAttackers` returns the aggressor plus recent damage sources that are still live and hostile. `recentHostileAttackerRadius` (settings JSON, default 4096 units, `0` = no radius filter) drops distant entries. The list comes from actual damage events, so it contains combatants rather than bystanders.

### Consequence quest start

If a selected consequence carries a `quest` token that resolves to a real quest — by **editorID** first, then as a hex FormID (`"0x00012345"`) — the framework dispatches `Quest.Start` on it before broadcasting `OnPlayerConsequenceStarted`, so the quest is already running when the callback fires. A token that resolves to nothing stays a plain content string (previous behavior). Per-consequence `"startQuest": false` opts out of the auto-start.

## Actor Events (player + NPC)

```papyrus
Int  Function RegisterForActorDefeated(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForActorDefeated(Int aiToken) global native
Int  Function RegisterForActorRecovered(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForActorRecovered(Int aiToken) global native
```

Unlike the player events, these fire for **any** defeated actor — player and NPC — and the callbacks carry the victim and aggressor:

```papyrus
Function OnActorDefeated(Actor akVictim, Actor akAggressor)
EndFunction

Function OnActorRecovered(Actor akVictim, Actor akAggressor)
EndFunction
```

### NPC consequence content (consumer recipe)

OSF Defeat owns the neutral defeat state; **content mods own what a defeat means**. To author NPC consequences, register a callback, classify the victim role, and run your own content:

```papyrus
Event OnInit()
    OSFDefeat.RegisterForActorDefeated(Self, "OnActorDefeated")
EndEvent

Function OnActorDefeated(Actor akVictim, Actor akAggressor)
    If akVictim == Game.GetPlayer()
        Return ; the player path has its own consequence handoff
    EndIf
    Int classification = OSFDefeat.ClassifyActor(akVictim)
    If classification == 0 ; flesh
        ; run capture / loot / ransom against akVictim, attributed to akAggressor
    Else
        ; robot / turret: salvage, disable, etc.
    EndIf
EndFunction
```

Recovery: an actor downed via `DefeatActor` is **held** until you call `RecoverActor`, so content fully controls its lifetime. An auto-defeated NPC (the opt-in `npcAutoDefeat`) carries the default automatic recovery delay instead; defeat it yourself via `DefeatActor` if you need a longer hold.

## One name per verb

OSF Defeat is pre-release and ships **no compatibility aliases**: every function above is the only
name for what it does, and every authored format is at `"version": 1`. A rename lands everywhere at
once and the old name stops existing. See [the vocabulary contract](VOCABULARY.md) for the canonical
term for each concept and the list of versioned formats.
