// SPDX-License-Identifier: GPL-3.0-or-later
#include "../Survey.h"
#include <iostream>
#include <fstream>
using namespace geofill;
using namespace geofill::survey;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(int argc,char** argv){
    std::vector<Point> src;
    std::mt19937 rng(452);
    std::normal_distribution<double> noise(0,.003);
    for(int z=0;z<12;++z) for(int x=0;x<=300;++x) {
        if(x>105 && x<160)continue;
        src.push_back({x*.01,noise(rng),z*.1});
        src.push_back({noise(rng),x*.01,z*.1});
    }
    if(argc==3){
        std::ofstream file(argv[1]);
        file<<std::setprecision(10);
        for(auto p:src)file<<p.x<<' '<<p.y<<' '<<p.z<<'\n';
        check(file.good(),"example XYZ");
    }
    auto read=[&](std::size_t i){return src[i];};
    auto yes=[](double){return true;};
    Options s;
    auto plan=detect(src.size(),read,s,yes);
    std::cout<<plan.walls.size()<<" lines "<<plan.corners.size()<<" corners\n";
    check(plan.walls.size()==4 && plan.corners.size()==1,"gap or corner");
    auto corner=plan.corners.front().p;
    check(std::hypot(corner.x,corner.y)<.002,"corner position");
    check(project(plan,s,corner).protectedEdge,"protect ambiguous assignments");
    Quality q;
    for(auto p:src) {
        auto pr=project(plan,s,p);
        if(pr.id<0)continue;
        auto& w=plan.walls[pr.id];
        const auto d=pr.point-p;
        check(d.z==0,"height changed");
        q.add(w.residual(p),w.residual(pr.point),std::sqrt(dot(d,d)));
    }
    std::cout<<"N="<<q.count<<" RMS mm "<<1000*q.rms(q.before)<<" -> "<<1000*q.rms(q.after)<<"\n";
    check(q.count>src.size()*.95 && q.after<.2*q.before && q.peak<=s.move+1e-12,"projection");
    if(argc==3){
        std::ofstream file(argv[2]);
        file<<dxf(plan,1,{0,0,0});
        check(file.good(),"example DXF");
    }
    auto text=dxf(plan,1,{-223000,-470000,0});
    check(text.find("GF_CORNERS")!=std::string::npos && text.find("EOF")!=std::string::npos,"DXF");
    Plan custom;
    custom.walls.push_back(line({0,0,0},{1,0,0}));
    custom.walls.back().end=1;
    custom.walls.push_back(line({1,.01,0},{1,0,0}));
    custom.walls.back().end=1;
    corners(custom,s);check(custom.corners.empty(),"parallel");
    custom.walls.back()=line({1,0,0},{1,1,0});
    custom.walls.back().end=1;
    custom.walls.back().low=2;custom.walls.back().high=3;
    corners(custom,s);check(custom.corners.empty(),"separate elevations");
    custom.walls.back().low=0;
    corners(custom,s);check(custom.corners.size()==1,"oblique");
    check(dxf(custom,2,{-223000,-470000,0}).find("223000.500000000")!=std::string::npos,"shift and scale");
    auto cancelled=detect(src.size(),read,s,[](double){return false;});
    check(cancelled.walls.empty(),"cancel");
    std::vector<Point> ground;
    for(int x=0;x<100;++x)for(int y=0;y<100;++y)ground.push_back({x*.01,y*.01,0});
    check(detect(ground.size(),[&](auto i){return ground[i];},s,yes).walls.empty(),"uniform floor");
    std::vector<Point> edge;
    for(int z=0;z<80;++z)for(int i=1;i<=50;++i) {
        edge.push_back({i*.005,noise(rng),z*.005});
        edge.push_back({noise(rng),i*.005,z*.005});
    }
    Filter cfg; cfg.protect=true;
    Progress pg;
    auto readEdge=[&](unsigned i){return edge[i];};
    auto quant=[](unsigned,Point p){return Point{float(p.x),float(p.y),float(p.z)};};
    check(filterBlocks(edge.size(),readEdge,quant,cfg,pg,3),"filter");
    std::cout<<"Guarded: "<<pg.guarded<<" support "<<pg.measured<<"\n";
    check(pg.guarded>0 && pg.measured>edge.size()/2 && pg.afterSquared<pg.beforeSquared,"edge guard or RMS");
    Progress fixed;
    filterBlocks(edge.size(),readEdge,[&](unsigned i,Point){return edge[i];},cfg,fixed,1);
    check(fixed.afterSquared==fixed.beforeSquared,"RMS must use stored points");
    std::cout<<"PASS survey\n";
}
