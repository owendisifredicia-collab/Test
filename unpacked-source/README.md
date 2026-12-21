# GTA4 Ragdoll — GTA SA Android / AML ARM64

An Euphoria-inspired articulated ragdoll overlay for GTA San Andreas Android 2.10 (ARM64). It uses AML/PSDK RenderWare/HAnim access and avoids guessed ped or matrix offsets.

## Physics model

- 25-bone stock pedestrian subset with per-bone inverse mass, collision radius, and joint bend limits.
- Jolt Physics 5.7.0 simulates a 25-part rigid-body rig: pelvis anchor plus capsule-shaped limb/spine segments.
- Adjacent segments connect through 3D swing-twist constraints with anatomical swing/twist limits and low passive angular friction. No pose motor pulls limbs back toward the standing bind pose after impact.
- Damage responses use the hit-zone to select a local impact point for bullets, fists and other damage. Separate state triggers cover falls, burning and death; physical collision polling adds ped/vehicle body impacts.
- The pelvis anchor follows the CPed world transform, not the changing vanilla fall/get-up pelvis animation. Visual HAnim joints are both rotated and translated to the simulated Jolt joint positions.
- A live ragdoll remains fully physical while prone or dead. Blending to the stock GTA SA get-up animation begins only when the ped enters GETUP (or returns to standing after a non-fall stagger).
- Jolt handles limb-to-limb and ragdoll-to-ragdoll rigid-body contacts. Native San Andreas geometry is bridged through swept/vertical PSDK line-of-sight probes, followed by friction/restitution response; this is not a full Jolt mesh-contact manifold.
- Fixed-size arrays, a single-thread Jolt job system, a fixed timestep, and capped active peds keep work bounded for Android.

## Important limitation

This is **not Rockstar's Euphoria engine** and cannot reproduce GTA IV's complete active ragdoll behavior. The mod has no access to GTA IV's rigid-body solver, muscle/behavior controllers, contact manifolds, balance controller, or authored get-up system. The pelvis/root and primary collision remain owned by GTA SA. Limb collision uses swept point traces plus per-bone radii, with simplified non-adjacent bone-sphere self-collision; it is not a full capsule manifold or a complete ped-to-ped contact solver, and may miss contacts that begin already deeply embedded in geometry. Damage is detected by the PSDK ped damage-response callback; falls, burning and strong ped/vehicle physical collisions are detected separately from CPed state and collision data. Physical collision detection is best-effort polling of GTA's last-collision fields, not a custom full-body collision callback.

The result is a more physically articulated and weight-differentiated response within GTA SA's exposed skeletal/render hooks, not a literal GTA IV port. The stock GTA SA get-up animation remains the recovery animation. Models that lack the expected HAnim bone tags or use `LOCALSPACEMATRICES` are skipped safely.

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
| Triggers | `FallTrigger` | `1` | Trigger ragdoll when GTA enters FALL / downed STAGGER |
| Triggers | `FireTrigger` | `1` | Trigger and add periodic flailing impulses while burning |
| Triggers | `PedCollisionTrigger` | `1` | Detect strong physical hits involving another ped or vehicle |
| Triggers | `WorldCollision` | `1` | Trace limb contacts against buildings, vehicles and objects |
| Performance | `MaxActivePeds` | `4` | Simultaneous ragdolls (1–8) |
| Performance | `ActivationRadius` | `42.0` | Maximum distance from player, in game units |
| Performance | `UpdateIntervalMs` | `20` | Physics tick (16–66 ms) |
| Performance | `SolverIterations` | `12` | Jolt velocity solver steps per tick (2–16); position steps are derived from this |
| Physics | `RecoveryBlendMs` | `1300` | Blend duration back to vanilla GETUP animation after the get-up state begins (0 disables blending) |
| Physics | `FireReactionIntervalMs` | `720` | Interval between small fire flailing impulses |
| Physics | `CollisionDamageThreshold` | `1.2` | Minimum GTA collision damage intensity to trigger physical ped/vehicle impact |
| Physics | `MinDamage` | `7.0` | Minimum raw damage to trigger |
| Physics | `Gravity` | `9.81` | Downward acceleration in solver space |
| Physics | `Damping` | `0.965` | Maps to linear/angular damping of Jolt rigid bodies |
| Physics | `JointStiffness` | `0.65` | Scales passive joint friction; active pose motors remain disabled |
| Physics | `GroundFriction` | `0.68` | Tangential velocity removed at the floor |
| Physics | `GroundRestitution` | `0.06` | Small vertical bounce at floor contact |
| Physics | `ImpactStrength` | `3.8` | Articulated-body impact velocity scale |
| Physics | `UpwardImpulse` | `0.6` | Additional vertical impact component |
| Physics | `AngularImpulse` | `1.65` | Scales off-centre angular impulse delivered at the impact point |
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

Host tests still cover the legacy math/constraint helpers; the Android NDK workflow additionally compiles the pinned Jolt 5.7.0 static library and links the AML ARM64 plugin. A successful build verifies compilation and packaging only. Actual GTA SA Android 2.10 gameplay, performance, ped-model compatibility, collision stability, and visual quality must still be tested in-game.
