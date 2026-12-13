// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Grid.h"
#include <array>
#include <atomic>
#include <exception>
#include <mutex>
#include <thread>
#include <type_traits>
#include <memory>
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
    bool protect=false;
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
    bool plane(const Filter& s, Point& correction,Point* direction=nullptr) const {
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
        if(direction) *direction=normal;
        correction=normal*(dot(m,normal)*s.radius*s.strength);
        return true;
    }
};
} // namespace detail

// One coordinator indexes the source. Workers share only immutable input,
// atomic counters and disjoint output slots. No Qt calls from worker threads.
struct Progress {
    std::atomic<bool> cancel{false};
    std::atomic<std::size_t> indexed{0}, processed{0}, blocks{0}, finished{0}, dense{0};
    std::size_t guarded=0, measured=0;
    double beforeSquared=0, afterSquared=0; // read after joining workers
    std::atomic<unsigned> workers{0};
};
inline unsigned availableThreads() {
    return std::max(1u,std::thread::hardware_concurrency());
}

namespace detail {
using Id=std::uint32_t;
struct Block {
    Key base;
    std::vector<Id> ids; // source indices, including the one-cell halo
};
inline int floorDiv(int n,int width) {
    return n/width-(n%width<0 ? 1:0);
}
inline Key originFor(Key k,int w) {
    return {floorDiv(k.x,w)*w,floorDiv(k.y,w)*w,floorDiv(k.z,w)*w};
}
inline Key cellOf(Point p,Point anchor,double inv) {
    const Point d=(p-anchor)*inv;
    if(!(std::abs(d.x)<1e9 && std::abs(d.y)<1e9 && std::abs(d.z)<1e9))
        throw std::invalid_argument("Invalid coordinate or radius too small for this extent.");
    return {int(std::floor(d.x)),int(std::floor(d.y)),int(std::floor(d.z))};
}
struct CellList {
    std::vector<Id> ids;
    // The existing 4096-candidate guard counts the query itself.
    void add(Id i) { if(ids.size()<4097) ids.push_back(i); }
};
} // namespace detail

// read(i) returns an immutable XYZ. write(i,p) must support independent writes
// to distinct slots. Until success the caller owns an unpublished result.
template<class Read,class Write>
bool filterBlocks(std::size_t n,Read read,Write write,const Filter& s,
                  Progress& pg,unsigned requested=0,int width=16) {
    using namespace detail;
    if(!n || n>std::numeric_limits<Id>::max() || width<2 || width>64 ||
       !(s.radius>=1e-12 && s.radius<1e100 && s.maxMove>0 && s.maxMove<=s.radius &&
         s.strength>0 && s.strength<=1 && s.flatness>0 && s.flatness<=1 && s.minNeighbors>=3))
        throw std::invalid_argument("Invalid size or parameters. Max movement must not exceed the radius.");
    if(pg.cancel.load()) return false;
    const Point anchor=read(0);
    const double inv=1/s.radius;
    std::vector<Block> blocks;
    {
        std::unordered_map<Key,std::size_t,Hash> lookup;
        // Only boundary cells are shared. Include diagonals at edges and corners.
        for(std::size_t i=0;i<n;++i) {
            if((i&4095)==0) {
                pg.indexed.store(i);
                if(pg.cancel.load()) return false;
            }
            const auto cell=cellOf(read(static_cast<Id>(i)),anchor,inv);
            const auto base=originFor(cell,width);
            const auto adjacent=[width](int v){return v==0?-width:(v==width-1?width:0);};
            const int dx=adjacent(cell.x-base.x),dy=adjacent(cell.y-base.y),dz=adjacent(cell.z-base.z);
            for(int z=0;z<=(dz!=0);++z)
                for(int y=0;y<=(dy!=0);++y)
                    for(int x=0;x<=(dx!=0);++x) {
                        const Key b{base.x+x*dx,base.y+y*dy,base.z+z*dz};
                        const auto it=lookup.try_emplace(b,blocks.size());
                        if(it.second) blocks.push_back({b,{}});
                        blocks[it.first->second].ids.push_back(static_cast<Id>(i));
                    }
        }
        pg.indexed.store(n);
    }
    pg.blocks.store(blocks.size());
    const unsigned threads=static_cast<unsigned>(std::min<std::size_t>(
        requested?std::min(requested,availableThreads()):availableThreads(),blocks.size()));
    pg.workers.store(threads);
    std::atomic<std::size_t> cursor{0};
    std::mutex errLock;
    std::exception_ptr failure;
    auto work=[&]() {
      try {
        std::size_t guarded=0, measured=0;
        double before=0, after=0;
        const int stride=width+2, layer=stride*stride;
        std::vector<CellList> cells(stride*layer);
        std::vector<int> touched;
        while(!pg.cancel.load()) {
            const auto bi=cursor.fetch_add(1);
            if(bi>=blocks.size()) break;
            auto& block=blocks[bi];
            const Key b=block.base;
            const auto local=[&](Key k){
                return (k.x-b.x+1)+stride*(k.y-b.y+1)+layer*(k.z-b.z+1);
            };
            for(const auto c:touched) cells[c].ids.clear();
            touched.clear();
            std::size_t seen=0;
            for(Id i:block.ids) {
                if((seen++&2047)==0 && pg.cancel.load()) return;
                const int c=local(cellOf(read(i),anchor,inv));
                if(cells[c].ids.empty()) touched.push_back(c);
                cells[c].add(i);
            }
            std::size_t count=0,dense=0;
            for(Id i:block.ids) {
                if(pg.cancel.load()) return;
                const Point p=read(i);
                const auto k=cellOf(p,anchor,inv);
                if(k.x<b.x || k.x>=b.x+width || k.y<b.y || k.y>=b.y+width ||
                   k.z<b.z || k.z>=b.z+width) continue;
                const int c=local(k);
                // Sum bucket sizes first, so pathological densities cannot
                // trigger a quadratic scan. Dense points are reported separately.
                std::size_t visits=0;
                const CellList* lists[27];
                int used=0;
                for(int z=-layer;z<=layer;z+=layer)
                    for(int y=-stride;y<=stride;y+=stride)
                        for(int x=-1;x<=1;++x) {
                            const auto& cell=cells[c+z+y+x];
                            visits+=cell.ids.size();
                            if(!cell.ids.empty()) lists[used++]=&cell;
                        }
                Point result=p,normal{};
                bool measuredHere=false;
                double signedDistance=0;
                if(visits>4096) ++dense;
                else if(visits>static_cast<std::size_t>(s.minNeighbors)) {
                    Moments full,inner;
                    for(int j=0;j<used;++j) {
                        const auto& ids=lists[j]->ids;
                        // Preserve the original traversal order within each voxel.
                        for(auto it=ids.rbegin();it!=ids.rend();++it) {
                            if(i==*it) continue;
                            const Point d=(read(*it)-p)*inv;
                            const double r2=dot(d,d);
                            if(r2>1) continue;
                            full.add(d);
                            if((s.adaptive || s.protect) && r2<=0.36) inner.add(d);
                        }
                    }
                    Point delta{},smallDelta{},smallNormal{};
                    const bool outer=full.plane(s,delta,&normal);
                    bool accepted=outer;
                    if(s.protect) {
                        // Require consistency across scales when both scales have
                        // support. A mixed neighbourhood is kept unchanged.
                        const bool smallValid=inner.plane(s,smallDelta,&smallNormal);
                        if(outer && inner.count>=s.minNeighbors &&
                           (!smallValid || std::abs(dot(normal,smallNormal))<0.9659258262890683)) {
                            accepted=false;
                        }
                        if(!outer && smallValid && s.adaptive) {
                            // Only retry where the outer fit is marginally noisy
                            // and agrees with the small plane to within 15 degrees.
                            Filter relaxed=s;
                            relaxed.flatness=std::min(.15,s.flatness*1.5);
                            Point trial{},axis{};
                            if(full.plane(relaxed,trial,&axis) &&
                               std::abs(dot(axis,smallNormal))>=0.9659258262890683) {
                                accepted=true;delta=smallDelta;normal=smallNormal;
                            }
                        }
                        if(!accepted && (outer || smallValid)) ++guarded;
                    } else if(!outer && s.adaptive) {
                        accepted=inner.plane(s,delta,&normal);
                    }
                    if(accepted) {
                        measuredHere=true;
                        signedDistance=dot(delta,normal)/s.strength;
                        if(dot(delta,delta)<=s.maxMove*s.maxMove) result=p+delta;
                    }
                }
                // GUI callback returns the coordinates actually stored after
                // rounding. Existing void callbacks retain double precision.
                if constexpr(std::is_void_v<decltype(write(i,result))>) write(i,result);
                else result=write(i,result);
                if(measuredHere) {
                    const double residual=signedDistance-dot(result-p,normal);
                    before+=signedDistance*signedDistance;after+=residual*residual;++measured;
                }
                if(++count==512) {pg.processed.fetch_add(count); count=0;}
            }
            pg.processed.fetch_add(count);
            pg.dense.fetch_add(dense);
            std::vector<Id>().swap(block.ids);
            pg.finished.fetch_add(1);
        }
        std::lock_guard<std::mutex> collect(errLock);
        pg.guarded+=guarded; pg.measured+=measured;
        pg.beforeSquared+=before; pg.afterSquared+=after;
      } catch(...) {
        std::lock_guard<std::mutex> lock(errLock);
        if(!failure) failure=std::current_exception();
        pg.cancel.store(true);
      }
    };
    std::vector<std::thread> pool;
    pool.reserve(threads-1);
    try {
        for(unsigned t=1;t<threads;++t) pool.emplace_back(work);
    } catch(...) {
        pg.cancel.store(true);
        for(auto& thread:pool) thread.join();
        throw;
    }
    work();
    for(auto& thread:pool) thread.join();
    if(failure) std::rethrow_exception(failure);
    if(pg.cancel.load()) return false;
    if(pg.processed.load()!=n) throw std::logic_error("Incomplete block coverage.");
    return true;
}

inline std::vector<Point> denoise(const std::vector<Point>& src,const Filter& s) {
    Progress pg;
    std::vector<Point> dst(src.size());
    filterBlocks(src.size(),[&](unsigned i){return src[i];},
                 [&](unsigned i,Point p){dst[i]=p;},s,pg);
    return dst;
}
} // namespace geofill
