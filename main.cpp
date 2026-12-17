#include <mod/amlmod.h>
#include <mod/logger.h>

MYMOD(net.owen.engine_debug, Engine Debug, 1.0, Owen)
NEEDGAME(com.rockstargames.gtasa)

static uintptr_t g_gameLibrary = 0;

ON_MOD_PRELOAD()
{
    logger->SetTag("EngineDebug");
}

ON_MOD_LOAD()
{
    logger->Info("Engine Debug v1.0: plugin loaded by AML.");

    g_gameLibrary = aml->GetLib("libGTASA.so");

    if (g_gameLibrary)
    {
        logger->Info("GTA SA library detected at 0x%llX.",
                     static_cast<unsigned long long>(g_gameLibrary));
        logger->Info("Engine Debug initialized successfully.");
    }
    else
    {
        logger->Error("libGTASA.so was not found. Check the game version.");
    }
}
