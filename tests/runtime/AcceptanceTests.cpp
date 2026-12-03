#include "pch.h"
#include "AcceptanceTests.h"
#include "Core/Capture.h"
#include "Core/Config.h"
#include "Core/Consequence.h"
#include "Core/Defeat.h"
#include "Core/DefeatContext.h"
#include "Core/Eligibility.h"
#include "Core/Recovery.h"
#include "Core/Truce.h"
#include "Core/GameTime.h"
#include "Core/RuntimeMutation.h"
#include "Engine/Engine.h"
#include "External/OSFSceneAPI.h"
#include "RE/B/BSScriptUtil.h"
#include "RE/E/Events.h"
#include "RE/V/VirtualMachine.h"
#include "RE/P/PlayerCamera.h"
#include "RE/N/NiNode.h"
#include "RE/B/BSInputEnableManager.h"
#include "RE/S/SpellItem.h"
#include "WeaponEvidence.h"
#include <mutex>
#include <variant>

namespace OSFDefeat::RuntimeTests::Acceptance {
namespace {
    using Json=nlohmann::json;
    using VM=RE::BSScript::IVirtualMachine;
    constexpr auto Script="OSFDefeatAcceptance";
    std::mutex observationsLock;
    Json records=Json::array();
    std::uint64_t sequence{};
    std::atomic<std::uint64_t> saves{}, loads{}, reattachments{};
    std::atomic<FormID> npcID{};
    int phase{};
    std::int64_t phaseAt{};
    std::uint64_t actionId{}, beforeSave{}, beforeLoad{}, beforeEpoch{}, beforeReattach{}, beforeRecords{};
    std::uint64_t acknowledgedId{};
    RE::NiPoint3 beforePosition{};
    std::array<float,9> beforeCamera{};
    float baselineDistance{}, transferDistance{}, truceDeadline{};
    ActorStateSnapshot npcPrior{};
    std::string action;
    struct PackCase { const char* name; const char* file; const char* id; };
    constexpr PackCase packCases[]={
        {"robbed","basic-robbed.json","osfdefeat.basic.robbed_and_left"},
        {"picked-clean","basic-pickedclean.json","osfdefeat.basic.picked_clean"},
        {"message","basic-message.json","osfdefeat.basic.left_as_a_message"},
        {"scrapped","basic-scrapped.json","osfdefeat.basic.left_for_scrap"},
        {"mauled","basic-mauled.json","osfdefeat.basic.mauled"},
        {"arrest-fallback","basic-arrested.json","osfdefeat.basic.taken_into_custody"}
    };
    std::size_t packIndex{};
    bool packDefeatObserved{};
    WeaponMods weaponBaseline;
    std::atomic<int> heldBlackout{};
    bool refusalOnly=false;
    bool blackoutOnly=false;
    bool weaponsOnly=false;
    bool scriptedOnly=false;
    bool lifecycleOnly=false;
    bool lootOnly=false;
    std::size_t lootIndex{};
    constexpr const char* lootCases[]{
        "credits-0","credits-1","credits-24","credits-25","credits-26",
        "credits-249","credits-259","credits-24999","credits-25000","credits-25010",
        "unarmed","missing-weapon","duplicate-weapon","equal-weapon","better-weapon",
        "ammo-empty","ammo-present","armor","quest-weapon","reserved-weapon"
    };
    std::size_t lifecycleIndex{};
    constexpr const char* lifecycleCases[]{"cancel","cancel-idempotent","alias-loss","stop","stopped-promotion","restart-old-death","restart-attack","reward-idle","reward-cancel"};
    struct ScriptedCase { const char* name; bool endsTruce; };
    constexpr ScriptedCase scriptedCases[]{
        {"native-attributed",true},{"native-restore",false},{"native-nonhealth",false},
        {"papyrus-anonymous",false},{"papyrus-cooperative",true},{"incoming-spell",false},
        {"spell-cast",true},{"spell-remote",true},{"spell-remote-npc",false},
        {"spell-remote-object",true},{"spell-remote-object-npc",false},
        {"spell-remote-anonymous",false},{"spell-remote-heal",false},{"spell-remote-invalid",false},
        {"combat-spell",true},{"spell-heal",false},{"combat-spell-heal",false},
        {"weapon-fire-player",true},{"weapon-fire-npc",false}
    };
    constexpr const char* weaponKinds[]{
        "pistol-eon","rifle-grendel","shotgun-coachman","shotgun-breach",
        "laser-equinox","particle-inflictor","magpulse","magstorm",
        "heavy-microgun","heavy-bridger","em-novablast","beam-cutter",
        "melee-knife","melee-axe","melee-wakizashi","unarmed","bash-eon",
        "grenade-frag","grenade-impact","grenade-shrapnel","grenade-particle","grenade-incendiary",
        "mine-frag","mine-inferno","mine-cryo","mine-tesla"
    };
    std::string refusalDomain="landed";
    int blackoutCheckpoint=1;
    const char* CheckpointName() { return blackoutCheckpoint==2 ? "theft" : "time"; }
    std::string ColdCasePrefix() { return blackoutCheckpoint==1 ? "shadows-blackout" : std::string("shadows-blackout-")+CheckpointName(); }
    bool HoldBlackout(VM&,std::uint32_t,std::monostate,int checkpoint) { return heldBlackout==checkpoint; }
    std::size_t attackIndex{};
    constexpr const char* attackKinds[]{"unarmed","ranged","grenade"};
    using GraphSink=std::uint32_t (*)(void*,const void*,void*);
    GraphSink originalGraphSink{};
    std::atomic<std::uintptr_t> graphReceiver{};
    std::atomic<std::uint64_t> graphEpoch{};
    std::atomic<std::int64_t> graphUntil{};
    std::atomic<unsigned> graphCount{};
    std::int64_t Now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
    Json InputLayers() {
        // Read-only .244 layout from OSF RE ui.input_enable_layer. Attribute a
        // blocked control to its owner instead of forcibly enabling all inputs.
        Json result=Json::array();
        auto* manager=RE::BSInputEnableManager::GetSingleton();
        if(!manager) return result;
        RE::BSAutoLock lock(manager->m_layerLock);
        if(manager->m_layerCount>128 || manager->m_layerPoolCount!=manager->m_layerCount ||
            manager->m_layerNameCount!=manager->m_layerCount || !manager->m_layers ||
            !manager->m_layerEventFlags || !manager->m_layerNames) return result;
        for(std::uint32_t i=0;i<manager->m_layerCount;++i) {
            const auto* layer=manager->m_layers[i];
            if(!layer) continue;
            const auto refs=*reinterpret_cast<const std::uint32_t*>(reinterpret_cast<const char*>(layer)+4);
            if(refs>1) result.push_back({{"id",i},{"refs",refs},{"name",manager->m_layerNames[i].c_str()},
                {"userMask",std::uint32_t(manager->m_layerEventFlags[i])},{"otherMask",std::uint32_t(manager->m_layerEventFlags[i]>>32)}});
        }
        return result;
    }
    std::uint32_t ObserveGraph(void* receiver,const void* event,void* source) {
        // Read-only .244 seam proven in OSF RE engine.animation_graphs and
        // Multiplayer AnimationSourceProbe. Borrow only event+8's fixed string.
        if(event && reinterpret_cast<std::uintptr_t>(receiver)==graphReceiver.load() &&
            RuntimeMutation::CurrentEpoch()==graphEpoch.load() && Now()<graphUntil.load() && graphCount.fetch_add(1)<128) {
            const auto& name=*reinterpret_cast<const RE::BSFixedString*>(static_cast<const char*>(event)+8);
            if(const auto* value=name.c_str()) {
                std::scoped_lock lock(observationsLock);
                records.push_back({{"sequence",++sequence},{"name","observed-player-graph"},{"event",std::string(value,strnlen(value,96))},{"ok",true}});
            }
        }
        return originalGraphSink(receiver,event,source);
    }
    void ObserveNextAttack(RE::Actor& player) {
        const auto image=reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
        const auto receiver=reinterpret_cast<std::uintptr_t>(&player)+0x50;
        constexpr unsigned char gate[]{0x48,0x89,0x5c,0x24,0x10,0x55,0x56,0x57,0x41,0x54};
        const auto table=image+0x4cbc3d0;
        if(*reinterpret_cast<const std::uintptr_t*>(receiver)!=table ||
            std::memcmp(reinterpret_cast<const void*>(image+0x18f1490),gate,sizeof(gate))!=0) throw std::runtime_error("Player graph observer gate differs");
        if(!originalGraphSink) {
            if(reinterpret_cast<std::uintptr_t*>(table)[1]!=image+0x18f1490) throw std::runtime_error("Player graph sink already hooked");
            originalGraphSink=reinterpret_cast<GraphSink>(image+0x18f1490);
            REL::Relocation<std::uintptr_t>{table}.write_vfunc(1,&ObserveGraph);
        }
        graphCount=0; graphEpoch=RuntimeMutation::CurrentEpoch(); graphReceiver=receiver; graphUntil=Now()+10000;
    }
    void Record(VM&,std::uint32_t,std::monostate,RE::BSFixedString name,bool ok,RE::Actor* subject,float value) {
        std::scoped_lock lock(observationsLock);
        // Papyrus interns strings case-insensitively and may return the casing
        // of an earlier interned value (for example "Message").
        std::string label=name.c_str();
        for(auto& ch:label) if(ch>='A' && ch<='Z') ch=static_cast<char>(ch-'A'+'a');
        records.push_back({{"sequence",++sequence},{"name",label},{"ok",ok},
            {"subject",subject?subject->GetFormID():0},{"value",value}});
        if(label.starts_with("domain-player-") && subject) {
            records.back()["nativeDeadBit"]=subject->boolBits.all(RE::Actor::BOOL_BITS::kDead);
            records.back()["nativeIsDead"]=Engine::IsDead(*subject);
            records.back()["lifeState"]=(static_cast<const RE::ActorState&>(*subject).actorState1>>17)&0xF;
        }
        if((label=="fixture" || label=="scripted-fixture" || label=="shadows-ready" || label=="shadows-repeat-ready" || label=="domain-ready") && ok && subject) npcID=subject->GetFormID();
    }
    class ScriptedFireObserver final: public RE::BSTEventSink<RE::WeaponFiredEvent> {
        RE::BSEventNotifyControl ProcessEvent(const RE::WeaponFiredEvent& event,RE::BSTEventSource<RE::WeaponFiredEvent>*) override {
            const auto* actor=event.actor.get();
            if(actor && (actor->IsPlayerRef() || actor->GetFormID()==npcID.load())) {
                std::scoped_lock lock(observationsLock);
                records.push_back({{"sequence",++sequence},{"name","scripted-native-fire"},{"ok",true},{"subject",actor->GetFormID()}});
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    } scriptedFireObserver;
    void ObserveScriptedFire() {
        // .244 producer ID61817 -> AA3440 dispatcher; event actor at +0x10.
        // OSF RE gameplay.defeat_damage_hook contains the original layout proof.
        const auto image=reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
        const REL::Relocation<RE::BSTEventSource<RE::WeaponFiredEvent>*> source{REL::ID{822934}};
        constexpr unsigned char gate[]{0x48,0x8D,0x0D,0xE9,0x6D,0xE6,0x04};
        if(reinterpret_cast<std::uintptr_t>(source.get())!=image+0x590A240 ||
            *reinterpret_cast<const std::uintptr_t*>(source.get())!=image+0x4B88FF0 ||
            std::memcmp(reinterpret_cast<const void*>(image+0xAA3450),gate,sizeof(gate))!=0)
            throw std::runtime_error("Scripted WeaponFired observer gate differs");
        source.get()->RegisterSink(&scriptedFireObserver);
    }
    bool VerifyDeathState(VM&,std::uint32_t,std::monostate,RE::Actor* subject,bool papyrusDead,bool expectedDead,RE::BSFixedString checkpoint) {
        if(!subject) return false;
        // Installed .244 Papyrus Actor.IsDead (ID 116726) tail-calls slot 0x10D
        // with notEssential=true. Both primary actor tables point to ID 100522.
        const auto image=reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
        constexpr unsigned char wrapper[]{0x49,0x8B,0x00,0xB2,0x01,0x49,0x8B,0xC8,0x48,0xFF,0xA0,0x68,0x08,0x00,0x00};
        constexpr unsigned char predicate[]{
            0x44,0x8B,0x81,0xF8,0x00,0x00,0x00,0x41,0x8B,0xC0,0x25,0x00,0x00,0x1E,0x00,0x84,
            0xD2,0x74,0x29,0x3D,0x00,0x00,0x04,0x00,0x74,0x1F,0x41,0x8B,0xC0,0x25,0x00,0x00,
            0x1E,0x00,0x3D,0x00,0x00,0x02,0x00,0x74,0x10,0x41,0x81,0xE0,0x00,0x00,0x1E,0x00,
            0x41,0x81,0xF8,0x00,0x00,0x0A,0x00,0x75,0x38,0xB0,0x01,0xC3,0x3D,0x00,0x00,0x04,
            0x00,0x74,0xF6,0x41,0x8B,0xC0,0x25,0x00,0x00,0x1E,0x00,0x3D,0x00,0x00,0x02,0x00,
            0x74,0xE7,0x41,0x8B,0xC0,0x25,0x00,0x00,0x1E,0x00,0x3D,0x00,0x00,0x0E,0x00,0x74,
            0xD8,0x41,0x81,0xE0,0x00,0x00,0x1E,0x00,0x41,0x81,0xF8,0x00,0x00,0x0A,0x00,0x74,
            0xC8,0x32,0xC0,0xC3};
        const auto address=reinterpret_cast<std::uintptr_t>(subject);
        const auto table=*reinterpret_cast<const std::uintptr_t*>(subject);
        const auto& state=static_cast<const RE::ActorState&>(*subject).actorState1;
        const bool gate=(table==image+0x4CB9248 || table==image+0x4CBC448) &&
            reinterpret_cast<const std::uintptr_t*>(table)[0x10D]==image+0x18E4540 &&
            reinterpret_cast<std::uintptr_t>(&state)-address==0xF8 &&
            reinterpret_cast<std::uintptr_t>(&subject->boolBits)-address==0x208 &&
            std::memcmp(reinterpret_cast<const void*>(image+0x1FC7FB0),wrapper,sizeof(wrapper))==0 &&
            std::memcmp(reinterpret_cast<const void*>(image+0x18E4540),predicate,sizeof(predicate))==0;
        std::string label=checkpoint.c_str();
        for(auto& ch:label) if(ch>='A' && ch<='Z') ch=static_cast<char>(ch-'A'+'a');
        Json observation={{"name","death-state-"+label},{"subject",subject->GetFormID()},
            {"gate",gate},{"papyrusIsDead",papyrusDead},{"expectedDead",expectedDead},{"epoch",RuntimeMutation::CurrentEpoch()}};
        bool ok=false;
        if(gate) {
            const bool native=Engine::IsDead(*subject);
            const bool virtualDead=static_cast<const RE::TESObjectREFR*>(subject)->IsDead(true);
            const auto lifeState=(state>>17)&0xF;
            ok=native==expectedDead && papyrusDead==expectedDead && virtualDead==expectedDead;
            if(label=="npc-down") ok=ok && lifeState==8 && Defeat::IsDefeated(subject);
            if(label=="npc-recovered") ok=ok && !Defeat::IsDefeated(subject);
            observation.update({{"nativeIsDead",native},{"commonlibIsDead",subject->IsDead()},
                {"nativeDeadBit",subject->boolBits.all(RE::Actor::BOOL_BITS::kDead)},
                {"virtualTrue",virtualDead},{"virtualFalse",static_cast<const RE::TESObjectREFR*>(subject)->IsDead(false)},
                {"lifeState",lifeState}});
            if(expectedDead && native && virtualDead) {
                // Only exercise the early refusal path after independently observing death.
                const bool rejected=Eligibility::Explain(subject)==Eligibility::Verdict::kVictimDead &&
                    !Defeat::DefeatActor(subject,nullptr) && !Defeat::IsDefeated(subject);
                observation["deadActorRejected"]=rejected; ok=ok && rejected;
            }
        }
        std::scoped_lock lock(observationsLock);
        observation["sequence"]=++sequence; observation["ok"]=ok; records.push_back(std::move(observation));
        return ok;
    }
    bool VerifyWeapon(VM&,std::uint32_t,std::monostate,RE::Actor* owner,RE::TESForm* weapon,RE::BSFixedString checkpoint) {
        const auto mods = owner && weapon ? ReadWeaponMods(*owner,*weapon) : std::nullopt;
        std::scoped_lock lock(observationsLock);
        bool ok = mods.has_value();
        const std::string label = checkpoint.c_str();
        if (ok && label == "baseline") {
            for (const auto required : {0x14127Du,0xF2013u,0xFEA04u,0xFA8D6u})
                ok = ok && std::ranges::any_of(*mods,[required](const auto& entry){return entry[0]==required;});
            if (ok) weaponBaseline = *mods;
        } else {
            ok = ok && !weaponBaseline.empty() && *mods == weaponBaseline;
        }
        records.push_back({{"sequence",++sequence},{"name","weapon-mods-"+label},{"ok",ok},
            {"owner",owner?owner->GetFormID():0},{"mods",mods ? Json(*mods) : Json(nullptr)}});
        return ok;
    }
    bool VerifyDroppedWeapon(VM&,std::uint32_t,std::monostate,RE::TESObjectREFR* reference,RE::TESForm* weapon) {
        const auto mods=reference && reference->GetBaseObject().get()==weapon && reference->extraDataList ?
            ReadInstanceMods(*reference->extraDataList) : std::nullopt;
        std::scoped_lock lock(observationsLock);
        const bool ok=mods && !weaponBaseline.empty() && *mods==weaponBaseline;
        records.push_back({{"sequence",++sequence},{"name","weapon-mods-natural-drop"},{"ok",ok},
            {"reference",reference?reference->GetFormID():0},{"mods",mods?Json(*mods):Json(nullptr)}});
        return ok;
    }
    bool Saw(std::string_view name,std::uint64_t after=0,FormID subject=0) {
        std::scoped_lock lock(observationsLock);
        for(const auto& record:records) if(record.at("name").get<std::string>()==name && record.at("sequence").get<std::uint64_t>()>after &&
            record.at("ok").get<bool>() && (!subject || record.at("subject")==subject)) return true;
        return false;
    }
    std::uint64_t Sequence() { std::scoped_lock lock(observationsLock); return sequence; }
    std::size_t EventCount() {
        std::scoped_lock lock(observationsLock); std::size_t count=0;
        for(const auto& record:records) if(record.at("name").get<std::string>().starts_with("event-")) ++count;
        return count;
    }
    class EngineEvents final: public RE::BSTEventSink<RE::SaveLoadEvent>,public RE::BSTEventSink<RE::TESLoadGameEvent> {
        RE::BSEventNotifyControl ProcessEvent(const RE::SaveLoadEvent& event,RE::BSTEventSource<RE::SaveLoadEvent>*) override {
            std::scoped_lock lock(observationsLock);
            records.push_back({{"sequence",++sequence},{"name","engine-save-load"},{"ok",true},{"op",static_cast<int>(event.opType)},{"status",static_cast<int>(event.status)}});
            return RE::BSEventNotifyControl::kContinue;
        }
        RE::BSEventNotifyControl ProcessEvent(const RE::TESLoadGameEvent&,RE::BSTEventSource<RE::TESLoadGameEvent>*) override {
            ++loads; return RE::BSEventNotifyControl::kContinue;
        }
    } engineEvents;
    void Papyrus(std::string_view function,std::string argument={},bool requireExisting=false,const char* script=Script) {
        auto* vm=RE::GameVM::GetSingleton()->GetVM(); auto* player=RE::PlayerCharacter::GetSingleton();
        const auto handle=vm->GetObjectHandlePolicy().GetHandleForObject(static_cast<std::uint32_t>(player->GetFormType()),player);
        RE::BSTSmartPointer<RE::BSScript::Object> object;
        if(!vm->FindBoundObject(handle,script,false,object,true)) {
            if(requireExisting) throw std::runtime_error("Saved Papyrus acceptance consumer was not restored");
            if(!vm->CreateObject(script,object) || !object) throw std::runtime_error("Cannot create Papyrus acceptance consumer");
            RE::BSScript::Internal::VirtualMachine::GetSingleton()->BindObject(object,handle,false);
            RE::BSTSmartPointer<RE::BSScript::Object> bound;
            if(!vm->FindBoundObject(handle,script,false,bound,true) || bound.get()!=object.get()) throw std::runtime_error("Cannot bind Papyrus acceptance consumer");
        }
        const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
        if(!vm->DispatchMethodCall(handle,script,RE::BSFixedString(function),[argument](RE::BSScrapArray<RE::BSScript::Variable>& args){
            args.clear(); if(!argument.empty()){args.resize(1);RE::BSScript::PackVariable(args[0],RE::BSFixedString(argument));} return true;
        },callback,0))
            throw std::runtime_error("Papyrus acceptance submission refused");
    }
    void WeaponPapyrus(std::string_view function,std::string argument={}) {
        Papyrus(function,argument,false,"OSFDefeatWeaponAcceptance");
    }
    bool Recorded(std::string_view name,std::uint64_t after) {
        std::scoped_lock lock(observationsLock);
        return std::ranges::any_of(records,[&](const auto& record) {
            return record.at("name").template get<std::string>()==name && record.at("sequence").template get<std::uint64_t>()>after;
        });
    }
    void PrepareWeaponCase(RE::Actor& player) {
        beforeRecords=Sequence();
        if(!Truce::Begin(player,30)) throw std::runtime_error("Cannot start weapon matrix truce");
        truceDeadline=Truce::Snapshot()[0].expiresAtDay;
        WeaponPapyrus("PrepareAttack",weaponKinds[attackIndex]);
        phase=6; phaseAt=Now();
    }
    void Check(Json& out,std::string_view name,bool passed) {
        out["cases"].push_back({{"name",name},{"passed",passed}});
        if(!passed) throw std::runtime_error(std::string(name));
    }
    void Next() { ++phase; phaseAt=Now(); }
    bool Wait(bool ready,std::int64_t seconds=20) {
        if(!ready && Now()-phaseAt>seconds*1000) throw std::runtime_error("Acceptance phase "+std::to_string(phase)+" timed out");
        return !ready;
    }
    float Distance(RE::NiPoint3 a,RE::NiPoint3 b) { return std::sqrt((a-b).SqrLength()); }
    std::array<float,9> CameraRotation() {
        const auto* camera=RE::PlayerCamera::GetSingleton();
        if(!camera || !camera->cameraRoot) throw std::runtime_error("Camera root unavailable");
        std::array<float,9> result{};
        for(std::size_t i=0;i<3;++i) {
            const auto& row=camera->cameraRoot->world.rotate.entry[i];
            result[i*3]=row.x; result[i*3+1]=row.y; result[i*3+2]=row.z;
        }
        return result;
    }
    bool Ghost(RE::Actor* a) { return a->extraDataList && a->extraDataList->HasType(RE::ExtraDataType::kGhost); }
    bool Down(RE::Actor* a) { return a && !Engine::IsDead(*a) && Defeat::IsDefeated(a) && Ghost(a) && a->boolFlags.all(RE::Actor::BOOL_FLAGS::kNoBleedoutRecovery); }
    bool Loaded(RE::Actor* a) { if(!a) return false; const auto loaded=a->loadedData.LockRead(); return *loaded && (*loaded)->data3D; }
    void Request(Json& out,std::string_view kind,std::string_view name) {
        action=std::string(kind); ++actionId;
        beforeSave=saves; beforeLoad=loads; beforeEpoch=RuntimeMutation::CurrentEpoch();
        out["action"]={{"id",actionId},{"kind",kind},{"name",name}};
    }
    bool Acknowledged(Json& out,const std::filesystem::path& directory) {
        if(acknowledgedId==actionId) return true;
        std::ifstream input(directory/"action-result.json"); if(!input) return false;
        const auto result=Json::parse(input);
        if(result.value("id",0ULL)!=actionId) return false;
        for(const auto* key:{"pid","processStartFileTime","launchToken","runId"})
            if(result.at(key)!=out.at(key)) throw std::runtime_error("Action receipt belongs to another runtime");
        const auto expires=result.at("expiresAtUtcMs").get<std::int64_t>();
        if(expires<Now() || expires>Now()+15000) throw std::runtime_error("Action receipt expired or future dated");
        if(!result.at("ok").get<bool>()) throw std::runtime_error("Runner action failed");
        if(action=="save" && saves<=beforeSave) return false;
        if(action=="load" && (loads<=beforeLoad || RuntimeMutation::CurrentEpoch()<=beforeEpoch)) return false;
        acknowledgedId=actionId;
        out.erase("action"); return true;
    }
    void Damage(RE::Actor* actor,float delta,RE::Actor* aggressor=nullptr) {
        using Fn=void(*)(RE::ActorValueOwner*,RE::ACTOR_VALUE_MODIFIER,const RE::ActorValueInfo&,float,RE::TESObjectREFR*);
        REL::Relocation<Fn> fn{REL::ID{101587}}; fn(&Engine::AVOwnerOf(*actor),RE::ACTOR_VALUE_MODIFIER::kDamage,*Engine::HealthAV(),delta,aggressor);
    }
    bool VerifySpellHostility(VM&,std::uint32_t,std::monostate,RE::SpellItem* spell,bool expected) {
        if(!spell) return false;
        const auto offset=reinterpret_cast<const char*>(&spell->hostileCount)-reinterpret_cast<const char*>(spell);
        const bool passed=offset==0x138 && (spell->hostileCount>0)==expected;
        std::scoped_lock lock(observationsLock);
        records.push_back({{"sequence",++sequence},{"name","scripted-native-hostility"},{"ok",passed},
            {"subject",spell->GetFormID()},{"offset",offset},{"count",spell->hostileCount},{"papyrusHostile",expected}});
        return passed;
    }
    bool ApplyScriptedDamage(VM&,std::uint32_t,std::monostate,RE::Actor* target,RE::Actor* source,int kind) {
        if(!target || !source || kind<0 || kind>3) return false;
        auto* gauge=kind==2 ? RE::TESForm::LookupByID<RE::ActorValueInfo>(0x2E3) : Engine::HealthAV();
        if(!gauge) return false;
        using Fn=void(*)(RE::ActorValueOwner*,RE::ACTOR_VALUE_MODIFIER,const RE::ActorValueInfo&,float,RE::TESObjectREFR*);
        REL::Relocation<Fn> fn{REL::ID{101587}};
        auto& owner = Engine::AVOwnerOf(*target);
        float delta = kind == 1 ? 5.0f : -5.0f;
        if (kind == 3) {
            delta = -owner.GetActorValue(*gauge) - 5.0f;
        }
        fn(&owner,RE::ACTOR_VALUE_MODIFIER::kDamage,*gauge,delta,source);
        return true;
    }
}
void Bind(VM& vm) {
    vm.BindNativeMethod("OSFDefeatAcceptanceProbe","VerifySpellHostility",&VerifySpellHostility,std::nullopt,false);
    vm.BindNativeMethod("OSFDefeatAcceptanceProbe","ApplyScriptedDamage",&ApplyScriptedDamage,std::nullopt,false);
    vm.BindNativeMethod("OSFDefeatAcceptanceProbe","HoldBlackout",&HoldBlackout,std::nullopt,false);
    vm.BindNativeMethod("OSFDefeatAcceptanceProbe","Record",&Record,std::nullopt,false);
    vm.BindNativeMethod("OSFDefeatAcceptanceProbe","VerifyDeathState",&VerifyDeathState,std::nullopt,false);
    vm.BindNativeMethod("OSFDefeatAcceptanceProbe","VerifyWeapon",&VerifyWeapon,std::nullopt,false);
    vm.BindNativeMethod("OSFDefeatAcceptanceProbe","VerifyDroppedWeapon",&VerifyDroppedWeapon,std::nullopt,false);
}
void Reattached(std::uint32_t actor) { if(actor==npcID.load()) ++reattachments; }
void Saved() { ++saves; }
void ObservedRemoteCast(std::uint32_t spell,std::uint32_t blame,bool hostile,std::uintptr_t casterTableRva) {
    if(!scriptedOnly) return;
    std::scoped_lock lock(observationsLock);
    records.push_back({{"sequence",++sequence},{"name","scripted-native-remote"},{"ok",true},
        {"subject",blame},{"spell",spell},{"hostile",hostile},{"casterTableRva",casterTableRva}});
}
void ObservedHealthWrite(std::uint32_t victim,std::uint32_t source,float delta) {
    if(!scriptedOnly || (victim!=0x14 && victim!=npcID.load())) return;
    std::scoped_lock lock(observationsLock);
    if(records.size()<2048) records.push_back({{"sequence",++sequence},{"name","scripted-health-write"},
        {"ok",true},{"victim",victim},{"source",source},{"delta",delta}});
}
bool ExpectsPlayerDeath() { return refusalOnly && (phase==3 || phase==4); }
void Configure(const Json& config) {
    refusalOnly=config.value("refusalOnly",false);
    blackoutOnly=config.value("blackoutOnly",false);
    weaponsOnly=config.value("weaponsOnly",false);
    scriptedOnly=config.value("scriptedOnly",false);
    lifecycleOnly=config.value("lifecycleOnly",false);
    lootOnly=config.value("lootOnly",false);
    blackoutCheckpoint=config.value("blackoutCheckpoint",1);
    if(config.value("blackoutColdStart",false) && blackoutCheckpoint>1) {
        heldBlackout=blackoutCheckpoint;
        weaponBaseline=config.at("weaponBaseline").get<WeaponMods>();
        if(weaponBaseline.empty() || weaponBaseline.size()>128) throw std::runtime_error("Cold blackout weapon baseline missing or oversized");
    }
}
bool Tick(Json& out,RE::Actor* player,OSF::API::IOSFSceneAPI* scenes,const std::filesystem::path& directory,bool shadowsOnly,bool blackoutColdStart) {
    out["acceptancePhase"]=phase;
    out["engine"]={{"saveCallbacks",saves.load()},{"loaded",loads.load()},{"epoch",RuntimeMutation::CurrentEpoch()},{"npcReattachments",reattachments.load()}};
    { std::scoped_lock lock(observationsLock); out["papyrus"]=records; }
    if(lootOnly) {
        const auto script=[](std::string_view function,std::string argument={}) { Papyrus(function,argument,false,"OSFDefeatLootAcceptance"); };
        switch(phase) {
        case 0:
            RE::SaveLoadEvent::GetEventSource()->RegisterSink(&engineEvents);
            RE::TESLoadGameEvent::GetEventSource()->RegisterSink(&engineEvents);
            beforeSave=saves; Request(out,"save","osfdefeathealthy"); Next(); break;
        case 1:
            if(Wait(Acknowledged(out,directory) && saves>beforeSave,60)) break;
            Check(out,"loot-healthy-save",DefeatRegistry::Snapshot().empty() && Truce::Snapshot().empty());
            beforeRecords=Sequence(); script("Initialize"); Next(); break;
        case 2:
            if(Wait(Recorded("loot-fixture",beforeRecords))) break;
            Check(out,"loot-fixture",Saw("loot-fixture",beforeRecords)); Next(); break;
        case 3:
            out["lootCase"]=lootCases[lootIndex];
            beforeRecords=Sequence(); script("Prepare",lootCases[lootIndex]); Next(); break;
        case 4: {
            const auto ready=std::string("loot-ready-")+lootCases[lootIndex];
            if(Wait(Recorded(ready,beforeRecords))) break;
            if(!Saw(ready,beforeRecords)) throw std::runtime_error("Loot fixture preparation failed");
            beforeRecords=Sequence(); script("Run",lootCases[lootIndex]); Next(); break;
        }
        case 5: {
            const auto name=std::string("loot-")+lootCases[lootIndex];
            if(Wait(Recorded(name,beforeRecords))) break;
            out["cases"].push_back({{"name",name},{"passed",Saw(name,beforeRecords)}});
            if(++lootIndex<std::size(lootCases)) { phase=3; phaseAt=Now(); }
            else {
                beforeLoad=loads; beforeEpoch=RuntimeMutation::CurrentEpoch();
                Request(out,"load","osfdefeathealthy"); Next();
            }
            break;
        }
        case 6:
            if(Wait(Acknowledged(out,directory) && loads>beforeLoad && RuntimeMutation::CurrentEpoch()>beforeEpoch,60)) break;
            beforeRecords=Sequence(); script("InspectCleanup"); Next(); break;
        case 7:
            if(Wait(Recorded("loot-cleanup",beforeRecords))) break;
            Check(out,"loot-cleanup-load",Saw("loot-cleanup",beforeRecords) && DefeatRegistry::Snapshot().empty() &&
                Truce::Snapshot().empty() && Defeat::SnapshotAISuspensions().empty() && Engine::SnapshotCaptiveFactions().empty());
            if(std::ranges::any_of(out["cases"],[](const auto& c){return !c.at("passed").template get<bool>();}))
                throw std::runtime_error("Loot checks failed; see individual cases");
            return true;
        }
        return false;
    }
    if(lifecycleOnly) {
        const auto script=[](std::string_view function,std::string argument={},bool existing=false) { Papyrus(function,argument,existing,"OSFDefeatLifecycleAcceptance"); };
        switch(phase) {
        case 0:
            RE::SaveLoadEvent::GetEventSource()->RegisterSink(&engineEvents);
            RE::TESLoadGameEvent::GetEventSource()->RegisterSink(&engineEvents);
            beforeSave=saves; Request(out,"save","osfdefeathealthy"); Next(); break;
        case 1:
            if(Wait(Acknowledged(out,directory) && saves>beforeSave,60)) break;
            Check(out,"lifecycle-healthy-save",DefeatRegistry::Snapshot().empty() && Truce::Snapshot().empty());
            beforeRecords=Sequence(); script("Initialize"); Next(); break;
        case 2:
            if(Wait(Recorded("lifecycle-fixture",beforeRecords))) break;
            Check(out,"lifecycle-fixture",Saw("lifecycle-fixture",beforeRecords)); Next(); break;
        case 3:
            out["lifecycleCase"]=lifecycleCases[lifecycleIndex];
            beforeRecords=Sequence(); script("Prepare",lifecycleCases[lifecycleIndex]); phase=14; phaseAt=Now(); break;
        case 14: {
            const auto ready=std::string("lifecycle-ready-")+lifecycleCases[lifecycleIndex];
            if(Wait(Recorded(ready,beforeRecords))) break;
            if(!Saw(ready,beforeRecords)) throw std::runtime_error("Lifecycle fixture preparation failed");
            const std::string_view trial=lifecycleCases[lifecycleIndex];
            if((trial=="cancel" || trial=="restart-attack") && !Truce::Begin(*player,30))
                throw std::runtime_error("Cannot start cancellation truce");
            beforeRecords=Sequence(); script("Run",lifecycleCases[lifecycleIndex]); phase=4; phaseAt=Now(); break;
        }
        case 4: {
            const auto name=std::string("lifecycle-")+lifecycleCases[lifecycleIndex];
            if(Wait(Recorded(name,beforeRecords),45)) break;
            out["cases"].push_back({{"name",name},{"passed",Saw(name,beforeRecords)}});
            if(++lifecycleIndex<std::size(lifecycleCases)) { phase=3; phaseAt=Now(); }
            else { beforeRecords=Sequence(); script("PrepareSave"); Next(); }
            break;
        }
        case 5:
            if(Wait(Recorded("lifecycle-active-before-save",beforeRecords))) break;
            Check(out,"lifecycle-active-before-save",Saw("lifecycle-active-before-save",beforeRecords));
            beforeSave=saves; Request(out,"save","osfdefeatlifecycle"); Next(); break;
        case 6:
            if(Wait(Acknowledged(out,directory) && saves>beforeSave,60)) break;
            beforeLoad=loads; beforeEpoch=RuntimeMutation::CurrentEpoch();
            Request(out,"load","osfdefeatlifecycle"); Next(); break;
        case 7:
            if(Wait(Acknowledged(out,directory) && loads>beforeLoad && RuntimeMutation::CurrentEpoch()>beforeEpoch,60)) break;
            beforeRecords=Sequence(); script("InspectLoadedActive","",true); Next(); break;
        case 8:
            if(Wait(Recorded("lifecycle-loaded-cancel",beforeRecords))) break;
            out["cases"].push_back({{"name","lifecycle-active-load"},{"passed",Saw("lifecycle-active-load",beforeRecords)}});
            out["cases"].push_back({{"name","lifecycle-loaded-cancel"},{"passed",Saw("lifecycle-loaded-cancel",beforeRecords)}});
            beforeSave=saves; Request(out,"save","osfdefeatlifecycleclean"); Next(); break;
        case 9:
            if(Wait(Acknowledged(out,directory) && saves>beforeSave,60)) break;
            beforeLoad=loads; beforeEpoch=RuntimeMutation::CurrentEpoch();
            Request(out,"load","osfdefeatlifecycleclean"); Next(); break;
        case 10:
            if(Wait(Acknowledged(out,directory) && loads>beforeLoad && RuntimeMutation::CurrentEpoch()>beforeEpoch,60)) break;
            beforeRecords=Sequence(); script("InspectLoadedClean","",true); Next(); break;
        case 11:
            if(Wait(Recorded("lifecycle-restart-after-load",beforeRecords))) break;
            out["cases"].push_back({{"name","lifecycle-cancelled-load"},{"passed",Saw("lifecycle-cancelled-load",beforeRecords)}});
            out["cases"].push_back({{"name","lifecycle-restart-after-load"},{"passed",Saw("lifecycle-restart-after-load",beforeRecords)}});
            Request(out,"load","osfdefeathealthy"); Next(); break;
        case 12:
            if(Wait(Acknowledged(out,directory),60)) break;
            beforeRecords=Sequence(); script("InspectCleanup"); Next(); break;
        case 13:
            if(Wait(Recorded("lifecycle-cleanup",beforeRecords))) break;
            Check(out,"lifecycle-cleanup-load",Saw("lifecycle-cleanup",beforeRecords) && DefeatRegistry::Snapshot().empty() &&
                Truce::Snapshot().empty() && Defeat::SnapshotAISuspensions().empty() && Engine::SnapshotCaptiveFactions().empty());
            if(std::ranges::any_of(out["cases"],[](const auto& c){return !c.at("passed").template get<bool>();}))
                throw std::runtime_error("Hunt lifecycle checks failed; see individual cases");
            return true;
        }
        return false;
    }
    if(scriptedOnly) {
        const auto& trial=scriptedCases[attackIndex];
        out["scriptedCase"]=trial.name;
        const auto script=[](std::string_view function,std::string argument={}) { Papyrus(function,argument,false,"OSFDefeatScriptedAcceptance"); };
        switch(phase) {
        case 0:
            ObserveScriptedFire();
            RE::SaveLoadEvent::GetEventSource()->RegisterSink(&engineEvents);
            RE::TESLoadGameEvent::GetEventSource()->RegisterSink(&engineEvents);
            Request(out,"save","osfdefeathealthy"); Next(); break;
        case 1:
            if(Wait(Acknowledged(out,directory),60)) break;
            Check(out,"scripted-healthy-save",DefeatRegistry::Snapshot().empty() && Truce::Snapshot().empty());
            beforeRecords=Sequence(); script("Initialize"); Next(); break;
        case 2:
            if(Wait(Recorded("scripted-fixture",beforeRecords))) break;
            Check(out,"scripted-fixture",Saw("scripted-fixture",beforeRecords)); Next(); break;
        case 3:
            if(!Truce::Begin(*player,30)) throw std::runtime_error("Cannot start scripted attack truce");
            truceDeadline=Truce::Snapshot()[0].expiresAtDay;
            beforeRecords=Sequence(); script("Prepare",trial.name); Next(); break;
        case 4:
            if(Wait(Recorded(std::string("scripted-ready-")+trial.name,beforeRecords))) break;
            if(!Saw(std::string("scripted-ready-")+trial.name,beforeRecords)) throw std::runtime_error("Scripted attack preparation failed");
            beforeRecords=Sequence(); ObserveNextAttack(*player); script("Run",trial.name); Next(); break;
        case 5: {
            const auto observation=std::string("scripted-observed-")+trial.name;
            if(Wait(Recorded(observation,beforeRecords))) break;
            const bool weapon=std::string_view(trial.name).starts_with("weapon-fire-");
            const bool remote=std::string_view(trial.name).starts_with("spell-remote");
            const bool invalid=std::string_view(trial.name)=="spell-remote-invalid";
            const FormID blame=(std::string_view(trial.name)=="spell-remote-npc" || std::string_view(trial.name)=="spell-remote-object-npc") ? npcID.load() :
                std::string_view(trial.name)=="spell-remote-anonymous" ? 0 : player->GetFormID();
            bool remoteObserved=false;
            if(remote) {
                const bool healing=std::string_view(trial.name)=="spell-remote-heal";
                const bool object=std::string_view(trial.name).starts_with("spell-remote-object");
                std::scoped_lock lock(observationsLock);
                remoteObserved=std::ranges::any_of(records,[&](const auto& r) {
                    return r.value("sequence",0ULL)>beforeRecords && r.value("name","")=="scripted-native-remote" &&
                        r.value("subject",0U)==blame && r.value("spell",0U)==(healing?0x1E1171U:0x29AAE9U) &&
                        r.value("hostile",false)!=healing && r.value("casterTableRva",0ULL)==(object?0x4B21B10ULL:0x4CA2C98ULL);
                });
            }
            const FormID shooter=std::string_view(trial.name)=="weapon-fire-npc" ? npcID.load() : player->GetFormID();
            const bool passed=Saw(observation,beforeRecords) && (!weapon || Saw("scripted-native-fire",beforeRecords,shooter)) &&
                (!remote || (invalid ? !Recorded("scripted-native-remote",beforeRecords) : remoteObserved)) &&
                Truce::IsActive(player->GetFormID())!=trial.endsTruce &&
                Engine::HasCaptiveFactionApplied(*player)!=trial.endsTruce && Engine::IsInCaptiveFaction(*player)!=trial.endsTruce &&
                GameTime::NowDay()<truceDeadline;
            // Keep all independent compatibility observations even if one fails.
            out["cases"].push_back({{"name",std::string("scripted-")+trial.name},{"passed",passed}});
            Truce::End(*player);
            if(attackIndex+1<std::size(scriptedCases)) { ++attackIndex; phase=3; phaseAt=Now(); }
            else { Request(out,"load","osfdefeathealthy"); Next(); }
            break;
        }
        case 6:
            if(Wait(Acknowledged(out,directory),60)) break;
            beforeRecords=Sequence(); script("InspectCleanup"); Next(); break;
        case 7:
            if(Wait(Recorded("scripted-cleanup",beforeRecords))) break;
            Check(out,"scripted-cleanup-load",Saw("scripted-cleanup",beforeRecords) && DefeatRegistry::Snapshot().empty() &&
                Truce::Snapshot().empty() && Defeat::SnapshotAISuspensions().empty() && Engine::SnapshotCaptiveFactions().empty());
            if(std::ranges::any_of(out["cases"],[](const auto& c){return !c.at("passed").template get<bool>();}))
                throw std::runtime_error("Scripted attack compatibility failed; see individual cases");
            return true;
        }
        return false;
    }
    if(weaponsOnly) {
        out["weaponCase"]=weaponKinds[attackIndex];
        switch(phase) {
        case 0:
            RE::SaveLoadEvent::GetEventSource()->RegisterSink(&engineEvents);
            RE::TESLoadGameEvent::GetEventSource()->RegisterSink(&engineEvents);
            Request(out,"save","osfdefeathealthy"); Next(); break;
        case 1:
            if(Wait(Acknowledged(out,directory),60)) break;
            Check(out,"weapons-healthy-save",DefeatRegistry::Snapshot().empty() && Truce::Snapshot().empty());
            WeaponPapyrus("Initialize"); Next(); break;
        case 2:
            if(Wait(Recorded("weapons-fixture",0))) break;
            Check(out,"weapons-fixture",Saw("weapons-fixture"));
            if(!Truce::Begin(*player,30)) throw std::runtime_error("Cannot start passive control truce");
            beforeRecords=Sequence(); WeaponPapyrus("PrepareAttack","pistol-eon"); Next(); break;
        case 3:
            if(Wait(Recorded("weapons-ready-pistol-eon",beforeRecords))) break;
            if(!Saw("weapons-ready-pistol-eon",beforeRecords)) throw std::runtime_error("Passive weapon fixture failed");
            Request(out,"weapon-passive","reload-aim"); Next(); break;
        case 4:
            if(Wait(Acknowledged(out,directory))) break;
            WeaponPapyrus("InspectPassive"); Next(); break;
        case 5:
            if(Wait(Recorded("weapons-passive",beforeRecords))) break;
            Check(out,"weapons-passive-controls",Saw("weapons-passive",beforeRecords) && Truce::IsActive(player->GetFormID()));
            Truce::End(*player); attackIndex=0; PrepareWeaponCase(*player); break;
        case 6: {
            const auto name=std::string("weapons-ready-")+weaponKinds[attackIndex];
            if(Wait(Recorded(name,beforeRecords))) break;
            if(!Saw(name,beforeRecords) || !Truce::IsActive(player->GetFormID())) throw std::runtime_error(name);
            ObserveNextAttack(*player);
            Request(out,"weapon-attack",weaponKinds[attackIndex]); Next(); break;
        }
        case 7:
            if(Wait(Acknowledged(out,directory))) break;
            WeaponPapyrus("InspectAttack",weaponKinds[attackIndex]); Next(); break;
        case 8: {
            const auto name=std::string("weapons-observed-")+weaponKinds[attackIndex];
            if(Wait(Recorded(name,beforeRecords))) break;
            Check(out,std::string("weapons-")+weaponKinds[attackIndex],Saw(name,beforeRecords) &&
                !Truce::IsActive(player->GetFormID()) && !Engine::HasCaptiveFactionApplied(*player) &&
                !Engine::IsInCaptiveFaction(*player) && GameTime::NowDay()<truceDeadline);
            if(attackIndex+1<std::size(weaponKinds)) {
                const bool firedLauncher=std::string_view(weaponKinds[attackIndex])=="heavy-bridger";
                const std::string_view nextKind=weaponKinds[++attackIndex];
                if(firedLauncher || nextKind.starts_with("grenade-") || nextKind.starts_with("mine-")) {
                    // Delayed self-damage from an earlier explosive legitimately
                    // ends a fresh truce. Discard those effects via a real load,
                    // rather than guessing their duration or suppressing damage.
                    Request(out,"load","osfdefeathealthy"); phase=11; phaseAt=Now();
                } else PrepareWeaponCase(*player);
            }
            else { Request(out,"load","osfdefeathealthy"); Next(); }
            break;
        }
        case 9:
            if(Wait(Acknowledged(out,directory),60)) break;
            beforeRecords=Sequence(); WeaponPapyrus("InspectCleanup"); Next(); break;
        case 10:
            if(Wait(Recorded("weapons-cleanup",beforeRecords))) break;
            Check(out,"weapons-cleanup-load",Saw("weapons-cleanup",beforeRecords) && DefeatRegistry::Snapshot().empty() &&
                Truce::Snapshot().empty() && Engine::SnapshotCaptiveFactions().empty() && scenes->GetSceneForActor(player)==0);
            return true;
        case 11:
            if(Wait(Acknowledged(out,directory),60)) break;
            if(!DefeatRegistry::Snapshot().empty() || !Truce::Snapshot().empty() || !Engine::SnapshotCaptiveFactions().empty())
                throw std::runtime_error("Weapon isolation load retained framework state");
            out["weaponIsolationLoads"].push_back({{"before",weaponKinds[attackIndex]},
                {"loads",loads.load()},{"epoch",RuntimeMutation::CurrentEpoch()}});
            beforeRecords=Sequence(); WeaponPapyrus("Initialize"); Next(); break;
        case 12:
            if(Wait(Recorded("weapons-fixture",beforeRecords))) break;
            if(!Saw("weapons-fixture",beforeRecords)) throw std::runtime_error("Weapon isolation fixture failed");
            PrepareWeaponCase(*player); break;
        }
        return false;
    }
    auto* npc=RE::TESForm::LookupByID<RE::Actor>(npcID.load());
    if(npc) out["npc"]={{"id",npc->GetFormID()},{"defeated",Defeat::IsDefeated(npc)},{"captive",Capture::IsCaptive(npc)},
        {"faction",Engine::IsInCaptiveFaction(*npc)},{"distance",Distance(npc->GetPosition(),player->GetPosition())}};
    if(refusalOnly) {
        const auto prefix=std::string("shadows-refusal-")+refusalDomain;
        switch(phase) {
        case 0:
            phaseAt=Now();
            RE::SaveLoadEvent::GetEventSource()->RegisterSink(&engineEvents);
            RE::TESLoadGameEvent::GetEventSource()->RegisterSink(&engineEvents);
            Request(out,"save","osfdefeathealthy"); Next(); break;
        case 1:
            if(Wait(Acknowledged(out,directory),60)) break;
            Check(out,"healthy-save",DefeatRegistry::Snapshot().empty() && Capture::Snapshot().empty());
            std::filesystem::copy_file(Config::RootPath()/"AcceptanceShadows"/"minimal-shadows.json",
                Config::RootPath()/"Consequences"/"Player"/"zz-acceptance-shadows.json",std::filesystem::copy_options::overwrite_existing);
            Consequence::Reload();
            beforeRecords=Sequence(); Papyrus("ProbeDeathStates"); phase=6; phaseAt=Now(); break;
        case 2:
            if(Wait(Saw("domain-ready",beforeRecords) && Loaded(npc),90)) break;
            Check(out,prefix+"-fixture",npc && npc!=player && !Engine::IsDead(*player) && Saw("death-state-player-"+refusalDomain+"-alive",beforeRecords));
            beforeRecords=Sequence(); beforeLoad=loads; beforeEpoch=RuntimeMutation::CurrentEpoch();
            Damage(player,-Engine::AVOwnerOf(*player).GetActorValue(*Engine::HealthAV())-100,npc);
            Papyrus("WatchRefusal",refusalDomain); Next(); break;
        case 3:
            if(Wait(Saw("domain-refused-"+refusalDomain,beforeRecords) &&
                (Saw("domain-player-death",beforeRecords) || Saw("domain-player-dead",beforeRecords)),20)) break;
            Check(out,prefix+"-normal-death",Saw("death-state-player-"+refusalDomain+"-dead",beforeRecords) && !Defeat::IsDefeated(player) && !Ghost(player) &&
                !Truce::IsActive(player->GetFormID()) && !Engine::HasCaptiveFactionApplied(*player) &&
                scenes->GetSceneForActor(player)==0 && DefeatContext::GetLastPlayerConsequenceId()=="osfdefeat.shadows.aftermath");
            // Vanilla death must reload the most recent healthy save. Observe
            // the engine event/epoch instead of racing it with console typing.
            Next(); break;
        case 4:
            if(Wait(loads>beforeLoad && RuntimeMutation::CurrentEpoch()>beforeEpoch && !Engine::IsDead(*player) && !Defeat::IsDefeated(player),45)) break;
            beforeRecords=Sequence(); Papyrus("InspectRefusalReload",refusalDomain); Next(); break;
        case 5:
            if(Wait(Saw("controls-up",beforeRecords) && scenes->GetSceneForActor(player)==0)) break;
            if(Now()-phaseAt<3000) break;
            Check(out,prefix+"-reload-cleanup",Saw("death-state-player-"+refusalDomain+"-reloaded",beforeRecords) && DefeatRegistry::Snapshot().empty() && Truce::Snapshot().empty() &&
                Engine::SnapshotCaptiveFactions().empty() && Capture::Snapshot().empty());
            if(refusalDomain=="landed") {
                refusalDomain="space"; beforeRecords=Sequence(); Papyrus("PrepareDomain",refusalDomain); phase=2; phaseAt=Now(); break;
            }
            std::filesystem::remove(Config::RootPath()/"Consequences"/"Player"/"zz-acceptance-shadows.json"); Consequence::Reload();
            return true;
        case 6:
            if(Wait(Recorded("death-probe-complete",beforeRecords),45)) break;
            for(const auto* state:{"alive","down","recovered","dead"})
                Check(out,std::string("native-death-npc-")+state,Saw(std::string("death-state-npc-")+state,beforeRecords));
            if(!Saw("death-probe-complete",beforeRecords)) throw std::runtime_error("Death probe cleanup failed");
            beforeRecords=Sequence(); Papyrus("PrepareDomain",refusalDomain); phase=2; phaseAt=Now(); break;
        }
        return false;
    }
    if(blackoutColdStart) {
        switch(phase) {
        case 0:
            phaseAt=Now();
            RE::SaveLoadEvent::GetEventSource()->RegisterSink(&engineEvents);
            RE::TESLoadGameEvent::GetEventSource()->RegisterSink(&engineEvents);
            // The saved consumer holds the pre-blackout credits/time. A fresh
            // object or process-local baseline cannot certify cold recovery.
            if(blackoutCheckpoint==1) Papyrus("InspectLoadedBlackout",{},true);
            else Papyrus("InspectLoadedCheckpoint",CheckpointName(),true);
            Next(); break;
        case 1:
            if(Wait(Saw(blackoutCheckpoint==1 ? "shadows-blackout-loaded" : ColdCasePrefix()+"-loaded") && !Defeat::IsDefeated(player),30)) break;
            out["blackoutReloadInputLayers"]=InputLayers();
            // Startup's load predates this observer. The runner separately
            // verifies Auto Load's exact seed and the fresh process identity.
            Check(out,ColdCasePrefix()+"-cold-restart",Loaded(player) && scenes->GetSceneForActor(player)==0);
            std::filesystem::remove(Config::RootPath()/"Consequences"/"Player"/"zz-acceptance-shadows.json"); Consequence::Reload();
            Defeat::ForceRecoverAll(); Request(out,"load","osfdefeathealthy"); Next(); break;
        case 2:
            if(Wait(Acknowledged(out,directory) && !Defeat::IsDefeated(player) && scenes->GetSceneForActor(player)==0,60)) break;
            Check(out,ColdCasePrefix()+"-cold-cleanup",Truce::Snapshot().empty() && Engine::SnapshotCaptiveFactions().empty() &&
                DefeatRegistry::Snapshot().empty() && Capture::Snapshot().empty());
            return true;
        }
        return false;
    }
    switch(phase) {
    case 0:
        RE::SaveLoadEvent::GetEventSource()->RegisterSink(&engineEvents);
        RE::TESLoadGameEvent::GetEventSource()->RegisterSink(&engineEvents);
        Papyrus("Initialize"); Next(); break;
    case 1:
        if(Wait(Saw("fixture") && Saw("registered") && Loaded(npc))) break;
        Check(out,"npc-disposable-fixture",npc!=player && !Engine::IsDead(*npc) && !Engine::IsInCaptiveFaction(*npc));
        Check(out,"papyrus-registration",Saw("registered"));
        if(shadowsOnly) { Request(out,"save","osfdefeathealthy"); phase=28; phaseAt=Now(); break; }
        beforePosition=player->GetPosition(); Request(out,"move","baseline"); Next(); break;
    case 2:
        if(Wait(Acknowledged(out,directory))) break;
        baselineDistance=Distance(beforePosition,player->GetPosition());
        out["movementEvidence"]["baseline"]=baselineDistance;
        Check(out,"baseline-movement",baselineDistance>0.25f);
        Request(out,"save","osfdefeathealthy"); Next(); break;
    case 3:
        if(Wait(Acknowledged(out,directory),60)) break;
        Check(out,"healthy-save",DefeatRegistry::Snapshot().empty());
        Check(out,"npc-capture",Capture::CaptureActor(npc,player) && Down(npc) && Capture::GetCaptorID(npc)==player->GetFormID() &&
            Capture::GetCaptives(player).size()==1 && Engine::HasCaptiveFactionApplied(*npc) && Engine::IsInCaptiveFaction(*npc));
        npcPrior=DefeatRegistry::Get(npc->GetFormID())->priorState;
        Defeat::SuspendAI(npc);
        if(!Defeat::DefeatActor(player,npc) || !Recovery::AcquireLease(player,"acceptance-save-load",300)) throw std::runtime_error("Cannot prepare held save");
        Next(); break;
    case 4:
        if(Wait(scenes->GetSceneForActor(player)!=0 && Saw("event-player-down") && Saw("event-actor-down",0,npcID))) break;
        Papyrus("InspectDownControls"); beforePosition=player->GetPosition(); Request(out,"move","down"); Next(); break;
    case 5:
        if(Wait(Acknowledged(out,directory) && Saw("controls-down"))) break;
        out["movementEvidence"]["down"]=Distance(beforePosition,player->GetPosition());
        Check(out,"down-input-lock",Distance(beforePosition,player->GetPosition())<std::max(0.05f,baselineDistance*0.1f) && Saw("controls-down"));
        Request(out,"save","osfdefeatdown"); Next(); break;
    case 6:
        if(Wait(Acknowledged(out,directory),60)) break;
        Check(out,"defeated-and-captive-save",Down(player) && Down(npc) && Capture::IsCaptive(npc) && Defeat::IsAISuspended(npc));
        Check(out,"mutate-before-reload",Defeat::ForceRecoverAll()==2 && Capture::Snapshot().empty());
        Request(out,"load","osfdefeatdown"); Next(); break;
    case 7:
        if(Wait(Acknowledged(out,directory) && Loaded(npc) && Down(player) && Down(npc) && scenes->GetSceneForActor(player)!=0,60)) break;
        Check(out,"player-real-save-load",Recovery::GetLeaseHolder(player)=="acceptance-save-load" && Recovery::SecondsRemaining(player)<0);
        Check(out,"npc-capture-real-save-load",Capture::IsCaptive(npc) && Capture::GetCaptorID(npc)==player->GetFormID() && Capture::GetCaptives(player).size()==1 &&
            Engine::HasCaptiveFactionApplied(*npc) && Engine::IsInCaptiveFaction(*npc) && Defeat::IsAISuspended(npc));
        Check(out,"loaded-player-scene",scenes->GetSceneForActor(player)!=0);
        beforeReattach=reattachments; Papyrus("RebuildNpc"); Next(); break;
    case 8:
        if(Wait(reattachments>beforeReattach && Loaded(npc) && Saw("npc-rebuilt"),30)) break;
        Check(out,"npc-3d-reattach",Down(npc) && Capture::IsCaptive(npc) && Engine::IsInCaptiveFaction(*npc));
        transferDistance=Distance(npc->GetPosition(),player->GetPosition());
        out["movementEvidence"]["npcBeforeTransfer"]=transferDistance;
        Check(out,"npc-transfer-starts-away",transferDistance>2);
        if(!Capture::TransferCaptive(npc,player)) throw std::runtime_error("Transfer submission refused"); Next(); break;
    case 9:
        // Actor collision can separate co-located actors after MoveTo (0.62 in
        // this fixture). Require arrival within one unit and a substantial move.
        if(Wait(Distance(npc->GetPosition(),player->GetPosition())<1.0f &&
            Distance(npc->GetPosition(),player->GetPosition())<transferDistance*0.25f)) break;
        out["movementEvidence"]["npcAfterTransfer"]=Distance(npc->GetPosition(),player->GetPosition());
        Check(out,"npc-transfer-moves",npc->parentCell==player->parentCell && Capture::IsCaptive(npc));
        Check(out,"npc-release-restores-state",Capture::ReleaseCaptive(npc,true) && !Defeat::IsDefeated(npc) && !Capture::IsCaptive(npc) &&
            !Engine::HasCaptiveFactionApplied(*npc) && !Engine::IsInCaptiveFaction(*npc) && Ghost(npc)==npcPrior.ghost &&
            npc->boolBits.all(RE::Actor::BOOL_BITS::kProcessMe)==npcPrior.aiEnabled && !Defeat::IsAISuspended(npc));
        if(!Recovery::ScheduleAutomatic(player,3)) throw std::runtime_error("Loaded recovery timer refused"); Next(); break;
    case 10:
        if(Wait(!Defeat::IsDefeated(player) && scenes->GetSceneForActor(player)==0)) break;
        Check(out,"recovery-after-load",!Ghost(player));
        Papyrus("InspectRecoveredControls"); beforePosition=player->GetPosition(); Request(out,"move","recovered"); Next(); break;
    case 11:
        if(Wait(Acknowledged(out,directory) && Saw("controls-up"))) break;
        out["movementEvidence"]["recovered"]=Distance(beforePosition,player->GetPosition());
        Check(out,"recovered-movement-controls",Distance(beforePosition,player->GetPosition())>baselineDistance*0.25f && Saw("controls-up"));
        beforeCamera=CameraRotation(); Request(out,"look","recovered"); Next(); break;
    case 12:
        if(Wait(Acknowledged(out,directory))) break;
        {
            const auto afterCamera=CameraRotation();
            float delta=0;
            for(std::size_t i=0;i<afterCamera.size();++i) delta+=std::abs(beforeCamera[i]-afterCamera[i]);
            out["movementEvidence"]["cameraBefore"]=beforeCamera;
            out["movementEvidence"]["cameraAfter"]=afterCamera;
            out["movementEvidence"]["lookRotationDelta"]=delta;
            if(delta<=0.001f && Now()-phaseAt<5000) break;
            Check(out,"recovered-looking",delta>0.001f);
        }
        beforeRecords=Sequence(); Papyrus("RegisterCallbacks"); Next(); break;
    case 13:
        if(Wait(Saw("registered",beforeRecords))) break;
        Check(out,"papyrus-registration-after-load",Saw("registered",beforeRecords));
        if(!Defeat::DefeatActor(npc,player)) throw std::runtime_error("NPC callback defeat failed"); Next(); break;
    case 14:
        if(Wait(Saw("event-actor-down",beforeRecords,npcID))) break;
        Defeat::RecoverActor(npc,true);
        { auto& owner=Engine::AVOwnerOf(*player); Damage(player,owner.GetPermanentActorValue(*Engine::HealthAV())*0.05f-owner.GetActorValue(*Engine::HealthAV()),npc); }
        Next(); break;
    case 15:
        if(Wait(Saw("event-imminent",beforeRecords) && Saw("event-actor-up",beforeRecords,npcID))) break;
        Damage(player,-Engine::AVOwnerOf(*player).GetActorValue(*Engine::HealthAV())-100,npc); Next(); break;
    case 16:
        if(Wait(Saw("event-consequence",beforeRecords) && Saw("event-player-down",beforeRecords))) break;
        Defeat::ForceRecoverAll(); Next(); break;
    case 17:
        if(Wait(Saw("event-player-up",beforeRecords))) break;
        Check(out,"papyrus-all-six-callbacks",Saw("event-actor-down",beforeRecords,npcID) && Saw("event-actor-up",beforeRecords,npcID) &&
            Saw("event-player-down",beforeRecords) && Saw("event-player-up",beforeRecords) && Saw("event-imminent",beforeRecords) && Saw("event-consequence",beforeRecords));
        Papyrus("UnregisterCallbacks"); Next(); break;
    case 18:
        if(Wait(Saw("unregistered",beforeRecords))) break;
        Check(out,"papyrus-unregister",Saw("unregistered",beforeRecords));
        beforeRecords=EventCount(); Defeat::DefeatActor(npc,player); Defeat::RecoverActor(npc,true); Defeat::DefeatActor(player,npc); Defeat::ForceRecoverAll(); Next(); break;
    case 19:
        if(Now()-phaseAt<3000) break;
        Check(out,"papyrus-unsubscribe-stops-delivery",EventCount()==beforeRecords);
        if(!Capture::CaptureActor(npc,player) || !Defeat::DefeatActor(player,npc) || !Recovery::AcquireLease(player,"healthy-reload",300)) throw std::runtime_error("Healthy reload setup failed");
        Request(out,"load","osfdefeathealthy"); Next(); break;
    case 20:
        if(Wait(Acknowledged(out,directory) && Loaded(npc) && !Defeat::IsDefeated(player) && scenes->GetSceneForActor(player)==0,60)) break;
        Check(out,"healthy-load-clears-defeat-and-capture",DefeatRegistry::Snapshot().empty() && Capture::Snapshot().empty() &&
            Engine::SnapshotCaptiveFactions().empty() && Defeat::SnapshotAISuspensions().empty() && !Ghost(player) && !Ghost(npc));
        Next(); break;
    case 21:
        if(Now()-phaseAt<5000) break;
        Check(out,"healthy-load-no-stale-reassert",!Defeat::IsDefeated(player) && scenes->GetSceneForActor(player)==0 && !Capture::IsCaptive(npc));
        Request(out,"save","osfdefeatclean"); Next(); break;
    case 22:
        if(Wait(Acknowledged(out,directory),60)) break;
        Check(out,"clean-save-no-defeat-records",DefeatRegistry::Snapshot().empty() && Capture::Snapshot().empty());
        Next(); break;
    case 23:
        // Use one unchanged authored pack definition at a time for deterministic
        // acceptance. Keyword/faction gates still run against the real fixture NPC.
        std::filesystem::copy_file(Config::RootPath()/"AcceptancePack"/packCases[packIndex].file,
            Config::RootPath()/"Consequences"/"Player"/"zz-acceptance-pack.json",std::filesystem::copy_options::overwrite_existing);
        Consequence::Reload();
        Papyrus("PreparePack",packCases[packIndex].name); packDefeatObserved=false; Next(); break;
    case 24:
        if(Wait(Saw(std::string("pack-prepared-")+packCases[packIndex].name))) break;
        Damage(player,-Engine::AVOwnerOf(*player).GetActorValue(*Engine::HealthAV())-100,npc); Next(); break;
    case 25:
        if(Defeat::IsDefeated(player) && DefeatContext::GetLastPlayerConsequenceId()==packCases[packIndex].id) packDefeatObserved=true;
        if(Wait(packDefeatObserved && !Defeat::IsDefeated(player) && scenes->GetSceneForActor(player)==0,45)) break;
        Papyrus("InspectPack"); Next(); break;
    case 26:
        if(Wait(Saw(std::string("pack-effect-")+packCases[packIndex].name))) break;
        Check(out,std::string("pack-")+packCases[packIndex].name,true);
        if(++packIndex<std::size(packCases)) {phase=23;phaseAt=Now();break;}
        std::filesystem::remove(Config::RootPath()/"Consequences"/"Player"/"zz-acceptance-pack.json"); Consequence::Reload();
        if(!Defeat::DefeatActor(player,npc) || !Recovery::AcquireLease(player,"marker-test",60)) throw std::runtime_error("Marker setup failed");
        Papyrus("MarkerRecovery"); Next(); break;
    case 27:
        if(Wait(Saw("marker-recovery") && !Defeat::IsDefeated(player) && scenes->GetSceneForActor(player)==0)) break;
        Check(out,"pack-recovery-marker-moves-player",Saw("marker-recovery"));
        Request(out,"load","osfdefeathealthy"); Next(); break;
    case 28:
        if(Wait(Acknowledged(out,directory) && !Defeat::IsDefeated(player) && scenes->GetSceneForActor(player)==0,60)) break;
        Check(out,shadowsOnly ? "healthy-save" : "pack-cleanup-load",DefeatRegistry::Snapshot().empty() && Capture::Snapshot().empty());
        std::filesystem::copy_file(Config::RootPath()/"AcceptanceShadows"/"minimal-shadows.json",
            Config::RootPath()/"Consequences"/"Player"/"zz-acceptance-shadows.json",std::filesystem::copy_options::overwrite_existing);
        Consequence::Reload();
        if(blackoutOnly) {
            blackoutCheckpoint=2; heldBlackout=2;
            beforeRecords=Sequence(); Papyrus("PrepareCheckpoint"); phase=55; phaseAt=Now(); break;
        }
        Papyrus("ShadowsPrepare"); Next(); break;
    case 29:
        if(Wait(Saw("shadows-ready") && Loaded(npc),30)) break;
        Check(out,"shadows-eligible-fixture",npc && npc!=player);
        packDefeatObserved=false;
        Damage(player,-Engine::AVOwnerOf(*player).GetActorValue(*Engine::HealthAV())-100,npc); Next(); break;
    case 30:
        if(Defeat::IsDefeated(player) && DefeatContext::GetLastPlayerConsequenceId()=="osfdefeat.shadows.aftermath") packDefeatObserved=true;
        if(Wait(packDefeatObserved && !Defeat::IsDefeated(player) && Truce::IsActive(player->GetFormID()) && scenes->GetSceneForActor(player)==0,30)) break;
        Papyrus("ShadowsInspect"); Next(); break;
    case 31:
        if(Wait(Saw("shadows-aftermath") && Saw("shadows-player-resistance") && Saw("shadows-nemesis-resistance") && Saw("shadows-slot-preserved"))) break;
        Check(out,"shadows-aftermath-and-loot",Saw("shadows-aftermath"));
        Check(out,"shadows-stolen-weapon-ammo",Saw("shadows-no-ammo-fixture") && Saw("shadows-ammo-count"));
        Check(out,"shadows-trait-magnitudes",Saw("shadows-player-resistance") && Saw("shadows-nemesis-resistance"));
        Check(out,"shadows-slot-preserved",Saw("shadows-slot-preserved"));
        Check(out,"shadows-modified-weapon-transfer",Saw("weapon-mods-baseline") && Saw("weapon-mods-transferred"));
        Check(out,"shadows-negative-eligibility",Saw("shadows-negative-eligibility"));
        truceDeadline=Truce::Snapshot()[0].expiresAtDay;
        Request(out,"save","osfdefeattruce"); Next(); break;
    case 32:
        if(Wait(Acknowledged(out,directory),60)) break;
        Check(out,"truce-save",Truce::IsActive(player->GetFormID()) && Engine::HasCaptiveFactionApplied(*player));
        Truce::End(*player); Request(out,"load","osfdefeattruce"); Next(); break;
    case 33:
        if(Wait(Acknowledged(out,directory) && Truce::IsActive(player->GetFormID()),60)) break;
        Check(out,"truce-real-save-load",!Defeat::IsDefeated(player) && Engine::IsInCaptiveFaction(*player) &&
            Truce::Snapshot()[0].expiresAtDay==truceDeadline);
        Papyrus("PrepareMissedAttack"); phase=38; phaseAt=Now(); break;
    case 34:
        if(Wait(Acknowledged(out,directory) && !Truce::IsActive(player->GetFormID()),10)) break;
        Check(out,"truce-missed-melee",GameTime::NowDay()<truceDeadline && !Engine::HasCaptiveFactionApplied(*player));
        Check(out,"shadows-modified-weapon-reload",Saw("weapon-mods-reloaded"));
        if(!Truce::Begin(*player,2)) throw std::runtime_error("Cannot start expiry test"); Next(); break;
    case 35:
        if(Wait(!Truce::IsActive(player->GetFormID()),10)) break;
        Check(out,"truce-timer-expiry",!Engine::HasCaptiveFactionApplied(*player) && !Defeat::IsDefeated(player));
        Papyrus("PrepareRepeatDefeat"); phase=39; phaseAt=Now(); break;
    case 36:
        // A recorded negative result is a failed assertion, not a missing callback.
        if(Wait(Recorded("shadows-player-reward",0) && Recorded("shadows-other-kill",0) && Recorded("shadows-lower-level-no-reward",0),45)) break;
        Check(out,"shadows-player-kill-reward",Saw("shadows-player-reward"));
        Check(out,"shadows-other-kill-clears-debuff",Saw("shadows-other-kill"));
        Check(out,"shadows-modified-weapon-retrieval",Saw("weapon-mods-retrieved"));
        Check(out,"shadows-modified-world-drop",Saw("shadows-world-drop") && Saw("weapon-mods-world-pickup"));
        Check(out,"shadows-lower-level-no-reward",Saw("shadows-lower-level-no-reward"));
        attackIndex=0; beforeRecords=Sequence();
        if(!Truce::Begin(*player,30)) throw std::runtime_error("Cannot start missed attack test");
        truceDeadline=Truce::Snapshot()[0].expiresAtDay;
        Papyrus("PrepareMissedAttackKind",attackKinds[attackIndex]); phase=49; phaseAt=Now(); break;
    case 37:
        if(Wait(Acknowledged(out,directory) && !Defeat::IsDefeated(player),60)) break;
        Check(out,"shadows-cleanup-load",Truce::Snapshot().empty() && Engine::SnapshotCaptiveFactions().empty());
        return true;
    case 38:
        if(Wait(Saw("shadows-miss-ready"),10)) break;
        Request(out,"attack-miss","melee"); phase=34; phaseAt=Now(); break;
    case 39:
        if(Wait(Saw("shadows-repeat-ready") && Loaded(npc))) break;
        packDefeatObserved=false;
        Damage(player,-Engine::AVOwnerOf(*player).GetActorValue(*Engine::HealthAV())-100,npc); Next(); break;
    case 40:
        if(Defeat::IsDefeated(player) && DefeatContext::GetLastPlayerConsequenceId()=="osfdefeat.shadows.aftermath") packDefeatObserved=true;
        if(Wait(packDefeatObserved && !Defeat::IsDefeated(player) && Truce::IsActive(player->GetFormID()) && scenes->GetSceneForActor(player)==0,30)) break;
        Papyrus("InspectRepeatDefeat"); Next(); break;
    case 41:
        if(Wait(Saw("shadows-repeat-defeat"))) break;
        Check(out,"shadows-repeat-defeat",Saw("shadows-repeat-defeat"));
        Truce::End(*player);
        Papyrus("ShadowsPlayerKill"); phase=36; phaseAt=Now(); break;
    case 42:
        if(Wait(Saw("shadows-repeat-ready",beforeRecords) && Loaded(npc))) break;
        Damage(player,-Engine::AVOwnerOf(*player).GetActorValue(*Engine::HealthAV())-100,npc);
        Papyrus("WatchBlackout","interrupt"); Next(); break;
    case 43:
        if(Wait(Saw("shadows-blackout-interrupted") && !Defeat::IsDefeated(player))) break;
        Check(out,"shadows-blackout-interrupted",Saw("shadows-blackout-interrupted"));
        Truce::End(*player);
        beforeRecords=Sequence(); Papyrus("PrepareBlackout"); Next(); break;
    case 44:
        if(Wait(Saw("shadows-repeat-ready",beforeRecords) && Loaded(npc))) break;
        Damage(player,-Engine::AVOwnerOf(*player).GetActorValue(*Engine::HealthAV())-100,npc);
        Papyrus("WatchBlackout","save"); Next(); break;
    case 45:
        if(Wait(Saw("shadows-blackout-ready"))) break;
        Request(out,"save","osfdefeatblackout"); Next(); break;
    case 46:
        if(Wait(Acknowledged(out,directory),60)) break;
        Request(out,"load","osfdefeatblackout"); Next(); break;
    case 47:
        if(Wait(Acknowledged(out,directory) && !Defeat::IsDefeated(player),60)) break;
        out["blackoutReloadInputLayers"]=InputLayers();
        Papyrus("InspectLoadedBlackout"); Next(); break;
    case 48:
        if(Wait(Saw("shadows-blackout-loaded"))) break;
        Check(out,"shadows-blackout-save-load",Saw("shadows-blackout-loaded"));
        blackoutCheckpoint=2; heldBlackout=2;
        beforeRecords=Sequence(); Papyrus("PrepareCheckpoint"); phase=55; phaseAt=Now(); break;
    case 49:
        if(Wait(Saw("shadows-miss-kind-ready",beforeRecords))) break;
        ObserveNextAttack(*player);
        Request(out,"attack-miss",attackKinds[attackIndex]); Next(); break;
    case 50:
        if(Wait(Acknowledged(out,directory) && !Truce::IsActive(player->GetFormID()),10)) break;
        Papyrus("InspectMissedAttackKind",attackKinds[attackIndex]); Next(); break;
    case 51:
        if(Wait(Saw("shadows-miss-kind-observed",beforeRecords))) break;
        Check(out,std::string("truce-missed-")+attackKinds[attackIndex],GameTime::NowDay()<truceDeadline && !Engine::HasCaptiveFactionApplied(*player));
        if(++attackIndex<std::size(attackKinds)) {
            beforeRecords=Sequence();
            if(!Truce::Begin(*player,30)) throw std::runtime_error("Cannot start next missed attack test");
            truceDeadline=Truce::Snapshot()[0].expiresAtDay;
            Papyrus("PrepareMissedAttackKind",attackKinds[attackIndex]); phase=49;
        } else {
            if(!Truce::Begin(*player,30)) throw std::runtime_error("Cannot start scripted attack test");
            Papyrus("CooperativeScriptedAttack"); phase=52;
        }
        phaseAt=Now(); break;
    case 52:
        if(Wait(Saw("shadows-scripted-attack-contract") && !Truce::IsActive(player->GetFormID()))) break;
        Check(out,"truce-scripted-attack-contract",Saw("shadows-scripted-attack-contract"));
        beforeRecords=Sequence(); Papyrus("PrepareBlackout"); Next(); break;
    case 53:
        if(Wait(Saw("shadows-repeat-ready",beforeRecords) && Loaded(npc))) break;
        Damage(player,-Engine::AVOwnerOf(*player).GetActorValue(*Engine::HealthAV())-100,npc);
        Papyrus("WatchBlackout","post-promotion"); Next(); break;
    case 54:
        if(Wait(Saw("shadows-blackout-promoted-interrupted") && !Defeat::IsDefeated(player))) break;
        Check(out,"shadows-blackout-post-promotion-interrupted",Saw("shadows-blackout-promoted-interrupted"));
        beforeRecords=Sequence(); Papyrus("PrepareBlackout"); phase=42; phaseAt=Now(); break;
    case 55:
        if(Wait(Saw("shadows-ready",beforeRecords) && Loaded(npc),30)) break;
        Damage(player,-Engine::AVOwnerOf(*player).GetActorValue(*Engine::HealthAV())-100,npc);
        Papyrus("ObserveCheckpoint",CheckpointName()); Next(); break;
    case 56:
        if(Wait(Saw(std::string("shadows-blackout-")+CheckpointName()+"-ready",beforeRecords))) break;
        Check(out,std::string("shadows-blackout-")+CheckpointName()+"-checkpoint",Defeat::IsDefeated(player));
        { const auto name=std::string("osfdefeat")+CheckpointName();
          { std::scoped_lock lock(observationsLock); out["blackoutBaselines"][name]=weaponBaseline; }
          Request(out,"save",name); }
        Next(); break;
    case 57:
        if(Wait(Acknowledged(out,directory),60)) break;
        // Keep the gate closed: the load callback must invalidate the saved
        // production stack, not a test release advancing it to completion.
        Request(out,"load",std::string("osfdefeat")+CheckpointName()); Next(); break;
    case 58:
        if(Wait(Acknowledged(out,directory) && !Defeat::IsDefeated(player),60)) break;
        beforeRecords=Sequence(); Papyrus("InspectLoadedCheckpoint",CheckpointName(),true); Next(); break;
    case 59:
        if(Wait(Saw(std::string("shadows-blackout-")+CheckpointName()+"-loaded",beforeRecords),30)) break;
        Check(out,std::string("shadows-blackout-")+CheckpointName()+"-save-load",scenes->GetSceneForActor(player)==0);
        if(blackoutCheckpoint==2) {
            blackoutCheckpoint=3; heldBlackout=3;
            beforeRecords=Sequence(); Papyrus("PrepareCheckpoint"); phase=55; phaseAt=Now(); break;
        }
        heldBlackout=0;
        std::filesystem::remove(Config::RootPath()/"Consequences"/"Player"/"zz-acceptance-shadows.json"); Consequence::Reload();
        Defeat::ForceRecoverAll(); Request(out,"load","osfdefeathealthy"); phase=37; phaseAt=Now(); break;
    }
    return false;
}
}
