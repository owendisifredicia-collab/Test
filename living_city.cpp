#include <mod/amlmod.h>
#include <mod/logger.h>

MYMOD(net.owen.livingcity, Living City, 0.2, Owen)
NEEDGAME(com.rockstargames.gtasa)

ON_MOD_PRELOAD()
{
    logger->SetTag("LivingCity");
}

ON_MOD_LOAD()
{
    logger->Info("Living City 0.2 loaded. Safe initialization test only.");
}
