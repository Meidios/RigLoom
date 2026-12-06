#pragma once
#include <juce_dsp/juce_dsp.h>
#include "TimeEffectMix.h"

namespace vstools {
class StereoReverb {
public:
    struct Settings {
        double preDelayMs=15, decaySec=1.8, bloom=.2, mix=.2, size=.5, damping=.35, modDepth=.15;
        TimeEffectMixCurve mixCurve=TimeEffectMixCurve::linear;
        bool operator==(const Settings& s) const {
            return preDelayMs==s.preDelayMs && decaySec==s.decaySec && bloom==s.bloom && mix==s.mix
                && size==s.size && damping==s.damping && modDepth==s.modDepth && mixCurve==s.mixCurve;
        }
    };
    StereoReverb(double rate,const Settings&,const StereoReverb* previous=nullptr);
    ~StereoReverb();
    void inherit(StereoReverb&);
    void reset();
    void setParameter(std::string_view,double);
    float frame(float& left,float& right);
    const Settings& settings() const {return config;}
    double tail(double maxPreDelay,double maxDecay,double maxMix) const;
    juce::var plot(const Settings&); // Called off the audio thread.
private:
    struct History;
    void retarget(bool initialise);
    void updateTank(bool initialise);
    Settings config,plotted;
    double rate;
    std::shared_ptr<History> history;
    juce::var plotData;
};
}
