#include "PatchModules.h"
#include <juce_dsp/juce_dsp.h>
#include <numeric>

namespace vstools {
namespace {
using namespace juce;

class Band final : public PatchModule {
public:
    Band(double rate,const var& node)
        : PatchModule(PatchModuleKind::band,rate,node), state(std::make_unique<State>(rate)) {
        for(int i=0;i<4;++i) {
            const auto n=std::to_string(i+1);
            harmonic[i]=&parameter("bandHarmonic"+n);
            offset[i]=&parameter("bandOffset"+n);
            level[i]=&parameter("bandLevel"+n);
            enabled[i]=&parameter("bandEnable"+n);
        }
        retune();
    }

    ModuleFrame frame(const ModuleInput& input) override {
        auto& r=*state;
        r.connected=input.connected;
        r.gates=input.gates;
        const float mono=(input.left+input.right)*.5f;
        // Use the stronger channel when the stereo input has a large phase difference.
        r.pitchInput+=std::abs(mono)>.14f*jmax(std::abs(input.left),std::abs(input.right))
            ? mono : (std::abs(input.left)>=std::abs(input.right)?input.left:input.right);
        if(++r.averageCount>=r.decimation) {
            r.ring[r.write]=r.pitchInput/r.decimation;
            r.pitchInput=0.f;r.averageCount=0;r.write=(r.write+1)&(fftSize-1);
            if(++r.hop==fftSize/4){r.hop=0;analyze();}
        }
        if((r.sample++&7)==0)retune();
        ModuleFrame sample;
        for(int i=0;i<4;++i) {
            auto& voice=r.filters[i];
            if(input.patched(i))voice.gain.setTargetValue(input.high(i) && voice.inRange?(float)*level[i]:0.f);
            const auto gain=voice.gain.getNextValue();
            for(int ch=0;ch<2;++ch) {
                const auto source=ch==0?input.left:input.right;
                const auto bp=voice.first.processSample(ch,source)*voice.inverseQ;
                const auto narrow=voice.second.processSample(ch,bp)*voice.inverseQ;
                const auto x=(slope!=0?narrow:bp)*gain;
                if(ch==0) {sample.audio[i+1].left=x;sample.audio[0].left+=x;}
                else {sample.audio[i+1].right=x;sample.audio[0].right+=x;}
            }
        }
        return sample;
    }

    ModuleReading reading() const override {
        ModuleReading result;
        const auto& r=*state;
        result.level=(float)r.fundamental;
        result.mode=follow!=0 && r.confident;
        for(int i=0;i<48;++i) {
            const auto bin=jlimit(1,fftSize/2-2,(int)std::round(r.fundamental*i*fftSize/r.analysisRate*.75));
            result.data[result.count++]=r.spectrum[bin];
        }
        for(int i=0;i<4;++i) {
            result.data[result.count++]=(float)jmax(.25,*harmonic[i]+*offset[i]+shift);
            result.data[result.count++]=enabledAt(i)?(float)*level[i]:0.f;
        }
        return result;
    }

    void inherit(PatchModule& old) override { state.swap(static_cast<Band&>(old).state);retune(); }

    void reset() override {
        auto& r=*state;
        r.write=r.hop=r.sample=r.averageCount=0;
        r.pitchInput=0;r.confident=false;r.estimate=0;
        r.ring.fill(0);r.spectrum.fill(0);
        for(auto& filter:r.filters){filter.first.reset();filter.second.reset();}
        retune();
    }

private:
    static constexpr int fftSize=4096;
    struct Filter {
        dsp::StateVariableTPTFilter<float> first, second;
        SmoothedValue<float> gain;
        float inverseQ=1.f;
        double center=-1., bandwidth=-1.;
        bool inRange=false;
    };
    struct State {
        explicit State(double rate)
            : decimation(jmax(1,(int)std::lround(rate/24000))),analysisRate(rate/decimation) {
            for(auto& f:filters) {
                for(auto* stage:{&f.first,&f.second}) {
                    stage->prepare({rate,1,2});
                    stage->setType(dsp::StateVariableTPTFilterType::bandpass);
                }
                f.gain.reset(rate,.006);
            }
        }
        int decimation,write=0,hop=0,averageCount=0;
        uint16_t connected=0,gates=0;
        uint32_t sample=0;
        double analysisRate,estimate=0.,fundamental=130.8128;
        float pitchInput=0;
        bool confident=false;
        dsp::FFT fft{12};
        std::array<float,fftSize> ring{};
        std::array<float,2*fftSize> work{};
        std::array<float,fftSize/2+1> spectrum{};
        std::array<Filter,4> filters;
    };

    bool enabledAt(int band) const {
        const auto bit=1u<<band;
        return (state->connected&bit)?(state->gates&bit)!=0:*enabled[band]!=0;
    }

    void retune() {
        auto& r=*state;
        r.fundamental=(follow!=0 && r.confident)?r.estimate:tune;
        const auto bandwidth=width*r.fundamental*(slope!=0?1.55:1.);
        for(int i=0;i<4;++i) {
            const auto desired=std::max(.25,*harmonic[i]+*offset[i]+shift)*r.fundamental;
            const auto center=jlimit(8.,.46*sampleRate,desired);
            auto& f=r.filters[i];
            if(f.center!=center || f.bandwidth!=bandwidth) {
                const auto q=(float)jlimit(.3,900.,center/bandwidth);
                f.inverseQ=1.f/q;f.center=center;f.bandwidth=bandwidth;
                for(auto* stage:{&f.first,&f.second}){
                    stage->setCutoffFrequency((float)center);
                    stage->setResonance(q);
                }
            }
            f.inRange=desired<=center;
            f.gain.setTargetValue(enabledAt(i) && f.inRange?(float)*level[i]:0.f);
        }
    }

    void analyze() {
        auto& r=*state;
        const auto mean=std::accumulate(r.ring.begin(),r.ring.end(),0.)/fftSize;
        for(int i=0;i<fftSize;++i) r.work[i]=(float)(r.ring[(r.write+i)&(fftSize-1)]-mean);
        r.fft.performRealOnlyForwardTransform(r.work.data(),true);
        for(int i=0;i<=fftSize/2;++i) {
            const auto power=r.work[2*i]*r.work[2*i]+r.work[2*i+1]*r.work[2*i+1];
            const auto amplitude=std::sqrt(power)*(2.f/fftSize);
            r.spectrum[i]=jmap(Decibels::gainToDecibels(amplitude,-72.f),-72.f,0.f,0.f,1.f);
            r.work[2*i]=power;r.work[2*i+1]=0.f;
        }
        if(follow==0)return;
        r.fft.performRealOnlyInverseTransform(r.work.data());
        if(r.work[0]<1.e-5f){r.confident=false;return;}
        const int minLag=jmax(2,int(r.analysisRate/1800)),maxLag=jmin(fftSize/2,int(r.analysisRate/24));
        int strongest=0;
        for(int i=minLag;i<maxLag;++i)
            if(r.work[i]>r.work[i-1] && r.work[i]>=r.work[i+1] && (!strongest || r.work[i]>r.work[strongest]))strongest=i;
        if(!strongest || r.work[strongest]<.58f*r.work[0]){r.confident=false;return;}
        int peak=strongest;
        for(int i=minLag;i<strongest;++i)
            if(r.work[i]>r.work[i-1] && r.work[i]>=r.work[i+1] && r.work[i]>.85f*r.work[strongest]){peak=i;break;}
        const auto a=r.work[peak-1],b=r.work[peak],c=r.work[peak+1];
        const double period=peak+.5*(a-c)/jmin(-1.e-8f,a-2*b+c);
        const auto hz=r.analysisRate/period;
        r.estimate=(!r.confident || std::abs(hz-r.estimate)>.035*r.estimate)?hz:jmap(.24,r.estimate,hz);
        r.confident=true;
    }

    const double& tune=parameter("bandHz");
    const double& width=parameter("bandWidth");
    const double& shift=parameter("bandShift");
    const double& follow=parameter("bandAuto");
    const double& slope=parameter("bandSlope");
    std::array<const double*,4> harmonic{},offset{},level{},enabled{};
    std::unique_ptr<State> state;
};
}

std::unique_ptr<PatchModule> makeHarmonicBand(double rate,const var& node) {
    return std::make_unique<Band>(rate,node);
}
}
