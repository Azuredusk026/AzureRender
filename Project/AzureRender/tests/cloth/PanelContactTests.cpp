#include "animation/cloth/PanelContacts.hpp"
using namespace azurerender::cloth;

namespace {
void require(bool v) {
    if (!v)
        throw std::runtime_error("Panel contact invariant failed");
}
template <class F> void reject(F f) {
    try {
        f();
    } catch (const std::invalid_argument &) {
        return;
    }
    throw std::runtime_error("Invalid panel contact accepted");
}
} // namespace

int main() {
    std::vector<Point> mesh{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {.2, .2, -.003}, {.3, .2, -.003}};
    std::vector<double> inverse{0, 0, 0, 1, 1};
    const std::vector<Contact> contacts{{3, {0, 1, 2}}, {4, {0, 1, 2}}};
    const std::vector<Edge> edges{{3, 4}};
    const double frame = 1. / 60;
    auto result = project(mesh, inverse, edges, contacts, frame);
    require(result.active == 2 && result.residual < 2.e-6);
    require(result.positions[0] == mesh[0] && result.positions[3][2] > .00049);
    require(std::abs(norm(diff(result.positions[3], result.positions[4])) - .1) < 1.e-8);
    for (unsigned i = 0; i < 3; ++i)
        mesh[i][2] = .001;
    result = project(mesh, inverse, edges, contacts, frame);
    require(result.positions[4][2] > .00149);
    Policy bounded;
    bounded.limit = .0008;
    result = project(mesh, inverse, edges, contacts, frame, bounded);
    require(result.residual > .003 && norm(diff(mesh[3], result.positions[3])) <= .000801);
    require(project(mesh, inverse, edges, {}, frame).positions == mesh);
    mesh[3][0] = mesh[4][0] = 2;
    require(project(mesh, inverse, edges, contacts, frame).active == 0);
    reject([&] { project(mesh, inverse, edges, contacts, 0); });
    reject([&] { project(mesh, inverse, edges, {{3, {0, 1, 4}}}, frame); });
    reject([&] { project(mesh, inverse, {{3, 5}}, contacts, frame); });
    inverse[3] = -1;
    reject([&] { project(mesh, inverse, edges, contacts, frame); });

    // Neither endpoint projects inside the support triangle.
    mesh = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {.5, -1, -.003}, {.5, 1, -.003}};
    inverse = {1, 1, 0, 1, 1};
    const std::vector<EdgeContact> pair{{{3, 4}, {0, 1, 2}}};
    const auto both = project(mesh, inverse, edges, {}, frame, {}, pair);
    require(both.active == 1 && both.residual < 2.e-6 && both.positions[2] == mesh[2]);
    require(both.positions[0][2] < 0 && both.positions[3][2] > -.003);
    require(std::abs(both.positions[0][2] + both.positions[3][2] + .003) < 1.e-9);
    inverse[0] = inverse[1] = 0;
    require(project(mesh, inverse, {}, contacts, frame).active == 0);
    const auto pinned = project(mesh, inverse, edges, {}, frame, {}, pair);
    require(pinned.positions[0] == mesh[0] && pinned.positions[4][2] > .00049);
    require(project(mesh, inverse, edges, {}, frame, bounded, pair).residual > .002);
    reject([&] { project(mesh, inverse, {}, {}, frame, {}, {{{3, 0}, {0, 1, 2}}}); });
    reject([&] { project(mesh, inverse, {}, {}, frame, {}, {{{3, 4}, {0, 1, 9}}}); });
    mesh[4][2] = mesh[3][2] = -.1;
    require(project(mesh, inverse, {}, {}, frame, {}, pair).active == 0);
    mesh[4] = {.8, -1, -.003};
    require(project(mesh, inverse, {}, {}, frame, {}, pair).active == 0);
}
