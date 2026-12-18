# Gang Wars Overhaul — GTA SA Android AML

Target: GTA San Andreas Android 2.10, ARM64.

## Implemented in 0.2.2
- AML plugin entry point and native CGangWars integration.
- Editable `GangWarsOverhaul.ini`.
- Configurable native gang-war difficulty.
- Configurable autonomous rival-gang attack scheduling.
- Activates the native Gang Wars system through its real `SetGangWarsActive(true)` method, including the native territory-color initialization and attack-timer setup.
- Logs each invasion attempt and whether the native game accepted it.

## How rival attacks work
At each configured interval, the mod calls GTA's native defensive gang-war entry point. The native target picker still requires an enemy Ballas/Vagos territory with enough gang strength, a nearby Grove-controlled territory with sufficient Grove strength, and CJ more than 60 game units from the selected Grove territory. If those conditions are not met, the native game rejects the attempt and the mod logs that result.

## Important limitations
- This version schedules rival attacks against eligible Grove Street territories. It does not yet make Grove Street autonomously launch offensive invasions.
- It does not yet implement a separate off-screen strategic simulation or configurable capture/defense formulas.
- Physical NPC combat remains subject to GTA streaming and the native gang-war system.

## Configuration
Edit `GangWarsOverhaul.ini` in AML's config location, then restart the game.

- `enabled`: master switch.
- `autonomous_rival_attacks`: enable/disable scheduled rival attacks.
- `enable_native_gang_wars`: activate the native Gang Wars system even before its usual story unlock.
- `invasion_interval_minutes`: attack scheduling interval, 1–240 minutes.
- `war_difficulty`: native gang-war difficulty, 0.1–5.0.

## Build
Every push to main runs GitHub Actions. The artifact is named `GangWarsOverhaul-AML-ARM64`.

## Install
- Put `libGangWarsOverhaul.so` in AML's mods folder.
- Put `GangWarsOverhaul.ini` in the game's AML config location.
