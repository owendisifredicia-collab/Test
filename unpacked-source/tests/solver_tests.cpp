#include "../jni/ragdoll_solver.h"
#include "../jni/ragdoll_anatomy.h"
#include "../jni/ragdoll_hanim.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

using namespace ragdoll;

static float DegToRad(float degrees) { return degrees * kPi / 180.0f; }

struct MockHAnimNode {
    int nodeID;
    int nodeIndex;
    int flags;
};

static void TestDffHierarchyMapping() {
    const MockHAnimNode nodes[4] = {
        {2, 2, static_cast<int>(ragdoll_hanim::kPushParentMatrix)},
        {3, 0, static_cast<int>(ragdoll_hanim::kPushParentMatrix)},
        {99, 3, static_cast<int>(ragdoll_hanim::kPopParentMatrix)},
        {21, 1, static_cast<int>(ragdoll_hanim::kPopParentMatrix)}
    };
    int matrixIndex[4]{};
    int parentEntry[4]{};
    int subtreeEnd[4]{};
    assert(ragdoll_hanim::BuildHierarchyMap(
        nodes, 4, 4, matrixIndex, parentEntry, subtreeEnd));
    const int expectedMatrix[4] = {2, 0, 3, 1};
    const int expectedParent[4] = {-1, 0, 1, 0};
    const int expectedEnd[4] = {3, 2, 2, 3};
    for (int i = 0; i < 4; ++i) {
        assert(matrixIndex[i] == expectedMatrix[i]);
        assert(parentEntry[i] == expectedParent[i]);
        assert(subtreeEnd[i] == expectedEnd[i]);
    }

    const int ancestry[8] = {-1, 0, 1, 2, 1, 4, 1, 6};
    const int selectedEntries[5] = {1, 3, 4, 5, 7};
    int physicalParents[5]{};
    assert(ragdoll_hanim::BuildBoneParentMap(
        selectedEntries, 5, ancestry, 8, physicalParents));
    const int expectedPhysicalParents[5] = {-1, 0, 0, 2, 0};
    for (int i = 0; i < 5; ++i)
        assert(physicalParents[i] == expectedPhysicalParents[i]);
}

static void TestInvalidDffHierarchyRejected() {
    int matrixIndex[3]{};
    int parentEntry[3]{};
    int subtreeEnd[3]{};
    const MockHAnimNode duplicateIndex[3] = {
        {2, 0, 0}, {3, 0, 0}, {4, 2, 0}
    };
    assert(!ragdoll_hanim::BuildHierarchyMap(
        duplicateIndex, 3, 3, matrixIndex, parentEntry, subtreeEnd));

    const MockHAnimNode unclosedParent[2] = {
        {2, 0, static_cast<int>(ragdoll_hanim::kPushParentMatrix)}, {3, 1, 0}
    };
    assert(!ragdoll_hanim::BuildHierarchyMap(
        unclosedParent, 2, 3, matrixIndex, parentEntry, subtreeEnd));

    const MockHAnimNode popWithoutPush[1] = {
        {2, 0, static_cast<int>(ragdoll_hanim::kPopParentMatrix)}
    };
    assert(!ragdoll_hanim::BuildHierarchyMap(
        popWithoutPush, 1, 3, matrixIndex, parentEntry, subtreeEnd));
}

static float BendAngle(const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 incoming = Normalize(Sub(b, a));
    const Vec3 outgoing = Normalize(Sub(c, b));
    return std::acos(Clamp(Dot(incoming, outgoing), -1.0f, 1.0f));
}

static void TestAnatomicalMassProfile() {
    using namespace ragdoll_anatomy;
    assert(kSegmentCount == 25);
    assert(std::fabs(TotalArticulatedMassKg() - kNominalArticulatedMassKg) < 0.01f);
    assert(kSegmentMassKg[0] > 0.0f); // pelvis is dynamic for corpses
    for (int i = 1; i < kSegmentCount; ++i)
        assert(std::isfinite(kSegmentMassKg[i]) && kSegmentMassKg[i] > 0.0f);
    assert(kSegmentMassKg[1] > kSegmentMassKg[6]); // trunk link outweighs head link
    assert(std::fabs(kSegmentMassKg[8] - kSegmentMassKg[13]) < 0.001f); // symmetric arms
    assert(std::fabs(kSegmentMassKg[17] - kSegmentMassKg[21]) < 0.001f); // symmetric thighs
}

static void TestWeightedBoneConstraintsAndFloor() {
    Solver s;
    const Vec3 pos[3] = {{0,0,1}, {0,0,0}, {0,0,-1}};
    const bool present[3] = {true,true,true};
    const int parent[3] = {-1,0,1};
    const float inverseMass[3] = {0.0f, 0.6f, 1.4f};
    const float radius[3] = {0.12f, 0.08f, 0.06f};
    assert(Initialize(s, pos, present, parent, 3, 0, -1.0f, inverseMass, radius));
    ApplyImpulse(s, {1,0,0}, {0,0,0.5f}, 4.0f, 0.6f, 0.033f, 1.5f);
    for (int i=0;i<180;i++) Step(s, 1.0f/60.0f, 9.81f, 0.97f, 10);
    assert(std::fabs(Length(Sub(s.particles[1].position,s.particles[0].position))-1.0f) < 0.04f);
    assert(std::fabs(Length(Sub(s.particles[2].position,s.particles[1].position))-1.0f) < 0.04f);
    for (int i=1;i<3;i++) assert(s.particles[i].position.z >= s.floorZ + s.particles[i].radius - 0.001f);
    assert(Finite(s.particles[1].position) && Finite(s.particles[2].position));
}


static void TestInverseMassDistribution() {
    Solver s;
    const Vec3 pos[3] = {{0,0,0}, {0,0,1}, {0,0,2}};
    const bool present[3] = {true,true,true};
    const int parent[3] = {-1,0,1};
    const float inverseMass[3] = {0.0f, 0.25f, 1.0f};
    assert(Initialize(s, pos, present, parent, 3, 0, -10.0f, inverseMass));
    s.particles[2].position.z += 0.5f;
    s.particles[2].previous = s.particles[2].position;
    const float jointBefore = s.particles[1].position.z;
    const float childBefore = s.particles[2].position.z;
    Step(s, 1.0f/30.0f, 0.0f, 1.0f, 1, 1.0f, 0.0f, 0.0f);
    const float jointMove = std::fabs(s.particles[1].position.z - jointBefore);
    const float childMove = std::fabs(s.particles[2].position.z - childBefore);
    assert(childMove > jointMove * 2.0f);
}

static void TestRootAnchorPreservesWorldFloor() {
    Solver s;
    const Vec3 pos[2] = {{1,2,3},{1,2,2}};
    const bool present[2] = {true,true};
    const int parent[2] = {-1,0};
    assert(Initialize(s, pos, present, parent, 2, 0, 1.8f));
    AnchorRoot(s, {4,5,6});
    assert(std::fabs(s.particles[0].position.x-4.0f)<1e-6f);
    assert(std::fabs(s.particles[1].position.x-4.0f)<1e-6f);
    assert(std::fabs(s.floorZ-1.8f)<1e-6f);
    Step(s, 1.0f/30.0f, 9.81f, 0.98f, 4);
    assert(std::fabs(s.particles[0].position.z-6.0f)<1e-6f);
}

static void TestJointBendLimit() {
    Solver s;
    const Vec3 pos[3] = {{0,0,3},{0,0,2},{0,0,1}};
    const bool present[3] = {true,true,true};
    const int parent[3] = {-1,0,1};
    const float limits[3] = {kPi,kPi,DegToRad(35.0f)};
    assert(Initialize(s, pos, present, parent, 3, 0, -10.0f, nullptr, nullptr, limits));
    // Force the lower link far outside its allowed cone.
    s.particles[2].position = {2.0f,0.0f,2.0f};
    s.particles[2].previous = s.particles[2].position;
    for (int i=0;i<20;i++) Step(s, 1.0f/60.0f, 0.0f, 1.0f, 12, 0.95f, 0.0f, 0.0f);
    const float angle = BendAngle(s.particles[0].position,
                                  s.particles[1].position,
                                  s.particles[2].position);
    assert(angle <= DegToRad(35.0f) + DegToRad(3.0f));
    assert(std::fabs(Length(Sub(s.particles[2].position,s.particles[1].position))-1.0f) < 0.05f);
}

static void TestFullBoneSubsetStress() {
    constexpr int count = 25;
    Vec3 positions[count]{};
    bool present[count]{};
    int parents[count] = {-1,0,1,2,3,4,5,2,7,8,9,10,2,12,13,14,15,0,17,18,19,0,21,22,23};
    float inverseMass[count]{};
    float radii[count]{};
    float bends[count]{};
    for (int i = 0; i < count; ++i) {
        present[i] = true;
        inverseMass[i] = i == 0 ? 0.0f : 0.8f + 0.02f * static_cast<float>(i % 6);
        radii[i] = 0.035f + 0.003f * static_cast<float>(i % 5);
        bends[i] = DegToRad(150.0f);
        positions[i] = {0.03f * static_cast<float>(i % 3), 0.02f * static_cast<float>(i % 5),
                        1.0f - 0.045f * static_cast<float>(i)};
        if (parents[i] >= 0) {
            positions[i].x += positions[parents[i]].x;
            positions[i].y += positions[parents[i]].y;
            positions[i].z = positions[parents[i]].z - 0.07f;
        }
    }
    Solver s;
    assert(Initialize(s, positions, present, parents, count, 0, -0.9f,
                      inverseMass, radii, bends));
    ApplyImpulse(s, {0.8f, -0.2f, 0.3f}, {0.0f, 0.0f, 0.4f}, 4.5f, 0.5f, 0.02f, 1.4f);
    for (int frame = 0; frame < 900; ++frame) {
        Step(s, 1.0f / 50.0f, 9.81f, 0.965f, 12, 0.82f, 0.68f, 0.06f);
        assert(Finite(s.particles[0].position));
        for (int i = 1; i < count; ++i) {
            assert(Finite(s.particles[i].position));
            if (s.particles[i].parent >= 0) {
                const float actual = Length(Sub(s.particles[i].position, s.particles[s.particles[i].parent].position));
                assert(std::fabs(actual - s.particles[i].restLength) < 0.10f);
            }
            assert(s.particles[i].position.z >= s.floorZ + s.particles[i].radius - 0.001f);
        }
    }
}

static void TestSelfCollisionAndMassWeighting() {
    Solver s;
    const Vec3 positions[3] = {{0,0,0}, {0.03f,0,1}, {0.08f,0,1}};
    const bool present[3] = {true,true,true};
    const int parents[3] = {-1,0,0};
    const float inverseMasses[3] = {0.0f,1.0f,0.25f};
    const float radii[3] = {0.0f,0.10f,0.10f};
    assert(Initialize(s, positions, present, parents, 3, 0, -10.0f, inverseMasses, radii));
    const Vec3 aBefore = s.particles[1].position;
    const Vec3 bBefore = s.particles[2].position;
    SolveSelfCollision(s, 1.0f);
    const Vec3 aMove = Sub(s.particles[1].position, aBefore);
    const Vec3 bMove = Sub(s.particles[2].position, bBefore);
    assert(Length(Sub(s.particles[2].position, s.particles[1].position)) >= 0.199f);
    assert(Length(aMove) > Length(bMove) * 3.5f);
}

static void TestAngularImpulseChangesPose() {
    const Vec3 pos[3] = {{0,0,3}, {0,0,2}, {0,0,1}};
    const bool present[3] = {true,true,true};
    const int parent[3] = {-1,0,1};
    Solver withAngular, withoutAngular;
    assert(Initialize(withAngular, pos, present, parent, 3, 0, 0.0f));
    assert(Initialize(withoutAngular, pos, present, parent, 3, 0, 0.0f));
    ApplyImpulse(withAngular, {1,0,0}, {0,0,3.5f}, 4.0f, 0.5f, 0.033f, 2.0f);
    ApplyImpulse(withoutAngular, {1,0,0}, {0,0,3.5f}, 4.0f, 0.5f, 0.033f, 0.0f);
    Step(withAngular, 1.0f/30.0f, 9.81f, 0.985f, 12);
    Step(withoutAngular, 1.0f/30.0f, 9.81f, 0.985f, 12);
    const float difference = Length(Sub(withAngular.particles[1].position, withoutAngular.particles[1].position));
    assert(difference > 0.0001f);
}

static void TestInvalidInputs() {
    Solver s;
    const Vec3 pos[1] = {{0,0,0}};
    const bool present[1] = {true};
    const int parent[1] = {-1};
    assert(!Initialize(s, pos, present, parent, 1, 2, 0.0f));
    assert(Initialize(s, pos, present, parent, 1, 0, 0.0f));
    ApplyImpulse(s, {1,0,0}, {0,0,0}, 1.0f, 1.0f,
                 std::numeric_limits<float>::infinity(), 1.0f);
    assert(Finite(s.particles[0].previous));
    const Vec3 before = s.particles[0].position;
    Step(s, 0.2f, 9.81f, 0.98f, 4);
    assert(Length(Sub(before,s.particles[0].position)) < 1e-6f);
    Step(s, 1.0f/30.0f, std::numeric_limits<float>::quiet_NaN(), 0.98f, 4);
    assert(Length(Sub(before,s.particles[0].position)) < 1e-6f);
}

int main() {
    TestDffHierarchyMapping();
    TestInvalidDffHierarchyRejected();
    TestAnatomicalMassProfile();
    TestWeightedBoneConstraintsAndFloor();
    TestInverseMassDistribution();
    TestRootAnchorPreservesWorldFloor();
    TestJointBendLimit();
    TestFullBoneSubsetStress();
    TestSelfCollisionAndMassWeighting();
    TestAngularImpulseChangesPose();
    TestInvalidInputs();
    std::puts("ragdoll solver tests: PASS");
    return 0;
}
