# Gang Wars Overhaul — GTA SA Android AML

## 0.3.2
- Adds periodic gang-density snapshots to the AML log, including zone labels and all ten gang-density slots.
- Snapshot interval and logging can be configured in the INI.
- Density values are game zone data, not a live count of visible pedestrians.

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
- `min_grove_strength`: minimum Grove density in the target territory.\n- `debug_gang_strength`: log each zone's gang-density values periodically (1=on, 0=off).\n- `gang_strength_debug_interval_seconds`: snapshot interval in seconds (5–600).\n\nThe diagnostic snapshot is written to the AML log, not drawn as an on-screen HUD overlay. Slots are shown as raw indices 0–9 to avoid assigning incorrect gang names.

## Current scope
This build addresses autonomous rival attacks. It does not yet implement autonomous Grove offensive campaigns or off-screen territory capture simulation.

## Build and install
GitHub Actions builds the ARM64 shared library and packages the editable INI. Install `libGangWarsOverhaul.so` in AML's mods folder and the INI in AML's config folder.
