#pragma once

#include <juce_graphics/juce_graphics.h>
#include <array>
#include <vector>

namespace vstools {

struct RoomPoint {
    double x=0,y=0,z=0;
    RoomPoint operator+(RoomPoint p) const { return {x+p.x,y+p.y,z+p.z}; }
    RoomPoint operator-(RoomPoint p) const { return {x-p.x,y-p.y,z-p.z}; }
    RoomPoint operator*(double scale) const { return {x*scale,y*scale,z*scale}; }
    double dot(RoomPoint p) const { return x*p.x+y*p.y+z*p.z; }
    RoomPoint cross(RoomPoint p) const { return {y*p.z-z*p.y,z*p.x-x*p.z,x*p.y-y*p.x}; }
    double length() const { return std::sqrt(dot(*this)); }
    double axis(int i) const { return i==0?x:i==1?y:z; }
    RoomPoint unit() const { return *this*(1./juce::jmax(1.e-10,length())); }
};

struct RoomHit {
    double distance=1.e9;
    RoomPoint normal;
    int surface=1;
};

class RoomGeometry {
public:
    RoomPoint low,high,source,listener;
    double rt60=8.;
    std::array<float,256> plan{};

    RoomHit ray(RoomPoint origin,RoomPoint direction,double limit=1.e9) const;
    RoomPoint place(double x,double y,double height,bool listening) const;
    bool valid(RoomPoint p) const;
    static const std::array<RoomGeometry,12>& spaces();

private:
    struct Face {
        RoomPoint a,e,f,center,normal,low,high;
        int surface;
    };
    struct Cell {
        RoomPoint low,high;
        int left=-1,right=-1,start=0,end=0;
        bool intersects(RoomPoint origin,RoomPoint inverse,double limit) const;
    };
    void triangle(RoomPoint a,RoomPoint b,RoomPoint c,int surface);
    void quad(RoomPoint a,RoomPoint b,RoomPoint c,RoomPoint d,int surface);
    void box(RoomPoint lower,RoomPoint upper);
    void cylinder(RoomPoint center,double radius,double height,int sides);
    void built(int index);
    bool load(const char* bytes,int count);
    void finish();
    int build(int start,int end);
    void visit(int node,RoomPoint origin,RoomPoint direction,RoomPoint inverse,RoomHit&) const;
    std::vector<Face> faces;
    std::vector<Cell> cells;
    std::vector<juce::Point<float>> columns;
    RoomPoint voxelOrigin;
    std::array<int,3> voxelSize{};
    double voxelMetres=0.,radius=0.,columnRadius=0.;
    std::vector<uint8_t> occupancy;
};

}
