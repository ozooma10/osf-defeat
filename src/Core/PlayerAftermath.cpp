#include "pch.h"

#include "Core/PlayerAftermath.h"
#include "Core/Config.h"
#include "Core/GameTime.h"
#include "Core/Defeat.h"
#include "Core/DefeatContext.h"
#include "Core/Events.h"
#include "Core/QuestHandoff.h"
#include "Core/Recovery.h"
#include "Core/RuntimeMutation.h"

namespace OSFDefeat::PlayerAftermath
{
    namespace
    {
        constexpr FormID kPlayer = 0x14;
        constexpr std::string_view kAssessmentQuest = "OSFDefeatCoreAssessmentQuest";
        constexpr std::string_view kAssessmentLease = "core:assessment";
        constexpr std::string_view kOfferLease = "core:offer";
        constexpr std::string_view kFallbackLease = "core:recovery";
        constexpr float kAssessmentSeconds = 15.0f;
        constexpr float kOfferSeconds = 8.0f;
        enum class Phase { kAssess, kDispatch, kOffer, kRecover };
        struct Pending
        {
            std::shared_ptr<ActiveDefeat> down;
            Consequence::PlayerConsequence candidate;
            FormID cell;
            std::uint64_t epoch;
            std::string token;
            Phase phase;
            std::chrono::steady_clock::time_point deadline;
            float committedDeadline{};
        };
        std::optional<Pending> g_pending;
        std::string g_owner;
        std::uint64_t g_ownerEpoch{};

        std::string NewToken(std::string_view owner)
        {
            static const auto session = [] {
                std::random_device r;
                return (static_cast<std::uint64_t>(r()) << 32) | r();
            }();
            static std::uint64_t serial{};
            return std::format("{:016x}-{:016x}:{}", session, ++serial, owner);
        }

        void SetCoreContext(std::string_view id, std::string_view name)
        {
            Consequence::PlayerConsequence core;
            core.id = id;
            core.displayName = name;
            core.recoveryMode = Consequence::RecoveryMode::kHeld;
            DefeatContext::SetConsequence(core);
        }

        bool OwnsPendingHold(const Pending& pending)
        {
            std::string_view holder = kAssessmentLease;
            if (pending.phase == Phase::kOffer) {
                holder = kOfferLease;
            } else if (pending.phase == Phase::kRecover) {
                holder = kFallbackLease;
            }
            return pending.down->autoRecoverAtDay == 0.0f && pending.down->CopyLeaseHolderId() == holder;
        }

        bool Live(Phase phase)
        {
            return g_pending && g_pending->phase == phase && RuntimeMutation::IsCurrent(g_pending->epoch) &&
                g_pending->down == DefeatRegistry::Get(kPlayer) && OwnsPendingHold(*g_pending) &&
                std::chrono::steady_clock::now() < g_pending->deadline;
        }

        void Arm(Phase phase, std::string_view holder, float seconds)
        {
            g_pending->phase = phase;
            g_pending->deadline = std::chrono::steady_clock::now() +
                std::chrono::milliseconds{ static_cast<std::int64_t>(seconds * 1000) };
            auto& down = *g_pending->down;
            down.autoRecoverAtDay = 0;
            down.leaseExpiresAtDay = Recovery::DeadlineForSeconds(seconds);
            down.SetLeaseHolderId(std::string{holder});
        }

        void RequestFallback(std::string_view reason)
        {
            REX::INFO("[OSFDefeat] '{}' returning to plain recovery: {}", g_pending->candidate.id, reason);
            g_pending->phase = Phase::kRecover;
            g_pending->down->autoRecoverAtDay = 0.0f;
            g_pending->down->SetLeaseHolderId(std::string{kFallbackLease});
            SetCoreContext("osfdefeat.core.recovery", "Wounded recovery");
        }

        void ActivateLegacy()
        {
            auto pending = std::move(*g_pending);
            g_pending.reset();
            const auto& c = pending.candidate;
            auto& down = *pending.down;
            down.recoveryHealthFraction = c.recoveryHealthFraction;
            if (c.HoldsRecovery()) {
                down.autoRecoverAtDay = 0;
                down.SetLeaseHolderId(std::format("consequence:{}", c.id));
                float timeout = c.leaseTimeoutSeconds > 0 ? c.leaseTimeoutSeconds : Config::WatchdogSeconds();
                down.leaseExpiresAtDay = timeout > 0 ? Recovery::DeadlineForSeconds(timeout) : 0;
            } else {
                down.SetLeaseHolderId({});
                down.leaseExpiresAtDay = 0;
                down.autoRecoverAtDay = Recovery::DeadlineForSeconds(c.autoRecoveryDelaySeconds);
            }
            Consequence::MarkFiredInCell(c, pending.cell);
            DefeatContext::SetConsequence(c);
            REX::INFO("[OSFDefeat] player consequence '{}' selected", c.id);
            if (c.quest && c.startQuest) {
                QuestHandoff::TryStartQuestToken(*c.quest);
            }
            Events::BroadcastPlayerConsequenceStarted();
        }

        void Dispatch()
        {
            const auto& c = g_pending->candidate;
            if (!c.requiresAcceptance) {
                ActivateLegacy();
                return;
            }
            DefeatContext::SetConsequence(c);
            g_pending->token = NewToken(c.id);
            Arm(Phase::kOffer, kOfferLease, kOfferSeconds);
            float hold = c.leaseTimeoutSeconds > 0 ? c.leaseTimeoutSeconds : Config::WatchdogSeconds();
            // Reserve enough time for preparation as well as the pack's own watchdog.
            g_pending->committedDeadline = Recovery::DeadlineForSeconds(kOfferSeconds + (hold > 0 ? hold : 120.0f));
            REX::INFO("[OSFDefeat] offering '{}' to its quest", c.id);
            if (!QuestHandoff::TryStartQuestToken(*c.quest)) {
                RequestFallback("quest start failed");
            }
        }

        void RecoverPlain(RE::Actor& player, ActiveDefeat& down)
        {
            down.recoveryHealthFraction = 0.25f;
            SetCoreContext("osfdefeat.core.recovery", "Wounded recovery");
            if (!Defeat::RecoverActor(&player, true, 30.0f, true)) {
                // Missing pacification data must not turn an unsuccessful quest start into a permanent hold.
                REX::WARN("[OSFDefeat] protected recovery unavailable; using emergency recovery");
                down.recoveryHealthFraction = 1.0f;
                Defeat::RecoverActor(&player, true);
            }
        }
    }

    void Begin(RE::Actor& player, const Consequence::PlayerConsequence& candidate, DefeatCause cause)
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        auto down = DefeatRegistry::Get(kPlayer);
        if (!down) {
            return;
        }
        const FormID cell = player.parentCell ? player.parentCell->GetFormID() : 0;
        g_pending.emplace(Pending{down, candidate, cell, RuntimeMutation::CurrentEpoch(), NewToken("core:aftermath"),
            Phase::kDispatch, {}});
        if (cause != DefeatCause::kHealth) {
            Dispatch();
            return;
        }
        if (!QuestHandoff::QuestExists(kAssessmentQuest)) {
            // Old installs can continue to run their existing v1 quests. A rule asking
            // for the positive authority of an assessment fails closed if its ESM is missing.
            if (candidate.requiresAcceptance) {
                RequestFallback("stock assessment quest is missing");
            } else {
                ActivateLegacy();
            }
            return;
        }
        SetCoreContext("osfdefeat.core.assessment", "Assessing the fight");
        Arm(Phase::kAssess, kAssessmentLease, kAssessmentSeconds);
        g_pending->committedDeadline = Recovery::DeadlineForSeconds(120);
        if (!QuestHandoff::TryStartQuestToken(kAssessmentQuest)) {
            RequestFallback("assessment quest start failed");
        }
    }

    std::string GetAssessmentToken()
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        return Live(Phase::kAssess) ? g_pending->token : "";
    }

    bool ResolveAssessment(std::string_view token, bool allowEncounter)
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        if (!Live(Phase::kAssess) || g_pending->token != token) {
            return false;
        }
        if (allowEncounter) {
            g_pending->phase = Phase::kDispatch;
        } else {
            g_owner = token;
            g_ownerEpoch = g_pending->epoch;
            g_pending->down->SetLeaseHolderId("core:aftermath");
            g_pending->down->leaseExpiresAtDay = g_pending->committedDeadline;
            SetCoreContext("osfdefeat.core.aftermath", "Core recovery");
            g_pending.reset();
        }
        return true;
    }

    std::string GetOffer(std::string_view id)
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        return Live(Phase::kOffer) && g_pending->candidate.id == id ? g_pending->token : "";
    }

    bool Accept(std::string_view id, std::string_view token)
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        if (!Live(Phase::kOffer) || g_pending->candidate.id != id || g_pending->token != token) {
            return false;
        }
        auto* tasks = RuntimeMutation::GetTaskQueue();
        if (!tasks) {
            return false;
        }
        auto& pending = *g_pending;
        pending.down->SetLeaseHolderId(std::format("consequence:{}", id));
        pending.down->leaseExpiresAtDay = pending.committedDeadline;
        pending.down->recoveryHealthFraction = pending.candidate.recoveryHealthFraction;
        Consequence::MarkFiredInCell(pending.candidate, pending.cell);
        g_owner = token;
        g_ownerEpoch = pending.epoch;
        g_pending.reset();
        REX::INFO("[OSFDefeat] quest accepted player consequence '{}'", id);
        tasks->AddTask([owner = g_owner] {
            if (IsOwner(owner)) {
                Events::BroadcastPlayerConsequenceStarted();
            }
        });
        return true;
    }

    bool Decline(std::string_view id, std::string_view token)
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        if (!Live(Phase::kOffer) || g_pending->candidate.id != id || g_pending->token != token) {
            return false;
        }
        RequestFallback("quest declined before acceptance");
        return true;
    }

    void Tick()
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        const auto down = DefeatRegistry::Get(kPlayer);
        if (g_pending && (!RuntimeMutation::IsCurrent(g_pending->epoch) || g_pending->down != down ||
            !OwnsPendingHold(*g_pending))) {
            g_pending.reset();
        }
        if (!down) {
            return;
        }
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }
        if (!g_pending) {
            // The sidecar deliberately preserves the phase through the existing lease field.
            // A restored pre-commit stack cannot safely use transient captor/location snapshots.
            const auto holder = down->CopyLeaseHolderId();
            if (holder == kAssessmentLease || holder == kOfferLease || holder == kFallbackLease) {
                RecoverPlain(*player, *down);
            }
            return;
        }
        if (g_pending->phase == Phase::kDispatch) {
            if (!g_pending->candidate.builtInFallback) {
                Dispatch();
                return;
            }
            RequestFallback("no eligible rule after assessment");
        }
        const auto phase = g_pending->phase;
        if (phase == Phase::kRecover || !Live(phase) || down->leaseExpiresAtDay <= GameTime::NowDay()) {
            if (phase != Phase::kRecover) {
                RequestFallback("preparation deadline expired");
            }
            g_pending.reset();
            RecoverPlain(*player, *down);
        }
    }

    void Reset()
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        g_pending.reset();
        g_owner.clear();
    }

    bool IsOwner(std::string_view token)
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        return !token.empty() && token == g_owner && RuntimeMutation::IsCurrent(g_ownerEpoch);
    }

    std::string OwnerToken()
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        return RuntimeMutation::IsCurrent(g_ownerEpoch) ? g_owner : "";
    }

    void RestoreOwner(std::string token)
    {
        std::scoped_lock lock{RuntimeMutation::Mutex()};
        g_owner = std::move(token);
        g_ownerEpoch = RuntimeMutation::CurrentEpoch();
    }
}
