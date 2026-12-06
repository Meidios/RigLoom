#include "Saturator.h"

namespace vstools {
using namespace juce;
namespace {
using Oversampler=dsp::Oversampling<float>;
constexpr int stages=4,factor=1<<stages;
void target(SmoothedValue<double>& ramp,double value,bool initial){
    if(initial)ramp.setCurrentAndTargetValue(value);else ramp.setTargetValue(value);
}
}
struct Saturator::History {
    const double rate;
    const int centreDelay;
    Oversampler oversampler{2,stages,Oversampler::filterHalfBandFIREquiripple,true,false};
    dsp::FIR::Coefficients<float>::Ptr kernel;
    std::array<dsp::FIR::Filter<float>,2> low;
    std::array<double,81> lowWeights{};
    dsp::DelayLine<float,dsp::DelayLineInterpolationTypes::None> dry;
    int delaySamples=0,padding=0,padPosition=0;
    float pad[2][factor]{};
    struct Control {double scale=0,k=0,mix=1,output=1;};
    std::vector<Control> controls;
    AudioBuffer<float> excitation;
    SmoothedValue<double> drive,focus,mix,output;
    History(double fs,int block):rate(fs),centreDelay(jmax(1,roundToInt(fs*.00075))),controls((size_t)block),excitation(2,block){
        kernel=dsp::FilterDesign<float>::designFIRLowpassWindowMethod((float)jmin(1100.,fs*.2),fs,(size_t)(centreDelay*2),dsp::WindowingFunction<float>::blackman);
        auto* taps=kernel->getRawCoefficients();double sum=0;
        for(size_t i=0;i<=kernel->getFilterOrder();++i)sum+=taps[i];
        for(size_t i=0;i<=kernel->getFilterOrder();++i)taps[i]=(float)(taps[i]/sum);
        const double maxHz=jmin(20000.,fs*.49);
        for(size_t i=0;i<lowWeights.size();++i){
            const double f=20.*std::pow(maxHz/20.,double(i)/(lowWeights.size()-1));
            const double omega=MathConstants<double>::twoPi*f/fs;
            double weight=taps[centreDelay];
            for(int j=1;j<=centreDelay;++j)weight+=2.*taps[centreDelay+j]*std::cos(omega*j);
            lowWeights[i]=weight;
        }
        for(auto& filter:low){filter.coefficients=kernel;filter.prepare({fs,(uint32)block,1});}
        oversampler.initProcessing((size_t)block);
        const double firDelay=oversampler.getLatencyInSamples();
        // Pad at the high rate, retaining linear phase instead of a fractional all-pass on the wet branch.
        const int rounded=(int)std::ceil(firDelay);
        padding=roundToInt((rounded-firDelay)*factor);delaySamples=centreDelay+rounded;
        dry.setMaximumDelayInSamples(delaySamples);dry.prepare({fs,(uint32)block,2});
        for(auto* ramp:{&drive,&focus,&mix,&output})ramp->reset(fs,.008);
    }
};
Saturator::Saturator(double fs,int block,const Settings& s,const Saturator* old)
    :config(s),history(old?old->history:std::make_shared<History>(fs,block)){
    if(!old)reset();
}
Saturator::~Saturator()=default;
int Saturator::latency() const{return history->delaySamples;}
void Saturator::retarget(bool initial){
    auto& h=*history;
    target(h.drive,Decibels::decibelsToGain(config.driveDb),initial);target(h.focus,config.focus,initial);
    target(h.mix,config.mix,initial);target(h.output,Decibels::decibelsToGain(config.outputDb),initial);
}
void Saturator::inherit(const Saturator& old){history=old.history;retarget(false);}
void Saturator::reset(){
    auto& h=*history;h.oversampler.reset();h.dry.reset();
    for(auto& f:h.low)f.reset();
    for(auto& channel:h.pad)std::fill(std::begin(channel),std::end(channel),0.f);
    h.padPosition=0;retarget(true);
}
void Saturator::setParameter(std::string_view key,double v){
    auto& h=*history;
    if(key=="driveDb"){config.driveDb=v;h.drive.setTargetValue(Decibels::decibelsToGain(v));}
    else if(key=="focus"){config.focus=v;h.focus.setTargetValue(v);}
    else if(key=="wetMix"){config.mix=v;h.mix.setTargetValue(v);}
    else if(key=="outputDb"){config.outputDb=v;h.output.setTargetValue(Decibels::decibelsToGain(v));}
}
void Saturator::stageSample(int i,float& left,float& right){
    auto& h=*history;auto& c=h.controls[(size_t)i];const double focus=h.focus.getNextValue();
    const double gain=h.drive.getNextValue();c.k=std::sqrt(jmax(0.,gain*gain-1.));
    c.scale=c.k==0?0:gain/c.k;
    c.mix=h.mix.getNextValue();c.output=h.output.getNextValue();
    const float in[]{left,right};float delayed[2];
    for(int ch=0;ch<2;++ch){
        h.dry.pushSample(ch,in[ch]);
        const double aligned=h.dry.popSample(ch,(float)h.centreDelay,false);
        delayed[ch]=h.dry.popSample(ch,(float)latency(),true);
        const double low=h.low[ch].processSample(in[ch]);
        const double selected=focus<0?low:aligned-low;
        h.excitation.setSample(ch,i,(float)(aligned+std::abs(focus)*(selected-aligned)));
    }
    left=delayed[0];right=delayed[1];
}
void Saturator::finish(AudioBuffer<float>& audio,int count){
    auto& h=*history;
    auto base=dsp::AudioBlock<float>(h.excitation).getSubBlock(0,(size_t)count);
    auto high=h.oversampler.processSamplesUp(base);
    auto* left=high.getChannelPointer(0);auto* right=high.getChannelPointer(1);
    for(int i=0;i<count;++i){
        const auto c=h.controls[(size_t)i];
        for(int j=i*factor;j<(i+1)*factor;++j){
            for(int ch=0;ch<2;++ch){
                float& x=(ch==0?left:right)[j];
                // Only the nonlinear difference is resampled. The full-band linear path stays exact.
                float residual=c.k==0?0.f:(float)(c.scale*std::tanh(c.k*x)-x);
                if(h.padding)std::swap(residual,h.pad[ch][h.padPosition]);
                x=residual;
            }
            if(h.padding && ++h.padPosition==h.padding)h.padPosition=0;
        }
    }
    h.oversampler.processSamplesDown(base);
    for(int ch=0;ch<2;++ch){
        auto* samples=audio.getWritePointer(ch);const auto* residual=base.getChannelPointer((size_t)ch);
        for(int i=0;i<count;++i){
            const auto c=h.controls[(size_t)i];samples[i]=(float)((samples[i]+c.mix*residual[i])*c.output);
        }
    }
}
var Saturator::plot(const Settings& s){
    if(cached.isObject() && s.driveDb==plotted.driveDb && s.focus==plotted.focus)return cached;
    plotted=s;const auto& h=*history;const double maxHz=jmin(20000.,h.rate*.49);
    const double gain=Decibels::decibelsToGain(s.driveDb);
    Array<var> values;
    for(const double lo:h.lowWeights){
        const double weight=1.+std::abs(s.focus)*((s.focus<0?lo:1.-lo)-1.);
        values.add(Decibels::gainToDecibels(jmax(.001,1.+(gain-1.)*weight)));
    }
    auto p=std::make_unique<DynamicObject>();p->setProperty("driveDb",s.driveDb);p->setProperty("focus",s.focus);
    p->setProperty("maxHz",maxHz);p->setProperty("db",values);cached=var(p.release());return cached;
}
}
