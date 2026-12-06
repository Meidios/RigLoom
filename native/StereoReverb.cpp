#include "StereoReverb.h"

namespace vstools {
using namespace juce;
namespace {
using Line=dsp::DelayLine<float,dsp::DelayLineInterpolationTypes::Linear>;
using Ramp=SmoothedValue<float>;
constexpr std::array<double,8> pathsMs{23.3,27.1,30.7,34.9,38.3,42.7,46.1,51.7};
constexpr std::array<double,4> earlyMs{0.,5.9,12.7,20.3};
constexpr std::array<float,4> earlyGain{.34f,.18f,.13f,.09f};
constexpr std::array<float,8> injectL{1,1,-1,-1,1,-1,1,-1},injectR{1,-1,1,-1,-1,-1,1,1};
constexpr std::array<float,8> pickupMid{1,-1,1,1,-1,1,1,-1},pickupSide{1,1,-1,1,1,-1,1,-1};
constexpr int controlPeriod=32;
double roomScale(double size){return .55+1.25*size;}
double bloomTime(double bloom,double decay){return .0003+std::pow(bloom,1.4)*jmin(.32,.10*decay);}
void target(Ramp& r,double value,bool initial){if(initial)r.setCurrentAndTargetValue((float)value);else r.setTargetValue((float)value);}
void scatter(std::array<float,8>& v){
    // Normalised Hadamard matrix. Every pass redistributes, but does not add, energy.
    for(int step=1;step<8;step*=2)for(int base=0;base<8;base+=2*step)for(int i=base;i<base+step;++i){
        const float a=v[i],b=v[i+step];v[i]=a+b;v[i+step]=a-b;
    }
    for(auto& sample:v)sample*=.35355339f;
}
}
struct StereoReverb::History {
    struct Path {
        Line line;
        Ramp length,gain,shadowGain,treble;
        std::array<float,2> low{};
        double phase=0;
    };
    Line reflections;
    std::array<Line,3> diffusers;
    std::array<std::array<float,2>,3> diffusionSamples{};
    std::array<Path,8> paths;
    Ramp preDelay,mix,earlyScale;
    float lowpass=0,tankScale=0;
    int clock=0;
    bool coefficientsDirty=true;
    explicit History(double rate){
        const dsp::ProcessSpec spec{rate,1,2};
        auto prepare=[&](Line& line,double seconds){
            line.setMaximumDelayInSamples((int)std::ceil(rate*seconds)+3);line.prepare(spec);
        };
        prepare(reflections,.30);
        constexpr double diffusionMs[][2]={{2.3,2.9},{4.7,3.9},{7.1,6.1}};
        for(size_t i=0;i<diffusers.size();++i){
            prepare(diffusers[i],.008);
            for(int ch=0;ch<2;++ch)diffusionSamples[i][ch]=(float)jmax(1.,std::round(diffusionMs[i][ch]*.001*rate));
        }
        for(auto& p:paths){
            prepare(p.line,.10);p.length.reset(controlPeriod);p.gain.reset(rate,.02);
            p.shadowGain.reset(rate,.02);p.treble.reset(rate,.02);
        }
        preDelay.reset(rate,.025);mix.reset(rate,.008);earlyScale.reset(rate,.045);
        lowpass=(float)(1.-std::exp(-MathConstants<double>::twoPi*jmin(3200.,.4*rate)/rate));
    }
};
StereoReverb::StereoReverb(double fs,const Settings& s,const StereoReverb* previous)
    :config(s),rate(fs),history(previous?previous->history:std::make_shared<History>(fs)){
    if(!previous)reset();
}
StereoReverb::~StereoReverb()=default;
void StereoReverb::retarget(bool initial){
    auto& h=*history;
    target(h.preDelay,config.preDelayMs*.001*rate,initial);target(h.mix,config.mix,initial);
    target(h.earlyScale,roomScale(config.size),initial);h.coefficientsDirty=true;
    if(initial)updateTank(true);
}
void StereoReverb::inherit(StereoReverb& old){history=old.history;retarget(false);}
void StereoReverb::reset(){
    auto& h=*history;
    h.reflections.reset();for(auto& d:h.diffusers)d.reset();
    for(size_t i=0;i<h.paths.size();++i){
        auto& p=h.paths[i];p.line.reset();p.low={};p.phase=.71*i;
    }
    h.clock=0;retarget(true);
}
void StereoReverb::setParameter(std::string_view key,double v){
    if(key=="preDelayMs"){config.preDelayMs=v;history->preDelay.setTargetValue((float)(v*.001*rate));}
    else if(key=="wetMix"){config.mix=v;history->mix.setTargetValue((float)v);}
    else{
        if(key=="decaySec")config.decaySec=v;
        else if(key=="bloom")config.bloom=v;
        else if(key=="roomSize"){config.size=v;history->earlyScale.setTargetValue((float)roomScale(v));}
        else if(key=="damping")config.damping=v;
        else if(key=="modDepth")config.modDepth=v;
        else return;
        history->coefficientsDirty=true;
    }
}
void StereoReverb::updateTank(bool initial){
    auto& h=*history;
    const float scale=h.earlyScale.getCurrentValue();
    const bool recalculate=h.coefficientsDirty || scale!=h.tankScale;
    h.tankScale=scale;
    const double attack=recalculate?bloomTime(config.bloom,config.decaySec):0.;
    for(size_t i=0;i<h.paths.size();++i){
        auto& p=h.paths[i];const double sec=pathsMs[i]*.001*scale;
        if(recalculate){
            const double gain=std::exp(-std::log(1000.)*sec/config.decaySec);
            target(p.gain,gain,initial);
            // An identical, faster-decaying network is subtracted at the pickup.
            // Its extra attenuation accumulates per traversal. This shapes the
            // rise of every input independently, even while an older tail rings.
            target(p.shadowGain,gain*std::exp(-sec/attack),initial);
            target(p.treble,std::pow(gain,4.*config.damping),initial);
        }
        const double delay=std::round(sec*rate)+rate*.00032*config.modDepth*std::sin(p.phase);
        target(p.length,jmax(1.,delay),initial);
        if(!initial){
            p.phase+=MathConstants<double>::twoPi*(.23+.041*i)*controlPeriod/rate;
            if(p.phase>=MathConstants<double>::twoPi)p.phase-=MathConstants<double>::twoPi;
        }
    }
    h.coefficientsDirty=false;
}
float StereoReverb::frame(float& left,float& right){
    auto& h=*history;
    if(h.clock==0)updateTank(false);
    h.clock=(h.clock+1)%controlPeriod;
    const float pre=h.preDelay.getNextValue(),scale=h.earlyScale.getNextValue(),mix=h.mix.getNextValue();
    const auto mixGains=timeEffectMixGains(mix,config.mixCurve);
    std::array<float,2> input{left,right},early{},diffuse{};
    for(int ch=0;ch<2;++ch){
        h.reflections.pushSample(ch,input[ch]);
        for(size_t i=0;i<earlyMs.size();++i){
            const float tap=h.reflections.popSample(ch,pre+(float)(earlyMs[i]*.001*rate)*scale,i+1==earlyMs.size());
            if(i==0)diffuse[ch]=tap;
            early[i%2==0?ch:1-ch]+=earlyGain[i]*tap;
        }
        for(size_t i=0;i<h.diffusers.size();++i){
            auto& d=h.diffusers[i];
            const float delayed=d.popSample(ch,h.diffusionSamples[i][ch]),out=delayed-.64f*diffuse[ch];
            d.pushSample(ch,diffuse[ch]+.64f*out);diffuse[ch]=out;
        }
    }
    std::array<float,8> tank,shadow;
    float mid=0,side=0;
    for(size_t i=0;i<h.paths.size();++i){
        auto& p=h.paths[i];const float length=p.length.getNextValue(),treble=p.treble.getNextValue();
        auto read=[&](int ch,float gain){
            const float x=p.line.popSample(ch,length);
            p.low[ch]+=h.lowpass*(x-p.low[ch]);
            return gain*(p.low[ch]+treble*(x-p.low[ch]));
        };
        tank[i]=read(0,p.gain.getNextValue());shadow[i]=read(1,p.shadowGain.getNextValue());
        const float output=tank[i]-shadow[i];
        mid+=pickupMid[i]*output;side+=pickupSide[i]*output;
    }
    scatter(tank);scatter(shadow);
    for(size_t i=0;i<h.paths.size();++i){
        const float injection=.25f*(injectL[i]*diffuse[0]+injectR[i]*diffuse[1]);
        h.paths[i].line.pushSample(0,tank[i]+injection);h.paths[i].line.pushSample(1,shadow[i]+injection);
    }
    left=mixGains.dry*input[0]+mixGains.wet*(early[0]+.32f*(mid+.74f*side));
    right=mixGains.dry*input[1]+mixGains.wet*(early[1]+.32f*(mid-.74f*side));
    return mixGains.dry;
}
double StereoReverb::tail(double maxPre,double maxDecay,double maxMix) const {
    if(maxMix==0 && history->mix.getCurrentValue()==0)return 0;
    // Two RT60s reach -120 dB in the lossless-band limit; include propagation,
    // diffuser settling and the time for an active feedback ramp to settle.
    return jmax(maxPre*.001,history->preDelay.getCurrentValue()/rate)+2.*maxDecay+.30;
}
var StereoReverb::plot(const Settings& s){
    if(plotData.isObject() && plotted==s)return plotData;
    plotted=s;
    const double pre=s.preDelayMs*.001,scale=roomScale(s.size);
    const double late=pre+pathsMs[0]*scale*.001,attack=bloomTime(s.bloom,s.decaySec);
    const double end=late+s.decaySec;
    Array<var> taps,curve;
    for(auto t:earlyMs)taps.add(std::sqrt((pre+t*scale*.001)/end));
    for(int i=0;i<=96;++i){
        const double x=i/96.,t=end*x*x-late;
        curve.add(t<0?0.:(1-std::exp(-(t+late-pre)/attack))*std::exp(-std::log(1000.)*t/s.decaySec));
    }
    auto data=std::make_unique<DynamicObject>();data->setProperty("taps",taps);data->setProperty("curve",curve);
    data->setProperty("shape",Array<var>{s.preDelayMs,s.decaySec,s.bloom,s.size});
    data->setProperty("endSec",end);plotData=var(data.release());return plotData;
}
}
