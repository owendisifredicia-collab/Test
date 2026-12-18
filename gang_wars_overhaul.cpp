#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/other/GangWars.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <algorithm>
#include <cstdint>

MYMOD(net.owen.gangwarsoverhaul, GangWarsOverhaul, 0.2.0, Owen)

namespace {
    Config* g_config = nullptr;

    bool g_enabled = true;
    bool g_autonomousRivalAttacks = true;
    float g_warDifficulty = 1.0f;
    uint32_t g_invasionIntervalMs = 900000;
    uint32_t g_lastInvasionCheck = 0;

    void LoadSettings() {
        if (!g_config) return;

        g_enabled = g_config->GetBool("enabled", true);
        g_autonomousRivalAttacks = g_config->GetBool("autonomous_rival_attacks", true);
        g_warDifficulty = std::clamp(g_config->GetFloat("war_difficulty", 1.0f), 0.1f, 5.0f);

        const int intervalMinutes = std::clamp(
            g_config->GetInt("invasion_interval_minutes", 15), 1, 240
        );
        g_invasionIntervalMs = static_cast<uint32_t>(intervalMinutes) * 60u * 1000u;
    }

    void ProcessGangWarsOverhaul() {
        if (!g_enabled || !g_config) return;

        // Keep the native GTA gang-war difficulty synchronized with the INI.
        CGangWars::Difficulty = g_warDifficulty;

        if (!g_autonomousRivalAttacks || !CGangWars::bGangWarsActive)
            return;

        const uint32_t now = CTimer::GetTimeInMS();
        if (g_lastInvasionCheck == 0) {
            g_lastInvasionCheck = now;
            return;
        }

        // Unsigned subtraction remains valid when the game timer wraps.
        if (static_cast<uint32_t>(now - g_lastInvasionCheck) < g_invasionIntervalMs)
            return;

        g_lastInvasionCheck = now;

        // Use the game's own target selection and defensive-war state machine.
        // PickZoneToAttack selects an eligible Grove territory adjacent to a
        // Ballas/Vagos territory; the native update handles the warning,
        // streamed-in battle, timeout, and territory influence consequences.
        if (CGangWars::State2 == NO_ATTACK) {
            CGangWars::StartDefensiveGangWar();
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

    logger->Info("Gang Wars Overhaul 0.2.0 loaded; autonomous rival-gang attack scheduling enabled.");
}
