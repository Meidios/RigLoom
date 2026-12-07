#pragma once
#include <array>
#include <cmath>
#include <string_view>

namespace vstools {
// Positive values count quarter notes. Negative values count host bars, so
// a whole note and one measure remain distinct outside 4/4. IDs are persistent.
struct BeatDivision {
    const char* label;
    const char* modifier;
    double value;
    int rate,interval;
};
inline constexpr BeatDivision beatGrid[]{
    {"1/256","",1./64,21,13},
    {"1/128","T",1./48,23,16},
    {"1/256","D",3./128,22,14},
    {"1/128","",1./32,0,15},
    {"1/64","T",1./24,1,19},
    {"1/128","D",3./64,24,17},
    {"1/64","",1./16,2,18},
    {"1/32","T",1./12,3,22},
    {"1/64","D",3./32,25,20},
    {"1/32","",1./8,4,21},
    {"1/16","T",1./6,5,24},
    {"1/32","D",3./16,6,23},
    {"1/16","",1./4,7,0},
    {"1/8","T",1./3,8,1},
    {"1/16","D",3./8,9,25},
    {"1/8","",1./2,10,2},
    {"1/4","T",2./3,11,3},
    {"1/8","D",3./4,12,26},
    {"1/4","",1.,13,4},
    {"1/2","T",4./3,14,28},
    {"1/4","D",3./2,15,27},
    {"1/2","",2.,16,5},
    {"1/1","T",8./3,17,31},
    {"1 Bar","T",-2./3,28,33},
    {"1/2","D",3.,18,29},
    {"1/1","",4.,19,30},
    {"1 Bar","",-1.,27,6},
    {"2 Bars","T",-4./3,31,35},
    {"1/1","D",6.,26,32},
    {"1 Bar","D",-3./2,29,34},
    {"2 Bars","",-2.,30,7},
    {"4 Bars","T",-8./3,34,36},
    {"2 Bars","D",-3.,32,8},
    {"4 Bars","",-4.,33,9},
};
inline double beatLength(double value,double bar=4.){return value<0?-value*bar:value;}
inline const BeatDivision* beatEntry(double value,std::string_view key={}){
    for(const auto& row:beatGrid){
        const double code=key=="arpRate"?row.rate:key=="arpInterval"?row.interval:row.value;
        if(std::abs(value-code)<1.e-7)return &row;
    }
    return nullptr;
}
inline double arpBeatValue(int id,bool interval){
    // Old out-of-grid choices are read-only. Build both lookup tables at compile time.
    static constexpr auto tables=[]{
        std::array<std::array<double,37>,2> result{};
        result[0][20]=8.;result[1][10]=-6.;result[1][11]=-8.;result[1][12]=-16.;
        for(const auto& row:beatGrid){result[0][row.rate]=row.value;result[1][row.interval]=row.value;}
        return result;
    }();
    return tables[interval][id];
}
}
