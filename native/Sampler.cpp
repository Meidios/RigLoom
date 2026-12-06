#include "Chain.h"
#include <juce_cryptography/juce_cryptography.h>
#include <set>

namespace vstools {
namespace {
constexpr size_t maxSourceBytes=40u*1024*1024;
std::shared_ptr<const SampleAudio> decode(const MemoryBlock& source) {
    AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> reader(formats.createReaderFor(std::make_unique<MemoryInputStream>(source,false)));
    require(reader && reader->lengthInSamples>0 && reader->numChannels>=1 && reader->numChannels<=2
            && std::isfinite(reader->sampleRate) && reader->sampleRate>0,"Choose a readable mono or stereo audio file.");
    require(reader->lengthInSamples<=16*1024*1024/reader->numChannels,"Decoded sample exceeds 64 MiB.");
    auto result=std::make_shared<SampleAudio>();
    result->rate=reader->sampleRate;
    const int frames=(int)reader->lengthInSamples;
    result->pcm.setSize((int)reader->numChannels,frames);
    require(reader->read(&result->pcm,0,frames,0,true,true),"Unable to read sample audio.");
    for(int i=0;i<128;++i){
        int begin=int(int64(i)*frames/128),next=int(int64(i+1)*frames/128);
        result->peaks.add(jlimit(0.f,1.f,result->pcm.getMagnitude(begin,jmax(1,next-begin))));
    }
    const int bins=jmin(frames,256);
    for(int i=0;i<bins;++i){
        const int begin=int(int64(i)*frames/bins),end=int(int64(i+1)*frames/bins);
        auto range=result->pcm.findMinMax(0,begin,end-begin);
        if(reader->numChannels==2)range=range.getUnionWith(result->pcm.findMinMax(1,begin,end-begin));
        result->extrema.add(roundToInt(127.f*jlimit(-1.f,1.f,range.getStart())));
        result->extrema.add(roundToInt(127.f*jlimit(-1.f,1.f,range.getEnd())));
    }
    return result;
}
std::set<String> sampleIds(const var& mods){
    std::set<String> result;
    if(const auto* list=mods.getArray())for(const auto& m:*list)if(isSamplerKind(m["kind"].toString())){
        const auto id=m["sample"]["id"].toString();
        if(id.isNotEmpty())result.insert(id);
    }
    return result;
}
double parameter(const var& def,const char* key,double fallback,double low,double high){
    const auto value=def.getProperty(key,fallback);
    const double v=value;
    require((value.isInt() || value.isInt64() || value.isDouble()) && std::isfinite(v) && v>=low && v<=high,String("Invalid sampler parameter: ")+key);
    return v;
}
}
String SampleBank::store(const MemoryBlock& bytes,const String& expected){
    require(!bytes.isEmpty() && bytes.getSize()<=maxSourceBytes,"Sample exceeds the 40 MiB source limit.");
    const auto id=SHA256(bytes).toHexString();
    require(expected.isEmpty() || id==expected,"Embedded sample checksum mismatch.");
    if(entries.count(id)==0){
        auto audio=decode(bytes);
        auto it=entries.try_emplace(id).first;
        if(!it->second.backing.getFile().replaceWithData(bytes.getData(),bytes.getSize())){
            entries.erase(it);throw std::runtime_error("Cannot cache sample.");
        }
        it->second.bytes=bytes.getSize();
        it->second.pcmBytes=size_t(audio->pcm.getNumSamples())*audio->pcm.getNumChannels()*sizeof(float);
        it->second.decoded=audio;pending=std::move(audio);
    }
    return id;
}
var SampleAudio::descriptor(const String& id,const String& name) const {
    return object({{"id",id},{"name",name},{"frames",pcm.getNumSamples()},{"rate",rate},{"channels",pcm.getNumChannels()},
                   {"peaks",peaks},{"extrema",extrema}});
}
var SampleBank::importFile(const File& file){
    MemoryBlock bytes;
    require(file.getSize()>0 && file.getSize()<=(int64)maxSourceBytes,"Choose an audio file of up to 40 MiB.");
    require(file.loadFileAsData(bytes),"Cannot open sample.");
    auto id=store(bytes);
    pending=resolve(id);
    return pending->descriptor(id,file.getFileName());
}
std::shared_ptr<const SampleAudio> SampleBank::resolve(const String& id){
    auto it=entries.find(id);
    require(it!=entries.end(),"Sample is missing from this snapshot.");
    auto audio=it->second.decoded.lock();
    if(!audio){
        MemoryBlock bytes;require(it->second.backing.getFile().loadFileAsData(bytes),"Cannot read cached sample.");
        audio=decode(bytes);it->second.decoded=audio;
    }
    return audio;
}
void SampleBank::validateSize(const var& mods) const {
    size_t total=0,pcmBytes=0;
    for(const auto& id:sampleIds(mods)){
        auto it=entries.find(id);require(it!=entries.end(),"Sample is missing from this snapshot.");
        total+=it->second.bytes;
        pcmBytes+=it->second.pcmBytes;
    }
    require(total<=maxSourceBytes,"The samples in one snapshot may total up to 40 MiB.");
    require(pcmBytes<=256u*1024*1024,"Decoded samples in one snapshot may total up to 256 MiB.");
}
double SampleBank::snap(const String& id,double value,double low,double high){
    require(std::isfinite(low) && std::isfinite(high) && std::isfinite(value) && low>=0 && low<=high && high<=1,
            "Invalid sample marker range.");
    value=jlimit(low,high,value);
    if(value==0. || value==1.)return value;
    const auto audio=resolve(id);
    const int n=audio->pcm.getNumSamples(),at=roundToInt(value*n);
    const int radius=jlimit(1,4096,roundToInt(audio->rate*.005));
    const int begin=jmax(1,at-radius,(int)std::ceil(low*n));
    const int end=jmin(n-1,at+radius,(int)std::floor(high*n));
    const auto* samples=audio->pcm.getReadPointer(0);
    int best=-1;double distance=radius+1.;
    for(int i=begin;i<=end;++i){
        const float a=samples[i-1],b=samples[i];
        if(b!=0 && (a==0 || (a<0)==(b<0)))continue;
        int candidate=std::abs(a)<std::abs(b)?i-1:i;
        if(candidate<low*n || candidate>high*n)continue;
        const double delta=std::abs(candidate-value*n);
        if(delta<distance){best=candidate;distance=delta;}
    }
    return best>=0?double(best)/n:value;
}
void SampleBank::merge(SampleBank& other){
    entries.merge(other.entries);
    for(const auto& [id,entry]:other.entries)entries.at(id).decoded=entry.decoded;
    pending.reset();
}
void SampleBank::write(XmlElement& doc,const var& mods) const {
    const auto ids=sampleIds(mods);
    if(ids.empty())return;
    auto* bank=doc.createNewChildElement("Samples");
    for(const auto& id:ids){
        MemoryBlock bytes;
        require(entries.at(id).backing.getFile().loadFileAsData(bytes),"Cannot save sample data.");
        auto* item=bank->createNewChildElement("Sample");
        item->setAttribute("id",id);item->addTextElement(Base64::toBase64(bytes.getData(),bytes.getSize()));
    }
}
void SampleBank::read(const XmlElement* bank,const var& mods){
    auto required=sampleIds(mods);
    size_t total=0;
    if(bank)for(auto* item:bank->getChildIterator()){
        const auto id=item->getStringAttribute("id");
        require(item->hasTagName("Sample") && required.erase(id)==1,"Invalid embedded sample reference.");
        MemoryOutputStream bytes;
        require(Base64::convertFromBase64(bytes,item->getAllSubText()),"Invalid embedded sample data.");
        total+=bytes.getDataSize();require(total<=maxSourceBytes,"Embedded samples exceed 40 MiB.");
        store(bytes.getMemoryBlock(),id);
        const auto audio=resolve(id);
        for(auto& m:*mods.getArray())if(isSamplerKind(m["kind"].toString()) && m["sample"]["id"].toString()==id)
            m.getDynamicObject()->setProperty("sample",audio->descriptor(id,m["sample"]["name"].toString()));
    }
    require(required.empty(),"Missing embedded sample.");
}

SamplePlayer::SamplePlayer(const var& def,double rate,SampleBank* bank)
    : hostRate(rate),tiny(def["kind"].toString()=="tinySampler"){
    const auto id=def["sample"]["id"].toString();
    if(def.hasProperty("sample")){
        require(bank && id.isNotEmpty(),"Invalid sample reference.");audio=bank->resolve(id);
    }
    const auto mode=def.getProperty("playback","gate").toString();
    require(mode=="gate" || mode=="once" || mode=="loop","Invalid sampler playback mode.");
    oneShot=tiny || mode=="once";loop=!tiny && mode=="loop";reverse=!tiny && (bool)def["reverse"];
    const auto style=def.getProperty("loopStyle","wrap").toString();
    require(style=="wrap" || style=="pingpong","Invalid loop direction.");
    pingPong=loop && style=="pingpong";
    invert=tiny && (bool)def["invertPolarity"];
    keyTrack=tiny?0.:parameter(def,"keyTrack",1,0,1);
    velocityAmount=(float)(tiny?1.:parameter(def,"velocityAmount",1,0,1));
    const auto note=parameter(def,"rootNote",60,0,127);
    require(std::floor(note)==note,"Root Note must be an integer.");root=(int)note;
    setTune(tiny?0:parameter(def,"tune",0,-48,48));
    gain.reset(rate,.005);setGain(parameter(def,"gainDb",0,-60,24));gain.setCurrentAndTargetValue(gain.getTargetValue());
    envelope.attack=tiny?0.f:(float)(parameter(def,"attack",0,0,60000)*.001);
    envelope.decay=(float)(parameter(def,"decay",0,0,60000)*.001);
    envelope.sustain=(float)parameter(def,"sustain",1,0,1);
    envelope.release=(float)(parameter(def,"release",50,0,60000)*.001);
    const double lo=tiny?0:parameter(def,"start",0,0,1),hi=tiny?1:parameter(def,"end",1,0,1);
    const double a=parameter(def,"loopIn",0,0,1),b=parameter(def,"loopOut",1,0,1);
    require(lo<hi && a<b,"Start must precede End.");
    if(audio){
        const int n=audio->pcm.getNumSamples();
        first=jlimit(0,n-1,roundToInt(lo*n));end=jlimit(first+1,n,roundToInt(hi*n));
        loopFirst=jlimit(first,end-1,roundToInt(a*n));loopEnd=jlimit(loopFirst+1,end,roundToInt(b*n));
    }
    setCrossfade(parameter(def,"loopCrossfade",0,0,.5));
    for(auto& v:voices){v.envelope.setSampleRate(hostRate);v.envelope.setParameters(envelope);}
}
void SamplePlayer::setGain(double db){gain.setTargetValue(Decibels::decibelsToGain((float)db,-60.f));}
void SamplePlayer::setTune(double semitones){pitch=std::exp2(semitones/12.);}
double SamplePlayer::noteRatio(int note) const {
    return audio->rate/hostRate*std::exp2((note-root)*keyTrack/12.);
}
void SamplePlayer::setKeyTrack(double amount){
    if(amount==keyTrack)return;
    keyTrack=amount;
    for(auto& v:voices)if(v.active)v.ratio=noteRatio(v.channel==0?root:v.note);
}
void SamplePlayer::setCrossfade(double amount){
    crossfade=loop && !pingPong && loopEnd-loopFirst>1?(loopEnd-loopFirst)*amount:0.;
}
void SamplePlayer::reset(){
    for(auto& voice:voices){
        voice.active=false;
        voice.keyDown=false;
        voice.envelope.reset();
    }
    pedal.fill(false);gateHigh=false;
}
void SamplePlayer::inherit(const SamplePlayer& old){
    if(audio!=old.audio || hostRate!=old.hostRate || tiny!=old.tiny || oneShot!=old.oneShot || loop!=old.loop)return;
    voices=old.voices;counter=old.counter;pedal=old.pedal;gateHigh=old.gateHigh;
    for(auto& v:voices)if(v.active){
        if(reverse!=old.reverse)v.direction=-v.direction;
        if(!pingPong || !old.pingPong)v.direction=reverse?-1:1;
        if(root!=old.root || keyTrack!=old.keyTrack)v.ratio=noteRatio(v.channel==0?root:v.note);
    }
    const float target=gain.getTargetValue();gain=old.gain;gain.setTargetValue(target);
}
void SamplePlayer::start(int channel,int note,float velocity){
    if(!audio)return;
    auto* voice=&voices.front();
    if(!tiny){
        for(auto& v:voices){
            if(!v.active){voice=&v;break;}
            if(v.age<voice->age)voice=&v;
        }
    }
    voice->position=reverse?end-1:first;
    voice->ratio=noteRatio(note);voice->direction=reverse?-1:1;
    voice->velocity=velocity;voice->channel=channel;voice->note=note;
    voice->age=++counter;voice->active=voice->keyDown=true;
    voice->envelope.reset();voice->envelope.setParameters(envelope);voice->envelope.noteOn();
}
void SamplePlayer::noteOff(Voice& v){
    v.keyDown=false;
    if(!oneShot && !pedal[v.channel])v.envelope.noteOff();
}
void SamplePlayer::release(int channel,int note){
    for(auto& v:voices)if(v.active && v.channel==channel && v.note==note)noteOff(v);
}
void SamplePlayer::midi(const MidiMessageMetadata& event){
    if(event.numBytes!=3)return;
    const auto* d=event.data;
    const int status=d[0]&0xf0,channel=1+(d[0]&15);
    if(status==0x90 && d[2])start(channel,d[1],d[2]/127.f);
    else if(status==0x80 || status==0x90)release(channel,d[1]);
    else if(status==0xb0){
        if(d[1]==64){
            pedal[channel]=d[2]>=64;
            if(!pedal[channel])for(auto& v:voices)if(v.channel==channel && v.active && !v.keyDown)noteOff(v);
        }else if(d[1]==120 || d[1]==123){
            for(auto& v:voices)if(v.channel==channel){v.active=false;v.keyDown=false;}
            pedal[channel]=false;
        }
    }
}
void SamplePlayer::advance(Voice& v,bool repeat) const {
    if(!repeat)v.direction=reverse?-1:1;
    v.position+=v.direction*pitch*v.ratio;
    if(!repeat)return;
    if(pingPong){
        const int last=loopEnd-1;
        if((v.direction>0 && v.position<=last) || (v.direction<0 && v.position>=loopFirst))return;
        const double span=last-loopFirst;
        if(span==0){v.position=loopFirst;return;}
        const double period=2*span;
        const double offset=v.position-loopFirst;
        const double phase=offset-period*std::floor(offset/period);
        if(phase>span){v.position=loopFirst+period-phase;v.direction=-v.direction;}
        else v.position=loopFirst+phase;
    }else if((reverse && v.position<loopFirst) || (!reverse && v.position>=loopEnd)){
        const double span=loopEnd-loopFirst-crossfade;
        const double start=reverse?loopFirst:loopFirst+crossfade;
        v.position-=span*std::floor((v.position-start)/span);
    }
}
void SamplePlayer::frame(float& left,float& right,bool gate,bool hit){
    if(hit || (gateHigh && !gate)){
        for(auto& voice:voices)if(voice.active && voice.channel==0 && voice.keyDown)noteOff(voice);
        if(hit)start(0,root,1);
    }
    gateHigh=gate;
    if(!audio)return;
    const float level=gain.getNextValue()*(invert?-1.f:1.f);
    for(int i=0;i<(tiny?1:(int)voices.size());++i){
        auto& v=voices[(size_t)i];
        if(!v.active)continue;
        if(v.position<first || v.position>=end || !v.envelope.isActive()){v.active=false;continue;}
        const bool repeat=loop && (v.keyDown || pedal[v.channel]);
        const int index=(int)v.position;
        int next=jmin(end-1,index+1);
        if(repeat && !pingPong && index==loopEnd-1)next=crossfade>0?index:loopFirst;
        const float fraction=(float)(v.position-index);
        const float volume=level*(1.f-velocityAmount*(1.f-v.velocity))*v.envelope.getNextSample();
        const auto* l=audio->pcm.getReadPointer(0);
        const auto* r=audio->pcm.getReadPointer(audio->pcm.getNumChannels()-1);
        float a=jmap(fraction,l[index],l[next]),b=jmap(fraction,r[index],r[next]);
        if(repeat && crossfade>0 && v.position>=loopFirst && v.position<loopEnd){
            const double remaining=reverse?v.position-loopFirst:loopEnd-v.position;
            if(remaining<crossfade){
                const double skip=loopEnd-loopFirst-crossfade;
                const double incoming=jlimit(double(loopFirst),double(loopEnd-1),v.position+(reverse?skip:-skip));
                const int p=(int)incoming,q=jmin(p+1,loopEnd-1);
                const float f=(float)(incoming-p),blend=float(1.-remaining/crossfade);
                a=jmap(blend,a,jmap(f,l[p],l[q]));b=jmap(blend,b,jmap(f,r[p],r[q]));
            }
        }
        left+=volume*a;right+=volume*b;advance(v,repeat);
    }
}
double SamplePlayer::tail() const {
    if(!audio)return 0.;
    if(!oneShot)return envelope.release;
    const double lowest=std::exp2(-root*keyTrack/12.);
    return (end-first)/(audio->rate*pitch*lowest);
}
double SamplePlayer::playhead() const {
    const Voice* latest=nullptr;
    for(const auto& voice:voices)if(voice.active && (!latest || voice.age>latest->age))latest=&voice;
    return latest && audio?jlimit(0.,1.,latest->position/audio->pcm.getNumSamples()):-1.;
}
}
