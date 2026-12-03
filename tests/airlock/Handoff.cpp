#include "Test.h"
#include "Core/Decision.h"
#include "Core/PlayerAftermath.h"
#include <cstdlib>

using namespace Test;
namespace fs = std::filesystem;
namespace {
    constexpr auto airlockID = "osfsurrender.surface.airlock";
    constexpr auto router = "OSFSurrenderSurfaceSceneQuest";
    constexpr auto assessment = "OSFDefeatCoreAssessmentQuest";

    void LoadRules(const fs::path& payload) {
        const auto dir = payload / "SFSE/OSFDefeat/Consequences/Player";
        const auto dest = Config::RootPath() / "Consequences/Player";
        fs::create_directories(dest);
        for (const auto& file : fs::directory_iterator(dir)) {
            if (file.path().extension() == ".json")
                fs::copy_file(file.path(), dest / file.path().filename());
        }
    }

    struct RelayStation {
        RE::PlayerCharacter player;
        RE::Actor spacer{0x1001};
        RE::BGSKeyword human, captor, site;
        RE::TESForm assessmentQuest;

        RelayStation(bool installPack, bool ready, bool shadows = false) {
            LoadRules("dist");
            if (installPack) {
                wchar_t* value = nullptr;
                if (_wdupenv_s(&value, nullptr, L"OSF_DEFEAT_TEST_SURRENDER") != 0)
                    throw std::runtime_error("Cannot read the Surrender fixture path");
                std::unique_ptr<wchar_t, decltype(&std::free)> packRoot{value, &std::free};
                LoadRules(packRoot ? fs::path(packRoot.get()) : fs::path("../OSF Surrender"));
            }
            if (shadows) LoadRules("shadows");
            Consequence::Load();
            human.id = 0x25E194;
            captor.id = 0x1002;
            site.id = 0x1003;
            assessmentQuest.id = 0x1004;
            Add(human, "ActorTypeHuman");
            Add(captor, "OSFSurrenderSurfaceCaptor");
            Add(site, "OSFSurrenderAirlockReady");
            Add(assessmentQuest, assessment);
            Add(player);
            Add(spacer);
            RE::PlayerCharacter::instance = &player;
            spacer.hostile.insert(&player);
            spacer.keywords.insert(&human);
            if (ready) {
                spacer.keywords.insert(&captor);
                player.keywords.insert(&site);
            }
            Decision::Initialize();
            Hit(player, -200.0f, &spacer);
            RE::BSService::TaskQueue::GetSingleton()->Drain();
            CHECK(Defeat::IsDefeated(&player));
            CHECK(startedQuest == assessment);
        }

        void Resolve(bool enemiesControlSite) {
            auto token = PlayerAftermath::GetAssessmentToken();
            CHECK(!token.empty());
            CHECK(PlayerAftermath::ResolveAssessment(token, enemiesControlSite));
            Recovery::Tick();
            RE::BSService::TaskQueue::GetSingleton()->Drain();
        }

        void CheckEscape() {
            Recovery::Tick();
            RE::BSService::TaskQueue::GetSingleton()->Drain();
            CHECK(!Defeat::IsDefeated(&player));
            CHECK(Truce::IsActive(player.id));
            CHECK(Near(restoredHealthFraction, 0.25f));
            CHECK(restoreCalls == 1);
        }
    };
}

TEST(core_only_routes_spacer_loss_to_stock_aftermath) {
    RelayStation scene(false, false);
    scene.Resolve(true);
    CHECK(DefeatContext::GetLastPlayerConsequenceId() == "osfdefeat.core.robbed");
    CHECK(startedQuest == "OSFDefeatCoreAftermathQuest");
}

TEST(airlock_without_site_leaves_the_same_spacer_loss_to_stock) {
    RelayStation scene(true, false);
    scene.Resolve(true);
    CHECK(DefeatContext::GetLastPlayerConsequenceId() == "osfdefeat.core.robbed");
    CHECK(PlayerAftermath::GetOffer(airlockID).empty());
}

TEST(companion_resolution_preempts_an_admitted_airlock) {
    RelayStation scene(true, true);
    scene.Resolve(false);
    CHECK(startedQuest != router);
    CHECK(PlayerAftermath::GetOffer(airlockID).empty());
}

TEST(airlock_claims_exactly_once_with_broad_shadows_also_installed) {
    RelayStation scene(true, true, true);
    scene.Resolve(true);
    CHECK(startedQuest == router);
    const auto token = PlayerAftermath::GetOffer(airlockID);
    CHECK(!token.empty());
    CHECK(PlayerAftermath::Accept(airlockID, token));
    CHECK(!PlayerAftermath::Decline(airlockID, token));
    CHECK(!PlayerAftermath::Accept(airlockID, token));
    CHECK(Recovery::GetLeaseHolder(&scene.player) == "consequence:osfsurrender.surface.airlock");
    CHECK(Defeat::IsDefeated(&scene.player));
    CHECK(restoreCalls == 0);
}

TEST(airlock_loses_site_before_acceptance_and_declines_once) {
    RelayStation scene(true, true, true);
    scene.Resolve(true);
    const auto token = PlayerAftermath::GetOffer(airlockID);
    CHECK(!token.empty());
    scene.player.keywords.erase(&scene.site);
    CHECK(PlayerAftermath::Decline(airlockID, token));
    CHECK(!PlayerAftermath::Accept(airlockID, token));
    scene.CheckEscape();
    CHECK(startedQuest == router);
}

TEST(missing_airlock_router_recovers_without_second_encounter) {
    RelayStation scene(true, true);
    unstartableQuests.insert(router);
    scene.Resolve(true);
    scene.CheckEscape();
    CHECK(PlayerAftermath::GetOffer(airlockID).empty());
    CHECK(startedQuest != "OSFDefeatCoreAftermathQuest");
}
