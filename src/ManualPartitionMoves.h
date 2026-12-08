// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

struct ManualPartitionGeometry {
    int number;
    std::uint64_t originalStart;
    std::uint64_t originalCount;
    std::uint64_t start;
    std::uint64_t count;
};

// Input contains only existing partitions whose contents must be preserved.
// Shrinks precede moves; growth follows them. Each move copies the smaller size.
// Overlapping source/destination ranges of the same partition are permitted.
inline bool planManualPartitionMoves(const std::vector<ManualPartitionGeometry>& partitions,
                                     std::vector<int>* order)
{
    order->clear();
    const auto overlaps = [](std::uint64_t start, std::uint64_t count,
                             std::uint64_t otherStart, std::uint64_t otherCount) {
        return start < otherStart + otherCount && otherStart < start + count;
    };
    std::vector<std::uint64_t> positions;
    for (const auto& partition : partitions) {
        if (partition.number < 1 || !partition.count || !partition.originalCount
            || partition.originalStart > std::numeric_limits<std::uint64_t>::max() - partition.originalCount
            || partition.start > std::numeric_limits<std::uint64_t>::max() - partition.count)
            return false;
        positions.push_back(partition.originalStart);
    }
    for (std::size_t i = 0; i < partitions.size(); ++i) {
        for (std::size_t j = i + 1; j < partitions.size(); ++j) {
            if (partitions[i].number == partitions[j].number
                || overlaps(partitions[i].start, partitions[i].count, partitions[j].start, partitions[j].count)
                || overlaps(partitions[i].originalStart, partitions[i].originalCount,
                            partitions[j].originalStart, partitions[j].originalCount))
                return false;
        }
    }
    while (true) {
        bool pending = false;
        bool progressed = false;
        for (std::size_t i = 0; i < partitions.size(); ++i) {
            const auto& partition = partitions[i];
            if (positions[i] == partition.start) continue;
            pending = true;
            const auto count = std::min(partition.originalCount, partition.count);
            bool blocked = false;
            for (std::size_t j = 0; j < partitions.size(); ++j) {
                if (i != j && overlaps(partition.start, count, positions[j],
                                      std::min(partitions[j].originalCount, partitions[j].count))) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) continue;
            order->push_back(partition.number);
            positions[i] = partition.start;
            progressed = true;
        }
        if (!pending) return true;
        if (!progressed) {
            order->clear();
            return false;
        }
    }
}
