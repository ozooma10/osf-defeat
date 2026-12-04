Scriptname OSFDefeatCoreRecovery extends Quest
{Shared recovery and short, local retreat for the core player experience.}

Keyword Property ActorTypeHuman Auto Const Mandatory
Keyword Property RecoveryMarker Auto Const Mandatory
Keyword Property SuitBody Auto Const Mandatory
Keyword Property Helmet Auto Const Mandatory
Keyword Property Pack Auto Const Mandatory
ConditionForm Property NeedsSuit Auto Const Mandatory
ConditionForm Property Hazardous Auto Const Mandatory
Form Property MarkerBase Auto Const Mandatory
GameplayOption Property LocalRecovery Auto Const Mandatory

ObjectReference trail
Bool trailReady
Bool trailNeedsSuit
Cell recentCell
Int trailTimer = 1 Const
Int repeatTimer = 2 Const
Int trailExpiryTimer = 3 Const
Int recoveredToken
Float lastNativeWake = -10.0

Event OnQuestInit()
    RegisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
    Arm()
EndEvent

Event Actor.OnPlayerLoadGame(Actor sender)
    Arm()
EndEvent

Function Arm()
    Actor player = Game.GetPlayer()
    ; The native callback list is cleared when the save reverts. Register on each load.
    recoveredToken = OSFDefeat.RegisterForPlayerRecovered(Self, "OnNativeRecovery")
    RegisterForRemoteEvent(player, "OnPlayerFireWeapon")
    RegisterForRemoteEvent(player, "OnSpellCast")
    RegisterForAnimationEvent(player, "WeaponFire")
    RegisterForAnimationEvent(player, "HitFrame")
    RegisterForAnimationEvent(player, "MeleeAttackStart")
    RegisterForAnimationEvent(player, "MeleeAttackBashStart")
    StartTimer(7.0, trailTimer)
EndFunction

Function OnNativeRecovery()
    Actor player = Game.GetPlayer()
    If OSFDefeat.GetLastPlayerConsequenceId() != "osfdefeat.core.recovery" || OSFDefeat.IsDefeated(player) || !OSFDefeat.IsRecoveryTruceActive(player)
        Return
    EndIf
    Float now = Utility.GetCurrentRealTime()
    If lastNativeWake <= now && now - lastNativeWake < 1.0
        Return
    EndIf
    lastNativeWake = now
    recentCell = player.GetParentCell()
    StartTimer(90.0, repeatTimer)
    NotifyTruce()
EndFunction

; Outgoing damage already ends an OSF recovery truce natively. These also catch a miss.
Event Actor.OnPlayerFireWeapon(Actor player, Form weapon)
    BreakTruce(player)
EndEvent

Event ObjectReference.OnSpellCast(ObjectReference sender, Form source)
    Spell cast = source as Spell
    If cast && cast.IsHostile()
        BreakTruce(Game.GetPlayer())
    EndIf
EndEvent

Event OnAnimationEvent(ObjectReference source, String eventName)
    If source == Game.GetPlayer()
        BreakTruce(Game.GetPlayer())
    EndIf
EndEvent

Function NotifyTruce()
    If OSFDefeat.IsFatalWithdrawalTruce()
        Debug.Notification("You have a moment to withdraw. If you attack and fall again in this fight, you'll die.")
    Else
        Debug.Notification("You have a moment to withdraw. Attacking ends the truce.")
    EndIf
EndFunction

Function BreakTruce(Actor player)
    If OSFDefeat.IsRecoveryTruceActive(player)
        OSFDefeat.ReportTruceAttack(player)
    EndIf
EndFunction

Bool Function AbleNearby(Actor player, Actor who, Float radius)
    If !who || who == player || !OSFDefeat.CanActInAftermath(who) || who.IsDisabled() || !who.IsAIEnabled() || OSFDefeat.IsDefeated(who) || OSFDefeat.IsCaptive(who) || OSFDefeat.IsActorAISuspended(who)
        Return False
    EndIf
    Return who.Is3DLoaded() && who.GetParentCell() == player.GetParentCell() && who.GetDistance(player) <= radius
EndFunction

Bool Function ControlsSite(Actor player, Actor who)
    If !AbleNearby(player, who, 30.0) || who.IsPlayerTeammate() || who.IsChild() || who.IsInScene() || !who.HasDetectionLOS(player)
        Return False
    EndIf
    Actor target = who.GetCombatTarget()
    Return !target || target == player || target.IsDead() || target.IsBleedingOut() || OSFDefeat.IsDefeated(target)
EndFunction

Bool Function ProtectedFromAtmosphere(Actor player)
    Return player.WornHasKeyword(SuitBody) && player.WornHasKeyword(Helmet) && player.WornHasKeyword(Pack)
EndFunction

Function RecordTrail(Actor player)
    ; A single reusable marker records recently walked exterior ground. Reject height jumps,
    ; interrupted samples, and atmospheric dangers when the player lacks protection.
    If player.IsDead() || player.IsInCombat() || player.IsOnMount() || player.IsFlying() || player.GetSitState() || player.IsInScene() || OSFDefeat.IsDefeated(player) || OSFDefeat.IsRecoveryTruceActive(player)
        Return
    EndIf
    If LocalRecovery.GetValue() <= 0.0 || !player.Is3DLoaded() || player.IsInInterior() || player.IsInSpaceEx(True) || !player.GetCurrentPlanet()
        Return
    EndIf
    Bool outside = NeedsSuit.IsTrue(player)
    If Hazardous.IsTrue(player) && !outside || outside && !ProtectedFromAtmosphere(player)
        Return
    EndIf
    If trailReady && trail && trail.GetParentCell() == player.GetParentCell() && trail.GetDistance(player) < 8.0
        StartTimer(90.0, trailExpiryTimer)
        Return
    EndIf
    trailReady = False
    If !trail
        trail = player.PlaceAtMe(MarkerBase, 1, True)
    Else
        trail.MoveTo(player)
    EndIf
    If trail
        trail.MoveToNearestNavmeshLocation()
        trailNeedsSuit = outside
        trailReady = !player.IsInCombat() && trail.GetParentCell() == player.GetParentCell() && trail.GetDistance(player) < 1.25 && !OSFDefeat.IsDefeated(player)
        StartTimer(90.0, trailExpiryTimer)
    EndIf
EndFunction

Event OnTimer(Int timerID)
    If timerID == trailTimer
        RecordTrail(Game.GetPlayer())
        StartTimer(7.0, trailTimer)
    ElseIf timerID == repeatTimer
        recentCell = None
    ElseIf timerID == trailExpiryTimer
        trailReady = False
    EndIf
EndEvent

Bool Function SaferThanGround(Actor player, ObjectReference point, Actor[] attackers)
    If !point || point.IsDisabled() || point.IsDeleted() || point.GetParentCell() != player.GetParentCell() || point.GetCurrentLocation() != player.GetCurrentLocation()
        Return False
    EndIf
    Float separation = player.GetDistance(point)
    If separation < 4.0 || separation > 40.0
        Return False
    EndIf
    Int i = 0
    While attackers && i < attackers.Length
        Actor enemy = attackers[i]
        If AbleNearby(player, enemy, 75.0) && (point.GetDistance(enemy) < 8.0 || point.GetDistance(enemy) < player.GetDistance(enemy))
            Return False
        EndIf
        i += 1
    EndWhile
    Return True
EndFunction

ObjectReference Function RetreatPoint(Actor player)
    If player.IsInScene() || player.IsOnMount() || player.GetCurrentShipRef() || (NeedsSuit.IsTrue(player) || Hazardous.IsTrue(player)) && !ProtectedFromAtmosphere(player)
        Return None
    EndIf
    Actor[] threats = OSFDefeat.GetLastPlayerRecentHostileAttackers()
    ObjectReference[] points = player.FindAllReferencesWithKeyword(RecoveryMarker, 40.0)
    ObjectReference best
    Int i = 0
    While points && i < points.Length
        ObjectReference point = points[i]
        If SaferThanGround(player, point, threats) && (!best || point.GetDistance(player) < best.GetDistance(player))
            best = point
        EndIf
        i += 1
    EndWhile
    If !best && trailReady && !player.IsInInterior() && trailNeedsSuit == NeedsSuit.IsTrue(player) && SaferThanGround(player, trail, threats)
        best = trail
    EndIf
    Return best
EndFunction

ObjectReference Function NearbyShipDoor(Actor player)
    If player.IsInInterior() || player.IsOnMount() || player.IsInScene() || !player.GetCurrentPlanet() || !Game.IsFastTravelControlsEnabled()
        Return None
    EndIf
    SpaceshipReference ship = Game.GetPlayerHomeSpaceShip()
    If !ship || !ship.IsLanded() || !ship.Is3DLoaded() || ship.GetCurrentPlanet() != player.GetCurrentPlanet()
        Return None
    EndIf
    ObjectReference[] doors = ship.GetExteriorLoadDoors()
    Int i = 0
    While doors && i < doors.Length
        ObjectReference hatch = doors[i]
        If hatch && hatch.GetParentCell() == player.GetParentCell() && hatch.Is3DLoaded() && !hatch.IsDisabled() && !hatch.IsLocked() && !hatch.IsDoorInaccessible() && !hatch.IsActivationBlocked()
            Cell destination = hatch.GetTeleportCell()
            If destination && destination.GetParentRef() == ship && player.GetDistance(hatch) <= 60.0
                ; Cower can turn the player's detection cone away from the hatch.
                ; The vanilla boarding deck and a clear sightline are physical checks.
                ObjectReference deck = hatch.GetLinkedRef()
                If (deck && deck.IsInTrigger(player)) || player.HasDirectLOS(hatch) || player.HasDetectionLOS(hatch)
                    Return hatch
                EndIf
            EndIf
        EndIf
        i += 1
    EndWhile
    Return None
EndFunction

Bool Function Current(Actor player, String holder, String token)
    Return OSFDefeat.IsDefeated(player) && OSFDefeat.GetDefeatLeaseHolder(player) == holder && (token == "" || OSFDefeat.IsPlayerConsequenceOwner(token))
EndFunction

Bool Function AwaitRecovery(Actor player)
    Int attempts = 0
    While attempts < 35 && OSFDefeat.IsDefeated(player)
        Utility.Wait(0.1)
        attempts += 1
    EndWhile
    Return !player.IsDead() && !OSFDefeat.IsDefeated(player)
EndFunction

Bool Function RecoverForCustody(Actor player, String token, String holder)
    If !Current(player, holder, token) || !OSFDefeat.RecoverActorWithTruce(player, 30.0)
        Return False
    EndIf
    Return AwaitRecovery(player) && OSFDefeat.IsPlayerConsequenceOwner(token) && OSFDefeat.IsRecoveryTruceActive(player)
EndFunction

Function Wake(Actor player, String holder, Float health, Bool canMove = True, String token = "")
    If !Current(player, holder, token)
        Return
    EndIf
    If LocalRecovery.GetValue() <= 0.0
        OSFDefeat.SetRecoveryHealthFraction(player, 1.0)
        OSFDefeat.RecoverActor(player)
        Return
    EndIf
    Cell site = player.GetParentCell()
    Bool repeatLoss = canMove && recentCell && recentCell == site
    If !Current(player, holder, token) || !OSFDefeat.SetRecoveryHealthFraction(player, health)
        Return
    EndIf
    Bool dispatched
    If canMove
        dispatched = OSFDefeat.RecoverPlayerForWithdrawal()
    Else
        dispatched = OSFDefeat.RecoverActorWithTruce(player, 30.0)
    EndIf
    If !dispatched
        Return
    EndIf
    If !AwaitRecovery(player) || !OSFDefeat.IsRecoveryTruceActive(player) || player.GetParentCell() != site || token != "" && !OSFDefeat.IsPlayerConsequenceOwner(token)
        Return
    EndIf
    NotifyTruce()
    recentCell = site
    StartTimer(90.0, repeatTimer)
    ; Inspect travel controls, pose and the hatch after surrendering the down-state.
    ObjectReference hatch
    If repeatLoss
        hatch = NearbyShipDoor(player)
    EndIf
    ObjectReference point
    If hatch
        SpaceshipReference homeShip = Game.GetPlayerHomeSpaceShip()
        If homeShip && hatch == NearbyShipDoor(player)
            hatch.Activate(player)
            Int tries = 0
            While tries < 15 && player.GetParentCell() == site && OSFDefeat.IsRecoveryTruceActive(player)
                Utility.Wait(0.2)
                tries += 1
            EndWhile
            If player.GetCurrentShipRef() == homeShip && player.GetParentCell() != site
                Debug.Notification("You make it back to the landing bay.")
                Return
            EndIf
        EndIf
        If player.GetParentCell() != site || !OSFDefeat.IsRecoveryTruceActive(player) || token != "" && !OSFDefeat.IsPlayerConsequenceOwner(token)
            Return
        EndIf
    EndIf
    If canMove
        point = RetreatPoint(player)
    EndIf
    If point && !point.IsDisabled() && point.GetParentCell() == site
        player.MoveTo(point)
    EndIf
EndFunction

Event OnQuestShutdown()
    If recoveredToken
        OSFDefeat.UnregisterForPlayerRecovered(recoveredToken)
    EndIf
    CancelTimer(trailTimer)
    CancelTimer(repeatTimer)
    CancelTimer(trailExpiryTimer)
    If trail
        trail.Delete()
        trail = None
    EndIf
    UnregisterForAllEvents()
EndEvent
