Scriptname OSFDefeatCoreOutcomeProbe Hidden
; Disposable acceptance scenarios. Use the normal lethal-hit path in every case.

Function Note(String text) Global
    Debug.Trace("[OSFDefeatCoreTest] " + text)
    Debug.TraceUser("OSFDefeatCoreTest", text)
EndFunction

Function Result(Int mode, String nonce, Bool passed, String detail) Global
    Note("RESULT mode=" + mode + " passed=" + passed + " nonce=" + nonce + " " + detail)
EndFunction

Actor Function SpawnActor(Actor player, Int baseID) Global
    Actor enemy = player.PlaceAtMe(Game.GetForm(baseID), 1, False, True) as Actor
    If enemy
        enemy.MoveTo(player, 0.0, 3.0, 0.1)
        enemy.Enable()
        Int i = 0
        While !enemy.Is3DLoaded() && i < 40
            Utility.Wait(0.1)
            i += 1
        EndWhile
    EndIf
    Return enemy
EndFunction

Bool Function Down(Actor player, Actor attacker) Global
    If !attacker || OSFDefeat.IsDefeated(player) || OSFDefeat.IsRecoveryTruceActive(player)
        Return False
    EndIf
    ; The named attacker supplies the entire lethal hit at the player's current Health.
    If !OSFDefeatAcceptanceProbe.ApplyScriptedDamage(player, attacker, 3)
        Return False
    EndIf
    Int i = 0
    While !OSFDefeat.IsDefeated(player) && i < 50
        Utility.WaitMenuPause(0.05)
        i += 1
    EndWhile
    Return OSFDefeat.IsDefeated(player) && OSFDefeat.GetLastPlayerAggressor() == attacker
EndFunction

Bool Function AwaitWake(Actor player) Global
    Int i = 0
    While OSFDefeat.IsDefeated(player) && i < 130
        Utility.WaitMenuPause(0.2)
        i += 1
    EndWhile
    Return !player.IsDead() && !OSFDefeat.IsDefeated(player) && OSFDefeat.GetDefeatLeaseHolder(player) == ""
EndFunction

Float Function HealthShare(Actor player) Global
    Return player.GetValuePercentage(Game.GetForm(0x2D4) as ActorValue)
EndFunction

Int Function StartingCredits(Actor player) Global
    MiscObject credits = Game.GetCredits()
    player.AddItem(credits, 500, True)
    Int balance = player.GetItemCount(credits)
    Note("starting credits=" + balance)
    Return balance
EndFunction

Function Companion(Int mode, String nonce, Actor player) Global
    Actor sarah = Game.GetForm(0x5986) as Actor
    SQ_FollowersScript roster = SQ_FollowersScript.GetScript()
    player.MoveTo(Game.GetForm(0x23605) as ObjectReference, 0.0, 28.0, 0.1)
    Utility.Wait(2.0)
    player.MoveToNearestNavmeshLocation()
    Actor[] initialFollowers = roster.GetFollowers(True, False)
    If !initialFollowers || initialFollowers.Find(sarah) < 0
        sarah.Enable()
        roster.SQ_Companions.SetRoleActive(sarah, False)
    EndIf
    If !sarah.Is3DLoaded() || sarah.GetParentCell() != player.GetParentCell()
        sarah.MoveTo(player)
    EndIf
    Utility.Wait(0.5)
    Actor[] followers = roster.GetFollowers(True, False)
    If !followers || followers.Find(sarah) < 0 || !sarah.IsPlayerTeammate()
        Result(mode, nonce, False, "Sarah is not an active vanilla follower; roster=" + followers + " package=" + Game.GetPlayerFollowers() + " teammate=" + sarah.IsPlayerTeammate())
        Return
    EndIf
    MiscObject credits = Game.GetCredits()
    Int cash = StartingCredits(player)
    Actor enemy = SpawnActor(player, 0x270252)
    sarah.MoveTo(player, 0.0, 5.0, 0.05)
    sarah.MoveToNearestNavmeshLocation()
    Float startRange = sarah.GetDistance(player)
    If mode == 9
        ActorValue health = Game.GetForm(0x2D4) as ActorValue
        sarah.SetValue(health, 5000)
        enemy.SetValue(health, 5000)
        enemy.StartCombat(sarah, True)
        sarah.StartCombat(enemy, True)
        Int engage = 0
        While !sarah.IsInCombat() && engage < 15
            Utility.Wait(0.1)
            engage += 1
        EndWhile
        Note("before loss Sarah fighting=" + sarah.IsInCombat() + " target=" + sarah.GetCombatTarget())
    EndIf
    If !Down(player, enemy)
        Result(mode, nonce, False, "attributed lethal hit failed")
        Return
    EndIf
    ; Credit the finishing hit to the actual follower, then let her own AI and
    ; the core assessment perform every part of the approach and recovery.
    If mode == 3 && (enemy.IsDead() || !OSFDefeatAcceptanceProbe.ApplyScriptedDamage(enemy, sarah, 3))
        Result(mode, nonce, False, "could not credit the finishing hit to Sarah")
        Return
    EndIf
    If mode == 9
        enemy.StartCombat(sarah, True)
        sarah.StartCombat(enemy, True)
    EndIf
    Note("helperState active=" + Game.GetPlayerFollowers() + " able=" + OSFDefeat.CanActInAftermath(sarah) + " ai=" + sarah.IsAIEnabled() + " loaded=" + sarah.Is3DLoaded() + " scene=" + sarah.IsInScene() + " hostile=" + sarah.IsHostileToActor(player) + " mounted=" + sarah.IsOnMount() + " teammate=" + sarah.IsPlayerTeammate() + " waiting=" + SQ_FollowersScript.GetScript().IsWaiting(sarah) + " cell=" + sarah.GetParentCell() + " LOS=" + sarah.HasDetectionLOS(player))
    Float nearest = sarah.GetDistance(player)
    Bool cleared = False
    Bool disputed = False
    Int tick = 0
    While OSFDefeat.IsDefeated(player) && tick < 100
        Float range = sarah.GetDistance(player)
        If range < nearest
            nearest = range
        EndIf
        If enemy.IsDead() && !sarah.IsInCombat()
            cleared = True
        ElseIf !enemy.IsDead() && sarah.IsInCombat() && sarah.GetCombatTarget() == enemy
            disputed = True
        EndIf
        If tick == 12
            Note("during rescue active=" + Game.GetPlayerFollowers() + " able=" + OSFDefeat.CanActInAftermath(sarah) + " teammate=" + sarah.IsPlayerTeammate() + " inScene=" + sarah.IsInScene() + " inCombat=" + sarah.IsInCombat() + " at=" + range)
        EndIf
        Utility.WaitMenuPause(0.15)
        tick += 1
    EndWhile
    Bool up = AwaitWake(player)
    Float hp = HealthShare(player)
    Bool truce = OSFDefeat.IsRecoveryTruceActive(player)
    Bool passed = up && cleared && startRange > 2.5 && nearest <= 2.5 && truce && hp > 0.38 && hp < 0.42 && player.GetItemCount(credits) == cash
    If mode == 9
        passed = up && disputed && !enemy.IsDead() && !cleared && truce && hp > 0.23 && hp < 0.27 && player.GetItemCount(credits) == cash && OSFDefeat.GetLastPlayerConsequenceId() == "osfdefeat.core.aftermath"
        Note("disputed=" + disputed + " livingOpponent=" + !enemy.IsDead() + " helperTarget=" + sarah.GetCombatTarget())
    EndIf
    Result(mode, nonce, passed, "helper=" + sarah + " initialMeters=" + startRange + " closestMeters=" + nearest + " threatDead=" + enemy.IsDead() + " cleared=" + cleared + " inCombat=" + sarah.IsInCombat() + " cell=" + sarah.GetParentCell() + " hp=" + hp + " truce=" + truce + " up=" + up + " debit=" + (cash - player.GetItemCount(credits)) + " outcome=" + OSFDefeat.GetLastPlayerConsequenceId())
EndFunction

Function Custody(Int mode, String nonce, Actor player) Global
    ; Starfield.esm / CrimeFactionUC PRIS group for New Atlantis.
    ObjectReference landing = Game.GetForm(0x23605) as ObjectReference
    ObjectReference jail = Game.GetForm(0x2B5BF7) as ObjectReference
    player.MoveTo(landing, 0.0, 8.0, 0.1)
    Utility.Wait(2.0)
    Cell origin = player.GetParentCell()
    Actor guardNPC = SpawnActor(player, 0x246C4B)
    Faction crime = guardNPC.GetCrimeFaction()
    Faction security = Game.GetForm(0x52ADC) as Faction
    If !crime || crime != Game.GetForm(0x5BD93) || !guardNPC.IsInFaction(security) || origin == jail.GetParentCell()
        Result(mode, nonce, False, "invalid guard or start; guard=" + guardNPC + " crime=" + crime + " cell=" + origin)
        Return
    EndIf
    MiscObject credits = Game.GetCredits()
    Int cash = StartingCredits(player)
    Form keepsake = Game.GetForm(0xABF9) ; med pack
    player.AddItem(keepsake, 1, True)
    Int stock = player.GetItemCount(keepsake)
    guardNPC.StartCombat(player)
    Utility.Wait(0.3)
    If mode == 4
        crime.SetCrimeGold(650)
    Else
        crime.SetCrimeGold(0)
    EndIf
    crime.SetCrimeGoldViolent(0)
    Int bounty = crime.GetCrimeGold()
    Note("guard=" + guardNPC + " crime=" + crime + " bountyBefore=" + bounty + " hostile=" + guardNPC.IsHostileToActor(player) + " LOS=" + guardNPC.HasDetectionLOS(player) + " origin=" + origin + " jailCell=" + jail.GetParentCell())
    If !Down(player, guardNPC)
        Result(mode, nonce, False, "attributed guard hit failed")
        Return
    EndIf
    If mode == 7
        ; The guard stays with the downed player. Keep the no-bounty case
        ; separate from the valid withdrawal when a guard turns to another fight.
        guardNPC.StopCombat()
        guardNPC.SetAngle(0.0, 0.0, guardNPC.GetAngleZ() + guardNPC.GetHeadingAngle(player))
        guardNPC.SetLookAt(player, True)
        OSFDefeatCoreRecovery recovery = Game.GetFormFromFile(0x802, "OSFDefeatCore.esm") as OSFDefeatCoreRecovery
        Note("guard controls site=" + recovery.ControlsSite(player, guardNPC) + " credited hostile=" + OSFDefeat.WasLastPlayerAggressorHostile())
    EndIf
    Bool up = AwaitWake(player)
    Int i = 0
    If mode == 4
        While (player.GetParentCell() != jail.GetParentCell() || crime.GetCrimeGold() != 0) && i < 100
            Utility.WaitMenuPause(0.25)
            i += 1
        EndWhile
    Else
        Utility.Wait(1.0)
    EndIf
    Float jailRange = -1.0
    If player.GetParentCell() == jail.GetParentCell()
        jailRange = player.GetDistance(jail)
    EndIf
    Bool atJail = jailRange >= 0.0 && jailRange < 12.0
    String id = OSFDefeat.GetLastPlayerConsequenceId()
    Float hp = HealthShare(player)
    Bool passed = up && stock > 0 && player.GetItemCount(keepsake) == stock && cash == player.GetItemCount(credits)
    If mode == 4
        passed = passed && id == "osfdefeat.core.custody" && atJail && bounty == 650 && crime.GetCrimeGold() == 0 && !OSFDefeat.IsRecoveryTruceActive(player)
    Else
        passed = passed && id == "osfdefeat.core.recovery" && !atJail && player.GetParentCell() == origin && bounty == 0 && OSFDefeat.IsRecoveryTruceActive(player) && hp >= 0.23 && hp <= 0.27
    EndIf
    Result(mode, nonce, passed, "outcome=" + id + " actualCell=" + player.GetParentCell() + " jailMeters=" + jailRange + " atJail=" + atJail + " bountyBefore=" + bounty + " bountyAfter=" + crime.GetCrimeGold() + " debit=" + (cash - player.GetItemCount(credits)) + " keepsakeBefore=" + stock + " keepsakeAfter=" + player.GetItemCount(keepsake) + " up=" + up + " truce=" + OSFDefeat.IsRecoveryTruceActive(player) + " hp=" + hp)
EndFunction

Function RepeatLoss(Int mode, String nonce, Actor player) Global
    ; Test a solo loss even when the seed save already has a recruited companion.
    Actor[] companions = Game.GetPlayerFollowers()
    Int followerIndex = 0
    While companions && followerIndex < companions.Length
        SQ_FollowersScript.GetScript().CommandWait(companions[followerIndex])
        companions[followerIndex].MoveTo(Game.GetForm(0x2B5BF7) as ObjectReference)
        followerIndex += 1
    EndWhile
    SpaceshipReference ship
    ObjectReference hatch
    ObjectReference pad
    ObjectReference refuge
    If mode == 5
        pad = Game.GetForm(0x23605) as ObjectReference
        player.MoveTo(pad, 0.0, 15.0, 0.1)
        Utility.Wait(2.0)
        SQ_PlayerShipScript ships = Game.GetForm(0x174A2) as SQ_PlayerShipScript
        ship = ships.DebugCreateHomeShipLanded(pad)
        Int step = 0
        While !hatch && ship && step < 60
            ObjectReference[] doors = ship.GetExteriorLoadDoors()
            If doors && doors.Length > 0
                hatch = doors[0]
            EndIf
            If !hatch
                Utility.Wait(0.25)
            EndIf
            step += 1
        EndWhile
        If !ship || !hatch || !ship.IsLanded()
            Result(mode, nonce, False, "landed ship setup failed; home=" + ship + " hatch=" + hatch)
            Return
        EndIf
        player.MoveTo(hatch, 0.0, 5.0, 0.05)
        player.MoveToNearestNavmeshLocation()
        Utility.Wait(1.0)
        Note("home=" + ship + " hatch=" + hatch + " hatchCell=" + hatch.GetParentCell() + " playerCell=" + player.GetParentCell() + " destination=" + hatch.GetTeleportCell() + " distance=" + player.GetDistance(hatch) + " LOS=" + player.HasDetectionLOS(hatch) + " fastTravelControls=" + Game.IsFastTravelControlsEnabled())
    ElseIf mode == 8
        player.MoveTo(Game.GetForm(0x23605) as ObjectReference, 0.0, 32.0, 0.1)
        Utility.Wait(2.0)
        player.MoveToNearestNavmeshLocation()
    EndIf
    ObjectReference ground = player.PlaceAtMe(Game.GetForm(0x34), 1, True)
    ground.MoveTo(player)
    ; MoveTo at a Frontier ramp can settle onto the floor below its navmesh
    ; point. Establish the standing position before either loss is injected.
    If mode == 5
        player.MoveTo(ground)
        Utility.Wait(2.0)
        ground.MoveTo(player)
    EndIf
    Cell origin = player.GetParentCell()
    Int cash = StartingCredits(player)
    Int loss = 1
    Float firstX
    Float firstY
    Float firstZ
    While loss <= 2
        Actor enemy = SpawnActor(player, 0x270252)
        If loss == 1
            firstX = player.X
            firstY = player.Y
            firstZ = player.Z
        Else
            If mode == 5 && player.GetParentCell() == origin
                player.SetPosition(firstX, firstY, firstZ)
            EndIf
            Float dx = player.X - firstX
            Float dy = player.Y - firstY
            Float dz = Math.Abs(player.Z - firstZ)
            ; Compare the player's standing coordinates on both hits. An XMarker
            ; moved to the player can be above their feet on the landing ramp.
            If player.GetParentCell() != origin || dx * dx + dy * dy > 2.25 || dz > 2.1
                Result(mode, nonce, False, "second hit is outside the original spot; dx=" + dx + " dy=" + dy + " dz=" + dz)
                Return
            EndIf
        EndIf
        If !Down(player, enemy)
            Result(mode, nonce, False, "failed lethal hit #" + loss)
            Return
        EndIf
        enemy.Disable()
        If ship && loss == 2
            OSFDefeatCoreRecovery recovery = Game.GetFormFromFile(0x802, "OSFDefeatCore.esm") as OSFDefeatCoreRecovery
            Cell cabin = hatch.GetTeleportCell()
            Bool correctShip = cabin && cabin.GetParentRef() == ship
            ObjectReference deck = hatch.GetLinkedRef()
            Note("boarding deck=" + deck + " onDeck=" + (deck && deck.IsInTrigger(player)) + " directLOS=" + player.HasDirectLOS(hatch) + " playerPlanet=" + player.GetCurrentPlanet() + " shipPlanet=" + ship.GetCurrentPlanet() + " fastTravel=" + Game.IsFastTravelControlsEnabled() + " playerScene=" + player.IsInScene())
            Note("second loss hatch eligibility=" + recovery.NearbyShipDoor(player) + " home=" + Game.GetPlayerHomeSpaceShip() + " landed=" + ship.IsLanded() + " loaded=" + ship.Is3DLoaded() + " hatchLoaded=" + hatch.Is3DLoaded() + " locked=" + hatch.IsLocked() + " inaccessible=" + hatch.IsDoorInaccessible() + " blocked=" + hatch.IsActivationBlocked() + " LOS=" + player.HasDetectionLOS(hatch) + " range=" + player.GetDistance(hatch) + " destination=" + cabin + " correctShip=" + correctShip)
        EndIf
        If !AwaitWake(player)
            Result(mode, nonce, False, "failed wake #" + loss)
            Return
        EndIf
        Utility.Wait(1.0)
        Float hp = HealthShare(player)
        Bool truce = OSFDefeat.IsRecoveryTruceActive(player)
        Note("loss=" + loss + " cell=" + player.GetParentCell() + " ship=" + player.GetCurrentShipRef() + " metersFromLoss=" + player.GetDistance(ground) + " hp=" + hp + " truce=" + truce)
        If hp < 0.23 || hp > 0.27 || !truce
            Result(mode, nonce, False, "wounded recovery failed #" + loss)
            Return
        EndIf
        If loss == 1
            If player.GetParentCell() != origin || player.GetCurrentShipRef()
                Result(mode, nonce, False, "boarded on first loss")
                Return
            EndIf
            Int waits = 0
            While OSFDefeat.IsRecoveryTruceActive(player) && waits < 85
                Utility.Wait(0.5)
                waits += 1
            EndWhile
            If mode == 8
                ; Stand on nearby navigable ground long enough for the shipped seven-second
                ; sampler. This untagged marker only measures the eventual destination.
                player.MoveTo(ground, 10.0, 0.0, 0.0)
                player.MoveToNearestNavmeshLocation()
                Utility.Wait(0.5)
                refuge = player.PlaceAtMe(Game.GetForm(0x34), 1, True)
                refuge.MoveTo(player)
                Utility.Wait(9.0)
                Note("refuge sample separation=" + ground.GetDistance(refuge) + " cell=" + refuge.GetParentCell() + " combat=" + player.IsInCombat())
                If refuge.GetParentCell() != origin || ground.GetDistance(refuge) < 8.0 || ground.GetDistance(refuge) > 35.0
                    Result(mode, nonce, False, "refuge fixture was outside the local retreat range")
                    Return
                EndIf
            EndIf
            If mode == 8 || Math.Abs(player.X - firstX) > 1.0 || Math.Abs(player.Y - firstY) > 1.0
                player.MoveTo(ground)
            EndIf
            Utility.Wait(0.25)
        EndIf
        loss += 1
    EndWhile
    Bool arrived = False
    If ship
        Int moves = 0
        While player.GetCurrentShipRef() != ship && moves < 60
            Utility.WaitMenuPause(0.25)
            moves += 1
        EndWhile
        arrived = player.GetCurrentShipRef() == ship && player.GetParentCell() != origin
        If !arrived
            OSFDefeatCoreRecovery recovery = Game.GetFormFromFile(0x802, "OSFDefeatCore.esm") as OSFDefeatCoreRecovery
            Note("after wake hatch=" + recovery.NearbyShipDoor(player) + " landed=" + ship.IsLanded() + " loaded=" + ship.Is3DLoaded() + " range=" + player.GetDistance(hatch) + " travel=" + Game.IsFastTravelControlsEnabled())
        EndIf
    ElseIf refuge
        arrived = player.GetParentCell() == origin && player.GetDistance(refuge) < 2.0 && player.GetDistance(ground) > 4.0
    Else
        arrived = player.GetParentCell() == origin && player.GetDistance(ground) < 2.0
    EndIf
    Bool passed = arrived && !OSFDefeat.IsDefeated(player) && player.GetItemCount(Game.GetCredits()) == cash
    Float localDistance = -1.0
    If player.GetParentCell() == origin
        localDistance = player.GetDistance(ground)
    EndIf
    Result(mode, nonce, passed, "twoLosses=true destinationVerified=" + arrived + " startCell=" + origin + " finalCell=" + player.GetParentCell() + " finalShip=" + player.GetCurrentShipRef() + " expectedShip=" + ship + " localMetersFromLoss=" + localDistance + " hp=" + HealthShare(player) + " truce=" + OSFDefeat.IsRecoveryTruceActive(player))
EndFunction

Function Case(Int mode, String nonce) Global
    Debug.OpenUserLog("OSFDefeatCoreTest")
    Actor player = Game.GetPlayer()
    If !Game.IsPluginInstalled("OSFDefeatCore.esm") || Game.IsPluginInstalled("OSFDefeatBasic.esm") || Game.IsPluginInstalled("OSFSurrender.esp") || Game.IsPluginInstalled("OSFDefeatShadows.esm") || Game.IsPluginInstalled("ConstellationMP.esm")
        Result(mode, nonce, False, "expected only the core encounter plugin")
        Return
    EndIf
    Note("starting mode=" + mode + " nonce=" + nonce)
    If mode == 3 || mode == 9
        Companion(mode, nonce, player)
    ElseIf mode == 4 || mode == 7
        Custody(mode, nonce, player)
    ElseIf mode == 5 || mode == 6 || mode == 8
        RepeatLoss(mode, nonce, player)
    EndIf
EndFunction
