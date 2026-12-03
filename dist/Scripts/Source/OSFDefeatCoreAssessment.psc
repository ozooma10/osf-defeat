Scriptname OSFDefeatCoreAssessment extends Quest
{Resolves a natural defeat once the short companion rescue window closes.}

OSFDefeatCoreRecovery Property Recovery Auto Const Mandatory
GameplayOption Property CompanionRescue Auto Const Mandatory

Event OnQuestInit()
    Actor player = Game.GetPlayer()
    String token = OSFDefeat.GetPlayerAssessmentToken()
    If token != ""
        Assess(player, token)
    EndIf
    Stop()
EndEvent

Function Assess(Actor player, String token)
    Actor attacker = OSFDefeat.GetLastPlayerAggressor()
    Actor[] recent = OSFDefeat.GetLastPlayerRecentHostileAttackers()
    Actor[] followers = FollowingActors()
    Bool enemyHit = OSFDefeat.WasLastPlayerAggressorHostile()
    Bool approached = False
    Float until = Utility.GetCurrentRealTime() + 8.0
    ; Even a solo defeat has a short down beat. A continuing allied firefight never becomes a robbery.
    Utility.Wait(2.0)
    Actor helper = NearestFollower(player, followers)
    While helper && Utility.GetCurrentRealTime() < until && OSFDefeat.GetPlayerAssessmentToken() == token
        If CompanionRescue.GetValue() > 0.0 && !HelperFighting(followers, player) && !EnemyPresent(recent, player, attacker, enemyHit)
            If helper.GetDistance(player) <= 2.5 && (helper.HasDetectionLOS(player) || helper.HasDirectLOS(player))
                If OSFDefeat.ResolvePlayerAssessment(token, False)
                    helper.SetLookAt(player)
                    Debug.Notification("Your companion helps you to your feet.")
                    Recovery.Wake(player, "core:aftermath", 0.40, False, token)
                    helper.ClearLookAt()
                EndIf
                Return
            ElseIf !approached
                ; PathToReference is latent. Let the bounded assessment keep observing while they move.
                Var[] args = new Var[2]
                args[0] = helper
                args[1] = token
                CallFunctionNoWait("Approach", args)
                approached = True
            EndIf
        EndIf
        Utility.Wait(0.5)
        helper = NearestFollower(player, followers)
    EndWhile
    If OSFDefeat.GetPlayerAssessmentToken() != token
        Return
    EndIf
    If enemyHit && Recovery.ControlsSite(player, attacker) && !HelperFighting(followers, player)
        OSFDefeat.ResolvePlayerAssessment(token, True)
    ElseIf OSFDefeat.ResolvePlayerAssessment(token, False)
        Recovery.Wake(player, "core:aftermath", 0.25, True, token)
    EndIf
EndFunction

Actor[] Function FollowingActors()
    ; The native list reflects the current AI package. Fighting or switching
    ; packages can temporarily remove a recruited follower from that list.
    SQ_FollowersScript roster = SQ_FollowersScript.GetScript()
    Actor[] followers = roster.GetFollowers(True, False)
    Actor[] packaged = Game.GetPlayerFollowers()
    Int i = 0
    While packaged && i < packaged.Length
        Actor ally = packaged[i]
        If ally && followers.Find(ally) < 0 && !roster.IsWaiting(ally)
            followers.Add(ally)
        EndIf
        i += 1
    EndWhile
    Return followers
EndFunction

Function Approach(Actor helper, String token)
    Actor player = Game.GetPlayer()
    If OSFDefeat.GetPlayerAssessmentToken() != token || helper.IsInCombat() || helper.IsInScene()
        Return
    EndIf
    If helper.PathToReference(player, 1.0, 1.0, 1.8) == helper.PathingResult_Success
        Return
    EndIf
    ; A cowering actor is not always a valid navigation target. Try the walkable
    ; ground at their feet while the same assessment and follower are still active.
    If OSFDefeat.GetPlayerAssessmentToken() == token && helper.IsPlayerTeammate() && !helper.IsInCombat() && !helper.IsInScene()
        ObjectReference ground = player.PlaceAtMe(Recovery.MarkerBase)
        If ground
            ground.MoveTo(player)
            ground.MoveToNearestNavmeshLocation()
            If ground.GetParentCell() == player.GetParentCell() && ground.GetDistance(player) <= 2.0 && OSFDefeat.GetPlayerAssessmentToken() == token
                Int result = helper.PathToReference(ground, 1.0, 1.0, 1.0)
                If result != helper.PathingResult_Success
                    Debug.Trace("[OSFDefeat] Companion could not reach the recovery site: " + helper + " path result=" + result)
                EndIf
            EndIf
            ground.Delete()
        EndIf
    EndIf
EndFunction

Actor Function NearestFollower(Actor player, Actor[] followers)
    Actor best
    Float range = 35.0
    Int i = 0
    While followers && i < followers.Length
        Actor ally = followers[i]
        If Recovery.AbleNearby(player, ally, range) && ally.IsPlayerTeammate() && !ally.IsInScene() && !ally.IsOnMount() && !ally.IsHostileToActor(player)
            range = player.GetDistance(ally)
            best = ally
        EndIf
        i += 1
    EndWhile
    Return best
EndFunction

Bool Function HelperFighting(Actor[] followers, Actor player)
    Int i = 0
    While followers && i < followers.Length
        Actor ally = followers[i]
        If Recovery.AbleNearby(player, ally, 45.0) && ally.IsInCombat()
            Return True
        EndIf
        i += 1
    EndWhile
    Return False
EndFunction

Bool Function EnemyPresent(Actor[] recent, Actor player, Actor credited, Bool hostileHit)
    ; The recent-hit snapshot is taken before defeat pacifies the player. The credited actor
    ; is always included, even for friendly damage, so use the separate hostility snapshot for it.
    Int i = 0
    While recent && i < recent.Length
        Actor enemy = recent[i]
        If (enemy != credited || hostileHit) && Recovery.AbleNearby(player, enemy, 45.0)
            Return True
        EndIf
        i += 1
    EndWhile
    Return False
EndFunction
