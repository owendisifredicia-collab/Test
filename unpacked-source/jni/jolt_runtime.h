#pragma once

#include <android/log.h>
#include "diagnostics.h"
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/Memory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <cstdarg>
#include <cstdio>

namespace gta4jolt {

#define JOLT_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "GTA4Ragdoll", __VA_ARGS__)
#define JOLT_LOGW(...) __android_log_print(ANDROID_LOG_WARN, "GTA4Ragdoll", __VA_ARGS__)

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED) || defined(JPH_DEBUG_RENDERER)
    const char *GetBroadPhaseLayerName(JPH::BroadPhaseLayer) const override { return "MOVING"; }
#endif
    JPH::uint GetNumBroadPhaseLayers() const override { return 1; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer) const override {
        return JPH::BroadPhaseLayer(0);
    }
};

class ObjectVsBroadPhaseFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer, JPH::BroadPhaseLayer) const override { return true; }
};

class ObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer, JPH::ObjectLayer) const override { return true; }
};

inline void Trace(const char *format, ...) {
    char message[512]{};
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    ragdoll_diag::Write("Jolt: %s", message);
}

class World final {
public:
    bool Initialize(float gravityZ) {
        if (m_initialized) {
            m_system->SetGravity(JPH::Vec3(0.0f, 0.0f, -gravityZ));
            return true;
        }

        // Jolt allocators and worker infrastructure must be created only after
        // its default allocator and type registry have been installed.
        ragdoll_diag::Write("Jolt: verifying ABI before registration");
        JPH::Trace = &gta4jolt::Trace;
        if (!JPH::VerifyJoltVersionID()) {
            ragdoll_diag::Write("Jolt: ABI mismatch; refusing initialization");
            return false;
        }
        ragdoll_diag::Write("Jolt: registering allocator");
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::Trace = &gta4jolt::Trace;
        ragdoll_diag::Write("Jolt: registering types");
        JPH::RegisterTypes();
        ragdoll_diag::Write("Jolt: types registered");

        m_tempAllocator = new JPH::TempAllocatorImpl(4 * 1024 * 1024);
        m_jobSystem = new JPH::JobSystemSingleThreaded(1024);
        if (!m_tempAllocator || !m_jobSystem || !JPH::VerifyJoltVersionID()) {
            JOLT_LOGW("Jolt runtime allocation or ABI check failed");
            return false;
        }

        ragdoll_diag::Write("Jolt: creating physics system");
        m_system = new JPH::PhysicsSystem();
        ragdoll_diag::Write("Jolt: initializing physics system");
        m_system->Init(256, 0, 1024, 1024,
                      m_broadPhaseLayers,
                      m_objectVsBroadPhaseFilter,
                      m_objectLayerPairFilter);
        m_system->SetGravity(JPH::Vec3(0.0f, 0.0f, -gravityZ));
        m_initialized = true;
        ragdoll_diag::Write("Jolt: world ready");
        JOLT_LOGI("Jolt Physics 5.7.0 initialized (ARM64, single threaded)");
        return true;
    }

    void SetGravity(float gravityZ) {
        if (m_initialized)
            m_system->SetGravity(JPH::Vec3(0.0f, 0.0f, -gravityZ));
    }

    void SetSolverIterations(int iterations) {
        if (!m_initialized) return;
        const int clamped = iterations < 2 ? 2 : (iterations > 16 ? 16 : iterations);
        JPH::PhysicsSettings settings = m_system->GetPhysicsSettings();
        settings.mNumVelocitySteps = static_cast<JPH::uint>(clamped);
        settings.mNumPositionSteps = static_cast<JPH::uint>(clamped < 6 ? 2 : clamped / 3);
        m_system->SetPhysicsSettings(settings);
    }

    bool Step(float dt) {
        if (!m_initialized || !m_tempAllocator || !m_jobSystem ||
            !(dt > 0.0f) || dt > 0.08f)
            return false;
        const JPH::EPhysicsUpdateError errors = m_system->Update(dt, 1, m_tempAllocator, m_jobSystem);
        return errors == JPH::EPhysicsUpdateError::None;
    }

    JPH::PhysicsSystem &GetSystem() { return *m_system; }
    bool IsInitialized() const { return m_initialized; }

private:
    BroadPhaseLayers m_broadPhaseLayers{};
    ObjectVsBroadPhaseFilter m_objectVsBroadPhaseFilter{};
    ObjectLayerPairFilter m_objectLayerPairFilter{};
    JPH::PhysicsSystem *m_system = nullptr;
    JPH::TempAllocatorImpl *m_tempAllocator = nullptr;
    JPH::JobSystemSingleThreaded *m_jobSystem = nullptr;
    bool m_initialized = false;
};

inline World &GetWorld() {
    // Intentionally process-lifetime: ragdoll refs in global contexts are
    // destroyed during module teardown and still need a live PhysicsSystem.
    static World *world = new World();
    return *world;
}

} // namespace gta4jolt
