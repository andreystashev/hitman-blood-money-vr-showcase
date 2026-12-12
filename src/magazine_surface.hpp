#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <vector>

namespace MagazineSurface {
struct Point {float x,y,z;};
using Index=std::uint16_t;
inline Point Sub(Point a,Point b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Point Cross(Point a,Point b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline float Dot(Point a,Point b){return a.x*b.x+a.y*b.y+a.z*b.z;}

inline void CapLoop(std::vector<Index> loop,const std::vector<Point>& positions,std::vector<Index>& caps){
    if(loop.size()<3||loop.size()>96)return;
    const auto origin=positions[loop[0]];
    Point normal{};
    for(unsigned i=1;i+1<loop.size();++i){
        const auto next=Cross(Sub(positions[loop[i]],origin),Sub(positions[loop[i+1]],origin));
        normal={normal.x+next.x,normal.y+next.y,normal.z+next.z};
    }
    const float length=std::sqrt(Dot(normal,normal));
    if(length<.02f)return;
    for(auto index:loop)if(std::fabs(Dot(Sub(positions[index],origin),normal))>.35f*length)return;
    // The boundary can be concave. Clip ears in the plane of the opening,
    // keeping the original vertices so the native material and UVs still fit.
    const auto turn=[&](Index a,Index b,Index c){
        return Dot(Cross(Sub(positions[b],positions[a]),Sub(positions[c],positions[a])),normal)/length;
    };
    const auto start=caps.size();
    while(loop.size()>3){
        bool clipped=false;
        for(std::size_t i=0;i<loop.size();++i){
            const auto a=loop[(i+loop.size()-1)%loop.size()],b=loop[i],c=loop[(i+1)%loop.size()];
            if(turn(a,b,c)<.001f)continue;
            bool contains=false;
            for(auto other:loop)if(other!=a&&other!=b&&other!=c&&
                turn(a,b,other)>-.001f&&turn(b,c,other)>-.001f&&turn(c,a,other)>-.001f){contains=true;break;}
            if(contains)continue;
            caps.insert(caps.end(),{a,b,c});loop.erase(loop.begin()+i);clipped=true;break;
        }
        if(!clipped){caps.resize(start);return;}
    }
    if(turn(loop[0],loop[1],loop[2])>.001f)caps.insert(caps.end(),loop.begin(),loop.end());
}

inline std::vector<Index> CloseOpenSurfaces(const std::vector<Point>& points,const std::vector<Index>& triangles){
    if(points.empty()||points.size()>1024||triangles.size()%3)return {};
    std::vector<Index> welded(points.size());
    for(unsigned i=0;i<points.size();++i){
        if(!std::isfinite(Dot(points[i],points[i])))return {};
        welded[i]=Index(i);
        for(unsigned j=0;j<i;++j){
            const auto delta=Sub(points[i],points[j]);
            if(Dot(delta,delta)<.02f*.02f){welded[i]=welded[j];break;}
        }
    }
    struct Edge {unsigned count=0;Index from=0,to=0;};
    std::map<std::pair<Index,Index>,Edge> edges;
    std::vector<bool> used(points.size());
    std::vector<Point> surface;
    for(unsigned i=0;i<triangles.size();i+=3){
        Index ids[3]{};for(unsigned j=0;j<3;++j){if(triangles[i+j]>=points.size())return {};ids[j]=welded[triangles[i+j]];}
        if(ids[0]==ids[1]||ids[0]==ids[2]||ids[1]==ids[2])continue;
        for(auto id:ids)if(!used[id]){used[id]=true;surface.push_back(points[id]);}
        for(unsigned j=0;j<3;++j){
            const auto a=ids[j],b=ids[(j+1)%3];auto& edge=edges[std::minmax(a,b)];
            if(!edge.count){edge.from=a;edge.to=b;}++edge.count;
        }
    }
    struct Link {Index next=0;unsigned incoming=0,outgoing=0;bool taken=false;};
    std::vector<Link> joins(points.size());
    for(const auto& item:edges){const auto& edge=item.second;if(edge.count==1){
        joins[edge.to].next=edge.from;++joins[edge.to].outgoing;++joins[edge.from].incoming;}}
    std::vector<Index> caps;
    for(unsigned i=0;i<joins.size();++i){
        auto at=Index(i);std::vector<Index> loop;
        while(!joins[at].taken&&joins[at].incoming==1&&joins[at].outgoing==1){
            joins[at].taken=true;loop.push_back(at);at=joins[at].next;
        }
        if(at!=i||loop.size()<3)continue;
        // A single flat sheet has no volume to close. Leave its original
        // surface alone rather than redrawing the whole face over itself.
        const auto origin=points[loop[0]];
        Point normal{};
        for(unsigned j=1;j+1<loop.size();++j){
            normal=Cross(Sub(points[loop[j]],origin),Sub(points[loop[j+1]],origin));
            if(Dot(normal,normal)>.01f)break;
        }
        const float area=std::sqrt(Dot(normal,normal));
        if(area<.1f||std::none_of(surface.begin(),surface.end(),[&](Point p){return std::fabs(Dot(Sub(p,origin),normal))>.5f*area;}))continue;
        CapLoop(loop,points,caps);
    }
    return caps;
}
}
