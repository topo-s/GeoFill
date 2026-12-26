// SPDX-License-Identifier: GPL-3.0-or-later
#include "../WallFilter.h"
#include <iostream>
#include <random>
using namespace geofill;

void check(bool ok,const char* msg) {
    if(!ok) throw std::runtime_error(msg);
}
std::vector<Point> run(const std::vector<Point>& src,WallSettings cfg={}) {
    std::vector<Point> out(src.size());
    filterWalls(src.size(),[&](unsigned i){return src[i];},
        [&](unsigned i,Point q){out[i]=q;},cfg);
    for(std::size_t i=0;i<out.size();++i) {
        Point d=out[i]-src[i];
        check(dot(d,d)<=cfg.maxMove*cfg.maxMove+1e-14,"displacement bound");
    }
    return out;
}
int main() {
    std::mt19937 rng(173);
    std::normal_distribution<double> noise(0,.009);
    std::vector<Point> corner,ground,layers;
    for(int z=0;z<=120;++z) for(int x=0;x<=120;++x) {
        corner.push_back({x*.01,noise(rng),z*.01});
        corner.push_back({noise(rng),x*.01,z*.01});
        ground.push_back({x*.01,z*.01,noise(rng)});
        for(double y:{0.,.024}) layers.push_back({x*.01,y,z*.01});
    }
    auto out=run(corner);
    double before=0,after=0;
    for(std::size_t i=0;i<out.size();++i) {
        Point p=corner[i],q=out[i],d=p-q;
        double along=i%2?p.y:p.x;
        if(along<.08 || along>1.16 || p.z<.04 || p.z>1.16)
            check(dot(d,d)==0,"corner or free edge changed");
        if(along>.35 && along<.85 && p.z>.35 && p.z<.85) {
            double a=i%2?p.x:p.y, b=i%2?q.x:q.y;
            before+=a*a; after+=b*b;
        }
    }
    check(after<.45*before,"wall noise reduction");
    // Measure against the coordinates actually stored. Simulate a storage
    // backend rejecting all corrections and returning the source position.
    Progress pg;
    auto read=[&](unsigned i){return corner[i];};
    check(filterWalls(corner.size(),read,[&](unsigned i,Point q) {
        const auto d=q-out[i];
        check(dot(d,d)==0,"thread-dependent correction");
        return corner[i];
    },{},pg,1),"unexpected cancellation");
    check(pg.measured>1000 && pg.beforeSquared>0 && pg.beforeSquared==pg.afterSquared,
          "stored residual or support");
    check(pg.processed==corner.size() && pg.finished==pg.blocks,"progress");
    Progress cancelled;
    check(!filterWalls(corner.size(),read,[&](unsigned,Point){cancelled.cancel=true;},
                       {},cancelled,1),"cancellation ignored");
    Progress failed;
    try {
        filterWalls(corner.size(),read,[](unsigned,Point){throw std::range_error("write");},{},failed,2);
        check(false,"missing worker exception");
    } catch(const std::range_error&) {}
    for(const auto* src:{&ground,&layers}) {
        out=run(*src);
        for(std::size_t i=0;i<out.size();++i) {
            auto d=out[i]-(*src)[i];
            check(dot(d,d)==0,"horizontal or double surface changed");
        }
    }
    WallSettings tilted;
    tilted.up={0,1,0};
    out=run(ground,tilted);
    int moved=0;
    for(std::size_t i=0;i<out.size();++i) if(out[i].z!=ground[i].z) ++moved;
    check(moved>2000,"up direction ignored");
    try { run(ground,{{0,0,0}});check(false,"invalid up accepted"); }
    catch(const std::invalid_argument&) {}
    std::cout<<"Wall checks passed. Interior RMS ratio "<<std::sqrt(after/before)<<'\n';
}
