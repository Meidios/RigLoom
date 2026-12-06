#include "PhaseDispersion.h"

namespace vstools {
using namespace juce;

namespace {
constexpr double pi=MathConstants<double>::pi;
constexpr double inputHistorySeconds=.120;
constexpr int maxReplayExtraFrames=7;
constexpr double manualFadeSeconds=.070;
constexpr double settledHistoryFadeSeconds=.096;
constexpr double frequencyFadeEdge=.1;
constexpr double minWarmSeconds=.012;
constexpr double quietFrequencySeconds=.026;
constexpr double shortGlideSeconds=.028;
constexpr double earlyGlideSeconds=.020;
constexpr double earlyGlideSourceDelayMs=9.5, earlyGlideMinDelayChangeMs=1.;
constexpr double glideFrontSeconds=.062, glideEndSeconds=.128;
constexpr double spreadGlideFrontSeconds=.063, spreadGlideMiddleSeconds=.108, spreadGlideEndSeconds=.350;
constexpr double spreadGlideDelayMs=500.*minWarmSeconds;
constexpr double maxGlideSourceDelayMs=15., maxLeadDelayMs=6.45, maxSettledDelayMs=5.45;
constexpr double minLeadDelayChangeMs=3.75;
double effectiveFrequency(double rate,double hz) {return jmin(hz,rate*.48);}
double filterQ(double pinch) {return .5*std::exp2(4.*pinch);}
int stageCount(double amount) {return roundToInt(amount*PhaseDispersion::maxStages);}
double easedProgress(double progress,double edge) {
    if(progress<edge)return progress*progress/(2.*edge*(1.-edge));
    if(progress>1.-edge)return 1.-(1.-progress)*(1.-progress)/(2.*edge*(1.-edge));
    return (progress-.5*edge)/(1.-edge);
}
bool sameResponse(const PhaseDispersion::Response& a,const PhaseDispersion::Response& b){
    return a.rate==b.rate && a.frequency==b.frequency && a.pinch==b.pinch && a.stages==b.stages;
}
}

PhaseDispersion::PhaseDispersion(double sampleRate,const Settings& settings,bool bypassed)
    : rate(sampleRate), fadeLowPassStep(1.-std::exp(-2.*pi*200./sampleRate)),
      fadePowerStep(1.-std::exp(-1./(.009*sampleRate))), requested(settings),
      inputHistory(2,jmax(2,roundToInt(rate*inputHistorySeconds)+1)),
      recentFrequencyFrames(jmax(1,roundToInt(rate*minWarmSeconds))),
      quietFrequencyFrames(jmax(1,roundToInt(rate*quietFrequencySeconds))), frequencyAge(quietFrequencyFrames+1) {
    inputHistory.clear();
    for(auto& cascade:cascades){
        cascade.frequency.reset(rate,.004);
        cascade.pinch.reset(rate,.004);
        cascade.stages.reset(rate,.006);
    }
    fadeFrames=jmax(2,roundToInt(rate*manualFadeSeconds));
    wet.reset(rate,.005);
    wet.setCurrentAndTargetValue(bypassed?0.:1.);
    reset();
}

void PhaseDispersion::setParameter(std::string_view key,double value) {
    if(key=="dispersionHz"){
        if(requested.frequency!=value)frequencyAge=0;
        requested.frequency=value;
    }
    else if(key=="dispersionAmount")requested.amount=value;
    else if(key=="pinch")requested.pinch=value;
}

void PhaseDispersion::inherit(const PhaseDispersion& old) {
    const double mix=wet.getTargetValue();
    wet=old.wet;wet.setTargetValue(mix);
    cascades=old.cascades;
    frequencyFade=old.frequencyFade;
    for(int channel=0;channel<2;++channel)
        inputHistory.copyFrom(channel,0,old.inputHistory,channel,0,inputHistory.getNumSamples());
    historyWrite=old.historyWrite;historyAvailable=old.historyAvailable;
    replayRemaining=old.replayRemaining;replayBudget=old.replayBudget;
    active=old.active;warmFrames=old.warmFrames;fadeFrames=old.fadeFrames;transitionFrame=old.transitionFrame;
    started=old.started;changingFrequency=old.changingFrequency;offsets=old.offsets;
    frequencyAge=requested.frequency==old.requested.frequency?old.frequencyAge:0;
}

void PhaseDispersion::reset() {
    offsets={};active=0;transitionFrame=-1;started=false;changingFrequency=false;
    frequencyFade={};
    frequencyAge=quietFrequencyFrames+1;
    historyWrite=historyAvailable=replayRemaining=0;
    for(auto& cascade:cascades){
        cascade.memory={};cascade.usedStages=0;
        cascade.base=requested;cascade.target(response(rate,requested),true);
    }
    wet.setCurrentAndTargetValue(wet.getTargetValue());
}

double PhaseDispersion::FrequencyGlide::next() {
    if(frame==endFrames){++frame;return targetHz;}

    // At bass frequencies the all-pass delay is approximately proportional to 1 / Hz.
    const int sample=frame++;
    const double frontTime=jmin(1.,(double)sample/frontFrames);
    const double time=(double)sample/endFrames;
    double progress;
    if(shape==Shape::standard){
        progress=(2.*easedProgress(frontTime,.04)+easedProgress(time,.04))/3.;
    }else{
        // The overlapping ramps taper the phase velocity in two steps for a large retarget.
        // The remaining delay change continues at a lower rate after both faster ramps end.
        constexpr double frontShare=.585, middleShare=.19;
        const double middleTime=jmin(1.,time*(spreadGlideEndSeconds/spreadGlideMiddleSeconds));
        progress=frontShare*easedProgress(frontTime,.045)+middleShare*easedProgress(middleTime,.045)
                 +(1.-frontShare-middleShare)*easedProgress(time,.04);
    }
    return 1./jmap(progress,1./startHz,1./targetHz);
}

void PhaseDispersion::Cascade::glideFrequency(double rate,double hz,double frontSeconds,double endSeconds,
                                              FrequencyGlide::Shape shape) {
    glide={frequency.getCurrentValue(),hz,0,jmax(1,roundToInt(rate*frontSeconds)),
           jmax(1,roundToInt(rate*endSeconds)),shape};
}

void PhaseDispersion::Cascade::target(const Response& p,bool immediate) {
    if(immediate){
        glide={};
        frequency.setCurrentAndTargetValue(p.frequency);
        pinch.setCurrentAndTargetValue(p.pinch);
        stages.setCurrentAndTargetValue(p.stages);
    }else{
        if(glide.running() && glide.targetHz==p.frequency)
            frequency.setCurrentAndTargetValue(glide.next());
        else{
            glide.endFrames=0;
            frequency.setTargetValue(p.frequency);
        }
        pinch.setTargetValue(p.pinch);
        stages.setTargetValue(p.stages);
    }
}

void PhaseDispersion::Cascade::frame(double& left,double& right,double rate) {
    const double hz=frequency.getNextValue(), shape=pinch.getNextValue();
    const double count=stages.getNextValue();
    const int fullStages=(int)count;
    const double fraction=count-fullStages;
    const int needed=fullStages+(fraction>0.);
    if(needed<usedStages)std::fill(memory.begin()+needed,memory.begin()+usedStages,Section{});
    usedStages=needed;
    if(needed==0)return;

    if(hz!=coefficientHz || shape!=coefficientPinch){
        coefficientHz=hz;coefficientPinch=shape;
        const double angle=2.*pi*hz/rate, sine=std::sin(angle), alpha=sine/(2.*filterQ(shape));
        // The two orthogonal rotations preserve input plus state energy when the LFO moves the coefficients.
        inner={-std::cos(angle),sine};
        outer={(1.-alpha)/(1.+alpha),2.*std::sqrt(alpha)/(1.+alpha)};
    }
    auto scatter=[&](double input,double& innerState,double& outerState) {
        const double intoInner=outer.transmission*input-outer.reflection*outerState;
        const double output=outer.reflection*input+outer.transmission*outerState;
        outerState=inner.reflection*intoInner+inner.transmission*innerState;
        innerState=inner.transmission*intoInner-inner.reflection*innerState;
        return output;
    };
    double l=left,r=right;
    for(int i=0;i<fullStages;++i){
        auto& s=memory[(size_t)i];
        l=scatter(l,s.inner[0],s.outer[0]);
        r=scatter(r,s.inner[1],s.outer[1]);
    }
    // Crossfade adjacent taps only while the smoothed stage count is changing.
    if(needed>fullStages){
        auto& s=memory[(size_t)fullStages];
        l=jmap(fraction,l,scatter(l,s.inner[0],s.outer[0]));
        r=jmap(fraction,r,scatter(r,s.inner[1],s.outer[1]));
    }
    left=l;right=r;
}

PhaseDispersion::Response PhaseDispersion::response(const Settings& base,const Offsets& mod) const {
    const double hz=mod.frequency==0.?base.frequency:jlimit(minHz,maxHz,base.frequency*std::pow(maxHz/minHz,mod.frequency));
    return response(rate,{hz,jlimit(0.,1.,base.amount+mod.amount),jlimit(0.,1.,base.pinch+mod.pinch)});
}

void PhaseDispersion::FrequencyFade::measure(double left,double right,double nextLeft,double nextRight,
                                              double lowPassStep,double powerStep,bool warming) {
    const std::array<double,2> outgoing{left,right}, incoming{nextLeft,nextRight};
    std::array<double,3> instant{};
    for(size_t channel=0;channel<outgoing.size();++channel){
        auto& a=outgoingLow[channel];
        auto& b=incomingLow[channel];
        a+=lowPassStep*(outgoing[channel]-a);
        b+=lowPassStep*(incoming[channel]-b);
        instant[0]+=a*a;
        instant[1]+=b*b;
        instant[2]+=a*b;
    }
    for(size_t i=0;i<power.size();++i){
        power[i]+=powerStep*(instant[i]-power[i]);
        averaged[i]+=powerStep*(power[i]-averaged[i]);
    }
    const double correlation=averaged[2]/std::sqrt(averaged[0]*averaged[1]+1.e-18);
    // Harmonics can mask a bass phase opposition in the correlation estimate.
    const double conservative=correlation+jmin(0.,correlation)/3.;
    const double measuredAngle=std::acos(jlimit(-.998,.9999,conservative));
    const double measuredRatio=jlimit(.25,4.,std::sqrt((averaged[0]+1.e-12)/(averaged[1]+1.e-12)));
    const double step=warming?1.:jmin(1.,2.*powerStep);
    angle+=step*(measuredAngle-angle);
    levelRatio+=step*(measuredRatio-levelRatio);
}

void PhaseDispersion::FrequencyFade::mix(double progress,double& left,double& right,
                                         double nextLeft,double nextRight) const {
    const double t=easedProgress(progress,frequencyFadeEdge);
    // Normalized sine weights spread a large phase turn across the fade.
    const double a=std::sin((1.-t)*angle);
    const double b=std::sin(t*angle)*levelRatio;
    const double blend=b/(a+b);
    const double remaining=1.-blend;
    const double expected=remaining*remaining*averaged[0]+blend*blend*averaged[1]
        +2.*remaining*blend*averaged[2];
    const double target=remaining*averaged[0]+blend*averaged[1];
    const double gain=jlimit(1.,1.2,std::sqrt((target+1.e-16)/(jmax(0.,expected)+1.e-16)));
    left=gain*jmap(blend,left,nextLeft);
    right=gain*jmap(blend,right,nextRight);
}

void PhaseDispersion::rememberInput(float left,float right) {
    inputHistory.setSample(0,historyWrite,left);
    inputHistory.setSample(1,historyWrite,right);
    const int capacity=inputHistory.getNumSamples();
    if(++historyWrite==capacity)historyWrite=0;
    // Leave room to append the next live sample before replay reads the buffer.
    historyAvailable=jmin(historyAvailable+1,capacity-1);
}

bool PhaseDispersion::feedIncoming(Cascade& incoming,double& left,double& right) {
    if(replayRemaining==0){
        incoming.frame(left,right,rate);
        return true;
    }
    const int capacity=inputHistory.getNumSamples();
    int read=historyWrite-replayRemaining-1;
    if(read<0)read+=capacity;
    const auto* pastLeft=inputHistory.getReadPointer(0);
    const auto* pastRight=inputHistory.getReadPointer(1);
    const int frames=jmin(replayRemaining+1,replayBudget);
    for(int i=0;i<frames;++i){
        left=pastLeft[read];right=pastRight[read];
        incoming.frame(left,right,rate);
        if(++read==capacity)read=0;
    }
    replayRemaining+=1-frames;
    return replayRemaining==0;
}

void PhaseDispersion::startTransition(const Offsets& mod) {
    auto& from=cascades[(size_t)active];
    const auto previous=response(from.base,mod);
    const auto next=response(requested,mod);
    if(sameResponse(previous,next)){
        from.base=requested;
        return;
    }
    auto& to=cascades[(size_t)(1-active)];
    to=from;
    changingFrequency=previous.frequency!=next.frequency;
    if(changingFrequency)frequencyFade={};
    // An order change can reuse the shared stages. Retuned poles need their
    // own input history or the incoming cascade will carry the old resonance.
    if(previous.frequency!=next.frequency || previous.pinch!=next.pinch){
        to.memory={};
        to.usedStages=0;
    }
    to.base=requested;
    to.target(next,true);
    // Let the incoming cascade accumulate input before the fade spreads the phase change.
    const double poleTime=filterQ(next.pinch)/(pi*next.frequency);
    warmFrames=next.stages>0?roundToInt(rate*jmin(.052,minWarmSeconds+5.*poleTime)):0;
    fadeFrames=jmax(2,roundToInt(rate*manualFadeSeconds));
    replayRemaining=0;
    if(next.frequency<previous.frequency && next.pinch==previous.pinch && next.stages==previous.stages &&
       mod.frequency==0. && mod.amount==0. && mod.pinch==0.){
        const double delayFrames=.001*rate*groupDelayMs(next,next.frequency);
        if(delayFrames>2.*warmFrames && delayFrames<=historyAvailable){
            // Slow cascades can take longer than the live pre-roll to build bass.
            // Catch up on real input first, leaving time to measure the aligned pair.
            const int catchUpFrames=jmax(1,warmFrames/2);
            const int extra=jmin(maxReplayExtraFrames,(historyAvailable+catchUpFrames-1)/catchUpFrames);
            replayRemaining=jmin(historyAvailable,extra*warmFrames);
            replayBudget=1+extra;
            // When the delay fits inside the first half of the live handoff, replay establishes
            // the incoming response early. Spread its phase turn over a longer fade.
            if(delayFrames<=warmFrames+.5*fadeFrames)
                fadeFrames=jmax(2,roundToInt(rate*settledHistoryFadeSeconds));
        }
    }
    transitionFrame=0;
}

void PhaseDispersion::mergeFrequencyRequest(const Offsets& mod) {
    if(frequencyAge>quietFrequencyFrames || mod.frequency!=0. || mod.amount!=0. || mod.pinch!=0.)return;

    auto& from=cascades[(size_t)active];
    const bool fading=transitionFrame>=0;
    auto& destination=fading?cascades[(size_t)(1-active)]:from;
    if(requested.frequency<=destination.base.frequency ||
       requested.amount!=destination.base.amount || requested.pinch!=destination.base.pinch)return;
    if(fading && (!changingFrequency || transitionFrame<warmFrames || replayRemaining>0 ||
                  from.base.amount!=destination.base.amount || from.base.pinch!=destination.base.pinch))return;
    if(!fading && !destination.glide.running())return;

    const bool settled=fading && frequencyAge==quietFrequencyFrames;
    const bool recent=frequencyAge<=recentFrequencyFrames;
    const bool upwardFade=fading && from.base.frequency<destination.base.frequency;
    const int faded=transitionFrame-warmFrames;
    const int fadeSteps=fadeFrames-1;
    const bool earlyRequest=upwardFade && frequencyAge==1 &&
        faded>=.125*fadeSteps && faded<=.75*fadeSteps;
    bool followRecent=recent && !fading;
    double leadSeconds=0.;
    if(upwardFade && recent){
        const double taperFrame=(1.-frequencyFadeEdge)*fadeSteps;
        followRecent=faded>taperFrame;
        if(!followRecent && faded>.75*fadeSteps){
            const auto outgoing=response(from.base,mod);
            // A short outgoing response leaves room to begin the glide during the last quarter of the fade.
            if(groupDelayMs(outgoing,outgoing.frequency)<=500.*fadeFrames/rate){
                followRecent=true;
                leadSeconds=(taperFrame-faded)/rate;
            }
        }
    }
    if(!followRecent && !settled && !earlyRequest)return;

    const auto next=response(requested,mod);
    const double nextDelay=groupDelayMs(next,next.frequency);
    if(next.stages==0 || nextDelay>maxLeadDelayMs)return;

    // The warmed cascade can continue its glide after promotion if another request arrives.
    const bool continueGlide=followRecent && destination.glide.running() && nextDelay<=maxSettledDelayMs;
    if(!continueGlide && !fading)return;

    const auto before=response(destination.base,mod);
    const double beforeDelay=groupDelayMs(before,before.frequency);
    const bool startGlide=followRecent && beforeDelay<=maxGlideSourceDelayMs &&
        beforeDelay-nextDelay>=minLeadDelayChangeMs;
    if(continueGlide || startGlide){
        destination.base.frequency=requested.frequency;
        if(continueGlide){
            const double hz=destination.frequency.getCurrentValue();
            const Response current{rate,hz,next.pinch,next.stages};
            if(groupDelayMs(current,hz)-nextDelay>=spreadGlideDelayMs){
                destination.glideFrequency(rate,next.frequency,spreadGlideFrontSeconds,spreadGlideEndSeconds,
                                          FrequencyGlide::Shape::spread);
                return;
            }
        }
        // Use the overlap to finish more of the first movement before a queued update arrives.
        const double frontSeconds=continueGlide?glideFrontSeconds:jmax(shortGlideSeconds,glideFrontSeconds-3.*leadSeconds);
        destination.glideFrequency(rate,next.frequency,frontSeconds,glideEndSeconds);
    }else{
        double glideSeconds=0.;
        if(earlyRequest && beforeDelay<=earlyGlideSourceDelayMs && beforeDelay-nextDelay>=earlyGlideMinDelayChangeMs){
            const auto outgoing=response(from.base,mod);
            // Let the warmed short response follow fresh edits while the long response fades out.
            if(groupDelayMs(outgoing,outgoing.frequency)>=(2000./3.)*fadeFrames/rate)
                glideSeconds=earlyGlideSeconds;
        }else if(settled && nextDelay<=maxSettledDelayMs && beforeDelay<=maxGlideSourceDelayMs && nextDelay<beforeDelay){
            glideSeconds=shortGlideSeconds;
        }
        if(glideSeconds>0.){
            destination.base.frequency=requested.frequency;
            destination.glideFrequency(rate,next.frequency,glideSeconds,glideSeconds);
        }
    }
}

void PhaseDispersion::frame(float& left,float& right) {frame(left,right,{});}

void PhaseDispersion::frame(float& left,float& right,const Offsets& mod) {
    offsets=mod;
    if(frequencyAge<=quietFrequencyFrames)++frequencyAge;
    const double mix=wet.getNextValue();
    if(mix==0.){
        if(started){
            for(auto& cascade:cascades){cascade.memory={};cascade.usedStages=0;}
            transitionFrame=-1;started=false;
            historyWrite=historyAvailable=replayRemaining=0;
        }
        return;
    }
    auto& from=cascades[(size_t)active];
    if(!started){
        from.base=requested;from.target(response(requested,mod),true);started=true;
    }else{
        mergeFrequencyRequest(mod);
        if(transitionFrame<0 && (from.base.frequency!=requested.frequency || from.base.amount!=requested.amount || from.base.pinch!=requested.pinch))
            startTransition(mod);
    }
    rememberInput(left,right);
    from.target(response(from.base,mod));
    double l=left,r=right;
    from.frame(l,r,rate);
    if(transitionFrame>=0){
        auto& to=cascades[(size_t)(1-active)];
        to.target(response(to.base,mod));
        double nextL=left,nextR=right;
        const bool aligned=feedIncoming(to,nextL,nextR);
        if(changingFrequency && aligned)
            frequencyFade.measure(l,r,nextL,nextR,fadeLowPassStep,fadePowerStep,transitionFrame<=warmFrames);
        if(transitionFrame>=warmFrames){
            jassert(aligned);
            const double t=(double)(transitionFrame-warmFrames)/(fadeFrames-1);
            if(changingFrequency)frequencyFade.mix(t,l,r,nextL,nextR);
            else{
                const double blend=t*t*(3.-2.*t);
                l=jmap(blend,l,nextL);r=jmap(blend,r,nextR);
            }
        }
        if(++transitionFrame==warmFrames+fadeFrames){active=1-active;transitionFrame=-1;}
    }
    left=(float)jmap(mix,(double)left,l);
    right=(float)jmap(mix,(double)right,r);
}

PhaseDispersion::Settings PhaseDispersion::targetSettings() const {
    return requested;
}

PhaseDispersion::Response PhaseDispersion::response() const {
    return response(requested,offsets);
}

PhaseDispersion::Response PhaseDispersion::response(double rate,const Settings& s) {
    return {rate,effectiveFrequency(rate,s.frequency),s.pinch,stageCount(s.amount)};
}

double PhaseDispersion::groupDelayMs(const Response& p,double hz) {
    // Differentiate the phase of the bilinear-transformed analog all-pass.
    const double warped=std::tan(pi*p.frequency/p.rate), t=std::tan(pi*hz/p.rate);
    const double ratio=t/warped, squared=ratio*ratio, damping=1./filterQ(p.pinch);
    const double real=1.-squared, imaginary=damping*ratio;
    return 1000.*p.stages*damping*(1.+squared)*(1.+t*t)/(p.rate*warped*(real*real+imaginary*imaginary));
}

double PhaseDispersion::delayHeight(double ms) {
    return jlimit(0.,1.,std::log1p(ms/delayFloorMs)/std::log1p(delayCeilingMs/delayFloorMs));
}

double PhaseDispersion::tail(const Settings& low,const Settings& high) const {
    int count=stageCount(high.amount);
    double loHz=low.frequency,hiHz=high.frequency,maxPinch=high.pinch;
    for(int i=0;i<(transitionFrame>=0?2:1);++i){
        const auto& cascade=cascades[(size_t)(i==0?active:1-active)];
        count=jmax(count,(int)std::ceil(cascade.stages.getCurrentValue()));
        loHz=jmin(loHz,cascade.frequency.getCurrentValue());
        hiHz=jmax(hiHz,cascade.frequency.getCurrentValue());
        maxPinch=jmax(maxPinch,cascade.pinch.getCurrentValue());
    }
    if(count==0)return 0.;
    const double q=filterQ(maxPinch);
    auto poleRadius=[&](double hz) {
        const double alpha=std::sin(2.*pi*effectiveFrequency(rate,hz)/rate)/(2.*q);
        return std::sqrt(jmax(0.,(1.-alpha)/(1.+alpha)));
    };
    const double radius=jmax(poleRadius(loHz),poleRadius(hiHz));
    // Repeated poles take longer to settle. Allow the cascade to ring out plus
    // enough decay for a quiet tail, including the slow end of modulation ranges.
    return radius>0.?(2.*count+10.+5.*std::sqrt(2.*count))/(-rate*std::log(radius)):2.*count/rate;
}

var PhaseDispersion::plot(const Response& p) {
    if(plotData.isObject() && sameResponse(p,lastPlot))return plotData;
    lastPlot=p;
    const double top=jmin(maxHz,p.rate*.499), span=std::log(top/minHz);
    constexpr int intervals=96;
    Array<var> values;
    values.ensureStorageAllocated(intervals+1);
    const int center=jlimit(1,intervals-1,roundToInt(intervals*std::log(p.frequency/minHz)/span));
    const bool inside=p.frequency>minHz && p.frequency<top;
    double peak=0.;
    for(int i=0;i<=intervals;++i){
        const double hz=inside && i==center?p.frequency:minHz*std::exp(span*i/intervals);
        const double delay=groupDelayMs(p,hz);
        values.add(delay);
        peak=jmax(peak,delay);
    }
    auto* data=new DynamicObject;
    data->setProperty("frequency",p.frequency);
    data->setProperty("maxHz",top);
    data->setProperty("centerIndex",inside?center:-1);
    data->setProperty("stages",p.stages);
    data->setProperty("pinch",p.pinch);
    data->setProperty("peakMs",peak);
    data->setProperty("delayFloorMs",delayFloorMs);
    data->setProperty("delayCeilingMs",delayCeilingMs);
    data->setProperty("values",values);
    plotData=var(data);
    return plotData;
}
}
