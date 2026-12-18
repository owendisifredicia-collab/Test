#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/other/GangWars.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <algorithm>
#include <cstdint>

MYMOD(net.owen.gangwarsoverhaul, GangWarsOverhaul, 0.2.2, Owen)

namespace {
    Config* g_config = nullptr;

    bool g_enabled = true;
    bool g_autonomousRivalAttacks = true;
    bool g_enableNativeGangWars = true;
    float g_warDifficulty = 1.0f;
    uint32_t g_invasionIntervalMs = 300000;
    uint32_t g_lastInvasionCheck = 0;
    bool g_activationLogged = false;

    void LoadSettings() {
        if (!g_config) return;

        g_enabled = g_config->GetBool("enabled", true);
        g_autonomousRivalAttacks = g_config->GetBool("autonomous_rival_attacks", true);
        g_enableNativeGangWars = g_config->GetBool("enable_native_gang_wars", true);
        g_warDifficulty = std::clamp(g_config->GetFloat("war_difficulty", 1.0f), 0.1f, 5.0f);

        const int intervalMinutes = std::clamp(
            g_config->GetInt("invasion_interval_minutes", 5), 1, 240
        );
        g_invasionIntervalMs = static_cast<uint32_t>(intervalMinutes) * 60u * 1000u;
    }

    void ProcessGangWarsOverhaul() {
        if (!g_enabled || !g_config) return;

        // Use the actual native setter. Directly writing bGangWarsActive skips
        // territory-color initialization and the native attack timer setup.
        if (g_enableNativeGangWars && !CGangWars::bGangWarsActive) {
            CGangWars::SetGangWarsActive(true);
            if (!g_activationLogged) {
                logger->Info("Native Gang Wars activated through SetGangWarsActive(true).");
                g_activationLogged = true;
            }
        }

        if (!g_enableNativeGangWars) {
            g_activationLogged = false;
            return;
        }

        CGangWars::Difficulty = g_warDifficulty;

        if (!g_autonomousRivalAttacks || !CGangWars::bGangWarsActive)
            return;

        const uint32_t now = CTimer::GetTimeInMS();
        if (g_lastInvasionCheck == 0) {
            g_lastInvasionCheck = now;
            return;
        }

        if (static_cast<uint32_t>(now - g_lastInvasionCheck) < g_invasionIntervalMs)
            return;

        g_lastInvasionCheck = now;

        // Do not interrupt an existing battle or an already-notified attack.
        if (CGangWars::State2 != 0)
            return;

        logger->Info("Autonomous rival invasion attempt started.");
        CGangWars::StartDefensiveGangWar();

        if (CGangWars::State2 != 0) {
            logger->Info("Rival-gang invasion accepted by the native game.");
        } else {
            logger->Info("Native target picker rejected the invasion. Check adjacent gang territory strength and CJ distance.");
        }
    }
}

ON_MOD_LOAD() {
    logger->SetTag("GangWarsOverhaul");
    g_config = new Config("GangWarsOverhaul.ini");
    LoadSettings();
    g_lastInvasionCheck = CTimer::GetTimeInMS();

    Events::gameProcessEvent += []() {
        ProcessGangWarsOverhaul();
    };

    logger->Info("Gang Wars Overhaul 0.2.2 loaded.");
}
