// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

// Run: g++ -std=c++17 tests/manual_partition_moves_test.cpp -o /tmp/squiddy-moves-test && /tmp/squiddy-moves-test
#include "../src/ManualPartitionMoves.h"

#include <cassert>
#include <iostream>

int main()
{
    std::vector<int> order;
    assert(planManualPartitionMoves({}, &order) && order.empty());
    assert(planManualPartitionMoves({{1, 100, 100, 50, 150}}, &order));
    assert(order == std::vector<int>{1}); // overlapping left move, then grow
    assert(planManualPartitionMoves({{1, 100, 100, 150, 100}}, &order));
    assert(order == std::vector<int>{1}); // overlapping right move
    assert(planManualPartitionMoves({{1, 100, 100, 100, 50}, {2, 200, 100, 150, 150}}, &order));
    assert(order == std::vector<int>{2}); // shrink partition 1 before moving 2
    assert(planManualPartitionMoves({{1, 100, 100, 200, 100}, {2, 200, 100, 300, 100}}, &order));
    assert((order == std::vector<int>{2, 1})); // preserve the source until it is copied
    assert(planManualPartitionMoves({{1, 100, 100, 200, 50}, {2, 200, 100, 300, 100}}, &order));
    assert((order == std::vector<int>{2, 1}));
    assert(!planManualPartitionMoves({{1, 100, 100, 200, 100}, {2, 200, 100, 100, 100}}, &order));
    assert(order.empty()); // cyclic swaps need temporary storage
    assert(!planManualPartitionMoves({{1, 100, 100, 150, 100}, {2, 200, 100, 200, 100}}, &order));
    assert(!planManualPartitionMoves({{1, 100, 100, 50, 0}}, &order));
    assert(!planManualPartitionMoves({{1, 100, 100, UINT64_MAX - 50, 100}}, &order));
    assert(!planManualPartitionMoves({{1, UINT64_MAX - 50, 100, 100, 100}}, &order));
    assert(!planManualPartitionMoves({{1, 100, 100, 100, 100}, {1, 300, 100, 300, 100}}, &order));
    // Replay dependency chains in both directions, verifying every destination
    // against the other source ranges before applying each scheduled move.
    for (int length = 1; length <= 64; ++length) {
        for (const int direction : {-1, 1}) {
            std::vector<ManualPartitionGeometry> partitions;
            for (int i = 0; i < length; ++i) {
                const std::uint64_t start = 1000 + i * 100;
                partitions.push_back({i + 1, start, 100, start + direction * 100, 100});
            }
            assert(planManualPartitionMoves(partitions, &order));
            assert(order.size() == partitions.size());
            for (const int number : order) {
                auto& partition = partitions.at(number - 1);
                for (const auto& other : partitions) {
                    if (other.number != number)
                        assert(partition.start + partition.count <= other.originalStart
                            || other.originalStart + other.originalCount <= partition.start);
                }
                partition.originalStart = partition.start;
            }
        }
    }
    std::cout << "Manual partition move planning checks passed\n";
}
