#pragma once

#include "Core/Consequence.h"

namespace OSFDefeat::PlayerAftermath
{
    // Game-thread entry after the lethal-hit snapshots have been taken. Approval from
    // the assessment quest dispatches this exact candidate, even if pacification has
    // since changed the actor's faction or a pack has removed an admission keyword.
    void Begin(RE::Actor& a_player, const Consequence::PlayerConsequence& a_candidate, DefeatCause a_cause);
    void Tick();
    void Reset();

    // These synchronous decisions touch only framework state under RuntimeMutation.
    // Engine mutations from a decline or an approved assessment run on Main.
    std::string GetAssessmentToken();
    bool ResolveAssessment(std::string_view a_token, bool a_allowEncounter);
    std::string GetOffer(std::string_view a_id);
    bool Accept(std::string_view a_id, std::string_view a_token);
    bool Decline(std::string_view a_id, std::string_view a_token);

    bool IsOwner(std::string_view a_token);
    std::string OwnerToken();
    void RestoreOwner(std::string a_token);
}
