#include "PatchModules.h"
#include <cmath>
#include <cstdint>

namespace vstools {
namespace {
using namespace juce;
using Stereo=ModuleFrame::Stereo;

double timePole(double rate,double milliseconds) {
    return -std::expm1(-1000./(rate*milliseconds));
}

struct RollingPeak {
    struct Entry { float peak=0; uint64_t sample=0; };

    explicit RollingPeak(int samples) : window((uint64_t)samples), entries((size_t)samples+2) {}

    void reset() { head=0;count=0;sample=0; }

    float push(float peak) {
        while(count && sample-entries[head].sample>window){
            if(++head==entries.size())head=0;
            --count;
        }
        while(count && entries[(head+count-1)%entries.size()].peak<=peak)--count;
        entries[(head+count)%entries.size()]={peak,sample++};
        ++count;
        return entries[head].peak;
    }

    uint64_t window=0,sample=0;
    std::vector<Entry> entries;
    size_t head=0,count=0;
};

struct GainAverage {
    explicit GainAverage(int count) : history((size_t)count,1.), scale(1./count), sum(count) {}
    void reset() { std::fill(history.begin(),history.end(),1.);sum=(double)history.size();cursor=0; }

    double push(double gain) {
        sum+=gain-history[cursor];
        history[cursor]=gain;
        if(++cursor==history.size())cursor=0;
        return sum*scale;
    }

    std::vector<double> history;
    double scale=1,sum=1;
    size_t cursor=0;
};

struct LimiterState {
    struct Sample { Stereo dry, driven; };

    explicit LimiterState(int delay)
        : audio((size_t)delay), peak(delay), attackA(delay/2+1), attackB(delay-delay/2+1) {}

    void reset() {
        std::fill(audio.begin(),audio.end(),Sample{});
        peak.reset();attackA.reset();attackB.reset();
        cursor=0;envelope=1;load=0;reduction=0;outputPeak=0;
    }

    std::vector<Sample> audio;
    RollingPeak peak;
    GainAverage attackA,attackB;
    size_t cursor=0;
    double envelope=1,load=0;
    float drive=1,driveTarget=1,ceiling=1,reduction=0,outputPeak=0;
    double gainDb=0,ceilingDb=0,releaseMs=100,releasePole=0;
};

class LookaheadLimiter final : public PatchModule {
public:
    LookaheadLimiter(double rate,const var& node)
        : PatchModule(PatchModuleKind::limiter,rate,node),
          inputGain(parameter("limitGain")),ceilingDb(parameter("limitCeiling")),
          releaseMs(parameter("limitRelease")),automatic(parameter("limitAuto")),
          delay(lookaheadSamples()),state(delay) { reset(); }

    int latency() const override { return delay; }
    double tail() const override { return delay/sampleRate; }

    void reset() override {
        state.reset();
        state.gainDb=inputGain;state.ceilingDb=ceilingDb;state.releaseMs=releaseMs;
        state.drive=state.driveTarget=(float)Decibels::decibelsToGain(inputGain);
        state.ceiling=(float)Decibels::decibelsToGain(ceilingDb);
        state.releasePole=timePole(sampleRate,releaseMs);
    }

    void inherit(PatchModule& previous) override {
        auto& old=static_cast<LookaheadLimiter&>(previous);
        if(delay==old.delay)std::swap(state,old.state);
    }

    ModuleReading reading() const override {
        ModuleReading r;
        r.count=3;
        r.data[0]=state.reduction;
        r.data[2]=Decibels::gainToDecibels(state.outputPeak,-96.f);
        return r;
    }

    ModuleFrame frame(const ModuleInput& input) override {
        auto& s=state;
        if(s.gainDb!=inputGain){
            s.gainDb=inputGain;
            s.driveTarget=(float)Decibels::decibelsToGain(inputGain);
        }
        if(s.ceilingDb!=ceilingDb){
            s.ceilingDb=ceilingDb;
            s.ceiling=(float)Decibels::decibelsToGain(ceilingDb);
        }
        if(s.releaseMs!=releaseMs){
            s.releaseMs=releaseMs;
            s.releasePole=timePole(sampleRate,releaseMs);
        }
        s.drive+=(float)drivePole*(s.driveTarget-s.drive);
        const Stereo dry{input.left,input.right};
        const auto driven=[&](float value){
            const float amplified=value*s.drive;
            return std::isfinite(amplified)?amplified:0.f;
        };
        const Stereo signal{driven(input.left),driven(input.right)};
        const auto past=s.audio[s.cursor];
        s.audio[s.cursor]={dry,signal};
        if(++s.cursor==s.audio.size())s.cursor=0;

        const float windowPeak=s.peak.push(magnitude(signal));
        const double requested=safeGain(windowPeak);
        s.load+=loadPole*(1.-requested-s.load);
        const double release=automatic>.5
            ?jmap(jlimit(0.,1.,2.5*s.load),fastRelease,slowRelease):s.releasePole;
        s.envelope=std::min(requested,s.envelope+release*(1.-s.envelope));
        // Both average windows together cover exactly the lookahead span.
        // Every input to the smoothing for a given output sample saw that sample's peak.
        const double smooth=s.attackB.push(s.attackA.push(s.envelope));
        // A live ceiling edit can change the cap after a sample has entered the delay.
        const double applied=jlimit(0.,safeGain(magnitude(past.driven)),smooth);
        ModuleFrame result;
        result.audio[0]=input.bypassed?past.dry:Stereo{(float)(past.driven.left*applied),(float)(past.driven.right*applied)};
        const float gr=input.bypassed?0.f:(float)-Decibels::gainToDecibels(applied,-96.);
        s.reduction=input.bypassed?0.f:jmax(s.reduction*meterFall,gr);
        s.outputPeak=jmax(s.outputPeak*meterFall,magnitude(result.audio[0]));
        return result;
    }

private:
    int lookaheadSamples() const {
        constexpr double milliseconds[]{1.5,3.,6.};
        return jmax(1,roundToInt(sampleRate*.001*milliseconds[(int)parameter("limitLookahead")]));
    }
    static float magnitude(Stereo signal) {
        return jmax(std::abs(signal.left),std::abs(signal.right));
    }
    double safeGain(float peak) const {
        return peak>state.ceiling?(double)state.ceiling/peak:1.;
    }
    const double &inputGain,&ceilingDb,&releaseMs,&automatic;
    const double drivePole=timePole(sampleRate,5.),loadPole=timePole(sampleRate,130.);
    const double fastRelease=timePole(sampleRate,45.),slowRelease=timePole(sampleRate,320.);
    const float meterFall=(float)(1.-timePole(sampleRate,210.));
    const int delay;
    LimiterState state;
};
}

std::unique_ptr<PatchModule> makeLimiter(double rate,const var& node) {
    return std::make_unique<LookaheadLimiter>(rate,node);
}
}
