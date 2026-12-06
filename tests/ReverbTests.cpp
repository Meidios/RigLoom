#include "Chain.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>

using namespace vstools;
std::unique_ptr<AudioPluginInstance> loadBouncePlugin(const File&,const String&);
void verifyNativeEffectCard(AudioProcessor&,const String&);
namespace {
constexpr int fs=48000;
var patch(double bloom,double mix=1.){
    auto node=object({{"id","rv"},{"kind","reverb"},{"preDelayMs",15.},{"decaySec",1.8},{"bloom",bloom},{"wetMix",mix}});
    return object({{"mods",Array<var>{node}},{"positions",object({})},{"controls",Array<var>{}},
        {"links",JSON::parse(R"([{"from":"IN","to":"rv"},{"from":"rv","to":"OUT"}])")}});
}
std::unique_ptr<AudioProcessor> processor(const File& package,const var& p){
    Chain source;source.editPatch(p.clone());auto xml=source.snapshot("Reverb");
    require(xml->getIntAttribute("version")==26,"New Reverb snapshot version");
    const auto text=xml->toString();
    std::unique_ptr<AudioProcessor> plugin;
    if(package!=File{})plugin=loadBouncePlugin(package,text);
    else{
        plugin.reset(createPluginFilter());plugin->setStateInformation(text.toRawUTF8(),(int)text.getNumBytesAsUTF8());
        MemoryBlock state;plugin->getStateInformation(state);plugin.reset(createPluginFilter());
        plugin->setStateInformation(state.getData(),(int)state.getSize());
    }
    plugin->setNonRealtime(true);plugin->prepareToPlay(fs,127);return plugin;
}
void process(AudioProcessor& p,AudioBuffer<float>& audio){
    MidiBuffer midi;
    for(int pos=0;pos<audio.getNumSamples();pos+=127){
        float* channels[]={audio.getWritePointer(0,pos),audio.getWritePointer(1,pos)};
        AudioBuffer<float> block(channels,2,jmin(127,audio.getNumSamples()-pos));p.processBlock(block,midi);
    }
}
double foldDb(const AudioBuffer<float>& b,int from,int end){
    double mono=0,stereo=0;
    for(int i=from;i<end;++i){
        const double l=b.getSample(0,i),r=b.getSample(1,i);mono+=square((l+r)*.5);stereo+=(l*l+r*r)*.5;
    }
    require(stereo>1.e-12,"Expected stereo reverb energy");return 10*std::log10(mono/stereo);
}
// Window centres are relative to the first wet arrival, excluding the separate early taps.
double peakMs(const AudioBuffer<float>& b,int onset){
    const int window=fs*30/1000,first=onset+fs*26/1000;
    double best=-1;int peak=0;
    for(int pos=first;pos<onset+fs/2;pos+=fs/1000){
        double energy=0;for(int ch=0;ch<2;++ch)energy+=square((double)b.getRMSLevel(ch,pos,window));
        if(energy>best){best=energy;peak=pos+window/2;}
    }
    return (peak-onset)*1000./fs;
}
double midbandRT60(const AudioBuffer<float>& b){
    auto coeff=dsp::IIR::Coefficients<double>::makeBandPass(fs,1000.,1.4);
    std::vector<double> energy((size_t)b.getNumSamples()+1);
    for(int ch=0;ch<2;++ch){
        dsp::IIR::Filter<double> filter(coeff);filter.reset();
        for(int i=0;i<b.getNumSamples();++i)energy[i]+=square(filter.processSample(b.getSample(ch,i)));
    }
    for(int i=b.getNumSamples()-1;i>=0;--i)energy[i]+=energy[i+1];
    // Least-squares slope of the Schroeder energy curve after the build-up.
    double sx=0,sy=0,sxx=0,sxy=0;int n=0;
    for(int i=fs*8/10;i<=fs*16/10;i+=480){
        const double x=i/double(fs),y=10*std::log10(energy[i]);sx+=x;sy+=y;sxx+=x*x;sxy+=x*y;++n;
    }
    return -60.*(n*sxx-sx*sx)/(n*sxy-sx*sy);
}
void bounce(AudioProcessor& plugin,double tail,int bloomPercent,const File& evidence){
    constexpr int hitLength=fs/8;
    const int frames=hitLength+(int)std::ceil(fs*tail);
    AudioBuffer<float> audio(2,frames);audio.clear();Random noise(728);
    for(int i=0;i<hitLength;++i){
        const double t=i/double(fs);
        const float hit=(float)(.30*std::sin(2*MathConstants<double>::pi*188*t)*std::exp(-42*t)
                        +.50*(2*noise.nextFloat()-1)*std::exp(-55*t));
        audio.setSample(0,i,hit);audio.setSample(1,i,hit);
    }
    process(plugin,audio);
    TemporaryFile tmp(".wav");WavAudioFormat wav;auto stream=tmp.getFile().createOutputStream();
    std::unique_ptr<AudioFormatWriter> writer(wav.createWriterFor(stream.get(),fs,2,24,{},0));
    require(writer!=nullptr,"Create Reverb bounce");stream.release();
    require(writer->writeFromAudioSampleBuffer(audio,0,frames),"Write Reverb bounce");writer.reset();
    std::unique_ptr<AudioFormatReader> reader(wav.createReaderFor(tmp.getFile().createInputStream().release(),true));
    require(reader && reader->lengthInSamples==frames && reader->bitsPerSample==24 && reader->numChannels==2,"Reopen complete stereo WAV");
    AudioBuffer<float> decoded(2,frames);require(reader->read(&decoded,0,frames,0,true,true),"Read Reverb bounce");
    require(decoded.getMagnitude(hitLength+fs/3,fs/5)>.0001,"Missing late tail after the snare");
    for(int ch=0;ch<2;++ch)for(int i=0;i<frames;++i)
        require(std::abs(decoded.getSample(ch,i)-audio.getSample(ch,i))<2.e-7,"Bounce differs from processor output");
    AudioBuffer<float> beyond(2,fs/2);beyond.clear();process(plugin,beyond);
    require(beyond.getMagnitude(0,beyond.getNumSamples())<1.e-6 && decoded.getMagnitude(frames-480,480)<1.e-6,"Truncated reverb tail");
    if(evidence!=File{}){
        require(evidence.isDirectory(),"Expected WAV evidence directory");
        require(tmp.getFile().copyFileTo(evidence.getNonexistentChildFile("Bloom-"+String(bloomPercent),".wav",false)),"Keep verified snare bounce");
    }
    std::cout<<"WAV "<<bloomPercent<<"%: "<<frames<<" frames, tail "<<tail<<" s\n";
}
}
void testTimeEffectMix(){
    const auto serial=JSON::parse(R"({
        "mods":[
            {"id":"d","kind":"delay","mode":"clean","timeBase":"free","timeMs":10,"wetMix":0.5,"mixCurve":"equalPower"},
            {"id":"r","kind":"reverb","preDelayMs":15,"wetMix":0.5,"mixCurve":"equalPower"}
        ],
        "links":[{"from":"IN","to":"d"},{"from":"d","to":"r"},{"from":"r","to":"OUT"}],
        "positions":{},"controls":[]
    })");
    const auto property=[](var& item,const char* key,var value){item.getDynamicObject()->setProperty(key,value);};
    const auto impulse=[](Chain& chain,int frames=4096){
        AudioBuffer<float> input(2,frames);input.clear();
        input.setSample(0,0,.5f);input.setSample(1,0,-.25f);
        chain.process(input);
        return input;
    };
    const auto render=[&](const var& model){
        Chain chain;chain.prepare(fs,79);chain.editPatch(model.clone());
        return impulse(chain);
    };
    const auto dryGain=[](const AudioBuffer<float>& audio,double gain,int at=0){
        require(std::abs(audio.getSample(0,at)-.5*gain)<2.e-6
                && std::abs(audio.getSample(1,at)+.25*gain)<2.e-6,"Wrong stereo direct level");
    };

    // The wet arrival and dry impulse both follow the selected curve.
    for(int i=0;i<2;++i){
        const auto effect=serial["mods"][i];
        auto solo=serial.clone();property(solo,"mods",Array<var>{effect.clone()});
        const auto id=effect["id"];
        property(solo,"links",Array<var>{object({{"from","IN"},{"to",id}}),object({{"from",id},{"to","OUT"}})});
        const auto half=render(solo);
        auto& node=solo["mods"].getArray()->getReference(0);
        property(node,"wetMix",1.);const auto wet=render(solo);
        property(node,"wetMix",0.);const auto dry=render(solo);
        dryGain(half,std::sqrt(.5));dryGain(wet,0);dryGain(dry,1);
        const int arrival=i==0?480:720;
        require(std::abs(wet.getSample(0,arrival))>.1f
                && std::abs(half.getSample(0,arrival)-std::sqrt(.5)*wet.getSample(0,arrival))<1.e-6
                && dry.getMagnitude(1,dry.getNumSamples()-1)==0,"Mix endpoints or wet coefficient");
    }

    auto legacy=serial.clone();
    for(auto& node:*legacy["mods"].getArray())node.getDynamicObject()->removeProperty("mixCurve");
    XmlElement old("VSPST");old.setAttribute("version",26);
    old.createNewChildElement("Patch")->addTextElement(JSON::toString(legacy));
    Chain restored;restored.prepare(fs,79);restored.restore(old);
    dryGain(impulse(restored),.25);
    require(restored.snapshot("Legacy")->getIntAttribute("version")==26,"Legacy Mix retains its snapshot format");

    auto model=serial.clone();
    property(model,"dryCompensation",true);
    for(int bypass=0;bypass<4;++bypass){
        for(int i=0;i<2;++i)property(model["mods"].getArray()->getReference(i),"bypass",(bypass&(1<<i))!=0);
        auto off=model.clone();property(off,"dryCompensation",false);
        const auto uncompensated=render(off),compensated=render(model);
        dryGain(uncompensated,bypass==0?.5:bypass==3?1.:std::sqrt(.5));
        dryGain(compensated,1);
        for(int ch=0;ch<2;++ch)for(int j=1;j<compensated.getNumSamples();++j)
            require(compensated.getSample(ch,j)==uncompensated.getSample(ch,j),"Dry Compensation changed the wet tail");
    }
    property(model,"mods",serial["mods"].clone());
    Chain source;source.prepare(fs,79);source.editPatch(model.clone());
    const auto snapshot=source.snapshot("Dry Compensation");
    require(snapshot->getIntAttribute("version")==35,"Dry Compensation declares its snapshot format");
    restored.restore(*snapshot);
    dryGain(impulse(restored),1);
    auto optOut=model.clone();property(optOut,"dryCompensation",false);restored.editPatch(optOut);
    restored.resetTimeEffects();dryGain(impulse(restored),.5);

    // Before the first wet arrival, arbitrary Mix modulation and live Bypass must leave unity dry.
    auto moving=model.clone();
    property(moving["mods"].getArray()->getReference(0),"timeMs",1000.);
    property(moving["mods"].getArray()->getReference(1),"preDelayMs",250.);
    moving["mods"].getArray()->add(object({{"id","lfo"},{"kind","lfo"},{"wave","sine"},{"rate",23.},{"bipolar",false}}));
    property(moving,"modRoutes",JSON::parse(R"([{"from":"lfo","to":"d","key":"wetMix","depth":0.5},
                                              {"from":"lfo","to":"r","key":"wetMix","depth":-0.5}])"));
    Chain dynamic,reference;
    dynamic.prepare(fs,61);reference.prepare(fs,61);dynamic.editPatch(moving.clone());
    auto off=moving.clone();property(off,"dryCompensation",false);reference.editPatch(off);
    float lowest=1,highest=0;
    for(int step=0;step<32;++step){
        if(step==11 || step==19){
            property(moving["mods"].getArray()->getReference(step==11?0:1),"bypass",true);
            dynamic.editPatch(moving.clone());
        }
        AudioBuffer<float> audio(2,193);
        for(int ch=0;ch<2;++ch)for(int i=0;i<audio.getNumSamples();++i)audio.setSample(ch,i,ch==0?.5f:-.25f);
        if(step<11){
            AudioBuffer<float> uncompensated;uncompensated.makeCopyOf(audio);reference.process(uncompensated);
            for(int i=0;i<uncompensated.getNumSamples();++i){
                lowest=jmin(lowest,uncompensated.getSample(0,i));
                highest=jmax(highest,uncompensated.getSample(0,i));
            }
        }
        dynamic.process(audio);
        for(int i=0;i<audio.getNumSamples();++i)dryGain(audio,1,i);
    }
    require(highest-lowest>.015f,"Expected Mix modulation in the reference");

    // Existing input gains, output trim and parallel latency remain part of the reference dry level.
    auto parallel=model.clone();
    parallel["mods"].getArray()->add(object({{"id","m"},{"kind","audioMixer"},{"outputGainDb",-3.}}));
    parallel["mods"].getArray()->add(object({{"id","s"},{"kind","saturator"},{"driveDb",0.},{"wetMix",1.}}));
    parallel["mods"].getArray()->add(object({{"id","v"},{"kind","gain"},{"gainDb",-3.}}));
    property(parallel,"links",JSON::parse(R"([{"from":"IN","to":"d"},{"from":"d","to":"r"},{"from":"r","to":"m"},
        {"from":"IN","to":"s"},{"from":"s","to":"m","gainDb":-6},{"from":"m","to":"v"},{"from":"v","to":"OUT"}])"));
    Chain aligned;aligned.prepare(fs,37);aligned.editPatch(parallel.clone());
    const int latency=aligned.latency();
    require(latency>37,"Expected parallel latency compensation across blocks");
    const auto delayed=impulse(aligned);
    require(delayed.getMagnitude(0,latency)==0,"Dry signal arrived before the latency-compensated output");
    dryGain(delayed,(1.+Decibels::decibelsToGain(-6.))*Decibels::decibelsToGain(-6.),latency);

    aligned.resetTimeEffects();
    impulse(aligned,1);
    parallel["mods"].getArray()->add(object({{"id","spare"},{"kind","ad"}}));
    aligned.editPatch(parallel);
    AudioBuffer<float> afterEdit(2,latency+1);afterEdit.clear();aligned.process(afterEdit);
    for(int ch=0;ch<2;++ch)for(int i=0;i<afterEdit.getNumSamples();++i)
        require(afterEdit.getSample(ch,i)==delayed.getSample(ch,i+1),"Live edit changed the aligned dry history");
}

void testReverb(const File& package,const File& evidence){
    AudioBuffer<float> reference;double firstPeak=0,lastPeak=0,referenceRT=0,reported=0;
    for(int percent:{0,50,100}){
        auto fx=processor(package,patch(percent/100.));const double tail=fx->getTailLengthSeconds();
        if(percent==0 && package==File{})verifyNativeEffectCard(*fx,"Reverb");
        require(tail>=3.6 && tail<4.2,"Reverb tail bound for Decay 1.8 s");
        AudioBuffer<float> ir(2,(int)std::ceil(fs*tail));ir.clear();ir.setSample(0,0,1);ir.setSample(1,0,1);process(*fx,ir);
        constexpr int onset=720;
        require(ir.getMagnitude(0,onset)==0 && std::abs(ir.getSample(0,onset)-.34f)<1.e-6,"Pre-Delay must be exactly 15 ms");
        const double peak=peakMs(ir,onset),rt=midbandRT60(ir),fold=foldDb(ir,fs/20,2*fs);
        std::cout<<"Bloom "<<percent<<"%: peak "<<peak<<" ms after onset, midband RT60 "<<rt<<" s, fold "<<fold<<" dB\n";
        require(rt>1.48 && rt<1.95,"Midband Decay calibration");require(fold>-5.5 && fold<-.1,"Mono fold retains a spatial tail");
        if(percent==0){reference.makeCopyOf(ir);referenceRT=rt;firstPeak=peak;reported=tail;}
        else{
            for(int ch=0;ch<2;++ch)for(int i=0;i<onset+fs/40;++i)
                require(ir.getSample(ch,i)==reference.getSample(ch,i),"Bloom changed the early reflections");
            require(std::abs(rt-referenceRT)<.035 && tail==reported,"Bloom changed the late slope or host-reported tail");
            require(peak>lastPeak+5,"Bloom build-up is not progressively slower");
            double error=0,energy=0;
            for(int ch=0;ch<2;++ch)for(int i=3*fs/2;i<2*fs;++i){
                const double v=reference.getSample(ch,i);error+=square(ir.getSample(ch,i)-v);energy+=v*v;
            }
            require(error/energy<1.e-5,"Bloom changed the established tail");
        }
        lastPeak=peak;
        auto snare=processor(package,patch(percent/100.,.5));bounce(*snare,snare->getTailLengthSeconds(),percent,evidence);
    }
    require(lastPeak-firstPeak>30,"Insufficient Bloom range");
    for(int sampleRate:{32000,96000}){
        for(int block:{17,257}){
            auto p=patch(1.);p["mods"][0].getDynamicObject()->setProperty("preDelayMs",73.);
            Chain chain;chain.prepare(sampleRate,block);chain.editPatch(p);
            const int arrival=sampleRate*73/1000;AudioBuffer<float> b(2,arrival+2);
            b.clear();b.setSample(1,0,1);chain.process(b);
            require(b.getMagnitude(1,0,arrival)==0 && std::abs(b.getSample(1,arrival)-.34f)<1.e-5
                    && b.getMagnitude(0,0,arrival+2)==0,"Pre-Delay alignment across rates and block sizes");
        }
    }
    {
        auto p=patch(0.);
        p["mods"].getArray()->add(object({{"id","lfo"},{"kind","lfo"},{"wave","square"},{"phase",.25},{"rate",.01},{"bipolar",false}}));
        p.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([{"from":"lfo","to":"rv","key":"bloom","depth":1}])"));
        Chain chain;chain.prepare(fs,83);chain.editPatch(p);
        AudioBuffer<float> settle(2,fs/8);settle.clear();chain.process(settle);
        AudioBuffer<float> b(2,fs);b.clear();b.setSample(0,0,1);b.setSample(1,0,1);chain.process(b);
        require((double)chain.reverbPlot("rv")["shape"][2]>.99 && peakMs(b,720)>firstPeak+25,
                "LFO modulates the audible Bloom envelope");
    }
    {
        Chain chain;chain.prepare(fs,127);auto p=patch(.5);chain.editPatch(p.clone());const double first=chain.tail();
        auto second=p["mods"][0].clone();second.getDynamicObject()->setProperty("id","two");
        second.getDynamicObject()->setProperty("decaySec",.6);p["mods"].getArray()->add(second);
        p.getDynamicObject()->setProperty("links",JSON::parse(R"([{"from":"IN","to":"rv"},{"from":"rv","to":"two"},{"from":"two","to":"OUT"}])"));
        chain.editPatch(p.clone());require(std::abs(chain.tail()-first-1.515)<1.e-5,"Serial Reverb tails add");
        p.getDynamicObject()->setProperty("links",JSON::parse(R"([{"from":"IN","to":"rv"},{"from":"rv","to":"OUT"},{"from":"IN","to":"two"},{"from":"two","to":"OUT"}])"));
        chain.editPatch(p);require(chain.tail()==first,"Parallel Reverb takes the longest branch");
    }
    {
        auto fx=processor(package,patch(1.));AudioBuffer<float> chord(2,fs*3);chord.clear();
        for(int i=0;i<fs*2;++i){
            double t=i/double(fs);float l=0,r=0;
            for(double hz:{130.81,196.,261.63,329.63,523.25}){
                l+=(float)(.085*std::sin(MathConstants<double>::twoPi*hz*t));
                r+=(float)(.085*std::sin(MathConstants<double>::twoPi*hz*t+hz*.002));
            }
            chord.setSample(0,i,l);chord.setSample(1,i,r);
        }
        process(*fx,chord);
        const auto held=foldDb(chord,fs,2*fs),release=foldDb(chord,2*fs,3*fs);
        std::cout<<"Stereo chord mono fold: held "<<held<<" dB, release "<<release<<" dB\n";
        require(held>-6 && release>-6,"Stereo chord collapses in mono");
    }
    {
        Chain c;c.prepare(fs,83);auto p=patch(.2);c.editPatch(p.clone());
        AudioBuffer<float> b(2,4096);b.clear();b.setSample(0,0,1);c.process(b);
        p["mods"][0].getDynamicObject()->setProperty("bloom",.8);c.editPatch(p.clone());b.clear();c.process(b);
        require(b.getMagnitude(0,4096)>.0001,"Editing Bloom killed the ringing tail");c.resetTimeEffects();
        b.clear();c.process(b);require(b.getMagnitude(0,4096)==0,"Host reset must clear early and late history");
        p["mods"][0].getDynamicObject()->setProperty("bypass",true);c.editPatch(p.clone());b.clear();b.setSample(0,0,.75f);c.process(b);
        require(c.tail()==0 && b.getSample(0,0)==.75f && b.getMagnitude(1,0,4096)==0,"Bypass and dry positioning");
        auto dry=processor(package,patch(.5,0));require(dry->getTailLengthSeconds()==0,"Fully dry export has no tail");
        b.clear();b.setSample(1,0,.5f);process(*dry,b);
        require(b.getSample(1,0)==.5f && b.getMagnitude(0,0,4096)==0 && b.getMagnitude(1,1,4095)==0,"Mix zero is dry stereo");
    }
}
