#include "RoomGeometry.h"
#include "RigLoomRoomData.h"
#include <cstring>

namespace vstools {
namespace {
using namespace juce;

RoomPoint minPoint(RoomPoint a,RoomPoint b) {return {jmin(a.x,b.x),jmin(a.y,b.y),jmin(a.z,b.z)};}
RoomPoint maxPoint(RoomPoint a,RoomPoint b) {return {jmax(a.x,b.x),jmax(a.y,b.y),jmax(a.z,b.z)};}
}

const std::array<RoomGeometry,12>& RoomGeometry::spaces() {
    static const auto data=[] {
        std::array<RoomGeometry,12> result;
        const double times[]={36,17,18,10,8.9,12,4.8,3.2,4.8,3.1,5.9,1.8};
        const std::pair<const char*,int> files[] {
            {RigLoomRoomData::pantheon_bin,RigLoomRoomData::pantheon_binSize},
            {RigLoomRoomData::hintze_bin,RigLoomRoomData::hintze_binSize},
            {RigLoomRoomData::leake_bin,RigLoomRoomData::leake_binSize},
            {RigLoomRoomData::oldchurch_bin,RigLoomRoomData::oldchurch_binSize},
            {RigLoomRoomData::undercroft_bin,RigLoomRoomData::undercroft_binSize},
            {RigLoomRoomData::bartless_bin,RigLoomRoomData::bartless_binSize},
            {RigLoomRoomData::stourton_bin,RigLoomRoomData::stourton_binSize},
            {RigLoomRoomData::mosque_bin,RigLoomRoomData::mosque_binSize},
            {RigLoomRoomData::salt_bin,RigLoomRoomData::salt_binSize}
        };
        for(int i=0;i<(int)result.size();++i) {
            auto& room=result[(size_t)i];
            room.rt60=times[i];
            if(i<3)room.built(i);
            else if(!room.load(files[i-3].first,files[i-3].second)) {
                jassertfalse;
                room=RoomGeometry{};
                room.built(0);
            }
            room.finish();
        }
        return result;
    }();
    return data;
}

bool RoomGeometry::load(const char* bytes,int length) {
    if(length<36 || std::memcmp(bytes,"CSP1",4)!=0)return false;
    MemoryInputStream in(bytes,(size_t)length,false);
    in.skipNextBytes(4);
    const auto vertices=in.readInt(),triangles=in.readInt();
    if(vertices<=0 || triangles<=0 || 36+6LL*vertices+13LL*triangles+56>length)return false;
    auto point=[&] {return RoomPoint{in.readFloat(),in.readFloat(),in.readFloat()};};
    low=point();high=point();
    const auto extent=high-low;
    std::vector<RoomPoint> points((size_t)vertices);
    for(auto& p:points) p=low+RoomPoint{
        (uint16_t)in.readShort()*extent.x/65535.,
        (uint16_t)in.readShort()*extent.y/65535.,
        (uint16_t)in.readShort()*extent.z/65535.};
    const auto materials=bytes+36+6LL*vertices+12LL*triangles;
    faces.reserve((size_t)triangles);
    for(int i=0;i<triangles;++i) {
        const auto a=in.readInt(),b=in.readInt(),c=in.readInt();
        if(jmin(a,b,c)<0 || jmax(a,b,c)>=vertices)return false;
        triangle(points[(size_t)a],points[(size_t)b],points[(size_t)c],jlimit(0,3,(int)materials[i]));
    }
    in.skipNextBytes(triangles+sizeof(float));
    source=point();listener=point();voxelOrigin=point();voxelMetres=in.readFloat();
    for(auto& n:voxelSize)n=in.readInt();
    if(voxelMetres<=0 || std::any_of(voxelSize.begin(),voxelSize.end(),[](int n){return n<=0 || n>8192;}))
        return false;
    const auto count=(1LL*voxelSize[0]*voxelSize[1]*voxelSize[2]+7)/8;
    if(count>length-in.getPosition())return false;
    occupancy.resize((size_t)count);
    return in.read(occupancy.data(),(int)count)==count && !faces.empty();
}

void RoomGeometry::triangle(RoomPoint a,RoomPoint b,RoomPoint c,int material) {
    const auto e=b-a,f=c-a,n=e.cross(f);
    if(n.dot(n)<1.e-14)return;
    faces.push_back({a,e,f,(a+b+c)*(1./3.),n.unit(),minPoint(a,minPoint(b,c)),maxPoint(a,maxPoint(b,c)),material});
}

void RoomGeometry::quad(RoomPoint a,RoomPoint b,RoomPoint c,RoomPoint d,int material) {
    triangle(a,b,c,material);triangle(a,c,d,material);
}

void RoomGeometry::box(RoomPoint a,RoomPoint b) {
    const RoomPoint p[]={a,{b.x,a.y,a.z},{b.x,a.y,b.z},{a.x,a.y,b.z},
        {a.x,b.y,a.z},{b.x,b.y,a.z},b,{a.x,b.y,b.z}};
    quad(p[0],p[1],p[2],p[3],0);quad(p[4],p[5],p[6],p[7],2);
    for(int i=0;i<4;++i)quad(p[i],p[(i+1)%4],p[(i+1)%4+4],p[i+4],1);
}

void RoomGeometry::cylinder(RoomPoint center,double r,double height,int sides) {
    const RoomPoint up={0,height,0};
    for(int i=0;i<sides;++i) {
        const auto a=double(i)*MathConstants<double>::twoPi/sides;
        const auto b=double(i+1)*MathConstants<double>::twoPi/sides;
        const auto p=center+RoomPoint{r*std::cos(a),0.,r*std::sin(a)};
        const auto q=center+RoomPoint{r*std::cos(b),0.,r*std::sin(b)};
        quad(p,q,q+up,p+up,1);
        triangle(center,p,q,0);triangle(center+up,p+up,q+up,2);
    }
}

void RoomGeometry::built(int index) {
    constexpr RoomPoint extents[]={{28.35,4.27,28.35},{51.8,7.62,39.6},{69.,9.,32.5}};
    const auto e=extents[index];
    low={-e.x,0,-e.z};high={e.x,e.y,e.z};
    if(index==0) {radius=e.x;cylinder({},radius,e.y,96);}
    else box(low,high);
    source={-e.x*.24,e.y*.34,-e.z*.18};
    listener={e.x*.24,e.y*.39,e.z*.24};
    const double spacing=index==0?4.9:index==1?6.1:4.8;
    columnRadius=index==0?.29:index==1?.51:.42;
    for(double x=spacing*.5-e.x;x<e.x-1.;x+=spacing)for(double z=spacing*.5-e.z;z<e.z-1.;z+=spacing) {
        if(radius && std::hypot(x,z)>radius-spacing*.6)continue;
        columns.emplace_back((float)x,(float)z);
        cylinder({x,0,z},columnRadius,e.y,8);
    }
}

bool RoomGeometry::valid(RoomPoint p) const {
    if(!occupancy.empty()) {
        const auto relative=(p-voxelOrigin)*(1./voxelMetres);
        const int x=(int)std::floor(relative.x),y=(int)std::floor(relative.y),z=(int)std::floor(relative.z);
        if(x<0 || y<0 || z<0 || x>=voxelSize[0] || y>=voxelSize[1] || z>=voxelSize[2])return false;
        const size_t at=(size_t)x+(size_t)voxelSize[0]*(y+(size_t)voxelSize[1]*z);
        return (occupancy[at/8] & (1u<<(at%8)))!=0;
    }
    if(p.x<=low.x || p.x>=high.x || p.y<=low.y || p.y>=high.y || p.z<=low.z || p.z>=high.z
        || (radius && std::hypot(p.x,p.z)>radius-.12))return false;
    return std::none_of(columns.begin(),columns.end(),[&](Point<float> column) {
        const auto x=p.x-column.x,z=p.z-column.y;
        return x*x+z*z<columnRadius*columnRadius;
    });
}

RoomPoint RoomGeometry::place(double x,double y,double height,bool listening) const {
    const auto e=high-low;
    auto target=low+RoomPoint{e.x*(.5+.47*x),e.y*(.03+.94*height),e.z*(.5+.47*y)};
    if(valid(target))return target;
    const auto anchor=listening?listener:source;
    for(int i=1;i<=16;++i) {
        const auto test=target+(anchor-target)*(i/16.);
        if(valid(test))return test;
    }
    return anchor;
}

void RoomGeometry::finish() {
    cells.reserve(faces.size()/3);
    build(0,(int)faces.size());
    const auto e=high-low;
    for(int y=0;y<16;++y)for(int x=0;x<16;++x) {
        float air=0;
        for(int i=1;i<=5;++i) {
            const auto p=low+RoomPoint{e.x*(x+.5)/16., e.y*i/6., e.z*(y+.5)/16.};
            if(valid(p))air+=.2f;
        }
        plan[(size_t)(y*16+x)]=air;
    }
}

int RoomGeometry::build(int start,int end) {
    Cell cell;
    cell.low=faces[(size_t)start].low;cell.high=faces[(size_t)start].high;
    for(int i=start+1;i<end;++i) {
        cell.low=minPoint(cell.low,faces[(size_t)i].low);
        cell.high=maxPoint(cell.high,faces[(size_t)i].high);
    }
    const int node=(int)cells.size();
    cells.push_back(cell);
    if(end-start<=8) {
        cell.start=start;cell.end=end;
    } else {
        const auto e=cell.high-cell.low;
        const int axis=e.x>=e.y && e.x>=e.z?0:e.y>=e.z?1:2;
        const int split=(start+end)/2;
        std::nth_element(faces.begin()+start,faces.begin()+split,faces.begin()+end,[axis](const Face& a,const Face& b) {
            return a.center.axis(axis)<b.center.axis(axis);
        });
        cell.left=build(start,split);cell.right=build(split,end);
    }
    cells[(size_t)node]=cell;
    return node;
}

bool RoomGeometry::Cell::intersects(RoomPoint o,RoomPoint inverse,double limit) const {
    double enter=0.,leave=limit;
    for(int axis=0;axis<3;++axis) {
        const auto a=(low.axis(axis)-o.axis(axis))*inverse.axis(axis);
        const auto b=(high.axis(axis)-o.axis(axis))*inverse.axis(axis);
        enter=jmax(enter,jmin(a,b));leave=jmin(leave,jmax(a,b));
        if(enter>leave)return false;
    }
    return true;
}

RoomHit RoomGeometry::ray(RoomPoint p,RoomPoint d,double limit) const {
    RoomHit hit{limit,{},1};
    auto inverse=[](double v) {return std::abs(v)>1.e-12?1./v:std::copysign(1.e12,v);};
    if(!cells.empty())visit(0,p,d,{inverse(d.x),inverse(d.y),inverse(d.z)},hit);
    return hit;
}

void RoomGeometry::visit(int node,RoomPoint p,RoomPoint d,RoomPoint inverse,RoomHit& hit) const {
    const auto& cell=cells[(size_t)node];
    if(!cell.intersects(p,inverse,hit.distance))return;
    if(cell.left>=0) {
        visit(cell.left,p,d,inverse,hit);visit(cell.right,p,d,inverse,hit);return;
    }
    for(int i=cell.start;i<cell.end;++i) {
        const auto& face=faces[(size_t)i];
        const auto h=d.cross(face.f);
        const auto det=face.e.dot(h);
        if(std::abs(det)<1.e-10)continue;
        const auto offset=p-face.a;
        const auto u=offset.dot(h)/det;
        if(u<0. || u>1.)continue;
        const auto q=offset.cross(face.e);
        const auto v=d.dot(q)/det;
        if(v<0. || u+v>1.)continue;
        const auto t=face.f.dot(q)/det;
        if(t>.002 && t<hit.distance)hit={t,face.normal,face.surface};
    }
}
}
