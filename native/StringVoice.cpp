#include "PatchModules.h"
#include "PatchScales.h"

namespace vstools {
namespace {
using namespace juce;

class Strings final : public PatchModule {
public:
    Strings(PatchModuleKind kind,double rate,const var& node)
        : PatchModule(kind,rate,node), slide(kind==PatchModuleKind::slide),
          state(std::make_unique<State>(rate)) {
        if(slide)return;
        for(int i=0;i<8;++i) {
            const auto suffix=std::to_string(i+1);
            strings[i]={&parameter("loomTune"+suffix),&parameter("loomDecay"+suffix),&parameter("loomStiff"+suffix),
                &parameter("loomPosition"+suffix),&parameter("loomColor"+suffix),&parameter("loomLevel"+suffix),
                &parameter("loomOn"+suffix)};
        }
    }

    ModuleFrame frame(const ModuleInput& input) override {
        auto& s=*state;
        if(input.hit(2)) strike(2,1.f);
        if(input.hit(0)) strike(0,1.f);
        if(input.hit(1)) playNext(s.patternStep==0);
        const bool running=automatic!=0 && !input.patched(1);
        if(running) {
            if(!s.running) {s.clock=0.;playNext(true);}
            else if((s.clock+=rate/sampleRate)>=1.) {s.clock-=1.;playNext();}
        }
        s.running=running;
        for(int i=0;i<8;++i) {
            if(input.hit(i+3)) pluck(i,1.f);
        }
        const double vibrato=slide?std::sin(s.vibrato*twoPi)*vibratoDepth*.56:0.;
        s.vibrato=std::fmod(s.vibrato+vibratoRate/sampleRate,1.);
        if((s.sample++&15)==0) prepareTuning(vibrato);
        ModuleFrame result;
        float bridge=0.f;
        for(int i=0;i<8;++i) {
            auto& v=s.strings[(size_t)i];
            v.period+=s.glide*(v.targetPeriod-v.period);
            v.wave=v.read(v.period);
            const float dispersed=v.allpass-v.wave*v.stiffness;
            v.allpass=v.wave+dispersed*v.stiffness;
            v.loss=v.filter(dispersed);
            v.bridge+=s.bridgeFilter*(v.loss-v.bridge);
            bridge+=v.bridge*.125f;
            v.energy=jmax(std::abs(v.wave),v.energy*s.meterRelease);
        }
        for(int i=0;i<8;++i) {
            auto& v=s.strings[(size_t)i];
            if(v.wait>0 && --v.wait==0) pluck(i,v.pendingVelocity);
            const bool held=input.high(0) || input.high(i+3);
            auto feedback=slide && v.block && !held ? v.blockedFeedback : v.feedback;
            if(v.burst>0) {
                // The pick briefly damps the old vibration during contact.
                // Otherwise the phase of the previous note can cancel a retrigger.
                const float contact=jmin(1.f,16.f*jmin(v.age,v.burst)/(v.age+v.burst));
                feedback*=1.f-.94f*contact;
            }
            const auto excitation=excite(v,held);
            // Listen near the bridge so a low note speaks before a full round trip.
            const double tap=jmax(2.,v.period*.08);
            float output=v.read(tap);
            if(slide) {
                output-=v.read(tap+v.pickupDelay)*(coil!=0?.72f:.95f);
                v.tone+=s.tone*(output-v.tone);
                output=v.tone;
                output=std::tanh(output*(1.f+3.f*(float)drive))/(1.f+(float)drive);
                v.swellEnvelope+=s.swell*(1.f-v.swellEnvelope);
                output*=v.swellEnvelope;
            } else {
                output-=v.read(tap+v.period*v.position)*.46f;
                v.tone+=s.body*(output-v.tone);
                output=jmap((float)body,output,1.7f*v.tone);
            }
            v.push(jlimit(-2.f,2.f,(v.loss+(bridge-v.bridge)*v.coupling)*feedback+excitation));
            v.level+=s.levelStep*(v.targetLevel-v.level);
            const float gain=(float)(s.gain*.41)*v.level;
            const float pan=(float)((i/7.*2.-1.)*width);
            const ModuleFrame::Stereo stereo {output*gain*std::sqrt(1.f-pan),output*gain*std::sqrt(1.f+pan)};
            result.audio[0].left+=stereo.left;result.audio[0].right+=stereo.right;
            auto& channel=result.audio[slide?1+(i%2):i+1];
            channel.left+=stereo.left;channel.right+=stereo.right;
        }
        result.audio[0].left=softLimit(result.audio[0].left);
        result.audio[0].right=softLimit(result.audio[0].right);
        return result;
    }

    void strike(int port,float velocity) override {
        if(port>=3 && port<11) {pluck(port-3,velocity);return;}
        if(port==1) {playNext(state->patternStep==0);return;}
        if(port==2) {state->patternStep=0;state->sequence=0;state->walk=0;state->clock=0.;return;}
        if(port!=0) return;
        const float strum=velocity*(slide?.86f:.72f);
        for(int i=0;i<8;++i) {
            auto& v=state->strings[(size_t)i];
            const int order=spread<0?7-i:i;
            const double gap=slide?.003:std::abs(spread)*.023;
            v.wait=(int)std::round(gap*order*sampleRate);
            v.pendingVelocity=strum;
            if(v.wait==0) pluck(i,strum);
        }
    }

    void midi(const MidiMessageMetadata& event) override {
        if(event.numBytes<1) return;
        const auto status=event.data[0]&0xf0;
        const auto channel=event.data[0]&0xf;
        auto& s=*state;
        if(event.numBytes>=3 && (status==0x90 || status==0x80)) {
            const int note=event.data[1];
            const bool on=status==0x90 && event.data[2]!=0;
            int choice=-1;
            for(int i=0;i<8;++i) {
                auto& v=s.strings[(size_t)i];
                if(v.note==note && v.channel==channel) {
                    if(!on) {v.held=false;v.block=slide;continue;}
                    if(!playable(i))continue;
                    choice=i;break;
                }
            }
            if(!on) return;
            if(choice<0) {
                float score=1.e6f;
                for(int i=0;i<8;++i) {
                    const auto& v=s.strings[(size_t)i];
                    if(!playable(i))continue;
                    const float rank=(v.held?100.f:0.f)+v.energy+std::abs((float)note-openNote(i))*.04f;
                    if(rank<score) {score=rank;choice=i;}
                }
            }
            if(choice<0)return;
            auto& v=s.strings[(size_t)choice];
            v.note=note;v.channel=channel;v.held=true;
            prepareTuning(0.);
            v.period=v.targetPeriod;
            pluck(choice,event.data[2]/127.f,false);
        } else if(event.numBytes>=3 && status==0xe0) {
            s.bend[(size_t)channel]=((event.data[1]+(event.data[2]<<7))-8192)*(2.f/8192.f);
        } else if(event.numBytes>=3 && status==0xb0 && (event.data[1]==120 || event.data[1]==123)) {
            for(auto& v:s.strings) if(v.channel==channel) {
                v.held=false;
                if(event.data[1]==120) v.clear();
            }
        }
    }

    ModuleReading reading() const override {
        ModuleReading view;
        view.mode=slide?(int)tuning:(int)std::lround(excitationShape);
        view.position=slide?(float)position:0.f;
        for(const auto& v:state->strings) {
            view.data[view.count++]=jlimit(0.f,1.f,v.energy*2.f);
            view.data[view.count++]=v.period>0?(float)(sampleRate/(v.period+v.phaseDelay)):0.f;
        }
        return view;
    }

    void inherit(PatchModule& old) override {state.swap(static_cast<Strings&>(old).state);}
    void reset() override {
        auto& s=*state;
        for(auto& v:s.strings) v.clear();
        s.clock=s.vibrato=0.;s.patternStep=s.sample=0;s.sequence=0;s.walk=0;s.bend.fill(0);
        s.running=false;s.random=0x987cf16u;s.patternRandom=0x23fd619u;
    }
    double tail() const override {return slide?20.:40.;}
    bool autonomous() const override {return true;}

private:
    static constexpr double twoPi=MathConstants<double>::twoPi;
    struct StringParameters {
        const double *tune=nullptr,*decay=nullptr,*stiffness=nullptr,*position=nullptr,*color=nullptr,*level=nullptr,*enabled=nullptr;
    };
    struct Voice {
        std::vector<float> buffer;
        uint32_t lastHit=0;
        int write=0, note=-1, channel=0, wait=0, burst=0, age=0, excitationHold=0;
        float loss=0,wave=0,tone=0,energy=0,feedback=.99f,previousNoise=0;
        float velocity=0,pendingVelocity=0,swellEnvelope=1,windPhase=0,windNoise=0,allpass=0,bridge=0;
        float stiffness=0,level=1,targetLevel=1,position=.24f,exciter=1;
        float ic1=0,ic2=0,a1=0,a2=0,a3=0,k=0,coupling=0,blockedFeedback=0;
        double period=0,targetPeriod=0,phaseDelay=0,pickupDelay=0;
        bool held=false, block=false;

        // A normalised state-variable bandpass has unity gain and zero phase at
        // the fundamental. Damp can now absorb overtones without shortening Decay.
        float filter(float x) {
            const float v3=x-ic2;
            const float v1=a1*ic1+a2*v3;
            const float v2=ic2+a2*ic1+a3*v3;
            ic1=2.f*v1-ic1;ic2=2.f*v2-ic2;
            return k*v1;
        }

        float read(double delay) const {
            const int size=(int)buffer.size();
            const double index=write-jlimit(1.,(double)size-3.,delay);
            const int base=(int)std::floor(index);
            const float x=(float)(index-base);
            const int i=base<0?base+size:base;
            const int next=i+1==size?0:i+1;
            const auto a=buffer[i==0?size-1:i-1],b=buffer[(size_t)i];
            const auto c=buffer[next],d=buffer[next+1==size?0:next+1];
            return b+.5f*x*(c-a+x*(2*a-5*b+4*c-d+x*(3*(b-c)+d-a)));
        }

        void push(float value) {
            buffer[(size_t)write]=value;
            if(++write==(int)buffer.size())write=0;
        }

        void clear() {
            std::fill(buffer.begin(),buffer.end(),0.f);
            write=channel=wait=burst=age=excitationHold=0;note=-1;
            loss=wave=tone=energy=velocity=previousNoise=windNoise=windPhase=allpass=bridge=0;
            ic1=ic2=pendingVelocity=0;level=targetLevel;lastHit=0;
            period=targetPeriod=0;held=block=false;swellEnvelope=1;
        }
    };
    struct State {
        explicit State(double rate) : meterRelease((float)std::exp(-16./rate)) {
            for(auto& v:strings) v.buffer.resize((size_t)std::ceil(rate/15.)+8);
        }
        std::array<Voice,8> strings;
        const float meterRelease;
        std::array<float,16> bend{};
        uint32_t random=0x987cf16u,patternRandom=0x23fd619u,sample=0,patternStep=0,sequence=0;
        int walk=0;
        bool running=false;
        double clock=0,vibrato=0,glide=1,gain=1;
        float bridgeFilter=1,levelStep=1,tone=1,body=1,swell=1;
    };

    static float noise(uint32_t& x) {
        x^=x<<13;x^=x>>17;x^=x<<5;
        return (float)(x>>8)*(1.f/8388608.f)-1.f;
    }

    static float softLimit(float x) {
        const auto magnitude=std::abs(x);
        return magnitude<.72f?x:std::copysign(.72f+.26f*std::tanh((magnitude-.72f)/.26f),x);
    }

    bool playable(int i) const {return slide || (*strings[i].enabled!=0. && *strings[i].level>0.);}

    float openNote(int i) const {
        constexpr int steel[][8]={{0,4,7,9,12,16,19,21},{0,2,4,7,9,12,16,19},{0,4,7,10,12,16,19,22},
            {0,4,7,10,14,16,19,24},{0,3,4,7,9,12,16,19},{0,7,12,16,19,24,28,31},
            {0,7,12,15,19,24,27,31},{0,7,12,16,19,24,28,31},{0,5,10,15,20,25,30,35},{0,0,0,0,0,0,0,0}};
        constexpr int wire[][8]={{0,7,12,19,24,31,36,43},{0,7,12,19,24,31,36,43},
            {0,12,12,24,24,36,36,48},{0,3,7,12,15,19,24,27},{0,4,7,12,16,19,24,28},
            {0,7,12,16,19,24,28,31}};
        if(slide) return (float)(steel[(size_t)tuning][i]+root);
        const int interval=tuning!=0?wire[(size_t)tuning][i]:scaleSemitones((int)scale,i);
        return (float)(root+octave*12+interval+*strings[i].tune);
    }

    void prepareTuning(double vibrato) {
        auto& s=*state;
        const auto cutoff=(slide?14500.:18000.)*std::exp2(-4.7*damp);
        s.bridgeFilter=(float)(1.-std::exp(-twoPi*1150./sampleRate));
        s.levelStep=(float)(1.-std::exp(-200./sampleRate));
        s.glide=slide?1.-std::exp(-1000./(sampleRate*glide)):0.42;
        s.gain=Decibels::decibelsToGain(outputDb);
        s.body=(float)(1.-std::exp(-twoPi*700./sampleRate));
        s.tone=(float)(1.-std::exp(-twoPi*tone/sampleRate));
        s.swell=(float)(1.-std::exp(-1./(sampleRate*(.002+swell*swell))));
        const double transpose=12.*pitchOctave+pitchCents/100.;
        for(int i=0;i<8;++i) {
            auto& v=s.strings[(size_t)i];
            const auto baseNote=(v.note>=0?v.note+s.bend[(size_t)v.channel]:openNote(i))+transpose;
            double note=baseNote;
            if(slide) note+=position+slant*(i/7.-.5)+vibrato;
            const auto frequency=jlimit(15.,sampleRate*.18,440.*std::exp2((note-69.)/12.));
            const auto actualCutoff=jmin(sampleRate*.42,jmax(cutoff,frequency*(3.+(1.-damp)*8.)));
            const double g=std::tan(.5*twoPi*frequency/sampleRate);
            const double high=std::tan(.5*twoPi*actualCutoff/sampleRate);
            v.k=(float)(high/g+g/high);
            v.a1=(float)(1./(1.+g*(g+v.k)));
            v.a2=(float)(g*v.a1);v.a3=(float)(g*v.a2);
            v.stiffness=slide?-.02f:(float)(-.39**strings[i].stiffness);
            v.phaseDelay=std::atan(g*(1.+v.stiffness)/(1.-v.stiffness))/(.5*twoPi*frequency/sampleRate);
            v.targetPeriod=sampleRate/frequency-v.phaseDelay;
            if(v.period==0.) v.period=v.targetPeriod;
            const auto ring=decay*(slide?1.:*strings[i].decay);
            v.feedback=(float)std::pow(.001,1./(ring*frequency));
            v.coupling=(float)(1.-std::exp(-2.*couple/frequency));
            if(slide) {
                v.blockedFeedback=v.feedback*(float)std::exp(-35.*block*block/frequency);
                // The magnetic pickup stays put as the bar shortens the string.
                v.pickupDelay=jmin(.48*v.period,pickup*sampleRate/(440.*std::exp2((baseNote-69.)/12.)));
            }
            v.targetLevel=slide?1.f:(float)(*strings[i].enabled**strings[i].level);
            v.position=slide?.24f:(float)*strings[i].position;
            v.exciter=slide?1.f:(float)jlimit(0.,3.,excitationShape+*strings[i].color);
        }
    }

    void pluck(int i,float velocity,bool open=true) {
        auto& s=*state;
        auto& v=s.strings[(size_t)i];
        if(!playable(i))return;
        const bool retune=open && !v.held && v.note>=0;
        if(retune)v.note=-1;
        if(v.period==0. || retune) prepareTuning(0.);
        if(retune && !slide)v.period=v.targetPeriod;
        v.wait=0;
        v.burst=jmax(5,(int)std::round(v.period+v.phaseDelay));
        v.excitationHold=v.exciter>1.?(int)(.42*sampleRate):0;
        v.age=0;v.velocity=velocity;v.previousNoise=0;v.lastHit=s.sample;
        if(slide) {
            // Hand blocking acts on previous, released notes. A strum is one gesture.
            for(auto& other:s.strings)
                if(!other.held && s.sample-other.lastHit>.035*sampleRate)other.block=true;
            v.swellEnvelope=1.f-(float)swell;
            v.block=false;
        }
    }

    float excite(Voice& v,bool gate) {
        if(!v.burst && (v.exciter<=1.f || (!v.held && !gate && !v.excitationHold)))return 0.f;
        const float n=noise(state->random);
        float hammer=0.f,plucked=0.f;
        if(v.burst>0) {
            // Launch one period of zero-mean displacement. The fundamental no
            // longer depends on the random sum of a handful of pick samples.
            const auto phase=(v.age+.5f)/(v.burst+v.age);
            const float hard=(float)pick*(.55f+.45f*v.velocity);
            const float width=jlimit(.06f,.46f,v.position*(1.48f-1.07f*hard));
            float p=phase+.5f*width;if(p>=1.f)p-=1.f;
            const float displacement=2.f*(p<width?p/width:(1.f-p)/(1.f-width))-1.f;
            const auto scrape=(n-v.previousNoise)*(.024f+.11f*hard)*(1.f-phase);
            plucked=.52f*displacement+scrape;
            hammer=.37f*std::sin((float)twoPi*phase)+.12f*hard*std::sin((float)(2.*twoPi)*phase)+.3f*scrape;
            v.previousNoise=n;
            --v.burst;++v.age;
        }
        if(slide)return plucked*v.velocity*(float)(.9+.3*dynamics);
        if(v.exciter<=1.f)return jmap(v.exciter,hammer,plucked)*v.velocity;
        const float pressure=(v.held || gate)?1.f:v.excitationHold/(float)(.42*sampleRate);
        if(v.excitationHold>0)--v.excitationHold;
        const float level=pressure*v.velocity;
        const float regulation=jlimit(0.f,1.f,(level*.55f-v.energy)*5.f);
        // Replenish the vibrating component in phase. A constant bow force
        // would push the waveguide towards a DC offset as the note settles.
        const auto bow=.58f*plucked*v.velocity+level*(regulation*.15f*std::tanh(4.f*v.loss)+.005f*n);
        v.windNoise+=(float)(35./sampleRate)*(n-v.windNoise);
        v.windPhase+=(float)(1./(v.period+v.phaseDelay));
        if(v.windPhase>=1.f)v.windPhase-=1.f;
        const float gust=jlimit(0.f,1.f,.5f+v.windNoise*12.f);
        const float phase=v.windPhase*(float)twoPi;
        const float wind=.13f*hammer*v.velocity+level*(.004f*n+.047f*regulation*
            jmap(gust,std::sin(phase*3.f),std::sin(phase*5.f)));
        return v.exciter<2.f?jmap(v.exciter-1.f,plucked*v.velocity,bow):jmap(v.exciter-2.f,bow,wind);
    }

    int registerStep(int program,bool odd) {
        auto& registerValue=state->sequence;
        auto rotate=[](unsigned v){return (v<<1)|(v>>3);};
        switch(program) {
            case 0: registerValue=odd?registerValue*5:registerValue+3;break;
            case 1: registerValue=odd?registerValue^7u:registerValue+3;break;
            case 2: registerValue=odd?registerValue+5:rotate(registerValue);break;
            case 3: registerValue=odd?rotate(registerValue):registerValue^9u;break;
            case 4: registerValue=odd?registerValue^(registerValue>>2):registerValue*3+1;break;
            case 5: registerValue=odd?rotate(registerValue):registerValue+1+(registerValue>>3);break;
        }
        registerValue&=15u;
        return (int)((registerValue^(registerValue>>3))%8);
    }

    void playNext(bool first=false) {
        auto& s=*state;
        const auto random=[&]{return noise(s.patternRandom);};
        const uint32_t step=s.patternStep++;
        if(density==0. || (!first && (random()+1.f)*.5f>density))return;
        constexpr int rollLengths[]={6,6,8,8,8,8,8,4};
        constexpr int rolls[][8]={{0,3,7,1,4,6},{7,3,0,6,4,1},{0,5,1,6,2,7,3,5},{0,5,1,6,2,6,3,7},
            {3,4,2,5,1,6,0,7},{0,1,2,3,4,5,6,7},{7,6,5,4,3,2,1,0},{0,7,1,6}};
        const int program=(int)pattern;
        int key=0;
        if(slide) {
            if(program<8)key=rolls[program][step%rollLengths[program]];
            else if(program==8)key=jlimit(0,7,(int)((random()+1.f)*4.f));
            else if(program==9){strike(0,.82f);return;}
            else key=registerStep(program-10,step%2!=0);
            if(program==7)pluck(7-key,.62f);
        } else {
            switch(program) {
                case 0: key=step%8;break;
                case 1: key=7-step%8;break;
                case 2: key=7-std::abs(7-(int)(step%14));break;
                case 3: key=std::abs(7-(int)(step%14));break;
                case 4: key=step%2?7-(step%8)/2:(step%8)/2;break;
                case 5: key=rolls[4][step%8];break;
                case 6: key=rolls[3][step%8];break;
                case 7: key=(step*3+step/2)%8;break;
                case 8: key=(step*3)%8;break;
                case 9: key=jlimit(0,7,(int)((random()+1.f)*4.f));break;
                case 10: s.walk=(s.walk+(random()<0?7:1))%8;key=s.walk;break;
                case 11: strike(0,.72f);return;
                default: key=registerStep(program-12,step%2!=0);break;
            }
        }
        if(first)for(int i=0;i<7 && !playable(key);++i)key=(key+1)%8;
        const auto accent=step%8==0?1.f:key<3?.87f:.63f;
        pluck(key,slide?jlimit(.26f,1.f,jmap((float)dynamics,.76f,accent)+random()*(float)dynamics*.12f):.75f);
    }

    const bool slide;
    const double& decay=parameter("stringDecay");
    const double& damp=parameter("stringDamp");
    const double& pick=parameter("stringPick");
    const double& couple=parameter("stringCouple");
    const double& width=parameter("stringWidth");
    const double& root=parameter("stringRoot");
    const double& pitchOctave=parameter("pitchOctave");
    const double& pitchCents=parameter("pitchCents");
    const double& outputDb=parameter("stringOutputDb");
    const double& scale=parameter("stringScale");
    const double& rate=parameter("stringRate");
    const double& density=parameter("stringDensity");
    const double& automatic=parameter("stringAuto");
    const double zero=0.;
    const double& body=slide?zero:parameter("loomBody");
    const double& excitationShape=slide?zero:parameter("loomExcite");
    const double& spread=slide?zero:parameter("loomSpread");
    const double& octave=slide?zero:parameter("loomOctave");
    const double& tuning=parameter(slide?"slideTuning":"loomTuning");
    const double& pattern=parameter(slide?"slideRoll":"loomPattern");
    const double& position=slide?parameter("slidePosition"):zero;
    const double& slant=slide?parameter("slideSlant"):zero;
    const double& glide=slide?parameter("slideGlideMs"):zero;
    const double& vibratoDepth=slide?parameter("slideVibrato"):zero;
    const double& vibratoRate=slide?parameter("slideVibratoRate"):zero;
    const double& block=slide?parameter("slideBlock"):zero;
    const double& swell=slide?parameter("slideSwell"):zero;
    const double& pickup=slide?parameter("slidePickup"):zero;
    const double& tone=slide?parameter("slideTone"):zero;
    const double& drive=slide?parameter("slideDrive"):zero;
    const double& dynamics=slide?parameter("slideDynamics"):zero;
    const double& coil=slide?parameter("slideCoil"):zero;
    std::array<StringParameters,8> strings{};
    std::unique_ptr<State> state;
};
}

std::unique_ptr<PatchModule> makeStringVoice(PatchModuleKind kind,double rate,const var& node) {
    return std::make_unique<Strings>(kind,rate,node);
}
}
