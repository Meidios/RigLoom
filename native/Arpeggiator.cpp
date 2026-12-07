#include "Modulation.h"
#include "PatchScales.h"
#include <numeric>

namespace vstools {
namespace {
using namespace juce;
enum Style { up, down, upDown, downUp, upAndDown, downAndUp, converge, diverge, conAndDiverge,
             pinkyUp, pinkyUpDown, thumbUp, thumbUpDown, playOrder, chord, randomNote, randomOther, randomOnce };
constexpr double divisions[]{1./32,1./24,1./16,1./12,1./8,1./6,3./16,1./4,1./3,3./8,1./2,2./3,
                             .75,1,4./3,1.5,2,8./3,3,4,8};
double retriggerBeats(int choice,double bar){
    constexpr double beats[]{.25,1./3,.5,2./3,1,2}, bars[]{1,2,3,4,6,8,16};
    return choice<6?beats[choice]:bars[choice-6]*bar;
}
int wrap(int i,int n){return (i%n+n)%n;}
int length(int style,int n){
    if(n<=1 || style==chord)return 1;
    switch(style){
        case upDown: case downUp: case pinkyUp: case thumbUp: case conAndDiverge:return 2*(n-1);
        case upAndDown: case downAndUp:return 2*n;
        case pinkyUpDown: case thumbUpDown:return n==2?2:4*(n-2);
        default:return n;
    }
}
// Return a rank in pitch order, or in the current play/shuffle order for those styles.
int rankAt(int style,int n,int i){
    if(n<=1 || style==chord)return 0;
    const auto climb=[](int k,int top){return top-std::abs(top-k);};
    const auto inward=[n](int k){return (k&1)?n-1-k/2:k/2;};
    switch(style){
        case down:return n-1-i;
        case upDown:return climb(i,n-1);
        case downUp:return n-1-climb(i,n-1);
        case upAndDown:return jmin(i,2*n-1-i);
        case downAndUp:return n-1-jmin(i,2*n-1-i);
        case converge:return inward(i);
        case diverge:return inward(n-1-i);
        case conAndDiverge:return inward(climb(i,n-1));
        case pinkyUp: case pinkyUpDown: case thumbUp: case thumbUpDown:{
            const bool pinky=style==pinkyUp || style==pinkyUpDown;
            const int walking=style==pinkyUp || style==thumbUp?i/2:climb(i/2,n-2);
            return pinky?((i&1)?n-1:walking):((i&1)?walking+1:0);
        }
        default:return i;
    }
}
int transpose(int note,int root,int scale,int amount){
    if(scale==11 || amount==0)return note+amount;
    const unsigned mask=patchScaleMasks[(size_t)scale];
    const int direction=amount<0?-1:1;
    for(int i=0;i<std::abs(amount);++i){
        do{note+=direction;}while(!(mask&(1u<<wrap(note-root,12))));
    }
    return note;
}
// 0% is straight, 60% retains the original 60:40 groove, 100% puts the offbeat on the last triplet.
double swingDelay(double beat,double grid,double amount){
    const double inPair=std::fmod(beat,2*grid);
    return amount*jmin(inPair,2*grid-inPair)/3.;
}

class Arpeggiator final : public PatchModule {
    struct Key {int channel,note,velocity;bool down;};
    struct Voice {int channel,note;int64 off;};
    static constexpr int capacity=16*128;
    struct State {
        std::array<Key,capacity> keys;
        std::array<int,capacity> order;
        std::array<Voice,capacity> voices;
        std::array<bool,16> sustain{};
        int keyCount=0,voiceCount=0,style=-1,highlight=-1,lastVelocity=0;
        int64 now=0,nextOff=INT64_MAX,velocityStart=0,step=0;
        double phase=1,stretch=1,patternBeat=0,delay=0,localBeat=0,previousBeat=0;
        bool dirty=true,wasPlaying=false,wasBypassed=false,held=false,flush=false;
        juce::Random rng{0x41c64e6d};
    };
    std::unique_ptr<State> state=std::make_unique<State>();
    const double &style=parameter("arpStyle"),&hold=parameter("arpHold"),&offset=parameter("arpOffset"),
        &groove=parameter("arpGroove"),&swing=parameter("arpSwing"),&sync=parameter("arpSync"),
        &rate=parameter("arpRate"),&timeMs=parameter("arpTime"),
        &distance=parameter("arpDistance"),&degrees=parameter("arpDegrees"),&steps=parameter("arpSteps"),
        &gate=parameter("arpGate"),&retrigger=parameter("arpRetrigger"),&interval=parameter("arpInterval"),
        &repeats=parameter("arpRepeats"),&velocity=parameter("arpVelocity"),&decay=parameter("arpDecay"),
        &target=parameter("arpTarget"),&velocityRetrigger=parameter("arpVelRetrig"),
        &root=parameter("arpRoot"),&scale=parameter("arpScale");
public:
    Arpeggiator(double sampleRate,const var& definition):PatchModule(PatchModuleKind::arpeggiator,sampleRate,definition){}
    ModuleFrame frame(const ModuleInput&) override{return {};}
    void inherit(PatchModule& previous) override{state.swap(static_cast<Arpeggiator&>(previous).state);}
    void reset() override{
        auto& s=*state;
        s.flush=true;s.keyCount=0;s.dirty=true;s.highlight=-1;
        s.wasPlaying=false;s.localBeat=0;
    }
    void processMidiSample(MidiBufferIterator& it,MidiBufferIterator end,MidiBuffer& out,
                           int at,const ModClock& clock,bool bypass,bool restart) override{
        auto& s=*state;
        const double increment=clock.bpm/(60.*sampleRate);
        const double beat=clock.hostBeat && clock.playing?clock.beat+at*increment:s.localBeat;
        const bool stop=s.wasPlaying && !clock.playing;
        if(stop || s.flush || restart || bypass!=s.wasBypassed){
            release(out,at,0);
            if(stop || s.flush){
                for(int c=0;c<16;++c)if(std::exchange(s.sustain[c],false))
                    out.addEvent(MidiMessage::controllerEvent(c+1,64,0),at);
                s.keyCount=0;s.dirty=true;s.flush=false;
            }
            if(bypass!=s.wasBypassed){
                removeLatched();
                for(int i=0;bypass && i<s.keyCount;++i){
                    const auto& k=s.keys[i];
                    sound(out,at,k.channel,k.note,k.velocity,INT64_MAX);
                }
                s.wasBypassed=bypass;
                start(true);
            }
        }
        if(s.held && !hold)removeLatched();
        s.held=hold!=0;
        const bool empty=s.keyCount==0;
        bool hit=false;
        while(it!=end && (*it).samplePosition<=at){
            const auto e=*it++;
            const int status=e.data[0]&0xf0,channel=(e.data[0]&15)+1;
            if(e.numBytes==3 && (status==0x90 || status==0x80) && e.data[1]<128 && e.data[2]<128){
                const int note=e.data[1],v=status==0x90?e.data[2]:0;
                hit|=key(channel,note,v,!bypass && s.held);
                if(bypass){
                    if(v)sound(out,at,channel,note,v,INT64_MAX);
                    else {forget(channel,note);out.addEvent(e.data,e.numBytes,at);}
                }
            }else{
                const bool panic=e.numBytes==1 && e.data[0]==0xff;
                if(e.numBytes==3 && status==0xb0){
                    if(e.data[1]==64)s.sustain[channel-1]=e.data[2]>=64;
                    if(e.data[1]==121)s.sustain[channel-1]=false;
                }
                if(panic)s.sustain.fill(false);
                if(panic || (e.numBytes==3 && status==0xb0 && (e.data[1]==120 || e.data[1]==123))){
                    release(out,at,panic?0:channel);
                    erase([&](const Key& k){return panic || k.channel==channel;});
                }
                out.addEvent(e.data,e.numBytes,at);
            }
        }
        if(s.now>=s.nextOff)release(out,at,-1);
        if(!bypass && s.keyCount){
            if(s.dirty || s.style!=(int)style)reorder();
            const double span=retriggerBeats((int)interval,clock.beatsPerBar);
            const bool boundary=retrigger==2 && (std::floor((beat+1.e-9)/span)!=std::floor((s.previousBeat+1.e-9)/span)
                || (clock.playing && !s.wasPlaying));
            if(empty || (hit && retrigger==1) || boundary)start(empty);
            const double beats=sync?divisions[(int)rate]:timeMs*clock.bpm/60000.;
            if(s.phase>=s.stretch-1.e-9){
                s.phase-=s.stretch;
                // Subtract the delay actually used for this onset. Changing Swing mid-pair
                // must not displace the next downbeat, even when the rate is finer than the grid.
                const double next=groove?swingDelay(s.patternBeat+beats,1./(1<<(int)groove),swing):0.;
                const double change=jlimit(-beats/3.,beats/3.,next-s.delay);
                s.stretch=1.+change/beats;
                s.delay+=change;
                tick(out,at,beats/increment);
                s.patternBeat+=beats;
            }
            s.phase+=increment/beats;
        }else if(!bypass){
            if(s.voiceCount)release(out,at,0);
            s.highlight=-1;
        }
        s.wasPlaying=clock.playing;s.previousBeat=beat;s.localBeat=beat+increment;
        ++s.now;
    }

    ModuleReading reading() const override{
        const auto& s=*state;
        ModuleReading r;
        const bool playing=s.keyCount && !s.dirty && !s.wasBypassed && s.style==(int)style;
        const int n=playing?s.keyCount:4;
        const int size=length((int)style,n);
        r.count=jmin(64,style==chord?n:size);
        r.position=playing?s.highlight:-1;
        r.level=playing?s.lastVelocity/127.f:0;
        r.mode=style==chord?1:0;
        for(int i=0;i<r.count;++i){
            int rank=style==chord?i:rankAt((int)style,n,wrap(i+(int)offset,size));
            if(!playing && style>=playOrder && style!=chord){
                constexpr int preview[]{1,3,0,2};
                rank=preview[rank];
            }
            r.data[i]=(float)(playing?s.keys[s.order[rank]].note:rank);
        }
        return r;
    }
private:
    template<class Predicate> void erase(Predicate remove){
        auto& s=*state;
        const int n=(int)(std::remove_if(s.keys.begin(),s.keys.begin()+s.keyCount,remove)-s.keys.begin());
        s.dirty|=n!=s.keyCount;s.keyCount=n;
    }
    void removeLatched(){erase([](const Key& k){return !k.down;});}
    bool key(int channel,int note,int v,bool latch){
        auto& s=*state;
        if(v && latch && s.keyCount && std::none_of(s.keys.begin(),s.keys.begin()+s.keyCount,[](const Key& k){return k.down;})){
            s.keyCount=0;start(true);
        }
        for(int i=0;i<s.keyCount;++i)if(s.keys[i].channel==channel && s.keys[i].note==note){
            if(!v && latch){s.keys[i].down=false;return false;}
            const bool toggle=latch && !s.keys[i].down;
            std::move(s.keys.begin()+i+1,s.keys.begin()+s.keyCount,s.keys.begin()+i);
            --s.keyCount;s.dirty=true;
            if(toggle)return false;
            break;
        }
        if(v){s.keys[s.keyCount++]={channel,note,v,true};s.dirty=true;}
        return v!=0;
    }
    void shuffle(){
        auto& s=*state;
        for(int i=s.keyCount-1;i>0;--i)std::swap(s.order[i],s.order[s.rng.nextInt(i+1)]);
    }
    void reorder(){
        auto& s=*state;
        s.style=(int)style;s.dirty=false;
        std::iota(s.order.begin(),s.order.begin()+s.keyCount,0);
        if(style>=randomOther)shuffle();
        else if(style!=playOrder)std::sort(s.order.begin(),s.order.begin()+s.keyCount,[&](int a,int b){
            return std::tie(s.keys[a].note,a)<std::tie(s.keys[b].note,b);
        });
    }
    void start(bool first){
        auto& s=*state;
        s.phase=s.stretch=1;s.step=0;s.patternBeat=s.delay=0;s.highlight=-1;
        if(first || velocityRetrigger)s.velocityStart=s.now;
    }
    void tick(MidiBuffer& out,int at,double samples){
        auto& s=*state;
        const int count=length(s.style,s.keyCount),index=(int)(s.step%count);
        const int64 cycle=s.step/count;
        if(repeats>0 && cycle>=(int)repeats*((int)steps+1)){s.highlight=-1;return;}
        const int shift=(int)(cycle%((int)steps+1))*(int)(scale==11?distance:degrees);
        if(style==randomOther && !index && s.step && s.keyCount>1){
            const int first=wrap((int)offset,count),last=s.order[wrap(first-1,count)];
            shuffle();
            if(s.order[first]==last)std::swap(s.order[first],s.order[(first+1)%count]);
        }
        const int rank=style==randomNote?s.rng.nextInt(count):rankAt(s.style,s.keyCount,wrap(index+(int)offset,count));
        s.highlight=style==randomNote?wrap(rank-(int)offset,count):index;
        const double mix=velocity?jmin(1.,(s.now-s.velocityStart)*1000./(sampleRate*decay)):0.;
        const auto off=s.now+jmax<int64>(1,std::llround(samples*gate));
        for(int j=0;j<(style==chord?s.keyCount:1);++j){
            const auto& k=s.keys[s.order[style==chord?j:rank]];
            const int note=transpose(k.note,(int)root,(int)scale,shift);
            s.lastVelocity=roundToInt(k.velocity+(target-k.velocity)*mix);
            if(isPositiveAndBelow(note,128) && s.lastVelocity>0)sound(out,at,k.channel,note,s.lastVelocity,off);
        }
        ++s.step;
    }
    bool forget(int channel,int note){
        auto& s=*state;
        for(int i=0;i<s.voiceCount;++i)if(s.voices[i].channel==channel && s.voices[i].note==note){
            s.voices[i]=s.voices[--s.voiceCount];return true;
        }
        return false;
    }
    void sound(MidiBuffer& out,int at,int channel,int note,int v,int64 off){
        auto& s=*state;
        if(forget(channel,note))out.addEvent(MidiMessage::noteOff(channel,note),at);
        out.addEvent(MidiMessage::noteOn(channel,note,(uint8)v),at);
        s.voices[s.voiceCount++]={channel,note,off};
        s.nextOff=jmin(s.nextOff,off);
    }
    // -1 expires scheduled releases, 0 flushes the device, 1..16 flush one channel.
    void release(MidiBuffer& out,int at,int channel){
        auto& s=*state;
        s.nextOff=INT64_MAX;
        for(int i=s.voiceCount;i-->0;){
            const auto& v=s.voices[i];
            if(!channel || channel==v.channel || (channel<0 && v.off<=s.now)){
                out.addEvent(MidiMessage::noteOff(v.channel,v.note),at);
                s.voices[i]=s.voices[--s.voiceCount];
            }else s.nextOff=jmin(s.nextOff,v.off);
        }
    }
};
}

std::unique_ptr<PatchModule> makeArpeggiator(double rate,const juce::var& node){
    return std::make_unique<Arpeggiator>(rate,node);
}
}
