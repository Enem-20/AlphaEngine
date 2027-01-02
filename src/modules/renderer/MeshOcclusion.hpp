#pragma once

#include "MeshBounds.hpp"
#include "VisibilityGrid.hpp"
#include <memory>

namespace Alpha::Engine::Render {

// A conservative, aspect-independent depth buffer. Its coordinates are X/W
// and Y/W before the target's height/width correction. Very wide viewports
// may show more than [-2,2] horizontally. Never reject a box crossing this grid.
class MeshOcclusion {
    using Grid = VisibilityGrid;
    static constexpr int width=Grid::width, height=Grid::height;
    static constexpr unsigned maxViews=16;
    static constexpr double nearPlane=Grid::nearPlane, inset=Grid::inset;
    static constexpr double depthMargin=4./65535; // also safe for a 16-bit depth attachment
    std::vector<Grid> grids_;
    unsigned used_{};

    static bool eligible(const Quad& quad) {
        return quad.world() && !quad.overlayWindow && !quad.shader && !quad.mesh->stream &&
            quad.visibility && quad.blend==MaterialBlend::Opaque && quad.color[3]==1 &&
            quad.renderTexture==UINT32_MAX && quad.state==RasterState{} &&
            std::isfinite(quad.mesh->minimumAspect);
    }

    unsigned find(const Quad& quad) const {
        for (unsigned i=0;i<used_;++i)
            if (grids_[i].matches(quad.pass,quad.visibility)) return i;
        return used_;
    }
    Grid* acquire(const Quad& quad) {
        const unsigned i=find(quad);
        if (i<used_) return &grids_[i];
        if (i==maxViews) return nullptr;
        if (i==grids_.size()) grids_.emplace_back();
        ++used_;
        auto& grid=grids_[i];
        grid.pass=quad.pass;
        grid.mask=quad.visibility;
        grid.depth.fill(0);
        return &grid;
    }

    struct Point { double x,y; };
    struct Projection {
        std::array<Point,8> corners;
        double left=width, right=0, top=height, bottom=0;
        double nearest=1, farthest=0;
        unsigned count{};
        // For centered targets, enclose the rotated box in camera space.
        // Independent numerator and depth intervals can only enlarge its
        // footprint. Never use this approximation for an occluder.
        bool target(const MeshDraw& mesh,Vec3 half) {
            auto radius = [&](const auto& row) {
                return std::abs(double(row[0])) * half.x + std::abs(double(row[1])) * half.y +
                       std::abs(double(row[2])) * half.z;
            };
            const double x=mesh.rowX[3], y=mesh.rowY[3], w=mesh.rowW[3];
            const double rz=radius(mesh.rowW), lo=w-rz, hi=w+rz;
            if (!(lo>nearPlane+.0001 && hi<1.e9 && hi<lo*128)) return false;
            const double rx=radius(mesh.rowX), ry=radius(mesh.rowY);
            if (!(std::abs(x)+rx<lo*128 && std::abs(y)+ry<lo*128)) return false;
            const double big=16/lo, small=16/hi;
            left=32+(x-rx)*(x<rx ? big : small);
            right=32+(x+rx)*(x>-rx ? big : small);
            top=16+(y-ry)*(y<ry ? big : small);
            bottom=16+(y+ry)*(y>-ry ? big : small);
            nearest=big*(nearPlane/16);
            return true;
        }
        bool project(const MeshDraw& mesh,Vec3 center,Vec3 half,bool planar) {
            // Every vertex must be safely in front of the near plane. With
            // positive W, projecting all corners also bounds the box interior.
            double minimumW=std::numeric_limits<double>::max(),maximumW=0;
            for (unsigned i=0;i<(planar?4u:8u);++i) {
                const double x=double(center.x)+(i&1?half.x:-half.x);
                const double y=double(center.y)+(i&2?half.y:-half.y);
                const double z=double(center.z)+(i&4?half.z:-half.z);
                auto transform=[&](const auto& row) {
                    return x*row[0]+y*row[1]+z*row[2]+row[3];
                };
                const double w=transform(mesh.rowW);
                if (!(w>nearPlane+.0001 && w<1.e9)) return false;
                const double px=(transform(mesh.rowX)/w+2)*16;
                const double py=(transform(mesh.rowY)/w+1)*16;
                if (!(std::abs(px)<65536 && std::abs(py)<65536)) return false;
                corners[count++]={px,py};
                left=std::min(left,px);
                right=std::max(right,px);
                top=std::min(top,py);
                bottom=std::max(bottom,py);
                minimumW=std::min(minimumW,w);
                maximumW=std::max(maximumW,w);
            }
            // Large local positions cancelled by matrix translations could
            // amplify float rounding past the screen-space safety margin.
            for (const auto* row:{&mesh.rowX,&mesh.rowY,&mesh.rowW}) {
                const double magnitude=(std::abs(center.x)+half.x)*std::abs((*row)[0])+
                    (std::abs(center.y)+half.y)*std::abs((*row)[1])+
                    (std::abs(center.z)+half.z)*std::abs((*row)[2])+std::abs((*row)[3]);
                if (!(magnitude<minimumW*128)) return false;
            }
            nearest=nearPlane/minimumW;
            farthest=nearPlane/maximumW;
            return right-left>inset && bottom-top>inset;
        }
    };

    // The convex hull is exact for a solid unit cube or a unit XY quad.
    // Rasterizing its bounding rectangle instead would hide visible corners.
    struct Hull {
        std::array<Point,16> points;
        unsigned count{};
        explicit Hull(Projection& box) {
            auto begin=box.corners.begin(),end=begin+box.count;
            std::sort(begin,end,[](Point a,Point b){return a.x==b.x?a.y<b.y:a.x<b.x;});
            auto append=[&](Point p,unsigned floor) {
                while (count>=floor+2) {
                    const auto a=points[count-2],b=points[count-1];
                    if ((b.x-a.x)*(p.y-a.y)>(b.y-a.y)*(p.x-a.x)) break;
                    --count;
                }
                points[count++]=p;
            };
            for (auto it=begin;it!=end;++it) append(*it,0);
            const auto floor=count-1;
            for (auto it=end-1;it!=begin;) append(*--it,floor);
            --count;
        }

        void raster(Grid& grid,const Projection& box) const {
            // A cell qualifies only if its least-covered corner lies inside
            // every edge. Solve these linear inequalities once per scanline.
            struct Edge { double nx,ny,c; };
            std::array<Edge,8> edges;
            for (unsigned i=0;i<count;++i) {
                auto a=points[i],b=points[(i+1)%count];
                const auto nx=a.y-b.y, ny=b.x-a.x;
                edges[i]={nx,ny,std::min(nx,0.)+std::min(ny,0.)-nx*a.x-ny*a.y-
                              inset*(std::abs(nx)+std::abs(ny))};
            }
            const int y0=std::max(0,int(std::ceil(box.top))), y1=std::min(height,int(box.bottom));
            for (int y=y0;y<y1;++y) {
                double left=0, right=width-1;
                for (unsigned i=0;i<count && left<=right;++i) {
                    const auto [nx,ny,c]=edges[i];
                    const auto limit=-(ny*y+c);
                    if (nx>0) left=std::max(left,limit/nx);
                    else if (nx<0) right=std::min(right,limit/nx);
                    else if (limit>=0) right=-1;
                }
                if (left>right) continue;
                for (int x=int(std::ceil(left));x<=int(right);++x) {
                    auto& depth=grid.depth[y*width+x];
                    depth=std::max(depth,float(box.farthest));
                }
            }
        }
    };

public:
    void begin() { used_=0; }

    // The renderer may still consume this snapshot after the next begin().
    // Multiple pass/mask combinations stay on the CPU to isolate their depths.
    const VisibilityGrid* exportGrid(std::unique_ptr<VisibilityGrid>& snapshot) const {
        if (used_ != 1) return nullptr;
        if (!snapshot) snapshot = std::make_unique<VisibilityGrid>(grids_.front());
        else *snapshot = grids_.front();
        return snapshot.get();
    }

    // The caller verifies the actual solid shell and the pass visibility mask.
    void occluder(const Quad& quad,bool planar=false,Vec3 center={},Vec3 half={.5f,.5f,.5f}) {
        if (!eligible(quad)) return;
        const auto& mesh=*quad.mesh;
        if (!planar) {
            // Do not infer closed faces from a flattened or singular cube.
            const auto& a=mesh.rowX;
            const auto& b=mesh.rowY;
            const auto& c=mesh.rowW;
            const double det=a[0]*(b[1]*c[2]-b[2]*c[1])+a[1]*(b[2]*c[0]-b[0]*c[2])+
                             a[2]*(b[0]*c[1]-b[1]*c[0]);
            if (!(std::abs(det)>1.e-12)) return;
        }
        Projection box;
        if (planar) half.z=0;
        if (!box.project(mesh,center,half,planar) ||
            box.right-box.left<1 || box.bottom-box.top<1) return;
        const Hull hull(box);
        if (hull.count<3 || hull.count>8) return;
        if (auto* grid=acquire(quad)) hull.raster(*grid,box);
    }

    bool hidden(const Quad& quad,const MeshBounds& bounds) const {
        if (!used_ || !eligible(quad) || !bounds.valid()) return false;
        const auto index=find(quad);
        if (index==used_) return false;
        Projection box;
        if (bounds.centered()) {
            if (!box.target(*quad.mesh,bounds.half())) return false;
        } else if (!box.project(*quad.mesh,bounds.center(),bounds.half(),false)) return false;
        if (box.left<=inset || box.top<=inset || box.right>=width-inset || box.bottom>=height-inset)
            return false;
        const auto& grid=grids_[index];
        const int left=int(box.left-inset), right=int(box.right+inset);
        const int top=int(box.top-inset), bottom=int(box.bottom+inset);
        const double nearest=box.nearest+depthMargin;
        if (left==right && top==bottom) return grid.depth[top*width+left]>nearest;
        for (int y=top;y<=bottom;++y)
            for (int x=left;x<=right;++x)
                if (!(grid.depth[y*width+x]>nearest)) return false;
        return true;
    }
};
}
