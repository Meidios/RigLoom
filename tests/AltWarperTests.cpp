#include "Chain.h"
#include <iostream>

std::unique_ptr<juce::AudioPluginInstance> loadBouncePlugin(const juce::File&,const juce::String&);
void verifyNativeEffectCard(juce::AudioProcessor&,const juce::String&);

using namespace vstools;

namespace {
constexpr int rate = 48000, period = 480, frames = period * 14;
constexpr double pi = MathConstants<double>::pi;

var patch(const String& mode, double amount) {
    return object({
        {"mods",Array<var>{object({{"id","warp"},{"kind","altWarper"},{"warpMode",mode},{"warpAmount",amount}})}},
        {"links",JSON::parse(R"([{"from":"IN","to":"warp"},{"from":"warp","to":"OUT"}])")},
        {"controls",Array<var>{}},{"positions",object({})}
    });
}

void setWarp(var& model, const char* name, const var& value) {
    model["mods"][0].getDynamicObject()->setProperty(name,value);
}

AudioBuffer<float> source(int count, bool constant=false) {
    AudioBuffer<float> result(2,count);
    for(int i=0;i<count;++i){
        const double p=2.*pi*i/period;
        result.setSample(0,i,constant?.42f:(float)(.46*std::sin(p)+.15*std::cos(2.*p)+.09*std::sin(3.*p)));
        result.setSample(1,i,constant?-.27f:(float)(.31*std::cos(p+.4)+.17*std::sin(2.*p)));
    }
    return result;
}

template<class Process>
AudioBuffer<float> render(AudioBuffer<float> audio, int block, Process&& process) {
    for(int start=0;start<audio.getNumSamples();start+=block){
        AudioBuffer<float> chunk(audio.getArrayOfWritePointers(),2,start,jmin(block,audio.getNumSamples()-start));
        MidiBuffer midi;
        process(chunk,midi);
    }
    return audio;
}

AudioBuffer<float> render(Chain& chain, int block, int count=frames, bool constant=false) {
    return render(source(count,constant),block,[&](auto& audio,auto& midi){chain.process(audio,nullptr,false,&midi);});
}

double difference(const AudioBuffer<float>& a, const AudioBuffer<float>& b, int start=0) {
    double peak=0;
    for(int ch=0;ch<2;++ch)for(int i=start;i<a.getNumSamples();++i)
        peak=jmax(peak,std::abs((double)a.getSample(ch,i)-b.getSample(ch,i)));
    return peak;
}

double harmonic(const AudioBuffer<float>& audio, int bin) {
    double re=0,im=0;
    const int start=audio.getNumSamples()-4*period;
    for(int i=start;i<audio.getNumSamples();++i){
        const double p=2.*pi*i*bin/period,x=audio.getSample(0,i);
        re+=x*std::cos(p);
        im+=x*std::sin(p);
    }
    return 2.*std::hypot(re,im)/(4*period);
}

void verifyModes() {
    const auto& modes=AltWarper::modeIds();
    require(modes.size()==15,"All 15 Warp modes are registered");
    const auto input=source(frames);
    std::vector<AudioBuffer<float>> processed;
    for(int i=0;i<modes.size();++i){
        auto model=patch(modes[i],.83);
        Chain chain;
        chain.prepare(rate,127);
        chain.editPatch(model.clone());
        const int latency=chain.latency();
        require(latency>0,"Report the phase window lookahead");
        auto warped=render(chain,127);
        for(int ch=0;ch<2;++ch)for(int n=0;n<frames;++n)
            require(std::isfinite(warped.getSample(ch,n)) && std::abs(warped.getSample(ch,n))<=1.f,"Warp modes produce bounded stereo samples");
        for(const auto& other:processed)
            require(difference(warped,other,latency+period)>.005,"Each Warp mode has a distinct response");
        processed.push_back(std::move(warped));
        const bool centered=modes[i]=="bendBoth" || modes[i]=="asymBoth" || modes[i]=="oddEven";
        setWarp(model,"warpAmount",centered?.5:0.);
        chain.editPatch(model);
        chain.resetTimeEffects();
        const auto dry=render(chain,127);
        for(int ch=0;ch<2;++ch)for(int n=0;n<frames;++n)
            require(dry.getSample(ch,n)==(n<latency?0.f:input.getSample(ch,n-latency)),
                    "Neutral Warp is the original stereo signal at reported latency");
    }
    for(double amount:{0.,1.}){
        Chain chain;
        chain.prepare(rate,127);
        chain.editPatch(patch("oddEven",amount));
        const auto signal=render(chain,127);
        if(amount==0.)
            require(harmonic(signal,1)>.45 && harmonic(signal,2)<1.e-6,"Odd/Even suppresses the even harmonic at 0%");
        else
            require(harmonic(signal,2)>.149 && harmonic(signal,1)<1.e-6,"Odd/Even suppresses the odd harmonic at 100%");
    }
    Chain hold;
    hold.prepare(rate,127);
    hold.editPatch(patch("quantize",1.));
    const auto reduced=render(hold,127);
    int held=0;
    for(int i=frames-period+1;i<frames;++i)if(reduced.getSample(0,i)==reduced.getSample(0,i-1))++held;
    require(held>period*.8,"Quantize holds sample values within the phase window");

    Chain transient;
    transient.prepare(44100,511);
    transient.editPatch(patch("mirror",1.));
    AudioBuffer<float> attack(2,4096);
    attack.clear();
    Random noise(42);
    for(int i=0;i<440;++i)attack.setSample(0,64+i,.55f*(2.f*noise.nextFloat()-1.f)*std::exp(-i/90.f));
    const auto isolated=render(std::move(attack),511,[&](auto& audio,auto& midi){transient.process(audio,nullptr,false,&midi);});
    require(isolated.getMagnitude(0,0,4096)>.05f && isolated.getMagnitude(1,0,4096)==0.f,
            "Warp processes a broadband transient without crossing stereo channels");
}

void verifyTransitions() {
    Chain chain;
    chain.prepare(96000,23);
    auto model=patch("mirror",1.);
    chain.editPatch(model.clone());
    setWarp(model,"warpAmount",.73);
    chain.editPatch(model.clone());
    require((double)chain.graphStatus(false)["levels"]["warp"]["altWarperPlot"]["amount"]==.73,
            "Warp preview reflects edits when the host audio is stopped");
    setWarp(model,"warpAmount",1.);
    chain.editPatch(model.clone());
    const int latency=chain.latency(), ramp=480;
    const auto initial=render(chain,23,2*latency,true);
    require(initial.getSample(0,initial.getNumSamples()-1)==.42f,"Prime the stereo history before a live edit");
    setWarp(model,"warpMode","flip");
    chain.editPatch(model.clone());
    const auto changed=render(chain,23,ramp+1,true);
    float previous=.42f;
    for(int i=0;i<=ramp;++i){
        const auto next=changed.getSample(0,i);
        require(std::abs(next-previous)<.004f,"Mode change crossfades without dropping buffered audio");
        previous=next;
    }
    require(std::abs(previous+.42f)<1.e-6f,"Mode edit settles at full polarity inversion");
    setWarp(model,"bypass",true);
    chain.editPatch(model.clone());
    const auto bypassed=render(chain,23,ramp+1,true);
    require(chain.latency()==latency && std::abs(bypassed.getSample(0,0)+.42f)<.001 && bypassed.getSample(0,ramp)==.42f,
            "Bypass crossfades to latency-aligned dry audio");

    setWarp(model,"warpAmount",0.);
    setWarp(model,"bypass",false);
    model["links"].getArray()->add(object({{"from","IN"},{"to","OUT"}}));
    chain.prepare(rate,127);
    chain.editPatch(model);
    chain.resetTimeEffects();
    const auto combined=render(chain,127);
    const auto input=source(frames);
    for(int ch=0;ch<2;++ch)for(int i=chain.latency();i<frames;++i)
        require(combined.getSample(ch,i)==2.f*input.getSample(ch,i-chain.latency()),"Parallel branches are sample-aligned at the output");
}

void verifyLiveRoutingHistory() {
    for(const int sampleRate:{32000,48000,96000})for(const int block:{17,127,257}){
        Chain reference,edited;
        auto model=patch("flip",0.);
        model["mods"].getArray()->add(object({{"id","spare"},{"kind","gain"}}));
        model["links"].getArray()->add(object({{"from","IN"},{"to","OUT"}}));
        for(auto* chain:{&reference,&edited}){
            chain->prepare(sampleRate,block);
            chain->editPatch(model.clone());
            render(*chain,block,2*chain->latency()+11);
        }
        const int latency=reference.latency();
        require(latency>0,"The parallel test must exercise a non-empty compensation buffer");
        auto verify=[&](const String& description){
            const auto actual=render(edited,block,latency+29);
            const auto expected=render(reference,block,latency+29);
            require(edited.latency()==latency && difference(actual,expected)==0.,description);
        };
        auto& links=*model["links"].getArray();
        links.add(object({{"from","IN"},{"to","spare"}}));
        edited.editPatch(model.clone());verify("Adding an inaudible branch must not reset existing compensation");
        links.getReference(links.size()-1).getDynamicObject()->setProperty("from","warp");
        edited.editPatch(model.clone());verify("Rewiring an inaudible branch must not reset existing compensation");
        links.move(2,0);
        links.getReference(0).getDynamicObject()->setProperty("fromPort",0);
        links.getReference(0).getDynamicObject()->setProperty("toPort",0);
        edited.editPatch(model.clone());verify("Reordering links and normalizing port zero keep the same delay history");
        links.remove(links.size()-1);
        edited.editPatch(model.clone());verify("Disconnecting an inaudible branch keeps the delayed signal continuous");
        edited.removeNodes(Array<var>{"spare"});verify("Removing an unrelated node keeps the delayed signal continuous");
    }
    std::cout<<"Live routing: zero stereo sample error after add, rewire, reorder and remove at 3 rates and 3 block sizes.\n";
}

void verifyMappingsAndRestore(const File& bundle) {
    Chain chain;
    chain.prepare(rate,127);
    auto model=patch("remap2",.4162837);
    setWarp(model,"windowMs",9.837439);
    setWarp(model,"points",JSON::parse(R"([{"x":0,"y":0,"bend":0.12345},{"x":0.32,"y":0.73},{"x":1,"y":1}])"));
    model.getDynamicObject()->setProperty("controls",JSON::parse(R"([
        {"id":"knob","name":"Warp","type":"knob","min":0,"max":1,"value":0.4162837,
         "maps":[{"node":"warp","key":"warpAmount","low":0,"high":1}]}
    ])"));
    chain.editPatch(model.clone());
    const auto base=render(chain,127);
    chain.setControl("knob",.65);
    chain.resetTimeEffects();
    const auto moved=render(chain,127);
    require(difference(base,moved,chain.latency()+period)>.03,"Controller Amount mapping changes the processed audio");
    require(std::abs((double)chain.altWarperPlot("warp")["amount"]-.65)<1.e-6,"Controller Amount reaches the audio processor");

    model=chain.patch();
    model["mods"].getArray()->add(object({{"id","lfo"},{"kind","lfo"},{"rate",7.},{"bipolar",true}}));
    model.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([
        {"from":"lfo","to":"warp","key":"warpAmount","depth":0.31},
        {"from":"lfo","to":"warp","key":"windowMs","depth":0.15}
    ])"));
    chain.editPatch(model.clone());
    const auto doc=chain.snapshot("Alt Warper review");
    require(doc->getIntAttribute("version")==30,"Alt Warper writes snapshot format v30");
    auto read=[&](int block, bool verify){
        Chain restored;
        restored.prepare(rate,block);
        restored.restore(*doc);
        if(verify){
            const auto saved=restored.patch();
            const auto& warp=saved["mods"][0];
            require(warp["warpMode"]==var("remap2") && std::abs((double)warp["windowMs"]-9.837439)<1.e-9 &&
                    std::abs((double)warp["points"][0]["bend"]-.12345)<1.e-9 &&
                    saved["modRoutes"].size()==2 && saved["controls"][0]["maps"][0]["key"]==var("warpAmount"),
                    "Snapshot restores mode, precise Window, Remap curve and both mapping types");
        }
        const auto output=render(restored,block);
        if(verify){
            const auto live=restored.graphStatus(false)["levels"]["warp"]["altWarperPlot"];
            require(std::abs((double)live["amount"]-.65)>.02 && std::abs((double)live["windowMs"]-9.837439)>.1,
                    "The rendered Warp preview follows Amount and Window modulation");
        }
        return output;
    };
    const auto reference=read(127,true), smaller=read(17,false);
    require(difference(reference,moved,chain.latency()+period)>.03,"LFO modulation changes the connected stereo signal");
    require(difference(reference,smaller)<2.e-6,"Restored modulation is independent of host block size");

    const auto state=doc->toString();
    std::unique_ptr<AudioProcessor> plugin;
    if(bundle!=File{})plugin=loadBouncePlugin(bundle,state);
    else{
        plugin.reset(createPluginFilter());
        plugin->setStateInformation(state.toRawUTF8(),(int)state.getNumBytesAsUTF8());
        verifyNativeEffectCard(*plugin,"Alt Warper");
    }
    plugin->prepareToPlay(rate,257);
    require(plugin->getLatencySamples()==chain.latency(),"DAW host receives Alt Warper delay compensation");
    const auto hosted=render(source(frames),257,[&](auto& audio,auto& midi){plugin->processBlock(audio,midi);});
    require(difference(reference,hosted)<2.e-6,"DAW state restores the same stereo Warp");
}
}

void testAltWarper(const File& bundle) {
    verifyModes();
    verifyTransitions();
    verifyLiveRoutingHistory();
    verifyMappingsAndRestore(bundle);
}
