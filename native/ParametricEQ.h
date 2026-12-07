#pragma once
#include <juce_dsp/juce_dsp.h>

namespace vstools {
class ParametricEQ {
public:
    enum Type { off, bell, lowShelf, highShelf, hp, lp, passiveLow };
    struct Band {
        Type type=off;
        double freqHz=1000,gainDb=0,q=1,boostDb=0,attenDb=0;
        int slope=12;
        bool operator==(const Band& b) const {
            return type==b.type && freqHz==b.freqHz && gainDb==b.gainDb && q==b.q && boostDb==b.boostDb && attenDb==b.attenDb && slope==b.slope;
        }
    };
    using Bands=std::array<Band,4>;
    ParametricEQ(double sampleRate,const Bands&);
    void inherit(const ParametricEQ&);
    void setParameter(int slot,std::string_view key,double value);
    void frame(float& left,float& right);
    const Bands& settings() const {return target;}
    void response(const Bands&,float* db,int count) const;
    juce::var plot(const Bands&); // Message thread, outside the audio lock.
private:
    using Section=std::array<double,6>;
    using Pair=std::array<Section,2>;
    struct Filter {
        Pair coefficients;
        double state[2][2][2]{};
    };
    Pair design(const Band&) const;
    double rate,slew;
    Bands target,current,plotted;
    std::array<Filter,4> filters;
    int clock=0;
    juce::var cached;
};
}
