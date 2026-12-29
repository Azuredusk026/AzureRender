#include "render/graph/RenderGraphSnapshot.hpp"

#include <algorithm>
#include <numeric>
#include <queue>
#include <stdexcept>

namespace azurerender {
namespace {
using PassId = RenderGraph::PassId;
using ResourceId = RenderGraph::ResourceId;
using Dependency = RenderGraphSnapshot::Dependency;

// Compilation and inspection share the same hazard rules. Emit one reason
// per declaration even when the scheduler only needs one edge per pass pair.
template <class Visitor>
bool visitDependencies(const RenderGraph& graph, std::vector<PassId>& writers,
                       Visitor&& visit, std::string& error) {
    const auto& passes = graph.passes();
    const auto& resources = graph.resources();
    writers.assign(resources.size(), UINT32_MAX);
    std::vector<bool> hasWriter(resources.size(), false);
    for (const auto& pass : passes)
        for (const auto id : pass.writes) hasWriter[id] = true;

    std::vector<std::vector<PassId>> readers(resources.size());
    std::vector<PassId> declared(resources.size(), UINT32_MAX);
    for (PassId pass = 0; pass < passes.size(); ++pass) {
        const auto& node = passes[pass];
        for (const auto prerequisite : node.dependencies) {
            if (prerequisite == pass) {
                error = "Self dependency: " + node.name;
                return false;
            }
            visit(prerequisite, pass, Dependency::Explicit, UINT32_MAX);
        }
        for (const auto& use : node.uses) {
            if (use.usage == RenderGraphUsage::LocalReadInput && node.groupId == UINT32_MAX) {
                error = "Local read requires a pass group: " + node.name;
                return false;
            }
            if (use.resource >= resources.size()) {
                error = "Render graph resource ID out of range";
                return false;
            }
            if (declared[use.resource] == pass) {
                error = "duplicate state declaration in pass " + node.name + ": " + resources[use.resource].name;
                return false;
            }
            declared[use.resource] = pass;
        }
        for (const ResourceId id : node.reads) {
            if (writers[id] != UINT32_MAX) {
                visit(writers[id], pass, Dependency::ReadAfterWrite, id);
            } else if (resources[id].transient != UINT32_MAX) {
                error = "Read before first write: " + resources[id].name + " in " + node.name;
                return false;
            }
            if (hasWriter[id]) readers[id].push_back(pass);
        }
        for (const ResourceId id : node.writes) {
            if (writers[id] != UINT32_MAX && writers[id] != pass)
                visit(writers[id], pass, Dependency::WriteAfterWrite, id);
            for (const auto reader : readers[id])
                if (reader != pass) visit(reader, pass, Dependency::WriteAfterRead, id);
            readers[id].clear();
            writers[id] = pass;
        }
    }
    return true;
}

class Schedule final {
public:
    Schedule(std::size_t count, bool cull) : outgoing_(count), indegree_(count), required_(cull ? count : 0) {}

    void depend(PassId before, PassId after, Dependency kind) {
        if (before >= after) forwardOnly_ = false;
        // visitDependencies emits every cause for one consumer before moving
        // to the next. Each producer's outgoing IDs are therefore monotone.
        auto& next = outgoing_[before];
        if (next.empty() || next.back() != after) {
            next.push_back(after);
            ++indegree_[after];
        }
        // A later write may preserve prior contents. A reader only orders that
        // write and need not survive culling unless another edge requires it.
        if (!required_.empty() && kind != Dependency::WriteAfterRead)
            required_[after].push_back(before);
    }

    bool sort(std::vector<PassId>& order) {
        // Declaration order breaks ties among ready passes, including a newly
        // unblocked producer. Forward-only graphs already have this ordering.
        if (forwardOnly_) {
            order.resize(indegree_.size());
            std::iota(order.begin(), order.end(), PassId{0});
            return true;
        }
        std::priority_queue<PassId, std::vector<PassId>, std::greater<PassId>> ready;
        for (PassId p = 0; p < indegree_.size(); ++p)
            if (!indegree_[p]) ready.push(p);
        while (!ready.empty()) {
            const auto pass = ready.top();
            ready.pop();
            order.push_back(pass);
            for (const auto next : outgoing_[pass])
                if (--indegree_[next] == 0) ready.push(next);
        }
        return order.size() == outgoing_.size();
    }

    void cull(std::vector<PassId> roots, std::vector<PassId>& order) const {
        std::vector<bool> live(outgoing_.size(), false);
        while (!roots.empty()) {
            const auto pass = roots.back();
            roots.pop_back();
            if (live[pass]) continue;
            live[pass] = true;
            roots.insert(roots.end(), required_[pass].begin(), required_[pass].end());
        }
        order.erase(std::remove_if(order.begin(), order.end(), [&](PassId pass) { return !live[pass]; }), order.end());
    }

private:
    bool forwardOnly_ = true;
    std::vector<std::vector<PassId>> outgoing_;
    std::vector<std::size_t> indegree_;
    std::vector<std::vector<PassId>> required_;
};
} // namespace

bool RenderGraph::buildSchedule(std::vector<PassId>& order, std::string& error) const {
    const bool hasRoots = !outputs_.empty() || !sideEffects_.empty();
    Schedule schedule(passes_.size(), hasRoots);
    std::vector<PassId> writers;
    // Contract each ordered group into its head before sorting. An external
    // prerequisite of any member precedes the whole scope. A dependency that
    // would force an intervening pass becomes a cycle, even across two groups.
    const auto head = [&](PassId id) {
        const auto group = passes_[id].groupId;
        return group == UINT32_MAX ? id : groups_[group].members.front();
    };
    const auto edge = [&](PassId from, PassId to, Dependency kind, ResourceId resource) {
        if (groups_.empty()) return schedule.depend(from, to, kind);
        const auto first = head(from), second = head(to);
        if (first != second) return schedule.depend(first, second, kind);
        const auto& consumer = passes_[to];
        const auto& producer = passes_[from];
        if (producer.subpassIndex >= consumer.subpassIndex) {
            error = "Pass group dependency cycle: " + consumer.name;
            return;
        }
        if (kind == Dependency::Explicit || groups_[consumer.groupId].mode == PassGroupMode::SeparatePasses)
            return;
        if (kind != Dependency::ReadAfterWrite || producer.subpassIndex + 1 != consumer.subpassIndex ||
            std::none_of(consumer.uses.begin(), consumer.uses.end(), [&](const auto& use) {
                return use.resource == resource && use.usage == RenderGraphUsage::LocalReadInput;
            }))
            error = "Non-local hazard in fused group: " + consumer.name;
    };
    if (!visitDependencies(*this, writers, edge, error) || !error.empty()) return false;
    order.reserve(passes_.size());
    if (!schedule.sort(order)) {
        error = "render graph contains a dependency cycle";
        return false;
    }
    if (hasRoots) {
        auto roots = sideEffects_;
        for (const auto output : outputs_) {
            if (writers[output] != UINT32_MAX) roots.push_back(writers[output]);
            else if (resources_[output].transient != UINT32_MAX) {
                error = "Missing writer for output: " + resources_[output].name;
                return false;
            }
        }
        if (!groups_.empty()) for (auto& root : roots) root = head(root);
        schedule.cull(std::move(roots), order);
    }
    if (!groups_.empty()) {
        std::vector<PassId> expanded;
        expanded.reserve(passes_.size());
        for (const auto pass : order) {
            const auto& node = passes_[pass];
            if (node.groupId == UINT32_MAX) expanded.push_back(pass);
            else if (node.subpassIndex == 0) {
                const auto& members = groups_[node.groupId].members;
                expanded.insert(expanded.end(), members.begin(), members.end());
            }
        }
        order.swap(expanded);
    }
    return true;
}

void RenderGraph::describeDependencies(RenderGraphSnapshot& snapshot) const {
    std::vector<PassId> writers;
    std::string error;
    const auto collect = [&](PassId from, PassId to, Dependency kind, ResourceId resource) {
        snapshot.edges.push_back({from, to, kind, resource == UINT32_MAX ? std::nullopt : std::optional{resource}});
        const auto& dst = passes_[to];
        if (dst.groupId != UINT32_MAX && passes_[from].groupId == dst.groupId)
            snapshot.edges.back().sync = plan_.groups[dst.groupId].handoffs[dst.subpassIndex - 1].sync;
    };
    if (!visitDependencies(*this, writers, collect, error)) throw std::logic_error(error);
}
} // namespace azurerender
