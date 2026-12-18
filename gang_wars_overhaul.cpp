#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/other/GangWars.h>
#include <algorithm>

MYMOD(net.owen.gangwarsoverhaul, GangWarsOverhaul, 0.1.0, Owen)

namespace {
    Config* g_config = nullptr;
    bool g_enabled = true;
    float g_warDifficulty = 1.0f;

    void LoadSettings() {
        if (!g_config) return;
        g_enabled = g_config->GetBool("enabled", true);
        g_warDifficulty = std::clamp(g_config->GetFloat("war_difficulty", 1.0f), 0.1f, 5.0f);
    }

    void ApplySettings() {
        if (!g_enabled) return;
        CGangWars::Difficulty = g_warDifficulty;
    }
}

ON_MOD_LOAD() {
    logger->SetTag("GangWarsOverhaul");
    g_config = new Config("GangWarsOverhaul.ini");
    LoadSettings();
    Events::gameProcessEvent += []() {
        if (g_config) ApplySettings();
    };
    logger->Info("Gang Wars Overhaul 0.1.0 loaded; native gang-war difficulty control ready.");
}
