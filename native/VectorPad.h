#pragma once
#include <juce_core/juce_core.h>

namespace vstools {
struct VectorAnchor { const char* name; int x, y; };
// Clockwise, shared order with the control ports in the editor.
inline constexpr VectorAnchor vectorRing[]={{"NW",-1,1},{"N",0,1},{"NE",1,1},{"E",1,0},
                                          {"SE",1,-1},{"S",0,-1},{"SW",-1,-1},{"W",-1,0}};
inline int vectorOutputs(const juce::String& mode) {
    return mode=="xy" ? 2 : mode=="4" ? 4 : mode=="8" ? 8 : 0;
}
inline double vectorWeight(int count,int channel,double x,double y) {
    x/=100.; y/=100.;
    if(count==2)return ((channel==0?x:y)+1.)*.5;
    const auto& anchor=vectorRing[channel*(count==4?2:1)];
    if(count==4)return (1.+anchor.x*x)*(1.+anchor.y*y)*.25;
    // Bilinear cells share an equal blend at the unassigned centre.
    return std::max(0.,1.-std::abs(x-anchor.x))*std::max(0.,1.-std::abs(y-anchor.y))
         +(1.-std::abs(x))*(1.-std::abs(y))*.125;
}
}
