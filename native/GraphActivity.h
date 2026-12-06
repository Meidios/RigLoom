#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <optional>

namespace vstools {
// A column covers 8 ms of DSP time. Preserve both extrema so even a one-sample
// trigger between editor polls is visible. The audio thread only writes fixed storage.
struct ScopeWindow {
    static constexpr int capacity=128;
    struct Column {float low=0,high=0;};
    std::array<Column,capacity> columns{};
    int head=0,available=0,partial=0;
    Column building;
    bool signal=false,gate=false;
    std::optional<juce::int64> textCycleStart;
    double position=-1,positionValue=0,value=0;
    void collect(const float* samples,int count,int width,const float* other=nullptr){
        while(count>0){
            const int n=juce::jmin(count,width-partial);
            auto range=juce::FloatVectorOperations::findMinAndMax(samples,n);
            float low=range.getStart(),high=range.getEnd();
            if(other){
                const auto stereo=juce::FloatVectorOperations::findMinAndMax(other,n);
                low=juce::jmin(low,stereo.getStart());high=juce::jmax(high,stereo.getEnd());other+=n;
            }
            signal|=low<-0.000001f || high>0.000001f;
            building=partial?Column{juce::jmin(building.low,low),juce::jmax(building.high,high)}:Column{low,high};
            samples+=n;count-=n;partial+=n;
            if(partial==width){
                columns[head]=building;head=(head+1)%capacity;
                available=juce::jmin(capacity,available+1);partial=0;
            }
        }
    }
    void consumed(){available=0;signal=false;gate=false;position=-1;textCycleStart.reset();}
};
struct PortActivity {
    static constexpr float floor=0.00001f;
    // Maximum linear magnitude at each output since the last editor poll.
    std::array<float,16> peaks{};
    bool midi=false;
    uint16_t midiChannels=0;
};
}
