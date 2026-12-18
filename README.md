# Gang Wars Overhaul — GTA SA Android AML

## 0.5.0
- Adds configurable off-screen Grove counteroffensive pressure against adjacent Ballas/Vagos territories.
- Grove density gradually increases in rival zones when CJ is outside the safe radius; processing is limited per simulation tick.
- Adds startup diagnostics reporting whether Grove counteroffensive simulation is enabled.
- This is strategic territory-density simulation, not visible autonomous NPC battle waves.

## 0.4.0
- Adds configurable off-screen territory pressure: rival gangs can gradually increase their density in Grove-influenced zones when CJ is outside the configured safe radius.
- Pressure is applied to a limited number of zones per simulation tick and uses adjacent Ballas/Vagos zones as the source.
- Refreshes gang territory radar colors after simulated pressure.
- Runs periodic gang-density diagnostics from the game-process callback.
- This is strategic territory-density simulation, not visible NPC battles; it does not yet create autonomous Grove offensive battle waves.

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
- `war_difficulty`: value passed to the native Gang Wars difficulty field (0.1–5.0); exact gameplay scaling is not established.
- `max_zone_distance`: maximum native zone-distance value for adjacent frontlines.
- `min_enemy_strength`: minimum combined Ballas + Vagos density in the attacking territory.
- `min_grove_strength`: minimum Grove density in the target territory.
- `debug_gang_strength`: log each zone's gang-density values periodically (1=on, 0=off).
- `gang_strength_debug_interval_seconds`: snapshot interval in seconds (5–600).
- `offscreen_simulation_enabled`: enable off-screen territory pressure simulation.
- `offscreen_simulation_interval_minutes`: time between strategic simulation ticks (1–240).
- `offscreen_pressure_points`: enemy density added per affected territory per tick (1–20).
- `offscreen_max_zones_per_tick`: maximum territories pressured per tick (1–10).
- `offscreen_player_safe_distance`: minimum distance from CJ before a territory can be simulated.
- `grove_offensive_simulation_enabled`: enable Grove Street off-screen counteroffensive pressure.
- `grove_offensive_pressure_points`: Grove density added per affected rival territory per tick (1–20).
- `grove_offensive_max_zones_per_tick`: maximum rival territories pressured by Grove per tick (1–10).

The diagnostic snapshot is written to the AML log, not drawn as an on-screen HUD overlay. Slots are shown as raw indices 0–9 to avoid assigning incorrect gang names.

## Current scope
- Autonomous rival attack scheduling against Grove territories.
- Grove creates an off-screen attack order and green radar marker for an adjacent Ballas/Vagos territory.
- The physical Grove offensive battle starts only after the player enters the marked target territory. It uses GTA SA's native Gang Wars battle-wave system, so actual gang members spawn and fight in the loaded area.
- If the player dies during that Grove offensive battle, the defending gang receives the configured strength bonus.
- If the native battle is won, the configured Grove attack strength is transferred from the strongest defending gang to Grove; the territory becomes Grove-controlled when rival density is depleted.
- Off-screen rival pressure on Grove-influenced territories remains a strategic density simulation, not visible NPC combat.
- Periodic density diagnostics are written to the AML log.

## Build and install
GitHub Actions builds the ARM64 shared library and packages the editable INI. Install `libGangWarsOverhaul.so` in AML's mods folder and the INI in AML's config folder.
