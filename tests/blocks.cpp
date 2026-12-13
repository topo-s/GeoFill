// SPDX-License-Identifier: GPL-3.0-or-later
#include "../Denoise.h"
#include <iostream>
#include <random>
#include <chrono>
#include <cstdlib>
#include <string>
#include <iomanip>
using namespace geofill;
void check(bool value,const char* msg){if(!value)throw std::runtime_error(msg);}
double dist2(Point a,Point b){const auto d=a-b;return dot(d,d);}

// No spatial index: all pairs, no tiling, different summation order.
std::vector<Point> reference(const std::vector<Point>& points,const Filter& s) {
    auto output=points;
    for(std::size_t i=0;i<points.size();++i) {
        detail::Moments full,inner;
        for(std::size_t j=0;j<points.size();++j) {
            if(i==j)continue;
            const auto v=(points[j]-points[i])*(1/s.radius);
            const auto d=dot(v,v);
            if(d<=1) full.add(v);
            if(d<=0.36) inner.add(v);
        }
        Point delta{};
        if((full.plane(s,delta)||(s.adaptive && inner.plane(s,delta))) &&
            dot(delta,delta)<=s.maxMove*s.maxMove) output[i]=points[i]+delta;
    }
    return output;
}
void seams() {
    Filter s;
    std::mt19937 rng(947);
    std::normal_distribution<double> noise(0,0.001);
    std::vector<Point> src;
    for(int y=-22;y<=22;++y)for(int x=-26;x<=26;++x)
        src.push_back({x*.01207,y*.01177,x*.003+y*.004+noise(rng)});
    std::shuffle(src.begin(),src.end(),rng);
    const auto original=src;
    for(bool mode:{false,true}) {
        s.adaptive=mode;
        auto ref=reference(src,s);
        std::vector<Point> previous;
        for(int w:{2,3,7,16,32}) for(unsigned t:{1u,4u}) {
            Progress pg;
            std::vector<Point> result(src.size());
            std::vector<std::atomic<int>> counts(src.size());
            for(auto& c:counts)c.store(0);
            check(filterBlocks(src.size(),[&](unsigned i){return src[i];},
                [&](unsigned i,Point p){if(counts[i].fetch_add(1)==0)result[i]=p;},s,pg,t,w),"cancelled");
            double error=0;
            for(std::size_t i=0;i<src.size();++i) {
                check(counts[i]==1,"duplicate or missing output");
                check(dist2(original[i],src[i])==0,"source changed");
                check(dist2(result[i],src[i])<=s.maxMove*s.maxMove+1e-14,"move limit");
                error=std::max(error,std::sqrt(dist2(result[i],ref[i])));
                if(!previous.empty()) check(dist2(result[i],previous[i])==0,"seam or thread mismatch");
            }
            check(error<1e-11,"mismatch vs all-pairs reference");
            check(pg.finished==pg.blocks && pg.processed==src.size(),"progress mismatch");
            previous=result;
            if(w==16 && t==4)std::cout<<"Reference max delta "<<error<<" (adaptive="<<mode<<")\n";
        }
    }
}
Point sample(std::size_t i) {
    const auto x=static_cast<int>(i%2048), y=static_cast<int>(i/2048);
    return {x*.0231,y*.0233,((i*37u)%53u)*.0001};
}
void controls() {
    Filter s;
    Progress p;
    check(!filterBlocks(100000,[&](unsigned i){if(i==2030)p.cancel=true;return sample(i);},
        [](unsigned,Point){throw std::runtime_error("write during indexing");},s,p),"cancel index");
    Progress mid;
    std::atomic<int> writes{0};
    check(!filterBlocks(100000,sample,[&](unsigned,Point){if(++writes==1000) mid.cancel=true;},s,mid),"cancel worker");
    check(writes<100000,"cancellation ignored");
    Progress failure;
    bool caught=false;
    try{filterBlocks(10000,sample,[](unsigned,Point){throw std::runtime_error("worker error");},s,failure);}
    catch(const std::runtime_error&){caught=true;}
    check(caught,"worker exception swallowed");
    Progress dense;
    check(filterBlocks(5000,[](unsigned){return Point{0,0,0};},[](unsigned,Point){},s,dense),"dense");
    check(dense.dense==5000,"density count");
    Progress bad;
    try {filterBlocks(100,[](unsigned){return Point{NAN,0,0};},[](unsigned,Point){},s,bad);
         check(false,"invalid input accepted");}catch(const std::invalid_argument&){}
    std::cout<<"PASS seam, order, coverage, error, density and cancellation tests\n";
}
void large(std::size_t n,unsigned threads) {
    Progress p;
    std::atomic<std::size_t> moved{0};
    auto start=std::chrono::steady_clock::now();
    // Compact output, same three 32-bit components used in the Windows build.
    struct XYZ {float x,y,z;};
    std::unique_ptr<XYZ[]> out(new XYZ[n]);
    const bool ok=filterBlocks(n,sample,[&](unsigned i,Point q){
        out[i]={float(q.x),float(q.y),float(q.z)};
        check(dist2(sample(i),q)<=.00010000001,"move limit");
        if(dist2(sample(i),q)>1e-14) ++moved;
    },Filter{},p,threads);
    const double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    check(ok && p.processed==n && p.indexed==n && p.finished==p.blocks && moved>n/2,"large job failed");
    for(std::size_t i=0;i<n;++i) {
        const auto v=out[i];
        check(dist2(sample(i),Point{v.x,v.y,v.z})<.00012,"order or output mismatch");
    }
    std::cout<<n<<" points | "<<p.finished<<" blocks | "<<p.workers<<" threads | "<<moved
             <<" moved | "<<seconds<<" s\n";
}
int main(int argc,char** argv) {
    if(argc==1) {seams();controls();}
    else large(std::stoull(argv[1]),argc>2?unsigned(std::stoul(argv[2])):0u);
}
