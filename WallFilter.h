// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Denoise.h"

namespace geofill {
struct WallSettings {
    Point up{0,0,1};
    double cell=0.10;
    double maxMove=0.010;
    double strength=0.75;
};

namespace wall {
inline constexpr std::size_t perCell=48;
inline Point cross(Point a,Point b) {
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
inline Point unit(Point p) {
    double norm=std::sqrt(dot(p,p));
    if(!(norm>1e-12 && std::isfinite(norm))) throw std::invalid_argument("Invalid up direction");
    return p*(1/norm);
}
struct Bucket {
    detail::Key key;
    std::vector<unsigned> ids;
};

// Coordinates in cell widths relative to the query cell's centre. Require
// support around the centre so a patch cannot extrapolate across an opening.
struct Patch {
    Point normal{},mean{};
    bool fit(const Point* samples,int count,int innerCount,Point up) {
        Filter cfg;
        cfg.minNeighbors=24;
        cfg.flatness=.085;
        detail::Moments moments;
        for(int i=0;i<innerCount;++i) moments.add(samples[i]);
        Point unused{},local{};
        if(!moments.plane(cfg,unused,&local) || std::abs(dot(up,local))>.20) return false;
        const auto innerMean=moments.sum*(1./innerCount);
        for(int i=innerCount;i<count;++i) moments.add(samples[i]);
        cfg.minNeighbors=60;
        cfg.flatness=.035;
        if(!moments.plane(cfg,unused,&normal) || std::abs(dot(up,normal))>.17 ||
           std::abs(dot(local,normal))<.9962) return false; // about 5 degrees
        mean=moments.sum*(1./count);
        if(std::abs(dot(innerMean-mean,normal))>.045) return false;

        Point t=unit(cross(normal,up)), v=cross(normal,t);
        int sectors[8]={};
        int histogram[29]={};
        double variance=0;
        int outside=0;
        for(int i=0;i<count;++i) {
            Point p=samples[i];
            double d=dot(p-mean,normal);
            variance+=d*d;
            if(std::abs(d)>.40) {++outside; continue;}
            ++histogram[14+int(std::round(d/.03))];
            double u=dot(p,t), h=dot(p,v);
            if(u*u+h*h<1.44) continue;
            ++sectors[(u>0?4:0)+(h>0?2:0)+(std::abs(u)>std::abs(h)?1:0)];
        }
        if(variance>.0324*count || outside*50>count) return false;
        for(int n:sectors) if(n<2) return false;
        // Two distinct depth peaks often mean a reveal or a second skin.
        // Reject the whole patch if a well-populated pair has a deep valley.
        int left[29]={},right[29]={},smooth[29]={};
        for(int i=1;i<=27;++i) {
            smooth[i]=histogram[i-1]+2*histogram[i]+histogram[i+1];
            left[i]=std::max(left[i-1],smooth[i]);
        }
        for(int i=27;i>=1;--i) right[i]=std::max(right[i+1],smooth[i]);
        for(int i=3;i<=25;++i) {
            int peak=std::min(left[i-2],right[i+2]);
            if(peak*6>count && smooth[i]*2<peak) return false;
        }
        return true;
    }
};
} // namespace wall

// read(i) always reads the immutable source. write(i,p) must allow concurrent
// writes to distinct slots. Every point, including protected ones, is emitted.
template<class Read,class Write>
bool filterWalls(std::size_t n,Read read,Write write,const WallSettings& s,
                 Progress& pg,unsigned requested=0) {
    if(!n || n>std::numeric_limits<int>::max() ||
       !(s.cell>1e-12 && s.cell<1e100 && s.maxMove>0 && s.maxMove<=.15*s.cell*(1+1e-12) &&
         s.strength>0 && s.strength<=1)) throw std::invalid_argument("Invalid wall filter settings or count");
    if(pg.cancel.load()) return false;
    const Point up=wall::unit(s.up), origin=read(0);
    const double inv=1/s.cell;
    std::unordered_map<detail::Key,unsigned,detail::Hash> index;
    std::vector<wall::Bucket> buckets;
    for(unsigned i=0;i<n;++i) {
        if((i&4095)==0) {
            pg.indexed.store(i);
            if(pg.cancel.load()) return false;
        }
        const Point p=(read(i)-origin)*inv;
        if(!(std::abs(p.x)<1e9 && std::abs(p.y)<1e9 && std::abs(p.z)<1e9))
            throw std::invalid_argument("Invalid XYZ or cloud extent");
        detail::Key key{int(std::floor(p.x)),int(std::floor(p.y)),int(std::floor(p.z))};
        auto item=index.emplace(key,static_cast<unsigned>(buckets.size()));
        if(item.second) buckets.push_back({key,{}});
        buckets[item.first->second].ids.push_back(i);
    }
    const auto& lookup=index;
    const auto& cells=buckets;
    pg.indexed.store(n);
    constexpr std::size_t batch=64;
    const std::size_t blocks=(cells.size()+batch-1)/batch;
    const unsigned threads=static_cast<unsigned>(std::min<std::size_t>(blocks,
        requested?std::min(requested,availableThreads()):availableThreads()));
    pg.blocks.store(blocks);
    pg.workers.store(threads);
    std::atomic<std::size_t> cursor{0};
    std::mutex lock;
    std::exception_ptr error;
    struct Stats {
        std::size_t measured=0,processed=0;
        double before=0,after=0;
    };
    auto process=[&](std::size_t j,Stats& stats) {
        const auto& cell=cells[j];
        const auto key=cell.key;
        const Point center=origin+Point{key.x+.5,key.y+.5,key.z+.5}*s.cell;
        // Bound the weight of very dense scan lines and the per-cell work.
        std::array<Point,125*wall::perCell> samples;
        int count=0;
        auto gather=[&](int radius){
            for(int z=-radius;z<=radius;++z)
                for(int y=-radius;y<=radius;++y)
                    for(int x=-radius;x<=radius;++x) {
                        if(radius==2 && std::abs(x)<2 && std::abs(y)<2 && std::abs(z)<2) continue;
                        auto pos=lookup.find({key.x+x,key.y+y,key.z+z});
                        if(pos==lookup.end()) continue;
                        const auto& ids=cells[pos->second].ids;
                        const std::size_t take=std::min(wall::perCell,ids.size());
                        for(std::size_t k=0;k<take;++k)
                            samples[count++]=(read(ids[k*ids.size()/take])-center)*inv;
                    }
        };
        gather(1);
        const int inner=count;
        if(inner>=24) gather(2);
        wall::Patch patch;
        const bool fit=inner>=24 && patch.fit(samples.data(),count,inner,up);
        for(unsigned i:cell.ids) {
            if((stats.processed&1023)==0 && pg.cancel.load()) return;
            const auto p=read(i);
            Point result=p;
            double distance=0;
            if(fit) {
                distance=dot((p-center)*inv-patch.mean,patch.normal);
                // Taper far residuals to zero instead of pulling other layers in.
                const double weight=std::clamp((.40-std::abs(distance))/.15,0.,1.);
                const double d=std::clamp(distance*s.cell*s.strength,-s.maxMove,s.maxMove);
                result=p-patch.normal*(weight*d);
            }
            if constexpr(std::is_void_v<decltype(write(i,result))>) write(i,result);
            else result=write(i,result);
            ++stats.processed;
            if(fit && std::abs(distance)<.40) {
                const double before=distance*s.cell;
                const double after=before+dot(result-p,patch.normal);
                stats.before+=before*before;
                stats.after+=after*after;
                ++stats.measured;
            }
        }
    };
    auto worker=[&]() {
        try {
            Stats stats;
            while(!pg.cancel.load()) {
                const auto block=cursor.fetch_add(1);
                if(block>=blocks) break;
                const auto start=block*batch, end=std::min(start+batch,cells.size());
                const auto last=stats.processed;
                for(auto j=start;j<end;++j) process(j,stats);
                pg.processed.fetch_add(stats.processed-last);
                pg.finished.fetch_add(1);
            }
            std::lock_guard<std::mutex> guard(lock);
            pg.measured+=stats.measured;
            pg.beforeSquared+=stats.before;
            pg.afterSquared+=stats.after;
        } catch(...) {
            std::lock_guard<std::mutex> guard(lock);
            if(!error) error=std::current_exception();
            pg.cancel.store(true);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(threads-1);
    try {
        for(unsigned t=1;t<threads;++t) pool.emplace_back(worker);
    } catch(...) {
        pg.cancel.store(true);
        for(auto& thread:pool) thread.join();
        throw;
    }
    worker();
    for(auto& thread:pool) thread.join();
    if(error) std::rethrow_exception(error);
    if(pg.cancel.load()) return false;
    if(pg.processed.load()!=n) throw std::logic_error("Incomplete wall filter output");
    return true;
}

template<class Read,class Write>
void filterWalls(std::size_t n,Read read,Write write,const WallSettings& s) {
    Progress pg;
    filterWalls(n,read,write,s,pg);
}
} // namespace geofill
