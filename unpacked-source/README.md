# GTA4 Ragdoll — GTA SA Android / AML ARM64

An Euphoria-inspired articulated ragdoll overlay for GTA San Andreas Android 2.10 (ARM64). It uses AML/PSDK RenderWare/HAnim access and avoids guessed ped or matrix offsets.

## Physics model

- 25-bone stock pedestrian subset with per-bone inverse mass, collision radius, and joint bend limits.
- Verlet integration at a bounded fixed timestep, with gravity and velocity damping.
- Mass-weighted bone-length constraints and bend-cone limits for the spine, arms, elbows, hips, knees, ankles, and feet.
- Impacts are applied across the articulated body with distance falloff and a torque-derived angular component. GTA's native ped root still receives a smaller bounded force so the entire ped can translate and use the game's own main collision handling.
- Per-bone floor contact uses collision radii, friction, and low restitution. Non-adjacent bone spheres also resolve self-penetration with inverse-mass weighting. Swept PSDK line-of-sight contacts resolve selected moving limbs against buildings, vehicles, and objects. A recovery blend fades the skeletal override back to the game's current animated pose instead of cutting off instantly.
- Fixed-size arrays and capped active peds/solver passes keep per-frame work bounded.

## Important limitation

This is **not Rockstar's Euphoria engine** and cannot reproduce GTA IV's complete active ragdoll behavior. The mod has no access to GTA IV's rigid-body solver, muscle/behavior controllers, contact manifolds, balance controller, or authored get-up system. The pelvis/root and primary collision remain owned by GTA SA. Limb collision uses swept point traces plus per-bone radii, with simplified non-adjacent bone-sphere self-collision; it is not a full capsule manifold or a complete ped-to-ped contact solver, and may miss contacts that begin already deeply embedded in geometry. The current event trigger is the PSDK ped damage-response callback, so scripted falls that bypass that callback may not activate it.

The result is a more physically articulated and weight-differentiated response within GTA SA's exposed skeletal/render hooks, not a literal GTA IV port. Models that lack the expected HAnim bone tags or use `LOCALSPACEMATRICES` are skipped safely.

## Configuration

The mod creates `GTA4Ragdoll.ini` in AML's config directory on first launch. A copy is included under `GTA4Ragdoll.ini`. Restart the game after editing.

| Section | Key | Default | Meaning |
|---|---|---:|---|
| General | `Enabled` | `1` | Master switch |
| General | `PlayerEnabled` | `1` | Enable for the player |
| General | `NPCEnabled` | `1` | Enable for NPCs |
| Triggers | `DamageTrigger` | `1` | General qualifying damage responses |
| Triggers | `VehicleImpact` | `1` | Vehicle-inflicted damage / moving-vehicle jump-out damage |
| Triggers | `DeathTrigger` | `1` | Allow ragdoll on lethal damage |
| Triggers | `WorldCollision` | `1` | Trace limb contacts against buildings, vehicles and objects |
| Performance | `MaxActivePeds` | `4` | Simultaneous ragdolls (1–8) |
| Performance | `ActivationRadius` | `42.0` | Maximum distance from player, in game units |
| Performance | `UpdateIntervalMs` | `20` | Physics tick (16–66 ms) |
| Performance | `SolverIterations` | `12` | Constraint passes per tick (2–16) |
| Physics | `DurationMs` | `3000` | Full ragdoll override duration |
| Physics | `RecoveryBlendMs` | `750` | Blend duration back to vanilla animation (0 disables blending) |
| Physics | `MinDamage` | `7.0` | Minimum raw damage to trigger |
| Physics | `Gravity` | `9.81` | Downward acceleration in solver space |
| Physics | `Damping` | `0.965` | Verlet velocity retention |
| Physics | `JointStiffness` | `0.82` | Bone-length and bend constraint stiffness |
| Physics | `GroundFriction` | `0.68` | Tangential velocity removed at the floor |
| Physics | `GroundRestitution` | `0.06` | Small vertical bounce at floor contact |
| Physics | `ImpactStrength` | `3.8` | Articulated-body impact velocity scale |
| Physics | `UpwardImpulse` | `0.6` | Additional vertical impact component |
| Physics | `AngularImpulse` | `1.65` | Torque-derived rotation from the impact point |
| Physics | `RootForceMultiplier` | `0.10` | Scales force sent to GTA's native ped root controller (0 disables it) |

All numeric settings are clamped when loaded. The default impact/root values are lower than the previous build to reduce the overly light, over-launched response. They still require in-game tuning for the exact device, ped model, and damage source.

## Build

GitHub Actions builds an ARM64 AML shared library and packages the editable INI. It pins AML and AML-PSDK header revisions and uses Android NDK r27d. The build runs strict host solver tests, AddressSanitizer/UndefinedBehaviorSanitizer tests, and the Android NDK build.

For a local build, prepare Android NDK r27d, AML headers in `include/mod/`, and AML PSDK in `external/aml-psdk/`. Then run:

```sh
ndk-build NDK_PROJECT_PATH=. APP_BUILD_SCRIPT=./jni/Android.mk \
  NDK_APPLICATION_MK=./jni/Application.mk NDK_LIBS_OUT=./output
```

The shared library is `output/arm64-v8a/libGTA4Ragdoll.so`.

## Test status

Host solver tests cover mass-weighted constraints, root anchoring, bend limits, floor contacts, long-run stability, angular impact, and invalid inputs. These do not prove correct skeleton mapping or realistic motion in the game. A successful GitHub NDK build verifies compilation and packaging only; actual GTA SA Android 2.10 gameplay, performance, ped-model compatibility, and visual quality must still be tested in-game.
