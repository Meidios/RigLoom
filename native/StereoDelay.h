#pragma once
#include <juce_dsp/juce_dsp.h>
#include "TimeEffectMix.h"

namespace vstools {
class StereoDelay {
public:
    enum Mode { clean, digital, tape };
    struct Settings {
        Mode mode=clean;
        bool sync=true;
        int heads=1, bits=12;
        double beats=.5, timeMs=250, feedback=.25, mix=.2, age=.25, bandwidth=11000;
        TimeEffectMixCurve mixCurve=TimeEffectMixCurve::linear;
    };
    StereoDelay(double sampleRate,const Settings&,const StereoDelay* previous=nullptr);
    ~StereoDelay();
    void inherit(StereoDelay&);
    void setParameter(std::string_view key,double value);
    void setTempo(double bpm,double bar=4.);
    void reset();
    float frame(float& left,float& right);
    double seconds(double bpm) const;
    double tail(double bpm,double maximumFeedback,double maximumTimeMs,double maximumMix) const;
    const Settings& settings() const { return config; }
private:
    struct History;
    void retarget(bool initialise);
    double lowpassCoefficient(double hz) const;
    Settings config;
    double rate,tempo=120,beatsPerBar=4,period=0,pcmScale=2048;
    std::shared_ptr<History> history;
};
}
