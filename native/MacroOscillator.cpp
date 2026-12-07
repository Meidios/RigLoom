#include "MacroOscillator.h"
#include <juce_dsp/juce_dsp.h>
#include "plaits/dsp/voice.h"
#include "stmlib/utils/random.h"
#include <cstddef>
#include <new>

namespace vstools {
using namespace juce;

namespace {
constexpr int blockSize=(int)plaits::kBlockSize;
const double sourceRate=plaits::kCorrectedSampleRate;
constexpr uint32_t initialSeed=0x21;

float fromDac(short sample) {
    // The DAC conversion in Voice adds one count even for exact silence.
    return jmax(-32768,int(sample)-1)*(1.f/32768.f);
}
}

struct MacroOscillator::Core {
    struct Key {uint64_t order=0;float velocity=0.f;bool down=false;};
    explicit Core(double rate)
        : ratio(sourceRate/rate), needed(jmax(1,(int)std::ceil(ratio))),
          peakDecay((float)std::exp(-1./(.08*rate))) {
        for(auto& channel:queue)channel.resize((size_t)needed+blockSize);
        if(ratio>1.){
            auto coefficients=dsp::FilterDesign<double>::designIIRLowpassHighOrderButterworthMethod(.45*rate,sourceRate,8);
            filters=coefficients.size();
            for(auto& channel:lowPass)for(int i=0;i<filters;++i){
                channel[(size_t)i].coefficients=coefficients[i];
                channel[(size_t)i].reset();
            }
        }
        gain.reset(rate,.004);
    }
    ~Core(){if(voice)voice->~Voice();}

    void reset(float outputGain){
        // Firmware creates Voice in zeroed static storage. Restore that initial
        // state in place so Reset on the audio thread never allocates memory.
        if(voice)voice->~Voice();
        voiceStorage.fill(std::byte{});
        voice=new(voiceStorage.data()) plaits::Voice;
        scratch.fill(std::byte{});
        const auto oldSeed=stmlib::Random::state();
        stmlib::Random::Seed(initialSeed);
        stmlib::BufferAllocator allocator(scratch.data(),scratch.size());
        voice->Init(&allocator);
        seed=stmlib::Random::state();
        stmlib::Random::Seed(oldSeed);
        for(auto& src:interpolators)src.reset();
        for(auto& channel:lowPass)for(int i=0;i<filters;++i)channel[(size_t)i].reset();
        keys.fill({});pedals.fill(false);bends.fill(0.);
        order=0;active=-1;lastKey=-1;start=end=0;
        strikePending=sentHigh=externalHigh=hasPlayed=false;
        lastVelocity=1.f;peaks={};note=0.;
        gain.setCurrentAndTargetValue(outputGain);
    }

    alignas(plaits::Voice) std::array<std::byte,sizeof(plaits::Voice)> voiceStorage;
    alignas(std::max_align_t) std::array<std::byte,16384> scratch;
    plaits::Voice* voice=nullptr;
    uint32_t seed=initialSeed;
    double ratio, note=0.;
    int needed, filters=0, start=0, end=0;
    std::array<std::vector<float>,2> queue;
    std::array<Interpolators::WindowedSinc,2> interpolators;
    std::array<std::array<dsp::IIR::Filter<double>,4>,2> lowPass;
    std::array<Key,16*128> keys{};
    std::array<bool,16> pedals{};
    std::array<double,16> bends{};
    uint64_t order=0;
    int active=-1,lastKey=-1;
    bool strikePending=false,sentHigh=false,externalHigh=false,externalBlocked=false,hasPlayed=false;
    float lastVelocity=1.f,peakDecay;
    Frame peaks;
    SmoothedValue<float> gain;
};

const StringArray& MacroOscillator::modelNames(){
    // Firmware voice order, including the eight models added in v1.2.
    static const StringArray models{"Analog VCF","Phase Distortion","6-Op FM I","6-Op FM II","6-Op FM III",
        "Wave Terrain","String Machine","Chiptune","Virtual Analog","Waveshaping","2-Op FM","Formant Grain",
        "Additive","Wavetable","Chords","Speech","Granular Cloud","Clocked Noise","Particle Noise",
        "Inharmonic String","Modal Resonator","Kick","Snare","Hi-Hat"};
    return models;
}
const StringArray& MacroOscillator::modeIds(){
    static const StringArray ids{"gate","strike","drone"};
    return ids;
}
static_assert(MacroOscillator::modelCount==plaits::kMaxEngines);

MacroOscillator::MacroOscillator(double sampleRate,const Settings& initial)
    :settings(initial),baseModel(initial.model),rate(sampleRate),core(std::make_unique<Core>(sampleRate)){
    reset();
}
MacroOscillator::~MacroOscillator()=default;

void MacroOscillator::inherit(MacroOscillator& previous){
    core.swap(previous.core);
    core->gain.setTargetValue(Decibels::decibelsToGain((float)settings.outputDb,-60.f));
}
void MacroOscillator::reset(){
    core->externalBlocked|=core->externalHigh;
    core->reset(Decibels::decibelsToGain((float)settings.outputDb,-60.f));
}

void MacroOscillator::setBaseModel(int value){settings.model=baseModel=value;}
void MacroOscillator::setParameter(std::string_view key,double value){
    if(key=="macroModel")settings.model=(int)value;
    else if(key=="macroTune")settings.tune=value;
    else if(key=="rootNote")settings.rootNote=(int)value;
    else if(key=="harmonics")settings.harmonics=value;
    else if(key=="timbre")settings.timbre=value;
    else if(key=="morph")settings.morph=value;
    else if(key=="macroLevel")settings.level=value;
    else if(key=="macroDecay")settings.decay=value;
    else if(key=="lpgColour")settings.colour=value;
    else if(key=="pitchEnvelope")settings.pitchEnvelope=value;
    else if(key=="timbreEnvelope")settings.timbreEnvelope=value;
    else if(key=="morphEnvelope")settings.morphEnvelope=value;
    else if(key=="outputDb"){
        settings.outputDb=value;
        core->gain.setTargetValue(Decibels::decibelsToGain((float)value,-60.f));
    }else settings.pitch.set(key,value);
}

void MacroOscillator::resumeNote(){
    auto& r=*core;
    r.active=-1;
    uint64_t order=0;
    for(size_t i=0;i<r.keys.size();++i)if(r.keys[i].order>order){r.active=(int)i;order=r.keys[i].order;}
    if(r.active>=0){r.lastKey=r.active;r.lastVelocity=r.keys[(size_t)r.active].velocity;}
}
void MacroOscillator::releaseChannel(int channel,bool allNotes,bool immediate){
    auto& r=*core;
    for(int i=channel*128;i<(channel+1)*128;++i){
        auto& key=r.keys[(size_t)i];
        if(allNotes)key.down=false;
        if(!key.down && (immediate || !r.pedals[(size_t)channel]))key.order=0;
    }
    if(r.active>=0 && r.active/128==channel && !r.keys[(size_t)r.active].order){
        resumeNote();
    }
    if(immediate && r.active<0 && r.lastKey>=0 && r.lastKey/128==channel)reset();
}
void MacroOscillator::midi(const MidiMessageMetadata& event){
    if(event.numBytes!=3)return;
    const auto* data=event.data;
    const int type=data[0]&0xf0, channel=data[0]&0xf;
    const int a=data[1]&0x7f,b=data[2]&0x7f,key=128*channel+a;
    auto& r=*core;
    if(type==0x90 && b){
        r.lastVelocity=b/127.f;r.keys[(size_t)key]={++r.order,r.lastVelocity,true};
        r.active=r.lastKey=key;r.strikePending=true;
    }else if(type==0x80 || type==0x90){
        auto& held=r.keys[(size_t)key];held.down=false;
        if(!r.pedals[(size_t)channel]){held.order=0;if(r.active==key)resumeNote();}
    }else if(type==0xe0){
        const int value=((b<<7)|a)-8192;
        r.bends[(size_t)channel]=2.*value/(value<0?8192.:8191.);
    }else if(type==0xb0){
        if(a==64){r.pedals[(size_t)channel]=b>=64;if(b<64)releaseChannel(channel,false,false);}
        else if(a==120 || a==123)releaseChannel(channel,true,a==120);
        else if(a==121){r.bends[(size_t)channel]=0.;r.pedals[(size_t)channel]=false;releaseChannel(channel,false,false);}
    }
}

void MacroOscillator::renderBlock(bool externalGate,bool triggerPatched,bool levelPatched){
    auto& r=*core;
    const bool gateMode=settings.mode==PlayMode::gate;
    const bool usesTrigger=settings.mode!=PlayMode::drone || triggerPatched;
    const bool held=r.active>=0 || externalGate;
    const bool hit=usesTrigger && r.strikePending && !r.sentHigh;
    const bool trigger=hit || (usesTrigger && gateMode && held && !r.strikePending);
    if(hit || !usesTrigger)r.strikePending=false;
    r.sentHigh=trigger;
    r.hasPlayed|=hit || !usesTrigger || held;

    const double pitch=r.lastKey<0?settings.rootNote:(r.lastKey%128)+r.bends[(size_t)r.lastKey/128];
    r.note=jlimit(-119.,120.,pitch+settings.tune+settings.pitch.offset());
    plaits::Patch p{};
    p.engine=baseModel;
    p.note=(float)r.note;
    p.harmonics=(float)settings.harmonics;p.timbre=(float)settings.timbre;p.morph=(float)settings.morph;
    p.decay=(float)settings.decay;p.lpg_colour=(float)settings.colour;
    p.frequency_modulation_amount=(float)settings.pitchEnvelope;
    p.timbre_modulation_amount=(float)settings.timbreEnvelope;
    p.morph_modulation_amount=(float)settings.morphEnvelope;
    plaits::Modulations m{};
    m.engine=(settings.model-baseModel)/float(modelCount-1);
    m.trigger_patched=usesTrigger;m.trigger=trigger?1.f:0.f;
    m.level_patched=gateMode || levelPatched;
    // MIDI Gate drives LEVEL and holds the hardware LPG open. Strike feeds the
    // original ping envelope unless a modulation cable is mapped to LEVEL.
    m.level=(float)settings.level*(gateMode?(held || hit?r.lastVelocity:0.f):1.f);

    std::array<plaits::Voice::Frame,blockSize> buffer;
    const uint32_t savedSeed=stmlib::Random::state();
    stmlib::Random::Seed(r.seed);
    r.voice->Render(p,m,buffer.data(),buffer.size());
    r.seed=stmlib::Random::state();
    stmlib::Random::Seed(savedSeed);
    for(int i=0;i<blockSize;++i){
        auto convert=[&](size_t channel,short sample){
            double v=fromDac(sample);
            for(int filter=0;filter<r.filters;++filter)v=r.lowPass[channel][(size_t)filter].processSample(v);
            r.queue[channel][(size_t)(r.end+i)]=(float)v;
        };
        convert(0,buffer[(size_t)i].out);
        convert(1,buffer[(size_t)i].aux);
    }
    r.end+=blockSize;
}

MacroOscillator::Frame MacroOscillator::frame(bool gate,bool hit,bool triggerPatched,bool levelPatched){
    auto& r=*core;
    if(!gate || !triggerPatched)r.externalBlocked=false;
    if(r.externalBlocked){gate=false;hit=false;}
    if(hit || (gate && !r.externalHigh)){
        r.strikePending=true;
        if(r.active<0){r.lastKey=-1;r.lastVelocity=1.f;}
    }
    r.externalHigh=gate;
    if(r.end-r.start<r.needed){
        for(auto& channel:r.queue)std::move(channel.begin()+r.start,channel.begin()+r.end,channel.begin());
        r.end-=r.start;r.start=0;
        do{renderBlock(gate,triggerPatched,levelPatched);}while(r.end<r.needed);
    }
    Frame sample;
    const int read=r.interpolators[0].process(r.ratio,r.queue[0].data()+r.start,&sample.out,1);
    r.interpolators[1].process(r.ratio,r.queue[1].data()+r.start,&sample.aux,1);
    r.start+=read;
    const float level=settings.mode==PlayMode::gate || levelPatched?1.f:(float)settings.level;
    const float gain=r.gain.getNextValue()*level;
    sample.out*=gain;sample.aux*=gain;
    r.peaks.out=jmax(std::abs(sample.out),r.peaks.out*r.peakDecay);
    r.peaks.aux=jmax(std::abs(sample.aux),r.peaks.aux*r.peakDecay);
    return sample;
}

MacroOscillator::Reading MacroOscillator::reading(bool rendered) const {
    const auto& r=*core;
    const int liveModel=r.voice->active_engine();
    const bool sounding=rendered && r.hasPlayed && (r.peaks.out>1.e-5f || r.peaks.aux>1.e-5f);
    const double pitch=sounding?r.note:jlimit(-119.,120.,settings.rootNote+settings.tune+settings.pitch.offset());
    return {rendered && liveModel>=0?liveModel:baseModel,roundToInt(pitch),440.*std::exp2((pitch-69.)/12.),
            rendered?r.peaks:Frame{},sounding};
}

var MacroOscillator::status(const Reading& r){
    auto* data=new DynamicObject;
    data->setProperty("model",r.model);
    data->setProperty("modelName",modelNames()[r.model]);
    data->setProperty("note",MidiMessage::getMidiNoteName((r.note%12+12)%12,true,false,4)+String((int)std::floor(r.note/12.)-1));
    data->setProperty("hz",r.hz);
    data->setProperty("out",r.peaks.out);
    data->setProperty("aux",r.peaks.aux);
    data->setProperty("active",r.active);
    return var(data);
}

int MacroOscillator::latency() const {return roundToInt(Interpolators::WindowedSinc::getBaseLatency()*rate/sourceRate);}
double MacroOscillator::tail(double maxDecay,double minColour) const {
    const double fast=.05*std::exp2(-8.*maxDecay);
    const double slow=.005*std::exp2(-6.*maxDecay+minColour);
    return jmax(3.,9.21*blockSize/(sourceRate*jmin(fast,slow)));
}
}
