#pragma once
#include <juce_dsp/juce_dsp.h>

namespace vstools {
class Saturator {
public:
    struct Settings {double driveDb=0,focus=0,mix=1,outputDb=0;};
    Saturator(double rate,int maximumBlock,const Settings&,const Saturator* previous=nullptr);
    ~Saturator();
    void inherit(const Saturator&);
    void reset();
    void setParameter(std::string_view key,double value);
    void stageSample(int i,float& left,float& right);
    void finish(juce::AudioBuffer<float>&,int count);
    int latency() const;
    const Settings& settings() const {return config;}
    juce::var plot(const Settings&);
private:
    struct History;
    void retarget(bool initialise);
    Settings config,plotted;
    std::shared_ptr<History> history;
    juce::var cached;
};
}
