#include "PatchModules.h"
#include "ParametricEQ.h"

namespace vstools {
namespace {
using namespace juce;

class PassiveEq final : public PatchModule {
public:
    PassiveEq(double rate,const var& node)
        : PatchModule(PatchModuleKind::eqp1a,rate,node), eq(rate,settings()) { reset(); }

    void reset() override {
        eq=ParametricEQ(sampleRate,settings());
        dc.fill(0.f);clock=0;warmth=(float)parameter("eqpTube");
    }
    void inherit(PatchModule& previous) override {
        const auto& old=static_cast<const PassiveEq&>(previous);
        eq.inherit(old.eq);dc=old.dc;warmth=old.warmth;clock=0;
    }
    ModuleFrame frame(const ModuleInput& input) override {
        if(clock==0){
            const auto next=settings();
            eq.setParameter(0,"freqHz",next[0].freqHz);
            eq.setParameter(0,"boostDb",next[0].boostDb);
            eq.setParameter(0,"attenDb",next[0].attenDb);
            eq.setParameter(1,"freqHz",next[1].freqHz);
            eq.setParameter(1,"gainDb",next[1].gainDb);
            eq.setParameter(1,"q",next[1].q);
            eq.setParameter(2,"freqHz",next[2].freqHz);
            eq.setParameter(2,"gainDb",next[2].gainDb);
        }
        clock=(clock+1)%16;
        warmth+=switchPole*((float)tube-warmth);
        float left=input.left,right=input.right;
        eq.frame(left,right);
        ModuleFrame out;
        out.audio[0]={color(0,left),color(1,right)};
        return out;
    }
    ModuleReading reading() const override {
        ModuleReading plot;
        plot.count=128;
        plot.position=(float)jmin(20000.,sampleRate*.49);
        eq.response(settings(),plot.data.data(),plot.count);
        return plot;
    }

private:
    ParametricEQ::Bands settings() const {
        constexpr double bass[]{20.,30.,60.,100.},treble[]{3000.,4000.,5000.,8000.,10000.,12000.,16000.};
        constexpr double attenuation[]{5000.,10000.,20000.};
        return {{
            {ParametricEQ::passiveLow,bass[(int)parameter("eqpLow")],0,1,parameter("eqpLowBoost"),parameter("eqpLowAtten")},
            {ParametricEQ::bell,treble[(int)parameter("eqpHigh")],parameter("eqpHighBoost"),
                2.8*std::pow(.11,parameter("eqpWidth"))},
            {ParametricEQ::highShelf,attenuation[(int)parameter("eqpHighCut")],-parameter("eqpHighAtten")},
            {}
        }};
    }
    float color(size_t channel,float x) {
        constexpr float headroom=2.2f;
        const float w=x/headroom;
        const float y=headroom*(std::tanh(w+.14f)-.13909245f)*1.0200f;
        auto& offset=dc[channel];
        offset+=dcPole*(y-offset);
        return jmap(warmth,x,y-offset);
    }
    ParametricEQ eq;
    const double& tube=parameter("eqpTube");
    const float dcPole=(float)-std::expm1(-MathConstants<double>::twoPi*7./sampleRate);
    const float switchPole=(float)-std::expm1(-1./(sampleRate*.006));
    std::array<float,2> dc{};
    float warmth=1;
    int clock=0;
};
}

std::unique_ptr<PatchModule> makePassiveEq(double rate,const var& node) {
    return std::make_unique<PassiveEq>(rate,node);
}
}
