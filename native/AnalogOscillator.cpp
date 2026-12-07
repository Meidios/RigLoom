#include "AnalogOscillator.h"
#include <juce_dsp/juce_dsp.h>

namespace vstools {
using namespace juce;

// Each octave has a DC-free version with a known highest harmonic. Crossfade
// adjacent tables only while both are safe at the current playback frequency.
struct AnalogOscillator::Tables {
    static constexpr int order=11, size=1<<order, levels=10;
    static constexpr int pulseEdge=waveCount;
    using Cycle=std::array<float,size+1>;
    std::array<std::array<std::array<Cycle,levels>,2>,waveCount+1> waves;
    static const Tables& get(){static const Tables bank;return bank;}

    static double shape(int wave,double p){
        if(wave==saw)return 2.*p-1.;
        if(wave==pulse)return p<defaultPulseWidth?1.:-1.;
        const double peak=wave==triSaw?.84:.5;
        return p<peak?2.*p/peak-1.:1.-2.*(p-peak)/(1.-peak);
    }
    Tables(){
        dsp::FFT fft(order);
        std::array<double,2> pulsePeaks{};
        const auto saturate=[](double x){return std::tanh(1.55*(x+.09));};
        const double warmPulseGain=(saturate(1.)-saturate(-1.))*.5;
        for(int wave=0;wave<=pulseEdge;++wave)for(int warm=0;warm<2;++warm){
            std::array<float,2*size> spectrum{};
            for(int i=0;i<size;++i){
                const double phase=(i+.5)/size;
                if(wave==pulseEdge)spectrum[i]=(float)(shape(saw,phase)*(warm?warmPulseGain:1.));
                else {
                    const double x=shape(wave,phase);
                    spectrum[i]=(float)(warm?saturate(x):x);
                }
            }
            fft.performRealOnlyForwardTransform(spectrum.data(),true);
            double peak=0.;
            for(int level=0;level<levels;++level){
                std::array<float,2*size> data{};
                for(int h=1;h<=(1<<level);++h){
                    const double rolloff=warm?1./std::hypot(1.,h/5.):1.;
                    data[2*h]=(float)(spectrum[2*h]*rolloff);
                    data[2*h+1]=(float)(spectrum[2*h+1]*rolloff);
                }
                fft.performRealOnlyInverseTransform(data.data());
                auto& cycle=waves[wave][warm][level];
                std::copy_n(data.begin(),size,cycle.begin());
                cycle.back()=cycle.front();
                for(float x:cycle)peak=std::max(peak,std::abs((double)x));
            }
            if(wave==pulse)pulsePeaks[warm]=peak;
            const double normalization=wave==pulseEdge?pulsePeaks[warm]:peak;
            for(auto& cycle:waves[wave][warm])for(auto& x:cycle)x=(float)(x/normalization);
        }
    }
    struct Band { int high; double mix, level; };
    static Band band(double step){
        const double budget=.48/step;
        if(budget<2.)return {0,0.,jlimit(0.,1.,(.5-step)/.02)};
        int exponent=0;
        const auto fraction=std::frexp(budget,&exponent);
        return exponent>levels?Band{levels-1,1.,1.}:Band{exponent-1,2.*fraction-1.,1.};
    }
    double lookup(int table,double phase,Band band,double warmth) const {
        const double pos=phase*size;
        const int index=(int)pos,i=index&(size-1);
        auto read=[&](int warm,int level){
            const auto& cycle=waves[table][warm][level];
            return jmap(pos-index,(double)cycle[i],(double)cycle[i+1]);
        };
        auto octave=[&](int warm){
            const auto high=read(warm,band.high);
            if(!band.high || band.mix==1.)return high;
            return jmap(band.mix,read(warm,band.high-1),high);
        };
        const double open=octave(0);
        return band.level*(warmth==0.?open:jmap(warmth,open,octave(1)));
    }
    double sample(Wave wave,double phase,Band band,double warmth,double width=defaultPulseWidth) const {
        if(wave!=pulse || width==defaultPulseWidth)return lookup(wave,phase,band,warmth);
        // Two phase-shifted band-limited ramps form a DC-free pulse. The legacy edge
        // lies on a whole table sample. Match it continuously within that one bin.
        constexpr double legacyWidth=int(defaultPulseWidth*size+.5)/double(size);
        const double proximity=std::max(0.,1.-size*std::abs(width-defaultPulseWidth));
        const double duty=width+(legacyWidth-defaultPulseWidth)*proximity;
        double delayed=phase-duty;
        if(delayed<0.)delayed+=1.;
        const double trim=std::min(1.,(1.-legacyWidth)/std::max(duty,1.-duty));
        return trim*(lookup(pulseEdge,delayed,band,warmth)-lookup(pulseEdge,phase,band,warmth));
    }
};

const StringArray& AnalogOscillator::waveIds(){
    static const StringArray ids{"triSaw","saw","pulse","triangle"};return ids;
}
AnalogOscillator::AnalogOscillator(double sampleRate,const Settings& initial)
    :rate(sampleRate),settings(initial),tables(Tables::get()){
    run.envelope.setSampleRate(rate);
    run.envelope.setParameters({.004f,0.f,1.f,(float)releaseSeconds});
    for(auto* value:{&run.step,&run.secondStep,&run.secondMix,&run.sub,&run.warmth,&run.pulseWidth,&run.gain,&run.velocity})
        value->reset(rate,.005);
    for(auto& value:run.waves)value.reset(rate,.005);
    reset();
}
void AnalogOscillator::updatePitch(){
    const double note=(run.pitchKey%128)-69.+settings.coarseSemitones+settings.fineCents/100.+settings.pitch.offset()+run.bend[run.pitchKey/128];
    const double step=440.*std::exp2(note/12.)/rate;
    run.step.setTargetValue(step);
    run.secondStep.setTargetValue(step*std::exp2(settings.detune/1200.));
}
void AnalogOscillator::updateTargets(){
    updatePitch();
    run.secondMix.setTargetValue(.24*std::min(1.,settings.detune/3.));
    run.sub.setTargetValue(settings.sub);
    run.warmth.setTargetValue(settings.warmth);
    run.pulseWidth.setTargetValue(settings.pulseWidth);
    run.gain.setTargetValue(Decibels::decibelsToGain(settings.outputDb,-60.));
    for(int i=0;i<waveCount;++i)run.waves[i].setTargetValue(i==settings.wave?1.:0.);
}
void AnalogOscillator::inherit(const AnalogOscillator& previous){
    run=previous.run;
    updateTargets();
}
void AnalogOscillator::setParameter(std::string_view key,double value){
    if(key=="oscWave"){settings.wave=(Wave)(int)value;updateTargets();}
    else if(key=="tune"){settings.coarseSemitones=value;updatePitch();}
    else if(key=="fineTune"){settings.fineCents=value;updatePitch();}
    else if(settings.pitch.set(key,value))updatePitch();
    else if(key=="detune"){settings.detune=value;updatePitch();run.secondMix.setTargetValue(.24*std::min(1.,value/3.));}
    else if(key=="pulseWidth"){settings.pulseWidth=value;run.pulseWidth.setTargetValue(value);}
    else if(key=="sub"){settings.sub=value;run.sub.setTargetValue(value);}
    else if(key=="warmth"){settings.warmth=value;run.warmth.setTargetValue(value);}
    else if(key=="outputDb"){settings.outputDb=value;run.gain.setTargetValue(Decibels::decibelsToGain(value,-60.));}
}
void AnalogOscillator::reset(){
    run.keys.fill({});run.pedal.fill(false);run.bend.fill(0.);
    run.order=0;run.active=-1;run.pitchKey=69;
    run.phase=run.secondPhase=run.subPhase=0.;
    run.envelope.reset();run.velocity.setCurrentAndTargetValue(0.);
    updateTargets();
    for(auto* value:{&run.step,&run.secondStep,&run.secondMix,&run.sub,&run.warmth,&run.pulseWidth,&run.gain})
        value->setCurrentAndTargetValue(value->getTargetValue());
    for(auto& value:run.waves)value.setCurrentAndTargetValue(value.getTargetValue());
}
void AnalogOscillator::selectKey(int key){
    const bool silent=!run.envelope.isActive(),newGate=run.active<0;
    run.active=run.pitchKey=key;
    updatePitch();
    if(silent){
        run.step.setCurrentAndTargetValue(run.step.getTargetValue());
        run.secondStep.setCurrentAndTargetValue(run.secondStep.getTargetValue());
        run.velocity.setCurrentAndTargetValue(run.keys[key].velocity);
    }else run.velocity.setTargetValue(run.keys[key].velocity);
    if(newGate)run.envelope.noteOn();
}
void AnalogOscillator::resumeHeldKey(){
    int next=-1;
    uint64_t newest=0;
    for(int i=0;i<(int)run.keys.size();++i)if(run.keys[i].order>newest){newest=run.keys[i].order;next=i;}
    if(next>=0)selectKey(next);
    else {run.active=-1;run.envelope.noteOff();}
}
void AnalogOscillator::releaseChannel(int ch,bool clearAll,bool immediate){
    for(int note=0;note<128;++note){
        auto& key=run.keys[ch*128+note];
        if(clearAll)key.down=false;
        if(!key.down && (immediate || !run.pedal[ch]))key.order=0;
    }
    if(run.active>=0 && !run.keys[run.active].order)resumeHeldKey();
    if(immediate && run.active<0 && run.pitchKey/128==ch)run.envelope.reset();
}
void AnalogOscillator::midi(const MidiMessageMetadata& event){
    if(event.numBytes!=3)return;
    const int status=event.data[0]&0xf0, ch=event.data[0]&15;
    const int a=event.data[1]&127,b=event.data[2]&127;
    if(status==0x90 || status==0x80){
        const int key=128*ch+a;
        if(status==0x90 && b){
            run.keys[key]={++run.order,b/127.f,true};
            selectKey(key);
        }else{
            run.keys[key].down=false;
            if(!run.pedal[ch]){
                run.keys[key].order=0;
                if(run.active==key)resumeHeldKey();
            }
        }
    }else if(status==0xe0){
        const int bend=(a|(b<<7))-8192;
        run.bend[ch]=2.*bend/(bend<0?8192.:8191.);
        if(ch==run.pitchKey/128)updatePitch();
    }else if(status==0xb0){
        if(a==64){
            run.pedal[ch]=b>=64;
            if(!run.pedal[ch])releaseChannel(ch,false,false);
        }else if(a==120 || a==123)releaseChannel(ch,true,a==120);
        else if(a==121){
            run.bend[ch]=0.;run.pedal[ch]=false;releaseChannel(ch,false,false);
            if(ch==run.pitchKey/128)updatePitch();
        }
    }
}
float AnalogOscillator::frame(){
    const auto step=run.step.getNextValue(),second=run.secondStep.getNextValue();
    const double previousWidth=run.pulseWidth.getCurrentValue(),width=run.pulseWidth.getNextValue();
    const auto mix=run.secondMix.getNextValue(),sub=run.sub.getNextValue(),warm=run.warmth.getNextValue();
    const auto level=run.gain.getNextValue()*run.velocity.getNextValue()*run.envelope.getNextSample();
    double sample=0.;
    for(int i=0;i<waveCount;++i){
        const double weight=run.waves[i].getNextValue();
        if(weight==0. || level==0.)continue;
        auto voice=[&](double phase,double increment){
            // The moving edge can travel faster than the oscillator during PWM.
            const double speed=i==pulse?std::max(increment,std::abs(increment-(width-previousWidth))):increment;
            return tables.sample((Wave)i,phase,Tables::band(speed),warm,width);
        };
        double main=voice(run.phase,step);
        if(mix>0.)main=jmap(mix,main,voice(run.secondPhase,second));
        sample+=weight*main;
    }
    if(sub>0. && level!=0.)sample=(sample+sub*tables.sample(triangle,run.subPhase,Tables::band(step*.5),0.))/(1.+sub);
    auto advance=[](double& phase,double delta){phase+=delta;phase-=std::floor(phase);};
    advance(run.phase,step);advance(run.secondPhase,second);advance(run.subPhase,step*.5);
    return (float)(level*sample);
}
AnalogOscillator::Reading AnalogOscillator::reading(bool rendered) const {
    const bool held=rendered && run.active>=0;
    const double width=rendered?run.pulseWidth.getCurrentValue():settings.pulseWidth;
    return {settings.wave,settings.warmth,settings.sub,width,held?rate*run.step.getCurrentValue():0.,held?run.active%128:-1};
}
var AnalogOscillator::plot(const Reading& r) const {
    if(cachedPlot.isObject() && plotted.wave==r.wave && plotted.warmth==r.warmth &&
       plotted.sub==r.sub && (r.wave!=pulse || plotted.pulseWidth==r.pulseWidth) && plotted.hz==r.hz && plotted.note==r.note)return cachedPlot;
    constexpr int intervals=128;
    const auto step=std::max(r.hz/rate,2./intervals);
    const auto band=Tables::band(step),subBand=Tables::band(step*.5);
    Array<var> points;points.ensureStorageAllocated(intervals+1);
    for(int i=0;i<=intervals;++i){
        const double t=(double)i/intervals;
        const double main=tables.sample(r.wave,2.*t-std::floor(2.*t),band,r.warmth,r.pulseWidth);
        const double low=tables.sample(triangle,t-std::floor(t),subBand,0.);
        points.add((main+r.sub*low)/(1.+r.sub));
    }
    static const StringArray names{"Tri-Saw","Saw","Pulse","Triangle"};
    auto* result=new DynamicObject;
    result->setProperty("points",points);result->setProperty("wave",names[r.wave]);
    result->setProperty("note",r.note<0?String():MidiMessage::getMidiNoteName(r.note,true,true,4));
    result->setProperty("hz",r.hz);
    plotted=r;cachedPlot=var(result);return cachedPlot;
}
}
