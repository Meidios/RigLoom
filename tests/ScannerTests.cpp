#include "Chain.h"
#include <iostream>

std::unique_ptr<juce::AudioPluginInstance> loadBouncePlugin(const juce::File&,const juce::String&);
void verifyNativeEffectCard(juce::AudioProcessor&,const juce::String&);
void verifyNativeEffectCard(juce::AudioProcessor&,const juce::String&,const juce::String&);

using namespace vstools;

namespace {
constexpr double gainsDb[]{-24.,-15.,-9.,0.,-22.,-16.,-11.,-3.};
constexpr float leftInput=.5f,rightInput=-.34f;
using Stereo=std::array<std::vector<float>,2>;

var scannerPatch(double scan,bool inverted=false,double depth=0.,int count=Scanner::fourInputs){
    Array<var> mods,links,routes;
    for(int i=0;i<count;++i){
        const auto id="input"+String(i+1);
        mods.add(object({{"id",id},{"kind","gain"},{"gainDb",gainsDb[i]}}));
        links.add(object({{"from","IN"},{"to",id}}));
        links.add(object({{"from",id},{"to","scan"},{"toPort",i}}));
    }
    mods.add(object({{"id","scan"},{"kind",count==Scanner::eightInputs?"scanner8":"scanner"},{"scan",scan},{"scanInverted",inverted}}));
    links.add(object({{"from","scan"},{"to","OUT"}}));
    if(depth!=0.){
        mods.add(object({{"id","lfo"},{"kind","lfo"},{"rate",1.},{"bipolar",true}}));
        routes.add(object({{"from","lfo"},{"to","scan"},{"key","scanCv"},{"depth",depth}}));
    }
    return object({{"mods",mods},{"links",links},{"modRoutes",routes},{"positions",object({})},{"controls",Array<var>{}}});
}

template<class Process> Stereo render(Process&& process,int frames,int block){
    Stereo audio;
    for(auto& channel:audio)channel.reserve(frames);
    for(int start=0;start<frames;start+=block){
        const int count=jmin(block,frames-start);
        AudioBuffer<float> buffer(2,count);
        FloatVectorOperations::fill(buffer.getWritePointer(0),leftInput,count);
        FloatVectorOperations::fill(buffer.getWritePointer(1),rightInput,count);
        MidiBuffer midi;
        process(buffer,midi);
        for(int ch=0;ch<2;++ch)audio[ch].insert(audio[ch].end(),buffer.getReadPointer(ch),buffer.getReadPointer(ch)+count);
    }
    return audio;
}
Stereo renderChain(Chain& chain,int frames,int block){
    return render([&](auto& audio,auto& midi){chain.process(audio,nullptr,false,&midi);},frames,block);
}

double inputGain(int port){return Decibels::decibelsToGain(gainsDb[port]);}
void expectSample(const Stereo& audio,int frame,double gain,const char* message){
    require(std::abs(audio[0][frame]-leftInput*gain)<2.e-6 && std::abs(audio[1][frame]-rightInput*gain)<2.e-6,message);
}

void verifyRouting(){
    Chain chain;
    chain.prepare(48000,127);
    for(int port=0;port<Scanner::fourInputs;++port){
        chain.editPatch(scannerPatch(port/3.));
        expectSample(renderChain(chain,480,127),479,inputGain(port),"Scanner isolates each stereo input");
    }
    for(int port=0;port<Scanner::fourInputs-1;++port){
        chain.editPatch(scannerPatch((port+.5)/3.));
        expectSample(renderChain(chain,480,127),479,(inputGain(port)+inputGain(port+1))*.5,"Scanner midpoint blends only adjacent inputs");
    }

    auto sparse=scannerPatch(2./3.);
    sparse["links"].getArray()->removeIf([](const var& edge){return edge["to"]==var("scan") && (int)edge["toPort"]==2;});
    chain.editPatch(sparse);
    expectSample(renderChain(chain,480,127),479,0.,"An unpatched input is silent without shifting port numbers");

    auto shared=scannerPatch(.42);
    for(auto& edge:*shared["links"].getArray())if(edge["to"]==var("scan"))edge.getDynamicObject()->setProperty("from","IN");
    chain.editPatch(shared);
    expectSample(renderChain(chain,480,127),479,1.,"A common signal on all ports retains unity gain during crossfade");
    const auto verifyRejected=[&](var invalid){
        bool rejected=false;
        try{chain.editPatch(std::move(invalid));}catch(const std::exception&){rejected=true;}
        require(rejected,"Scanner must reject invalid wiring");
        expectSample(renderChain(chain,127,127),126,1.,"Invalid edit keeps the sounding Scanner patch");
    };
    auto invalid=shared.clone();invalid["links"][1].getDynamicObject()->setProperty("toPort",4);verifyRejected(invalid);
    invalid=shared.clone();invalid["links"][1].getDynamicObject()->setProperty("toPort",.5);verifyRejected(invalid);
    invalid=shared.clone();invalid["links"][1].getDynamicObject()->setProperty("toPort",1);verifyRejected(invalid);
    invalid=scannerPatch(.5,false,.5);
    invalid["mods"].getArray()->add(object({{"id","other"},{"kind","lfo"}}));
    invalid["modRoutes"].getArray()->add(object({{"from","other"},{"to","scan"},{"key","scanCv"},{"depth",1.}}));
    verifyRejected(invalid);

    chain.editPatch(scannerPatch(1.));
    chain.graphStatus(true);
    renderChain(chain,768,127);
    const auto reading=chain.graphStatus(true)["levels"]["scan"]["scanner"];
    require(reading["inputs"].size()==4 && (int)reading["connectedInputs"]==0b1111 && std::abs((double)reading["position"]-1.)<1.e-8,
            "Report the live scan position and every port");
    for(int i=0;i<Scanner::fourInputs;++i){
        const auto& trace=reading["inputs"][i];
        require(trace.size()>2 && std::abs((double)trace[0]-rightInput*inputGain(i))<2.e-6 &&
                std::abs((double)trace[1]-leftInput*inputGain(i))<2.e-6,"Each scope reports its own left and right input extrema");
    }

    chain.editPatch(sparse);
    const auto sparseReading=chain.graphStatus(false)["levels"]["scan"]["scanner"];
    require((int)sparseReading["connectedInputs"]==0b1011 && (double)sparseReading["manualPosition"]==2./3.,
            "Read actual Scanner connections and the manual position without waiting for audio");

    auto unipolar=scannerPatch(.65,false,.5);
    unipolar["mods"][5].getDynamicObject()->setProperty("bipolar",false);
    const auto range=[&]{return chain.graphStatus(true)["levels"]["scan"]["scanner"]["modulationRange"];};
    chain.editPatch(unipolar.clone());
    auto span=range();
    require(std::abs((double)span["low"]-.65)<1.e-8 && (double)span["high"]==1.,"Scan CV range reaches the upper clamp");
    unipolar["mods"][4].getDynamicObject()->setProperty("scanInverted",true);
    chain.editPatch(unipolar.clone());
    span=range();
    require(std::abs((double)span["low"]-.15)<1.e-8 && std::abs((double)span["high"]-.65)<1.e-8,
            "Inverted unipolar CV extends below the manual Scan position");
    unipolar["mods"][5].getDynamicObject()->setProperty("bypass",true);
    chain.editPatch(unipolar);
    require(range().isVoid(),"A bypassed LFO contributes no Scan CV range");
}

void verifyNativeWiringHint(){
    Chain chain;
    chain.editPatch(JSON::parse(R"({
        "mods":[{"id":"scan","kind":"scanner","scan":0}],
        "links":[{"from":"IN","to":"scan","toPort":1},{"from":"scan","to":"OUT"}],
        "positions":{},"controls":[]
    })"));
    const auto connections=chain.exportConnections();
    require(!(bool)connections["blocked"] && connections["issues"].size()==0,"An empty selected Scanner input allows Save");
    const auto state=chain.snapshot("Sparse Scanner")->toString();
    std::unique_ptr<AudioProcessor> plugin(createPluginFilter());
    plugin->setStateInformation(state.toRawUTF8(),(int)state.getNumBytesAsUTF8());
    verifyNativeEffectCard(*plugin,"Scanner-4",String::fromUTF8("Input 1 Not connected"));
}

void verifySmoothing(int count){
    double largestStep=0.,largestGainChange=0.;
    for(int i=1;i<count;++i)largestGainChange=jmax(largestGainChange,std::abs(inputGain(i)-inputGain(i-1)));
    for(const int rate:{32000,48000,96000})for(const int block:{17,127,257}){
        Chain chain;
        chain.prepare(rate,block);
        chain.editPatch(scannerPatch(0.,false,0.,count));
        const auto initial=renderChain(chain,block,block);
        const auto moved=scannerPatch(1.,false,0.,count);
        chain.editPatch(moved.clone());
        const int frames=roundToInt(rate*.005)+2;
        const auto swept=renderChain(chain,frames,block);
        for(int ch=0;ch<2;++ch){
            double previous=initial[ch].back();
            const double amplitude=std::abs(ch==0?leftInput:rightInput);
            const double slope=1.5*(count-1)*amplitude*largestGainChange/(rate*.005);
            for(auto value:swept[ch]){
                const double delta=std::abs(value-previous);
                require(delta<=slope+1.e-6,"Scanner position slew bounds each sample change");
                if(count==Scanner::fourInputs)require(std::abs(value)>=std::abs(previous)-1.e-7,"A rising gain sequence stays monotonic");
                largestStep=jmax(largestStep,delta);previous=value;
            }
        }
        expectSample(swept,frames-1,inputGain(count-1),"The scan settles at the last channel after a full-span step");
        auto bypass=moved.clone();(*bypass["mods"].getArray())[count].getDynamicObject()->setProperty("bypass",true);
        chain.editPatch(bypass);
        const auto dry=renderChain(chain,frames,block);
        require(std::abs(dry[0][0]-swept[0].back())<.006,"Bypass begins with a crossfade");
        expectSample(dry,frames-1,inputGain(0),"Scanner bypass settles on Input 1");
        chain.editPatch(moved);
        expectSample(renderChain(chain,frames,block),frames-1,inputGain(count-1),"Leaving Bypass restores the current scan");
    }
    std::cout << "Scanner-" << count << " max adjacent sample change in a full-span step: " << largestStep << '\n';
}

void verifyModulationAndRecall(const File& bundle){
    constexpr int rate=48000;
    Chain chain;
    chain.prepare(rate,127);
    const auto model=scannerPatch(.5,false,.5);
    chain.editPatch(model.clone());
    const auto forward=renderChain(chain,rate,127);
    expectSample(forward,rate/4,inputGain(3),"Bipolar LFO rises to Input 4");
    expectSample(forward,3*rate/4,inputGain(0),"Bipolar LFO falls to Input 1");
    expectSample(forward,rate/2,(inputGain(1)+inputGain(2))*.5,"The scan returns to the fader midpoint at CV zero");
    const auto reversed=scannerPatch(.5,true,.5);
    chain.editPatch(reversed.clone());
    const auto inverse=renderChain(chain,rate,127);
    expectSample(inverse,rate/4,inputGain(0),"Inverted Scan CV rises toward Input 1");
    expectSample(inverse,3*rate/4,inputGain(3),"Inverted Scan CV falls toward Input 4");

    const auto doc=chain.snapshot("Scanner review");
    require(doc->getIntAttribute("version")==29,"Scanner writes snapshot format v29");
    Chain restored;
    restored.prepare(rate,17);
    restored.restore(*doc);
    const auto patch=restored.patch();
    require(patch["mods"][4]["scanInverted"]==var(true) && (double)patch["mods"][4]["scan"]==.5 &&
        (int)patch["links"][7]["toPort"]==3 && patch["modRoutes"][0]["key"]==var("scanCv") && (double)patch["modRoutes"][0]["depth"]==.5,
        "Snapshot restores the four port addresses, CV depth, scan and polarity");
    const auto after=renderChain(restored,rate,17);
    for(int ch=0;ch<2;++ch)for(int frame=0;frame<rate;++frame)
        require(std::abs(inverse[ch][frame]-after[ch][frame])<2.e-6,"Restored scanner matches across native block sizes");

    const auto state=doc->toString();
    std::unique_ptr<AudioProcessor> plugin;
    if(bundle!=File{})plugin=loadBouncePlugin(bundle,state);
    else{
        plugin.reset(createPluginFilter());
        plugin->setStateInformation(state.toRawUTF8(),(int)state.getNumBytesAsUTF8());
        verifyNativeEffectCard(*plugin,"Scanner-4");
    }
    plugin->prepareToPlay(rate,257);
    const auto hosted=render([&](auto& audio,auto& midi){plugin->processBlock(audio,midi);},rate,257);
    for(int ch=0;ch<2;++ch)for(int frame=0;frame<rate;++frame)
        require(std::abs(after[ch][frame]-hosted[ch][frame])<2.e-6,"The DAW processor restores and renders the same scan");
}

void verifyEightInputs(const File& bundle){
    constexpr int count=Scanner::eightInputs,rate=48000;
    Chain chain;
    chain.prepare(rate,127);
    for(int i=0;i<count;++i){
        chain.editPatch(scannerPatch(i/7.,false,0.,count));
        expectSample(renderChain(chain,512,127),511,inputGain(i),"Scanner-8 isolates every input on both channels");
        if(i+1<count){
            chain.editPatch(scannerPatch((i+.5)/7.,false,0.,count));
            expectSample(renderChain(chain,512,127),511,(inputGain(i)+inputGain(i+1))*.5,"Scanner-8 blends adjacent inputs");
        }
    }
    auto shared=scannerPatch(.65,false,0.,count);
    for(auto& edge:*shared["links"].getArray())if(edge["to"]==var("scan"))edge.getDynamicObject()->setProperty("from","IN");
    chain.editPatch(shared);
    expectSample(renderChain(chain,512,127),511,1.,"Scanner-8 preserves a shared signal at unity gain");
    chain.editPatch(scannerPatch(1.,false,0.,count));
    const auto reading=chain.graphStatus(false)["levels"]["scan"]["scanner"];
    require(reading["inputs"].size()==8 && (int)reading["connectedInputs"]==255 && !(bool)reading["modulated"],"Scanner-8 reports all inputs without a CV route");
    const auto doc=chain.snapshot("Scanner-8 review");
    require(doc->getIntAttribute("version")==54,"Scanner-8 snapshots use v54");
    Chain restored;
    restored.prepare(rate,17);restored.restore(*doc);
    expectSample(renderChain(restored,512,17),511,inputGain(7),"The eighth input survives portable recall");

    const auto state=doc->toString();
    std::unique_ptr<AudioProcessor> plugin;
    if(bundle!=File{})plugin=loadBouncePlugin(bundle,state);
    else{
        plugin.reset(createPluginFilter());
        plugin->setStateInformation(state.toRawUTF8(),(int)state.getNumBytesAsUTF8());
        verifyNativeEffectCard(*plugin,"Scanner-8");
    }
    plugin->prepareToPlay(rate,257);
    const auto hosted=render([&](auto& audio,auto& midi){plugin->processBlock(audio,midi);},512,257);
    expectSample(hosted,511,inputGain(7),"The DAW processor restores the eighth input");

    auto cv=scannerPatch(0.,false,0.,count);
    cv["mods"].getArray()->add(object({{"kind","midi"},{"id","keys"},{"ccs",Array<var>{74}}}));
    cv["modRoutes"].getArray()->add(object({{"from","keys"},{"fromPort",78},{"to","scan"},{"key","scanCv"},{"depth",1.}}));
    Chain withCc(true,true);withCc.prepare(rate,512);withCc.editPatch(cv);
    MidiBuffer midi;
    midi.addEvent(MidiMessage::controllerEvent(1,74,127),0);
    AudioBuffer<float> audio(2,512);audio.clear();
    withCc.process(audio,nullptr,false,&midi);
    const auto position=withCc.graphStatus(false)["levels"]["scan"]["scanner"];
    require((bool)position["modulated"] && (double)position["position"]==1.,"Scan CV reads the selected MIDI CC output");
}
}

void testScanner(const File& bundle){
    verifyRouting();verifySmoothing(Scanner::fourInputs);verifySmoothing(Scanner::eightInputs);
    verifyModulationAndRecall(bundle);verifyEightInputs(bundle);
    if(bundle==File{})verifyNativeWiringHint();
}
