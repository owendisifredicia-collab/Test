// GTA IV-style articulated ragdoll overlay for GTA SA Android / AML.
// Uses supported PSDK RenderWare hierarchy access; no guessed entity offsets.
#include <android/log.h>
#include <mod/amlmod.h>

#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <aml-psdk/game_sa/engine/World.h>
#include <aml-psdk/game_sa/entity/Ped.h>
#include <aml-psdk/game_sa/entity/PlayerPed.h>
#include <aml-psdk/game_sa/entity/PedDamageResponseCalculator.h>
#include <aml-psdk/renderware/RpAtomic.h>
#include <aml-psdk/renderware/RpClump.h>
#include <aml-psdk/renderware/RpGeometry.h>
#include <aml-psdk/renderware/RpHAnim.h>
#include <aml-psdk/renderware/RpSkin.h>

#include "ragdoll_solver.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cstdint>
#include <climits>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "GTA4Ragdoll", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "GTA4Ragdoll", __VA_ARGS__)

MYMOD(net.owen.gta4ragdoll, GTA4 Ragdoll, 1.1.0, Owen)

namespace {

constexpr int kMaxActivePeds = 8;
constexpr int kBoneCount = 25;
constexpr int kMaxHAnimNodes = 128;
constexpr uint32_t kHAnimPushParent = 0x2;
constexpr uint32_t kHAnimPopParent = 0x1;

struct Config {
    bool enabled = true;
    bool playerEnabled = true;
    bool npcEnabled = true;
    bool damageTrigger = true;
    bool vehicleImpact = true;
    bool deathTrigger = true;
    bool worldCollision = true;
    int maxActivePeds = 4;
    int updateIntervalMs = 20;
    int solverIterations = 12;
    int durationMs = 3000;
    int recoveryBlendMs = 750;
    float activationRadius = 42.0f;
    float minDamage = 7.0f;
    float gravity = 9.81f;
    float damping = 0.965f;
    float jointStiffness = 0.82f;
    float groundFriction = 0.68f;
    float groundRestitution = 0.06f;
    float impactStrength = 3.8f;
    float upwardImpulse = 0.6f;
    float angularImpulse = 1.65f;
    float rootForceMultiplier = 0.10f;
};

Config g_cfg;

struct BoneDef {
    int tag;
    int parent;
};

// GTASA ePedBones tags. The graph is a compact subset of the stock 32-bone ped rig.
constexpr BoneDef kBones[kBoneCount] = {
    {2, -1},  // pelvis
    {3, 0}, {4, 1}, {5, 2}, {6, 3}, {7, 4}, {8, 5},
    {21, 2}, {22, 7}, {23, 8}, {24, 9}, {25, 10},
    {31, 2}, {32, 12}, {33, 13}, {34, 14}, {35, 15},
    {41, 0}, {42, 17}, {43, 18}, {44, 19},
    {51, 0}, {52, 21}, {53, 22}, {54, 23}
};

// Relative inverse masses, collision radii and maximum joint bend angles.
// Values are calibrated for the compact stock SA pedestrian skeleton (game units).
constexpr float kInverseMasses[kBoneCount] = {
    0.0f, 0.72f, 0.68f, 0.62f, 0.72f, 1.15f, 0.95f,
    1.00f, 1.35f, 1.45f, 1.25f, 0.90f,
    1.00f, 1.35f, 1.45f, 1.25f, 0.90f,
    1.10f, 1.28f, 1.00f, 0.82f,
    1.10f, 1.28f, 1.00f, 0.82f
};
constexpr float kCollisionRadii[kBoneCount] = {
    0.15f, 0.12f, 0.12f, 0.11f, 0.075f, 0.12f, 0.07f,
    0.065f, 0.075f, 0.065f, 0.055f, 0.035f,
    0.065f, 0.075f, 0.065f, 0.055f, 0.035f,
    0.09f, 0.075f, 0.055f, 0.045f,
    0.09f, 0.075f, 0.055f, 0.045f
};
constexpr float DegToRad(float degrees) { return degrees * 0.01745329251994329577f; }
constexpr float kMaxBendDegrees[kBoneCount] = {
    180.0f, 38.0f, 32.0f, 32.0f, 55.0f, 65.0f, 45.0f,
    105.0f, 135.0f, 150.0f, 95.0f, 55.0f,
    105.0f, 135.0f, 150.0f, 95.0f, 55.0f,
    110.0f, 150.0f, 70.0f, 35.0f,
    110.0f, 150.0f, 70.0f, 35.0f
};

struct RagdollContext {
    CPed* ped = nullptr;
    RpClump* clump = nullptr;
    RpHAnimHierarchy* hierarchy = nullptr;
    int modelIndex = -1;
    bool pending = false;
    bool active = false;
    bool pendingKick = false;
    bool recovering = false;
    uint32_t expiresAt = 0;
    uint32_t recoveryStartedAt = 0;
    uint32_t pendingSince = 0;
    uint32_t lastFrame = UINT32_MAX;
    float accumulator = 0.0f;
    ragdoll::Vec3 pendingDirection{0.0f, 0.0f, 1.0f};
    ragdoll::Vec3 pendingPoint{};
    float pendingStrength = 0.0f;
    float pendingLift = 0.0f;
    int boneIndex[kBoneCount]{};
    int hAnimParent[kMaxHAnimNodes]{};
    int hAnimSubtreeEnd[kMaxHAnimNodes]{};
    int hAnimCount = 0;
    ragdoll::Solver solver{};
};

RagdollContext g_contexts[kMaxActivePeds];
bool g_loggedUnsupportedHierarchy = false;

static char* Trim(char* text) {
    if (!text) return text;
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') ++text;
    size_t n = std::strlen(text);
    while (n && (text[n - 1] == ' ' || text[n - 1] == '\t' || text[n - 1] == '\r' || text[n - 1] == '\n')) text[--n] = '\0';
    return text;
}

static float ReadFloat(const char* value, float fallback, float low, float high) {
    if (!value || !*value) return fallback;
    char* end = nullptr;
    const float parsed = std::strtof(value, &end);
    if (end == value || !std::isfinite(parsed)) return fallback;
    return parsed < low ? low : (parsed > high ? high : parsed);
}

static int ReadInt(const char* value, int fallback, int low, int high) {
    if (!value || !*value) return fallback;
    char* end = nullptr;
    const long parsed = std::strtol(value, &end, 10);
    if (end == value) return fallback;
    if (parsed < low) return low;
    if (parsed > high) return high;
    return static_cast<int>(parsed);
}

static bool ReadBool(const char* value, bool fallback) {
    if (!value) return fallback;
    if (!std::strcmp(value, "1") || !std::strcmp(value, "true") || !std::strcmp(value, "True") || !std::strcmp(value, "yes")) return true;
    if (!std::strcmp(value, "0") || !std::strcmp(value, "false") || !std::strcmp(value, "False") || !std::strcmp(value, "no")) return false;
    return fallback;
}

static void ApplyConfigValue(const char* key, const char* value) {
    if (!std::strcmp(key, "Enabled")) g_cfg.enabled = ReadBool(value, g_cfg.enabled);
    else if (!std::strcmp(key, "PlayerEnabled")) g_cfg.playerEnabled = ReadBool(value, g_cfg.playerEnabled);
    else if (!std::strcmp(key, "NPCEnabled")) g_cfg.npcEnabled = ReadBool(value, g_cfg.npcEnabled);
    else if (!std::strcmp(key, "DamageTrigger")) g_cfg.damageTrigger = ReadBool(value, g_cfg.damageTrigger);
    else if (!std::strcmp(key, "VehicleImpact")) g_cfg.vehicleImpact = ReadBool(value, g_cfg.vehicleImpact);
    else if (!std::strcmp(key, "DeathTrigger")) g_cfg.deathTrigger = ReadBool(value, g_cfg.deathTrigger);
    else if (!std::strcmp(key, "WorldCollision")) g_cfg.worldCollision = ReadBool(value, g_cfg.worldCollision);
    else if (!std::strcmp(key, "MaxActivePeds")) g_cfg.maxActivePeds = ReadInt(value, g_cfg.maxActivePeds, 1, kMaxActivePeds);
    else if (!std::strcmp(key, "UpdateIntervalMs")) g_cfg.updateIntervalMs = ReadInt(value, g_cfg.updateIntervalMs, 16, 66);
    else if (!std::strcmp(key, "SolverIterations")) g_cfg.solverIterations = ReadInt(value, g_cfg.solverIterations, 2, 16);
    else if (!std::strcmp(key, "DurationMs")) g_cfg.durationMs = ReadInt(value, g_cfg.durationMs, 500, 10000);
    else if (!std::strcmp(key, "RecoveryBlendMs")) g_cfg.recoveryBlendMs = ReadInt(value, g_cfg.recoveryBlendMs, 0, 3000);
    else if (!std::strcmp(key, "ActivationRadius")) g_cfg.activationRadius = ReadFloat(value, g_cfg.activationRadius, 8.0f, 100.0f);
    else if (!std::strcmp(key, "MinDamage")) g_cfg.minDamage = ReadFloat(value, g_cfg.minDamage, 0.0f, 1000.0f);
    else if (!std::strcmp(key, "Gravity")) g_cfg.gravity = ReadFloat(value, g_cfg.gravity, 0.0f, 30.0f);
    else if (!std::strcmp(key, "Damping")) g_cfg.damping = ReadFloat(value, g_cfg.damping, 0.80f, 1.0f);
    else if (!std::strcmp(key, "JointStiffness")) g_cfg.jointStiffness = ReadFloat(value, g_cfg.jointStiffness, 0.1f, 1.0f);
    else if (!std::strcmp(key, "GroundFriction")) g_cfg.groundFriction = ReadFloat(value, g_cfg.groundFriction, 0.0f, 1.0f);
    else if (!std::strcmp(key, "GroundRestitution")) g_cfg.groundRestitution = ReadFloat(value, g_cfg.groundRestitution, 0.0f, 0.35f);
    else if (!std::strcmp(key, "ImpactStrength")) g_cfg.impactStrength = ReadFloat(value, g_cfg.impactStrength, 0.0f, 20.0f);
    else if (!std::strcmp(key, "UpwardImpulse")) g_cfg.upwardImpulse = ReadFloat(value, g_cfg.upwardImpulse, 0.0f, 15.0f);
    else if (!std::strcmp(key, "AngularImpulse")) g_cfg.angularImpulse = ReadFloat(value, g_cfg.angularImpulse, 0.0f, 8.0f);
    else if (!std::strcmp(key, "RootForceMultiplier")) g_cfg.rootForceMultiplier = ReadFloat(value, g_cfg.rootForceMultiplier, 0.0f, 2.0f);
}

static const char* kDefaultIni =
"; GTA4 Ragdoll - AML / GTA SA Android 64-bit\n"
"; Euphoria-inspired articulated physics approximation.\n"
"[General]\n"
"Enabled = 1\n"
"PlayerEnabled = 1\n"
"NPCEnabled = 1\n"
"\n"
"[Triggers]\n"
"DamageTrigger = 1\n"
"VehicleImpact = 1\n"
"DeathTrigger = 1\n"
"WorldCollision = 1\n"
"\n"
"[Performance]\n"
"MaxActivePeds = 4\n"
"ActivationRadius = 42.0\n"
"UpdateIntervalMs = 20\n"
"SolverIterations = 12\n"
"\n"
"[Physics]\n"
"DurationMs = 3000\n"
"RecoveryBlendMs = 750\n"
"MinDamage = 7.0\n"
"Gravity = 9.81\n"
"Damping = 0.965\n"
"JointStiffness = 0.82\n"
"GroundFriction = 0.68\n"
"GroundRestitution = 0.06\n"
"ImpactStrength = 3.8\n"
"UpwardImpulse = 0.6\n"
"AngularImpulse = 1.65\n"
"RootForceMultiplier = 0.10\n";

static void LoadConfig() {
    char path[512];
    const char* dir = aml ? aml->GetConfigPath() : nullptr;
    if (!dir || !*dir) {
        const char* data = aml ? aml->GetAndroidDataPath() : nullptr;
        if (!data || !*data) {
            LOGW("AML tidak mengembalikan path config; konfigurasi default dipakai di memori");
            return;
        }
        std::snprintf(path, sizeof(path), "%s/configs/GTA4Ragdoll.ini", data);
    } else {
        std::snprintf(path, sizeof(path), "%s/GTA4Ragdoll.ini", dir);
    }

    FILE* file = std::fopen(path, "r");
    if (!file) {
        file = std::fopen(path, "w");
        if (file) {
            std::fputs(kDefaultIni, file);
            std::fclose(file);
            LOGI("konfigurasi default dibuat: %s", path);
        } else {
            LOGW("gagal membuat konfigurasi: %s", path);
        }
        return;
    }

    char line[256];
    while (std::fgets(line, sizeof(line), file)) {
        char* text = Trim(line);
        if (!*text || *text == ';' || *text == '#' || *text == '[') continue;
        char* equal = std::strchr(text, '=');
        if (!equal) continue;
        *equal = '\0';
        char* key = Trim(text);
        char* value = Trim(equal + 1);
        ApplyConfigValue(key, value);
    }
    std::fclose(file);
    LOGI("config loaded: active limit=%d, interval=%dms, iterations=%d",
         g_cfg.maxActivePeds, g_cfg.updateIntervalMs, g_cfg.solverIterations);
}

static ragdoll::Vec3 ToVec(const CVector& v) { return {v.x, v.y, v.z}; }
static RwV3d ToRw(ragdoll::Vec3 v) { return {v.x, v.y, v.z}; }
static ragdoll::Vec3 Cross(ragdoll::Vec3 a, ragdoll::Vec3 b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}
static ragdoll::Vec3 Normalize(ragdoll::Vec3 v) {
    const float len = ragdoll::Length(v);
    return len > 0.0001f ? ragdoll::Mul(v, 1.0f / len) : ragdoll::Vec3{0.0f, 0.0f, 1.0f};
}

struct AtomicSearch {
    RpAtomic* atomic = nullptr;
    RpHAnimHierarchy* hierarchy = nullptr;
};

static RpAtomic* FindSkinnedAtomicCallback(RpAtomic* atomic, void* opaque) {
    AtomicSearch* search = static_cast<AtomicSearch*>(opaque);
    if (search->atomic || !atomic || !atomic->geometry) return atomic;
    if (!RpSkinGeometryGetSkin(atomic->geometry)) return atomic;
    RpHAnimHierarchy* hierarchy = RpSkinAtomicGetHAnimHierarchy(atomic);
    if (hierarchy && hierarchy->numNodes > 0 && hierarchy->numNodes <= kMaxHAnimNodes && hierarchy->pNodeInfo) {
        search->atomic = atomic;
        search->hierarchy = hierarchy;
    }
    return atomic;
}

static bool FindSkeleton(CPed* ped, RpAtomic*& atomic, RpHAnimHierarchy*& hierarchy) {
    atomic = nullptr;
    hierarchy = nullptr;
    if (!ped || !ped->m_pRwClump) return false;
    AtomicSearch search;
    RpClumpForAllAtomics(ped->m_pRwClump, FindSkinnedAtomicCallback, &search);
    atomic = search.atomic;
    hierarchy = search.hierarchy;
    if (!atomic || !hierarchy) return false;
    if (hierarchy->flags & rpHANIMHIERARCHYLOCALSPACEMATRICES) {
        if (!g_loggedUnsupportedHierarchy) {
            LOGW("ped skeleton uses LOCALSPACEMATRICES; this model is skipped safely");
            g_loggedUnsupportedHierarchy = true;
        }
        return false;
    }
    return RpHAnimHierarchyGetMatrixArray(hierarchy) != nullptr;
}

static int FindBoneTag(RpHAnimHierarchy* hierarchy, int tag) {
    if (!hierarchy || !hierarchy->pNodeInfo) return -1;
    for (int i = 0; i < hierarchy->numNodes; ++i)
        if (hierarchy->pNodeInfo[i].nodeID == tag) return i;
    return -1;
}

static void BuildHierarchyTree(RpHAnimHierarchy* hierarchy, RagdollContext& context) {
    context.hAnimCount = hierarchy->numNodes;
    int stack[kMaxHAnimNodes];
    int stackSize = 0;
    int currentParent = -1;
    for (int i = 0; i < hierarchy->numNodes; ++i) {
        const int flags = hierarchy->pNodeInfo[i].flags;
        context.hAnimParent[i] = currentParent;
        context.hAnimSubtreeEnd[i] = i;
        if (flags & kHAnimPushParent) {
            if (stackSize < kMaxHAnimNodes) stack[stackSize++] = currentParent;
        }
        if (flags & kHAnimPopParent) {
            currentParent = stackSize > 0 ? stack[--stackSize] : -1;
        } else {
            currentParent = i;
        }
    }
    for (int i = context.hAnimCount - 1; i >= 0; --i) {
        const int parent = context.hAnimParent[i];
        if (parent >= 0 && parent < context.hAnimCount && context.hAnimSubtreeEnd[i] > context.hAnimSubtreeEnd[parent])
            context.hAnimSubtreeEnd[parent] = context.hAnimSubtreeEnd[i];
    }
}

static bool InitializeRagdoll(CPed* ped, RagdollContext& context) {
    RpAtomic* atomic = nullptr;
    RpHAnimHierarchy* hierarchy = nullptr;
    if (!FindSkeleton(ped, atomic, hierarchy)) return false;
    RwMatrix* matrices = RpHAnimHierarchyGetMatrixArray(hierarchy);
    if (!matrices) return false;

    for (int i = 0; i < kBoneCount; ++i) context.boneIndex[i] = FindBoneTag(hierarchy, kBones[i].tag);
    if (context.boneIndex[0] < 0) return false;

    ragdoll::Vec3 positions[kBoneCount]{};
    bool present[kBoneCount]{};
    int parents[kBoneCount]{};
    float floorZ = 1.0e9f;
    bool haveFoot = false;
    for (int i = 0; i < kBoneCount; ++i) {
        parents[i] = kBones[i].parent;
        const int matrixIndex = context.boneIndex[i];
        if (matrixIndex < 0 || matrixIndex >= hierarchy->numNodes) continue;
        positions[i] = ToVec(matrices[matrixIndex].pos);
        present[i] = ragdoll::Finite(positions[i]);
        if ((i == 20 || i == 24) && present[i]) {
            if (positions[i].z < floorZ) floorZ = positions[i].z;
            haveFoot = true;
        }
    }
    if (!haveFoot) {
        const int ankleIndices[2] = {19, 23};
        for (int n = 0; n < 2; ++n) {
            const int idx = ankleIndices[n];
            if (present[idx] && positions[idx].z < floorZ) floorZ = positions[idx].z;
        }
        if (floorZ == 1.0e9f) return false;
    }
    floorZ -= 0.025f;
    float bendLimits[kBoneCount]{};
    for (int i = 0; i < kBoneCount; ++i) bendLimits[i] = DegToRad(kMaxBendDegrees[i]);
    if (!ragdoll::Initialize(context.solver, positions, present, parents, kBoneCount, 0, floorZ,
                             kInverseMasses, kCollisionRadii, bendLimits)) return false;

    BuildHierarchyTree(hierarchy, context);
    context.clump = ped->m_pRwClump;
    context.hierarchy = hierarchy;
    context.modelIndex = ped->m_nModelIndex;
    LOGI("ragdoll skeleton ready: model=%d nodes=%d", context.modelIndex, context.hAnimCount);
    context.accumulator = 0.0f;
    context.lastFrame = UINT32_MAX;
    return true;
}

static ragdoll::Vec3 RotateVector(ragdoll::Vec3 value, ragdoll::Vec3 axis, float cosine, float sine) {
    return ragdoll::Add(ragdoll::Add(ragdoll::Mul(value, cosine), ragdoll::Mul(Cross(axis, value), sine)),
                        ragdoll::Mul(axis, ragdoll::Dot(axis, value) * (1.0f - cosine)));
}

static void RotateHierarchySubtree(RwMatrix* matrices, int rootIndex, int subtreeEnd,
                                   ragdoll::Vec3 pivot, ragdoll::Vec3 from, ragdoll::Vec3 to,
                                   float blend) {
    if (!(blend > 0.0001f)) return;
    blend = blend > 1.0f ? 1.0f : blend;
    const float fromLength = ragdoll::Length(from);
    const float toLength = ragdoll::Length(to);
    if (!(fromLength > 0.0001f) || !(toLength > 0.0001f)) return;
    from = ragdoll::Mul(from, 1.0f / fromLength);
    to = ragdoll::Mul(to, 1.0f / toLength);
    ragdoll::Vec3 axis = Cross(from, to);
    float sine = ragdoll::Length(axis);
    float cosine = ragdoll::Dot(from, to);
    if (sine < 0.0001f) {
        if (cosine > 0.0f) return;
        axis = Cross(from, {1.0f, 0.0f, 0.0f});
        if (ragdoll::Length(axis) < 0.0001f) axis = Cross(from, {0.0f, 1.0f, 0.0f});
        axis = Normalize(axis);
        cosine = -1.0f;
        sine = 0.0f;
    } else {
        axis = ragdoll::Mul(axis, 1.0f / sine);
    }

    const float angle = std::atan2(sine, cosine) * blend;
    cosine = std::cos(angle);
    sine = std::sin(angle);
    for (int i = rootIndex; i <= subtreeEnd; ++i) {
        RwMatrix& matrix = matrices[i];
        const ragdoll::Vec3 right = RotateVector(ToVec(matrix.right), axis, cosine, sine);
        const ragdoll::Vec3 up = RotateVector(ToVec(matrix.up), axis, cosine, sine);
        const ragdoll::Vec3 at = RotateVector(ToVec(matrix.at), axis, cosine, sine);
        const ragdoll::Vec3 position = ragdoll::Add(pivot, RotateVector(ragdoll::Sub(ToVec(matrix.pos), pivot), axis, cosine, sine));
        matrix.right = ToRw(right);
        matrix.up = ToRw(up);
        matrix.at = ToRw(at);
        matrix.pos = ToRw(position);
    }
}

static bool IsWithinRadius(CPed* ped) {
    CPlayerPed* player = FindPlayerPed(-1);
    if (!player || player == ped) return true;
    const ragdoll::Vec3 a = ToVec(ped->GetPosition());
    const ragdoll::Vec3 b = ToVec(player->GetPosition());
    const ragdoll::Vec3 delta = ragdoll::Sub(a, b);
    return ragdoll::Dot(delta, delta) <= g_cfg.activationRadius * g_cfg.activationRadius;
}

static bool IsAllowedPed(CPed* ped) {
    if (!ped) return false;
    CPlayerPed* player = FindPlayerPed(-1);
    const bool isPlayer = player && player == ped;
    return isPlayer ? g_cfg.playerEnabled : g_cfg.npcEnabled;
}

static RagdollContext* FindContext(CPed* ped) {
    for (int i = 0; i < kMaxActivePeds; ++i)
        if (g_contexts[i].ped == ped) return &g_contexts[i];
    return nullptr;
}

static RagdollContext* AllocateContext(CPed* ped) {
    if (RagdollContext* existing = FindContext(ped)) return existing;
    const uint32_t now = CTimer::GetTimeMS();
    int activeCount = 0;
    RagdollContext* freeSlot = nullptr;
    for (int i = 0; i < kMaxActivePeds; ++i) {
        RagdollContext& context = g_contexts[i];
        if (context.ped && !context.active && !context.pending) context = RagdollContext{};
        if (context.ped && static_cast<int32_t>(now - context.expiresAt) >= 0) context = RagdollContext{};
        if (context.active || context.pending) ++activeCount;
        if (!context.ped && !freeSlot) freeSlot = &context;
    }
    if (activeCount >= g_cfg.maxActivePeds || !freeSlot) return nullptr;
    *freeSlot = RagdollContext{};
    freeSlot->ped = ped;
    return freeSlot;
}

static void QueueImpact(CPedDamageResponseCalculator* calculator, CPed* ped,
                        const CPedDamageResponse& response) {
    if (!g_cfg.enabled || !ped || !calculator || !IsAllowedPed(ped) || !IsWithinRadius(ped)) return;
    const bool vehicleHit = calculator->m_pInflictor && calculator->m_pInflictor->IsVehicle();
    const bool jumpedVehicle = calculator->m_bJumpedOutOfMovingCar;
    const bool killed = response.m_bKilled || response.m_bInstantKill;
    if (killed && !g_cfg.deathTrigger) return;
    if ((vehicleHit || jumpedVehicle) && !g_cfg.vehicleImpact) return;
    if (!killed && !vehicleHit && !jumpedVehicle && !g_cfg.damageTrigger) return;
    if (!killed && !jumpedVehicle && (!std::isfinite(calculator->m_fRawDamage) || calculator->m_fRawDamage < g_cfg.minDamage)) return;

    const ragdoll::Vec3 target = ToVec(ped->GetPosition());
    ragdoll::Vec3 direction{0.0f, 0.0f, 1.0f};
    if (calculator->m_pInflictor && calculator->m_pInflictor != ped) {
        const ragdoll::Vec3 source = ToVec(calculator->m_pInflictor->GetPosition());
        direction = ragdoll::Sub(target, source);
        direction.z = direction.z * 0.35f + 0.15f;
    } else {
        const uint32_t seed = CTimer::GetTimeMS() ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ped));
        const float side = (static_cast<float>(seed % 2001u) / 1000.0f) - 1.0f;
        direction = {side, 0.35f, 0.25f};
    }

    RagdollContext* context = AllocateContext(ped);
    if (!context) return;
    context->pending = !context->active;
    context->pendingSince = CTimer::GetTimeMS();
    context->expiresAt = context->pendingSince + static_cast<uint32_t>(g_cfg.durationMs);
    context->pendingKick = true;
    context->recovering = false;
    const ragdoll::Vec3 impactDirection = Normalize(direction);
    context->pendingDirection = impactDirection;
    context->pendingPoint = ragdoll::Add(target, {0.0f, 0.0f, 0.62f});
    const float damageScale = killed ? 1.15f : (calculator->m_fRawDamage > 0.0f ? calculator->m_fRawDamage / 18.0f : 0.65f);
    context->pendingStrength = g_cfg.impactStrength * (damageScale < 0.65f ? 0.65f : (damageScale > 1.35f ? 1.35f : damageScale));
    context->pendingLift = g_cfg.upwardImpulse;

    // Let GTA's native CPhysical controller move the pelvis/root and resolve world collision.
    // The skeletal solver follows that root, so we do not replace the game's main collision system.
    if (g_cfg.rootForceMultiplier > 0.0f) {
        constexpr float kApproxPedMass = 70.0f;
        const float forceScale = kApproxPedMass * g_cfg.rootForceMultiplier;
        CVector rootForce(impactDirection.x * context->pendingStrength * forceScale,
                          impactDirection.y * context->pendingStrength * forceScale,
                          (impactDirection.z * context->pendingStrength + context->pendingLift) * forceScale);
        const float forceLength = std::sqrt(rootForce.x * rootForce.x + rootForce.y * rootForce.y + rootForce.z * rootForce.z);
        constexpr float kMaxRootForce = 280.0f;
        if (forceLength > kMaxRootForce) {
            const float ratio = kMaxRootForce / forceLength;
            rootForce.x *= ratio;
            rootForce.y *= ratio;
            rootForce.z *= ratio;
        }
        ped->ApplyMoveForce(rootForce);
    }
}

static void ClearContext(CPed* ped) {
    RagdollContext* context = FindContext(ped);
    if (context) *context = RagdollContext{};
}

static void ApplyRagdollPose(RagdollContext& context, float blend) {
    RpHAnimHierarchy* hierarchy = context.hierarchy;
    if (!hierarchy || hierarchy->numNodes != context.hAnimCount) return;
    RwMatrix* matrices = RpHAnimHierarchyGetMatrixArray(hierarchy);
    if (!matrices || (hierarchy->flags & rpHANIMHIERARCHYLOCALSPACEMATRICES)) return;

    // Root-to-leaf rotations make the rendered skeleton follow the constrained particles.
    for (int i = 1; i < kBoneCount; ++i) {
        const int parentBone = kBones[i].parent;
        if (parentBone < 0 || !context.solver.particles[i].enabled || !context.solver.particles[parentBone].enabled) continue;
        const int parentIndex = context.boneIndex[parentBone];
        const int childIndex = context.boneIndex[i];
        if (parentIndex < 0 || childIndex < 0 || childIndex >= context.hAnimCount || parentIndex >= context.hAnimCount) continue;
        const ragdoll::Vec3 pivot = ToVec(matrices[parentIndex].pos);
        const ragdoll::Vec3 from = ragdoll::Sub(ToVec(matrices[childIndex].pos), pivot);
        const ragdoll::Vec3 to = ragdoll::Sub(context.solver.particles[i].position,
                                               context.solver.particles[parentBone].position);
        RotateHierarchySubtree(matrices, childIndex, context.hAnimSubtreeEnd[childIndex], pivot, from, to, blend);
    }
}

static void ResolveWorldContacts(RagdollContext& context) {
    if (!g_cfg.worldCollision || !context.solver.ready) return;
    for (int i = 0; i < context.solver.count; ++i) {
        ragdoll::Particle& particle = context.solver.particles[i];
        if (!particle.enabled || i == context.solver.root) continue;
        const ragdoll::Vec3 start = particle.previous;
        const ragdoll::Vec3 end = particle.position;
        const ragdoll::Vec3 travel = ragdoll::Sub(end, start);
        if (!ragdoll::Finite(start) || !ragdoll::Finite(end) || ragdoll::Dot(travel, travel) < 0.000025f) continue;

        CVector lineStart(start.x, start.y, start.z);
        CVector lineEnd(end.x, end.y, end.z);
        CColPoint contact{};
        CEntity* hitEntity = nullptr;
        // Skip peds to avoid tracing a ragdoll limb into its own parent ped;
        // include buildings, vehicles and objects for real world surface response.
        if (!CWorld::ProcessLineOfSight(lineStart, lineEnd, contact, hitEntity,
                                        true, true, false, true, false, false, false, false)) continue;

        ragdoll::Vec3 normal = Normalize(ToVec(contact.GetNormal()));
        if (!ragdoll::Finite(normal) || ragdoll::Length(normal) < 0.0001f) continue;
        ragdoll::Vec3 velocity = ragdoll::Sub(end, start);
        if (ragdoll::Dot(velocity, normal) > 0.0f) normal = ragdoll::Mul(normal, -1.0f);
        const ragdoll::Vec3 surfacePoint = ToVec(contact.GetPosition());
        const float signedDistance = ragdoll::Dot(ragdoll::Sub(end, surfacePoint), normal);
        if (signedDistance < particle.radius)
            particle.position = ragdoll::Add(end, ragdoll::Mul(normal, particle.radius - signedDistance));

        const float normalSpeed = ragdoll::Dot(velocity, normal);
        if (normalSpeed < 0.0f) velocity = ragdoll::Sub(velocity, ragdoll::Mul(normal, (1.0f + g_cfg.groundRestitution) * normalSpeed));
        const ragdoll::Vec3 normalVelocity = ragdoll::Mul(normal, ragdoll::Dot(velocity, normal));
        const ragdoll::Vec3 tangentVelocity = ragdoll::Sub(velocity, normalVelocity);
        velocity = ragdoll::Sub(velocity, ragdoll::Mul(tangentVelocity, g_cfg.groundFriction));
        particle.previous = ragdoll::Sub(particle.position, velocity);
    }
}

static void UpdateRagdoll(CPed* ped) {
    RagdollContext* context = FindContext(ped);
    if (!context || !g_cfg.enabled) return;
    const uint32_t now = CTimer::GetTimeMS();
    if (!context->recovering && static_cast<int32_t>(now - context->expiresAt) >= 0) {
        context->recovering = true;
        context->recoveryStartedAt = now;
    }
    if (context->recovering &&
        (g_cfg.recoveryBlendMs == 0 || now - context->recoveryStartedAt >= static_cast<uint32_t>(g_cfg.recoveryBlendMs))) {
        ClearContext(ped);
        return;
    }
    // Activation radius is checked when the damage event is queued. Once a
    // ragdoll is active, keep simulating it even if the ped moves out of that
    // radius; otherwise its pose would snap back to animation mid-fall.
    if (!IsAllowedPed(ped)) {
        ClearContext(ped);
        return;
    }
    if (context->lastFrame == CTimer::m_FrameCounter) return;
    context->lastFrame = CTimer::m_FrameCounter;

    if (!context->active || context->clump != ped->m_pRwClump || context->modelIndex != ped->m_nModelIndex) {
        if (!InitializeRagdoll(ped, *context)) return;
        context->pending = false;
        context->active = true;
        context->pendingKick = true;
    }
    RpHAnimHierarchy* hierarchy = context->hierarchy;
    if (!hierarchy || hierarchy->numNodes != context->hAnimCount) return;
    RwMatrix* matrices = RpHAnimHierarchyGetMatrixArray(hierarchy);
    if (!matrices) return;
    const ragdoll::Vec3 rootNow = ToVec(matrices[context->boneIndex[0]].pos);
    ragdoll::AnchorRoot(context->solver, rootNow);

    if (context->pendingKick) {
        ragdoll::ApplyImpulse(context->solver, context->pendingDirection,
                              context->pendingPoint, context->pendingStrength,
                              context->pendingLift,
                              static_cast<float>(g_cfg.updateIntervalMs) / 1000.0f,
                              g_cfg.angularImpulse);
        context->pendingKick = false;
    }

    float frameDt = CTimer::GetTimeStepInSeconds();
    if (!std::isfinite(frameDt) || frameDt < 0.0f) frameDt = 0.0f;
    if (frameDt > 0.08f) frameDt = 0.08f;
    context->accumulator += frameDt;
    const float fixedStep = static_cast<float>(g_cfg.updateIntervalMs) / 1000.0f;
    int steps = 0;
    while (context->accumulator >= fixedStep && steps < 3) {
        ragdoll::Step(context->solver, fixedStep, g_cfg.gravity, g_cfg.damping,
                      g_cfg.solverIterations, g_cfg.jointStiffness,
                      g_cfg.groundFriction, g_cfg.groundRestitution);
        ResolveWorldContacts(*context);
        context->accumulator -= fixedStep;
        ++steps;
    }
    // Drop excess accumulated time after a hitch; never carry a permanent
    // simulation debt into subsequent frames.
    if (context->accumulator >= fixedStep)
        context->accumulator = std::fmod(context->accumulator, fixedStep);
    float poseBlend = 1.0f;
    if (context->recovering && g_cfg.recoveryBlendMs > 0) {
        const float elapsed = static_cast<float>(now - context->recoveryStartedAt);
        poseBlend = 1.0f - elapsed / static_cast<float>(g_cfg.recoveryBlendMs);
        poseBlend = poseBlend < 0.0f ? 0.0f : (poseBlend > 1.0f ? 1.0f : poseBlend);
    }
    ApplyRagdollPose(*context, poseBlend);
}


} // namespace

ON_MOD_LOAD() {
    LoadConfig();
    if (!aml) {
        LOGW("AML interface tidak tersedia");
        return;
    }

    // Render-before runs after the game's pose update and immediately before skinning/draw.
    // Writing here prevents the same frame's animation update from overwriting the ragdoll pose.
    Events::pedRenderEvent.before += [](CPed* ped) {
        UpdateRagdoll(ped);
    };
    Events::pedDamageResponseEvent.after += [](CPedDamageResponseCalculator* calculator, CPed* ped,
                                                CPedDamageResponse& response, bool) {
        QueueImpact(calculator, ped, response);
    };
    Events::pedDtorEvent.after += [](CPed* ped) {
        ClearContext(ped);
    };

    LOGI("event hooks ready; articulated solver %d slots, %dms interval, %d iterations, recovery=%dms",
         g_cfg.maxActivePeds, g_cfg.updateIntervalMs, g_cfg.solverIterations, g_cfg.recoveryBlendMs);
}
