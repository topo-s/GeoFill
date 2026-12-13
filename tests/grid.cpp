// SPDX-License-Identifier: GPL-3.0-or-later
#include "../Grid.h"
#include <iostream>
#include <fstream>
#include <stdexcept>
using namespace geofill;
int main() {
    int passed=0;
    auto check=[&](bool ok, const char* name) {
        if (!ok) throw std::runtime_error(name);
        std::cout << "OK " << name << '\n'; ++passed;
    };
    Settings cfg{1,3,9,0.5};
    std::vector<Point> cloud;
    std::ifstream input("examples/test.xyz");
    Point p{};
    while (input >> p.x >> p.y >> p.z) cloud.push_back(p);
    auto run=[&](){return interpolate(cloud.size(),[&](std::size_t i){return cloud.at(i);},cfg);};
    check(cloud.size()==24,"fixture");
    auto result=run();
    check(result.size()==1 && result.front().x==2 && result.front().y==2 &&
          std::abs(result.front().z-100.06)<1e-10,"slope and centre");
    auto saved=cloud;
    cloud.push_back(result.front());
    check(run().empty(),"complete surface");
    cloud=saved;
    for (auto& pt:cloud) {pt.x+=223000.5;pt.y+=470000.25;}
    result=run();
    check(result.size()==1 && result.front().x==223002.5 && result.front().y==470002.25,"translated XY");
    cloud=saved;
    cloud[6].z+=2;
    check(run().empty(),"Z discontinuity");
    cloud=saved;
    cloud.erase(cloud.begin()+6);
    cfg.maxHole=1;
    check(run().empty(),"area threshold");
    cfg.maxHole=2;
    check(run().size()==2,"diagonal component");
    cloud.erase(cloud.begin());
    check(run().empty(),"diagonal leak to border");
    cloud=saved;
    cloud.erase(cloud.begin()+11);
    cloud.erase(cloud.begin()+10);
    check(run().empty(),"open boundary");
    cloud=saved;
    cfg.radius=1;
    cloud[11].z+=0.12;
    cloud.push_back(saved[11]);
    result=run();
    check(result.size()==1 && std::abs(result[0].z-100.075)<1e-10,"mean per cell");
    cloud=saved;
    cloud.erase(cloud.begin()+12);
    cloud.erase(cloud.begin()+11);
    cfg.maxHole=9;
    check(run().empty(),"whole gap rejected for weak support");
    cloud=saved;
    cfg.step=0.0001;
    try { run(); check(false,"size guard"); } catch(const std::length_error&) {check(true,"size guard");}
    cfg.step=1;
    cloud.front().z=std::numeric_limits<double>::quiet_NaN();
    try { run(); check(false,"invalid Z"); } catch(const std::invalid_argument&) {check(true,"invalid Z");}
    cloud.clear();
    try { run(); check(false,"empty"); } catch(const std::invalid_argument&) {check(true,"empty");}
    std::cout << passed << " checks passed\n";
}
