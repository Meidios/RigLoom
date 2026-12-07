#include "PatchModules.h"
#include <juce_dsp/juce_dsp.h>

namespace vstools {
namespace {
using Stereo = ModuleFrame::Stereo;
using Complex = std::complex<float>;
constexpr int plotBins=96;
constexpr float quietDb=-120.f;

float toDb(float amplitude) {
    return juce::Decibels::gainToDecibels(amplitude,quietDb);
}

float softExcess(float distance,float knee) {
    if(knee<=0.f)return std::max(0.f,distance);
    if(distance<=-.5f*knee)return 0.f;
    if(distance>=.5f*knee)return distance;
    const auto x=distance+.5f*knee;
    return x*x/(2.f*knee);
}

struct SpectralState {
    struct Channel {
        std::vector<float> input, sidechain, sum, envelope, sideEnvelope;
        explicit Channel(size_t size)
            : input(size), sidechain(size), sum(size), envelope(size/2+1), sideEnvelope(size/2+1) {}
    };
    juce::dsp::FFT fft;
    std::array<Channel,2> channels;
    std::vector<Complex> time, frequency, sideFrequency;
    std::vector<float> window, weights, octaves, highFade;
    std::array<int,plotBins> plotIndices{};
    ModuleReading plot;
    int cursor=0, untilHop=0;
    float mix=1, gain=1;

    SpectralState(int order,double rate)
        : fft(order),channels{Channel((size_t)fft.getSize()),Channel((size_t)fft.getSize())},
          time((size_t)fft.getSize()),frequency(time.size()),sideFrequency(time.size()),
          window(time.size()),weights(time.size()),octaves(time.size()/2+1),highFade(octaves.size()) {
        const auto length=(float)window.size();
        for(size_t i=0;i<window.size();++i)
            window[i]=.5f-.5f*std::cos(juce::MathConstants<float>::twoPi*(float)i/length);
        for(size_t i=0;i<octaves.size();++i){
            const auto hz=(float)(i*rate/length);
            octaves[i]=std::log2(std::max(20.f,hz)/1000.f);
            highFade[i]=juce::jlimit(0.f,1.f,std::log2(std::max(hz,1000.f)/1000.f)/4.f);
        }
        for(int i=0;i<plotBins;++i){
            const auto hz=20.*std::pow(std::min(20000.,rate*.5)/20.,(double)i/(plotBins-1));
            plotIndices[i]=juce::jlimit(0,(int)octaves.size()-1,juce::roundToInt(hz*length/rate));
        }
    }
};

class SpectralCompressor final : public PatchModule {
public:
    SpectralCompressor(double rate,const juce::var& node)
        : PatchModule(PatchModuleKind::spectralCompressor,rate,node),
          order(6+(int)parameter("specWindow")), size(1<<order), mask(size-1),
          state(std::make_unique<SpectralState>(order,rate)),
          mix(parameter("specMix")), gain(parameter("specGain")) {
        reset();
    }

    int latency() const override { return size; }
    double tail() const override { return size/sampleRate; }
    ModuleReading reading() const override { return state->plot; }
    void inherit(PatchModule& previous) override {
        auto& old=static_cast<SpectralCompressor&>(previous);
        if(size==old.size)state.swap(old.state);
    }
    void reset() override {
        auto& s=*state;
        for(auto& c:s.channels){
            for(auto* values:{&c.input,&c.sidechain,&c.sum,&c.envelope,&c.sideEnvelope})
                std::fill(values->begin(),values->end(),0.f);
        }
        std::fill(s.weights.begin(),s.weights.end(),0.f);
        s.cursor=0;s.untilHop=0;s.plot={};
        s.mix=(float)mix;s.gain=juce::Decibels::decibelsToGain((float)gain);
    }

    ModuleFrame frame(const ModuleInput& input) override {
        auto& s=*state;
        const auto i=(size_t)s.cursor;
        const float weight=std::exchange(s.weights[i],0.f);
        s.mix+=.004f*((float)mix-s.mix);
        const float dryL=std::exchange(s.channels[0].input[i],input.left);
        const float dryR=std::exchange(s.channels[1].input[i],input.right);
        const float wetL=std::exchange(s.channels[0].sum[i],0.f);
        const float wetR=std::exchange(s.channels[1].sum[i],0.f);
        s.channels[0].sidechain[i]=input.sideLeft;s.channels[1].sidechain[i]=input.sideRight;
        s.cursor=(s.cursor+1)&mask;
        if(--s.untilHop<=0){
            const int hop=size>>(2+(int)parameter("specOverlap"));
            s.untilHop=hop;
            process(hop,input.hasSidechain);
        }
        ModuleFrame result;
        result.audio[0]={dryL,dryR};
        if(!input.bypassed && weight>1.e-6f){
            const float scale=s.gain/weight;
            result.audio[0]={juce::jmap(s.mix,dryL,wetL*scale),juce::jmap(s.mix,dryR,wetR*scale)};
        }
        return result;
    }

private:
    void process(int hop,bool hasSidechain) {
        auto& s=*state;
        const auto get=[this](std::string_view key){return (float)parameter(key);};
        const int mode=(int)parameter("specMode");
        const bool useSide=hasSidechain && mode!=0;
        const bool match=useSide && mode==1;
        const auto pole=[this,hop](float ms){return (float)std::exp(-1000.*hop/(sampleRate*ms));};
        const float attack=pole(get("specAttack")),release=pole(get("specRelease"));
        const float threshold=get("specThreshold"),center=std::log2(get("specCenter")/1000.f);
        const float slope=get("specSlope"),curve=get("specCurve"),upLimit=get("specUpLimit");
        const float downRatio=1.f-1.f/get("specDown"),upRatio=1.f-1.f/get("specUp");
        const float downKnee=get("specDownKnee"),upKnee=get("specUpKnee"),rollOff=get("specRollOff");
        const float amplitudeScale=4.f/(float)size;
        s.gain=juce::Decibels::decibelsToGain((float)gain);
        s.plot.count=plotBins*3;s.plot.mode=mode;s.plot.position=hasSidechain?1.f:0.f;
        s.plot.level=0;
        for(int i=0;i<size;++i)s.weights[(s.cursor+i)&mask]+=s.window[i]*s.window[i];
        for(size_t ch=0;ch<s.channels.size();++ch){
            auto& c=s.channels[ch];
            if(useSide){
                for(int i=0;i<size;++i)s.time[i]=c.sidechain[(s.cursor+i)&mask]*s.window[i];
                s.fft.perform(s.time.data(),s.sideFrequency.data(),false);
            }
            for(int i=0;i<size;++i)s.time[i]=c.input[(s.cursor+i)&mask]*s.window[i];
            s.fft.perform(s.time.data(),s.frequency.data(),false);
            int plotIndex=0;
            for(int bin=0;bin<=size/2;++bin){
                const float mag=std::abs(s.frequency[bin])*amplitudeScale;
                const auto follow=[attack,release](float old,float next){return juce::jmap(next>old?attack:release,next,old);};
                const auto envelope=c.envelope[bin]=follow(c.envelope[bin],mag);
                const float side=useSide?(c.sideEnvelope[bin]=follow(c.sideEnvelope[bin],std::abs(s.sideFrequency[bin])*amplitudeScale)):0.f;
                const auto octave=s.octaves[bin]-center;
                const auto target=match?juce::jlimit(-100.f,12.f,toDb(side)+threshold+36.f)
                    :juce::jlimit(-110.f,24.f,threshold+slope*octave+curve*octave*octave);
                const auto detected=toDb(useSide && !match?side:envelope);
                const auto distance=detected-target;
                const auto down=downRatio*(1.f-rollOff*s.highFade[bin])*softExcess(distance,downKnee);
                // Fade upwards gain out in the noise floor and keep DC unboosted.
                const auto silence=juce::jlimit(0.f,1.f,(toDb(envelope)+112.f)/20.f);
                const auto up=bin>0 && useSide==match
                    ?silence*std::min(upLimit,upRatio*softExcess(-distance,upKnee)):0.f;
                const float change=up-down;
                const float scale=juce::Decibels::decibelsToGain(change);
                s.frequency[bin]*=scale;
                if(bin>0 && bin<size/2)s.frequency[size-bin]*=scale;
                s.plot.level=std::max(s.plot.level,down);
                while(plotIndex<plotBins && s.plotIndices[plotIndex]==bin){
                    const std::array<float,3> points{toDb(envelope),target,change};
                    for(int row=0;row<3;++row){
                        auto& sample=s.plot.data[(size_t)(row*plotBins+plotIndex)];
                        sample=ch==0?points[row]:.5f*(sample+points[row]);
                    }
                    ++plotIndex;
                }
            }
            s.fft.perform(s.frequency.data(),s.time.data(),true);
            for(int i=0;i<size;++i)c.sum[(s.cursor+i)&mask]+=s.time[i].real()*s.window[i];
        }
    }
    const int order, size, mask;
    std::unique_ptr<SpectralState> state;
    const double& mix;
    const double& gain;
};
}

std::unique_ptr<PatchModule> makeSpectralCompressor(double rate,const juce::var& node) {
    return std::make_unique<SpectralCompressor>(rate,node);
}
}
