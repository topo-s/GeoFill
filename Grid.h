// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace geofill {
struct Point { double x, y, z; };
struct Settings {
    double step = 0.10;
    int radius = 3;
    int maxHole = 9;
    double maxRange = 0.50;
};
struct Cell {
    double z = 0;
    std::uint32_t count = 0;
    bool seen = false;
};

// The grid is anchored at the minimum XY of the input, treated as a cell centre.
// The caller supplies indexed read access, so there is no second input cloud in RAM.
template<class Read>
std::vector<Point> interpolate(std::size_t n, Read read, Settings s) {
    if (!n || !std::isfinite(s.step) || s.step <= 0 ||
        !std::isfinite(s.maxRange) || s.maxRange <= 0 ||
        s.radius < 1 || s.radius > 8 || s.maxHole < 1 || s.maxHole > 100)
        throw std::invalid_argument("Parametri incorecti sau nor gol.");
    Point lo = read(0), hi = lo;
    for (std::size_t i = 0; i < n; ++i) {
        const Point p = read(i);
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
            throw std::invalid_argument("Exista coordonate nefinite.");
        lo.x = std::min(lo.x,p.x); lo.y = std::min(lo.y,p.y);
        hi.x = std::max(hi.x,p.x); hi.y = std::max(hi.y,p.y);
    }
    const auto index = [&](double value, double base) {
        return std::floor((value-base)/s.step + 0.5);
    };
    const double w = index(hi.x,lo.x)+1, h = index(hi.y,lo.y)+1;
    if (!(w*h <= 4000000.0))
        throw std::length_error("Peste 4 milioane de celule. Mariti pasul sau decupati norul.");
    const int width = static_cast<int>(w), height = static_cast<int>(h);
    std::vector<Cell> grid(width*height);
    for (std::size_t i = 0; i < n; ++i) {
        const Point p = read(i);
        int x = static_cast<int>(index(p.x,lo.x)), y = static_cast<int>(index(p.y,lo.y));
        auto& c = grid[y*width+x];
        c.z += (p.z-c.z) / ++c.count;
    }
    std::vector<Point> result;
    std::vector<int> queue;
    std::vector<Point> patch;
    for (int id=0; id<width*height; ++id) {
        if (grid[id].seen || grid[id].count) continue;
        queue.clear();
        queue.push_back(id);
        grid[id].seen = true;
        bool open = false;
        // Eight-connected empty components. A diagonal path to the border is open.
        for (std::size_t k=0; k<queue.size(); ++k) {
            int x = queue[k]%width, y = queue[k]/width;
            if (x==0 || x==width-1 || y==0 || y==height-1) open = true;
            for (int j=std::max(0,y-1); j<=std::min(height-1,y+1); ++j)
                for (int i=std::max(0,x-1); i<=std::min(width-1,x+1); ++i) {
                    int q = j*width+i;
                    if (!grid[q].seen && !grid[q].count) {
                        grid[q].seen = true;
                        queue.push_back(q);
                    }
                }
        }
        if (open || queue.size()>static_cast<std::size_t>(s.maxHole)) continue;
        patch.clear();
        for (int q : queue) {
            const int x = q%width, y = q/width, r = s.radius;
            double total=0, weights=0;
            double low=std::numeric_limits<double>::infinity(), high=-low;
            int samples=0;
            for (int j=std::max(0,y-r); j<=std::min(height-1,y+r); ++j)
                for (int i=std::max(0,x-r); i<=std::min(width-1,x+r); ++i) {
                    int d2=(x-i)*(x-i)+(y-j)*(y-j);
                    const auto& c=grid[j*width+i];
                    if (!d2 || d2>r*r || !c.count) continue;
                    low=std::min(low,c.z); high=std::max(high,c.z);
                    total += c.z/d2; weights += 1.0/d2; ++samples;
                }
            // Reject the whole hole if any of its cells lacks support.
            if (samples<3 || high-low>s.maxRange || !std::isfinite(total)) break;
            patch.push_back({lo.x+x*s.step,lo.y+y*s.step,total/weights});
        }
        if (patch.size()==queue.size())
            result.insert(result.end(),patch.begin(),patch.end());
    }
    return result;
}
} // namespace geofill
