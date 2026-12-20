#include "render/graph/RenderGraphSnapshot.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {
using namespace azurerender;
using Dependency = RenderGraphSnapshot::Dependency;
using Edge = std::tuple<unsigned, unsigned, Dependency, std::optional<unsigned>>;
enum class Access { None, Read, Write };
enum class Roots { All, LastPass, FirstResource };

constexpr unsigned count = 3;
using Row = std::array<bool, count>;
using Matrix = std::array<Row, count>;
using Accesses = std::array<std::array<Access, count>, count>;

// A small, deliberately independent reference. Compute transitive closure
// directly, without the engine's writer tracking or topological sort.
Matrix closure(Matrix paths) {
    for (unsigned via = 0; via < count; ++via)
        for (unsigned i = 0; i < count; ++i)
            for (unsigned j = 0; j < count; ++j)
                paths[i][j] |= paths[i][via] && paths[via][j];
    return paths;
}

std::vector<Edge> hazards(const Accesses& access) {
    std::vector<Edge> edges;
    for (unsigned i = 0; i < count; ++i) {
        for (unsigned j = i + 1; j < count; ++j) {
            for (unsigned r = 0; r < count; ++r) {
                const auto a = access[i][r], b = access[j][r];
                if (a == Access::None || b == Access::None) continue;
                if (a == Access::Read && b == Access::Read) continue;
                // An intervening write ends this version of the resource.
                bool replaced = false;
                for (unsigned k = i + 1; k < j; ++k) replaced |= access[k][r] == Access::Write;
                if (replaced) continue;
                const auto kind = a == Access::Read ? Dependency::WriteAfterRead
                                : b == Access::Read ? Dependency::ReadAfterWrite
                                                    : Dependency::WriteAfterWrite;
                edges.emplace_back(i, j, kind, r);
            }
        }
    }
    return edges;
}

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

bool verify(const Accesses& access, unsigned links, Roots roots) {
    RenderGraph graph;
    for (unsigned r = 0; r < count; ++r) graph.addResource("resource");
    for (unsigned p = 0; p < count; ++p) {
        graph.addCommandPass("pass", [](auto&) {});
        if (p == 1) graph.setQueue(p, RenderGraphQueue::AsyncCompute);
        for (unsigned r = 0; r < count; ++r) {
            if (access[p][r] == Access::Read) graph.read(p, r);
            if (access[p][r] == Access::Write) graph.write(p, r);
        }
    }

    auto expected = hazards(access);
    const auto connect = [&](unsigned from, unsigned to) {
        graph.dependsOn(to, from);
        expected.emplace_back(from, to, Dependency::Explicit, std::nullopt);
    };
    if (links & 1U) connect(2, 0);
    if (links & 2U) {
        connect(1, 2);
        connect(1, 2);  // Two explanations, one ordering constraint.
    }
    Row root{};
    if (roots == Roots::LastPass) {
        graph.markSideEffect(2);
        root[2] = true;
    } else if (roots == Roots::FirstResource) {
        graph.markOutput(0);
        for (unsigned p = count; p > 0; --p) {
            if (access[p - 1][0] != Access::Write) continue;
            root[p - 1] = true;
            break;
        }
    }

    Matrix order{}, required{};
    for (const auto& edge : expected) {
        const auto from = std::get<0>(edge), to = std::get<1>(edge);
        order[from][to] = true;
        if (std::get<2>(edge) != Dependency::WriteAfterRead) required[from][to] = true;
    }
    order = closure(order);
    required = closure(required);
    bool cycle = false;
    for (unsigned p = 0; p < count; ++p) cycle |= order[p][p];
    std::string error;
    require(graph.compile(error, 2, 5) == !cycle, "cycle detection");
    if (cycle) {
        require(graph.executionOrder().empty() && !graph.usesComputeQueue(), "stale plan after rejection");
        return false;
    }

    const auto plan = graph.snapshot();
    require(plan.passes.size() == count && plan.resources.size() == count, "declaration count");
    Row live = root;
    for (unsigned p = 0; p < count; ++p) {
        if (roots == Roots::All) live[p] = true;
        for (unsigned q = 0; q < count; ++q) live[p] |= root[q] && required[p][q];
        require(plan.passes.at(p).position.has_value() == live[p], "pass culling");
    }
    require(plan.splitQueues == live[1], "queue selection after culling");
    require(plan.executionOrder.size() == static_cast<std::size_t>(std::count(live.begin(), live.end(), true)), "pass count");
    std::array<std::size_t, count> slots{};
    for (std::size_t i = 0; i < plan.executionOrder.size(); ++i) {
        const auto pass = plan.executionOrder[i];
        require(live.at(pass) && plan.passes[pass].position == i, "execution slot");
        slots[pass] = i;
    }
    for (unsigned p = 0; p < count; ++p) {
        if (!live[p]) continue;
        for (unsigned q = 0; q < count; ++q)
            if (live[q] && order[p][q]) require(slots[p] < slots[q], "dependency order");
    }
    for (unsigned r = 0; r < count; ++r) {
        std::optional<std::size_t> first, last;
        for (std::size_t i = 0; i < plan.executionOrder.size(); ++i) {
            if (access[plan.executionOrder[i]][r] == Access::None) continue;
            if (!first) first = i;
            last = i;
        }
        const auto& resource = plan.resources.at(r);
        require(first == resource.firstUse && last == resource.lastUse, "resource lifetime");
    }
    std::vector<Edge> actual;
    actual.reserve(plan.edges.size());
    for (const auto& edge : plan.edges) actual.emplace_back(edge.from, edge.to, edge.kind, edge.resource);
    std::sort(expected.begin(), expected.end());
    std::sort(actual.begin(), actual.end());
    require(actual == expected, "dependency reasons");
    return true;
}
}  // namespace

int main() {
    unsigned cases = 0, valid = 0;
    // One base-three digit per (pass, resource) pair.
    constexpr unsigned patterns = 19683;  // 3^9
    for (unsigned pattern = 0; pattern < patterns; ++pattern) {
        Accesses access{};
        unsigned digits = pattern;
        for (auto& pass : access) {
            for (auto& item : pass) {
                item = static_cast<Access>(digits % 3);
                digits /= 3;
            }
        }
        for (unsigned links = 0; links < 4; ++links) {
            for (auto roots : {Roots::All, Roots::LastPass, Roots::FirstResource}) {
                try {
                    if (verify(access, links, roots)) ++valid;
                    ++cases;
                } catch (const std::exception& error) {
                    std::cerr << "pattern=" << pattern << " links=" << links
                              << " roots=" << static_cast<unsigned>(roots) << " failed " << error.what() << '\n';
                    return 1;
                }
            }
        }
    }
    std::cout << "cases=" << cases << " accepted=" << valid << " cycles=" << cases - valid << '\n';
}
