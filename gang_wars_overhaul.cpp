#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/other/GangWars.h>
#include <aml-psdk/game_sa/engine/Zones.h>
#include <aml-psdk/game_sa/engine/Radar.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <aml-psdk/game_sa/entity/PlayerPed.h>
#include <aml-psdk/game_sa/other/Pools.h>
#include <aml-psdk/game_sa/engine/Streaming.h>
#include <aml-psdk/game_sa/ai/tasks/Task.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <new>

MYMOD(net.owen.gangwarsoverhaul, GangWarsOverhaul, 0.5.4, Owen)

struct CPopulationSpawnShim {
    DECL_FASTCALL_SIMPLE(AddPed, _ZN11CPopulation6AddPedE8ePedTypejRK7CVectorb,
        CPed*, i32 pedType, u32 modelIndex, CVector const& posn, bool makeWander);
};

struct CPedWeaponShim {
    using ThisClass = CPedWeaponShim;
    DECL_THISCALL_HEAD(GiveWeapon, _ZN4CPed10GiveWeaponE11eWeaponTypejb,
        i32, eWeaponType weaponType, u32 ammo, bool makeCurrent)
    DECL_THISCALL_TAIL(GiveWeapon, weaponType, ammo, makeCurrent)

    DECL_THISCALL_HEAD(SetCurrentWeapon, _ZN4CPed16SetCurrentWeaponE11eWeaponType,
        void, eWeaponType weaponType)
    DECL_THISCALL_TAIL(SetCurrentWeapon, weaponType)
};

struct CTaskComplexKillPedOnFoot {
    using ThisClass = CTaskComplexKillPedOnFoot;
    DECL_CTORCALL_ARG_HEAD(CTaskComplexKillPedOnFoot, _ZN25CTaskComplexKillPedOnFootC2EP4CPedijjji,
        CPed* target, i32 time, u32 duckingConditions, u32 timeToDuck, u32 duckChance, i32 competence)
    DECL_CTORCALL_ARG_TAIL(target, time, duckingConditions, timeToDuck, duckChance, competence)
};

namespace {
    Config* g_config = nullptr;

    bool g_enabled = true;
    bool g_autonomousRivalAttacks = true;
    bool g_enableNativeGangWars = true;
    float g_warDifficulty = 1.0f;
    float g_maxZoneDistance = 10.0f;
    int g_minEnemyStrength = 20;
    int g_minGroveStrength = 16;
    uint32_t g_invasionIntervalMs = 300000;
    uint32_t g_lastInvasionCheck = 0;
    bool g_activationLogged = false;
    bool g_hookInstalled = false;
    int g_lastCandidateCount = 0;
    bool g_debugGangStrength = true;
    uint32_t g_strengthDebugIntervalMs = 30000;
    uint32_t g_lastStrengthDebug = 0;
    bool g_offscreenSimulationEnabled = true;
    uint32_t g_offscreenSimulationIntervalMs = 300000;
    uint32_t g_lastOffscreenSimulation = 0;
    int g_offscreenPressurePoints = 1;
    int g_enemyAttackStrengthPerTick = 5;
    int g_offscreenMaxZonesPerTick = 1;
    float g_offscreenPlayerSafeDistance = 250.0f;
    int g_offscreenCursor = 0;
    bool g_groveOffensiveSimulationEnabled = true;
    int g_groveOffensivePressurePoints = 1;
    int g_groveOffensiveMaxZonesPerTick = 1;
    int g_groveAttackStrengthPerTick = 5;
    int g_groveOffensiveCursor = 0;
    uint32_t g_groveOffensiveIntervalMs = 60000;
    uint32_t g_lastGroveOffensiveSimulation = 0;
    bool g_groveAttackPending = false;
    CZone* g_grovePendingZone = nullptr;
    CZoneInfo* g_grovePendingInfo = nullptr;
    uint32_t g_lastGroveAttackStartAttempt = 0;
    bool g_groveBattleInProgress = false;
    CZone* g_groveBattleZone = nullptr;
    CZoneInfo* g_groveBattleInfo = nullptr;
    int g_groveBattleInitialStrength = 0;
    int g_groveAttackFailedStrengthBonus = 15;
    int g_groveAttackPedCount = 20;
    int g_groveAttackBackupCount = 3;
    int g_groveBattleBackupSpawned = 0;
    int g_groveBattleEnemyGang1 = -1;
    int g_groveBattleEnemyGang2 = -1;
    int g_groveBattleInitialEnemyPedCount = 0;
    int g_groveBattlePedRefs[80]{};
    int g_groveBattleTargetRefs[80]{};
    int g_groveBattlePedCount = 0;
    uint32_t g_lastGroveSquadSpawnAttempt = 0;
    uint32_t g_groveTaskRepairIntervalMs = 2000;
    uint32_t g_lastGroveTaskRepairTime = 0;
    bool g_allowAutonomousTargetPick = false;
    int g_groveAttackBlip = -1;
    CZone* g_groveAttackMarkedZone = nullptr;
    uint32_t g_groveAttackMarkerStartTime = 0;
    uint32_t g_groveAttackMarkerDurationMs = 300000;
    bool g_defenseTimeoutEnabled = true;
    uint32_t g_defenseTimeoutMs = 300000;
    float g_defenseArrivalRadius = 120.0f;
    uint32_t g_defenseWarStartTime = 0;
    CZoneInfo* g_defenseTrackedZone = nullptr;
    bool g_defensePlayerArrived = false;

    struct InvasionCandidate {
        CZone* groveZone;
        CZoneInfo* groveInfo;
        int enemyGang;
        int score;
    };

    void LoadSettings() {
        if (!g_config) return;
        g_enabled = g_config->GetBool("enabled", true);
        g_autonomousRivalAttacks = g_config->GetBool("autonomous_rival_attacks", true);
        g_enableNativeGangWars = g_config->GetBool("enable_native_gang_wars", true);
        g_warDifficulty = std::clamp(g_config->GetFloat("war_difficulty", 1.0f), 0.1f, 5.0f);
        g_maxZoneDistance = std::clamp(g_config->GetFloat("max_zone_distance", 10.0f), 1.0f, 50.0f);
        g_minEnemyStrength = std::clamp(g_config->GetInt("min_enemy_strength", 20), 1, 100);
        g_minGroveStrength = std::clamp(g_config->GetInt("min_grove_strength", 16), 1, 100);
        g_debugGangStrength = g_config->GetBool("debug_gang_strength", true);
        const int debugSeconds = std::clamp(g_config->GetInt("gang_strength_debug_interval_seconds", 30), 5, 600);
        g_strengthDebugIntervalMs = static_cast<uint32_t>(debugSeconds) * 1000u;
        g_offscreenSimulationEnabled = g_config->GetBool("offscreen_simulation_enabled", true);
        const int offscreenMinutes = std::clamp(g_config->GetInt("offscreen_simulation_interval_minutes", 5), 1, 240);
        g_offscreenSimulationIntervalMs = static_cast<uint32_t>(offscreenMinutes) * 60u * 1000u;
        g_offscreenPressurePoints = std::clamp(g_config->GetInt("offscreen_pressure_points", 1), 1, 20);
        g_enemyAttackStrengthPerTick = std::clamp(g_config->GetInt("enemy_attack_strength_per_tick", g_offscreenPressurePoints), 1, 50);
        g_offscreenMaxZonesPerTick = std::clamp(g_config->GetInt("offscreen_max_zones_per_tick", 1), 1, 10);
        g_offscreenPlayerSafeDistance = std::clamp(g_config->GetFloat("offscreen_player_safe_distance", 250.0f), 0.0f, 5000.0f);
        g_groveOffensiveSimulationEnabled = g_config->GetBool("grove_offensive_simulation_enabled", true);
        g_groveOffensivePressurePoints = std::clamp(g_config->GetInt("grove_offensive_pressure_points", 1), 1, 20);
        g_groveOffensiveMaxZonesPerTick = std::clamp(g_config->GetInt("grove_offensive_max_zones_per_tick", 1), 1, 10);
        g_groveAttackStrengthPerTick = std::clamp(g_config->GetInt("grove_attack_strength_per_tick", 5), 1, 50);
        const int groveOffensiveMinutes = std::clamp(g_config->GetInt("grove_offensive_interval_minutes", 1), 1, 240);
        g_groveAttackFailedStrengthBonus = std::clamp(g_config->GetInt("grove_attack_failed_strength_bonus", 15), 1, 100);
        g_groveAttackPedCount = std::clamp(g_config->GetInt("grove_attack_ped_count", 20), 20, 40);
        g_groveAttackBackupCount = std::clamp(g_config->GetInt("grove_attack_backup_count", 3), 0, 10);
        const int groveTaskRepairSeconds = std::clamp(g_config->GetInt("grove_attack_task_repair_interval_seconds", 2), 1, 5);
        g_groveTaskRepairIntervalMs = static_cast<uint32_t>(groveTaskRepairSeconds) * 1000u;
        g_groveOffensiveIntervalMs = static_cast<uint32_t>(groveOffensiveMinutes) * 60u * 1000u;
        const int markerMinutes = std::clamp(g_config->GetInt("grove_attack_marker_duration_minutes", 5), 1, 60);
        g_groveAttackMarkerDurationMs = static_cast<uint32_t>(markerMinutes) * 60u * 1000u;
        g_defenseTimeoutEnabled = g_config->GetBool("defense_timeout_enabled", true);
        const int defenseMinutes = std::clamp(g_config->GetInt("defense_timeout_minutes", 5), 1, 60);
        g_defenseTimeoutMs = static_cast<uint32_t>(defenseMinutes) * 60u * 1000u;
        g_defenseArrivalRadius = std::clamp(g_config->GetFloat("defense_arrival_radius", 120.0f), 30.0f, 500.0f);
        const int intervalMinutes = std::clamp(g_config->GetInt("invasion_interval_minutes", 5), 1, 240);
        g_invasionIntervalMs = static_cast<uint32_t>(intervalMinutes) * 60u * 1000u;
    }

    bool SelectAutonomousInvasionTarget() {
        const int zoneCount = std::clamp((int)CTheZones::TotalNumberOfNavigationZones, 0, 512);
        const int infoCount = std::clamp((int)CTheZones::TotalNumberOfInfoZones, 0, 512);
        if (zoneCount <= 1 || infoCount <= 1) return false;

        InvasionCandidate candidates[512]{};
        int candidateCount = 0;
        int enemyZoneCount = 0;
        int groveZoneCount = 0;
        int adjacentPairCount = 0;
        const CVector playerPos = FindPlayerCoors(0);

        for (int enemyIndex = 1; enemyIndex < zoneCount; ++enemyIndex) {
            CZone* enemyZone = &CTheZones::NavigationZoneArray[enemyIndex];
            const int enemyInfoIndex = enemyZone->m_nZoneExtraIndexInfo;
            if (enemyInfoIndex <= 0 || enemyInfoIndex >= infoCount) continue;
            CZoneInfo* enemyInfo = &CTheZones::ZoneInfoArray[enemyInfoIndex];
            const int ballas = enemyInfo->m_nGangDensity[0];
            const int vagos = enemyInfo->m_nGangDensity[2];
            const int enemyStrength = ballas + vagos;
            if (enemyStrength < g_minEnemyStrength) continue;
            ++enemyZoneCount;

            for (int groveIndex = 1; groveIndex < zoneCount; ++groveIndex) {
                if (groveIndex == enemyIndex) continue;
                CZone* groveZone = &CTheZones::NavigationZoneArray[groveIndex];
                const int groveInfoIndex = groveZone->m_nZoneExtraIndexInfo;
                if (groveInfoIndex <= 0 || groveInfoIndex >= infoCount) continue;
                CZoneInfo* groveInfo = &CTheZones::ZoneInfoArray[groveInfoIndex];
                const int groveStrength = groveInfo->m_nGangDensity[1];
                if (groveStrength < g_minGroveStrength) continue;
                ++groveZoneCount;

                if (groveZone->m_fX1 <= 2500 && groveZone->m_fX2 >= 2500 &&
                    groveZone->m_fY1 <= -1666 && groveZone->m_fY2 >= -1666) continue;
                if (CTheZones::Calc2DDistanceBetween2Zones(enemyZone, groveZone) >= g_maxZoneDistance) continue;
                ++adjacentPairCount;
                const float targetX = ((float)groveZone->m_fX1 + (float)groveZone->m_fX2) * 0.5f;
                const float targetY = ((float)groveZone->m_fY1 + (float)groveZone->m_fY2) * 0.5f;
                const float dx = targetX - playerPos.x;
                const float dy = targetY - playerPos.y;
                if ((dx * dx + dy * dy) <= 3600.0f) continue;
                if (candidateCount >= 512) break;

                candidates[candidateCount++] = {
                    groveZone, groveInfo, ballas >= vagos ? 0 : 2, enemyStrength + groveStrength
                };
            }
        }

        g_lastCandidateCount = candidateCount;
        if (candidateCount == 0) {
            logger->Info("Target scan: enemy zones=%d, Grove zones=%d, adjacent pairs=%d; none passed the player-distance/zone filters.", enemyZoneCount, groveZoneCount, adjacentPairCount);
            return false;
        }
        const int selected = (int)((CTimer::GetTimeInMS() / 1000u) % (uint32_t)candidateCount);
        const InvasionCandidate& target = candidates[selected];
        CGangWars::pZoneToFightOver = target.groveZone;
        CGangWars::pZoneInfoToFightOver = target.groveInfo;
        CGangWars::Gang1 = target.enemyGang;
        CGangWars::PointOfAttack.x = ((float)target.groveZone->m_fX1 + (float)target.groveZone->m_fX2) * 0.5f;
        CGangWars::PointOfAttack.y = ((float)target.groveZone->m_fY1 + (float)target.groveZone->m_fY2) * 0.5f;
        CGangWars::PointOfAttack.z = 10.0f;
        return true;
    }

    bool IsNativeGangWarBusy() {
        return CGangWars::State() != 0 || CGangWars::State2 != 0;
    }

    bool HookOf_PickZoneToAttack() {
        if (!g_enabled || !g_autonomousRivalAttacks) return false;
        // During an active battle, preserve the native target instead of selecting another territory.
        // The scheduled invasion call below is explicitly allowed to select a new target.
        if (!g_allowAutonomousTargetPick && (IsNativeGangWarBusy() || g_groveBattleInProgress)) {
            return CGangWars::pZoneInfoToFightOver != nullptr;
        }
        return SelectAutonomousInvasionTarget();
    }

    void LogGangStrengthSnapshot() {
        if (!g_debugGangStrength) return;
        const uint32_t now = CTimer::GetTimeInMS();
        if (static_cast<uint32_t>(now - g_lastStrengthDebug) < g_strengthDebugIntervalMs) return;
        g_lastStrengthDebug = now;

        const int zoneCount = std::clamp((int)CTheZones::TotalNumberOfNavigationZones, 0, 512);
        const int infoCount = std::clamp((int)CTheZones::TotalNumberOfInfoZones, 0, 512);
        int logged = 0;
        logger->Info("=== Gang strength snapshot: gang-density slots 0..9; values are zone density, not visible ped counts ===");
        for (int i = 0; i < zoneCount; ++i) {
            CZone* zone = &CTheZones::NavigationZoneArray[i];
            const int infoIndex = zone->m_nZoneExtraIndexInfo;
            if (infoIndex <= 0 || infoIndex >= infoCount) continue;
            CZoneInfo* info = &CTheZones::ZoneInfoArray[infoIndex];
            bool hasDensity = false;
            for (int gang = 0; gang < 10; ++gang) {
                if (info->m_nGangDensity[gang] != 0) { hasDensity = true; break; }
            }
            if (!hasDensity) continue;
            logger->Info("Zone %.8s | density[0..9]=%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
                zone->m_szLabel,
                info->m_nGangDensity[0], info->m_nGangDensity[1],
                info->m_nGangDensity[2], info->m_nGangDensity[3],
                info->m_nGangDensity[4], info->m_nGangDensity[5],
                info->m_nGangDensity[6], info->m_nGangDensity[7],
                info->m_nGangDensity[8], info->m_nGangDensity[9]);
            ++logged;
        }
        logger->Info("=== Gang strength snapshot complete: %d zones logged ===", logged);
    }

    void ProcessOffscreenTerritoryPressure() {
        if (!g_offscreenSimulationEnabled || IsNativeGangWarBusy() || g_groveBattleInProgress) return;
        const uint32_t now = CTimer::GetTimeInMS();
        if (static_cast<uint32_t>(now - g_lastOffscreenSimulation) < g_offscreenSimulationIntervalMs) return;
        g_lastOffscreenSimulation = now;

        const int zoneCount = std::clamp((int)CTheZones::TotalNumberOfNavigationZones, 0, 512);
        const int infoCount = std::clamp((int)CTheZones::TotalNumberOfInfoZones, 0, 512);
        if (zoneCount <= 1 || infoCount <= 1) return;

        const CVector playerPos = FindPlayerCoors(0);
        const float safeDistanceSq = g_offscreenPlayerSafeDistance * g_offscreenPlayerSafeDistance;
        CZoneInfo* processed[512]{};
        int processedCount = 0;
        int affected = 0;
        bool colorsNeedRefresh = false;

        for (int step = 0; step < zoneCount && affected < g_offscreenMaxZonesPerTick; ++step) {
            const int groveIndex = 1 + ((g_offscreenCursor + step) % (zoneCount - 1));
            CZone* groveZone = &CTheZones::NavigationZoneArray[groveIndex];
            const int groveInfoIndex = groveZone->m_nZoneExtraIndexInfo;
            if (groveInfoIndex <= 0 || groveInfoIndex >= infoCount) continue;
            CZoneInfo* groveInfo = &CTheZones::ZoneInfoArray[groveInfoIndex];
            if (groveInfo->m_nGangDensity[1] == 0) continue;

            bool alreadyProcessed = false;
            for (int p = 0; p < processedCount; ++p) {
                if (processed[p] == groveInfo) { alreadyProcessed = true; break; }
            }
            if (alreadyProcessed) continue;

            const float centerX = ((float)groveZone->m_fX1 + (float)groveZone->m_fX2) * 0.5f;
            const float centerY = ((float)groveZone->m_fY1 + (float)groveZone->m_fY2) * 0.5f;
            const float playerDx = centerX - playerPos.x;
            const float playerDy = centerY - playerPos.y;
            if ((playerDx * playerDx + playerDy * playerDy) <= safeDistanceSq) continue;

            int strongestEnemyGang = -1;
            int strongestEnemyStrength = 0;
            for (int enemyIndex = 1; enemyIndex < zoneCount; ++enemyIndex) {
                if (enemyIndex == groveIndex) continue;
                CZone* enemyZone = &CTheZones::NavigationZoneArray[enemyIndex];
                if (CTheZones::Calc2DDistanceBetween2Zones(enemyZone, groveZone) >= g_maxZoneDistance) continue;
                const int enemyInfoIndex = enemyZone->m_nZoneExtraIndexInfo;
                if (enemyInfoIndex <= 0 || enemyInfoIndex >= infoCount) continue;
                CZoneInfo* enemyInfo = &CTheZones::ZoneInfoArray[enemyInfoIndex];
                const int ballas = enemyInfo->m_nGangDensity[0];
                const int vagos = enemyInfo->m_nGangDensity[2];
                const int total = ballas + vagos;
                if (total < g_minEnemyStrength || total <= strongestEnemyStrength) continue;
                strongestEnemyStrength = total;
                strongestEnemyGang = ballas >= vagos ? 0 : 2;
            }

            if (strongestEnemyGang < 0) continue;
            processed[processedCount++] = groveInfo;
            const int beforeGrove = groveInfo->m_nGangDensity[1];
            const int beforeBallas = groveInfo->m_nGangDensity[0];
            const int beforeVagos = groveInfo->m_nGangDensity[2];
            const int beforeEnemyTotal = beforeBallas + beforeVagos;
            uint8_t& enemyDensity = groveInfo->m_nGangDensity[strongestEnemyGang];
            const int increased = std::min(255, (int)enemyDensity + g_enemyAttackStrengthPerTick);
            enemyDensity = static_cast<uint8_t>(increased);
            const int afterEnemyTotal = (int)groveInfo->m_nGangDensity[0] + (int)groveInfo->m_nGangDensity[2];
            if (beforeGrove >= beforeEnemyTotal && beforeGrove < afterEnemyTotal) {
                logger->Info("Off-screen territory lost: %.8s, rival gang=%d", groveZone->m_szLabel, strongestEnemyGang);
            }
            logger->Info("Off-screen pressure: %.8s, rival gang=%d, enemy density %d->%d, Grove=%d",
                groveZone->m_szLabel, strongestEnemyGang, beforeEnemyTotal, afterEnemyTotal, beforeGrove);
            colorsNeedRefresh = true;
            ++affected;
            g_offscreenCursor = groveIndex % (zoneCount - 1);
        }

        if (colorsNeedRefresh) {
            CTheZones::FillZonesWithGangColours(false);
            logger->Info("Off-screen simulation tick complete: %d territory zone(s) pressured.", affected);
        }
    }

    void UpdateGroveAttackRadarMarker(CZone* targetZone, float x, float y) {
        if (!targetZone) return;
        if (g_groveAttackBlip >= 0 && g_groveAttackMarkedZone == targetZone) {
            g_groveAttackMarkerStartTime = CTimer::GetTimeInMS();
            return;
        }
        if (g_groveAttackBlip >= 0) {
            CRadar::ClearBlip(g_groveAttackBlip);
            g_groveAttackBlip = -1;
        }
        const CVector markerPos(x, y, 10.0f);
        g_groveAttackBlip = CRadar::SetCoordBlip(
            BLIP_COORD, markerPos, BLIP_COLOUR_GREEN, BLIP_DISPLAY_BOTH, nullptr
        );
        if (g_groveAttackBlip >= 0) {
            CRadar::SetBlipSprite(g_groveAttackBlip, RADAR_SPRITE_GANGG);
            CRadar::ChangeBlipColour(g_groveAttackBlip, BLIP_COLOUR_GREEN);
            g_groveAttackMarkedZone = targetZone;
            g_groveAttackMarkerStartTime = CTimer::GetTimeInMS();
            logger->Info("Grove attack radar marker created for zone %.8s (blip=%d).",
                targetZone->m_szLabel, g_groveAttackBlip);
        } else {
            g_groveAttackMarkedZone = nullptr;
            g_groveAttackMarkerStartTime = 0;
            logger->Info("WARNING: unable to allocate a radar blip for Grove counterattack.");
        }
    }

    void ProcessGroveAttackRadarMarker() {
        if (g_groveAttackBlip < 0 || g_groveAttackMarkerStartTime == 0) return;
        if (g_groveAttackPending) return;
        const uint32_t now = CTimer::GetTimeInMS();
        if (static_cast<uint32_t>(now - g_groveAttackMarkerStartTime) < g_groveAttackMarkerDurationMs) return;
        CRadar::ClearBlip(g_groveAttackBlip);
        logger->Info("Grove attack radar marker expired.");
        g_groveAttackBlip = -1;
        g_groveAttackMarkedZone = nullptr;
        g_groveAttackMarkerStartTime = 0;
    }

    void ClearGroveAttackMarker() {
        if (g_groveAttackBlip >= 0) CRadar::ClearBlip(g_groveAttackBlip);
        g_groveAttackBlip = -1;
        g_groveAttackMarkedZone = nullptr;
        g_groveAttackMarkerStartTime = 0;
    }

    void ResetGroveAttackState() {
        g_groveAttackPending = false;
        g_grovePendingZone = nullptr;
        g_grovePendingInfo = nullptr;
        g_groveBattleInProgress = false;
        g_groveBattleZone = nullptr;
        g_groveBattleInfo = nullptr;
        g_groveBattleInitialStrength = 0;
        g_groveBattleEnemyGang1 = -1;
        g_groveBattleEnemyGang2 = -1;
        g_groveBattleInitialEnemyPedCount = 0;
        g_groveBattleBackupSpawned = 0;
        g_groveBattlePedCount = 0;
        g_lastGroveSquadSpawnAttempt = 0;
        g_lastGroveTaskRepairTime = 0;
        for (int i = 0; i < 80; ++i) { g_groveBattlePedRefs[i] = 0; g_groveBattleTargetRefs[i] = 0; }
        g_lastGroveAttackStartAttempt = 0;
        ClearGroveAttackMarker();
    }

    void ProcessGroveOffensivePressure() {
        if (!g_enabled || !g_groveOffensiveSimulationEnabled || g_groveAttackPending || g_groveBattleInProgress || IsNativeGangWarBusy()) return;
        const uint32_t now = CTimer::GetTimeInMS();
        if (static_cast<uint32_t>(now - g_lastGroveOffensiveSimulation) < g_groveOffensiveIntervalMs) return;
        g_lastGroveOffensiveSimulation = now;

        const int zoneCount = std::clamp((int)CTheZones::TotalNumberOfNavigationZones, 0, 512);
        const int infoCount = std::clamp((int)CTheZones::TotalNumberOfInfoZones, 0, 512);
        if (zoneCount <= 1 || infoCount <= 1) return;

        // Create a strategic order only. The native battle is deferred until the player enters the target.
        for (int step = 0; step < zoneCount; ++step) {
            const int rivalIndex = 1 + ((g_groveOffensiveCursor + step) % (zoneCount - 1));
            CZone* rivalZone = &CTheZones::NavigationZoneArray[rivalIndex];
            const int rivalInfoIndex = rivalZone->m_nZoneExtraIndexInfo;
            if (rivalInfoIndex <= 0 || rivalInfoIndex >= infoCount) continue;
            CZoneInfo* rivalInfo = &CTheZones::ZoneInfoArray[rivalInfoIndex];
            const int rivalStrength = (int)rivalInfo->m_nGangDensity[0] + (int)rivalInfo->m_nGangDensity[2];
            if (rivalStrength < g_minEnemyStrength) continue;

            const float centerX = ((float)rivalZone->m_fX1 + (float)rivalZone->m_fX2) * 0.5f;
            const float centerY = ((float)rivalZone->m_fY1 + (float)rivalZone->m_fY2) * 0.5f;
            int strongestGrove = 0;
            for (int groveIndex = 1; groveIndex < zoneCount; ++groveIndex) {
                if (groveIndex == rivalIndex) continue;
                CZone* candidateGrove = &CTheZones::NavigationZoneArray[groveIndex];
                if (CTheZones::Calc2DDistanceBetween2Zones(candidateGrove, rivalZone) >= g_maxZoneDistance) continue;
                const int sourceInfoIndex = candidateGrove->m_nZoneExtraIndexInfo;
                if (sourceInfoIndex <= 0 || sourceInfoIndex >= infoCount) continue;
                CZoneInfo* sourceInfo = &CTheZones::ZoneInfoArray[sourceInfoIndex];
                strongestGrove = std::max(strongestGrove, (int)sourceInfo->m_nGangDensity[1]);
            }
            if (strongestGrove < g_minGroveStrength) continue;

            g_grovePendingZone = rivalZone;
            g_grovePendingInfo = rivalInfo;
            g_groveAttackPending = true;
            g_groveOffensiveCursor = rivalIndex % (zoneCount - 1);
            UpdateGroveAttackRadarMarker(rivalZone, centerX, centerY);
            logger->Info("Grove attack order created for %.8s. Waiting for player to enter target zone.", rivalZone->m_szLabel);
            return;
        }
    }

    void ResolveGroveAttackVictory() {
        if (!g_groveBattleInfo || !g_groveBattleZone) return;
        uint8_t& ballas = g_groveBattleInfo->m_nGangDensity[0];
        uint8_t& vagos = g_groveBattleInfo->m_nGangDensity[2];
        uint8_t& grove = g_groveBattleInfo->m_nGangDensity[1];
        uint8_t* defender = (ballas >= vagos) ? &ballas : &vagos;
        const int transfer = std::min((int)*defender, g_groveAttackStrengthPerTick);
        *defender = static_cast<uint8_t>((int)*defender - transfer);
        grove = static_cast<uint8_t>(std::min(255, (int)grove + transfer));
        if ((int)ballas + (int)vagos == 0) {
            grove = 100;
            logger->Info("GROVE WON PHYSICAL BATTLE: %.8s is now Grove territory.", g_groveBattleZone->m_szLabel);
        } else {
            logger->Info("Grove physical battle won: %.8s, strength transferred=%d, rival remaining=%d.",
                g_groveBattleZone->m_szLabel, transfer, (int)ballas + (int)vagos);
        }
        CTheZones::FillZonesWithGangColours(false);
    }

    bool IsEnemyPedInGroveBattle(CPed* ped) {
        if (!ped || ped->GetHealth() <= 0.0f) return false;
        const int pedType = ped->m_nPedType;
        if (pedType != 7 && pedType != 9) return false; // Ballas and Vagos
        const CVector pos = ped->GetPosition();
        CZone* zone = nullptr;
        CZoneInfo* info = CTheZones::GetZoneInfo(&pos, &zone);
        return zone == g_groveBattleZone && info == g_groveBattleInfo;
    }

    int CountEnemyPedsInGroveBattle() {
        CPedPool* pool = CPools::ms_pPedPool;
        if (!pool) return 0;
        int count = 0;
        for (int i = 0; i < pool->GetSize(); ++i) {
            CPed* ped = pool->GetAt(i);
            if (IsEnemyPedInGroveBattle(ped)) ++count;
        }
        return count;
    }

    int CountLivingGroveAttackPeds() {
        int count = 0;
        for (int i = 0; i < g_groveBattlePedCount; ++i) {
            CPed* ped = CPools::GetPed(g_groveBattlePedRefs[i]);
            if (ped && ped->GetHealth() > 0.0f) ++count;
        }
        return count;
    }

    CPed* FindNearestEnemyPedForGrove(CPed* grovePed) {
        CPedPool* pool = CPools::ms_pPedPool;
        if (!pool || !grovePed) return nullptr;
        const CVector origin = grovePed->GetPosition();
        CPed* nearest = nullptr;
        float nearestDistanceSq = 1000000.0f;
        for (int i = 0; i < pool->GetSize(); ++i) {
            CPed* candidate = pool->GetAt(i);
            if (!IsEnemyPedInGroveBattle(candidate)) continue;
            const CVector pos = candidate->GetPosition();
            const float dx = pos.x - origin.x;
            const float dy = pos.y - origin.y;
            const float distanceSq = dx * dx + dy * dy;
            if (distanceSq < nearestDistanceSq) {
                nearestDistanceSq = distanceSq;
                nearest = candidate;
            }
        }
        return nearest;
    }

    bool IsPedRefInList(const int* refs, int count, int ref) {
        for (int i = 0; i < count; ++i) if (refs[i] == ref) return true;
        return false;
    }

    bool IsGroveFleeTask(CTask* task) {
        if (!task) return false;
        switch (task->GetTaskType()) {
            case TASK_COMPLEX_LEAVE_CAR_AND_FLEE:
            case TASK_COMPLEX_FLEE_POINT:
            case TASK_COMPLEX_FLEE_ENTITY:
            case TASK_COMPLEX_SMART_FLEE_POINT:
            case TASK_COMPLEX_SMART_FLEE_ENTITY:
            case TASK_COMPLEX_FLEE_ANY_MEANS:
            case TASK_COMPLEX_FLEE_SHOOTING:
            case TASK_GROUP_FLEE_THREAT:
                return true;
            default:
                return false;
        }
    }

    void RetargetGroveAttackSquad() {
        const uint32_t now = CTimer::GetTimeInMS();
        if (static_cast<uint32_t>(now - g_lastGroveTaskRepairTime) < g_groveTaskRepairIntervalMs) return;
        g_lastGroveTaskRepairTime = now;

        for (int i = 0; i < g_groveBattlePedCount; ++i) {
            CPed* ped = CPools::GetPed(g_groveBattlePedRefs[i]);
            if (!ped || ped->GetHealth() <= 0.0f || !ped->m_pIntelligence) continue;
            if (!CTask::FuncProxy_opnewCTask ||
                !CTaskComplexKillPedOnFoot::FuncProxy_ctorCTaskComplexKillPedOnFoot) continue;

            // Mod-controlled attackers must not inherit civilian flee behaviour or native wave cleanup.
            ped->bPartOfAttackWave = false;
            ped->bDontFight = false;
            ped->bFleeWhenStanding = false;
            ped->bStayInSamePlace = false;
            ped->bKindaStayInSamePlace = false;
            ped->bStopAndShoot = true;
            ped->bCrouchWhenScared = false;

            auto& taskManager = ped->m_pIntelligence->m_TaskMgr;
            CTask* activeTask = taskManager.GetActiveTask();
            const bool fleeing = IsGroveFleeTask(activeTask);
            CPed* currentTarget = CPools::GetPed(g_groveBattleTargetRefs[i]);
            const bool targetValid = IsEnemyPedInGroveBattle(currentTarget);
            CTask* primaryTask = taskManager.m_aPrimaryTasks[TASK_PRIMARY_PRIMARY];
            const bool attackTaskActive = primaryTask &&
                primaryTask->GetTaskType() == TASK_COMPLEX_KILL_PED_ON_FOOT;

            if (targetValid && attackTaskActive && !fleeing) continue;

            CPed* enemy = targetValid ? currentTarget : FindNearestEnemyPedForGrove(ped);
            if (!enemy || enemy == ped) continue;
            if (fleeing) taskManager.ClearTaskEventResponse();

            void* taskMemory = CTask::Instantiate(0xA8);
            if (!taskMemory) continue;
            auto* task = ::new (taskMemory) CTaskComplexKillPedOnFoot(enemy, -1, 0, 0, 0, 2);
            taskManager.SetTask(reinterpret_cast<CTask*>(task), TASK_PRIMARY_PRIMARY, true);
            g_groveBattleTargetRefs[i] = CPools::GetPedRef(enemy);
        }
    }

    bool SpawnGroveAttackSquad() {
        if (!g_groveBattleZone || !g_groveBattleInfo) return false;
        CPedPool* pool = CPools::ms_pPedPool;
        if (!pool) return false;

        const int enemyCount = CountEnemyPedsInGroveBattle();
        if (enemyCount <= 0) {
            logger->Info("Grove squad spawn waiting: no Ballas/Vagos defenders are streamed in the target zone yet.");
            return false;
        }
        if (g_groveBattleInitialEnemyPedCount == 0) g_groveBattleInitialEnemyPedCount = enemyCount;

        int living = CountLivingGroveAttackPeds();
        if (living >= g_groveAttackPedCount) return true;

        int slots = 0;
        if (g_groveBattlePedCount < g_groveAttackPedCount) {
            slots = std::min(g_groveAttackPedCount - g_groveBattlePedCount,
                             g_groveAttackPedCount - living);
        } else if (g_groveBattleBackupSpawned < g_groveAttackBackupCount) {
            slots = std::min(g_groveAttackPedCount - living,
                             g_groveAttackBackupCount - g_groveBattleBackupSpawned);
        }
        if (slots <= 0) return false;

        static constexpr int groveModels[3] = { 105, 106, 107 };
        for (int model : groveModels) CStreaming::RequestModel(model, 2);
        CStreaming::LoadAllRequestedModels(false);

        const CVector playerPos = FindPlayerCoors(0);
        const float minX = (float)g_groveBattleZone->m_fX1 + 4.0f;
        const float maxX = (float)g_groveBattleZone->m_fX2 - 4.0f;
        const float minY = (float)g_groveBattleZone->m_fY1 + 4.0f;
        const float maxY = (float)g_groveBattleZone->m_fY2 - 4.0f;
        const float centerX = std::clamp(playerPos.x, minX, maxX);
        const float centerY = std::clamp(playerPos.y, minY, maxY);

        int created = 0;
        for (int n = 0; n < slots && g_groveBattlePedCount < 80; ++n) {
            const int sequence = g_groveBattlePedCount;
            const int model = groveModels[sequence % 3];
            const float angle = (float)(sequence * 137) * 0.0174532925f;
            const float radius = 5.0f + (float)(sequence % 5) * 2.0f;
            const float x = std::clamp(centerX + std::cos(angle) * radius, minX, maxX);
            const float y = std::clamp(centerY + std::sin(angle) * radius, minY, maxY);
            CVector spawnPos(x, y, playerPos.z);

            CPed* ped = CPopulationSpawnShim::AddPed((i32)PED_TYPE_GANG2, (u32)model, spawnPos, false);
            if (!ped) {
                logger->Info("Grove member creation failed: model=%d, slot=%d.", model, sequence + 1);
                continue;
            }

            ped->bPartOfAttackWave = false;
            ped->bDontFight = false;
            ped->bFleeWhenStanding = false;
            ped->bStayInSamePlace = false;
            ped->bKindaStayInSamePlace = false;
            ped->bStopAndShoot = true;
            ped->bCrouchWhenScared = false;
            reinterpret_cast<CPedWeaponShim*>(ped)->GiveWeapon(WEAPONTYPE_MICRO_UZI, 500, false);
            reinterpret_cast<CPedWeaponShim*>(ped)->GiveWeapon(WEAPONTYPE_AK47, 500, false);
            reinterpret_cast<CPedWeaponShim*>(ped)->SetCurrentWeapon((sequence % 2) == 0 ? WEAPONTYPE_AK47 : WEAPONTYPE_MICRO_UZI);

            const int ref = CPools::GetPedRef(ped);
            if (ref < 0 || IsPedRefInList(g_groveBattlePedRefs, g_groveBattlePedCount, ref)) {
                logger->Info("Grove member tracking failed after creation; model=%d.", model);
                continue;
            }
            g_groveBattlePedRefs[g_groveBattlePedCount] = ref;
            g_groveBattleTargetRefs[g_groveBattlePedCount] = -1;
            ++g_groveBattlePedCount;
            ++created;
            if (g_groveBattlePedCount > g_groveAttackPedCount) ++g_groveBattleBackupSpawned;
        }

        RetargetGroveAttackSquad();
        logger->Info("Grove squad deployment: created=%d, alive=%d/%d main, backups=%d/%d, enemy=%d, target=%.8s.",
            created, CountLivingGroveAttackPeds(), g_groveAttackPedCount,
            g_groveBattleBackupSpawned, g_groveAttackBackupCount, enemyCount,
            g_groveBattleZone->m_szLabel);
        return CountLivingGroveAttackPeds() >= g_groveAttackPedCount;
    }

    void OnPlayerKilledDuringGroveAttack();

    void ProcessGrovePhysicalAttack() {
        if (g_groveBattleInProgress) {
            CPlayerPed* player = FindPlayerPed(0);
            if (player && player->GetHealth() <= 0.0f) {
                OnPlayerKilledDuringGroveAttack();
                return;
            }

            const uint32_t now = CTimer::GetTimeInMS();
            if (CountLivingGroveAttackPeds() < g_groveAttackPedCount &&
                static_cast<uint32_t>(now - g_lastGroveSquadSpawnAttempt) >= 3000u) {
                g_lastGroveSquadSpawnAttempt = now;
                SpawnGroveAttackSquad();
            }
            RetargetGroveAttackSquad();

            const int enemyAlive = CountEnemyPedsInGroveBattle();
            CZone* currentPlayerZone = nullptr;
            const CVector currentPlayerPos = FindPlayerCoors(0);
            CTheZones::GetZoneInfo(&currentPlayerPos, &currentPlayerZone);
            if (g_groveBattlePedCount >= g_groveAttackPedCount &&
                g_groveBattleInitialEnemyPedCount > 0 && enemyAlive == 0 &&
                currentPlayerZone == g_groveBattleZone) {
                logger->Info("Grove assault won: all defending gang members in %.8s were eliminated.", g_groveBattleZone->m_szLabel);
                CGangWars::EndGangWar(true);
                ResolveGroveAttackVictory();
                ResetGroveAttackState();
                return;
            }

            if (CGangWars::State() == 0) {
                logger->Info("Grove physical battle ended before the target was cleared; no territory strength transferred.");
                ResetGroveAttackState();
                return;
            }
        }

        if (g_groveAttackPending && g_grovePendingZone && g_grovePendingInfo &&
            !g_groveBattleInProgress && CGangWars::State() == 0 && CGangWars::State2 == 0) {
            const uint32_t now = CTimer::GetTimeInMS();
            if (static_cast<uint32_t>(now - g_lastGroveAttackStartAttempt) >= 3000u) {
                g_lastGroveAttackStartAttempt = now;
                const CVector playerPos = FindPlayerCoors(0);
                CZone* playerZone = nullptr;
                CZoneInfo* playerInfo = CTheZones::GetZoneInfo(&playerPos, &playerZone);
                if (playerZone == g_grovePendingZone && playerInfo == g_grovePendingInfo) {
                    logger->Info("Player entered Grove attack target %.8s; starting native GTA gang battle.", g_grovePendingZone->m_szLabel);
                    CGangWars::StartOffensiveGangWar();
                    if (CGangWars::State() != 0 &&
                        (CGangWars::Gang1 == 0 || CGangWars::Gang1 == 2) &&
                        CGangWars::pZoneInfoToFightOver == g_grovePendingInfo) {
                        CGangWars::Difficulty = g_warDifficulty;
                        g_groveBattleInProgress = true;
                        g_groveBattleZone = g_grovePendingZone;
                        g_groveBattleInfo = g_grovePendingInfo;
                        g_groveBattleInitialStrength = (int)g_groveBattleInfo->m_nGangDensity[1];
                        g_groveBattleEnemyGang1 = CGangWars::Gang1;
                        g_groveBattleEnemyGang2 = (CGangWars::Gang2 == 0 || CGangWars::Gang2 == 2)
                            ? CGangWars::Gang2 : CGangWars::Gang1;
                        g_groveAttackPending = false;
                        g_grovePendingZone = nullptr;
                        g_grovePendingInfo = nullptr;
                        g_groveBattleInitialEnemyPedCount = CountEnemyPedsInGroveBattle();
                        g_lastGroveSquadSpawnAttempt = now - 3000u;
                        logger->Info("Native Grove battle started: %.8s, defenders=%d/%d. Deploying at least %d Grove attackers.",
                            g_groveBattleZone->m_szLabel, g_groveBattleEnemyGang1, g_groveBattleEnemyGang2, g_groveAttackPedCount);
                    } else {
                        logger->Info("Native attack could not start in %.8s; keeping order pending.", g_grovePendingZone->m_szLabel);
                    }
                }
            }
        }
    }

    void OnPlayerKilledDuringGroveAttack() {
        if (!g_groveBattleInProgress || !g_groveBattleInfo || !g_groveBattleZone) return;
        const int defenderGang = (g_groveBattleEnemyGang1 == 0 || g_groveBattleEnemyGang1 == 2)
            ? g_groveBattleEnemyGang1 : g_groveBattleEnemyGang2;
        if (defenderGang == 0 || defenderGang == 2) {
            uint8_t& defenderDensity = g_groveBattleInfo->m_nGangDensity[defenderGang];
            const int before = (int)defenderDensity;
            defenderDensity = static_cast<uint8_t>(std::min(255, before + g_groveAttackFailedStrengthBonus));
            logger->Info("PLAYER DIED DURING GROVE ATTACK: %.8s, defender strength %d->%d.",
                g_groveBattleZone->m_szLabel, before, (int)defenderDensity);
            CTheZones::FillZonesWithGangColours(false);
        }
        CGangWars::EndGangWar(true);
        ResetGroveAttackState();
    }

    void ProcessDefenseTimeout() {
        if (!g_defenseTimeoutEnabled || !CGangWars::bGangWarsActive || CGangWars::State2 == 0) {
            g_defenseWarStartTime = 0;
            g_defenseTrackedZone = nullptr;
            g_defensePlayerArrived = false;
            return;
        }
        CZoneInfo* targetInfo = CGangWars::pZoneInfoToFightOver;
        if (!targetInfo) return;
        const uint32_t now = CTimer::GetTimeInMS();
        if (g_defenseTrackedZone != targetInfo || g_defenseWarStartTime == 0) {
            g_defenseTrackedZone = targetInfo;
            g_defenseWarStartTime = now;
            g_defensePlayerArrived = false;
            logger->Info("Defense timeout started: %u seconds to reach the attacked zone.", g_defenseTimeoutMs / 1000u);
        }
        const CVector playerPos = FindPlayerCoors(0);
        const float dx = playerPos.x - CGangWars::PointOfAttack.x;
        const float dy = playerPos.y - CGangWars::PointOfAttack.y;
        if ((dx * dx + dy * dy) <= (g_defenseArrivalRadius * g_defenseArrivalRadius)) {
            if (!g_defensePlayerArrived) logger->Info("Player reached attacked territory; surrender timer cancelled.");
            g_defensePlayerArrived = true;
            return;
        }
        if (g_defensePlayerArrived || static_cast<uint32_t>(now - g_defenseWarStartTime) < g_defenseTimeoutMs) return;
        const int enemyGang = (CGangWars::Gang1 == 0 || CGangWars::Gang1 == 2) ? CGangWars::Gang1 : -1;
        CZone* targetZone = CGangWars::pZoneToFightOver;
        if (enemyGang < 0 || !targetZone) {
            logger->Info("Defense timeout reached but target/attacker is invalid; aborting capture.");
            g_defenseWarStartTime = now;
            return;
        }
        logger->Info("Grove territory captured after unattended defense timeout: %.8s, attacker=%d",
            targetZone->m_szLabel, enemyGang);
        CGangWars::EndGangWar(true);
        targetInfo->m_nGangDensity[1] = 0;
        uint8_t& attackerDensity = targetInfo->m_nGangDensity[enemyGang];
        attackerDensity = static_cast<uint8_t>(std::max((int)attackerDensity, std::max(g_minEnemyStrength, 20)));
        CTheZones::FillZonesWithGangColours(false);
        g_defenseWarStartTime = 0;
        g_defenseTrackedZone = nullptr;
        g_defensePlayerArrived = false;
    }

    void ProcessGangWarsOverhaul() {
        if (!g_enabled || !g_config) return;
        LogGangStrengthSnapshot();
        ProcessOffscreenTerritoryPressure();
        ProcessGroveOffensivePressure();
        ProcessGrovePhysicalAttack();
        ProcessGroveAttackRadarMarker();
        ProcessDefenseTimeout();
        if (g_enableNativeGangWars && !CGangWars::bGangWarsActive) {
            CGangWars::SetGangWarsActive(true);
            if (!g_activationLogged) {
                logger->Info("Native Gang Wars activated.");
                g_activationLogged = true;
            }
        }
        if (!g_enableNativeGangWars) {
            g_activationLogged = false;
            return;
        }
        if (!g_autonomousRivalAttacks || !CGangWars::bGangWarsActive) return;

        const uint32_t now = CTimer::GetTimeInMS();
        if (static_cast<uint32_t>(now - g_lastInvasionCheck) < g_invasionIntervalMs) return;
        g_lastInvasionCheck = now;
        if (IsNativeGangWarBusy() || g_groveBattleInProgress || g_groveAttackPending) return;

        logger->Info("Autonomous rival invasion: searching valid adjacent territories. Hook=%d", g_hookInstalled ? 1 : 0);
        g_allowAutonomousTargetPick = true;
        CGangWars::StartDefensiveGangWar();
        g_allowAutonomousTargetPick = false;
        if (CGangWars::State2 != 0) {
            CGangWars::Difficulty = g_warDifficulty;
            logger->Info("Autonomous rival invasion started. Candidates=%d", g_lastCandidateCount);
        } else {
            logger->Info("No eligible adjacent rival/Grove territory pair was found.");
        }
    }
}

ON_MOD_LOAD() {
    logger->SetTag("GangWarsOverhaul");
    g_config = new Config("GangWarsOverhaul");
    LoadSettings();
    g_lastInvasionCheck = CTimer::GetTimeInMS();
    g_lastOffscreenSimulation = g_lastInvasionCheck;
    g_lastGroveOffensiveSimulation = g_lastInvasionCheck;

    void* gameHandle = aml->GetLibHandle("libGTASA.so");
    if (gameHandle) {
        g_hookInstalled = aml->Hook(
            (void*)aml->GetSym(gameHandle, "_ZN9CGangWars16PickZoneToAttackEv"),
            (void*)(&HookOf_PickZoneToAttack),
            nullptr
        );
    }

    if (!g_hookInstalled) {
        logger->Info("ERROR: failed to hook native PickZoneToAttack; autonomous target selection is unavailable.");
    } else {
        logger->Info("Custom ARM64-safe gang-war target picker installed.");
    }

    Events::gameProcessEvent += []() { ProcessGangWarsOverhaul(); };
    logger->Info("Gang Wars Overhaul 0.5.4 loaded. Config basename=GangWarsOverhaul (AML adds .ini). enabled=%d, rival_attacks=%d, offscreen=%d, grove_offensive=%d, invasion_interval_ms=%u, offscreen_interval_ms=%u, grove_offensive_interval_ms=%u, pressure=%d, max_zones=%d, safe_distance=%.1f", g_enabled ? 1 : 0, g_autonomousRivalAttacks ? 1 : 0, g_offscreenSimulationEnabled ? 1 : 0, g_groveOffensiveSimulationEnabled ? 1 : 0, g_invasionIntervalMs, g_offscreenSimulationIntervalMs, g_groveOffensiveIntervalMs, g_offscreenPressurePoints, g_offscreenMaxZonesPerTick, g_offscreenPlayerSafeDistance);
}
