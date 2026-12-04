Scriptname OSFDefeat Native Hidden

; OSF Defeat - public Papyrus API foundation.
;
; Events are delivered as CALLBACKS, not Papyrus events.
; Register your script plus the name of a regular Function to call back; keep the returned token to Unregister.
; Your callback is an ordinary Function you implement, e.g.:
;
;   Int property DefeatToken auto hidden
;   Event OnInit()
;       DefeatToken = OSFDefeat.RegisterForActorDefeated(Self, "OnActorDefeated")
;   EndEvent
;   Function OnActorDefeated(Actor akVictim, Actor akAggressor)
;       ; ... your consequence routing ...
;   EndFunction
;
; Callback signatures:
;   Player (no args; read context via GetLastPlayer*):
;     Function OnPlayerDefeated()
;     Function OnPlayerRecovered()
;     Function OnPlayerConsequenceStarted()
;   Actor (player + NPC):
;     Function OnActorDefeated(Actor akVictim, Actor akAggressor)
;     Function OnActorRecovered(Actor akVictim, Actor akAggressor)
;
; IMPORTANT: Bool mutators marshaled to the game thread return whether the REQUEST was accepted,
; not the eventual operation result. Confirm completion with IsDefeated / IsActorAISuspended /
; IsCaptiveFactionApplied / IsCaptive / GetDefeatLeaseHolder, or with the matching callback.

Bool Function DefeatActor(Actor akVictim, Actor akAggressor = None) global native
Bool Function RecoverActor(Actor akActor, Bool abResumeAI = True) global native

; Fatal exit - the second way a defeat can end. Instead of recovering akActor, the framework hands
; back every engine property it borrowed (essential, ghost, bleedout, AI, captive faction), drops the
; registry record, defeat lease and capture relationship, then lets the engine commit the death the
; clamp prevented, attributed to akKiller. This is how a consequence pack authors an execution, a
; hazard death, or any other ending the victim does not walk away from, without doing flag surgery.
; Refused for an actor that is not currently defeated (vanilla Actor.Kill is the verb there), one that
; is already dead, or a non-player actor that was essential before its defeat - the engine would send
; it to bleedout, and the framework will not clear a protection flag it never set.
; NO OnPlayerRecovered / OnActorRecovered callback fires: this is not a recovery. Watch the vanilla
; actor death events for it.
Bool Function KillDefeatedActor(Actor akActor, Actor akKiller = None) global native

; Share of maximum Health that recovery hands the actor back: 0.0 < fraction <= 1.0, where 1.0 is full
; Health and the framework default. Seeded from the selected consequence's recoveryHealthFraction and
; writable for as long as the actor is down, so a held consequence can choose "released still
; bleeding" once it knows which ending it is playing. Health is lowered as well as raised to hit the
; share, so it holds even if your scene healed the victim. Set is refused outside the range or for an
; actor that is not defeated; Get returns 0.0 for an actor that is not defeated. The recovery watchdog
; and ForceRecoverAll reset it to 1.0 - a safety recovery never hands back a wounded actor.
Bool Function SetRecoveryHealthFraction(Actor akActor, Float afFraction) global native
Float Function GetRecoveryHealthFraction(Actor akActor) global native

; Recover with captive-faction pacification for 1..3600 seconds at the current
; time scale. Persists as a game-time deadline. Returns queue acceptance; poll
; !IsDefeated and IsRecoveryTruceActive before fading in. If pacification cannot
; be applied, recovery stays held for the watchdog. Outgoing health damage ends
; the truce; content can report missed attacks through ReportTruceAttack.
Bool Function RecoverActorWithTruce(Actor akActor, Float afSeconds = 30.0) global native
Bool Function IsRecoveryTruceActive(Actor akActor) global native
Bool Function RecoverPlayerForWithdrawal() global native
Bool Function IsFatalWithdrawalTruce() global native
Function ReportTruceAttack(Actor akActor) global native
Bool Function EndRecoveryTruce(Actor akActor) global native

; Conservative reservation checks for content that changes an existing actor.
; True for None. Alias presence may include empty retained alias metadata;
; protection presence includes explicitly cleared per-reference overrides.
; Check IsEssential and GetLeveledActorBase().IsProtected separately as well.
; Base weapon captured before down presentation changes the hand. None for
; unarmed, unavailable getter, or after load (context is transient). Copy into
; consequence state immediately. This does not identify a particular item stack.
Weapon Function GetLastPlayerEquippedWeapon() global native

Bool Function HasQuestAlias(Actor akActor) global native
Bool Function HasProtectionOverride(Actor akActor) global native

; Read-only inventory snapshot: exactly one owned copy and no alias metadata.
; False for None, missing/duplicate items, or any retained alias metadata (even
; non-quest aliases). Does not create a reference, reserve, or transfer the item.
Bool Function IsSingleInventoryItemUnreserved(Actor akOwner, Form akItem) global native

Bool Function SuspendActorAI(Actor akActor) global native
Bool Function ResumeActorAI(Actor akActor) global native
Bool Function IsActorAISuspended(Actor akActor) global native

; Explicit recovery scheduling. ScheduleAutomaticRecovery requires a positive real-time delay and
; ends any defeat lease. HoldRecovery disables automatic recovery until explicit recovery, lease
; release, or a new schedule. Remaining: > 0 counting down, -1 held, 0 not defeated.
Bool Function ScheduleAutomaticRecovery(Actor akActor, Float afDelaySeconds) global native
Bool Function HoldRecovery(Actor akActor) global native
Float Function GetAutomaticRecoverySecondsRemaining(Actor akActor) global native

; Defeat lease. AcquireDefeatLease holds the down-state for a consumer with a watchdog deadline
; (afTimeoutSeconds <= 0 uses the configured watchdogSeconds). Acquire again with the same ID to
; extend the deadline. ReleaseDefeatLease (ID must match) ends the lease and resumes the default
; recovery timer. RecoverActor always works regardless of a lease. Acquisition is queued to the
; game thread - confirm with GetDefeatLeaseHolder if another mod might be competing.
Bool Function AcquireDefeatLease(Actor akActor, String asHolderId, Float afTimeoutSeconds = 0.0) global native
Bool Function ReleaseDefeatLease(Actor akActor, String asHolderId) global native
String Function GetDefeatLeaseHolder(Actor akActor) global native

; Emergency escape / safe uninstall: requests recovery for every resolvable defeated actor (overriding
; any lease), resumes framework-suspended AI, removes owned captive-faction memberships, and logs
; unresolved records for a later retry. Once no records remain, the next co-save is empty.
; Console: cgf "OSFDefeat.ForceRecoverAll"
Bool Function ForceRecoverAll() global native

; How an actor went down - content can route a scripted/capture defeat distinctly from a Health-down.
;   0 = none/not defeated, 1 = lethal Health damage, 2 = scripted (DefeatActor / capture)
Int Function GetDefeatCause(Actor akActor) global native
Int Function GetLastPlayerDefeatCause() global native

; Struggle primitive. RegisterForPlayerDefeatImminent fires once when a Health hit takes the
; player below imminentHealthFraction x max health (settings JSON, default 0.25; re-arms after
; healing above the threshold or after a defeat). Build your QTE/struggle beat in the callback;
; on a successful resist call ResistDefeat: while the window is active, would-be-lethal hits pass
; through untouched - VANILLA LETHALITY - the actor fights on and can genuinely die.
; afSeconds <= 0 clears the window. Refused (false) for an already-defeated actor.
Bool Function ResistDefeat(Actor akActor, Float afSeconds) global native
Bool Function IsResistingDefeat(Actor akActor) global native
Int Function RegisterForPlayerDefeatImminent(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerDefeatImminent(Int aiToken) global native

; Captive-faction non-hostility on demand (surrender-to-base): adds the actor to the configured captiveFaction so ALL hostiles treat them as non-hostile.
Bool Function ApplyCaptiveFaction(Actor akActor) global native
Bool Function RemoveCaptiveFaction(Actor akActor) global native
Bool Function IsCaptiveFactionApplied(Actor akActor) global native

; Capture hooks: register a defeated NPC as a captor's prisoner - the foundation for a bounty/ransom
; board. CaptureActor puts the captive down if needed (scripted cause, akCaptor as aggressor), holds
; recovery indefinitely, applies the captive faction (hostiles ignore the prisoner), and records the
; captor (akCaptor may be None for an un-attributed hold). The capture is co-save persisted and is
; auto-cleared when the captive recovers by any path (explicit recovery / watchdog / ForceRecoverAll).
; ReleaseCaptive ends it: abRecover also recovers the actor; otherwise the captive stays
; down without a capture relationship. TransferCaptive moves a captive to a marker/ref (brig, ship, cell)
; via ObjectReference.MoveTo - the framework re-asserts the down-state at the destination.
; GetCaptives(None) returns every captive; pass a captor to list only theirs.
Bool Function CaptureActor(Actor akCaptive, Actor akCaptor = None) global native
Bool Function ReleaseCaptive(Actor akActor, Bool abRecover = True) global native
Bool Function TransferCaptive(Actor akActor, ObjectReference akTarget) global native
Bool Function IsCaptive(Actor akActor) global native
Actor Function GetCaptor(Actor akActor) global native
Actor[] Function GetCaptives(Actor akCaptor = None) global native

Bool Function IsDefeated(Actor akActor) global native
Actor[] Function GetDefeated(Bool abLoadedOnly = False) global native

; Classification for NPC-consequence routing. ClassifyActor: 0 = flesh, 1 = robot, 2 = turret.
Int Function ClassifyActor(Actor akActor) global native
Bool Function IsNonFlesh(Actor akActor) global native
Bool Function IsHostile(Actor akActor, Actor akTarget) global native

Function DisableProcessing(Bool abDisable) global native
Bool Function IsProcessingDisabled() global native

; Player events. Register returns a token; pass it to Unregister.
Int Function RegisterForPlayerDefeated(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerDefeated(Int aiToken) global native
Int Function RegisterForPlayerRecovered(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerRecovered(Int aiToken) global native
Int Function RegisterForPlayerConsequenceStarted(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForPlayerConsequenceStarted(Int aiToken) global native

; Any-actor defeat/recover events (player + NPC).
Int Function RegisterForActorDefeated(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForActorDefeated(Int aiToken) global native
Int Function RegisterForActorRecovered(ScriptObject akReceiver, String asCallback) global native
Bool Function UnregisterForActorRecovered(Int aiToken) global native

Actor Function GetLastPlayerAggressor() global native
String Function GetLastPlayerConsequenceId() global native

; Natural player defeats first give the core a bounded assessment window. These token decisions
; are synchronous. Capture the token before latent work. A false decision result is final for that
; caller. Only the winner may change the world. Post-acceptance gear cleanup belongs to its quest.
String Function GetPlayerAssessmentToken() global native
Bool Function ResolvePlayerAssessment(String asToken, Bool abAllowEncounters) global native
String Function GetPlayerConsequenceOffer(String asConsequenceID) global native
Bool Function AcceptPlayerConsequence(String asConsequenceID, String asOfferToken) global native
Bool Function DeclinePlayerConsequence(String asConsequenceID, String asOfferToken) global native
Bool Function IsPlayerConsequenceOwner(String asToken) global native
Bool Function WasLastPlayerAggressorHostile() global native
; True for a living, upright actor with normal life state and no paralysis. Scene/AI/range checks are separate.
Bool Function CanActInAftermath(Actor akActor) global native
String Function GetLastPlayerConsequenceDisplayName() global native
String Function GetLastPlayerConsequenceQuest() global native
; > 0 when automatic recovery is scheduled, -1 while recovery is held.
Float Function GetLastPlayerAutoRecoveryDelaySeconds() global native
Bool Function IsLastPlayerRecoveryHeld() global native

; Recent attackers at defeat time that remain live and hostile. The aggressor is included first.
; Entries come from actual damage events and are radius-filtered by recentHostileAttackerRadius.
Actor[] Function GetLastPlayerRecentHostileAttackers() global native

Function ReloadJSON() global native
