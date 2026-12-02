# OSF Defeat domain vocabulary

This document is the naming contract for code, JSON, Papyrus, logs, tests, and user-facing documentation. Every name below is canonical and is the only name for its concept. OSF Defeat is pre-release and carries **no compatibility aliases**: there is one name per verb, one JSON key per setting, and every authored format is at version 1. A rename changes the name everywhere and the old one stops existing.

| Canonical term | Meaning | Do not use for new work |
|---|---|---|
| defeated actor | An actor currently registered in the framework's down-state | victim, entry |
| active defeat | The runtime record for one defeated actor | victim data, defeat state |
| defeat phase | The active defeat's mutation phase: applying, active, or recovering | state when referring to this enum |
| recovery | Ending the down-state and restoring framework-owned actor state | rescue, release |
| automatic recovery delay | Real-time delay before framework recovery begins | recovery duration, recovery seconds |
| recovery hold | A defeated actor with no automatic recovery deadline | indefinite recovery, owned state |
| recovery health fraction | Share of permanent maximum Health recovery hands the actor back, in (0, 1] | recovery health, health percent |
| fatal exit | Ending a defeat by releasing death prevention and letting the engine commit the actor's death | fatal recovery, kill recovery, bad end |
| defeat lease | Exclusive consumer ownership of a recovery hold, bounded by the watchdog | claim, ownership lease |
| lease holder ID | Stable consumer identifier that owns a defeat lease | owner, consequence name |
| lease timeout | Watchdog duration for a defeat lease | maximum hold, max hold |
| consequence | A selectable player-defeat response defined by JSON | outcome, scenario when referring to the framework record |
| consequence ID | Stable machine identifier used by overrides, cooldowns, logs, and integrations | consequence name |
| consequence display name | Human-readable label that may be changed or localized | ID, name when identity is intended |
| framework settings | Global framework configuration loaded from `SFSE/OSFDefeat/Settings` | validation config |
| eligibility | The yes/no decision about whether an actor pair may enter defeat | validation when referring to this decision |
| condition | A rule that filters consequence eligibility | validation |
| recent hostile attackers | Defeat-time snapshot of recent damage sources that remain live and hostile | participants, cast |
| AI suspension | Framework-owned disabling of an actor's AI processing | pacify |
| captive faction | A configured faction membership used to make a captive non-hostile | AI suspension, pacify |
| capture relationship | Persistent captor-to-captive content relationship | capture record, claim |
| runtime mutation guard | Mutex and epoch used to serialize or invalidate runtime mutations | runtime state |

`victim` remains valid only as a role name where it is paired with `aggressor`, such as consequence conditions and the actor-event callback signature. `captive` and `captor` remain the canonical roles within a capture relationship.

## Versioned formats

Every authored and persisted format is at **version 1**, and only version 1 is read:

| Format | Version field |
|---|---|
| Consequence JSON (`SFSE/OSFDefeat/Consequences/Player/*.json`) | `"version": 1` |
| Framework settings (`SFSE/OSFDefeat/Settings/*.json`) | `"version": 1` |
| User overrides (`SFSE/OSFDefeat/Overrides.json`) | `"version": 1` |
| Co-save records (defeated, captive faction, capture relationship, AI suspension, truce) | record version `1` |

A file or record at any other version is refused with a logged reason rather than guessed at. Until
the first release, a format change edits version 1 in place and updates every shipped file with it;
there is no migration path to maintain and no second reader to keep alive. Settings load from
`SFSE/OSFDefeat/Settings` only, and consequences are matched by `id` only — `displayName` is
presentation and never identity.

## Naming rules for new changes

1. Name a type for the concept it stores, not the operation that created it: `ActiveDefeat`, `CaptureRelationshipRecord`, `AISuspensionRecord`.
2. Put units in duration and deadline names: `autoRecoveryDelaySeconds`, `leaseTimeoutSeconds`, `autoRecoverAtDay`, `leaseExpiresAtDay`. A share of a maximum is named `...Fraction` and is always in (0, 1]: `recoveryHealthFraction`, `imminentHealthFraction`.
3. Separate stable identity from presentation: `id` is machine-facing and `displayName` is user-facing.
4. Use `recover` only for ending a defeat with the actor alive, `resume` only for AI processing, `release` only for relinquishing a lease or capture relationship, and `remove` for faction membership. Ending a defeat in the actor's death is the **fatal exit** (`KillDefeatedActor`), never a kind of recovery.
5. Keep the module boundary literal: `PlayerDefeat` owns interception and player consequence orchestration; `Recovery` owns actor-generic timers, holds, leases, and the watchdog.
