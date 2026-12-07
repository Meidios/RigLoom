#include "PatchModules.h"
#include <juce_dsp/juce_dsp.h>
#include "../third_party/wet-compressor/fetcore.h"

namespace vstools {
namespace {
using namespace juce;
using Stereo=ModuleFrame::Stereo;
constexpr float meterFloor=-96.f;

float peak(Stereo x) { return jmax(std::abs(x.left),std::abs(x.right)); }
float db(float magnitude) { return Decibels::gainToDecibels(magnitude,meterFloor); }
float reduction(float over,float knee,float ratio) {
    const float slope=1.f-1.f/ratio;
    if(over<=-.5f*knee)return 0;
    if(over>=.5f*knee)return over*slope;
    const float middle=over+.5f*knee;
    return slope*middle*middle/(2.f*knee);
}
float timing(double rate,double ms) { return (float)-std::expm1(-1000./(rate*ms)); }
float follow(float current,float target,float attack,float release) {
    return current+(target-current)*(target>current?attack:release);
}

struct DetectorHighPass {
    Stereo low{};
    float pole=0;
    void prepare(double rate,float hz) { pole=(float)-std::expm1(-MathConstants<double>::twoPi*hz/rate); }
    void reset(){low={};}
    Stereo filter(Stereo x,float amount=1.f) {
        low.left+=pole*(x.left-low.left);low.right+=pole*(x.right-low.right);
        return {x.left-amount*low.left,x.right-amount*low.right};
    }
};

struct OpticalMemory {
    explicit OpticalMemory(double rate)
        : fill(timing(rate,105.)), drain(timing(rate,1800.)), fastRelease(timing(rate,68.)),
          slowRelease(timing(rate,2200.)), attack(timing(rate,10.)) {}
    void reset() { fast=slow=charge=0; }
    float next(float target,float attackScale=1.f,float releaseScale=1.f) {
        charge=follow(charge,jlimit(0.f,1.f,target/18.f),fill,drain);
        fast=follow(fast,target,jmin(1.f,attack*attackScale),jmin(1.f,fastRelease*releaseScale));
        slow=follow(slow,target,jmin(1.f,attack*attackScale),jmin(1.f,slowRelease*releaseScale));
        return jmap(.23f+.30f*charge,fast,slow);
    }
    const float fill,drain,fastRelease,slowRelease,attack;
    float fast=0,slow=0,charge=0;
};

class Dynamics : public PatchModule {
public:
    Dynamics(PatchModuleKind kind,double rate,const var& node)
        : PatchModule(kind,rate,node), mix(parameter("classicMix")), meter(parameter("classicMeter")),
          controlPole(timing(rate,5.)), meterFall(1.f-timing(rate,230.)) {}

    ModuleReading reading() const override {
        ModuleReading value;
        value.count=3;value.mode=(int)meter;
        value.data[0]=gainReduction;value.data[1]=db(inputMeter);value.data[2]=db(outputMeter);
        return value;
    }

protected:
    void resetMeters() { inputMeter=outputMeter=gainReduction=0; wet=(float)mix;controlClock=0; }
    void carryMeters(const Dynamics& old) {
        wet=old.wet;inputMeter=old.inputMeter;outputMeter=old.outputMeter;gainReduction=old.gainReduction;
        controlClock=0;
    }
    bool updateControls() {
        const bool update=controlClock==0;
        controlClock=(controlClock+1)%16;
        return update;
    }
    Stereo key(const ModuleInput& input,Stereo main) const {
        return input.hasSidechain?Stereo{input.sideLeft,input.sideRight}:main;
    }
    ModuleFrame finish(Stereo dry,Stereo processed,float applied) {
        wet+=controlPole*((float)mix-wet);
        ModuleFrame result;
        const Stereo output{jmap(wet,dry.left,processed.left),jmap(wet,dry.right,processed.right)};
        result.audio[0]=output;
        gainReduction=jmax(gainReduction*meterFall,applied);
        inputMeter=jmax(inputMeter*meterFall,peak(dry));outputMeter=jmax(outputMeter*meterFall,peak(output));
        return result;
    }
    const double &mix,&meter;
    const float controlPole,meterFall;
private:
    float wet=1,inputMeter=0,outputMeter=0,gainReduction=0;
    int controlClock=0;
};

class Fet76 final : public Dynamics {
public:
    Fet76(double rate,const var& node) : Dynamics(PatchModuleKind::fet76,rate,node) {
        detector.prepare(rate);
        for(auto& path:channels){
            path.input.prepare(rate,95.,25500.);
            path.output.prepare(rate,64.,23500.);
        }
        reset();
    }
    void reset() override {
        resetMeters();detector.reset();
        for(auto& path:channels){ path.input.reset();path.output.reset(); }
        gain=1.f;drive=inTarget=(float)Decibels::decibelsToGain(parameter("fetInput"));
        level=outTarget=(float)Decibels::decibelsToGain(parameter("fetOutput"));
    }
    void inherit(PatchModule& prior) override {
        const auto& old=static_cast<const Fet76&>(prior);
        carryMeters(old);channels=old.channels;detector=old.detector;gain=old.gain;
        drive=old.drive;level=old.level;
    }
    ModuleFrame frame(const ModuleInput& input) override {
        if(updateControls())configure();
        drive+=controlPole*(inTarget-drive);level+=controlPole*(outTarget-level);
        const Stereo dry{input.left,input.right};
        const float applied=gain;
        const auto attenuate=[&](Channel& p,float x){
            return p.cell.process(p.input.process(x*drive,.62f,0.f,0.f),applied,0.f,0.f);
        };
        const Stereo cell{attenuate(channels[0],dry.left),attenuate(channels[1],dry.right)};
        const auto rectify=peak(input.hasSidechain?Stereo{input.sideLeft*drive,input.sideRight*drive}:cell);
        const float over=db(rectify)-threshold;
        const float request=jlimit(0.f,64.f,(input.hasSidechain?beta/(1.f+beta):beta)*jmax(0.f,over));
        const float cv=input.hasSidechain?detector.processOpen(request,1.f+beta):detector.process(request);
        gain=Yonie::FETGainCell::gainFor(cv);
        const auto amplify=[&](Channel& p,float x){
            const float a=p.preamp.process(x,1.7f,allButtons?1.55f:1.18f,0.f,0.f);
            return p.output.process(p.pushPull.process(a,2.4f,0.f,0.f,0.f),.52f,0.f,0.f)*level;
        };
        return finish(dry,{amplify(channels[0],cell.left),amplify(channels[1],cell.right)},-db(applied));
    }

private:
    void configure() {
        static constexpr float ratios[]{4.f,8.f,12.f,20.f,15.f};
        static constexpr float thresholds[]{-20.f,-19.f,-17.f,-15.f,-25.f};
        const auto selected=(int)parameter("fetRatio");
        allButtons=selected==4;beta=ratios[selected]-1.f;threshold=thresholds[selected];
        const double attack=parameter("fetAttack")*.001*(1.f+beta)*(allButtons?2.4:1.);
        const double release=parameter("fetRelease");
        detector.setTimes({attack,release*(allButtons?.52:1.),release*2.8,allButtons?.35:.17});
        inTarget=(float)Decibels::decibelsToGain(parameter("fetInput"));
        outTarget=(float)Decibels::decibelsToGain(parameter("fetOutput"));
    }
    struct Channel {
        Yonie::Transformer input,output;
        Yonie::FETGainCell cell;
        Yonie::ClassAStage preamp;
        Yonie::PushPullStage pushPull;
    };
    std::array<Channel,2> channels;
    Yonie::Sidechain detector;
    float gain=1,drive=1,level=1,inTarget=1,outTarget=1,beta=3,threshold=-20;
    bool allButtons=false;
};

class Opto2a final : public Dynamics {
public:
    Opto2a(double rate,const var& node) : Dynamics(PatchModuleKind::opto2a,rate,node), cell(rate) {
        emphasis.prepare(rate,1350.);dc.prepare(rate,7.);
        reset();
    }
    void reset() override {
        resetMeters();cell.reset();emphasis.reset();dc.reset();feedback={};gain=1;
        output=(float)Decibels::decibelsToGain(parameter("optoGain"));
    }
    void inherit(PatchModule& prior) override {
        const auto& old=static_cast<const Opto2a&>(prior);
        carryMeters(old);cell.fast=old.cell.fast;cell.slow=old.cell.slow;cell.charge=old.cell.charge;
        emphasis.low=old.emphasis.low;dc.low=old.dc.low;feedback=old.feedback;gain=old.gain;output=old.output;
    }
    ModuleFrame frame(const ModuleInput& input) override {
        if(updateControls()){
            amount=(float)parameter("optoPeak");hf=(float)parameter("optoEmphasis");
            limit=parameter("optoMode")>.5;
            desiredOutput=(float)Decibels::decibelsToGain(parameter("optoGain"));
        }
        output+=controlPole*(desiredOutput-output);
        const Stereo dry{input.left,input.right};
        const Stereo detection=key(input,feedback);
        const auto high=emphasis.filter(detection);
        const float sensed=peak({detection.left+2.f*hf*high.left,detection.right+2.f*hf*high.right});
        const float over=db(sensed)+4.f+48.f*amount;
        const float drive=amount>0.f?jlimit(0.f,48.f,reduction(over,limit?5.f:12.f,
            input.hasSidechain?(limit?8.f:3.f):(limit?16.f:5.f))*jmin(1.f,amount*4.f)):0.f;
        const float gr=cell.next(drive,limit?1.20f:1.f);
        gain=Decibels::decibelsToGain(-gr);
        feedback={dry.left*gain,dry.right*gain};
        const auto tube=[](float x){
            constexpr float bias=.16f, scale=1.6f;
            const float t=std::tanh(x/scale+bias);
            return scale*(t-.1586485f)*1.0258f;
        };
        const auto colored=dc.filter({tube(feedback.left),tube(feedback.right)});
        return finish(dry,{colored.left*output,colored.right*output},gr);
    }
private:
    OpticalMemory cell;
    DetectorHighPass emphasis,dc;
    Stereo feedback{};
    float gain=1,output=1,desiredOutput=1,amount=0,hf=0;
    bool limit=false;
};

class GBus final : public Dynamics {
public:
    GBus(double rate,const var& node) : Dynamics(PatchModuleKind::gBus,rate,node) { reset(); }
    void reset() override {
        resetMeters();highPass.reset();fast=slow=density=0;
        makeup=(float)Decibels::decibelsToGain(parameter("busMakeup"));
    }
    void inherit(PatchModule& previous) override {
        const auto& old=static_cast<const GBus&>(previous);
        carryMeters(old);highPass.low=old.highPass.low;fast=old.fast;slow=old.slow;density=old.density;makeup=old.makeup;
    }
    ModuleFrame frame(const ModuleInput& input) override {
        if(updateControls())configure();
        makeup+=controlPole*(makeupTarget-makeup);
        const Stereo dry{input.left,input.right};
        const auto keySignal=highPass.filter(key(input,dry),useHighPass?1.f:0.f);
        const float request=reduction(db(peak(keySignal))-threshold,knee,ratio);
        fast=follow(fast,request,attack,release);
        slow=follow(slow,request,attack,autoRelease);
        density+=densityPole*(jmin(1.f,request/8.f)-density);
        const float gr=automatic?jmap(.13f+.48f*density,fast,slow):fast;
        const float gain=Decibels::decibelsToGain(-gr)*makeup;
        return finish(dry,{dry.left*gain,dry.right*gain},gr);
    }
private:
    void configure() {
        constexpr float ratios[]{2.f,4.f,10.f},knees[]{10.f,6.f,2.f};
        constexpr double attacks[]{.1,.3,1.,3.,10.,30.},releases[]{100.,300.,600.,1200.,100.};
        const int shape=(int)parameter("busRatio"),time=(int)parameter("busRelease");
        ratio=ratios[shape];knee=knees[shape];automatic=time==4;
        threshold=(float)parameter("busThreshold");
        attack=timing(sampleRate,attacks[(int)parameter("busAttack")]);
        release=timing(sampleRate,releases[time]);
        makeupTarget=(float)Decibels::decibelsToGain(parameter("busMakeup"));
        const auto hz=(float)parameter("busSideHp");
        useHighPass=hz>0.f;highPass.prepare(sampleRate,jmax(10.f,hz));
    }
    DetectorHighPass highPass;
    float fast=0,slow=0,density=0,attack=0,release=0,threshold=-18,ratio=2,knee=10,makeup=1,makeupTarget=1;
    const float autoRelease=timing(sampleRate,1050.),densityPole=timing(sampleRate,230.);
    bool automatic=true,useHighPass=false;
};

class EL8 final : public Dynamics {
public:
    EL8(double rate,const var& node) : Dynamics(PatchModuleKind::el8,rate,node),optical(rate) {
        detectorHp.prepare(rate,80.);audioHp.prepare(rate,30.);dc.prepare(rate,9.);
        emphasis.prepare({rate,1,2});
        emphasis.setType(dsp::StateVariableTPTFilterType::bandpass);
        emphasis.setCutoffFrequency((float)jmin(6000.,rate*.36));
        emphasis.setResonance(.74f);
        reset();
    }
    void reset() override {
        resetMeters();detectorHp.reset();audioHp.reset();dc.reset();emphasis.reset();optical.reset();
        drive=(float)Decibels::decibelsToGain(parameter("el8Input"));
        output=(float)Decibels::decibelsToGain(parameter("el8Output"));
        detectorHpMix=(float)parameter("el8DetectorHp");audioHpMix=(float)parameter("el8AudioHp");
        emphasisMix=(float)parameter("el8DetectorBand");gr=0;hold=0;
    }
    void inherit(PatchModule& previous) override {
        const auto& old=static_cast<const EL8&>(previous);
        carryMeters(old);detectorHp.low=old.detectorHp.low;audioHp.low=old.audioHp.low;dc.low=old.dc.low;
        emphasis=old.emphasis;optical.fast=old.optical.fast;optical.slow=old.optical.slow;optical.charge=old.optical.charge;
        drive=old.drive;output=old.output;gr=old.gr;hold=old.hold;
        detectorHpMix=old.detectorHpMix;audioHpMix=old.audioHpMix;emphasisMix=old.emphasisMix;
    }
    ModuleFrame frame(const ModuleInput& input) override {
        if(updateControls())configure();
        drive+=controlPole*(driveTarget-drive);output+=controlPole*(outputTarget-output);
        detectorHpMix+=controlPole*(hpTarget-detectorHpMix);audioHpMix+=controlPole*(audioHpTarget-audioHpMix);
        emphasisMix+=controlPole*(emphasisTarget-emphasisMix);
        const Stereo dry{input.left,input.right};
        const auto detector=detectorHp.filter(key(input,dry),detectorHpMix);
        const auto l=emphasis.processSample(0,detector.left),r=emphasis.processSample(1,detector.right);
        const float measured=db(drive*peak({detector.left+1.8f*emphasisMix*l,detector.right+1.8f*emphasisMix*r}));
        const float request=jmin(42.f,reduction(measured-threshold,knee,ratio));
        if(mode==5)gr=optical.next(request,opticalAttack,opticalRelease);
        else if(mode==7){
            if(request>gr)hold=holdSamples;
            else if(hold>0)--hold;
            gr=follow(gr,request,attack,hold>0?0.f:release);
        }else gr=follow(gr,request,attack,release);
        const float gain=drive*Decibels::decibelsToGain(-gr);
        const auto audio=audioHp.filter(dry,audioHpMix);
        const auto shape=[this](float x) {
            if(distortion==1){
                const float z=.65f*x+.28f;
                return (std::tanh(z)-.2729051f)*1.662f;
            }
            if(distortion==2)return std::tanh(1.35f*x)/1.35f;
            return x;
        };
        const auto processed=dc.filter({shape(audio.left*gain),shape(audio.right*gain)},distortion==1?1.f:0.f);
        return finish(dry,{processed.left*output,processed.right*output},gr);
    }
private:
    void configure() {
        constexpr float ratios[]{1.f,2.f,3.f,4.f,6.f,10.f,20.f,55.f};
        constexpr float knees[]{0.f,18.f,12.f,8.f,5.f,13.f,2.f,1.f};
        constexpr float thresholds[]{0.f,-23.f,-22.f,-21.f,-19.f,-23.f,-16.f,-32.f};
        mode=(int)parameter("el8Ratio");distortion=(int)parameter("el8Dist");
        ratio=ratios[mode];knee=knees[mode];threshold=thresholds[mode];
        const double attackMs=parameter("el8Attack"),releaseMs=parameter("el8Release");
        attack=timing(sampleRate,attackMs);release=timing(sampleRate,releaseMs);
        opticalAttack=(float)(10./jmax(1.,attackMs));opticalRelease=(float)(135./releaseMs);
        driveTarget=(float)Decibels::decibelsToGain(parameter("el8Input"));
        outputTarget=(float)Decibels::decibelsToGain(parameter("el8Output"));
        hpTarget=(float)parameter("el8DetectorHp");audioHpTarget=(float)parameter("el8AudioHp");
        emphasisTarget=(float)parameter("el8DetectorBand");
    }
    DetectorHighPass detectorHp,audioHp,dc;
    dsp::StateVariableTPTFilter<float> emphasis;
    OpticalMemory optical;
    int mode=3,distortion=0,hold=0;
    const int holdSamples=roundToInt(sampleRate*.016);
    float drive=1,output=1,gr=0,threshold=-21,knee=8,ratio=4,attack=0,release=0,opticalAttack=1,opticalRelease=1;
    float driveTarget=1,outputTarget=1,detectorHpMix=0,audioHpMix=0,emphasisMix=0,hpTarget=0,audioHpTarget=0,emphasisTarget=0;
};
}

std::unique_ptr<PatchModule> makeClassicDynamics(PatchModuleKind kind,double rate,const var& node) {
    switch(kind){
        case PatchModuleKind::fet76:return std::make_unique<Fet76>(rate,node);
        case PatchModuleKind::opto2a:return std::make_unique<Opto2a>(rate,node);
        case PatchModuleKind::gBus:return std::make_unique<GBus>(rate,node);
        case PatchModuleKind::el8:return std::make_unique<EL8>(rate,node);
        default:jassertfalse;return {};
    }
}
}
