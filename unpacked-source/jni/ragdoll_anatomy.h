#pragma once

namespace ragdoll_anatomy {

// Approximate adult human segment masses in kilograms, mapped to the 25-link
// GTA SA HAnim subset. Index 0 is the pelvis: kinematic for living peds,
// dynamic for corpses. All links including pelvis sum to 80.0 kg; runtime scaling supports different body
// mass presets without changing the anatomical proportions.
constexpr int kSegmentCount = 25;
constexpr float kNominalArticulatedMassKg = 80.0f;
constexpr float kSegmentMassKg[kSegmentCount] = {
    10.2f, // pelvis body (dynamic for corpses)
    15.0f, 8.0f, 5.0f, 3.0f, 1.5f, 4.5f,  // torso, neck, head chain
    0.95f, 2.10f, 1.30f, 0.45f, 0.15f,    // left shoulder/arm/hand
    0.95f, 2.10f, 1.30f, 0.45f, 0.15f,    // right shoulder/arm/hand
    7.00f, 3.20f, 1.10f, 0.15f,           // left thigh/leg/foot
    7.00f, 3.20f, 1.10f, 0.15f            // right thigh/leg/foot
};

constexpr float TotalArticulatedMassKg() {
    float total = 0.0f;
    for (int i = 0; i < kSegmentCount; ++i) total += kSegmentMassKg[i];
    return total;
}

static_assert(TotalArticulatedMassKg() > 79.99f &&
              TotalArticulatedMassKg() < 80.01f,
              "human segment masses must total approximately 80.0 kg");

} // namespace ragdoll_anatomy
