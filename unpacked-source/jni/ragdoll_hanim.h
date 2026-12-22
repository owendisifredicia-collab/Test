#pragma once

#include <cstdint>

namespace ragdoll_hanim {

constexpr int kMaxHierarchyNodes = 128;
constexpr uint32_t kPopParentMatrix = 0x1;
constexpr uint32_t kPushParentMatrix = 0x2;

// Build a traversal-entry -> matrix-index map and exact HAnim parent/subtree
// relationships. Node order and matrix-array order are separate contracts.
template <typename NodeInfo>
inline bool BuildHierarchyMap(const NodeInfo* nodes, int nodeCount, int capacity,
                              int* matrixIndexByEntry, int* parentEntryByEntry,
                              int* subtreeEndByEntry) {
    if (!nodes || !matrixIndexByEntry || !parentEntryByEntry || !subtreeEndByEntry ||
        nodeCount <= 0 || capacity < nodeCount || capacity > kMaxHierarchyNodes)
        return false;

    bool matrixIndexUsed[kMaxHierarchyNodes]{};
    int parentStack[kMaxHierarchyNodes + 1]{};
    int stackSize = 1;
    parentStack[0] = -1;
    int currentParent = -1;

    for (int entry = 0; entry < nodeCount; ++entry) {
        const int matrixIndex = nodes[entry].nodeIndex;
        if (matrixIndex < 0 || matrixIndex >= nodeCount || matrixIndexUsed[matrixIndex])
            return false;

        matrixIndexUsed[matrixIndex] = true;
        matrixIndexByEntry[entry] = matrixIndex;
        parentEntryByEntry[entry] = currentParent;
        subtreeEndByEntry[entry] = entry;

        const uint32_t flags = static_cast<uint32_t>(nodes[entry].flags);
        if (flags & kPushParentMatrix) {
            if (stackSize >= kMaxHierarchyNodes + 1) return false;
            parentStack[stackSize++] = currentParent;
        }

        currentParent = entry;
        if (flags & kPopParentMatrix) {
            if (stackSize <= 1) return false;
            currentParent = parentStack[--stackSize];
        }
    }

    if (stackSize != 1) return false;

    for (int entry = nodeCount - 1; entry >= 0; --entry) {
        const int parent = parentEntryByEntry[entry];
        if (parent >= entry || parent < -1) return false;
        if (parent >= 0 && subtreeEndByEntry[parent] < subtreeEndByEntry[entry])
            subtreeEndByEntry[parent] = subtreeEndByEntry[entry];
    }
    return true;
}

// Collapse helper/attachment nodes out of the physics rig while preserving
// DFF ancestry: each segment attaches to its nearest selected physical ancestor.
inline bool BuildBoneParentMap(const int* boneNodeEntry, int boneCount,
                              const int* parentEntryByEntry, int nodeCount,
                              int* parentBoneByBone) {
    if (!boneNodeEntry || !parentEntryByEntry || !parentBoneByBone ||
        boneCount <= 0 || boneCount > kMaxHierarchyNodes ||
        nodeCount <= 0 || nodeCount > kMaxHierarchyNodes)
        return false;

    for (int i = 0; i < boneCount; ++i) {
        if (boneNodeEntry[i] < 0 || boneNodeEntry[i] >= nodeCount) return false;
        for (int j = 0; j < i; ++j)
            if (boneNodeEntry[i] == boneNodeEntry[j]) return false;
    }

    for (int i = 0; i < boneCount; ++i) {
        int ancestor = parentEntryByEntry[boneNodeEntry[i]];
        int selectedParent = -1;
        int traversed = 0;
        while (ancestor >= 0) {
            if (ancestor >= nodeCount || ++traversed > nodeCount) return false;
            for (int candidate = 0; candidate < boneCount; ++candidate) {
                if (boneNodeEntry[candidate] == ancestor) {
                    selectedParent = candidate;
                    break;
                }
            }
            if (selectedParent >= 0) break;
            const int next = parentEntryByEntry[ancestor];
            if (next >= ancestor) return false;
            ancestor = next;
        }

        if ((i == 0 && selectedParent != -1) ||
            (i > 0 && (selectedParent < 0 || selectedParent >= i)))
            return false;
        parentBoneByBone[i] = selectedParent;
    }
    return true;
}

} // namespace ragdoll_hanim
