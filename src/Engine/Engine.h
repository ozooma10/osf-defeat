#pragma once

#include "pch.h"

#include "Core/DefeatRegistry.h"

namespace OSFDefeat::Engine
{
	constexpr RE::ACTOR_LIFE_STATE kBleedOut = RE::ACTOR_LIFE_STATE::kBleedOut;

	[[nodiscard]] inline bool IsDead(const RE::Actor& a_actor)
	{
		// Match Papyrus Actor.IsDead: TESObjectREFR slot 0x10D, notEssential=true.
		// CommonLib's no-argument Actor helper reads a cached bit that can remain
		// clear during real death. Proven on .244 in OSF RE gameplay.defeat_damage_hook.
		return static_cast<const RE::TESObjectREFR&>(a_actor).IsDead(true);
	}

    [[nodiscard]] bool FatalReengagementEnabled();
    [[nodiscard]] bool CanActInAftermath(RE::Actor& a_actor);
	[[nodiscard]] RE::ActorValueInfo* HealthAV();
	[[nodiscard]] RE::ActorValueOwner& AVOwnerOf(RE::Actor& a_actor);

	// Game-thread snapshot before down presentation changes the equipped hand.
	[[nodiscard]] FormID PrimaryWeaponFormID(RE::Actor& a_actor);

	// Resolves who a_victim was fighting (currentCombatTarget @ Actor+0x298) to an Actor.
	// Must be called on the game thread (handle-manager reader lock).
	[[nodiscard]] RE::Actor* ResolveCombatTarget(RE::Actor* a_victim);

	// Core callers validate actor/record and hold RuntimeMutation::Mutex before entry.
	// Dispatch by actor: the player gets the essential + target-drop recipe, NPCs the per-actor one.
	void ApplyDownState(RE::Actor& a_actor, ActiveDefeat& a_defeat);
	// Recovery: hands back every framework-owned engine property and restores Health from the active
	// defeat's recoveryHealthFraction (1.0 = full, the default).
	void RestoreState(RE::Actor& a_actor, const ActiveDefeat& a_defeat, bool a_preserveFaction = false);
	// Fatal exit: the same ownership hand-back, but it writes no Health at all, so the caller can let
	// the engine commit the death the clamp prevented instead of reviving the actor first.
	void RestoreStateForFatalExit(RE::Actor& a_actor, const ActiveDefeat& a_defeat, bool a_preserveFaction = false);
	void StopCombat(RE::Actor& a_actor);

	// Drives Health past zero through the hooked ModActorValue damage path, attributing the kill to
	// a_source when one is supplied. The caller must already have left the defeat registry AND opened
	// a vanilla-lethality window, or the clamp catches this damage like any other lethal hit.
	bool ApplyLethalHealthDamage(RE::Actor& a_actor, RE::TESObjectREFR* a_source);

	// Captive-faction non-hostility, exposed on demand for content ("surrender to base"): adds a_actor to the configured captiveFaction so hostiles treat them as non-hostile.
	bool ApplyCaptiveFaction(RE::Actor& a_actor);
	bool RemoveCaptiveFaction(RE::Actor& a_actor);
	[[nodiscard]] bool HasCaptiveFactionApplied(RE::Actor& a_actor);
	[[nodiscard]] bool IsInCaptiveFaction(RE::Actor& a_actor);
	[[nodiscard]] bool IsCaptiveFactionAvailable();

	// Co-save support for the captive tracking (so a save/load mid-captivity still removes exactly the membership we introduced).
	[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> SnapshotCaptiveFactions();  // (actorID, factionID)
	void RestoreCaptiveFaction(std::uint32_t a_actorId, std::uint32_t a_factionId);
	void ResetRuntimeState();
}
