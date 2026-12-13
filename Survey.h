// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Denoise.h"
#include <random>
#include <numeric>
#include <sstream>
#include <iomanip>
#include <locale>

namespace geofill::survey {
// XY coordinates are local to the cloud. Each unit normal defines a
// vertical plane. The finite interval is used to avoid moving unrelated points.
struct Options {
    double tolerance=.015, length=.50, gap=.20, snap=.08, move=.010, gain=.75;
    int support=35, maximum=16;
    bool protect=true;
};
struct Wall {
    Point origin{}, axis{}, normal{};
    double start=0,end=0,low=0,high=0;
    double along(Point p) const {return dot(p-origin,axis);}
    double residual(Point p) const {return dot(p-origin,normal);}
    Point at(double t,double z) const {auto p=origin+axis*t; p.z=z; return p;}
};
struct Corner {Point p; int first,second;};
struct Plan {
    std::vector<Wall> walls;
    std::vector<Corner> corners;
    double level=0;
};
inline double cross(Point a,Point b){return a.x*b.y-a.y*b.x;}
inline Wall line(Point center,Point axis){
    const double n=std::hypot(axis.x,axis.y);
    if(!(n>0)) throw std::invalid_argument("Degenerate direction.");
    return {center,{axis.x/n,axis.y/n,0},{-axis.y/n,axis.x/n,0}};
}
// Orthogonal least squares, centered for numerical stability.
inline Wall fit(const std::vector<Point>& points) {
    Point mean{};
    for(auto p:points)mean=mean+p;
    mean=mean*(1.0/points.size());
    double xx=0,xy=0,yy=0;
    for(auto p:points){auto q=p-mean;xx+=q.x*q.x;xy+=q.x*q.y;yy+=q.y*q.y;}
    const double a=.5*std::atan2(2*xy,xx-yy);
    auto w=line(mean,{std::cos(a),std::sin(a),0});
    w.low=w.high=points.front().z;
    for(auto p:points){
        const double t=w.along(p);
        w.start=std::min(w.start,t);w.end=std::max(w.end,t);
        w.low=std::min(w.low,p.z);w.high=std::max(w.high,p.z);
    }
    return w;
}
inline void corners(Plan& plan,const Options& opt){
    struct Match {double score;int a,b;bool rightA,rightB;double ta,tb;};
    std::vector<Match> matches;
    auto& walls=plan.walls;
    const int count=static_cast<int>(walls.size());
    for(int i=0;i<count;++i)for(int j=i+1;j<count;++j){
        const auto& a=walls[i];const auto& b=walls[j];
        const double det=cross(a.axis,b.axis);
        if(std::abs(det)<.5 || std::max(a.low,b.low)>std::min(a.high,b.high)+opt.tolerance)continue;
        const Point d=b.origin-a.origin;
        const double u=cross(d,b.axis)/det, v=cross(d,a.axis)/det;
        const bool hi=u>(a.start+a.end)*.5,hj=v>(b.start+b.end)*.5;
        const double da=std::abs(u-(hi?a.end:a.start)),db=std::abs(v-(hj?b.end:b.start));
        if(da<=std::min(opt.snap,.25*(a.end-a.start)) && db<=std::min(opt.snap,.25*(b.end-b.start)))
            matches.push_back({da+db,i,j,hi,hj,u,v});
    }
    std::sort(matches.begin(),matches.end(),[](auto a,auto b){return a.score<b.score;});
    std::vector<bool> used(count*2);
    for(const auto& m:matches) {
        const int ia=2*m.a+m.rightA,ib=2*m.b+m.rightB;
        if(used[ia] || used[ib])continue;
        auto& a=walls[m.a]; auto& b=walls[m.b];
        (m.rightA?a.end:a.start)=m.ta;
        (m.rightB?b.end:b.start)=m.tb;
        used[ia]=used[ib]=true;
        plan.corners.push_back({a.at(m.ta,plan.level),m.a,m.b});
    }
}
// Keep the best connected run. Selection uses the sampled points; projection
// and the quality statistics subsequently use the complete selected cloud.
inline std::vector<Point> run(const std::vector<Point>& src,const Wall& w,const Options& o){
    std::vector<Point> in;
    for(auto p:src)if(std::abs(w.residual(p))<=o.tolerance)in.push_back(p);
    std::sort(in.begin(),in.end(),[&](Point a,Point b){return w.along(a)<w.along(b);});
    std::size_t best=0,from=0;
    for(std::size_t i=0,j=0;i<in.size();i=j){
        j=i+1;
        while(j<in.size() && w.along(in[j])-w.along(in[j-1])<=o.gap)++j;
        if(j-i>best && w.along(in[j-1])-w.along(in[i])>=o.length){best=j-i;from=i;}
    }
    if(best<static_cast<std::size_t>(o.support))return {};
    return {in.begin()+from,in.begin()+from+best};
}
template<class Read,class Tick>
Plan detect(std::size_t n,Read read,const Options& o,Tick tick) {
    if(!n || !(o.tolerance>0 && o.length>=6*o.tolerance && o.gap>0 && o.snap>=0 &&
       o.move>=0 && o.gain>=0 && o.gain<=1 && o.support>=5 && o.maximum>0 && o.maximum<=100))
        throw std::invalid_argument("Check settings. Min length must be at least 6 times the tolerance.");
    std::mt19937_64 rng(202604);
    std::vector<Point> data;
    constexpr std::size_t sampleLimit=40000;
    data.reserve(std::min(n,sampleLimit));
    for(std::size_t i=0;i<n;++i){
        if(i%32768==0 && !tick(.12*i/n))return {};
        const auto p=read(i);
        if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z))
            throw std::invalid_argument("Input contains a non-finite point.");
        if(data.size()<sampleLimit)data.push_back(p);
        else {const auto k=std::uniform_int_distribution<std::size_t>(0,i)(rng);if(k<sampleLimit)data[k]=p;}
    }
    std::shuffle(data.begin(),data.end(),rng);
    std::vector<double> heights;
    for(auto p:data)heights.push_back(p.z);
    auto mid=heights.begin()+heights.size()/2;
    std::nth_element(heights.begin(),mid,heights.end());
    Plan plan; plan.level=*mid;
    for(int pass=0;pass<o.maximum && data.size()>=static_cast<std::size_t>(o.support);++pass) {
        // Score against a bounded random subset. A band with similar density
        // on either side is weak evidence for a real wall.
        const std::size_t limit=std::min<std::size_t>(data.size(),3000);
        std::uniform_int_distribution<std::size_t> pick(0,data.size()-1);
        std::vector<std::pair<double,Wall>> candidates;
        for(int it=0;it<768;++it) {
            if(it%64==0 && !tick(.12+.88*(pass+it/768.)/o.maximum))return {};
            Point p=data[pick(rng)],q=data[pick(rng)];
            if(std::hypot(q.x-p.x,q.y-p.y)<.35*o.length)continue;
            Wall w=line(p,q-p);
            double score=0;
            for(std::size_t k=0;k<limit;++k) {
                double d=std::abs(w.residual(data[k]))/o.tolerance;
                if(d<=1)score+=1-.4*d*d;
                else if(d<=3)score-=.45;
            }
            if(score>0)candidates.emplace_back(score,w);
        }
        std::sort(candidates.begin(),candidates.end(),[](auto& a,auto& b){return a.first>b.first;});
        std::vector<Wall> tried;
        bool found=false;
        for(auto& c:candidates) {
            Wall w=c.second;
            bool duplicate=false;
            for(auto& t:tried)if(std::abs(cross(w.axis,t.axis))<.025 &&
                  std::abs(t.residual(w.origin))<o.tolerance){duplicate=true;break;}
            if(duplicate)continue;
            if(tried.size()>=16)break;
            tried.push_back(w);
            std::vector<Point> in;
            for(int step=0;step<4;++step){
                in=run(data,w,o);
                if(in.empty())break;
                w=fit(in);
            }
            if(in.empty() || w.end-w.start<o.length)continue;
            std::size_t flank=0;
            double ss=0;
            for(const auto p:in){const double r=w.residual(p);ss+=r*r;}
            for(const auto p:data) {
                const double t=w.along(p),d=std::abs(w.residual(p));
                if(t>=w.start && t<=w.end && d>o.tolerance && d<=3*o.tolerance)++flank;
            }
            if(ss>in.size()*.25*o.tolerance*o.tolerance || flank>in.size())continue;
            plan.walls.push_back(w);
            data.erase(std::remove_if(data.begin(),data.end(),[&](Point p){
                double t=w.along(p);
                return t>=w.start-o.tolerance && t<=w.end+o.tolerance &&
                       std::abs(w.residual(p))<=o.tolerance;
            }),data.end());
            found=true;break;
        }
        if(!found)break;
    }
    if(o.snap>0)corners(plan,o);
    return plan;
}

struct Projection { Point point; int id=-1; bool protectedEdge=false; };
inline Projection project(const Plan& plan,const Options& o,Point p) {
    int selected=-1;
    double best=1e300,second=1e300;
    for(std::size_t i=0;i<plan.walls.size();++i) {
        const auto& w=plan.walls[i];
        const auto t=w.along(p);
        if(t<w.start-o.tolerance || t>w.end+o.tolerance ||
           p.z<w.low-o.tolerance || p.z>w.high+o.tolerance)continue;
        const auto d=std::abs(w.residual(p));
        if(d>o.tolerance)continue;
        if(d<best){second=best;best=d;selected=static_cast<int>(i);}
        else if(d<second)second=d;
    }
    Projection result{p,selected,false};
    if(selected<0)return result;
    if(o.protect && second<=o.tolerance){result.protectedEdge=true;return result;}
    const auto& w=plan.walls[selected];
    const double delta=o.gain*w.residual(p);
    if(std::abs(delta)<=o.move)result.point=p-w.normal*delta;
    return result;
}
struct Quality {
    std::size_t count=0;
    double before=0,after=0,movement=0,peak=0;
    void add(double a,double b,double dist) {
        ++count; before+=a*a; after+=b*b; movement+=dist*dist;
        peak=std::max(peak,dist);
    }
    double rms(double value) const {return count?std::sqrt(value/count):0;}
};
inline std::string dxf(const Plan& plan,double scale,Point shift) {
    std::ostringstream s; s.imbue(std::locale::classic());s<<std::fixed<<std::setprecision(9);
    auto vertex=[&](Point p,int i){
        p=p*(1/scale)-shift;
        s<<10+i<<"\n"<<p.x<<"\n"<<20+i<<"\n"<<p.y<<"\n"<<30+i<<"\n"<<p.z<<"\n";
    };
    s<<"0\nSECTION\n2\nHEADER\n9\n$ACADVER\n1\nAC1009\n0\nENDSEC\n0\nSECTION\n2\nENTITIES\n";
    for(auto& w:plan.walls) {
        s<<"0\nLINE\n8\nGF_WALLS\n";
        vertex(w.at(w.start,plan.level),0);vertex(w.at(w.end,plan.level),1);
    }
    for(auto& c:plan.corners){s<<"0\nPOINT\n8\nGF_CORNERS\n";vertex(c.p,0);}
    s<<"0\nENDSEC\n0\nEOF\n";
    return s.str();
}
} // namespace geofill::survey
