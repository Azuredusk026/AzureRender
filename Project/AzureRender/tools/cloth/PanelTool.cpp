#include "animation/cloth/PanelContacts.hpp"
#include <iomanip>
#include <iostream>
using namespace azurerender::cloth;
int main() try {
    std::cin.exceptions(std::ios::badbit | std::ios::failbit);
    unsigned n, ne, nc, frames, version;
    double dt;
    Policy cfg;
    std::cin >> version >> n >> ne >> nc >> frames >> dt >> cfg.gap >> cfg.reach >> cfg.limit >>
        cfg.edgeCompliance >> cfg.contactCompliance >> cfg.iterations;
    if (version != 1 || !frames || !n || n > 100000 || ne > 500000 || nc > 500000 ||
        1ULL * frames * (n + ne + nc) > 50000000ULL)
        throw std::length_error("Contact clip outside limits");
    std::vector<double> mobility(n);
    std::vector<Point> p(n);
    std::vector<Edge> edges(ne);
    std::vector<Contact> contacts(nc);
    for (auto &m : mobility)
        std::cin >> m;
    for (auto &e : edges)
        std::cin >> e.a >> e.b;
    for (auto &c : contacts)
        std::cin >> c.particle >> c.support[0] >> c.support[1] >> c.support[2];
    std::cout << std::setprecision(14);
    for (unsigned frame = 0; frame < frames; ++frame) {
        for (auto &v : p)
            std::cin >> v[0] >> v[1] >> v[2];
        auto result = project(p, mobility, edges, contacts, dt, cfg);
        std::cout << result.active << " " << result.residual;
        for (unsigned i = 0; i < n; ++i)
            if (mobility[i])
                for (unsigned axis = 0; axis < 3; ++axis)
                    std::cout << " " << result.positions[i][axis] - p[i][axis];
        std::cout << "\n";
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << "\n";
    return 1;
}
