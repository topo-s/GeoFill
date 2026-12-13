// SPDX-License-Identifier: GPL-3.0-or-later
#include "../Denoise.h"
#include <random>
#include <iostream>
#include <chrono>
#include <iomanip>
#include <fstream>
using namespace geofill;
void check(bool ok,const char* msg){if(!ok) throw std::runtime_error(msg);}
int main(int argc,char** argv){
    Filter cfg;
    std::vector<Point> raw,ref;
    std::vector<bool> edge;
    std::mt19937 rng(42);
    std::normal_distribution<double> noise(0,0.003);
    for(int y=0;y<100;++y) for(int col=0;col<201;++col){
        double x=0,z=0;
        Point dir{0,0,1};
        if(col<40) x=(col-40)*0.01;
        else if(col<60){z=(col-40)*0.01;dir={1,0,0};}
        else if(col<140){x=(col-60)*0.01;z=0.20;}
        else if(col<160){x=0.8;z=(160-col)*0.01;dir={1,0,0};}
        else x=0.8+(col-160)*0.01;
        bool corner=false;
        for(int c:{40,60,140,160}) if(std::abs(c-col)<=3) corner=true;
        ref.push_back({x,y*0.01,z});
        raw.push_back(ref.back()+dir*noise(rng));
        edge.push_back(corner);
    }
    if(argc>=2) {
        std::ofstream out(argv[1]);
        out<<std::setprecision(10);
        for(auto p:raw) out<<p.x<<' '<<p.y<<' '<<p.z<<'\n';
        check(out.good(),"example");
    }
    auto rms=[&](const std::vector<Point>& pts,bool zone){
        double sum=0; int k=0;
        for(std::size_t i=0;i<pts.size();++i) if(edge[i]==zone){
            auto d=pts[i]-ref[i];
            sum+=dot(d,d); ++k;
        }
        return 1000*std::sqrt(sum/k);
    };
    std::cout<<std::fixed<<std::setprecision(3);
    std::cout<<"Input points "<<raw.size()<<", RMS 3D mm (far / near): "<<rms(raw,false)<<" / "<<rms(raw,true)<<'\n';
    for(bool adaptive:{false,true}){
        cfg.adaptive=adaptive;
        auto t=std::chrono::steady_clock::now();
        auto out=denoise(raw,cfg);
        double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();
        if(argc==4) {
            std::ofstream file(argv[adaptive ? 3 : 2]);
            file<<std::setprecision(10);
            for(auto p:out) file<<p.x<<' '<<p.y<<' '<<p.z<<'\n';
            check(file.good(),"example output");
        }
        check(out.size()==raw.size(),"size");
        int unchanged=0;
        for(std::size_t i=0;i<out.size();++i){
            auto diff=out[i]-raw[i];
            check(dot(diff,diff)<=cfg.maxMove*cfg.maxMove+1e-15,"max move");
            if(dot(diff,diff)==0) ++unchanged;
        }
        std::cout<<(adaptive?"Adaptive":"Fast")<<": "<<rms(out,false)<<" / "<<rms(out,true)
                 <<", ms "<<ms<<", unchanged "<<unchanged<<'\n';
        check(rms(out,false)<0.6*rms(raw,false),"planar error");
        check(rms(out,true)<=1.05*rms(raw,true),"corner error");
    }
    std::vector<Point> line;
    for(int i=0;i<50;++i) line.push_back({0.001*i,0,0});
    auto same=denoise(line,cfg);
    for(unsigned i=0;i<line.size();++i) check(dot(line[i]-same[i],line[i]-same[i])==0,"line");
    check(denoise({{1,2,3}},cfg)[0].x==1,"sparse");
    std::vector<Point> plane;
    for(int a=-5;a<=5;++a)for(int b=-5;b<=5;++b)
        plane.push_back({223000+a*.005,470000+b*.005,100+a*.002+b*.001});
    auto flat=denoise(plane,cfg);
    for(unsigned i=0;i<plane.size();++i)check(dot(plane[i]-flat[i],plane[i]-flat[i])<1e-17,"tilted plane");
    plane[60].z+=0.03;
    check(denoise(plane,cfg)[60].z==plane[60].z,"large movement rejected");
    cfg.radius=0;
    try{denoise(plane,cfg);check(false,"bad radius");}catch(const std::invalid_argument&){}
    std::cout<<"Edge checks passed\n";
}
