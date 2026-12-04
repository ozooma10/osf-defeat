#pragma once
#include "pch.h"
#include "Core/DefeatRegistry.h"

namespace OSFDefeat::Truce
{
    enum class Phase : std::uint8_t { kTruce, kWithdrawal, kBreaking, kEngaging, kFighting };

    struct Record
    {
        FormID actorId{};
        float expiresAtDay{};
        bool ownsFaction{};
        Phase phase{ Phase::kTruce };
        std::uint64_t generation{};  // runtime only, identifies queued attack callbacks
    };

    // Game thread, under the runtime mutation lock. Recovery adopts the faction
    // it would otherwise remove; a pre-existing, unowned membership stays unowned.
    bool Begin(RE::Actor& a_actor, float a_seconds, bool a_withdrawal = false);
    bool End(RE::Actor& a_actor, bool a_protectedOnly = false);
    // Borrowed event/damage callbacks carry only identity and save epoch to Main.
    void QueueEndForAttack(FormID a_actorId, std::uint64_t a_epoch);
    [[nodiscard]] bool IsActive(FormID a_actorId);
    [[nodiscard]] bool IsWithdrawal(FormID a_actorId);
    [[nodiscard]] bool IsReengagedHit(FormID a_actorId, RE::TESObjectREFR* a_source);
    void Tick();
    void EndAll();
    [[nodiscard]] std::vector<Record> Snapshot();
    void Restore(Record a_record);
    void Reset();
}
