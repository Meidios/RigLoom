#include "PatchModules.h"
#include <juce_dsp/juce_dsp.h>

namespace vstools {
namespace {
using Stereo = ModuleFrame::Stereo;
using Delay = juce::dsp::DelayLine<float,juce::dsp::DelayLineInterpolationTypes::Linear>;
constexpr float tau=juce::MathConstants<float>::twoPi;
constexpr std::array<float,8> tankTimes{.0297f,.0371f,.0427f,.0533f,.0617f,.0733f,.0839f,.0971f};
constexpr std::array<float,4> pitchRatios{2.f,1.5f,3.f,.5f};

struct Chime {
    struct Partial { float sine=0, cosine=0, sinStep=0, cosStep=1, decay=0; };
    std::array<Partial,5> partials{};
    float pan=.5f, amplitude=0;

    void start(float hz,float velocity,float position,double rate){
        constexpr float ratios[]{1.f,2.01f,2.93f,4.16f,6.72f};
        constexpr float levels[]{.58f,.32f,.19f,.09f,.045f};
        pan=position;amplitude=velocity;
        for(size_t i=0;i<partials.size();++i){
            const auto frequency=hz*ratios[i];
            const auto step=tau*frequency/(float)rate;
            const auto decay=(float)std::exp(-1./(rate*(.13+1.3/(2.*i+1))));
            partials[i]={0,frequency<rate*.46?levels[i]*velocity:0,
                std::sin(step)*decay,std::cos(step)*decay,decay};
        }
    }
    Stereo next(){
        if(amplitude<.00001f)return {};
        float out=0;
        for(auto& p:partials){
            const auto sine=p.sine*p.cosStep+p.cosine*p.sinStep;
            p.cosine=p.cosine*p.cosStep-p.sine*p.sinStep;
            p.sine=sine;out+=sine;
        }
        amplitude*=partials[0].decay;
        return {out*(1.f-pan),out*pan};
    }
};

struct AmetistaState {
    std::array<Delay,8> tank;
    Delay predelay, shift;
    std::array<float,8> lowpass{}, length{}, feedback{}, motion{};
    std::array<Chime,8> chimes{};
    int control=0, voice=0, period=0, lastPeriod=0, stable=0, lastNote=-1, cooldown=0;
    float freeze=0, mix=0, size=.55f, pre=0, width=0, color=0, shimmer=0, density=0;
    float swell=0, lfo=0, shiftPhase=0, pitchFilter=0, removedDC=0, level=0;
    uint32_t random=0x83300919u;
    std::array<float,48> meter{};
    int meterCursor=0;

    explicit AmetistaState(double rate){
        auto prepare=[rate](Delay& delay,double seconds,int channels){
            delay.setMaximumDelayInSamples((int)std::ceil(seconds*rate)+8);
            delay.prepare({rate,1,(juce::uint32)channels});
        };
        for(auto& delay:tank)prepare(delay,.22,1);
        prepare(predelay,.52,2);prepare(shift,.065,1);
    }
};

class Ametista final : public PatchModule {
public:
    Ametista(double rate,const juce::var& model)
        : PatchModule(PatchModuleKind::ametista,rate,model), state(std::make_unique<AmetistaState>(rate)),
          freeze(parameter("amFreeze")),mix(parameter("amMix")),size(parameter("amSize")),
          pre(parameter("amPreDelay")),shimmer(parameter("amShimmer")),density(parameter("amDensity")),
          width(parameter("amWidth")),chimeAmount(parameter("amChimes")),chimeLevel(parameter("amChimeLevel")),
          interval(parameter("amInterval")),dawn(parameter("amSwell")),
          preSamples((float)rate*.001f), freezeStep(1.f/(float)(rate*.12)),
          shiftLength((float)(rate*.052)), tuningPole(1.f-std::exp(-tau*850.f/(float)rate)) {
        reset();
    }
    void reset() override {
        auto& s=*state;
        for(auto& delay:s.tank)delay.reset();
        s.predelay.reset();s.shift.reset();
        s.lowpass.fill(0);s.chimes.fill({});s.meter.fill(0);
        s.control=0;s.voice=0;s.period=0;s.lastPeriod=0;s.stable=0;s.lastNote=-1;s.cooldown=0;
        s.freeze=0;s.mix=(float)mix;s.size=(float)size;s.pre=(float)pre*preSamples;
        s.width=(float)width;s.density=(float)density;s.shimmer=(float)shimmer;
        s.swell=0;s.lfo=0;s.shiftPhase=0;s.pitchFilter=0;s.removedDC=0;s.level=0;
        s.meterCursor=0;s.random=0x83300919u;
    }
    void inherit(PatchModule& previous) override { state.swap(static_cast<Ametista&>(previous).state); }
    double tail() const override { return parameter("amFreeze")>.5 || state->freeze>.99f?120.:parameter("amDecay")+1.; }
    void midi(const juce::MidiMessageMetadata& event) override {
        if(event.numBytes<3 || (event.data[0]&0xf0)!=0x90 || event.data[2]==0)return;
        strikeChime((float)juce::MidiMessage::getMidiNoteInHertz(event.data[1]),event.data[2]/127.f);
        state->cooldown=(int)(sampleRate*.15);
    }
    ModuleReading reading() const override {
        ModuleReading plot;
        plot.count=(int)state->meter.size();plot.mode=(int)parameter("amInterval");
        plot.level=state->level;plot.position=state->freeze;
        for(int i=0;i<plot.count;++i)plot.data[i]=state->meter[(state->meterCursor+i)%plot.count];
        return plot;
    }
    ModuleFrame frame(const ModuleInput& input) override {
        auto& s=*state;
        const float target=freeze>.5 || input.high(0) || input.hit(0)?1.f:0.f;
        s.freeze+=juce::jlimit(-freezeStep,freezeStep,target-s.freeze);
        s.mix+=.002f*((float)mix-s.mix);
        s.pre+=.001f*((float)pre*preSamples-s.pre);
        const float mono=.5f*(input.left+input.right);
        detectNote(mono);
        Stereo bells;
        for(auto& voice:s.chimes){
            const auto audible=voice.next();
            bells.left+=audible.left;bells.right+=audible.right;
        }
        bells.left*=(float)chimeLevel;bells.right*=(float)chimeLevel;
        if(s.control==0)updateTank();
        s.predelay.pushSample(0,input.left);s.predelay.pushSample(1,input.right);
        const auto preL=s.predelay.popSample(0,s.pre),preR=s.predelay.popSample(1,s.pre);
        const auto wet=processTank(preL+bells.left,preR+bells.right);
        const float dryMix=std::min(1.f,2.f-2.f*s.mix),wetMix=std::min(1.f,2.f*s.mix);
        ModuleFrame result;
        result.audio[0]={input.left*dryMix+(wet.left+bells.left)*wetMix,
                         input.right*dryMix+(wet.right+bells.right)*wetMix};
        s.level=std::max(s.level*.9996f,std::max(std::abs(wet.left),std::abs(wet.right)));
        if(s.control==0){
            s.meter[s.meterCursor]=.5f*(wet.left+wet.right);
            s.meterCursor=(s.meterCursor+1)%(int)s.meter.size();
        }
        s.control=(s.control+1)%32;
        return result;
    }

private:
    float random() {
        auto& value=state->random;
        value^=value<<13;value^=value>>17;value^=value<<5;
        return (float)(value>>8)/16777216.f;
    }
    void strikeChime(float hz,float strength) {
        auto& s=*state;
        if(random()>chimeAmount || chimeAmount<=0.)return;
        const auto registerShift=(int)parameter("amOctave")-1;
        const float position=.5f+(random()-.5f)*(float)parameter("amChimeSpread");
        s.chimes[s.voice].start(std::ldexp(hz,registerShift),strength,position,sampleRate);
        s.voice=(s.voice+1)%(int)s.chimes.size();
    }
    void detectNote(float input) {
        auto& s=*state;
        if(s.cooldown>0)--s.cooldown;
        const float old=s.pitchFilter;
        s.pitchFilter+=tuningPole*(input-s.pitchFilter);
        if(s.period<(int)(sampleRate*.08))++s.period;
        if(std::abs(s.pitchFilter)<.003f && s.period>(int)(sampleRate*.055))s.lastNote=-1;
        if(old>=0.f || s.pitchFilter<0.f)return;
        const int period=std::exchange(s.period,0);
        if(period<sampleRate/1400. || period>sampleRate/42.){s.stable=0;return;}
        s.stable=std::abs(period-s.lastPeriod)<.06f*period?std::min(4,s.stable+1):0;
        s.lastPeriod=period;
        if(s.stable<3 || s.cooldown>0 || std::abs(input)<.005f)return;
        const auto note=juce::roundToInt(69.+12.*std::log2(sampleRate/(440.*period)));
        if(note==s.lastNote)return;
        s.lastNote=note;s.cooldown=(int)(sampleRate*.16);
        strikeChime((float)juce::MidiMessage::getMidiNoteInHertz(note),.8f);
    }
    void updateTank(){
        auto& s=*state;
        s.size+=.02f*((float)size-s.size);
        s.width+=.02f*((float)width-s.width);
        s.shimmer+=.02f*((float)shimmer-s.shimmer);
        s.density+=.02f*((float)density-s.density);
        const auto brightness=(float)parameter("amTone");
        s.color=1.f-std::exp(-tau*(750.f+14000.f*brightness*brightness)/(float)sampleRate);
        const auto decay=(float)parameter("amDecay"),motion=(float)parameter("amMotion");
        s.lfo+=tau*32.f*(.14f+1.1f*motion)/(float)sampleRate;
        if(s.lfo>tau)s.lfo-=tau;
        for(size_t i=0;i<tankTimes.size();++i){
            const float seconds=tankTimes[i]*(.55f+1.4f*s.size);
            s.length[i]=seconds*(float)sampleRate;
            s.feedback[i]=std::pow(.001f,seconds/decay);
            s.motion[i]=std::sin(s.lfo+(float)i*1.91f)*(1.f-s.freeze)*motion*(.8f+4.f*s.width);
        }
    }
    Stereo processTank(float left,float right) {
        auto& s=*state;
        std::array<float,8> taps;
        for(size_t i=0;i<taps.size();++i){
            const float sample=s.tank[i].popSample(0,s.length[i]+s.motion[i]);
            s.lowpass[i]+=s.color*(sample-s.lowpass[i]);
            taps[i]=juce::jmap(s.freeze,s.lowpass[i],sample);
        }
        const float a=.5f*(taps[0]+taps[2]-taps[5]+taps[7]);
        const float b=.5f*(taps[1]+taps[3]-taps[4]+taps[6]);
        const float center=.5f*(a+b);
        s.removedDC+=.001f*(center-s.removedDC);
        s.shift.pushSample(0,center-s.removedDC);
        const auto ratio=pitchRatios[(int)interval];
        s.shiftPhase+=(1.f-ratio)/shiftLength;
        s.shiftPhase-=std::floor(s.shiftPhase);
        const float other=s.shiftPhase<.5f?s.shiftPhase+.5f:s.shiftPhase-.5f;
        const float fade=.5f-.5f*std::cos(tau*s.shiftPhase);
        const auto otherTap=s.shift.popSample(0,4.f+other*shiftLength,false);
        const auto primaryTap=s.shift.popSample(0,4.f+s.shiftPhase*shiftLength);
        const float shifted=juce::jmap(fade,otherTap,primaryTap);
        // Orthogonal feedback preserves energy during Crystallize. Mist blends local and diffuse paths.
        for(size_t stride=1;stride<taps.size();stride*=2){
            for(size_t group=0;group<taps.size();group+=2*stride){
                for(size_t i=group;i<group+stride;++i){
                    const auto x=taps[i],y=taps[i+stride];
                    taps[i]=x+y;taps[i+stride]=x-y;
                }
            }
        }
        for(size_t i=0;i<taps.size();++i){
            const float injection=i%2==0?left:right;
            const float refeed=juce::jmap(s.freeze,s.feedback[i]*(1.f-.32f*s.shimmer),1.f);
            constexpr float orthogonal=.35355339f;
            const auto diffuse=taps[i]*orthogonal;
            const float local=juce::jmap(juce::jmap(s.freeze,.3f+.7f*s.density,1.f),s.lowpass[i],diffuse);
            const float excitation=(i&2?-.24f:.24f)*injection+(i&1?-.25f:.25f)*s.shimmer*shifted;
            const float loop=local*refeed+(1.f-s.freeze)*excitation;
            s.tank[i].pushSample(0,juce::jlimit(-4.f,4.f,loop));
        }
        const float envelope=std::min(1.f,8.f*std::abs(center));
        s.swell+=(envelope-s.swell)*(envelope>s.swell?.0002f:.001f);
        const float bloom=juce::jmap((float)dawn,1.f,.18f+.82f*s.swell);
        return {juce::jmap(.65f+.35f*s.width,center,a)*bloom,
                juce::jmap(.65f+.35f*s.width,center,b)*bloom};
    }
    std::unique_ptr<AmetistaState> state;
    const double &freeze,&mix,&size,&pre,&shimmer,&density,&width,&chimeAmount,&chimeLevel,&interval,&dawn;
    const float preSamples,freezeStep,shiftLength,tuningPole;
};
}

std::unique_ptr<PatchModule> makeAmetista(double rate,const juce::var& node) {
    return std::make_unique<Ametista>(rate,node);
}
}
