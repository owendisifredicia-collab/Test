#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/other/GangWars.h>
#include <aml-psdk/game_sa/engine/Zones.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <aml-psdk/game_sa/entity/PlayerPed.h>
#include <algorithm>
#include <cstdint>

MYMOD(net.owen.gangwarsoverhaul, GangWarsOverhaul, 0.3.1, Owen)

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

    bool HookOf_PickZoneToAttack() {
        if (!g_enabled || !g_autonomousRivalAttacks) return false;
        return SelectAutonomousInvasionTarget();
    }

    void ProcessGangWarsOverhaul() {
        if (!g_enabled || !g_config) return;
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
        if (CGangWars::State2 != 0) return;

        logger->Info("Autonomous rival invasion: searching valid adjacent territories. Hook=%d", g_hookInstalled ? 1 : 0);
        CGangWars::StartDefensiveGangWar();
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
    g_config = new Config("GangWarsOverhaul.ini");
    LoadSettings();
    g_lastInvasionCheck = CTimer::GetTimeInMS();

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
    logger->Info("Gang Wars Overhaul 0.3.1 loaded.");
}
