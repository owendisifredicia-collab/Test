# Gang Wars Overhaul — GTA SA Android AML

Target: GTA San Andreas Android 2.10, ARM64.

## Implemented in 0.2.0
- AML plugin entry point and native CGangWars integration.
- Editable `GangWarsOverhaul.ini`.
- Configurable native gang-war difficulty.
- Configurable autonomous rival-gang attack scheduling.
- Uses GTA's native target selection: eligible Grove Street territories adjacent to Ballas/Vagos territories can be selected.
- Uses the native defensive-war state machine for the warning, map blip, streamed-in battle, and timeout consequences. If CJ ignores the attack, the game's own logic applies enemy influence to the selected territory.

## Important limitations
- This version schedules rival attacks against eligible Grove Street territories. It does not yet make Grove Street autonomously launch offensive invasions.
- It does not yet implement a separate off-screen strategic simulation or configurable capture/defense formulas. The ignored-attack consequence is handled by the game's native gang-war logic.
- Physical NPC combat remains subject to GTA streaming and the native gang-war system.

## Configuration
Edit `GangWarsOverhaul.ini` in AML's config location, then restart the game.

- `enabled`: master switch.
- `autonomous_rival_attacks`: enable/disable scheduled rival attacks.
- `invasion_interval_minutes`: attack scheduling interval, 1–240 minutes.
- `war_difficulty`: native gang-war difficulty, 0.1–5.0.

## Build
Every push to main runs GitHub Actions. The artifact is named `GangWarsOverhaul-AML-ARM64`.

## Install
- Put `libGangWarsOverhaul.so` in AML's mods folder.
- Put `GangWarsOverhaul.ini` in the game's AML config location.
