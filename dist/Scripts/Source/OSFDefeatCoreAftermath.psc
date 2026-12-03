Scriptname OSFDefeatCoreAftermath extends Quest
{The ordinary wounded, robbery and custody responses included with OSF Defeat.}

OSFDefeatCoreRecovery Property Recovery Auto Const Mandatory

Event OnQuestInit()
    String id = OSFDefeat.GetLastPlayerConsequenceId()
    String token = OSFDefeat.GetPlayerConsequenceOffer(id)
    If token != ""
        RunStock(id, token)
    EndIf
    Stop()
EndEvent

Function RunStock(String id, String token)
    Actor player = Game.GetPlayer()
    Actor captor = OSFDefeat.GetLastPlayerAggressor()
    String holder = "consequence:" + id
    Faction crime
    Bool robbery = id == "osfdefeat.core.robbed"
    Bool custody = id == "osfdefeat.core.custody"
    If !robbery && !custody && id != "osfdefeat.default.down_then_recover"
        Return
    EndIf
    If custody || robbery
        If !OSFDefeat.WasLastPlayerAggressorHostile() || !Recovery.ControlsSite(player, captor) || !captor.HasKeyword(Recovery.ActorTypeHuman) || captor.IsChild()
            OSFDefeat.DeclinePlayerConsequence(id, token)
            Return
        EndIf
        If custody
            crime = captor.GetCrimeFaction()
            If !crime || crime.GetCrimeGold() <= 0
                OSFDefeat.DeclinePlayerConsequence(id, token)
                Return
            EndIf
        EndIf
    EndIf
    If !OSFDefeat.AcceptPlayerConsequence(id, token)
        Return
    EndIf
    If !Recovery.Current(player, holder, token)
        Return
    EndIf
    If custody
        ; Let vanilla change location only after Defeat has released the player. A restored save
        ; can resume this stack; the generation and live bounty must still match.
        If Recovery.RecoverForCustody(player, token, holder)
            If Recovery.AbleNearby(player, captor, 30.0) && captor.GetCrimeFaction() == crime && crime.GetCrimeGold() > 0 && OSFDefeat.IsPlayerConsequenceOwner(token) && OSFDefeat.IsRecoveryTruceActive(player)
                Debug.Notification("Security takes you into custody.")
                crime.SendPlayerToJail(abRemoveInventory = False)
                If OSFDefeat.IsPlayerConsequenceOwner(token) && OSFDefeat.IsRecoveryTruceActive(player)
                    OSFDefeat.EndRecoveryTruce(player)
                EndIf
            Else
                Debug.Notification("Security lets you go. You have a moment to withdraw.")
            EndIf
        EndIf
        Return
    EndIf
    If robbery
        MiscObject credits = Game.GetCredits()
        Int take = player.GetItemCount(credits) / 10
        If take > 2500
            take = 2500
        EndIf
        If take > 0 && Recovery.ControlsSite(player, captor) && Recovery.Current(player, holder, token)
            ; One transfer. Its return value is the actual count, including a partial transfer.
            Int taken = player.RemoveItem(credits, take, True, captor)
            If taken > 0
                Debug.Notification("Your attacker took " + taken + " credits and left you for dead.")
            EndIf
        EndIf
    EndIf
    Recovery.Wake(player, holder, 0.25, True, token)
EndFunction
