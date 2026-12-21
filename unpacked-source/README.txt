GTA4 Ragdoll — Euphoria-inspired physics prototype for GTA SA Android AML ARM64

This project is a custom articulated-particle ragdoll approximation. It is not
Rockstar's Euphoria middleware and cannot reproduce every GTA IV behavior.

Build requirements: Android NDK r27d, AML headers, and the pinned GTA SA
Android AML-PSDK revision. From the extracted project root:

  ndk-build NDK_PROJECT_PATH=. APP_BUILD_SCRIPT=./jni/Android.mk NDK_APPLICATION_MK=./jni/Application.mk NDK_LIBS_OUT=./output

Expected library: output/arm64-v8a/libGTA4Ragdoll.so

Install after a successful build:
  libGTA4Ragdoll.so -> AML mods folder
  GTA4Ragdoll.ini   -> AML configs folder

The source includes per-bone mass and joint limits, sphere-based self-collision,
floor friction/restitution, swept world contacts, and strict solver tests with
sanitzer checks. A successful
source test is not proof of a successful Android NDK build or in-game result;
see VALIDATION.txt for the exact verification status.
