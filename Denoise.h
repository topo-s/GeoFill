// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Grid.h"
#include <array>
#include <unordered_map>

namespace geofill {
inline Point operator+(Point a, Point b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Point operator-(Point a, Point b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Point operator*(Point a, double s){return {a.x*s,a.y*s,a.z*s};}
inline double dot(Point a,Point b){return a.x*b.x+a.y*b.y+a.z*b.z;}

struct Filter {
    double radius=0.06;
    double maxMove=0.01;
    double strength=0.75;
    double flatness=0.08;  // smallest eigenvalue / middle eigenvalue
    int minNeighbors=12;  // excludes the query point
    bool adaptive=true;
};
namespace detail {
struct Key {
    int x,y,z;
    bool operator==(const Key& k)const{return x==k.x && y==k.y && z==k.z;}
};
struct Hash {
    std::size_t operator()(const Key& k)const noexcept {
        return (static_cast<unsigned>(k.x)*73856093u) ^
               (static_cast<unsigned>(k.y)*19349663u) ^
               (static_cast<unsigned>(k.z)*83492791u);
    }
};
struct Moments {
    int count=0;
    Point sum{};
    double xx=0,xy=0,xz=0,yy=0,yz=0,zz=0;
    void add(Point p) {
        ++count;
        sum=sum+p;
        xx+=p.x*p.x; xy+=p.x*p.y; xz+=p.x*p.z;
        yy+=p.y*p.y; yz+=p.y*p.z; zz+=p.z*p.z;
    }
    // Coordinates are relative to the query, normalized by the search radius.
    bool plane(const Filter& s, Point& correction) const {
        if(count<s.minNeighbors) return false;
        Point m=sum*(1.0/count);
        double a[3][3]={{xx/count-m.x*m.x,xy/count-m.x*m.y,xz/count-m.x*m.z},
                        {xy/count-m.x*m.y,yy/count-m.y*m.y,yz/count-m.y*m.z},
                        {xz/count-m.x*m.z,yz/count-m.y*m.z,zz/count-m.z*m.z}};
        double v[3][3]={{1,0,0},{0,1,0},{0,0,1}};
        // Symmetric Jacobi eigensolver. Each rotation clears the largest off-diagonal term.
        for(int iter=0;iter<16;++iter) {
            int p=0,q=1;
            if(std::abs(a[0][2])>std::abs(a[p][q])) q=2;
            if(std::abs(a[1][2])>std::abs(a[p][q])) {p=1;q=2;}
            if(std::abs(a[p][q])<1e-14) break;
            double tau=(a[q][q]-a[p][p])/(2*a[p][q]);
            double t=std::copysign(1.0,tau)/(std::abs(tau)+std::sqrt(1+tau*tau));
            double c=1/std::sqrt(1+t*t), b=c*t;
            a[p][p]-=t*a[p][q]; a[q][q]+=t*a[p][q];
            a[p][q]=a[q][p]=0;
            int k=3-p-q;
            const double x=a[k][p], y=a[k][q];
            a[k][p]=a[p][k]=c*x-b*y; a[k][q]=a[q][k]=b*x+c*y;
            for(int j=0;j<3;++j) {
                double old=v[j][p];
                v[j][p]=c*old-b*v[j][q]; v[j][q]=b*old+c*v[j][q];
            }
        }
        int i=0,j=1,k=2;
        if(a[i][i]>a[j][j]) std::swap(i,j);
        if(a[j][j]>a[k][k]) std::swap(j,k);
        if(a[i][i]>a[j][j]) std::swap(i,j);
        // Ignore line-like or mixed-surface neighbourhoods.
        if(a[j][j]<1e-10 || a[j][j]<0.12*a[k][k] || a[i][i]>s.flatness*a[j][j])
            return false;
        Point normal{v[0][i],v[1][i],v[2][i]};
        correction=normal*(dot(m,normal)*s.radius*s.strength);
        return true;
    }
};
} // namespace detail

inline std::vector<Point> denoise(const std::vector<Point>& src, const Filter& s) {
    using namespace detail;
    if(!(s.radius>=1e-12 && s.radius<1e100 && s.maxMove>0 && s.maxMove<=s.radius &&
         s.strength>0 && s.strength<=1 && s.flatness>0 && s.flatness<=1 &&
         s.minNeighbors>=3) || src.empty() || src.size()>2000000)
        throw std::invalid_argument("Check filter parameters and input size (1 to 2 million points).");
    const int n=static_cast<int>(src.size());
    std::vector<Key> keys(n);
    std::vector<int> next(n,-1);
    std::unordered_map<Key,int,Hash> buckets;
    buckets.reserve(n/8+1);
    for(int i=0;i<n;++i) {
        Point d=(src[i]-src[0])*(1/s.radius);
        if(!(std::abs(d.x)<1e9 && std::abs(d.y)<1e9 && std::abs(d.z)<1e9))
            throw std::invalid_argument("Invalid coordinate or radius too small for this extent.");
        keys[i]={int(std::floor(d.x)),int(std::floor(d.y)),int(std::floor(d.z))};
        auto it=buckets.emplace(keys[i],-1).first;
        next[i]=it->second; it->second=i;
    }
    const auto& cells=buckets;
    auto dst=src;
    // Independent writes. All estimates use only the unchanged source.
    #ifdef _OPENMP
    #pragma omp parallel for schedule(dynamic,512) if(n>=10000)
    #endif
    for(int i=0;i<n;++i) {
        const Key key=keys[i];
        Moments full,inner;
        int visits=0;
        for(int z=-1;z<=1 && visits<=4096;++z)
            for(int y=-1;y<=1 && visits<=4096;++y)
                for(int x=-1;x<=1 && visits<=4096;++x) {
                    const auto it=cells.find({key.x+x,key.y+y,key.z+z});
                    if(it==cells.end()) continue;
                    for(int j=it->second;j!=-1;j=next[j]) {
                        if(++visits>4096) break;
                        if(i==j) continue;
                        const Point d=(src[j]-src[i])*(1/s.radius);
                        const double r2=dot(d,d);
                        if(r2>1) continue;
                        full.add(d);
                        if(s.adaptive && r2<=0.36) inner.add(d);
                    }
                }
        if(visits>4096) continue;
        Point delta{};
        if(!full.plane(s,delta) && !(s.adaptive && inner.plane(s,delta))) continue;
        if(dot(delta,delta)<=s.maxMove*s.maxMove) dst[i]=src[i]+delta;
    }
    return dst;
}
} // namespace geofill
