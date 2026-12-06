#include "Chain.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>

using namespace vstools;
std::unique_ptr<AudioPluginInstance> loadBouncePlugin(const File&,const String&);
void verifyNativeEffectCard(AudioProcessor&,const String&);
namespace {
var makeBand(int id,String type,double hz,double gain=0,double q=1,double boost=0,double atten=0,int slope=12){
    return object({{"id",id},{"type",type},{"freqHz",hz},{"gainDb",gain},{"q",q},{"boostDb",boost},{"attenDb",atten},{"slope",slope}});
}
var patch(const var& bands){
    auto eq=object({{"id","equalizer"},{"kind","eq"}});
    if(!bands.isVoid())eq.getDynamicObject()->setProperty("bands",bands);
    return object({{"mods",Array<var>{eq}},{"controls",Array<var>{}},{"positions",object({})},
        {"links",JSON::parse(R"([{"from":"IN","to":"equalizer"},{"from":"equalizer","to":"OUT"}])")}});
}
std::unique_ptr<AudioProcessor> processor(Chain& source,const File& package,int rate){
    auto xml=source.snapshot("EQ");require(xml->getIntAttribute("version")==27,"EQ snapshot version");
    std::unique_ptr<AudioProcessor> plugin;
    if(package!=File{})plugin=loadBouncePlugin(package,xml->toString());
    else{
        plugin.reset(createPluginFilter());const String text=xml->toString();
        plugin->setStateInformation(text.toRawUTF8(),(int)text.getNumBytesAsUTF8());
        MemoryBlock chunk;plugin->getStateInformation(chunk);plugin.reset(createPluginFilter());
        plugin->setStateInformation(chunk.getData(),(int)chunk.getSize());
    }
    plugin->setNonRealtime(true);plugin->prepareToPlay(rate,127);return plugin;
}
void process(AudioProcessor& fx,AudioBuffer<float>& b){
    MidiBuffer midi;
    for(int i=0;i<b.getNumSamples();i+=127){
        float* channels[]{b.getWritePointer(0,i),b.getWritePointer(1,i)};
        AudioBuffer<float> block(channels,2,jmin(127,b.getNumSamples()-i));fx.processBlock(block,midi);
    }
}
struct Response {
    int rate,frames;
    std::vector<float> magnitude;
    Response(int hz,int order):rate(hz),frames(1<<order),magnitude((size_t)frames*2){}
    void transform(const float* values){
        std::copy_n(values,frames,magnitude.begin());dsp::FFT fft(roundToInt(std::log2(frames)));
        fft.performFrequencyOnlyForwardTransform(magnitude.data(),true);
    }
    double at(double hz) const {
        const double bin=hz*frames/rate;const int i=(int)bin;
        return jmap(bin-i,(double)magnitude[i],(double)magnitude[i+1]);
    }
};
var measure(const File& package,const var& bands,int rate,bool sweep,double& worst,double& drawnWorst){
    Chain source;source.prepare(rate,127);source.editPatch(patch(bands));
    auto fx=processor(source,package,rate);
    Response input(rate,sweep?18:17),output(rate,sweep?18:17);
    AudioBuffer<float> audio(2,input.frames);audio.clear();
    if(sweep){
        const double time=2.5,logRatio=std::log(rate*.49/16.);
        for(int i=0;i<(int)(rate*time);++i){
            const double t=i/double(rate);
            audio.setSample(0,i,(float)(.1*std::sin(MathConstants<double>::twoPi*16.*time/logRatio*std::expm1(t*logRatio/time))));
        }
    }else audio.setSample(0,0,.25f);
    input.transform(audio.getReadPointer(0));process(*fx,audio);output.transform(audio.getReadPointer(0));
    require(audio.getMagnitude(1,0,input.frames)==0,"EQ stereo isolation");
    const auto plot=source.eqPlot("equalizer");const auto& hz=plot["hz"];const auto& total=plot["total"];Array<var> measured;
    for(int i=0;i<hz.size();++i){
        const double f=hz[i],expected=total[i],db=Decibels::gainToDecibels(output.at(f)/input.at(f),-200.);
        require(std::isfinite(db),"Finite EQ response");measured.add(db);
        // Use the visible display range plus 22 dB below its floor for cut filters.
        if(expected>=-40)worst=jmax(worst,std::abs(expected-db));
        if(i>0){
            const double previousHz=hz[i-1],previousDb=total[i-1];
            for(double t:{.25,.5,.75}){
                const double fBetween=previousHz*std::pow(f/previousHz,t),line=jmap(t,previousDb,expected);
                if(line < -18 || line > 18)continue;
                const double actual=Decibels::gainToDecibels(output.at(fBetween)/input.at(fBetween),-200.);
                drawnWorst=jmax(drawnWorst,std::abs(line-actual));
            }
        }
    }
    require(worst<.08,"Measured EQ does not match the graph, dB "+String(worst,4));
    require(drawnWorst<.12,"EQ polyline resolution, dB "+String(drawnWorst,4));
    return object({{"hz",hz},{"measured",measured},{"bands",bands},{"rate",rate}});
}
double measuredAt(const var& data,double hz){
    const auto& frequencies=data["hz"];int best=0;
    for(int i=1;i<frequencies.size();++i)if(std::abs((double)frequencies[i]-hz)<std::abs((double)frequencies[best]-hz))best=i;
    return data["measured"][best];
}
void kick(const File& folder,const var& bands,const String& name,const File& package){
    constexpr int rate=48000;Chain source;source.prepare(rate,127);source.editPatch(patch(bands));
    auto fx=processor(source,package,rate);AudioBuffer<float> b(2,rate*2);b.clear();
    for(int i=0;i<2*rate;++i){
        const double t=(i%(rate/2))/double(rate);
        const float v=(float)(.20*std::exp(-13*t)*std::sin(MathConstants<double>::twoPi*(60*t+.9*(1-std::exp(-75*t))))
                       +.09*std::exp(-20*t)*std::sin(MathConstants<double>::twoPi*210*t));
        b.setSample(0,i,v);b.setSample(1,i,v);
    }
    process(*fx,b);WavAudioFormat wav;TemporaryFile tmp(".wav");auto stream=tmp.getFile().createOutputStream();
    std::unique_ptr<AudioFormatWriter> writer(wav.createWriterFor(stream.get(),rate,2,24,{},0));
    require(writer!=nullptr,"Open EQ comparison WAV");stream.release();
    require(writer->writeFromAudioSampleBuffer(b,0,b.getNumSamples()),"Write EQ comparison WAV");writer.reset();
    require(tmp.getFile().copyFileTo(folder.getChildFile(name+".wav")),"Keep EQ comparison WAV");
}
}
void testEQ(const File& package,const File& evidence){
    constexpr int rate=48000;
    Chain flat;flat.prepare(rate,73);flat.editPatch(patch({}));
    require(flat.patch()["mods"][0]["bands"].size()==4,"EQ starts with four bands");
    auto dry=processor(flat,package,rate);if(package==File{})verifyNativeEffectCard(*dry,"EQ");
    AudioBuffer<float> b(2,8192),reference;Random random(93);
    for(int ch=0;ch<2;++ch)for(int i=0;i<b.getNumSamples();++i)b.setSample(ch,i,random.nextFloat()-.5f);
    reference.makeCopyOf(b);process(*dry,b);
    for(int ch=0;ch<2;++ch)require(std::equal(b.getReadPointer(ch),b.getReadPointer(ch)+8192,reference.getReadPointer(ch)),"Default EQ must null sample for sample");
    double worst=0,drawnWorst=0;
    for(String type:{"bell","lowShelf","highShelf","hp","lp","passiveLow"}){
        const bool pass=type=="hp" || type=="lp";
        for(int slope:{12,24}){
            if(!pass && slope==24)continue;
            measure(package,Array<var>{makeBand(3,type,1500.,15.,12.,12.,9.,slope)},rate,false,worst,drawnWorst);
        }
    }
    for(auto gains:{std::pair{12.,0.},std::pair{0.,9.},std::pair{12.,9.}}){
        auto bands=Array<var>{makeBand(1,"passiveLow",60.,0.,1.,gains.first,gains.second)};
        const auto data=measure(package,bands,rate,false,worst,drawnWorst);
        const double low=measuredAt(data,60),upper=measuredAt(data,210);
        std::cout<<"Boost "<<gains.first<<", Atten "<<gains.second<<": 60 Hz "<<low<<" dB, near 210 Hz "<<upper<<" dB\n";
        if(gains.first && gains.second)require(low>4. && upper<-5.,"Passive Low must boost the fundamental and cut above it");
        if(!gains.first)require(upper<-8.8 && low>upper,"Atten is broader and centred above the shelf");
        if(!gains.second)require(low>8. && low>upper,"Independent Passive Low boost");
        if(evidence!=File{} && gains.first)kick(evidence,bands,gains.second?"Kick-Boost-Atten":"Kick-Boost",package);
    }
    auto combined=Array<var>{makeBand(1,"passiveLow",60,0,1,12,9),makeBand(2,"bell",770,-6,2.4),
        makeBand(3,"bell",2800,5,1.8),makeBand(4,"highShelf",7600,-3)};
    for(int hz:{32000,44100,48000,96000}){
        const auto data=measure(package,combined,hz,true,worst,drawnWorst);
        if(evidence!=File{} && hz==44100){
            require(evidence.getChildFile("frequency-response-44100.json").replaceWithText(JSON::toString(data,true)),"Write measured graph comparison");
        }
        if(evidence!=File{} && hz==48000)kick(evidence,Array<var>{},"Kick-Dry",package);
    }
    std::cout<<"Worst graph vs measured magnitude: "<<worst<<" dB, between vertices "<<drawnWorst<<" dB\n";
    Chain mapped;mapped.prepare(rate,73);auto model=patch(combined);
    model["mods"].getArray()->add(object({{"id","lfo"},{"kind","lfo"},{"wave","square"},{"rate",.01},{"phase",.25},{"bipolar",false}}));
    model.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([{"from":"lfo","to":"equalizer","key":"band2.gainDb","depth":0.2},{"from":"lfo","to":"equalizer","key":"band3.gainDb","depth":0.25}])"));
    model.getDynamicObject()->setProperty("controls",JSON::parse(R"([{"id":"knob","type":"knob","name":"Band Gain","min":0,"max":100,"value":50,"maps":[{"node":"equalizer","key":"band2.freqHz","low":0,"high":1},{"node":"equalizer","key":"band4.gainDb","low":0,"high":1}]}])"));
    mapped.editPatch(model.clone());
    const auto bandMeters=mapped.graphStatus(true)["levels"]["equalizer"]["parameterMeters"];
    require(bandMeters.hasProperty("band2.gainDb") && bandMeters.hasProperty("band3.gainDb"),"Routing reports separate meters for each EQ band");
    model=mapped.patch().clone();model["mods"][0]["bands"].getArray()->remove(1);mapped.editPatch(model);
    const auto remainingMeters=mapped.graphStatus(true)["levels"]["equalizer"]["parameterMeters"];
    require(!remainingMeters.hasProperty("band2.gainDb") && remainingMeters.hasProperty("band3.gainDb"),"Removing an EQ band removes only its meter");
    auto saved=mapped.patch();require(saved["modRoutes"].size()==1 && saved["modRoutes"][0]["key"].toString()=="band3.gainDb","Keep the Band 3 LFO route");
    require(saved["controls"][0]["maps"].size()==1 && saved["controls"][0]["maps"][0]["key"].toString()=="band4.gainDb","Keep the Band 4 panel mapping");
    mapped.setControl("knob",75.);
    auto current=mapped.patch();require(std::abs((double)(*eqBand(current["mods"][0],3))["gainDb"]-9.)<1.e-5,"Surviving knob controls Band 4");
    // Restore DAW state and measure against an independent, unmodulated reference with the expected effective gains.
    auto fx=processor(mapped,package,rate);auto expected=current.clone();
    expected.getDynamicObject()->setProperty("modRoutes",Array<var>{});
    expected.getDynamicObject()->setProperty("controls",Array<var>{});
    eqBand(expected["mods"][0],2)->getDynamicObject()->setProperty("gainDb",14.);
    Chain check;check.prepare(rate,73);check.editPatch(expected);
    AudioBuffer<float> settle(2,rate/2);settle.clear();process(*fx,settle);AudioBuffer<float> ir(2,8192);
    ir.clear();ir.setSample(0,0,.5f);AudioBuffer<float> ref;ref.makeCopyOf(ir);process(*fx,ir);check.process(ref);
    for(int i=0;i<ir.getNumSamples();++i)require(std::abs(ir.getSample(0,i)-ref.getSample(0,i))<2.e-5,"Restored LFO must still modulate Band 3 audio");
    model=mapped.patch().clone();model["mods"][0]["bands"].getArray()->add(makeBand(2,"bell",400));mapped.editPatch(model);
    require(mapped.patch()["modRoutes"].size()==1 && mapped.patch()["controls"][0]["maps"].size()==1,"Re-adding Band 2 must not restore deleted routes");
    auto bypass=mapped.patch().clone();bypass["mods"][0].getDynamicObject()->setProperty("bypass",true);mapped.editPatch(bypass);
    b.makeCopyOf(reference);mapped.process(b);for(int ch=0;ch<2;++ch)
        require(std::equal(b.getReadPointer(ch),b.getReadPointer(ch)+b.getNumSamples(),reference.getReadPointer(ch)),"Bypassed EQ is dry");
}
