#include "pch.h"
#include "Core/Truce.h"
#include "Core/GameTime.h"
#include "Core/Recovery.h"
#include "Core/RuntimeMutation.h"
#include "Engine/Engine.h"

namespace OSFDefeat::Truce
{
    namespace
    {
        std::map<FormID, Record> g_records;
        std::shared_mutex g_lock;
        std::uint64_t g_generation{};

        bool Protected(Phase phase)
        {
            return phase == Phase::kTruce || phase == Phase::kWithdrawal;
        }

        // AI can take a moment to acquire the player after neutrality is lifted.
        constexpr float kEngageSeconds = 3.0f;

        void FinishAttack(RE::Actor& actor, std::uint64_t generation)
        {
            std::scoped_lock stateLock{ RuntimeMutation::Mutex() };
            bool removeFaction;
            {
                std::unique_lock lock{ g_lock };
                auto it = g_records.find(actor.GetFormID());
                if (it == g_records.end() || it->second.generation != generation) {
                    return;
                }
                auto& record = it->second;
                if (record.phase != Phase::kTruce && record.phase != Phase::kBreaking) {
                    return;
                }
                removeFaction = record.ownsFaction;
                if (record.phase == Phase::kBreaking) {
                    record.phase = actor.IsInCombat() ? Phase::kFighting : Phase::kEngaging;
                    record.expiresAtDay = Recovery::DeadlineForSeconds(kEngageSeconds);
                    record.ownsFaction = false;
                } else {
                    g_records.erase(it);
                }
            }
            if (removeFaction) {
                Engine::RemoveCaptiveFaction(actor);
            }
        }
    }

    bool Begin(RE::Actor& a_actor, float a_seconds, bool a_withdrawal)
    {
        std::scoped_lock stateLock{ RuntimeMutation::Mutex() };
        if (!std::isfinite(a_seconds) || a_seconds <= 0 || a_seconds > 3600 ||
            !Engine::IsCaptiveFactionAvailable()) {
            return false;
        }
        Engine::ApplyCaptiveFaction(a_actor);
        if (!Engine::IsInCaptiveFaction(a_actor)) {
            return false;
        }
        const Record record{ a_actor.GetFormID(), Recovery::DeadlineForSeconds(a_seconds),
            Engine::HasCaptiveFactionApplied(a_actor),
            a_withdrawal && a_actor.IsPlayerRef() && Engine::FatalReengagementEnabled() ?
                Phase::kWithdrawal : Phase::kTruce, ++g_generation };
        {
            std::unique_lock lock{ g_lock };
            g_records[record.actorId] = record;
        }
        Engine::StopCombat(a_actor);
        REX::INFO("[OSFDefeat] recovery truce on {:08X} for {:.1f}s", record.actorId, a_seconds);
        return true;
    }

    bool End(RE::Actor& a_actor, bool a_protectedOnly)
    {
        std::scoped_lock stateLock{ RuntimeMutation::Mutex() };
        bool owned = false;
        {
            std::unique_lock lock{ g_lock };
            const auto it = g_records.find(a_actor.GetFormID());
            if (it == g_records.end() || (a_protectedOnly && !Protected(it->second.phase))) {
                return false;
            }
            owned = it->second.ownsFaction;
            g_records.erase(it);
        }
        if (owned) {
            Engine::RemoveCaptiveFaction(a_actor);
        }
        REX::INFO("[OSFDefeat] recovery truce ended on {:08X}", a_actor.GetFormID());
        return true;
    }

    void QueueEndForAttack(FormID a_actorId, std::uint64_t a_epoch)
    {
        auto* queue = RuntimeMutation::GetTaskQueue();
        if (!a_actorId || !queue) {
            return;
        }
        std::uint64_t generation;
        {
            std::unique_lock lock{ g_lock };
            const auto it = g_records.find(a_actorId);
            if (!RuntimeMutation::IsCurrent(a_epoch) || it == g_records.end() || !Protected(it->second.phase) ||
                GameTime::NowDay() >= it->second.expiresAtDay) {
                return;
            }
            auto& record = it->second;
            generation = record.generation;
            if (record.phase == Phase::kWithdrawal) {
                // A return hit can arrive before Main removes the captive faction.
                record.phase = Phase::kBreaking;
            }
        }
        queue->AddTask([a_actorId, a_epoch, generation]() {
            std::scoped_lock stateLock{ RuntimeMutation::Mutex() };
            if (RuntimeMutation::IsCurrent(a_epoch)) {
                if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_actorId)) {
                    FinishAttack(*actor, generation);
                }
            }
        });
    }

    bool IsActive(FormID a_actorId)
    {
        std::shared_lock lock{ g_lock };
        const auto it = g_records.find(a_actorId);
        return it != g_records.end() && Protected(it->second.phase);
    }

    bool IsWithdrawal(FormID a_actorId)
    {
        std::shared_lock lock{ g_lock };
        const auto it = g_records.find(a_actorId);
        return it != g_records.end() && it->second.phase == Phase::kWithdrawal;
    }

    bool IsReengagedHit(FormID a_actorId, RE::TESObjectREFR* a_source)
    {
        std::shared_lock lock{ g_lock };
        const auto it = g_records.find(a_actorId);
        if (it == g_records.end()) {
            return false;
        }
        const auto& record = it->second;
        if (record.phase == Phase::kFighting) {
            return true;
        }
        // Before combat is observed, only a hit credited to another actor qualifies.
        return (record.phase == Phase::kBreaking ||
                (record.phase == Phase::kEngaging && GameTime::NowDay() < record.expiresAtDay)) &&
            a_source && a_source->GetFormID() != a_actorId && a_source->As<RE::Actor>();
    }

    std::vector<Record> Snapshot()
    {
        std::shared_lock lock{ g_lock };
        std::vector<Record> result;
        for (const auto& [id, record] : g_records) {
            result.push_back(record);
        }
        return result;
    }

    void Tick()
    {
        std::scoped_lock stateLock{ RuntimeMutation::Mutex() };
        for (const auto& record : Snapshot()) {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(record.actorId);
            if (!actor) {
                continue;  // Retry unresolved faction ownership when the actor returns.
            }
            if (record.phase == Phase::kBreaking) {
                FinishAttack(*actor, record.generation);
            } else if (record.phase == Phase::kFighting) {
                if (!actor->IsInCombat()) {
                    End(*actor);
                }
            } else if (GameTime::NowDay() >= record.expiresAtDay) {
                // An attack may have claimed a protected record since the snapshot.
                End(*actor, Protected(record.phase));
            } else if (record.phase == Phase::kEngaging && actor->IsInCombat()) {
                std::unique_lock lock{ g_lock };
                g_records.at(record.actorId).phase = Phase::kFighting;
            }
        }
    }

    void EndAll()
    {
        std::scoped_lock stateLock{ RuntimeMutation::Mutex() };
        for (const auto& record : Snapshot()) {
            if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(record.actorId)) {
                End(*actor);
            } else {
                // An emergency cleanup must not leave an unresolved truce renewed.
                std::unique_lock lock{ g_lock };
                auto& unresolved = g_records.at(record.actorId);
                unresolved.phase = Phase::kTruce;
                unresolved.expiresAtDay = 0;
            }
        }
    }

    void Restore(Record a_record)
    {
        std::scoped_lock stateLock{ RuntimeMutation::Mutex() };
        std::unique_lock lock{ g_lock };
        a_record.generation = ++g_generation;
        g_records.try_emplace(a_record.actorId, a_record);
    }

    void Reset()
    {
        std::scoped_lock stateLock{ RuntimeMutation::Mutex() };
        std::unique_lock lock{ g_lock };
        g_records.clear();
    }
}
