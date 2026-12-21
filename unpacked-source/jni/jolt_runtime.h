#pragma once

#include <android/log.h>
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/Memory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <cstdarg>
#include <cstdio>
#include <new>

namespace gta4jolt {

#define JOLT_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "GTA4Ragdoll", __VA_ARGS__)
#define JOLT_LOGW(...) __android_log_print(ANDROID_LOG_WARN, "GTA4Ragdoll", __VA_ARGS__)

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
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
    JOLT_LOGI("Jolt: %s", message);
}

class World final {
public:
    bool Initialize(float gravityZ) {
        if (m_initialized) {
            m_system.SetGravity(JPH::Vec3(0.0f, 0.0f, -gravityZ));
            return true;
        }

        // Jolt allocators and worker infrastructure must be created only after
        // its default allocator and type registry have been installed.
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new (std::nothrow) JPH::Factory();
        if (!JPH::Factory::sInstance) {
            JOLT_LOGW("Jolt factory allocation failed");
            return false;
        }
        JPH::RegisterTypes();
        JPH::Trace = &gta4jolt::Trace;

        m_tempAllocator = new (std::nothrow) JPH::TempAllocatorImpl(4 * 1024 * 1024);
        m_jobSystem = new (std::nothrow) JPH::JobSystemThreadPool(1024, 128, 0);
        if (!m_tempAllocator || !m_jobSystem || !JPH::VerifyJoltVersion()) {
            JOLT_LOGW("Jolt runtime allocation or ABI check failed");
            return false;
        }

        m_system.Init(256, 0, 1024, 1024,
                      m_broadPhaseLayers,
                      m_objectVsBroadPhaseFilter,
                      m_objectLayerPairFilter);
        m_system.SetGravity(JPH::Vec3(0.0f, 0.0f, -gravityZ));
        m_initialized = true;
        JOLT_LOGI("Jolt Physics 5.7.0 initialized (ARM64, single worker)");
        return true;
    }

    void SetGravity(float gravityZ) {
        if (m_initialized)
            m_system.SetGravity(JPH::Vec3(0.0f, 0.0f, -gravityZ));
    }

    bool Step(float dt) {
        if (!m_initialized || !m_tempAllocator || !m_jobSystem ||
            !(dt > 0.0f) || dt > 0.08f)
            return false;
        const JPH::EPhysicsUpdateError errors = m_system.Update(dt, 1, m_tempAllocator, m_jobSystem);
        return errors == JPH::EPhysicsUpdateError::None;
    }

    JPH::PhysicsSystem &GetSystem() { return m_system; }
    bool IsInitialized() const { return m_initialized; }

private:
    BroadPhaseLayers m_broadPhaseLayers{};
    ObjectVsBroadPhaseFilter m_objectVsBroadPhaseFilter{};
    ObjectLayerPairFilter m_objectLayerPairFilter{};
    JPH::PhysicsSystem m_system{};
    JPH::TempAllocatorImpl *m_tempAllocator = nullptr;
    JPH::JobSystemThreadPool *m_jobSystem = nullptr;
    bool m_initialized = false;
};

inline World &GetWorld() {
    static World world;
    return world;
}

} // namespace gta4jolt
