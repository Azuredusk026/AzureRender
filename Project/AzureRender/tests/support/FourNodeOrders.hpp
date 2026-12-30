#pragma once

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <vector>

namespace azurerender::test {

// An independent reference for both schedulers. Try every permutation, so
// the expected order never relies on a ready queue or an indegree counter.
struct FourNodeOrders {
    using Order = std::array<unsigned, 4>;
    static constexpr Order nodes{0, 1, 2, 3};
    std::array<std::array<bool, 4>, 4> before{};
    std::vector<Order> valid;

    explicit FourNodeOrders(unsigned mask) {
        unsigned bit = 0;
        for (auto a : nodes)
            for (auto b : nodes)
                if (a != b) before[a][b] = (mask & (1u << bit++)) != 0;

        auto order = nodes;
        do {
            bool legal = true;
            for (auto i : nodes)
                for (unsigned j = 0; j < i; ++j)
                    if (before[order[i]][order[j]]) legal = false;
            if (legal) valid.push_back(order);
        } while (std::next_permutation(order.begin(), order.end()));
    }
};

template<class Check>
void forEachFourNodeGraph(Check check) {
    unsigned acyclic = 0;
    for (unsigned mask = 0; mask < (1u << 12); ++mask) {
        const FourNodeOrders graph(mask);
        if (!graph.valid.empty()) ++acyclic;
        try {
            check(graph);
        } catch (const std::exception& error) {
            throw std::runtime_error("Four-node edge mask " + std::to_string(mask) + ": " + error.what());
        }
    }
    if (acyclic != 543) throw std::logic_error("Incomplete four-node DAG enumeration");
}
} // namespace azurerender::test
