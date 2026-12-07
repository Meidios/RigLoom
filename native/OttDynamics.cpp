#include "PatchModules.h"
#include <juce_dsp/juce_dsp.h>

namespace vstools {
namespace {
using namespace juce;
using Stereo=ModuleFrame::Stereo;
using Split=dsp::LinkwitzRileyFilter<float>;
constexpr int bands=3;
constexpr float floorDb=-100.f;

class Ott final : public PatchModule {
public:
    Ott(double rate,const var& node) : PatchModule(PatchModuleKind::ott,rate,node) {
        const dsp::ProcessSpec spec{rate,1,2};
        for(auto* filter:{&lowSplit,&highSplit,&lowPhase})filter->prepare(spec);
        lowSplit.setCutoffFrequency((float)jmin(120.,rate*.12));
        highSplit.setCutoffFrequency((float)jmin(2500.,rate*.42));
        lowPhase.setCutoffFrequency(highSplit.getCutoffFrequency());
        lowPhase.setType(dsp::LinkwitzRileyFilterType::allpass);
        reset();
    }

    void reset() override {
        lowSplit.reset();highSplit.reset();lowPhase.reset();
        power.fill(0);inputMeter.fill(0);outputMeter.fill(0);gainDb.fill(0);clock=0;
        inputGain=(float)Decibels::decibelsToGain(parameter("ottIn"));
        outputGain=(float)Decibels::decibelsToGain(parameter("ottOut"));
    }

    void inherit(PatchModule& prior) override {
        const auto& old=static_cast<const Ott&>(prior);
        lowSplit=old.lowSplit;highSplit=old.highSplit;lowPhase=old.lowPhase;
        power=old.power;inputMeter=old.inputMeter;outputMeter=old.outputMeter;gainDb=old.gainDb;
        inputGain=old.inputGain;outputGain=old.outputGain;clock=0;
    }

    ModuleFrame frame(const ModuleInput& input) override {
        if(clock==0)updateSettings();
        clock=(clock+1)%16;
        inputGain+=smooth*(inTarget-inputGain);outputGain+=smooth*(outTarget-outputGain);
        std::array<float,bands> left{},right{};
        split(0,input.left*inputGain,left);
        split(1,input.right*inputGain,right);
        Stereo out;
        for(int band=0;band<bands;++band){
            const float squared=.5f*(left[band]*left[band]+right[band]*right[band]);
            auto& envelope=power[band];
            envelope+=(squared>envelope?attack[band]:release[band])*(squared-envelope);
            const float db=.5f*Decibels::gainToDecibels(envelope,2.f*floorDb);
            const float above=jmax(0.f,db-threshold[band]);
            const float below=jmax(0.f,threshold[band]-6.f-db);
            // Keep the upward section quiet as the linked envelope approaches the silence floor.
            const float audible=jlimit(0.f,1.f,(db+91.f)/23.f);
            const float target=depth*(jmin(24.f,below*.65f)*up*audible-above*.83f*down);
            gainDb[band]+=smooth*(target-gainDb[band]);
            const float gain=Decibels::decibelsToGain(gainDb[band]+trim[band]);
            const float l=left[band]*gain,r=right[band]*gain;
            inputMeter[band]=jmax(inputMeter[band]*.9995f,jmax(std::abs(left[band]),std::abs(right[band])));
            outputMeter[band]=jmax(outputMeter[band]*.9995f,jmax(std::abs(l),std::abs(r)));
            out.left+=l;out.right+=r;
        }
        ModuleFrame result;
        result.audio[0]={out.left*outputGain,out.right*outputGain};
        return result;
    }

    ModuleReading reading() const override {
        ModuleReading r;
        r.count=9;
        for(int band=0;band<bands;++band){
            r.data[band]=gainDb[band];
            r.data[band+3]=Decibels::gainToDecibels(inputMeter[band],floorDb);
            r.data[band+6]=Decibels::gainToDecibels(outputMeter[band],floorDb);
        }
        return r;
    }

private:
    void split(int channel,float input,std::array<float,bands>& output) {
        float upper=0;
        lowSplit.processSample(channel,input,output[0],upper);
        highSplit.processSample(channel,upper,output[1],output[2]);
        // Align the low band to the second crossover's phase before summing.
        output[0]=lowPhase.processSample(channel,output[0]);
    }

    void updateSettings() {
        constexpr std::array<const char*,bands> thresholds{"ottLowThreshold","ottMidThreshold","ottHighThreshold"};
        constexpr std::array<const char*,bands> gains{"ottLowGain","ottMidGain","ottHighGain"};
        constexpr std::array<double,bands> attackMs{14.,7.,3.};
        constexpr std::array<double,bands> releaseMs{180.,115.,75.};
        const double time=parameter("ottTime");
        for(int band=0;band<bands;++band){
            threshold[band]=(float)parameter(thresholds[band]);
            trim[band]=(float)parameter(gains[band]);
            attack[band]=(float)-std::expm1(-1000./(sampleRate*attackMs[band]*time));
            release[band]=(float)-std::expm1(-1000./(sampleRate*releaseMs[band]*time));
        }
        depth=(float)parameter("ottDepth");up=(float)parameter("ottUp");down=(float)parameter("ottDown");
        inTarget=(float)Decibels::decibelsToGain(parameter("ottIn"));
        outTarget=(float)Decibels::decibelsToGain(parameter("ottOut"));
    }

    Split lowSplit,highSplit,lowPhase;
    std::array<float,bands> attack{},release{},power{},threshold{},trim{},gainDb{},inputMeter{},outputMeter{};
    const float smooth=(float)-std::expm1(-1./(sampleRate*.004));
    float depth=1,up=1,down=1,inputGain=1,outputGain=1,inTarget=1,outTarget=1;
    int clock=0;
};
}

std::unique_ptr<PatchModule> makeOtt(double rate,const juce::var& node) {
    return std::make_unique<Ott>(rate,node);
}
}
