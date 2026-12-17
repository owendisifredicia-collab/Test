#include <mod/amlmod.h>
#include <mod/logger.h>
#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <aml-psdk/game_sa/engine/World.h>
#include <aml-psdk/game_sa/entity/PlayerPed.h>
#include <aml-psdk/game_sa/entity/Ped.h>
#include <aml-psdk/game_sa/enum/PedEnums.h>
#include <aml-psdk/game_sa/other/Pools.h>
#include <aml-psdk/game_sa/utils/OpcodeCaller.h>
#include <cmath>
#include <cstdlib>

MYMOD(net.owen.livingcity, Living City, 0.1, Owen)
NEEDGAME(com.rockstargames.gtasa)

namespace {
struct Hub { const char* name; float x, y, z; };
constexpr Hub kHubs[] = {
    { "Pershing Square police HQ", 1552.0f, -1675.0f, 13.5f },
    { "All Saints hospital", 1177.0f, -1323.0f, 14.1f },
    { "Idlewood shopping street", 1928.0f, -1776.0f, 13.5f }
};
constexpr int kMaxAmbientPeds = 8;
constexpr float kActivationRadius = 75.0f;
constexpr float kCleanupRadius = 115.0f;
constexpr unsigned int kSpawnIntervalMs = 9000;
constexpr unsigned int kLifetimeMs = 95000;
constexpr int kModels[] = { 7, 9, 10, 12, 15, 18, 20, 21 };

struct AmbientPed { int ref = -1; unsigned int expiresAt = 0; bool active = false; };
AmbientPed g_peds[kMaxAmbientPeds] = {};
unsigned int g_nextSpawnAt = 0;
bool g_modelsRequested = false;

bool Near(const CVector& p, const Hub& h, float r) {
    const float dx = p.x - h.x, dy = p.y - h.y;
    return dx * dx + dy * dy <= r * r;
}
int ActiveCount() {
    int n = 0;
    for (const auto& p : g_peds) if (p.active) ++n;
    return n;
}
AmbientPed* Allocate() {
    for (auto& p : g_peds) if (!p.active) return &p;
    return nullptr;
}
void RequestModels() {
    if (g_modelsRequested) return;
    for (int model : kModels) Command< REQUEST_MODEL >(model);
    g_modelsRequested = true;
}
bool ModelsReady() {
    for (int model : kModels) if (!Command< HAS_MODEL_LOADED >(model)) return false;
    return true;
}
void Cleanup(const CVector& playerPos, unsigned int now) {
    for (auto& state : g_peds) {
        if (!state.active) continue;
        CPed* ped = CPools::GetPed(state.ref);
        if (!ped || !ped->IsAlive()) { state = {}; continue; }
        const CVector pos = ped->GetPosition();
        const float dx = pos.x - playerPos.x, dy = pos.y - playerPos.y;
        if (static_cast<int>(now - state.expiresAt) >= 0 ||
            dx * dx + dy * dy > kCleanupRadius * kCleanupRadius) {
            Command< DELETE_CHAR >(state.ref);
            state = {};
        }
    }
}
bool SpawnOne(const Hub& hub, unsigned int now) {
    AmbientPed* state = Allocate();
    if (!state || !ModelsReady()) return false;
    static const float offsets[][2] = {
        { 13, 8 }, { -13, 8 }, { 13, -8 }, { -13, -8 },
        { 20, 0 }, { -20, 0 }, { 0, 18 }, { 0, -18 }
    };
    for (const auto& offset : offsets) {
        const float x = hub.x + offset[0], y = hub.y + offset[1];
        bool found = false;
        CEntity* groundEntity = nullptr;
        const float z = CWorld::FindGroundZFor3DCoord(x, y, hub.z + 8.0f, &found, &groundEntity);
        if (!found || std::fabs(z - hub.z) > 4.0f) continue;
        if (Command< IS_POINT_ON_SCREEN >(x, y, z + 1.0f, 0)) continue;
        const int model = kModels[std::rand() % (sizeof(kModels) / sizeof(kModels[0]))];
        int ref = -1;
        Command< CREATE_CHAR >(static_cast<int>(PED_TYPE_CIVMALE), model, x, y, z, &ref);
        CPed* ped = ref >= 0 ? CPools::GetPed(ref) : nullptr;
        if (!ped || !ped->IsAlive()) continue;
        Command< SET_CHAR_HEADING >(ref, static_cast<float>(std::rand() % 360));
        Command< TASK_WANDER_STANDARD >(ref);
        state->ref = ref;
        state->expiresAt = now + kLifetimeMs;
        state->active = true;
        logger->Info("Spawned ambient pedestrian near %s.", hub.name);
        return true;
    }
    return false;
}
void Process() {
    CPlayerPed* player = FindPlayerPed(0);
    if (!player || player->GetHealth() <= 0.0f) return;
    const unsigned int now = CTimer::GetTimeMS();
    const CVector pos = player->GetPosition();
    Cleanup(pos, now);
    if (ActiveCount() >= kMaxAmbientPeds || static_cast<int>(now - g_nextSpawnAt) < 0) return;
    for (const Hub& hub : kHubs) {
        if (!Near(pos, hub, kActivationRadius)) continue;
        if (SpawnOne(hub, now)) { g_nextSpawnAt = now + kSpawnIntervalMs; return; }
    }
}
}

ON_MOD_LOAD() {
    logger->SetTag("LivingCity");
    logger->Info("Living City 0.1 loaded (GTA SA Android 2.10 ARM64 target).");
    RequestModels();
    Events::gameProcessEvent += []() { Process(); };
}
