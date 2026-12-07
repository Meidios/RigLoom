#include "StereoDelay.h"
#include "BeatDivision.h"

namespace vstools {
using namespace juce;
namespace {
int lastHead(int mask){return (mask&4)?3:(mask&2)?2:1;}
using Ramp=SmoothedValue<double>;
}
struct StereoDelay::History {
    dsp::DelayLine<float,dsp::DelayLineInterpolationTypes::Linear> line;
    std::array<Ramp,3> taps,returns;
    Ramp mix,feedback,tapeMix,pcmMix,age,tapePole,pcmPole;
    std::array<double,2> tapeLow{},pcmLow{};
    double readTime=0,nextTime=0,phase=0;
    int fade=0,fadeLength;
    const double capacity;
    History(double rate,double seconds)
        :line((int)std::ceil(seconds*3.01*rate)+2),capacity(seconds),fadeLength(jmax(1,roundToInt(.012*rate))){
        line.prepare({rate,1,2});
        for(auto& r:taps)r.reset(rate,.008);
        for(auto& r:returns)r.reset(rate,.008);
        for(auto* r:{&mix,&feedback,&tapeMix,&pcmMix,&age,&tapePole,&pcmPole})r->reset(rate,.008);
    }
};
StereoDelay::StereoDelay(double fs,const Settings& s,const StereoDelay* previous)
    :config(s),rate(fs),history(previous?previous->history:nullptr){
    // Reserve all three tape heads off the audio thread, including slow host tempos.
    const auto duration=s.sync?jmax(3.,beatLength(s.beats,8.)*60./20.):3.;
    if(!history || history->capacity<duration)history=std::make_shared<History>(fs,duration);
    // An edit can build on the UI thread while the old graph is still playing.
    // Defer changes to its existing buffer and ramps until install takes the audio lock.
    if(!previous || history!=previous->history)retarget(true);
}
StereoDelay::~StereoDelay()=default;
double StereoDelay::seconds(double bpm) const {
    return config.sync?jlimit(.001,history->capacity,60*beatLength(config.beats,beatsPerBar)/bpm):config.timeMs*.001;
}
void StereoDelay::setTempo(double bpm,double bar){beatsPerBar=bar;tempo=bpm;period=seconds(bpm)*rate;}
double StereoDelay::lowpassCoefficient(double hz) const {
    return 1-std::exp(-MathConstants<double>::twoPi*jmin(hz,rate*.47)/rate);
}
void StereoDelay::retarget(bool initialise){
    auto& h=*history;
    auto set=[initialise](Ramp& r,double v){if(initialise)r.setCurrentAndTargetValue(v);else r.setTargetValue(v);};
    const auto mask=config.mode==tape?config.heads:1;
    const int count=((mask&1)!=0)+((mask&2)!=0)+((mask&4)!=0);
    for(int i=0;i<3;++i){
        set(h.taps[i],(mask&(1<<i))?1./count:0.);
        set(h.returns[i],i+1==lastHead(mask)?1.:0.);
    }
    set(h.mix,config.mix);set(h.feedback,config.feedback);set(h.age,config.age);
    set(h.pcmMix,config.mode==digital?1.:0.);set(h.tapeMix,config.mode==tape?1.:0.);
    set(h.pcmPole,lowpassCoefficient(config.bandwidth));
    set(h.tapePole,lowpassCoefficient(14500*std::pow(.14,config.age)));
    pcmScale=std::ldexp(1.,config.bits-1);
    setTempo(tempo,beatsPerBar);
}
void StereoDelay::inherit(StereoDelay& old){
    tempo=old.tempo;beatsPerBar=old.beatsPerBar;retarget(history!=old.history);
}
void StereoDelay::reset(){
    auto& h=*history;
    h.line.reset();h.tapeLow={};h.pcmLow={};h.readTime=h.nextTime=h.phase=0;h.fade=0;
    retarget(true);
}
void StereoDelay::setParameter(std::string_view key,double v){
    auto& h=*history;
    if(key=="mode"){config.mode=(Mode)(int)v;retarget(false);}
    else if(key=="timeMs"){config.timeMs=v;setTempo(tempo,beatsPerBar);}
    else if(key=="feedback"){config.feedback=v;h.feedback.setTargetValue(v);}
    else if(key=="wetMix"){config.mix=v;h.mix.setTargetValue(v);}
    else if(key=="age"){
        config.age=v;h.age.setTargetValue(v);
        h.tapePole.setTargetValue(lowpassCoefficient(14500*std::pow(.14,v)));
    }else if(key=="bandwidthHz"){config.bandwidth=v;h.pcmPole.setTargetValue(lowpassCoefficient(v));}
}
float StereoDelay::frame(float& left,float& right){
    auto& h=*history;
    if(h.readTime==0)h.readTime=h.nextTime=period;
    // Two stationary read positions avoid pitch bends in Clean and Digital.
    // Tape moves the playback position continuously, including during a time sweep.
    if(h.fade==0 && config.mode==tape){
        h.readTime+=(period-h.readTime)*jmin(1.,5./h.fadeLength);h.nextTime=h.readTime;
    }else if(h.fade==0 && std::abs(period-h.readTime)>.0001){
        h.nextTime=period;h.fade=h.fadeLength;
    }
    const double blend=1.-double(h.fade)/h.fadeLength;
    const double mix=h.mix.getNextValue(),feedback=h.feedback.getNextValue();
    const auto mixGains=timeEffectMixGains(mix,config.mixCurve);
    const double tapeWeight=h.tapeMix.getNextValue(),pcmWeight=h.pcmMix.getNextValue();
    const double age=h.age.getNextValue(),tapePole=h.tapePole.getNextValue(),pcmPole=h.pcmPole.getNextValue();
    double speed=1.;
    if(tapeWeight>0 && age>0){
        speed+=tapeWeight*age*(.0015*std::sin(h.phase)+.0003*std::sin(13*h.phase));
        h.phase+=MathConstants<double>::twoPi*.73/rate;
        if(h.phase>=MathConstants<double>::twoPi)h.phase-=MathConstants<double>::twoPi;
    }
    std::array<double,3> taps,returns;
    int last=0;
    for(int i=0;i<3;++i){
        taps[i]=h.taps[i].getNextValue();returns[i]=h.returns[i].getNextValue();
        if(taps[i]>0 || returns[i]>0)last=i;
    }
    for(int ch=0;ch<2;++ch){
        auto& input=ch==0?left:right;
        double wet=0,loop=0;
        for(int i=0;i<=last;++i){
            if(taps[i]==0 && returns[i]==0)continue;
            const double ratio=(i+1)*speed;
            double echo=h.line.popSample(ch,(float)(h.readTime*ratio),i==last && h.fade==0);
            if(h.fade){
                const double next=h.line.popSample(ch,(float)(h.nextTime*ratio),i==last);
                echo+=blend*(next-echo);
            }
            wet+=taps[i]*echo;loop+=returns[i]*echo;
        }
        const double write=input+feedback*loop;
        double recorded=write;
        if(tapeWeight>0){
            const double drive=(.45+1.8*age)*write;
            h.tapeLow[ch]+=tapePole*(write/std::sqrt(1.+drive*drive)-h.tapeLow[ch]);
            recorded+=tapeWeight*(h.tapeLow[ch]-write);
        }else h.tapeLow[ch]=0;
        if(pcmWeight>0){
            h.pcmLow[ch]+=pcmPole*(write-h.pcmLow[ch]);
            // Truncation towards zero lets quiet feedback decay below the last PCM step.
            const double pcm=std::trunc(jlimit(-1.,1.-1./pcmScale,h.pcmLow[ch])*pcmScale)/pcmScale;
            recorded+=pcmWeight*(pcm-write);
        }else h.pcmLow[ch]=0;
        h.line.pushSample(ch,(float)recorded);
        input=(float)(mixGains.dry*input+mixGains.wet*wet);
    }
    if(h.fade && --h.fade==0)h.readTime=h.nextTime;
    return (float)mixGains.dry;
}
double StereoDelay::tail(double bpm,double maximumFeedback,double maximumTimeMs,double maximumMix) const {
    const auto& h=*history;
    if(maximumMix==0 && h.mix.getCurrentValue()==0)return 0;
    const double base=jmax(config.sync?(bpm>0?seconds(bpm):history->capacity):maximumTimeMs*.001,jmax(h.readTime,h.nextTime)/rate);
    int head=config.mode==tape?lastHead(config.heads):1;
    for(int i=0;i<3;++i)if(h.taps[i].getCurrentValue()>0 || h.returns[i].getCurrentValue()>0)head=jmax(head,i+1);
    const double f=jmax(maximumFeedback,h.feedback.getCurrentValue());
    const double rounds=f>0?1.+std::ceil(std::log(1.e-6)/std::log(f)):1.;
    const bool coloured=config.mode!=clean || h.tapeMix.getCurrentValue()>0 || h.pcmMix.getCurrentValue()>0;
    return rounds*(head*base*(coloured?1.002:1.)+(coloured?.004:0.)+1./rate);
}
}
