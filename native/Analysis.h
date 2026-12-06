#pragma once
#include "Modulation.h"

namespace vstools {
class AnalysisSignal;
class Analysis {
public:
    Analysis(const Slots&,const juce::var& model,double rate);
    void inherit(Analysis& previous);
    void process(int source,const juce::AudioBuffer<float>& buffer,int start,int count,int port=0);
    void appendReadings(juce::var& result,const juce::CriticalSection& audioLock) const;
    bool listensTo(int source) const { for(int i=starts[source+1];i<starts[source+2];++i)if(sources[i].signal)return true;return false; }
    bool listensToPort(int source,int port) const { return (bool)sources[starts[source+1]+port].signal; }
    bool active() const { return !meters.empty(); }
    static bool routingChanged(const juce::var& before,const juce::var& after);
private:
    struct Source {juce::String id;int port;bool loudness=false,scope=false,spectrum=false,monoPeak=false,correlation=false;std::shared_ptr<AnalysisSignal> signal;};
    struct Meter {juce::String id;int source;juce::String kind;};
    std::vector<int> starts;
    std::vector<Source> sources;
    std::vector<Meter> meters;
    double sampleRate;
};
}
