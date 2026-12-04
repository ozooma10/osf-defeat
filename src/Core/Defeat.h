#pragma once

#include "pch.h"

#include "Core/DefeatRegistry.h"

namespace OSFDefeat::Defeat
{
	bool DefeatActor(RE::Actor* a_victim, RE::Actor* a_aggressor, DefeatCause a_cause = DefeatCause::kScripted);
	bool RecoverActor(RE::Actor* a_actor, bool a_resumeAI, float a_truceSeconds = 0.0f, bool a_withdrawal = false);

	// Fatal exit: the second way a defeat can end. Instead of recovering the actor, the framework
	// hands back every engine property it borrowed, drops the registry record, lease, capture
	// relationship and captive faction, then opens its own vanilla-lethality window and drives Health
	// past zero — so the engine commits the death the clamp prevented, attributed to a_killer.
	//
	// This is how a consequence pack authors an execution, a hazard death, or any ending the player
	// does not walk away from, without improvising flag surgery in Papyrus.
	//
	// Refused when a_actor is not currently defeated (the vanilla kill is the right verb there), when
	// it is already dead, or when a non-player actor was essential before its defeat: the engine would
	// route that actor to bleedout instead of killing it, and the framework will not clear a
	// protection flag it never set. No recovery callback fires — this is not a recovery, and the death
	// is already observable through the vanilla actor death events content uses. Game thread.
	bool KillDefeatedActor(RE::Actor* a_actor, RE::Actor* a_killer = nullptr);

	// How a defeated actor went down; kNone when not defeated.
	[[nodiscard]] DefeatCause GetDefeatCause(const RE::Actor* a_victim);

	// Emergency escape / safe uninstall: recovers every defeated actor (overriding any lease),
	// resumes every framework-suspended actor's AI, and strips every owned captive-faction membership, so
	// the co-save empties on the next save and the DLL can be removed mid-playthrough. Also the
	// user-facing unstick verb (console: cgf "OSFDefeat.ForceRecoverAll"). Returns the number of
	// actors recovered. Game thread.
	std::size_t ForceRecoverAll();

	[[nodiscard]] bool IsDefeated(const RE::Actor* a_victim);
	[[nodiscard]] bool IsDamageImmune(const RE::Actor* a_victim);
	[[nodiscard]] std::vector<RE::Actor*> GetAllDefeated(bool a_loadedOnly);

	// Persistence supplies the complete record, including a validated prior-state snapshot.
	// a_recoveryHealthFraction defaults to 1.0 for co-saves written before the field existed.
	void RestoreFromSave(FormID a_id, float a_registeredDay, FormID a_aggressor, float a_autoRecoverAtDay,
		float a_leaseExpiresAtDay, std::string a_leaseHolderId, DefeatCause a_cause,
		ActorStateSnapshot a_priorState, float a_recoveryHealthFraction = 1.0f);

	void               SuspendAI(RE::Actor* a_actor);
	void               ResumeAI(RE::Actor* a_actor);
	[[nodiscard]] bool IsAISuspended(const RE::Actor* a_actor);

	// Persistence support for explicitly suspended actors. The bool is the AI-enabled state that
	// must be restored, so ResumeAI never blindly enables AI that another system had disabled.
	[[nodiscard]] std::vector<std::pair<FormID, bool>> SnapshotAISuspensions();
	void RestoreAISuspension(FormID a_id, bool a_wasAIEnabled);
	void ResetRuntimeState();
}
