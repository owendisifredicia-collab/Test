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
#include "ragdoll_hanim.h"
#include "ragdoll_anatomy.h"
#include "diagnostics.h"
#include "jolt_runtime.h"

#include <Jolt/Physics/Ragdoll/Ragdoll.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Constraints/MotorSettings.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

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

struct Config {
    bool enabled = true;
    bool playerEnabled = true;
    bool npcEnabled = true;
    bool damageTrigger = true;
    bool vehicleImpact = true;
    bool deathTrigger = true;
    bool fallTrigger = true;
    bool fireTrigger = true;
    bool pedCollisionTrigger = true;
    bool worldCollision = true;
    int maxActivePeds = 4;
    int updateIntervalMs = 20;
    int solverIterations = 12;
    int recoveryBlendMs = 1300;
    int fireReactionIntervalMs = 720;
    int collisionDebounceMs = 350;
    bool retainBalance = true;
    bool softJointLimits = true;
    float humanMassKg = 110.0f;
    float maxBodyLinearVelocity = 34.0f;
    float maxBodyAngularVelocity = 12.0f;
    float airResistance = 0.8f;
    float jointViscousDamping = 0.85f;
    float motorFrequencyHz = 11.5f;
    float motorDamping = 0.9f;
    float relaxedPostureStrength = 1.1f;
    float spineTorque = 560.0f;
    float limbTorque = 330.0f;
    float neckTorque = 90.0f;
    float passiveJointFriction = 0.85f;
    float corpseLinearDrag = 2.0f;
    float minimumGroundNormal = 0.48f;
    float groundProbeStartHeight = 0.45f;
    float groundProbeDepth = 0.65f;
    float activationRadius = 42.0f;
    float minDamage = 7.0f;
    float collisionDamageThreshold = 3.5f;
    float gravity = 9.81f;
    float damping = 0.965f;
    float jointStiffness = 0.82f;
    float groundFriction = 0.68f;
    float groundRestitution = 0.06f;
    float impactStrength = 2.4f;
    float upwardImpulse = 0.15f;
    float angularImpulse = 0.55f;
    float rootForceMultiplier = 0.0f;
};

Config g_cfg;

struct BoneDef {
    int tag;
    int parent;
};

// GTA SA ePedBones tags in physics-body order. The parent column is reference-only;
// runtime parent links are derived from each ped DFF HAnim hierarchy.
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

constexpr float kCollisionRadii[kBoneCount] = {
    0.15f, 0.12f, 0.12f, 0.11f, 0.075f, 0.12f, 0.07f,
    0.065f, 0.075f, 0.065f, 0.055f, 0.035f,
    0.065f, 0.075f, 0.065f, 0.055f, 0.035f,
    0.09f, 0.075f, 0.055f, 0.045f,
    0.09f, 0.075f, 0.055f, 0.045f
};
constexpr float DegToRad(float degrees) { return degrees * 0.01745329251994329577f; }
// Swing half-cone limits: torso/head are kept compact, while shoulders/hips
// retain broad motion and elbows/knees are prevented from folding in every direction.
constexpr float kMaxBendDegrees[kBoneCount] = {
    180.0f, 32.0f, 28.0f, 25.0f, 35.0f, 25.0f, 18.0f,
    75.0f, 90.0f, 65.0f, 55.0f, 35.0f,
    75.0f, 90.0f, 65.0f, 55.0f, 35.0f,
    75.0f, 65.0f, 45.0f, 35.0f,
    75.0f, 65.0f, 45.0f, 35.0f
};
// Axial twist is more restricted at elbows, knees and the neck than at hips/shoulders.
constexpr float kMaxTwistDegrees[kBoneCount] = {
    180.0f, 25.0f, 25.0f, 30.0f, 25.0f, 20.0f, 15.0f,
    45.0f, 55.0f, 18.0f, 28.0f, 20.0f,
    45.0f, 55.0f, 18.0f, 28.0f, 20.0f,
    40.0f, 12.0f, 25.0f, 18.0f,
    40.0f, 12.0f, 25.0f, 18.0f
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
    bool waitForGetup = false;
    bool rootDetached = false;
    bool postureMotorsEnabled = false;
    uint32_t recoveryStartedAt = 0;
    uint32_t triggerStartedAt = 0;
    uint32_t lastFrame = UINT32_MAX;
    uint32_t lastCollisionTime = 0;
    uint32_t lastCollisionAcceptedAt = 0;
    uint32_t lastGroundLogAt = 0;
    uint32_t lastFireKickAt = 0;
    ragdoll::Vec3 rootLocalOffset{};
    ragdoll::Vec3 pendingDirection{0.0f, 0.0f, 1.0f};
    ragdoll::Vec3 pendingPoint{};
    float pendingStrength = 0.0f;
    float pendingLift = 0.0f;
    int boneIndex[kBoneCount]{};
    int boneNodeEntry[kBoneCount]{};
    int boneParent[kBoneCount]{};
    int hAnimMatrixIndex[kMaxHAnimNodes]{};
    int hAnimParent[kMaxHAnimNodes]{};
    int hAnimSubtreeEnd[kMaxHAnimNodes]{};
    int hAnimCount = 0;
    float boneLength[kBoneCount]{};
    ragdoll::Vec3 previousBodyPosition[kBoneCount]{};
    bool worldPositionValid[kBoneCount]{};
    JPH::Ref<JPH::Ragdoll> joltRagdoll{};

    ~RagdollContext() {
        if (joltRagdoll != nullptr) {
            joltRagdoll->RemoveFromPhysicsSystem();
            joltRagdoll = nullptr;
        }
    }
};

RagdollContext g_contexts[kMaxActivePeds];
bool g_loggedUnsupportedHierarchy = false;
bool g_loggedJoltStepError = false;
uint32_t g_lastJoltFrame = UINT32_MAX;
uint32_t g_nextRagdollGroup = 1;
float g_joltAccumulator = 0.0f;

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
    else if (!std::strcmp(key, "FallTrigger")) g_cfg.fallTrigger = ReadBool(value, g_cfg.fallTrigger);
    else if (!std::strcmp(key, "FireTrigger")) g_cfg.fireTrigger = ReadBool(value, g_cfg.fireTrigger);
    else if (!std::strcmp(key, "PedCollisionTrigger")) g_cfg.pedCollisionTrigger = ReadBool(value, g_cfg.pedCollisionTrigger);
    else if (!std::strcmp(key, "WorldCollision")) g_cfg.worldCollision = ReadBool(value, g_cfg.worldCollision);
    else if (!std::strcmp(key, "MaxActivePeds")) g_cfg.maxActivePeds = ReadInt(value, g_cfg.maxActivePeds, 1, kMaxActivePeds);
    else if (!std::strcmp(key, "UpdateIntervalMs")) g_cfg.updateIntervalMs = ReadInt(value, g_cfg.updateIntervalMs, 16, 66);
    else if (!std::strcmp(key, "SolverIterations")) g_cfg.solverIterations = ReadInt(value, g_cfg.solverIterations, 2, 16);
    else if (!std::strcmp(key, "RecoveryBlendMs")) g_cfg.recoveryBlendMs = ReadInt(value, g_cfg.recoveryBlendMs, 0, 4000);
    else if (!std::strcmp(key, "FireReactionIntervalMs")) g_cfg.fireReactionIntervalMs = ReadInt(value, g_cfg.fireReactionIntervalMs, 300, 2000);
    else if (!std::strcmp(key, "CollisionDebounceMs")) g_cfg.collisionDebounceMs = ReadInt(value, g_cfg.collisionDebounceMs, 100, 1500);
    else if (!std::strcmp(key, "RetainBalance")) g_cfg.retainBalance = ReadBool(value, g_cfg.retainBalance);
    else if (!std::strcmp(key, "SoftJointLimits")) g_cfg.softJointLimits = ReadBool(value, g_cfg.softJointLimits);
    else if (!std::strcmp(key, "HumanMassKg") || !std::strcmp(key, "TotalMassKilograms")) g_cfg.humanMassKg = ReadFloat(value, g_cfg.humanMassKg, 30.0f, 180.0f);
    else if (!std::strcmp(key, "MaxBodyLinearVelocity") || !std::strcmp(key, "MaximumBodySpeed")) g_cfg.maxBodyLinearVelocity = ReadFloat(value, g_cfg.maxBodyLinearVelocity, 3.0f, 60.0f);
    else if (!std::strcmp(key, "MaxBodyAngularVelocity")) g_cfg.maxBodyAngularVelocity = ReadFloat(value, g_cfg.maxBodyAngularVelocity, 2.0f, 30.0f);
    else if (!std::strcmp(key, "AirResistance")) g_cfg.airResistance = ReadFloat(value, g_cfg.airResistance, 0.0f, 8.0f);
    else if (!std::strcmp(key, "MotorFrequencyHz")) g_cfg.motorFrequencyHz = ReadFloat(value, g_cfg.motorFrequencyHz, 1.0f, 30.0f);
    else if (!std::strcmp(key, "MotorDamping")) g_cfg.motorDamping = ReadFloat(value, g_cfg.motorDamping, 0.1f, 2.0f);
    else if (!std::strcmp(key, "RelaxedPostureStrength")) g_cfg.relaxedPostureStrength = ReadFloat(value, g_cfg.relaxedPostureStrength, 0.0f, 3.0f);
    else if (!std::strcmp(key, "SpineTorque")) g_cfg.spineTorque = ReadFloat(value, g_cfg.spineTorque, 0.0f, 1500.0f);
    else if (!std::strcmp(key, "LimbTorque")) g_cfg.limbTorque = ReadFloat(value, g_cfg.limbTorque, 0.0f, 1200.0f);
    else if (!std::strcmp(key, "NeckTorque")) g_cfg.neckTorque = ReadFloat(value, g_cfg.neckTorque, 0.0f, 500.0f);
    else if (!std::strcmp(key, "PassiveJointFriction")) g_cfg.passiveJointFriction = ReadFloat(value, g_cfg.passiveJointFriction, 0.0f, 15.0f);
    else if (!std::strcmp(key, "JointViscousDamping")) g_cfg.jointViscousDamping = ReadFloat(value, g_cfg.jointViscousDamping, 0.0f, 8.0f);
    else if (!std::strcmp(key, "CorpseLinearDrag")) g_cfg.corpseLinearDrag = ReadFloat(value, g_cfg.corpseLinearDrag, 0.0f, 8.0f);
    else if (!std::strcmp(key, "MinimumStandableGroundNormal")) g_cfg.minimumGroundNormal = ReadFloat(value, g_cfg.minimumGroundNormal, 0.0f, 1.0f);
    else if (!std::strcmp(key, "ProbeStartHeight")) g_cfg.groundProbeStartHeight = ReadFloat(value, g_cfg.groundProbeStartHeight, 0.1f, 2.0f);
    else if (!std::strcmp(key, "GroundProbeDepth")) g_cfg.groundProbeDepth = ReadFloat(value, g_cfg.groundProbeDepth, 0.1f, 3.0f);
    else if (!std::strcmp(key, "ActivationRadius")) g_cfg.activationRadius = ReadFloat(value, g_cfg.activationRadius, 8.0f, 100.0f);
    else if (!std::strcmp(key, "MinDamage")) g_cfg.minDamage = ReadFloat(value, g_cfg.minDamage, 0.0f, 1000.0f);
    else if (!std::strcmp(key, "CollisionDamageThreshold")) g_cfg.collisionDamageThreshold = ReadFloat(value, g_cfg.collisionDamageThreshold, 0.1f, 20.0f);
    else if (!std::strcmp(key, "Gravity")) g_cfg.gravity = ReadFloat(value, g_cfg.gravity, 0.0f, 30.0f);
    else if (!std::strcmp(key, "Damping")) {
        g_cfg.damping = ReadFloat(value, g_cfg.damping, 0.80f, 1.0f);
        g_cfg.airResistance = 0.04f + (1.0f - g_cfg.damping) * 2.0f;
    }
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
"FallTrigger = 1\n"
"FireTrigger = 1\n"
"PedCollisionTrigger = 1\n"
"WorldCollision = 1\n"
"\n"
"[Performance]\n"
"MaxActivePeds = 4\n"
"ActivationRadius = 42.0\n"
"UpdateIntervalMs = 20\n"
"SolverIterations = 12\n"
"\n"
"[Physics]\n"
"RecoveryBlendMs = 1300\n"
"FireReactionIntervalMs = 720\n"
"CollisionDebounceMs = 350\n"
"HumanMassKg = 110.0\n"
"MaxBodyLinearVelocity = 34.0\n"
"MaxBodyAngularVelocity = 12.0\n"
"MinDamage = 7.0\n"
"CollisionDamageThreshold = 3.5\n"
"Gravity = 9.81\n"
"Damping = 0.965\n"
"JointStiffness = 0.65\n"
"GroundFriction = 0.68\n"
"GroundRestitution = 0.06\n"
"ImpactStrength = 2.4\n"
"UpwardImpulse = 0.15\n"
"AngularImpulse = 0.55\n"
"RootForceMultiplier = 0.0\n"
"\n"
"[ActiveBalance]\n"
"RetainBalance = 1\n"
"\n"
"[ActiveMotion]\n"
"AirResistance = 0.8\n"
"MotorFrequencyHz = 11.5\n"
"MotorDamping = 0.9\n"
"SoftJointLimits = 1\n"
"RelaxedPostureStrength = 1.1\n"
"SpineTorque = 560.0\n"
"LimbTorque = 330.0\n"
"NeckTorque = 90.0\n"
"JointViscousDamping = 0.85\n"
"PassiveJointFriction = 0.85\n"
"CorpseLinearDrag = 2.0\n"
"MaximumBodySpeed = 34.0\n"
"\n"
"[Recovery]\n"
"MinimumStandableGroundNormal = 0.48\n"
"\n"
"[GroundCollision]\n"
"ProbeStartHeight = 0.45\n"
"GroundProbeDepth = 0.65\n";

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

static int FindBoneEntry(RpHAnimHierarchy* hierarchy, int tag) {
    if (!hierarchy || !hierarchy->pNodeInfo) return -1;
    int found = -1;
    for (int entry = 0; entry < hierarchy->numNodes; ++entry) {
        if (hierarchy->pNodeInfo[entry].nodeID != tag) continue;
        if (found >= 0) return -2;
        found = entry;
    }
    return found;
}

static bool BuildHierarchyTree(RpHAnimHierarchy* hierarchy, RagdollContext& context) {
    if (!hierarchy || !hierarchy->pNodeInfo ||
        hierarchy->numNodes <= 0 || hierarchy->numNodes > kMaxHAnimNodes)
        return false;
    context.hAnimCount = hierarchy->numNodes;
    return ragdoll_hanim::BuildHierarchyMap(
        hierarchy->pNodeInfo, hierarchy->numNodes, kMaxHAnimNodes,
        context.hAnimMatrixIndex, context.hAnimParent, context.hAnimSubtreeEnd);
}

static JPH::Vec3 ToJoltVector(ragdoll::Vec3 v) {
    return JPH::Vec3(v.x, v.y, v.z);
}

static ragdoll::Vec3 FromJoltVector(const JPH::Vec3& v) {
    return {v.GetX(), v.GetY(), v.GetZ()};
}

static ragdoll::Vec3 FromJoltPosition(const JPH::RVec3& v) {
    return {static_cast<float>(v.GetX()), static_cast<float>(v.GetY()), static_cast<float>(v.GetZ())};
}

static JPH::RVec3 ToJoltPosition(ragdoll::Vec3 v) {
    return JPH::RVec3(v.x, v.y, v.z);
}

static JPH::Quat GetRootRotation(const RwMatrix& matrix) {
    const float yaw = std::atan2(matrix.at.x, matrix.at.y);
    return JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), yaw);
}

static bool InitializeRagdoll(CPed* ped, RagdollContext& context) {
    RpAtomic* atomic = nullptr;
    RpHAnimHierarchy* hierarchy = nullptr;
    if (!FindSkeleton(ped, atomic, hierarchy)) return false;
    RwMatrix* matrices = RpHAnimHierarchyGetMatrixArray(hierarchy);
    if (!matrices) return false;
    if (!BuildHierarchyTree(hierarchy, context)) {
        ragdoll_diag::Write("invalid HAnim node/matrix hierarchy: model=%d nodes=%d",
                            ped->m_nModelIndex, hierarchy->numNodes);
        return false;
    }
    auto &world = gta4jolt::GetWorld();
    if (!world.IsInitialized()) {
        ragdoll_diag::Write("Initializing Jolt on first ragdoll activation");
        if (!world.Initialize(g_cfg.gravity)) {
            LOGW("Jolt initialization failed");
            return false;
        }
        world.SetSolverIterations(g_cfg.solverIterations);
    }

    ragdoll::Vec3 positions[kBoneCount]{};
    bool present[kBoneCount]{};
    float floorZ = 1.0e9f;
    for (int i = 0; i < kBoneCount; ++i) {
        const int nodeEntry = FindBoneEntry(hierarchy, kBones[i].tag);
        if (nodeEntry < 0 || nodeEntry >= context.hAnimCount) {
            ragdoll_diag::Write("required or unique DFF bone tag unavailable: model=%d tag=%d",
                                ped->m_nModelIndex, kBones[i].tag);
            return false;
        }
        const int matrixIndex = context.hAnimMatrixIndex[nodeEntry];
        if (matrixIndex < 0 || matrixIndex >= hierarchy->numNodes) return false;
        context.boneNodeEntry[i] = nodeEntry;
        context.boneIndex[i] = matrixIndex;
        positions[i] = ToVec(matrices[matrixIndex].pos);
        present[i] = ragdoll::Finite(positions[i]);
        if (!present[i]) return false;
        if ((i == 20 || i == 24) && positions[i].z < floorZ)
            floorZ = positions[i].z;
    }
    if (floorZ == 1.0e9f) return false;
    if (!ragdoll_hanim::BuildBoneParentMap(
            context.boneNodeEntry, kBoneCount, context.hAnimParent,
            context.hAnimCount, context.boneParent)) {
        ragdoll_diag::Write("DFF physical bone ancestry unsupported: model=%d",
                            ped->m_nModelIndex);
        return false;
    }
    for (int i = 0; i < kBoneCount; ++i) {
        const int directParentEntry = context.hAnimParent[context.boneNodeEntry[i]];
        const int directParentTag = directParentEntry >= 0
            ? hierarchy->pNodeInfo[directParentEntry].nodeID : -1;
        const int physicalParentTag = context.boneParent[i] >= 0
            ? kBones[context.boneParent[i]].tag : -1;
        const int expectedParentTag = kBones[i].parent >= 0
            ? kBones[kBones[i].parent].tag : -1;
        ragdoll_diag::Write(
            "DFF rig map: model=%d tag=%d entry=%d matrix=%d directParentTag=%d physicalParentTag=%d expectedParentTag=%d",
            ped->m_nModelIndex, kBones[i].tag, context.boneNodeEntry[i],
            context.boneIndex[i], directParentTag, physicalParentTag, expectedParentTag);
    }

    const float entityHeading = ped->m_placement.m_fHeading;
    const CVector entityPosition = ped->GetPosition();
    const float headingCos = std::cos(entityHeading);
    const float headingSin = std::sin(entityHeading);
    const float offsetX = positions[0].x - entityPosition.x;
    const float offsetY = positions[0].y - entityPosition.y;
    context.rootLocalOffset = {
        offsetX * headingCos + offsetY * headingSin,
        -offsetX * headingSin + offsetY * headingCos,
        positions[0].z - entityPosition.z
    };
    context.rootDetached = !ped->IsAlive() ||
        ped->m_ePedState == PEDSTATE_DIE || ped->m_ePedState == PEDSTATE_DEAD;
    context.postureMotorsEnabled = false;
    context.lastCollisionTime = ped->m_nLastCollisionTime;

    // Build a true rigid-body ragdoll: each bone segment is a capsule (or
    // pelvis sphere), connected by a 3D swing/twist joint with motor control.
    JPH::Ref<JPH::Skeleton> skeleton = new JPH::Skeleton();
    if (!skeleton) return false;
    for (int i = 0; i < kBoneCount; ++i) {
        char jointName[24];
        std::snprintf(jointName, sizeof(jointName), "SA_Bone_%02d", i);
        skeleton->AddJoint(jointName, context.boneParent[i]);
    }
    skeleton->CalculateParentJointIndices();

    JPH::Ref<JPH::RagdollSettings> settings = new JPH::RagdollSettings();
    if (!settings) return false;
    settings->mSkeleton = skeleton;
    settings->mParts.resize(kBoneCount);
    JPH::Mat44 jointMatrices[kBoneCount];

    for (int i = 0; i < kBoneCount; ++i) {
        JPH::RagdollSettings::Part& part = settings->mParts[i];
        part.mMotionType = (i == 0 && !context.rootDetached)
            ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic;
        part.mObjectLayer = 0;
        part.mFriction = g_cfg.groundFriction;
        part.mRestitution = g_cfg.groundRestitution;
        const bool corpse = context.rootDetached;
        part.mLinearDamping = corpse ? g_cfg.corpseLinearDrag : g_cfg.airResistance;
        part.mAngularDamping = corpse ? g_cfg.corpseLinearDrag : g_cfg.jointViscousDamping;
        part.mMaxLinearVelocity = g_cfg.maxBodyLinearVelocity;
        part.mMaxAngularVelocity = g_cfg.maxBodyAngularVelocity;
        part.mAllowSleeping = corpse;
        part.mMotionQuality = JPH::EMotionQuality::LinearCast;
        if (ragdoll_anatomy::kSegmentMassKg[i] > 0.0f) {
            part.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            part.mMassPropertiesOverride.mMass = ragdoll_anatomy::kSegmentMassKg[i] *
                (g_cfg.humanMassKg / ragdoll_anatomy::kNominalArticulatedMassKg);
        }

        if (i == 0) {
            part.SetShape(new JPH::SphereShape(kCollisionRadii[0]));
            part.mPosition = ToJoltPosition(positions[0]);
            part.mRotation = GetRootRotation(matrices[context.boneIndex[0]]);
            jointMatrices[i] = JPH::Mat44::sRotationTranslation(
                part.mRotation, ToJoltVector(positions[i]));
            context.boneLength[0] = 0.0f;
            continue;
        }

        const int parent = context.boneParent[i];
        if (parent < 0 || !present[parent]) return false;
        const ragdoll::Vec3 segment = ragdoll::Sub(positions[i], positions[parent]);
        const float length = ragdoll::Length(segment);
        if (!std::isfinite(length) || length < 0.015f) return false;
        context.boneLength[i] = length;

        float radius = kCollisionRadii[i];
        if (radius > length * 0.30f) radius = length * 0.30f;
        const float halfHeight = length * 0.5f - radius;
        if (halfHeight > 0.005f)
            part.SetShape(new JPH::CapsuleShape(halfHeight, radius));
        else
            part.SetShape(new JPH::SphereShape(radius));

        const ragdoll::Vec3 midpoint = ragdoll::Mul(ragdoll::Add(positions[parent], positions[i]), 0.5f);
        const JPH::Vec3 direction = ToJoltVector(segment).Normalized();
        part.mPosition = ToJoltPosition(midpoint);
        part.mRotation = JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), direction);
        jointMatrices[i] = JPH::Mat44::sRotationTranslation(
            part.mRotation, ToJoltVector(midpoint));

        JPH::Ref<JPH::SwingTwistConstraintSettings> joint = new JPH::SwingTwistConstraintSettings();
        if (!joint) return false;
        joint->mSpace = JPH::EConstraintSpace::WorldSpace;
        joint->mPosition1 = ToJoltPosition(positions[parent]);
        joint->mPosition2 = ToJoltPosition(positions[parent]);
        const JPH::Vec3 planeAxis = direction.GetNormalizedPerpendicular();
        joint->mTwistAxis1 = direction;
        joint->mTwistAxis2 = direction;
        joint->mPlaneAxis1 = planeAxis;
        joint->mPlaneAxis2 = planeAxis;
        const float limitScale = g_cfg.softJointLimits ? 1.08f : 1.0f;
        const float swingLimit = DegToRad(kMaxBendDegrees[i]) * limitScale;
        joint->mNormalHalfConeAngle = swingLimit;
        joint->mPlaneHalfConeAngle = swingLimit;
        const float twistLimit = DegToRad(kMaxTwistDegrees[i]) * limitScale;
        joint->mTwistMinAngle = -twistLimit;
        joint->mTwistMaxAngle = twistLimit;
        // Active posture motors are configured but only enabled while a living
        // ped remains upright. Downed peds and corpses are fully passive.
        const float torque = i <= 2 ? g_cfg.spineTorque :
            (i <= 6 ? g_cfg.neckTorque : g_cfg.limbTorque);
        joint->mSwingMotorSettings = JPH::MotorSettings(
            g_cfg.motorFrequencyHz, g_cfg.motorDamping);
        joint->mSwingMotorSettings.SetTorqueLimit(torque * g_cfg.relaxedPostureStrength);
        joint->mTwistMotorSettings = JPH::MotorSettings(
            g_cfg.motorFrequencyHz, g_cfg.motorDamping);
        joint->mTwistMotorSettings.SetTorqueLimit(torque * g_cfg.relaxedPostureStrength);
        joint->mMaxFrictionTorque = g_cfg.passiveJointFriction * g_cfg.jointStiffness;
        part.mToParent = joint;
    }

    settings->Stabilize();
    settings->CalculateConstraintPriorities();
    settings->CalculateBodyIndexToConstraintIndex();
    // Exclude non-adjacent body pairs that already overlap in the ped's
    // starting animation pose. Without this pose-aware filter, the first
    // solver step can explosively push arms/legs away from the torso.
    settings->DisableParentChildCollisions(jointMatrices, 0.015f);

    const JPH::CollisionGroup::GroupID groupID =
        static_cast<JPH::CollisionGroup::GroupID>(g_nextRagdollGroup++);
    if (g_nextRagdollGroup == 0) g_nextRagdollGroup = 1;
    JPH::Ragdoll* created = settings->CreateRagdoll(
        groupID, 0, &gta4jolt::GetWorld().GetSystem());
    if (!created) return false;

    context.joltRagdoll = created;
    context.joltRagdoll->AddToPhysicsSystem(JPH::EActivation::Activate);
    JPH::BodyInterface& bodyInterface = gta4jolt::GetWorld().GetSystem().GetBodyInterface();
    for (int i = 1; i < kBoneCount; ++i) {
        const int constraintIndex = settings->GetConstraintIndexForBodyIndex(i);
        if (constraintIndex < 0 ||
            constraintIndex >= static_cast<int>(context.joltRagdoll->GetConstraintCount())) continue;
        auto* constraint = static_cast<JPH::SwingTwistConstraint*>(
            context.joltRagdoll->GetConstraint(constraintIndex));
        if (!constraint) continue;
        const int parent = context.boneParent[i];
        const JPH::Quat parentRotation = bodyInterface.GetRotation(
            context.joltRagdoll->GetBodyID(parent));
        const JPH::Quat childRotation = bodyInterface.GetRotation(
            context.joltRagdoll->GetBodyID(i));
        constraint->SetTargetOrientationBS(parentRotation.Inversed() * childRotation);
        constraint->SetSwingMotorState(JPH::EMotorState::Off);
        constraint->SetTwistMotorState(JPH::EMotorState::Off);
    }
    context.clump = ped->m_pRwClump;
    context.hierarchy = hierarchy;
    context.modelIndex = ped->m_nModelIndex;
    for (int i = 0; i < kBoneCount; ++i) {
        if (i == 0) {
            context.previousBodyPosition[i] = positions[i];
        } else {
            const int parent = context.boneParent[i];
            context.previousBodyPosition[i] = ragdoll::Mul(
                ragdoll::Add(positions[parent], positions[i]), 0.5f);
        }
        context.worldPositionValid[i] = true;
    }
    ragdoll_diag::Write("Jolt grounding rig ready: model=%d bones=%d joints=%d mass=%.1fkg root=%s",
         context.modelIndex, kBoneCount, static_cast<int>(context.joltRagdoll->GetConstraintCount()),
         g_cfg.humanMassKg, context.rootDetached ? "dynamic" : "kinematic");
    return true;
}
static ragdoll::Vec3 RotateVector(ragdoll::Vec3 value, ragdoll::Vec3 axis, float cosine, float sine) {
    return ragdoll::Add(ragdoll::Add(ragdoll::Mul(value, cosine), ragdoll::Mul(ragdoll::Cross(axis, value), sine)),
                        ragdoll::Mul(axis, ragdoll::Dot(axis, value) * (1.0f - cosine)));
}

static void RotateHierarchySubtree(RwMatrix* matrices, const RagdollContext& context,
                                   int rootEntry, int subtreeEndEntry,
                                   ragdoll::Vec3 pivot, ragdoll::Vec3 from, ragdoll::Vec3 to,
                                   float blend) {
    if (!(blend > 0.0001f)) return;
    blend = blend > 1.0f ? 1.0f : blend;
    const float fromLength = ragdoll::Length(from);
    const float toLength = ragdoll::Length(to);
    if (!(fromLength > 0.0001f) || !(toLength > 0.0001f)) return;
    from = ragdoll::Mul(from, 1.0f / fromLength);
    to = ragdoll::Mul(to, 1.0f / toLength);
    ragdoll::Vec3 axis = ragdoll::Cross(from, to);
    float sine = ragdoll::Length(axis);
    float cosine = ragdoll::Dot(from, to);
    if (sine < 0.0001f) {
        if (cosine > 0.0f) return;
        axis = ragdoll::Cross(from, {1.0f, 0.0f, 0.0f});
        if (ragdoll::Length(axis) < 0.0001f) axis = ragdoll::Cross(from, {0.0f, 1.0f, 0.0f});
        axis = ragdoll::Normalize(axis);
        cosine = -1.0f;
        sine = 0.0f;
    } else {
        axis = ragdoll::Mul(axis, 1.0f / sine);
    }

    const float angle = std::atan2(sine, cosine) * blend;
    cosine = std::cos(angle);
    sine = std::sin(angle);
    for (int entry = rootEntry; entry <= subtreeEndEntry; ++entry) {
        const int matrixIndex = context.hAnimMatrixIndex[entry];
        if (matrixIndex < 0 || matrixIndex >= context.hAnimCount) continue;
        RwMatrix& matrix = matrices[matrixIndex];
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

static void TranslateHierarchySubtree(RwMatrix* matrices, const RagdollContext& context,
                                      int rootEntry, int subtreeEndEntry,
                                      ragdoll::Vec3 delta) {
    if (rootEntry < 0 || subtreeEndEntry < rootEntry ||
        subtreeEndEntry >= context.hAnimCount) return;
    for (int entry = rootEntry; entry <= subtreeEndEntry; ++entry) {
        const int matrixIndex = context.hAnimMatrixIndex[entry];
        if (matrixIndex < 0 || matrixIndex >= context.hAnimCount) continue;
        const ragdoll::Vec3 position = ragdoll::Add(ToVec(matrices[matrixIndex].pos), delta);
        matrices[matrixIndex].pos = ToRw(position);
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

static void ReleaseContext(RagdollContext& context) {
    if (context.joltRagdoll != nullptr) {
        context.joltRagdoll->RemoveFromPhysicsSystem();
        context.joltRagdoll = nullptr;
    }
    context = RagdollContext{};
}

static RagdollContext* AllocateContext(CPed* ped) {
    if (RagdollContext* existing = FindContext(ped)) return existing;
    int activeCount = 0;
    RagdollContext* freeSlot = nullptr;
    for (int i = 0; i < kMaxActivePeds; ++i) {
        RagdollContext& context = g_contexts[i];
        if (context.ped && !context.active && !context.pending)
            ReleaseContext(context);
        if (context.active || context.pending) ++activeCount;
        if (!context.ped && !freeSlot) freeSlot = &context;
    }
    if (activeCount >= g_cfg.maxActivePeds || !freeSlot) return nullptr;
    *freeSlot = RagdollContext{};
    freeSlot->ped = ped;
    return freeSlot;
}
static ragdoll::Vec3 PedHitPoint(CPed* ped, ePedPieceTypes hitZone) {
    const CVector& base = ped->GetPosition();
    const CVector right = ped->GetRightDirection();
    const CVector forward = ped->GetTopDirection();
    float height = 0.82f;
    float side = 0.0f;
    float front = 0.08f;
    switch (hitZone) {
        case PED_COL_SPHERE_HEAD:
        case PED_SPHERE_HEAD: height = 1.52f; front = 0.02f; break;
        case PED_SPHERE_CHEST: height = 1.18f; front = 0.08f; break;
        case PED_COL_SPHERE_MID: height = 0.98f; front = 0.05f; break;
        case PED_SPHERE_MIDSECTION: height = 0.72f; front = 0.04f; break;
        case PED_SPHERE_UPPERARM_L: height = 1.12f; side = -0.34f; break;
        case PED_SPHERE_UPPERARM_R: height = 1.12f; side = 0.34f; break;
        case PED_SPHERE_LEG_L: height = 0.34f; side = -0.15f; break;
        case PED_SPHERE_LEG_R: height = 0.34f; side = 0.15f; break;
        case PED_COL_SPHERE_LEG: height = 0.30f; break;
        default: break;
    }
    return {
        base.x + right.x * side + forward.x * front,
        base.y + right.y * side + forward.y * front,
        base.z + height
    };
}

static void SetPendingImpact(RagdollContext& context, ragdoll::Vec3 point,
                             ragdoll::Vec3 direction, float strength, float lift,
                             uint32_t now, bool waitForGetup) {
    if (context.pendingKick && strength <= context.pendingStrength) {
        context.waitForGetup = context.waitForGetup || waitForGetup;
        return;
    }
    context.pending = !context.active;
    context.pendingKick = true;
    context.pendingPoint = point;
    context.pendingDirection = ragdoll::Normalize(direction, {0.0f, 0.0f, 1.0f});
    context.pendingStrength = strength;
    context.pendingLift = lift;
    context.triggerStartedAt = now;
    context.recovering = false;
    context.waitForGetup = context.waitForGetup || waitForGetup;
}

static void QueueImpact(CPedDamageResponseCalculator* calculator, CPed* ped,
                        const CPedDamageResponse& response) {
    if (!g_cfg.enabled || !ped || !calculator || !IsAllowedPed(ped) || !IsWithinRadius(ped)) return;
    const bool vehicleHit = calculator->m_pInflictor && calculator->m_pInflictor->IsVehicle();
    const bool jumpedVehicle = calculator->m_bJumpedOutOfMovingCar;
    const bool killed = response.m_bKilled || response.m_bInstantKill;
    const bool meleeHit = calculator->m_eWeaponUsed <= WEAPONTYPE_CANE ||
                          calculator->m_eWeaponUsed == WEAPONTYPE_ANYMELEE;
    if (killed && !g_cfg.deathTrigger) return;
    if ((vehicleHit || jumpedVehicle) && !g_cfg.vehicleImpact) return;
    if (vehicleHit && !killed) return; // Debounced physical collision path owns non-lethal vehicle impacts.
    if (!killed && !vehicleHit && !jumpedVehicle && !g_cfg.damageTrigger) return;
    if (!killed && !jumpedVehicle && meleeHit &&
        (!std::isfinite(calculator->m_fRawDamage) || calculator->m_fRawDamage < 0.5f)) return;
    if (!killed && !jumpedVehicle && !meleeHit &&
        (!std::isfinite(calculator->m_fRawDamage) || calculator->m_fRawDamage < g_cfg.minDamage)) return;

    const uint32_t now = CTimer::GetTimeMS();
    const ragdoll::Vec3 hitPoint = PedHitPoint(ped, calculator->m_eHitZone);
    ragdoll::Vec3 direction{0.0f, 0.0f, 1.0f};
    if (calculator->m_pInflictor && calculator->m_pInflictor != ped) {
        const ragdoll::Vec3 source = ToVec(calculator->m_pInflictor->GetPosition());
        direction = ragdoll::Sub(hitPoint, source);
        direction.z = direction.z * 0.35f + 0.15f;
    } else {
        const uint32_t seed = now ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ped));
        const float side = (static_cast<float>(seed % 2001u) / 1000.0f) - 1.0f;
        direction = {side, 0.35f, 0.25f};
    }

    RagdollContext* context = AllocateContext(ped);
    if (!context) return;
    const float damageScale = killed ? 1.10f : (calculator->m_fRawDamage > 0.0f ? calculator->m_fRawDamage / 22.0f : 0.5f);
    const float strength = g_cfg.impactStrength *
        (damageScale < 0.35f ? 0.35f : (damageScale > 1.20f ? 1.20f : damageScale));
    const bool waitForGetup = !ped->bIsStanding ||
        ped->m_ePedState == PEDSTATE_FALL || ped->m_ePedState == PEDSTATE_STAGGER ||
        ped->m_ePedState == PEDSTATE_ON_FIRE;
    SetPendingImpact(*context, hitPoint, direction, strength, g_cfg.upwardImpulse,
                     now, waitForGetup);
    context->lastCollisionTime = ped->m_nLastCollisionTime;

    // Let GTA's native CPhysical controller move the pelvis/root and resolve world collision.
    // The skeletal solver follows that root, so we do not replace the game's main collision system.
    const ragdoll::Vec3 impactDirection = context->pendingDirection;
    if (g_cfg.rootForceMultiplier > 0.0f) {
        constexpr float kApproxPedMass = 70.0f;
        const float forceScale = kApproxPedMass * g_cfg.rootForceMultiplier;
        CVector rootForce(impactDirection.x * context->pendingStrength * forceScale,
                          impactDirection.y * context->pendingStrength * forceScale,
                          (impactDirection.z * context->pendingStrength + context->pendingLift) * forceScale);
        const float forceLength = std::sqrt(rootForce.x * rootForce.x + rootForce.y * rootForce.y + rootForce.z * rootForce.z);
        constexpr float kMaxRootForce = 100.0f;
        if (forceLength > kMaxRootForce) {
            const float ratio = kMaxRootForce / forceLength;
            rootForce.x *= ratio;
            rootForce.y *= ratio;
            rootForce.z *= ratio;
        }
        ped->ApplyMoveForce(rootForce);
    }
}

static void QueuePhysicalCollision(CPed* ped, RagdollContext*& context, uint32_t now) {
    if ((!g_cfg.pedCollisionTrigger && !g_cfg.vehicleImpact) ||
        !ped || !IsAllowedPed(ped) || !IsWithinRadius(ped)) return;
    const uint32_t stamp = ped->m_nLastCollisionTime;
    if (stamp == 0 || (context && stamp == context->lastCollisionTime)) return;
    if (static_cast<uint32_t>(now - stamp) > 120u) {
        if (context) context->lastCollisionTime = stamp;
        return;
    }
    if (context && context->lastCollisionAcceptedAt != 0 &&
        static_cast<uint32_t>(now - context->lastCollisionAcceptedAt) <
            static_cast<uint32_t>(g_cfg.collisionDebounceMs)) {
        context->lastCollisionTime = stamp;
        return;
    }

    CEntity* source = ped->m_pDamageEntity;
    if (!source || (!source->IsPed() && !source->IsVehicle())) {
        const int collidedCount = ped->m_nNumEntitiesCollided > 6 ? 6 : ped->m_nNumEntitiesCollided;
        for (int i = 0; i < collidedCount; ++i) {
            CEntity* candidate = ped->m_apCollidedEntities[i];
            if (candidate && (candidate->IsPed() || candidate->IsVehicle())) {
                source = candidate;
                break;
            }
        }
    }
    if (!source || (!source->IsPed() && !source->IsVehicle())) {
        if (context) context->lastCollisionTime = stamp;
        return;
    }
    if ((source->IsPed() && !g_cfg.pedCollisionTrigger) ||
        (source->IsVehicle() && !g_cfg.vehicleImpact)) return;

    const float intensity = ped->m_fDamageIntensity;
    if (!std::isfinite(intensity) || intensity < g_cfg.collisionDamageThreshold) {
        if (context) context->lastCollisionTime = stamp;
        return;
    }

    const ragdoll::Vec3 pedPosition = ToVec(ped->GetPosition());
    ragdoll::Vec3 point = ToVec(ped->m_vecLastCollisionPosn);
    if (!ragdoll::Finite(point) ||
        ragdoll::Dot(ragdoll::Sub(point, pedPosition), ragdoll::Sub(point, pedPosition)) > 9.0f) {
        point = ragdoll::Add(pedPosition, {0.0f, 0.0f, 0.85f});
    }
    ragdoll::Vec3 direction = ragdoll::Sub(point, ToVec(source->GetPosition()));
    if (ragdoll::Length(direction) < 0.05f)
        direction = ToVec(ped->m_vecLastCollisionImpactVelocity);
    if (ragdoll::Length(direction) < 0.05f) direction = {0.0f, 0.0f, 1.0f};

    if (!context) context = AllocateContext(ped);
    if (!context) return;
    context->lastCollisionTime = stamp;
    context->lastCollisionAcceptedAt = now;
    const float scale = ragdoll::Clamp(std::sqrt(intensity) * 0.35f, 0.25f, 1.0f);
    SetPendingImpact(*context, point, direction, g_cfg.impactStrength * scale,
                     0.10f, now, !ped->bIsStanding || ped->m_ePedState == PEDSTATE_FALL);
    ragdoll_diag::Write("physical contact accepted: model=%d source=%s intensity=%.2f debounce=%dms",
                        ped->m_nModelIndex, source->IsPed() ? "ped" : "vehicle",
                        intensity, g_cfg.collisionDebounceMs);
}

static bool IsBurningPed(CPed* ped) {
    return ped && (ped->m_pFire != nullptr || ped->m_ePedState == PEDSTATE_ON_FIRE);
}

static bool IsDownedPed(CPed* ped) {
    if (!ped) return false;
    return ped->m_ePedState == PEDSTATE_FALL ||
           ped->m_ePedState == PEDSTATE_STAGGER ||
           ped->m_ePedState == PEDSTATE_ON_FIRE ||
           ped->m_ePedState == PEDSTATE_DIE ||
           ped->m_ePedState == PEDSTATE_DEAD;
}

static void QueueStateRagdoll(CPed* ped, RagdollContext*& context, uint32_t now) {
    if (context || !ped || !IsAllowedPed(ped) || !IsWithinRadius(ped)) return;
    const bool fall = g_cfg.fallTrigger &&
        (ped->m_ePedState == PEDSTATE_FALL ||
         (ped->m_ePedState == PEDSTATE_STAGGER && !ped->bIsStanding));
    const bool fire = g_cfg.fireTrigger && IsBurningPed(ped);
    const bool death = g_cfg.deathTrigger &&
        (ped->m_ePedState == PEDSTATE_DIE || ped->m_ePedState == PEDSTATE_DEAD);
    if (!fall && !fire && !death) return;

    context = AllocateContext(ped);
    if (!context) return;
    ragdoll::Vec3 direction = ToVec(ped->m_vecMoveSpeed);
    if (ragdoll::Length(direction) < 0.05f) {
        const uint32_t seed = now ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ped));
        const float side = static_cast<float>(seed % 2001u) / 1000.0f - 1.0f;
        direction = {side, 0.25f, 0.35f};
    }
    const ragdoll::Vec3 point = ragdoll::Add(ToVec(ped->GetPosition()), {0.0f, 0.0f, 0.86f});
    const float scale = fire ? 0.32f : (death ? 0.65f : 0.42f);
    SetPendingImpact(*context, point, direction, g_cfg.impactStrength * scale,
                     fire ? 0.35f : 0.15f, now, true);
    context->lastCollisionTime = ped->m_nLastCollisionTime;
    context->lastFireKickAt = now;
    ragdoll_diag::Write("ped state ragdoll trigger: model=%d state=%u fire=%d",
                        ped->m_nModelIndex, static_cast<unsigned>(ped->m_ePedState), fire ? 1 : 0);
}

static void QueueFireReaction(CPed* ped, RagdollContext& context, uint32_t now) {
    if (!g_cfg.fireTrigger || !IsBurningPed(ped) || context.recovering ||
        context.pendingKick ||
        now - context.lastFireKickAt < static_cast<uint32_t>(g_cfg.fireReactionIntervalMs)) return;
    context.lastFireKickAt = now;
    const uint32_t seed = now ^ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ped));
    const float x = static_cast<float>(static_cast<int>(seed % 2001u) - 1000) / 1000.0f;
    const float y = static_cast<float>(static_cast<int>((seed >> 8) % 2001u) - 1000) / 1000.0f;
    const ragdoll::Vec3 direction = ragdoll::Normalize({x, y, 0.25f});
    const ragdoll::Vec3 point = ragdoll::Add(ToVec(ped->GetPosition()), {0.0f, 0.0f, 0.85f});
    SetPendingImpact(context, point, direction, g_cfg.impactStrength * 0.22f,
                     0.25f, now, true);
    context.pending = false;
}

static void ClearContext(CPed* ped) {
    RagdollContext* context = FindContext(ped);
    if (context) ReleaseContext(*context);
}

static void ApplyRagdollPose(RagdollContext& context, float blend) {
    if (!context.joltRagdoll || !context.hierarchy ||
        context.hierarchy->numNodes != context.hAnimCount) return;
    RpHAnimHierarchy* hierarchy = context.hierarchy;
    RwMatrix* matrices = RpHAnimHierarchyGetMatrixArray(hierarchy);
    if (!matrices || (hierarchy->flags & rpHANIMHIERARCHYLOCALSPACEMATRICES)) return;

    ragdoll::Vec3 simulated[kBoneCount]{};
    JPH::BodyInterface& bodies = gta4jolt::GetWorld().GetSystem().GetBodyInterface();
    for (int i = 0; i < kBoneCount; ++i) {
        JPH::RVec3 bodyPosition;
        JPH::Quat bodyRotation;
        bodies.GetPositionAndRotation(context.joltRagdoll->GetBodyID(i), bodyPosition, bodyRotation);
        const ragdoll::Vec3 center = FromJoltPosition(bodyPosition);
        if (i == 0) {
            simulated[i] = center;
        } else {
            const JPH::Vec3 axis = bodyRotation * JPH::Vec3::sAxisY();
            const ragdoll::Vec3 direction = FromJoltVector(axis);
            simulated[i] = ragdoll::Add(center, ragdoll::Mul(direction, context.boneLength[i] * 0.5f));
        }
    }

    // Move the whole visible skeleton with the simulated pelvis first.
    // Previously only bone directions were changed: joint locations stayed
    // at the vanilla animation's old positions, which made the body look
    // detached and non-human while the physics links moved elsewhere.
    const int pelvisIndex = context.boneIndex[0];
    const int pelvisEntry = context.boneNodeEntry[0];
    if (pelvisIndex >= 0 && pelvisIndex < context.hAnimCount &&
        pelvisEntry >= 0 && pelvisEntry < context.hAnimCount && blend > 0.0001f) {
        ragdoll::Vec3 rootDelta = ragdoll::Sub(simulated[0], ToVec(matrices[pelvisIndex].pos));
        rootDelta = ragdoll::Mul(rootDelta, blend);
        for (int entry = 0; entry < context.hAnimCount; ++entry) {
            const int matrixIndex = context.hAnimMatrixIndex[entry];
            if (matrixIndex < 0 || matrixIndex >= context.hAnimCount) continue;
            matrices[matrixIndex].pos =
                ToRw(ragdoll::Add(ToVec(matrices[matrixIndex].pos), rootDelta));
        }
    }

    // Align the pelvis frame from two anatomical axes before solving
    // individual links: spine direction (up) and the left-to-right hip line.
    // This lets the pelvis roll with the torso instead of keeping the vanilla
    // standing orientation while the rest of the body falls.
    if (pelvisIndex >= 0 && pelvisIndex < context.hAnimCount) {
        const int spineIndex = context.boneIndex[1];
        const int leftHipIndex = context.boneIndex[17];
        const int rightHipIndex = context.boneIndex[21];
        const int pelvisEnd = context.hAnimSubtreeEnd[pelvisEntry];
        if (spineIndex >= 0 && leftHipIndex >= 0 && rightHipIndex >= 0 &&
            spineIndex < context.hAnimCount && leftHipIndex < context.hAnimCount &&
            rightHipIndex < context.hAnimCount) {
            const ragdoll::Vec3 pivot = ToVec(matrices[pelvisIndex].pos);
            const ragdoll::Vec3 currentUp = ragdoll::Sub(
                ToVec(matrices[spineIndex].pos), pivot);
            const ragdoll::Vec3 targetUp = ragdoll::Sub(simulated[1], simulated[0]);
            RotateHierarchySubtree(matrices, context, pelvisEntry, pelvisEnd,
                                   pivot, currentUp, targetUp, blend);

            const ragdoll::Vec3 currentSide = ragdoll::Sub(
                ToVec(matrices[rightHipIndex].pos), ToVec(matrices[leftHipIndex].pos));
            const ragdoll::Vec3 up = ragdoll::Normalize(targetUp, {0.0f, 0.0f, 1.0f});
            const ragdoll::Vec3 targetSide = ragdoll::Sub(simulated[21], simulated[17]);
            const ragdoll::Vec3 currentSidePlane = ragdoll::Sub(
                currentSide, ragdoll::Mul(up, ragdoll::Dot(currentSide, up)));
            const ragdoll::Vec3 targetSidePlane = ragdoll::Sub(
                targetSide, ragdoll::Mul(up, ragdoll::Dot(targetSide, up)));
            RotateHierarchySubtree(matrices, context, pelvisEntry, pelvisEnd,
                                   pivot, currentSidePlane, targetSidePlane, blend);
        }
    }

    // Root-to-leaf retargeting now aligns both orientation AND joint position.
    // Each child subtree is swung toward the simulated link, then translated
    // so the child joint lands on its actual Jolt position.
    for (int i = 1; i < kBoneCount; ++i) {
        const int parentBone = context.boneParent[i];
        if (parentBone < 0) continue;
        const int parentIndex = context.boneIndex[parentBone];
        const int childIndex = context.boneIndex[i];
        const int childEntry = context.boneNodeEntry[i];
        if (parentIndex < 0 || childIndex < 0 || childEntry < 0 ||
            childIndex >= context.hAnimCount || parentIndex >= context.hAnimCount ||
            childEntry >= context.hAnimCount) continue;
        const ragdoll::Vec3 pivot = ToVec(matrices[parentIndex].pos);
        const ragdoll::Vec3 from = ragdoll::Sub(ToVec(matrices[childIndex].pos), pivot);
        const ragdoll::Vec3 to = ragdoll::Sub(simulated[i], simulated[parentBone]);
        const int subtreeEnd = context.hAnimSubtreeEnd[childEntry];
        RotateHierarchySubtree(matrices, context, childEntry, subtreeEnd,
                               pivot, from, to, blend);
        const ragdoll::Vec3 childDelta = ragdoll::Mul(
            ragdoll::Sub(simulated[i], ToVec(matrices[childIndex].pos)), blend);
        TranslateHierarchySubtree(matrices, context, childEntry, subtreeEnd, childDelta);
    }
}

static void ApplyPendingJoltImpulse(RagdollContext& context) {
    if (!context.joltRagdoll || !context.pendingKick) return;
    JPH::BodyInterface& bodies = gta4jolt::GetWorld().GetSystem().GetBodyInterface();
    const JPH::Vec3 direction = ToJoltVector(context.pendingDirection).Normalized();

    // Apply the contact to the single nearest anatomical segment. The joint
    // chain propagates it; independently impulsing four limbs breaks silhouette.
    int nearest = -1;
    float nearestDistanceSq = 1.0e30f;
    for (int i = 1; i < kBoneCount; ++i) {
        const ragdoll::Vec3 position =
            FromJoltPosition(bodies.GetPosition(context.joltRagdoll->GetBodyID(i)));
        const ragdoll::Vec3 delta = ragdoll::Sub(position, context.pendingPoint);
        const float distanceSq = ragdoll::Dot(delta, delta);
        if (distanceSq < nearestDistanceSq) {
            nearestDistanceSq = distanceSq;
            nearest = i;
        }
    }

    if (nearest >= 0) {
        const JPH::BodyID bodyID = context.joltRagdoll->GetBodyID(nearest);
        const ragdoll::Vec3 center = FromJoltPosition(bodies.GetPosition(bodyID));
        const float impulseMagnitude = ragdoll::Clamp(context.pendingStrength, 0.0f, 6.0f);
        JPH::Vec3 impulse = direction * impulseMagnitude;
        impulse += JPH::Vec3(0.0f, 0.0f,
            ragdoll::Clamp(context.pendingLift, 0.0f, 1.0f) * 0.10f);
        bodies.AddImpulse(bodyID, impulse);

        // A small, capped angular impulse retains a little off-centre response
        // without applying a second large torque on top of the linear impulse.
        ragdoll::Vec3 lever = ragdoll::Sub(context.pendingPoint, center);
        const float leverLength = ragdoll::Length(lever);
        if (leverLength > 0.35f)
            lever = ragdoll::Mul(lever, 0.35f / leverLength);
        ragdoll::Vec3 angular = ragdoll::Mul(
            ragdoll::Cross(lever, FromJoltVector(impulse)),
            g_cfg.angularImpulse * 0.04f);
        const float angularLength = ragdoll::Length(angular);
        if (angularLength > 0.75f)
            angular = ragdoll::Mul(angular, 0.75f / angularLength);
        bodies.AddAngularImpulse(bodyID, ToJoltVector(angular));
    }
    context.pendingKick = false;
}

static void SetPostureMotors(RagdollContext& context, bool enabled) {
    if (!context.joltRagdoll || context.postureMotorsEnabled == enabled) return;
    const JPH::RagdollSettings* settings = context.joltRagdoll->GetRagdollSettings();
    if (!settings) return;
    for (int i = 1; i < kBoneCount; ++i) {
        const int constraintIndex = settings->GetConstraintIndexForBodyIndex(i);
        if (constraintIndex < 0 ||
            constraintIndex >= static_cast<int>(context.joltRagdoll->GetConstraintCount())) continue;
        auto* constraint = static_cast<JPH::SwingTwistConstraint*>(
            context.joltRagdoll->GetConstraint(constraintIndex));
        if (!constraint) continue;
        const JPH::EMotorState state = enabled
            ? JPH::EMotorState::Position : JPH::EMotorState::Off;
        constraint->SetSwingMotorState(state);
        constraint->SetTwistMotorState(state);
    }
    context.postureMotorsEnabled = enabled;
    ragdoll_diag::Write("posture motors %s: model=%d",
                        enabled ? "enabled" : "disabled", context.modelIndex);
}

static void SyncAllJoltRoots(float frameDt) {
    if (!(frameDt > 0.0f)) return;
    JPH::BodyInterface& bodies = gta4jolt::GetWorld().GetSystem().GetBodyInterface();
    for (int i = 0; i < kMaxActivePeds; ++i) {
        RagdollContext& context = g_contexts[i];
        if (!context.active || context.rootDetached || !context.ped || !context.joltRagdoll ||
            context.clump != context.ped->m_pRwClump ||
            context.modelIndex != context.ped->m_nModelIndex ||
            !context.hierarchy) continue;
        const CVector& entityPosition = context.ped->GetPosition();
        const float heading = context.ped->m_placement.m_fHeading;
        const float c = std::cos(heading);
        const float s = std::sin(heading);
        const ragdoll::Vec3 local = context.rootLocalOffset;
        const ragdoll::Vec3 rootPosition = {
            entityPosition.x + local.x * c - local.y * s,
            entityPosition.y + local.x * s + local.y * c,
            entityPosition.z + local.z
        };
        const JPH::Quat rootRotation = JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), heading);
        bodies.MoveKinematic(context.joltRagdoll->GetBodyID(0),
                             ToJoltPosition(rootPosition), rootRotation, frameDt);
    }
}

static void ResolveJoltWorldContacts(RagdollContext& context, float fixedStep) {
    if (!g_cfg.worldCollision || !context.joltRagdoll) return;
    JPH::BodyInterface& bodies = gta4jolt::GetWorld().GetSystem().GetBodyInterface();
    const int firstBody = context.rootDetached ? 0 : 1;
    const int bodyCount = kBoneCount - firstBody;
    int supportHits = 0;
    int correctedBodies = 0;
    CEntity*& previousIgnore = CWorld::pIgnoreEntity();
    CEntity* savedIgnore = previousIgnore;
    previousIgnore = context.ped;

    for (int i = firstBody; i < kBoneCount; ++i) {
        const JPH::BodyID bodyID = context.joltRagdoll->GetBodyID(i);
        JPH::RVec3 positionJolt;
        JPH::Quat rotation;
        bodies.GetPositionAndRotation(bodyID, positionJolt, rotation);
        ragdoll::Vec3 position = FromJoltPosition(positionJolt);
        const ragdoll::Vec3 start = context.worldPositionValid[i]
            ? context.previousBodyPosition[i] : position;
        const float radius = kCollisionRadii[i];
        ragdoll::Vec3 bestNormal{0.0f, 0.0f, 1.0f};
        float bestPenetration = 0.0f;

        // First sweep the link center to catch walls and objects crossed between ticks.
        const ragdoll::Vec3 travel = ragdoll::Sub(position, start);
        if (ragdoll::Dot(travel, travel) >= 0.000025f) {
            CVector lineStart(start.x, start.y, start.z);
            CVector lineEnd(position.x, position.y, position.z);
            CColPoint contact{};
            CEntity* hitEntity = nullptr;
            if (CWorld::ProcessLineOfSight(lineStart, lineEnd, contact, hitEntity,
                    true, true, true, true, false, false, false, false)) {
                ragdoll::Vec3 normal = ragdoll::Normalize(ToVec(contact.GetNormal()));
                const ragdoll::Vec3 surfacePoint = ToVec(contact.GetPosition());
                const float distance = ragdoll::Dot(ragdoll::Sub(position, surfacePoint), normal);
                const float penetration = radius - distance;
                if (penetration > bestPenetration) {
                    bestPenetration = penetration;
                    bestNormal = normal;
                }
            }
        }

        // A capsule touches the floor at its ends, not necessarily at its midpoint.
        // Probe the two spherical caps and center along the capsule's local Y axis.
        const JPH::Vec3 joltAxis = rotation * JPH::Vec3::sAxisY();
        const ragdoll::Vec3 axis = ragdoll::Normalize(FromJoltVector(joltAxis),
                                                      {0.0f, 0.0f, 1.0f});
        const float halfHeight = i == 0 ? 0.0f :
            std::fmax(0.0f, context.boneLength[i] * 0.5f - radius);
        constexpr float kSampleOffsets[3] = {-1.0f, 0.0f, 1.0f};
        const int sampleCount = i == 0 ? 1 : 3;
        for (int sample = 0; sample < sampleCount; ++sample) {
            const float offset = sampleCount == 1 ? 0.0f :
                kSampleOffsets[sample] * halfHeight;
            const ragdoll::Vec3 samplePoint = ragdoll::Add(
                position, ragdoll::Mul(axis, offset));
            CVector probeStart(samplePoint.x, samplePoint.y,
                               samplePoint.z + g_cfg.groundProbeStartHeight);
            CVector probeEnd(samplePoint.x, samplePoint.y,
                             samplePoint.z - radius - g_cfg.groundProbeDepth);
            CColPoint contact{};
            CEntity* hitEntity = nullptr;
            if (!CWorld::ProcessLineOfSight(probeStart, probeEnd, contact, hitEntity,
                    true, true, true, true, false, false, false, false)) continue;

            const ragdoll::Vec3 normal = ragdoll::Normalize(ToVec(contact.GetNormal()));
            // Vertical support probes should only accept walkable ground/surfaces.
            if (normal.z < g_cfg.minimumGroundNormal) continue;
            ++supportHits;
            const ragdoll::Vec3 surfacePoint = ToVec(contact.GetPosition());
            const float signedDistance = ragdoll::Dot(
                ragdoll::Sub(samplePoint, surfacePoint), normal);
            const float penetration = radius - signedDistance;
            if (penetration > bestPenetration) {
                bestPenetration = penetration;
                bestNormal = normal;
            }
        }

        if (bestPenetration > 0.0f) {
            if (bestPenetration > 0.005f) ++correctedBodies;
            position = ragdoll::Add(position,
                ragdoll::Mul(bestNormal, bestPenetration));
            bodies.SetPositionAndRotation(bodyID, ToJoltPosition(position), rotation,
                                           JPH::EActivation::Activate);

            ragdoll::Vec3 velocity = FromJoltVector(bodies.GetLinearVelocity(bodyID));
            const float normalSpeed = ragdoll::Dot(velocity, bestNormal);
            if (normalSpeed < 0.0f) {
                velocity = ragdoll::Sub(velocity,
                    ragdoll::Mul(bestNormal,
                        (1.0f + g_cfg.groundRestitution) * normalSpeed));
            }
            const ragdoll::Vec3 normalVelocity = ragdoll::Mul(bestNormal,
                ragdoll::Dot(velocity, bestNormal));
            const ragdoll::Vec3 tangentVelocity = ragdoll::Sub(velocity, normalVelocity);
            const float frictionStep = ragdoll::Clamp(
                g_cfg.groundFriction * fixedStep * 2.0f, 0.0f, 0.95f);
            velocity = ragdoll::Sub(velocity,
                ragdoll::Mul(tangentVelocity, frictionStep));
            bodies.SetLinearVelocity(bodyID, ToJoltVector(velocity));
        }

        context.previousBodyPosition[i] = position;
        context.worldPositionValid[i] = true;
    }
    previousIgnore = savedIgnore;

    const uint32_t now = CTimer::GetTimeMS();
    if (static_cast<uint32_t>(now - context.lastGroundLogAt) >= 1000u) {
        const ragdoll::Vec3 rootPosition =
            FromJoltPosition(bodies.GetPosition(context.joltRagdoll->GetBodyID(0)));
        ragdoll_diag::Write(
            "ground audit: model=%d root=%s rootZ=%.3f supports=%d corrected=%d bodies=%d",
            context.modelIndex, context.rootDetached ? "dynamic" : "kinematic",
            rootPosition.z, supportHits, correctedBodies, bodyCount);
        context.lastGroundLogAt = now;
    }
}

static void UpdateJoltWorldForFrame(float frameDt) {
    if (g_lastJoltFrame == CTimer::m_FrameCounter) return;
    g_lastJoltFrame = CTimer::m_FrameCounter;
    if (!std::isfinite(frameDt) || frameDt < 0.0f) frameDt = 0.0f;
    if (frameDt > 0.08f) frameDt = 0.08f;
    gta4jolt::GetWorld().SetGravity(g_cfg.gravity);
    SyncAllJoltRoots(frameDt);

    g_joltAccumulator += frameDt;
    const float fixedStep = static_cast<float>(g_cfg.updateIntervalMs) / 1000.0f;
    int steps = 0;
    while (g_joltAccumulator >= fixedStep && steps < 3) {
        if (!gta4jolt::GetWorld().Step(fixedStep)) {
            if (!g_loggedJoltStepError) {
                LOGW("Jolt physics update returned an error; current frame skipped");
                g_loggedJoltStepError = true;
            }
            break;
        }
        for (int i = 0; i < kMaxActivePeds; ++i) {
            RagdollContext& context = g_contexts[i];
            if (context.active && context.joltRagdoll)
                ResolveJoltWorldContacts(context, fixedStep);
        }
        g_joltAccumulator -= fixedStep;
        ++steps;
    }
    if (g_joltAccumulator >= fixedStep)
        g_joltAccumulator = std::fmod(g_joltAccumulator, fixedStep);
}
static void UpdateRagdoll(CPed* ped) {
    if (!ped || !g_cfg.enabled) return;
    const uint32_t now = CTimer::GetTimeMS();
    if (!IsAllowedPed(ped)) {
        ClearContext(ped);
        return;
    }

    RagdollContext* context = FindContext(ped);
    QueuePhysicalCollision(ped, context, now);
    QueueStateRagdoll(ped, context, now);
    if (!context) return;

    if (context->lastFrame == CTimer::m_FrameCounter) return;
    context->lastFrame = CTimer::m_FrameCounter;

    if (!context->active || context->clump != ped->m_pRwClump ||
        context->modelIndex != ped->m_nModelIndex) {
        if (context->joltRagdoll) ReleaseContext(*context);
        if (!InitializeRagdoll(ped, *context)) return;
        context->pending = false;
        context->active = true;
        context->pendingKick = true;
    }

    // A corpse must not remain attached to the native upright CPed root.
    // The root body was created with real mass properties so it can be detached safely.
    if (!context->rootDetached && !ped->IsAlive()) {
        JPH::BodyInterface& bodies = gta4jolt::GetWorld().GetSystem().GetBodyInterface();
        bodies.SetMotionType(context->joltRagdoll->GetBodyID(0),
                             JPH::EMotionType::Dynamic, JPH::EActivation::Activate);
        context->rootDetached = true;
        SetPostureMotors(*context, false);
        ragdoll_diag::Write("corpse root detached from CPed: model=%d", context->modelIndex);
    }

    // Living upright peds use low-level posture motors to resist collapse.
    // Motors are disabled as soon as the ped becomes downed, or whenever dead.
    if (IsDownedPed(ped)) context->waitForGetup = true;
    const bool retainBalance = g_cfg.retainBalance && !context->rootDetached &&
        ped->IsAlive() && ped->bIsStanding && !IsDownedPed(ped) && !context->recovering;
    SetPostureMotors(*context, retainBalance);
    if (!context->recovering && ped->IsAlive()) {
        const bool getupStarted = ped->m_ePedState == PEDSTATE_GETUP;
        const bool standingAgain = !context->waitForGetup && ped->bIsStanding &&
            !IsDownedPed(ped) && now - context->triggerStartedAt >= 650u;
        const bool fireEndedAndStanding = context->waitForGetup &&
            !IsBurningPed(ped) && ped->bIsStanding && !IsDownedPed(ped) &&
            now - context->triggerStartedAt >= 900u;
        if (getupStarted || standingAgain || fireEndedAndStanding) {
            context->recovering = true;
            context->recoveryStartedAt = now;
            ragdoll_diag::Write("ragdoll recovery handoff: model=%d state=%u",
                                ped->m_nModelIndex, static_cast<unsigned>(ped->m_ePedState));
        }
    }

    if (context->recovering &&
        (g_cfg.recoveryBlendMs == 0 ||
         now - context->recoveryStartedAt >= static_cast<uint32_t>(g_cfg.recoveryBlendMs))) {
        ClearContext(ped);
        return;
    }

    QueueFireReaction(ped, *context, now);

    RpHAnimHierarchy* hierarchy = context->hierarchy;
    if (!hierarchy || hierarchy->numNodes != context->hAnimCount) return;
    RwMatrix* matrices = RpHAnimHierarchyGetMatrixArray(hierarchy);
    if (!matrices) return;

    if (context->pendingKick)
        ApplyPendingJoltImpulse(*context);

    float frameDt = CTimer::GetTimeStepInSeconds();
    if (!std::isfinite(frameDt) || frameDt < 0.0f) frameDt = 0.0f;
    if (frameDt > 0.08f) frameDt = 0.08f;
    UpdateJoltWorldForFrame(frameDt);

    float poseBlend = 1.0f;
    if (context->recovering && g_cfg.recoveryBlendMs > 0) {
        const float elapsed = static_cast<float>(now - context->recoveryStartedAt);
        float t = elapsed / static_cast<float>(g_cfg.recoveryBlendMs);
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        const float eased = t * t * (3.0f - 2.0f * t);
        poseBlend = 1.0f - eased;
    }
    ApplyRagdollPose(*context, poseBlend);
}

} // namespace

ON_MOD_LOAD() {
    if (aml) ragdoll_diag::Init(aml->GetAndroidDataPath());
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

    LOGI("event hooks ready; Jolt articulated ragdoll %d slots, %dms step, recovery=%dms",
         g_cfg.maxActivePeds, g_cfg.updateIntervalMs, g_cfg.recoveryBlendMs);
}
