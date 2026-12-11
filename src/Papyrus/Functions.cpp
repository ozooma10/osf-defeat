#include "pch.h"

#include "Papyrus/Functions.h"

#include "RE/B/BSScriptUtil.h"
#include "RE/I/IVirtualMachine.h"
#include "REL/FHookStore.h"
#include "REL/THook.h"

#include "Core/Capture.h"
#include "Core/Config.h"
#include "Core/Consequence.h"
#include "Core/Decision.h"
#include "Core/Defeat.h"
#include "Core/DefeatContext.h"
#include "Core/Events.h"
#include "Core/PlayerDefeat.h"
#include "Core/PlayerAftermath.h"
#include "Core/Recovery.h"
#include "Core/Truce.h"
#include "Core/RuntimeMutation.h"
#include "Core/Eligibility.h"
#include "Engine/Engine.h"

#include <array>
#include <cstring>
#include <optional>
#include <variant>
#ifdef OSF_DEFEAT_TESTING
#include "AcceptanceTests.h"
#endif

namespace OSFDefeat::Papyrus
{
    namespace
    {
        template <class Fn>
        bool QueueGameTask(Fn a_fn)
        {
            auto* const tasks = RuntimeMutation::GetTaskQueue();
            if (!tasks) {
                return false;
            }
            const auto epoch = RuntimeMutation::CurrentEpoch();
            tasks->AddTask([epoch, fn = std::move(a_fn)]() mutable {
                if (RuntimeMutation::IsCurrent(epoch)) {
                    fn();
                }
            });
            return true;
        }

        bool QueueActorOperation(RE::Actor* a_actor, auto a_operation)
        {
            if (!a_actor) {
                return false;
            }

            const FormID actorId = a_actor->GetFormID();
            return QueueGameTask([actorId, operation = std::move(a_operation)]() {
                if (auto* const actor = RE::TESForm::LookupByID<RE::Actor>(actorId)) {
                    operation(actor);
                }
            });
        }

        bool DefeatActor(std::monostate, RE::Actor* a_victim, RE::Actor* a_aggressor)
        {
            if (!a_victim) {
                return false;
            }

            const FormID victimId = a_victim->GetFormID();
            const FormID aggressorId = a_aggressor ? a_aggressor->GetFormID() : 0;
            return QueueGameTask([victimId, aggressorId]() {
                auto* const victim = RE::TESForm::LookupByID<RE::Actor>(victimId);
                auto* const aggressor = aggressorId ? RE::TESForm::LookupByID<RE::Actor>(aggressorId) : nullptr;
                if (Eligibility::IsEligible(victim)) {
                    Defeat::DefeatActor(victim, aggressor);
                }
            });
        }

        bool RecoverActor(std::monostate, RE::Actor* a_actor, bool a_resumeAI)
        {
            return QueueActorOperation(a_actor, [a_resumeAI](RE::Actor* a_resolvedActor) {
                Defeat::RecoverActor(a_resolvedActor, a_resumeAI);
            });
        }

        bool KillDefeatedActor(std::monostate, RE::Actor* a_actor, RE::Actor* a_killer)
        {
            if (!a_actor) {
                return false;
            }

            const FormID actorId = a_actor->GetFormID();
            const FormID killerId = a_killer ? a_killer->GetFormID() : 0;
            return QueueGameTask([actorId, killerId]() {
                auto* const actor = RE::TESForm::LookupByID<RE::Actor>(actorId);
                auto* const killer = killerId ? RE::TESForm::LookupByID<RE::Actor>(killerId) : nullptr;
                Defeat::KillDefeatedActor(actor, killer);
            });
        }

        bool SetRecoveryHealthFraction(std::monostate, RE::Actor* a_actor, float a_fraction)
        {
            if (!a_actor || !std::isfinite(a_fraction) || a_fraction <= 0.0f || a_fraction > 1.0f) {
                return false;
            }
            const FormID actorId = a_actor->GetFormID();
            return QueueGameTask([actorId, a_fraction]() {
                if (const auto data = DefeatRegistry::Get(actorId)) {
                    data->recoveryHealthFraction.store(a_fraction, std::memory_order_relaxed);
                }
            });
        }

        float GetRecoveryHealthFraction(std::monostate, RE::Actor* a_actor)
        {
            if (!a_actor) {
                return 0.0f;
            }
            const auto data = DefeatRegistry::Get(a_actor->GetFormID());
            return data ? data->recoveryHealthFraction.load(std::memory_order_relaxed) : 0.0f;
        }

        bool RecoverActorWithTruce(std::monostate, RE::Actor* a_actor, float a_seconds)
        {
            if (!std::isfinite(a_seconds) || a_seconds <= 0 || a_seconds > 3600) {
                return false;
            }
            return QueueActorOperation(a_actor, [a_seconds](RE::Actor* actor) {
                Defeat::RecoverActor(actor, true, a_seconds);
            });
        }

        bool RecoverPlayerForWithdrawal(std::monostate)
        {
            return QueueActorOperation(RE::PlayerCharacter::GetSingleton(), [](RE::Actor* player) {
                Defeat::RecoverActor(player, true, 30.0f, true);
            });
        }

        bool IsFatalWithdrawalTruce(std::monostate)
        {
            return Truce::IsWithdrawal(0x14);
        }

        void ReportTruceAttack(std::monostate, RE::Actor* a_actor)
        {
            if (a_actor) {
                Truce::QueueEndForAttack(a_actor->GetFormID(), RuntimeMutation::CurrentEpoch());
            }
        }

        bool EndRecoveryTruce(std::monostate, RE::Actor* a_actor)
        {
            return QueueActorOperation(a_actor, [](RE::Actor* actor) { Truce::End(*actor, true); });
        }

        bool IsRecoveryTruceActive(std::monostate, RE::Actor* a_actor)
        {
            return a_actor && Truce::IsActive(a_actor->GetFormID());
        }

        RE::TESObjectWEAP* GetLastPlayerEquippedWeapon(std::monostate)
        {
            return DefeatContext::GetLastPlayerEquippedWeapon();
        }

        bool HasQuestAlias(std::monostate, RE::Actor* a_actor)
        {
            // Conservative presence test, not a walk of an unproven alias-array layout.
            // Extra type 0x80 and ref+0xC8: OSF RE gameplay.console_keywords.
            return !a_actor || (a_actor->extraDataList &&
                a_actor->extraDataList->HasType(RE::ExtraDataType::kAliasInstanceArray));
        }

        bool HasProtectionOverride(std::monostate, RE::Actor* a_actor)
        {
            // Reject even an explicitly cleared override. Content must also check the base.
            return !a_actor || (a_actor->extraDataList &&
                a_actor->extraDataList->HasType(RE::ExtraDataType::kEssentialProtected));
        }

        bool IsSingleInventoryItemUnreserved(std::monostate, RE::Actor* a_owner, RE::TESForm* a_item)
        {
            if (!a_owner || !a_item) return false;
            // Same locked inventory/stack layout used by equipped-weapon capture
            // and the runtime OMOD checks. Never materialize an inventory REFR:
            // MakeAliasedRefFromInventory can dereference null in generated cells.
            const auto inventory = a_owner->inventoryList.LockRead();
            if (!*inventory) return false;
            std::uint32_t copies = 0;
            for (const auto& item : (*inventory)->data) {
                if (item.object != a_item) continue;
                for (const auto& stack : item.stacks) {
                    if (!stack.count) continue;
                    if (stack.count != 1 || ++copies != 1) return false;
                    // Reject all alias metadata, including non-quest aliases and
                    // cleared retained entries. This deliberately overprotects.
                    if (stack.extra && stack.extra->HasType(RE::ExtraDataType::kAliasInstanceArray)) return false;
                }
            }
            return copies == 1;
        }

        bool SuspendActorAI(std::monostate, RE::Actor* a_actor)
        {
            return QueueActorOperation(a_actor, &Defeat::SuspendAI);
        }

        bool ResumeActorAI(std::monostate, RE::Actor* a_actor)
        {
            return QueueActorOperation(a_actor, &Defeat::ResumeAI);
        }

        bool ScheduleAutomaticRecovery(std::monostate, RE::Actor* a_actor, float a_delaySeconds)
        {
            return QueueActorOperation(a_actor, [a_delaySeconds](RE::Actor* a_resolvedActor) {
                Recovery::ScheduleAutomatic(a_resolvedActor, a_delaySeconds);
            });
        }

        bool HoldRecovery(std::monostate, RE::Actor* a_actor)
        {
            return QueueActorOperation(a_actor, &Recovery::Hold);
        }

        float GetAutomaticRecoverySecondsRemaining(std::monostate, RE::Actor* a_actor)
        {
            return Recovery::SecondsRemaining(a_actor);
        }

        // Defeat lease: a named, watchdog-protected recovery hold.
        bool AcquireDefeatLease(std::monostate, RE::Actor* a_actor, RE::BSFixedString a_holderId, float a_timeoutSeconds)
        {
            if (a_holderId.empty()) {
                return false;
            }

            return QueueActorOperation(a_actor, [holderId = std::string{ a_holderId.c_str() }, a_timeoutSeconds](RE::Actor* a_resolvedActor) {
                Recovery::AcquireLease(a_resolvedActor, holderId, a_timeoutSeconds);
            });
        }

        bool ReleaseDefeatLease(std::monostate, RE::Actor* a_actor, RE::BSFixedString a_holderId)
        {
            return QueueActorOperation(a_actor, [holderId = std::string{ a_holderId.c_str() }](RE::Actor* a_resolvedActor) {
                Recovery::ReleaseLease(a_resolvedActor, holderId);
            });
        }

        std::string GetDefeatLeaseHolder(std::monostate, RE::Actor* a_actor)
        {
            return Recovery::GetLeaseHolder(a_actor);
        }

        // Emergency escape / safe uninstall. Console: cgf "OSFDefeat.ForceRecoverAll"
        bool ForceRecoverAll(std::monostate)
        {
            return QueueGameTask([]() {
                Defeat::ForceRecoverAll();
            });
        }

        // How the actor went down: 0 none/unknown, 1 Health, 2 scripted (DefeatActor verb).
        std::int32_t GetDefeatCause(std::monostate, RE::Actor* a_actor)
        {
            return static_cast<std::int32_t>(Defeat::GetDefeatCause(a_actor));
        }

        std::int32_t GetLastPlayerDefeatCause(std::monostate)
        {
            return static_cast<std::int32_t>(DefeatContext::GetLastPlayerDefeatCause());
        }

        // Struggle primitive: per-actor no-defeat grace window (vanilla lethality while active).
        // Thread-safe map writes, so these run inline rather than queued.
        bool ResistDefeat(std::monostate, RE::Actor* a_actor, float a_seconds)
        {
            return PlayerDefeat::SetResistWindow(a_actor, a_seconds);
        }

        bool IsResistingDefeat(std::monostate, RE::Actor* a_actor)
        {
            return PlayerDefeat::IsResistWindowActive(a_actor);
        }

        // Captive-faction non-hostility on demand (surrender-to-base), independent of the automatic
        // player-defeat setting. Removal also happens automatically on recovery.
        bool ApplyCaptiveFaction(std::monostate, RE::Actor* a_actor)
        {
            return QueueActorOperation(a_actor, [](RE::Actor* a_resolvedActor) {
                Engine::ApplyCaptiveFaction(*a_resolvedActor);
            });
        }

        bool RemoveCaptiveFaction(std::monostate, RE::Actor* a_actor)
        {
            return QueueActorOperation(a_actor, [](RE::Actor* a_resolvedActor) {
                Engine::RemoveCaptiveFaction(*a_resolvedActor);
            });
        }

        bool IsCaptiveFactionApplied(std::monostate, RE::Actor* a_actor)
        {
            return a_actor && Engine::HasCaptiveFactionApplied(*a_actor);
        }

        // Capture hooks (M4): register a defeated NPC as a captor's prisoner. CaptureActor defeats,
        // holds, suspends AI, applies non-hostility, and records the captor.
        bool CaptureActor(std::monostate, RE::Actor* a_captive, RE::Actor* a_captor)
        {
            if (!a_captive) {
                return false;
            }
            const FormID captiveId = a_captive->GetFormID();
            const FormID captorId = a_captor ? a_captor->GetFormID() : 0;
            return QueueGameTask([captiveId, captorId]() {
                auto* const captive = RE::TESForm::LookupByID<RE::Actor>(captiveId);
                auto* const captor = captorId ? RE::TESForm::LookupByID<RE::Actor>(captorId) : nullptr;
                if (captive) {
                    Capture::CaptureActor(captive, captor);
                }
            });
        }

        bool ReleaseCaptive(std::monostate, RE::Actor* a_actor, bool a_recover)
        {
            return QueueActorOperation(a_actor, [a_recover](RE::Actor* a_resolvedActor) {
                Capture::ReleaseCaptive(a_resolvedActor, a_recover);
            });
        }

        // Move a captive to a marker/ref (brig, ship, cell). Dispatch the MoveTo VM request
        // through the engine queue; it may run inline when already on the drain owner.
        bool TransferCaptive(std::monostate, RE::Actor* a_actor, RE::TESObjectREFR* a_target)
        {
            if (!a_actor || !a_target) {
                return false;
            }
            const FormID actorId = a_actor->GetFormID();
            const FormID targetId = a_target->GetFormID();
            return QueueGameTask([actorId, targetId]() {
                auto* const actor = RE::TESForm::LookupByID<RE::Actor>(actorId);
                // The player ref (0x14) is NOT retrievable via LookupByID in this build — it's a
                // singleton, not in the form table by ID. Resolve it directly; fall back to the
                // form table for any other target (marker, ship, cell ref).
                auto* const player = RE::PlayerCharacter::GetSingleton();
                auto* const target = (player && player->GetFormID() == targetId)
                    ? static_cast<RE::TESObjectREFR*>(player)
                    : RE::TESForm::LookupByID<RE::TESObjectREFR>(targetId);
                if (actor && target) {
                    Capture::TransferCaptive(actor, target);
                } else {
                    REX::WARN("[OSFDefeat] transfer captive: deferred lookup failed (actor {:08X}={}, target {:08X}={})",
                        actorId, actor ? "ok" : "null", targetId, target ? "ok" : "null");
                }
            });
        }

        bool IsCaptive(std::monostate, RE::Actor* a_actor)
        {
            return Capture::IsCaptive(a_actor);
        }

        RE::Actor* GetCaptor(std::monostate, RE::Actor* a_actor)
        {
            const FormID captorId = Capture::GetCaptorID(a_actor);
            return captorId ? RE::TESForm::LookupByID<RE::Actor>(captorId) : nullptr;
        }

        std::vector<RE::Actor*> GetCaptives(std::monostate, RE::Actor* a_captor)
        {
            return Capture::GetCaptives(a_captor);
        }

        bool IsDefeated(std::monostate, RE::Actor* a_actor)
        {
            return Defeat::IsDefeated(a_actor);
        }

        bool IsActorAISuspended(std::monostate, RE::Actor* a_actor) { return Defeat::IsAISuspended(a_actor); }

        // Classification for content NPC-consequence routing (and the future NPC auto-defeat gate):
        // 0 = flesh, 1 = robot, 2 = turret.
        std::int32_t ClassifyActor(std::monostate, RE::Actor* a_actor)
        {
            return static_cast<std::int32_t>(Decision::Classify(a_actor));
        }

        bool IsNonFlesh(std::monostate, RE::Actor* a_actor)
        {
            return Decision::IsNonFlesh(a_actor);
        }

        bool IsHostile(std::monostate, RE::Actor* a_actor, RE::Actor* a_target)
        {
            return Decision::IsHostile(a_actor, a_target);
        }

        std::vector<RE::Actor*> GetDefeated(std::monostate, bool a_loadedOnly)
        {
            return Defeat::GetAllDefeated(a_loadedOnly);
        }

        void DisableProcessing(std::monostate, bool a_disable)
        {
            Eligibility::SetEnabled(!a_disable);
        }

        bool IsProcessingDisabled(std::monostate)
        {
            return !Eligibility::IsEnabled();
        }

        // Event delivery is callback-style (Starfield can't deliver Papyrus events to non-native
        // scripts): a consumer registers its script + a function name and gets a token back.
        std::int32_t RegisterForPlayerDefeated(std::monostate, RE::BSTSmartPointer<RE::BSScript::Object> a_receiver, RE::BSFixedString a_callback)
        {
            return Events::RegisterPlayerDefeated(a_receiver, a_callback.c_str());
        }

        bool UnregisterForPlayerDefeated(std::monostate, std::int32_t a_token)
        {
            return Events::UnregisterPlayerDefeated(a_token);
        }

        std::int32_t RegisterForPlayerRecovered(std::monostate, RE::BSTSmartPointer<RE::BSScript::Object> a_receiver, RE::BSFixedString a_callback)
        {
            return Events::RegisterPlayerRecovered(a_receiver, a_callback.c_str());
        }

        bool UnregisterForPlayerRecovered(std::monostate, std::int32_t a_token)
        {
            return Events::UnregisterPlayerRecovered(a_token);
        }

        std::int32_t RegisterForPlayerConsequenceStarted(std::monostate, RE::BSTSmartPointer<RE::BSScript::Object> a_receiver, RE::BSFixedString a_callback)
        {
            return Events::RegisterPlayerConsequenceStarted(a_receiver, a_callback.c_str());
        }

        bool UnregisterForPlayerConsequenceStarted(std::monostate, std::int32_t a_token)
        {
            return Events::UnregisterPlayerConsequenceStarted(a_token);
        }

        std::int32_t RegisterForPlayerDefeatImminent(std::monostate, RE::BSTSmartPointer<RE::BSScript::Object> a_receiver, RE::BSFixedString a_callback)
        {
            return Events::RegisterPlayerDefeatImminent(a_receiver, a_callback.c_str());
        }

        bool UnregisterForPlayerDefeatImminent(std::monostate, std::int32_t a_token)
        {
            return Events::UnregisterPlayerDefeatImminent(a_token);
        }

        std::int32_t RegisterForActorDefeated(std::monostate, RE::BSTSmartPointer<RE::BSScript::Object> a_receiver, RE::BSFixedString a_callback)
        {
            return Events::RegisterActorDefeated(a_receiver, a_callback.c_str());
        }

        bool UnregisterForActorDefeated(std::monostate, std::int32_t a_token)
        {
            return Events::UnregisterActorDefeated(a_token);
        }

        std::int32_t RegisterForActorRecovered(std::monostate, RE::BSTSmartPointer<RE::BSScript::Object> a_receiver, RE::BSFixedString a_callback)
        {
            return Events::RegisterActorRecovered(a_receiver, a_callback.c_str());
        }

        bool UnregisterForActorRecovered(std::monostate, std::int32_t a_token)
        {
            return Events::UnregisterActorRecovered(a_token);
        }

        std::string GetPlayerAssessmentToken(std::monostate)
        {
            return PlayerAftermath::GetAssessmentToken();
        }

        bool ResolvePlayerAssessment(std::monostate, RE::BSFixedString asToken, bool abAllowEncounters)
        {
            return PlayerAftermath::ResolveAssessment(asToken.c_str(), abAllowEncounters);
        }

        std::string GetPlayerConsequenceOffer(std::monostate, RE::BSFixedString asConsequenceID)
        {
            return PlayerAftermath::GetOffer(asConsequenceID.c_str());
        }

        bool AcceptPlayerConsequence(std::monostate, RE::BSFixedString asConsequenceID, RE::BSFixedString asOfferToken)
        {
            return PlayerAftermath::Accept(asConsequenceID.c_str(), asOfferToken.c_str());
        }

        bool DeclinePlayerConsequence(std::monostate, RE::BSFixedString asConsequenceID, RE::BSFixedString asOfferToken)
        {
            return PlayerAftermath::Decline(asConsequenceID.c_str(), asOfferToken.c_str());
        }

        bool IsPlayerConsequenceOwner(std::monostate, RE::BSFixedString asToken)
        {
            return PlayerAftermath::IsOwner(asToken.c_str());
        }

        bool CanActInAftermath(std::monostate, RE::Actor* a_actor)
        {
            return a_actor && Engine::CanActInAftermath(*a_actor);
        }

        bool WasLastPlayerAggressorHostile(std::monostate)
        {
            return DefeatContext::WasLastPlayerAggressorHostile();
        }

        RE::Actor* GetLastPlayerAggressor(std::monostate)
        {
            return DefeatContext::GetLastPlayerAggressor();
        }

        std::string GetLastPlayerConsequenceDisplayName(std::monostate)
        {
            return DefeatContext::GetLastPlayerConsequenceDisplayName();
        }

        std::string GetLastPlayerConsequenceId(std::monostate)
        {
            return DefeatContext::GetLastPlayerConsequenceId();
        }

        std::string GetLastPlayerConsequenceQuest(std::monostate)
        {
            return DefeatContext::GetLastPlayerConsequenceQuest();
        }

        float GetLastPlayerAutoRecoveryDelaySeconds(std::monostate)
        {
            return DefeatContext::GetLastPlayerAutoRecoveryDelaySeconds();
        }

        bool IsLastPlayerRecoveryHeld(std::monostate)
        {
            return DefeatContext::IsLastPlayerRecoveryHeld();
        }

        std::vector<RE::Actor*> GetLastPlayerRecentHostileAttackers(std::monostate)
        {
            return DefeatContext::GetLastPlayerRecentHostileAttackers();
        }

        void ReloadJSON(std::monostate)
        {
            Config::Reload();
            Consequence::Reload();
        }
        using VM = RE::BSScript::IVirtualMachine;

        constexpr std::ptrdiff_t kBindCallOffset = 0x802;
        constexpr std::array<std::uint8_t, 3> kBindBefore{ 0x49, 0x8B, 0xCD };  // mov rcx, r13
        constexpr std::array<std::uint8_t, 3> kBindAfter{ 0x48, 0x83, 0x3D };   // cmp qword ptr [rip+...], 0

        using BindHook = REL::THook<void(VM**)>;

        std::optional<BindHook>& BindHookSlot()
        {
            (void)REL::FHookStore::GetSingleton();
            static std::optional<BindHook> hook;
            return hook;
        }

        void Bind(VM& vm)
        {
            constexpr std::string_view kClass = "OSFDefeat";
            vm.BindNativeMethod(kClass, "DefeatActor", &DefeatActor, std::nullopt, false);
            vm.BindNativeMethod(kClass, "RecoverActor", &RecoverActor, std::nullopt, false);
            vm.BindNativeMethod(kClass, "RecoverActorWithTruce", &RecoverActorWithTruce, std::nullopt, false);
            vm.BindNativeMethod(kClass, "KillDefeatedActor", &KillDefeatedActor, std::nullopt, false);
            vm.BindNativeMethod(kClass, "SetRecoveryHealthFraction", &SetRecoveryHealthFraction, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetRecoveryHealthFraction", &GetRecoveryHealthFraction, std::nullopt, false);
            vm.BindNativeMethod(kClass, "RecoverPlayerForWithdrawal", &RecoverPlayerForWithdrawal, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsFatalWithdrawalTruce", &IsFatalWithdrawalTruce, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ReportTruceAttack", &ReportTruceAttack, std::nullopt, false);
            vm.BindNativeMethod(kClass, "EndRecoveryTruce", &EndRecoveryTruce, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsRecoveryTruceActive", &IsRecoveryTruceActive, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetLastPlayerEquippedWeapon", &GetLastPlayerEquippedWeapon, std::nullopt, false);
            vm.BindNativeMethod(kClass, "HasQuestAlias", &HasQuestAlias, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsSingleInventoryItemUnreserved", &IsSingleInventoryItemUnreserved, std::nullopt, false);
            vm.BindNativeMethod(kClass, "HasProtectionOverride", &HasProtectionOverride, std::nullopt, false);
            vm.BindNativeMethod(kClass, "SuspendActorAI", &SuspendActorAI, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ResumeActorAI", &ResumeActorAI, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsDefeated", &IsDefeated, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsActorAISuspended", &IsActorAISuspended, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ClassifyActor", &ClassifyActor, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsNonFlesh", &IsNonFlesh, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsHostile", &IsHostile, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetDefeated", &GetDefeated, std::nullopt, false);
            vm.BindNativeMethod(kClass, "DisableProcessing", &DisableProcessing, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsProcessingDisabled", &IsProcessingDisabled, std::nullopt, false);
            vm.BindNativeMethod(kClass, "RegisterForPlayerDefeated", &RegisterForPlayerDefeated, std::nullopt, false);
            vm.BindNativeMethod(kClass, "UnregisterForPlayerDefeated", &UnregisterForPlayerDefeated, std::nullopt, false);
            vm.BindNativeMethod(kClass, "RegisterForPlayerRecovered", &RegisterForPlayerRecovered, std::nullopt, false);
            vm.BindNativeMethod(kClass, "UnregisterForPlayerRecovered", &UnregisterForPlayerRecovered, std::nullopt, false);
            vm.BindNativeMethod(kClass, "RegisterForPlayerConsequenceStarted", &RegisterForPlayerConsequenceStarted, std::nullopt, false);
            vm.BindNativeMethod(kClass, "UnregisterForPlayerConsequenceStarted", &UnregisterForPlayerConsequenceStarted, std::nullopt, false);
            vm.BindNativeMethod(kClass, "RegisterForActorDefeated", &RegisterForActorDefeated, std::nullopt, false);
            vm.BindNativeMethod(kClass, "UnregisterForActorDefeated", &UnregisterForActorDefeated, std::nullopt, false);
            vm.BindNativeMethod(kClass, "RegisterForActorRecovered", &RegisterForActorRecovered, std::nullopt, false);
            vm.BindNativeMethod(kClass, "UnregisterForActorRecovered", &UnregisterForActorRecovered, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetPlayerAssessmentToken", &GetPlayerAssessmentToken, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ResolvePlayerAssessment", &ResolvePlayerAssessment, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetPlayerConsequenceOffer", &GetPlayerConsequenceOffer, std::nullopt, false);
            vm.BindNativeMethod(kClass, "AcceptPlayerConsequence", &AcceptPlayerConsequence, std::nullopt, false);
            vm.BindNativeMethod(kClass, "DeclinePlayerConsequence", &DeclinePlayerConsequence, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsPlayerConsequenceOwner", &IsPlayerConsequenceOwner, std::nullopt, false);
            vm.BindNativeMethod(kClass, "CanActInAftermath", &CanActInAftermath, std::nullopt, false);
            vm.BindNativeMethod(kClass, "WasLastPlayerAggressorHostile", &WasLastPlayerAggressorHostile, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetLastPlayerAggressor", &GetLastPlayerAggressor, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetLastPlayerConsequenceId", &GetLastPlayerConsequenceId, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetLastPlayerConsequenceDisplayName", &GetLastPlayerConsequenceDisplayName, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetLastPlayerConsequenceQuest", &GetLastPlayerConsequenceQuest, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetLastPlayerAutoRecoveryDelaySeconds", &GetLastPlayerAutoRecoveryDelaySeconds, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsLastPlayerRecoveryHeld", &IsLastPlayerRecoveryHeld, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetLastPlayerRecentHostileAttackers", &GetLastPlayerRecentHostileAttackers, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ScheduleAutomaticRecovery", &ScheduleAutomaticRecovery, std::nullopt, false);
            vm.BindNativeMethod(kClass, "HoldRecovery", &HoldRecovery, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetAutomaticRecoverySecondsRemaining", &GetAutomaticRecoverySecondsRemaining, std::nullopt, false);
            vm.BindNativeMethod(kClass, "AcquireDefeatLease", &AcquireDefeatLease, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ReleaseDefeatLease", &ReleaseDefeatLease, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetDefeatLeaseHolder", &GetDefeatLeaseHolder, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ForceRecoverAll", &ForceRecoverAll, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetDefeatCause", &GetDefeatCause, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetLastPlayerDefeatCause", &GetLastPlayerDefeatCause, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ResistDefeat", &ResistDefeat, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsResistingDefeat", &IsResistingDefeat, std::nullopt, false);
            vm.BindNativeMethod(kClass, "RegisterForPlayerDefeatImminent", &RegisterForPlayerDefeatImminent, std::nullopt, false);
            vm.BindNativeMethod(kClass, "UnregisterForPlayerDefeatImminent", &UnregisterForPlayerDefeatImminent, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ApplyCaptiveFaction", &ApplyCaptiveFaction, std::nullopt, false);
            vm.BindNativeMethod(kClass, "RemoveCaptiveFaction", &RemoveCaptiveFaction, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsCaptiveFactionApplied", &IsCaptiveFactionApplied, std::nullopt, false);
            vm.BindNativeMethod(kClass, "CaptureActor", &CaptureActor, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ReleaseCaptive", &ReleaseCaptive, std::nullopt, false);
            vm.BindNativeMethod(kClass, "TransferCaptive", &TransferCaptive, std::nullopt, false);
            vm.BindNativeMethod(kClass, "IsCaptive", &IsCaptive, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetCaptor", &GetCaptor, std::nullopt, false);
            vm.BindNativeMethod(kClass, "GetCaptives", &GetCaptives, std::nullopt, false);
            vm.BindNativeMethod(kClass, "ReloadJSON", &ReloadJSON, std::nullopt, false);

#ifdef OSF_DEFEAT_TESTING
            RuntimeTests::Acceptance::Bind(vm);
#endif
            REX::INFO("[OSFDefeat] Papyrus API bound");
        }

        void BindEverythingToScript(VM** a_vm)
        {
            (*BindHookSlot())(a_vm);
            if (a_vm && *a_vm) {
                Bind(**a_vm);
            }
        }
    }

    bool Install()
    {
        auto& hook = BindHookSlot();
        if (hook) {
            return hook->GetEnabled();
        }
        const auto* const site = reinterpret_cast<const std::uint8_t*>(RE::ID::GameVM::Ctor.address() + kBindCallOffset);
        if (std::memcmp(site - kBindBefore.size(), kBindBefore.data(), kBindBefore.size()) != 0 ||
            *site != 0xE8 ||
            std::memcmp(site + 5, kBindAfter.data(), kBindAfter.size()) != 0) {
            REX::ERROR("[OSFDefeat] GameVM::Ctor+0x{:X} bind site mismatch; Papyrus API not bound", kBindCallOffset);
            return false;
        }
        hook.emplace("OSFDefeat::Papyrus::Bind", RE::ID::GameVM::Ctor, kBindCallOffset, &BindEverythingToScript);
        if (!hook->Init() || !hook->Enable()) {
            hook.reset();
            REX::ERROR("[OSFDefeat] failed to install Papyrus bind hook");
            return false;
        }
        REX::INFO("[OSFDefeat] Papyrus natives will bind from GameVM::Ctor");
        return true;
    }
}
