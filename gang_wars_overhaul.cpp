#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/other/GangWars.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <algorithm>
#include <cstdint>

MYMOD(net.owen.gangwarsoverhaul, GangWarsOverhaul, 0.2.1, Owen)

namespace {
    Config* g_config = nullptr;

    bool g_enabled = true;
    bool g_autonomousRivalAttacks = true;
    bool g_enableNativeGangWars = true;
    float g_warDifficulty = 1.0f;
    uint32_t g_invasionIntervalMs = 900000;
    uint32_t g_lastInvasionCheck = 0;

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

        if (g_enableNativeGangWars && !CGangWars::bGangWarsActive) {
            // The vanilla game normally enables gang wars after a story mission.
            // Enable the native system so scheduled attacks can also run earlier.
            CGangWars::bGangWarsActive = true;
            logger->Info("Native gang wars enabled by Gang Wars Overhaul.");
        }

        CGangWars::Difficulty = g_warDifficulty;

        if (!g_autonomousRivalAttacks || !g_enableNativeGangWars ||
            !CGangWars::bGangWarsActive)
            return;

        const uint32_t now = CTimer::GetTimeInMS();
        if (g_lastInvasionCheck == 0) {
            g_lastInvasionCheck = now;
            return;
        }

        if (static_cast<uint32_t>(now - g_lastInvasionCheck) < g_invasionIntervalMs)
            return;

        g_lastInvasionCheck = now;

        // Do not interrupt an existing gang war or an already-notified attack.
        if (CGangWars::State2 != 0)
            return;

        logger->Info("Checking for an autonomous rival-gang invasion.");
        CGangWars::StartDefensiveGangWar();

        if (CGangWars::State2 != 0) {
            logger->Info("Rival-gang invasion successfully scheduled.");
        } else {
            logger->Info("No eligible Grove territory found for a rival-gang invasion.");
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

    logger->Info("Gang Wars Overhaul 0.2.1 loaded.");
}
