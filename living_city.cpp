#include <mod/amlmod.h>
#include <mod/logger.h>

#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <aml-psdk/game_sa/engine/World.h>
#include <aml-psdk/game_sa/entity/PlayerPed.h>
#include <aml-psdk/game_sa/entity/Ped.h>
#include <aml-psdk/game_sa/other/Pools.h>
#include <aml-psdk/game_sa/utils/OpcodeCaller.h>
#include <aml-psdk/game_sa/enum/PedEnums.h>

#include <cstdlib>
#include <cmath>

MYMOD(net.owen.livingcity, Living City, 0.4, Owen)
NEEDGAME(com.rockstargames.gtasa)

namespace {
    constexpr int kCivilianModels[] = { 7, 9, 10, 11, 12, 13 };
    constexpr int kPoliceModels[] = { 280, 281, 282, 283 };
    constexpr int kMaxPeds = 5;
    constexpr int kMaxPolice = 2;
    constexpr unsigned int kSpawnDelayMs = 14000;
    constexpr float kSpawnMinDistance = 30.0f;
    constexpr float kSpawnMaxDistance = 42.0f;
    constexpr float kCleanupDistance = 90.0f;

    struct AmbientPed {
        int ref = -1;
        bool active = false;
        bool police = false;
    };

    AmbientPed g_peds[kMaxPeds] = {};
    bool g_modelsRequested = false;
    unsigned int g_nextSpawnAt = 0;

    int CountPeds() {
        int count = 0;
        for (const AmbientPed& ped : g_peds) if (ped.active) ++count;
        return count;
    }

    int CountPolice() {
        int count = 0;
        for (const AmbientPed& ped : g_peds)
            if (ped.active && ped.police) ++count;
        return count;
    }

    void CleanupFarPeds(CPlayerPed* player) {
        const CVector playerPos = player->GetPosition();
        for (AmbientPed& state : g_peds) {
            if (!state.active) continue;
            CPed* ped = CPools::GetPed(state.ref);
            if (!ped || !ped->IsAlive()) {
                state = {};
                continue;
            }
            if (ped->GetPosition().DistSqr(playerPos) >
                kCleanupDistance * kCleanupDistance) {
                Command< DELETE_CHAR >(state.ref);
                state = {};
            }
        }
    }

    void GiveCivilianActivity(int pedRef) {
        switch (std::rand() % 3) {
            case 0:
                Command< TASK_WANDER_STANDARD >(pedRef);
                break;
            case 1:
                Command< TASK_STAND_STILL >(pedRef, 4500 + (std::rand() % 6500));
                break;
            default:
                Command< TASK_LOOK_ABOUT >(pedRef, 5000 + (std::rand() % 7000));
                break;
        }
    }

    bool SpawnAmbientPed(CPlayerPed* player) {
        if (!player || player->bInVehicle || CountPeds() >= kMaxPeds) return false;

        AmbientPed* slot = nullptr;
        for (AmbientPed& state : g_peds) {
            if (!state.active) { slot = &state; break; }
        }
        if (!slot) return false;

        const bool makePolice = CountPolice() < kMaxPolice &&
                                (std::rand() % 4 == 0);
        bool anyLoaded = false;
        if (makePolice) {
            for (int model : kPoliceModels)
                if (Command< HAS_MODEL_LOADED >(model)) anyLoaded = true;
        } else {
            for (int model : kCivilianModels)
                if (Command< HAS_MODEL_LOADED >(model)) anyLoaded = true;
        }
        if (!anyLoaded) return false;

        const CVector origin = player->GetPosition();
        for (int attempt = 0; attempt < 12; ++attempt) {
            const float angle = static_cast<float>(std::rand() % 6283) / 1000.0f;
            const float distance = kSpawnMinDistance +
                static_cast<float>(std::rand() % 1200) / 100.0f;
            const float x = origin.x + std::cos(angle) * distance;
            const float y = origin.y + std::sin(angle) * distance;

            if (Command< IS_POINT_ON_SCREEN >(x, y, origin.z + 1.0f, 0)) continue;

            bool groundFound = false;
            CEntity* groundEntity = nullptr;
            const float groundZ = CWorld::FindGroundZFor3DCoord(
                x, y, origin.z + 8.0f, &groundFound, &groundEntity);
            if (!groundFound || std::fabs(groundZ - origin.z) > 4.0f) continue;

            int model = -1;
            if (makePolice) {
                for (int candidate : kPoliceModels) {
                    if (Command< HAS_MODEL_LOADED >(candidate)) {
                        model = candidate;
                        break;
                    }
                }
            } else {
                for (int candidate : kCivilianModels) {
                    if (Command< HAS_MODEL_LOADED >(candidate) &&
                        (std::rand() % 3 == 0)) {
                        model = candidate;
                        break;
                    }
                }
            }
            if (model < 0) return false;

            int pedRef = -1;
            const int pedType = makePolice ? static_cast<int>(PED_TYPE_COP)
                                           : static_cast<int>(PED_TYPE_CIVMALE);
            Command< CREATE_CHAR >(pedType, model, x, y, groundZ, &pedRef);
            CPed* ped = pedRef >= 0 ? CPools::GetPed(pedRef) : nullptr;
            if (!ped || !ped->IsAlive()) continue;

            Command< SET_CHAR_HEADING >(pedRef,
                static_cast<float>(std::rand() % 360));
            if (makePolice) {
                Command< TASK_WANDER_COP >(pedRef);
            } else {
                GiveCivilianActivity(pedRef);
            }

            slot->ref = pedRef;
            slot->active = true;
            slot->police = makePolice;
            return true;
        }
        return false;
    }

    void ProcessLivingCity() {
        CPlayerPed* player = FindPlayerPed(0);
        if (!player) return;

        const unsigned int now = CTimer::GetTimeMS();
        CleanupFarPeds(player);

        if (!g_modelsRequested) {
            for (int model : kCivilianModels) Command< REQUEST_MODEL >(model);
            for (int model : kPoliceModels) Command< REQUEST_MODEL >(model);
            g_modelsRequested = true;
        }

        if (static_cast<int>(now - g_nextSpawnAt) < 0) return;
        if (SpawnAmbientPed(player)) {
            g_nextSpawnAt = now + kSpawnDelayMs;
        } else {
            g_nextSpawnAt = now + 5000;
        }
    }
}

ON_MOD_PRELOAD()
{
    logger->SetTag("LivingCity");
}

ON_MOD_LOAD()
{
    logger->Info("Living City 0.4 loaded. Ambient civilian activities and roaming police enabled.");
    Events::gameProcessEvent += []() {
        ProcessLivingCity();
    };
}
