#pragma once

#include <cmath>
#include <cstdint>

namespace ragdoll {

constexpr int kMaxBones = 32;
constexpr float kPi = 3.14159265358979323846f;

struct Vec3 {
    float x, y, z;
};

inline Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 Mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}
inline float Length(Vec3 a) { return std::sqrt(Dot(a, a)); }
inline bool Finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline float Clamp(float value, float low, float high) {
    return value < low ? low : (value > high ? high : value);
}
inline Vec3 Normalize(Vec3 value, Vec3 fallback = {0.0f, 0.0f, 1.0f}) {
    const float length = Length(value);
    return length > 0.0001f && std::isfinite(length) ? Mul(value, 1.0f / length) : fallback;
}

struct Particle {
    Vec3 position{};
    Vec3 previous{};
    Vec3 restBendDirection{};
    float restLength = 0.0f;
    float inverseMass = 1.0f;
    float radius = 0.04f;
    float maxBendRadians = kPi;
    int parent = -1;
    bool enabled = false;
};

struct Solver {
    Particle particles[kMaxBones]{};
    int count = 0;
    int root = -1;
    float floorZ = -1.0e9f;
    bool ready = false;
};

inline void Reset(Solver& s) {
    s = Solver{};
}

inline bool Initialize(Solver& s, const Vec3* positions, const bool* present,
                       const int* parents, int count, int root, float floorZ,
                       const float* inverseMasses = nullptr,
                       const float* radii = nullptr,
                       const float* maxBendRadians = nullptr) {
    Reset(s);
    if (!positions || !present || !parents || count <= 0 || count > kMaxBones ||
        root < 0 || root >= count || !present[root] || !Finite(positions[root]) ||
        !std::isfinite(floorZ)) return false;

    s.count = count;
    s.root = root;
    s.floorZ = floorZ;
    for (int i = 0; i < count; ++i) {
        if (!present[i] || !Finite(positions[i])) continue;
        Particle& p = s.particles[i];
        p.position = positions[i];
        p.previous = positions[i];
        p.enabled = true;
        p.parent = parents[i];
        p.inverseMass = inverseMasses && std::isfinite(inverseMasses[i])
            ? Clamp(inverseMasses[i], 0.0f, 4.0f) : 1.0f;
        p.radius = radii && std::isfinite(radii[i]) ? Clamp(radii[i], 0.0f, 0.35f) : 0.04f;
        p.maxBendRadians = maxBendRadians && std::isfinite(maxBendRadians[i])
            ? Clamp(maxBendRadians[i], 0.0f, kPi) : kPi;
        if (i == root) {
            p.parent = -1;
            p.inverseMass = 0.0f;
            p.maxBendRadians = kPi;
        } else if (p.parent < 0 || p.parent >= count || !present[p.parent] || p.parent == i) {
            p.parent = -1;
        } else {
            const float len = Length(Sub(positions[i], positions[p.parent]));
            if (!(len > 0.001f) || !std::isfinite(len)) p.parent = -1;
            else p.restLength = len;
        }
    }

    // Preserve the initial bend plane so elbow/knee limits do not choose a
    // random direction when a limb is almost straight during the first impact.
    for (int i = 0; i < count; ++i) {
        Particle& child = s.particles[i];
        if (!child.enabled || child.parent < 0) continue;
        const Particle& joint = s.particles[child.parent];
        if (!joint.enabled || joint.parent < 0) continue;
        const Particle& grandParent = s.particles[joint.parent];
        const Vec3 incoming = Normalize(Sub(joint.position, grandParent.position));
        const Vec3 outgoing = Normalize(Sub(child.position, joint.position));
        Vec3 bend = Sub(outgoing, Mul(incoming, Dot(incoming, outgoing)));
        if (Length(bend) < 0.0001f) {
            bend = Cross(incoming, {0.0f, 1.0f, 0.0f});
            if (Length(bend) < 0.0001f) bend = Cross(incoming, {1.0f, 0.0f, 0.0f});
        }
        child.restBendDirection = Normalize(bend, {1.0f, 0.0f, 0.0f});
    }

    s.particles[root].parent = -1;
    s.ready = true;
    return true;
}

inline void TranslateParticles(Solver& s, Vec3 delta) {
    if (!s.ready || !Finite(delta)) return;
    for (int i = 0; i < s.count; ++i) {
        Particle& p = s.particles[i];
        if (!p.enabled) continue;
        p.position = Add(p.position, delta);
        p.previous = Add(p.previous, delta);
    }
}

inline void Translate(Solver& s, Vec3 delta) {
    if (!s.ready || !Finite(delta)) return;
    TranslateParticles(s, delta);
    s.floorZ += delta.z;
}

inline void AnchorRoot(Solver& s, Vec3 position) {
    if (!s.ready || s.root < 0 || !Finite(position)) return;
    Particle& root = s.particles[s.root];
    const Vec3 delta = Sub(position, root.position);
    // The native ped owns world translation and collision. The articulated
    // body follows it without translating the fixed world ground plane.
    TranslateParticles(s, delta);
    root.position = position;
    root.previous = position;
}

inline void ApplyImpulse(Solver& s, Vec3 direction, Vec3 impactPoint,
                         float strength, float lift, float velocityWindowSeconds,
                         float angularImpulse) {
    if (!s.ready || !Finite(direction) || !Finite(impactPoint) ||
        !std::isfinite(strength) || !std::isfinite(lift) ||
        !std::isfinite(angularImpulse) || !std::isfinite(velocityWindowSeconds) ||
        !(velocityWindowSeconds > 0.0f) || strength < 0.0f) return;

    direction = Normalize(direction, {0.0f, 0.0f, 0.0f});
    if (Length(direction) < 0.0001f) return;

    const Vec3 center = s.particles[s.root].position;
    const Vec3 impulse = Mul(direction, strength);
    const Vec3 torque = Mul(Cross(Sub(impactPoint, center), impulse), angularImpulse * 0.22f);
    for (int i = 0; i < s.count; ++i) {
        Particle& p = s.particles[i];
        if (!p.enabled || i == s.root || !(p.inverseMass > 0.0f)) continue;
        const Vec3 lever = Sub(p.position, center);
        const float distance = Length(Sub(p.position, impactPoint));
        const float falloff = 1.0f / (1.0f + distance * 0.30f);
        const float massScale = std::sqrt(Clamp(p.inverseMass, 0.15f, 2.0f));
        const Vec3 linear = Mul({direction.x, direction.y, direction.z + lift / (strength > 0.01f ? strength : 1.0f)},
                                strength * 0.55f * massScale * falloff);
        const Vec3 angularVelocity = Mul(torque, 0.18f * massScale);
        const Vec3 angular = Mul(Cross(angularVelocity, lever), falloff);
        Vec3 velocity = Add(linear, angular);
        const float speed = Length(velocity);
        if (speed > 9.0f) velocity = Mul(velocity, 9.0f / speed);
        p.previous = Sub(p.position, Mul(velocity, velocityWindowSeconds));
    }
}

inline void ResolveFloorContact(Particle& p, float floorZ, float friction, float restitution) {
    const float minimumZ = floorZ + p.radius;
    if (p.position.z >= minimumZ) return;
    p.position.z = minimumZ;
    Vec3 velocity = Sub(p.position, p.previous);
    if (velocity.z < 0.0f) velocity.z = -velocity.z * restitution;
    velocity.x *= (1.0f - friction);
    velocity.y *= (1.0f - friction);
    p.previous = Sub(p.position, velocity);
}

inline void SolveDistanceConstraint(Particle& child, Particle& parent, float stiffness) {
    if (!(child.restLength > 0.001f)) return;
    const Vec3 delta = Sub(child.position, parent.position);
    const float length = Length(delta);
    if (!(length > 0.0001f) || !std::isfinite(length)) return;
    const float weightSum = child.inverseMass + parent.inverseMass;
    if (!(weightSum > 0.0001f)) return;
    const Vec3 correction = Mul(delta, ((length - child.restLength) / length) * stiffness);
    parent.position = Add(parent.position, Mul(correction, parent.inverseMass / weightSum));
    child.position = Sub(child.position, Mul(correction, child.inverseMass / weightSum));
}

inline void SolveSelfCollision(Solver& s, float strength = 0.85f) {
    if (!s.ready || !std::isfinite(strength)) return;
    strength = Clamp(strength, 0.0f, 1.0f);
    if (strength <= 0.0f) return;

    for (int i = 0; i < s.count; ++i) {
        Particle& a = s.particles[i];
        if (!a.enabled || !(a.radius > 0.0f)) continue;
        for (int j = i + 1; j < s.count; ++j) {
            Particle& b = s.particles[j];
            if (!b.enabled || !(b.radius > 0.0f) || a.parent == j || b.parent == i) continue;
            const float weightSum = a.inverseMass + b.inverseMass;
            if (!(weightSum > 0.0001f)) continue;

            const Vec3 delta = Sub(b.position, a.position);
            const float distance = Length(delta);
            const float minimumDistance = a.radius + b.radius;
            if (!std::isfinite(distance) || distance >= minimumDistance) continue;

            const Vec3 fallback = ((i + j) & 1) ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 1.0f, 0.0f};
            const Vec3 normal = Normalize(delta, fallback);
            const Vec3 correction = Mul(normal, (minimumDistance - distance) * strength);
            a.position = Sub(a.position, Mul(correction, a.inverseMass / weightSum));
            b.position = Add(b.position, Mul(correction, b.inverseMass / weightSum));
        }
    }
}

inline void SolveBendLimit(Solver& s, int childIndex, float stiffness) {
    Particle& child = s.particles[childIndex];
    if (!child.enabled || child.parent < 0 || child.maxBendRadians >= kPi - 0.0001f ||
        !(child.restLength > 0.001f)) return;
    Particle& joint = s.particles[child.parent];
    if (!joint.enabled || joint.parent < 0) return;
    Particle& grandParent = s.particles[joint.parent];

    const Vec3 incoming = Normalize(Sub(joint.position, grandParent.position));
    Vec3 outgoing = Normalize(Sub(child.position, joint.position));
    const float cosine = Clamp(Dot(incoming, outgoing), -1.0f, 1.0f);
    const float angle = std::acos(cosine);
    if (!std::isfinite(angle) || angle <= child.maxBendRadians) return;

    Vec3 bend = Sub(outgoing, Mul(incoming, cosine));
    if (Length(bend) < 0.0001f) bend = child.restBendDirection;
    bend = Normalize(bend, {1.0f, 0.0f, 0.0f});
    const Vec3 desiredDirection = Normalize(Add(
        Mul(incoming, std::cos(child.maxBendRadians)),
        Mul(bend, std::sin(child.maxBendRadians))));
    const Vec3 desiredChild = Add(joint.position, Mul(desiredDirection, child.restLength));
    const Vec3 correction = Mul(Sub(desiredChild, child.position), stiffness);
    const float weightSum = child.inverseMass + joint.inverseMass;
    if (!(weightSum > 0.0001f)) return;
    child.position = Add(child.position, Mul(correction, child.inverseMass / weightSum));
    joint.position = Sub(joint.position, Mul(correction, joint.inverseMass / weightSum));
}

inline void Step(Solver& s, float dt, float gravity, float damping,
                 int iterations, float jointStiffness = 0.82f,
                 float groundFriction = 0.68f, float groundRestitution = 0.06f) {
    if (!s.ready || !std::isfinite(dt) || dt <= 0.0f || dt > 0.08f ||
        !std::isfinite(gravity) || !std::isfinite(damping) ||
        !std::isfinite(jointStiffness) || !std::isfinite(groundFriction) ||
        !std::isfinite(groundRestitution)) return;
    damping = Clamp(damping, 0.0f, 1.0f);
    jointStiffness = Clamp(jointStiffness, 0.1f, 1.0f);
    groundFriction = Clamp(groundFriction, 0.0f, 1.0f);
    groundRestitution = Clamp(groundRestitution, 0.0f, 0.35f);
    if (iterations < 1) iterations = 1;
    if (iterations > 16) iterations = 16;

    Particle& root = s.particles[s.root];
    const Vec3 anchor = root.position;
    const float damp = std::pow(damping, dt * 30.0f);
    const float gravityStep = gravity * dt * dt;

    for (int i = 0; i < s.count; ++i) {
        Particle& p = s.particles[i];
        if (!p.enabled || i == s.root) continue;
        if (!Finite(p.position) || !Finite(p.previous)) {
            p.position = anchor;
            p.previous = anchor;
            continue;
        }
        const Vec3 velocity = Mul(Sub(p.position, p.previous), damp);
        const Vec3 old = p.position;
        p.position = Add(Add(p.position, velocity), {0.0f, 0.0f, -gravityStep});
        p.previous = old;
        ResolveFloorContact(p, s.floorZ, groundFriction, groundRestitution);
    }

    for (int pass = 0; pass < iterations; ++pass) {
        for (int i = 0; i < s.count; ++i) {
            Particle& child = s.particles[i];
            if (!child.enabled || child.parent < 0) continue;
            Particle& parent = s.particles[child.parent];
            if (!parent.enabled) continue;
            SolveDistanceConstraint(child, parent, jointStiffness);
        }
        for (int i = 0; i < s.count; ++i) SolveBendLimit(s, i, jointStiffness);
        SolveSelfCollision(s);
        root.position = anchor;
        root.previous = anchor;
        for (int i = 0; i < s.count; ++i) {
            Particle& p = s.particles[i];
            if (p.enabled && i != s.root) ResolveFloorContact(p, s.floorZ, groundFriction, groundRestitution);
        }
    }
}

} // namespace ragdoll
