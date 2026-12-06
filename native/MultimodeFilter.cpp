#include "MultimodeFilter.h"
#include <optional>

namespace vstools {
using namespace juce;
namespace {
double phaseQ(MultimodeFilter::Style style,double resonance){
    const double base=style==MultimodeFilter::ms20?.5:style==MultimodeFilter::ripples?.8:.7071;
    return base*std::pow(style==MultimodeFilter::ms20?18.:8.,resonance);
}
}

struct MultimodeFilter::Core {
    struct Ladder : dsp::LadderFilter<float> {
        using LadderFilter::processSample;
        using LadderFilter::updateSmoothers;
    };
    Style style;
    Mode mode;
    int slope;
    double rate, cutoffHz, resonance;
    std::optional<Ladder> ladderFilter;
    std::array<std::array<double,4>,2> states{};
    SmoothedValue<double> pole, feedback;
    // A phase-only response (or its dry sum for Notch) is an extension of each model.
    std::array<dsp::StateVariableTPTFilter<double>,2> phase;
    int phaseStages=0;
    double damping=1;

    Core(Style s,Mode m,double fs,double hz,double res,int dbPerOctave)
        :style(s),mode(m),slope(dbPerOctave),rate(fs),cutoffHz(hz),resonance(res) {
        const dsp::ProcessSpec spec{fs,1,2};
        if(mode==ap || mode==notch){
            phaseStages=slope/12;
            for(int i=0;i<phaseStages;++i){
                phase[i].setType(dsp::StateVariableTPTFilterType::bandpass);
                phase[i].prepare(spec);
            }
        }else if(style==ladder){
            auto& filter=ladderFilter.emplace();
            using Type=dsp::LadderFilterMode;
            if(slope==24)filter.setMode(mode==lp?Type::LPF24:mode==bp?Type::BPF24:Type::HPF24);
            else filter.setMode(mode==lp?Type::LPF12:mode==bp?Type::BPF12:Type::HPF12);
            filter.prepare(spec);
        }
        pole.reset(fs,.004);feedback.reset(fs,.004);
        setCutoff(hz);setResonance(res);
        pole.setCurrentAndTargetValue(pole.getTargetValue());
        feedback.setCurrentAndTargetValue(feedback.getTargetValue());
        if(phaseStages)updatePhase(true,true);
        if(ladderFilter)ladderFilter->reset();
    }
    void setCutoff(double hz){
        cutoffHz=hz;
        const double effective=jmin(hz,rate*.48);
        if(ladderFilter)ladderFilter->setCutoffFrequencyHz((float)effective);
        else if(phaseStages)pole.setTargetValue(effective);
        else{
            const double g=std::tan(MathConstants<double>::pi*effective/rate);
            pole.setTargetValue(g/(1+g));
        }
    }
    void setResonance(double value){
        resonance=value;
        if(ladderFilter)ladderFilter->setResonance((float)value);
        else if(phaseStages){
            // Different damping and pole counts give the phase modes their own group delay.
            feedback.setTargetValue(phaseQ(style,value));
        }else feedback.setTargetValue(value*(style==ms20?1.98:3.98));
    }
    void updatePhase(bool changeHz,bool changeQ){
        const double hz=pole.getNextValue(),q=feedback.getNextValue();
        damping=1/q;
        for(int i=0;i<phaseStages;++i){
            if(changeHz)phase[i].setCutoffFrequency(hz);
            if(changeQ)phase[i].setResonance(q);
        }
    }
    static double lowpass(double input,double g,double& state){
        const double step=g*(input-state),out=state+step;
        state=out+step;
        return out;
    }
    double processPoles(int ch,double input,double g,double k){
        auto& z=states[ch];
        const double c=1-g;
        if(style==ms20){
            // Two Sallen-Key poles. Solve the positive band-pass feedback before
            // updating either integrator. The diode limiter bounds the return.
            const double bandMemory=c*(c*z[0]-z[1]);
            const double loop=k*(g*c*input+bandMemory)/(1-k*g*c);
            const double driven=input+jlimit(-.65,.65,loop);
            const double first=lowpass(driven,g,z[0]),second=lowpass(first,g,z[1]);
            const double out=mode==lp?second:mode==bp?first-second:driven-2*first+second;
            if(slope==12)return out;
            const double third=lowpass(out,g,z[2]),fourth=lowpass(third,g,z[3]);
            return mode==lp?fourth:mode==bp?third-fourth:out-2*third+fourth;
        }
        // Four clean VCA poles with a soft-limited OTA feedback return.
        // Solve y = open - g^4 * (k*y / (1+|k*y|)) at the fourth pole.
        const double g2=g*g,g4=g2*g2;
        const double open=g4*input+c*(((z[0]*g+z[1])*g+z[2])*g+z[3]);
        const double a=std::abs(k*open),b=1+g4*k-a;
        const double root=std::sqrt(b*b+4*a);
        const double magnitude=b>=0?2*a/(b+root):.5*(root-b);
        const double driven=input-std::copysign(magnitude/(1+magnitude),open);
        const double first=lowpass(driven,g,z[0]),second=lowpass(first,g,z[1]);
        const double third=lowpass(second,g,z[2]),fourth=lowpass(third,g,z[3]);
        if(mode==lp)return slope==24?fourth:second;
        if(mode==bp)return slope==24?4*(second-2*third+fourth):2*(first-second);
        return slope==24?driven-4*first+6*second-4*third+fourth:driven-2*first+second;
    }
    void frame(float& l,float& r){
        if(ladderFilter){
            ladderFilter->updateSmoothers();
            l=ladderFilter->processSample(l,0);r=ladderFilter->processSample(r,1);
        }else if(phaseStages){
            if(pole.isSmoothing() || feedback.isSmoothing())updatePhase(pole.isSmoothing(),feedback.isSmoothing());
            const double mix=mode==ap?2*damping:damping;
            for(int i=0;i<phaseStages;++i){
                l=(float)(l-mix*phase[i].processSample(0,l));
                r=(float)(r-mix*phase[i].processSample(1,r));
            }
        }else{
            const double g=pole.getNextValue(),k=feedback.getNextValue();
            l=(float)processPoles(0,l,g,k);r=(float)processPoles(1,r,g,k);
        }
    }
};

MultimodeFilter::MultimodeFilter(Style s,Mode m,double fs,double hz,double res,int slope,double db)
    : active(std::make_unique<Core>(s,m,fs,hz,res,slope?slope:legacySlope(s,m))),
      fadeLength(jmax(1,roundToInt(fs*.005))),gainDb(db) {
    inputGain.reset(fs,.004);inputGain.setCurrentAndTargetValue(Decibels::decibelsToGain(db));
}
MultimodeFilter::~MultimodeFilter()=default;
void MultimodeFilter::inherit(MultimodeFilter& old){
    inputGain=old.inputGain;setGain(gainDb);
    if(active->style==old.destination().style && active->mode==old.destination().mode && active->slope==old.destination().slope){
        const auto hz=active->cutoffHz,res=active->resonance;
        active.swap(old.active);previous.swap(old.previous);pending.swap(old.pending);
        remaining=old.remaining;queued=old.queued;
        setCutoff(hz);setResonance(res);
    }else if(old.remaining>0 && old.remaining<fadeLength){
        // Finish the audible blend first. Several edits in one fade coalesce to the last choice.
        pending.swap(active);active.swap(old.active);previous.swap(old.previous);
        remaining=old.remaining;queued=true;
    }else{
        previous.swap(old.remaining>0?old.previous:old.active);remaining=fadeLength;
    }
}
void MultimodeFilter::setCutoff(double hz){auto& core=destination();if(hz!=core.cutoffHz)core.setCutoff(hz);}
void MultimodeFilter::setResonance(double res){auto& core=destination();if(res!=core.resonance)core.setResonance(res);}
void MultimodeFilter::setGain(double db){gainDb=db;inputGain.setTargetValue(Decibels::decibelsToGain(db));}
void MultimodeFilter::prepareModeSelection(){
    for(int i=0;i<(int)modeCores.size();++i)
        if(i!=active->mode)modeCores[i]=std::make_unique<Core>(active->style,(Mode)i,active->rate,active->cutoffHz,active->resonance,active->slope);
}
void MultimodeFilter::setMode(Mode mode){
    if(remaining>0){requestedMode=(int)mode;return;}
    if(active->mode==mode)return;
    if(previous){
        if(!modeCores[(size_t)previous->mode] && previous->style==active->style && previous->slope==active->slope)
            previous.swap(modeCores[(size_t)previous->mode]);
        else previous.reset();
    }
    auto& next=modeCores[(size_t)mode];
    if(!next)return;
    next->setCutoff(active->cutoffHz);next->setResonance(active->resonance);
    previous.swap(active);active.swap(next);remaining=fadeLength;
}
MultimodeFilter::Response MultimodeFilter::response() const {
    const auto& core=queued?*pending:*active;
    return {core.style,core.mode,core.slope,core.rate,core.cutoffHz,core.resonance,gainDb};
}
var MultimodeFilter::plot(const Response& p){
    if(!plotData.isVoid() && p.style==lastPlot.style && p.mode==lastPlot.mode && p.slope==lastPlot.slope &&
       p.cutoff==lastPlot.cutoff && p.resonance==lastPlot.resonance && p.rate==lastPlot.rate && p.gainDb==lastPlot.gainDb)return plotData;
    lastPlot=p;
    // Linearise each audio topology at silence. The curve shows small-signal response,
    // while input-level-dependent saturation remains audible in the actual processor.
    using Complex=std::complex<double>;
    const double top=jmin(20000.,p.rate*.499),cut=jmin(p.cutoff,p.rate*.48);
    const double warp=std::tan(MathConstants<double>::pi*cut/p.rate);
    const double decay=std::exp(-MathConstants<double>::twoPi*cut/p.rate);
    const double q=phaseQ(p.style,p.resonance);
    const double boost=Decibels::decibelsToGain(p.gainDb);
    const double ladderFeedback=4*(.1+.9*p.resonance);
    // JUCE's LadderFilter uses a 128-entry tanh lookup on [-5,5] and defaults to 1.2 Drive.
    const double lutSlope=std::tanh(5./127)/(5./127);
    auto ladderGain=[=](double drive){return drive*(std::pow(drive,-2.642)*.6103+.3903)*lutSlope;};
    const double ladderInput=ladderGain(1.2),ladderReturn=ladderGain(1.008);
    auto ordinate=[&](double hz){
        const double w=MathConstants<double>::twoPi*hz/p.rate;
        const double ratio=std::tan(w*.5)/warp;
        if(p.mode==ap)return -2*std::atan2(ratio/q,1-ratio*ratio)*180/MathConstants<double>::pi*(p.slope/12);
        Complex h;
        if(p.mode==notch){
            h=(1-ratio*ratio)/Complex(1-ratio*ratio,ratio/q);
            if(p.slope==24)h*=h;
        }else{
            const Complex delay=std::polar(1.,-w);
            const Complex low=p.style==ladder?(1-decay)*(.76923076923+.23076923076*delay)/(1.-decay*delay)
                                              :1./Complex(1.,ratio);
            const Complex high=1.-low,band=low*high,low2=low*low,low4=low2*low2;
            Complex section=p.mode==lp?low2:p.mode==hp?high*high:band;
            if(p.style==ripples && p.mode==bp)section*=2.;
            h=p.slope==24?section*section:section;
            if(p.style==ms20)h/=1.-1.98*p.resonance*band;
            else if(p.style==ripples)h/=1.+3.98*p.resonance*low4;
            else h*=1.2*ladderInput*(1.+(p.mode==hp?0.:.5)*ladderFeedback)/(1.+ladderFeedback*ladderReturn*delay*low4);
        }
        return Decibels::gainToDecibels(boost*std::abs(h),-144.);
    };
    Array<var> values;
    constexpr int intervals=96;
    values.ensureStorageAllocated(intervals+1);
    const double position=jlimit(0.,1.,std::log(jmax(20.,cut)/20)/std::log(jmax(20.001,top)/20));
    const int cutIndex=jlimit(1,intervals-1,roundToInt(intervals*position));
    for(int i=0;i<=intervals;++i){
        const double hz=i==cutIndex?cut:20*std::pow(top/20,double(i)/intervals);
        values.add(std::round(ordinate(hz)*100)*.01);
    }
    auto* data=new DynamicObject;
    data->setProperty("values",values);data->setProperty("maxHz",top);
    data->setProperty("cutoff",cut);data->setProperty("cutIndex",cutIndex);
    data->setProperty("phase",p.mode==ap);data->setProperty("slope",p.slope);
    data->setProperty("mode",(int)p.mode);data->setProperty("style",(int)p.style);
    data->setProperty("rate",p.rate);data->setProperty("resonance",p.resonance);data->setProperty("gainDb",p.gainDb);
    plotData=var(data);return plotData;
}
void MultimodeFilter::frame(float& l,float& r){
    const double gain=inputGain.getNextValue();
    if(gain!=1.){
        // Unity is exactly transparent. Above unity the input stage progressively soft clips.
        const double drive=jmax(0.,gain-1.);
        auto preamp=[=](double x){const double v=drive*x;return (float)(gain*x/std::sqrt(1.+v*v));};
        l=preamp(l);r=preamp(r);
    }
    float oldL=l,oldR=r;
    active->frame(l,r);
    if(remaining>0){
        previous->frame(oldL,oldR);
        const float blend=(float)remaining--/fadeLength;
        l=jmap(blend,l,oldL);r=jmap(blend,r,oldR);
        if(remaining==0 && queued){
            previous.swap(active);active.swap(pending);remaining=fadeLength;queued=false;
        }
        if(remaining==0 && requestedMode>=0)setMode((Mode)std::exchange(requestedMode,-1));
    }
}
}
