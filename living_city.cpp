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

MYMOD(net.owen.livingcity, Living City, 0.3, Owen)
NEEDGAME(com.rockstargames.gtasa)

namespace {
    constexpr int kPedModels[] = { 7, 9, 10, 11, 12, 13 };
    constexpr int kMaxPeds = 3;
    constexpr unsigned int kSpawnDelayMs = 18000;
    constexpr float kSpawnMinDistance = 32.0f;
    constexpr float kSpawnMaxDistance = 43.0f;
    constexpr float kCleanupDistance = 95.0f;

    struct AmbientPed {
        int ref = -1;
        bool active = false;
    };

    AmbientPed g_peds[kMaxPeds] = {};
    bool g_modelsRequested = false;
    unsigned int g_nextSpawnAt = 0;

    int CountPeds() {
        int count = 0;
        for (const AmbientPed& ped : g_peds) if (ped.active) ++count;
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
            if (ped->GetPosition().DistSqr(playerPos) > kCleanupDistance * kCleanupDistance) {
                Command< DELETE_CHAR >(state.ref);
                state = {};
            }
        }
    }

    bool SpawnAmbientPed(CPlayerPed* player) {
        if (!player || player->bInVehicle || CountPeds() >= kMaxPeds) return false;

        AmbientPed* slot = nullptr;
        for (AmbientPed& state : g_peds) {
            if (!state.active) { slot = &state; break; }
        }
        if (!slot) return false;

        bool anyLoaded = false;
        for (int model : kPedModels) {
            if (Command< HAS_MODEL_LOADED >(model)) anyLoaded = true;
        }
        if (!anyLoaded) return false;

        const CVector origin = player->GetPosition();
        for (int attempt = 0; attempt < 12; ++attempt) {
            const float angle = static_cast<float>(std::rand() % 6283) / 1000.0f;
            const float distance = kSpawnMinDistance +
                static_cast<float>(std::rand() % 1100) / 100.0f;
            const float x = origin.x + std::cos(angle) * distance;
            const float y = origin.y + std::sin(angle) * distance;

            if (Command< IS_POINT_ON_SCREEN >(x, y, origin.z + 1.0f, 0)) continue;

            bool groundFound = false;
            CEntity* groundEntity = nullptr;
            const float groundZ = CWorld::FindGroundZFor3DCoord(
                x, y, origin.z + 8.0f, &groundFound, &groundEntity);
            if (!groundFound || std::fabs(groundZ - origin.z) > 4.0f) continue;

            int model = -1;
            for (int candidate : kPedModels) {
                if (Command< HAS_MODEL_LOADED >(candidate)) {
                    model = candidate;
                    if ((std::rand() % 3) == 0) break;
                }
            }
            if (model < 0) return false;

            int pedRef = -1;
            Command< CREATE_CHAR >(static_cast<int>(PED_TYPE_CIVMALE),
                                   model, x, y, groundZ, &pedRef);
            CPed* ped = pedRef >= 0 ? CPools::GetPed(pedRef) : nullptr;
            if (!ped || !ped->IsAlive()) continue;

            Command< SET_CHAR_HEADING >(pedRef, static_cast<float>(std::rand() % 360));
            Command< TASK_WANDER_STANDARD >(pedRef);
            slot->ref = pedRef;
            slot->active = true;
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
            for (int model : kPedModels) Command< REQUEST_MODEL >(model);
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
    logger->Info("Living City 0.3 loaded. Ambient pedestrian test enabled.");
    Events::gameProcessEvent += []() {
        ProcessLivingCity();
    };
}
