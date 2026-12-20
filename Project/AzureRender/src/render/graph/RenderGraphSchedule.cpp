#include "render/graph/RenderGraphSnapshot.hpp"

#include <algorithm>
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
        std::queue<PassId> ready;
        for (PassId p = 0; p < indegree_.size(); ++p)
            if (!indegree_[p]) ready.push(p);
        while (!ready.empty()) {
            const auto pass = ready.front();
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
    std::vector<std::vector<PassId>> outgoing_;
    std::vector<std::size_t> indegree_;
    std::vector<std::vector<PassId>> required_;
};
} // namespace

bool RenderGraph::buildSchedule(std::vector<PassId>& order, std::string& error) const {
    const bool hasRoots = !outputs_.empty() || !sideEffects_.empty();
    Schedule schedule(passes_.size(), hasRoots);
    std::vector<PassId> writers;
    const auto edge = [&](PassId from, PassId to, Dependency kind, ResourceId) {
        schedule.depend(from, to, kind);
    };
    if (!visitDependencies(*this, writers, edge, error)) return false;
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
        schedule.cull(std::move(roots), order);
    }
    return true;
}

void RenderGraph::describeDependencies(RenderGraphSnapshot& snapshot) const {
    std::vector<PassId> writers;
    std::string error;
    const auto collect = [&](PassId from, PassId to, Dependency kind, ResourceId resource) {
        snapshot.edges.push_back({from, to, kind, resource == UINT32_MAX ? std::nullopt : std::optional{resource}});
    };
    if (!visitDependencies(*this, writers, collect, error)) throw std::logic_error(error);
}
} // namespace azurerender
