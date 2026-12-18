# Gang Wars Overhaul — GTA SA Android AML

Target: GTA San Andreas Android 2.10, ARM64.

## Current implementation (0.1.0)
- AML plugin entry point and native CGangWars SDK integration.
- Editable GangWarsOverhaul.ini.
- Applies the native gang-war difficulty scalar through CGangWars::Difficulty.

## Planned systems
- Autonomous Grove Street and rival-gang territory attacks while CJ is elsewhere.
- Strategic off-screen territory pressure and ownership changes.
- Configurable attack/defense strength, invasion frequency, and capture rates.
- Physical battles and NPC squads when the relevant area is streamed in.

The planned systems are not yet implemented in this build. Off-screen strategic simulation and streamed-in NPC combat are separate systems; the game does not run full pedestrian AI in unloaded areas.

## Build
Every push to main runs GitHub Actions. The artifact is named GangWarsOverhaul-AML-ARM64.

## Install
- Put libGangWarsOverhaul.so in AML's mods folder.
- Put GangWarsOverhaul.ini in the game's AML config location.
