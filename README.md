# Gang Wars Overhaul — GTA SA Android AML

Target: GTA San Andreas Android 2.10, ARM64.

## 0.3.0
- Replaces the native defensive-war target picker with a custom picker using the verified Android ARM64 AML PSDK zone layout and symbols.
- Scans real navigation-zone and zone-info arrays; no hardcoded 32-bit memory offsets.
- Selects a Grove territory adjacent to a Ballas/Vagos territory using configurable strength and distance thresholds.
- Rotates target selection across eligible frontline pairs.
- Starts the normal native defensive gang-war sequence so the game still initializes its notification, timer, radar marker, and battle state.
- Reapplies configured war difficulty after native initialization.

## Configuration
Edit `GangWarsOverhaul.ini` in AML's config location, then restart the game.

- `enabled`: master switch.
- `autonomous_rival_attacks`: scheduled rival attacks against Grove territories.
- `enable_native_gang_wars`: activate native Gang Wars even before its usual story unlock.
- `invasion_interval_minutes`: interval between attack attempts (1–240).
- `war_difficulty`: battle difficulty multiplier (0.1–5.0).
- `max_zone_distance`: maximum native zone-distance value for adjacent frontlines.
- `min_enemy_strength`: minimum combined Ballas + Vagos density in the attacking territory.
- `min_grove_strength`: minimum Grove density in the target territory.

## Current scope
This build addresses autonomous rival attacks. It does not yet implement autonomous Grove offensive campaigns or off-screen territory capture simulation.

## Build and install
GitHub Actions builds the ARM64 shared library and packages the editable INI. Install `libGangWarsOverhaul.so` in AML's mods folder and the INI in AML's config folder.
