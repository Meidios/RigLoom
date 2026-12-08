#include "HostedStudio.h"
#include "EmbeddedEditor.h"
#include "RigLoomAppearance.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include "PanelArtwork.h"
#include "PanelSnapshots.h"
#include "PresetBrowser.h"
#include <iostream>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#include <windows.h>
#include <commctrl.h>
#include "EditorTransportKeys.h"

using namespace vstools;
extern thread_local bool rigLoomInstrument;
void testHostedWindowSize(const File& module);
std::unique_ptr<AudioPluginInstance> loadBouncePlugin(const File&,const String&);
std::unique_ptr<AudioPluginInstance> loadBouncePlugin(const File&,const String&,bool instrument);
void dispatchEditorTestFrame();
void testParameterPicking(const std::shared_ptr<Slot>&);
void verifyNativeEffectCard(AudioProcessor&,const String&);
namespace {
void expect(bool yes,const String& message) {if(!yes)throw std::runtime_error(message.toStdString());}
void closeTo(double actual,double expected,const String& label,double tolerance=1.e-5) {
    expect(std::abs(actual-expected)<tolerance,label+" expected "+String(expected,6)+" got "+String(actual,6));
}
var parse(const char* text){return JSON::parse(String::fromUTF8(text));}
var patch(var mods,var controls=Array<var>{}){
    return object({{"links",parse(R"([{"from":"IN","to":"OUT"}])")},{"positions",object({})},{"mods",mods},{"controls",controls}});
}
struct GainParameter final : HostedAudioProcessorParameter {
    float current=.35f;
    float getValue() const override{return current;}
    void setValue(float value) override{current=value;}
    float getDefaultValue() const override{return .35f;}
    String getParameterID() const override{return "gain";}
    String getName(int) const override{return "Gain";}
    String getLabel() const override{return {};}
    float getValueForText(const String& s) const override{return s.getFloatValue();}
};
struct Gain : AudioPluginInstance {
    GainParameter* gain;
    Gain(){auto p=std::make_unique<GainParameter>();gain=p.get();addHostedParameter(std::move(p));}
    void fillInPluginDescription(PluginDescription&) const override{}
    const String getName() const override{return "Test gain";}
    void prepareToPlay(double,int) override{} void releaseResources() override{}
    void processBlock(AudioBuffer<float>& b,MidiBuffer&) override{b.applyGain(gain->getValue());}
    bool acceptsMidi() const override{return false;}bool producesMidi() const override{return false;}
    double getTailLengthSeconds() const override{return 0;}
    int getNumPrograms() override{return 1;}int getCurrentProgram() override{return 0;}
    void setCurrentProgram(int) override{}const String getProgramName(int) override{return {};}
    void changeProgramName(int,const String&) override{}
    bool hasEditor() const override{return false;}AudioProcessorEditor* createEditor() override{return nullptr;}
    void getStateInformation(MemoryBlock&) override{}void setStateInformation(const void*,int) override{}
};
struct Render {
    double rate;int64 position=0;Slots slots;RoutePlan plan;MidiBuffer midi;
    bool playing=true;double bpm=120;
    Render(const var& model,double hz=1000,Slots effects={})
        : rate(hz),slots(std::move(effects)),plan(slots,model,512,hz){plan.modulation.install(nullptr,model,true);}
    std::vector<float> audio(int count,float input=1,int size=64){
        std::vector<float> result;
        for(int done=0;done<count;){
            int n=jmin(count-done,size);AudioBuffer<float> buffer(2,n);
            for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(buffer.getWritePointer(ch),input,n);
            BlockPlayHead head;head.position.setIsPlaying(playing);head.position.setBpm(bpm);
            head.position.setTimeInSamples(position);head.position.setTimeInSeconds(position/rate);
            head.position.setPpqPosition(position*bpm/(rate*60));
            plan.render(buffer,slots,midi,&head,512);
            result.insert(result.end(),buffer.getReadPointer(0),buffer.getReadPointer(0)+n);
            if(playing)position+=n;done+=n;
        }
        return result;
    }
    double value(const char* id){return plan.modulation.status()["levels"][id]["value"];}
};
var textPatch(const String& source) {
    auto model=patch(parse(R"([{"id":"text","kind":"textModulator","gates":["clock"]},{"id":"clock","kind":"trigger","beats":0.25},{"id":"mix","kind":"modMixer"}])"));
    model["mods"][0].getDynamicObject()->setProperty("text",source);
    model.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"text","to":"mix","key":"mix","depth":0.75}])"));
    return model;
}
void textTriggerSync(){
    auto model=textPatch(String::fromUTF8("9090，3030"));
    for(int block:{17,32,127}){
        Render clock(model);
        for(double expected:{1.,0.,1.,0.,0.,1./3,0.,1./3,0.,1.}){
            clock.audio(1);closeTo(clock.value("text"),expected,"Sixteenth-note start");
            clock.audio(124,1,block);closeTo(clock.value("text"),expected,"Hold through last sample");
        }
    }
    Render slow(model);slow.bpm=60;slow.audio(250);closeTo(slow.value("text"),1,"Host tempo");
    slow.audio(1);closeTo(slow.value("text"),0,"60 BPM boundary");
    auto* text=model["mods"][0].getDynamicObject();text->setProperty("text","09");
    text->setProperty("glide",.5);Render glide(model);
    glide.position=125;glide.audio(1);closeTo(glide.value("text"),0,"Glide starts from previous step");
    glide.audio(25);closeTo(glide.value("text"),.4,"Glide fraction");
    glide.audio(38);closeTo(glide.value("text"),1,"Glide holds target");
    glide.position=-125;glide.audio(64);closeTo(glide.value("text"),1,"Negative PPQ");
    text->setProperty("glide",0.);text->setProperty("text","930");
    auto* trigger=model["mods"][1].getDynamicObject();
    for(const auto mode:{"retrig","envelope"}){
        trigger->setProperty("mode",mode);Render transport(model);transport.playing=false;
        transport.audio(79);closeTo(transport.value("text"),0,"Wait for transport start");
        transport.playing=true;transport.audio(1);closeTo(transport.value("text"),1,"Start the text on the first playing sample");
        transport.audio(125);closeTo(transport.value("text"),1./3,"Next character");
        transport.audio(250);closeTo(transport.value("text"),String(mode)=="retrig"?1.:0.,"Loop or hold last character");
        transport.playing=false;transport.audio(1);
        transport.playing=true;transport.audio(1);closeTo(transport.value("text"),1,"Restart playback at the first character");
    }
    // Edit through the normal graph replacement path while the old loop is sounding.
    Chain chain;chain.prepare(1000,64);auto live=textPatch("93");chain.editPatch(live.clone());
    auto advance=[&](int samples){
        while(samples>0){int size=jmin(samples,61);AudioBuffer<float> b(2,size);b.clear();chain.process(b);samples-=size;}
        return double(chain.modStatus()["levels"]["text"]["value"]);
    };
    closeTo(advance(132),1./3,"Old loop in progress");
    for(const auto draft:{"45","601"}){
        live["mods"][0].getDynamicObject()->setProperty("text",draft);chain.editPatch(live.clone());
        closeTo(advance(1),1./3,"Do not interrupt current loop");
    }
    closeTo(advance(116),1./3,"Old loop last sample");
    closeTo(advance(1),2./3,"Latest draft begins on wrap");
    closeTo(advance(125),0.,"New second step");
    closeTo(advance(125),1./9,"New third step");
    live["mods"][0].getDynamicObject()->setProperty("text","");chain.editPatch(live.clone());
    closeTo(advance(125),0.,"Empty draft at next wrap");
    live["mods"][0].getDynamicObject()->setProperty("text","99");chain.editPatch(live.clone());
    closeTo(advance(1),1.,"Resume from empty text");
    live["mods"][0].getDynamicObject()->setProperty("text","30");
    live["mods"][0].getDynamicObject()->setProperty("glide",1.);chain.editPatch(live.clone());
    // The empty pattern was adopted on tick 5. The two-step replacement wraps on tick 7.
    closeTo(advance(249),1.,"Loop edit starts Glide from the sounding value");
    closeTo(advance(31),1.-(2./3)*(31./125),"Glide into replacement text");
    auto disconnected=textPatch("9");
    disconnected["mods"][0].getDynamicObject()->setProperty("gates",Array<var>{});
    Render silent(disconnected);silent.audio(257);closeTo(silent.value("text"),0.,"Disconnected clock");
}
void textChaos(){
    auto model=textPatch("9,9");
    auto* definition=model["mods"][0].getDynamicObject();
    definition->setProperty("chaos",1.);
    Render full(model);
    auto run=[](Render& graph,int samples){graph.audio(samples);return graph.value("text");};
    closeTo(run(full,63),.3439179286761114,"Chaos first target until half-step");
    closeTo(run(full,1),.6355642403517342,"Chaos secondary target at sample 63");
    closeTo(run(full,62),0.,"Comma remains a rest on Trigger boundary");
    closeTo(run(full,124),0.,"Rest has no secondary accent");
    closeTo(run(full,1),.5530043966780654,"Following glyph starts on time");
    closeTo(run(full,125),.1362970200293112,"Next loop varies");
    full.position=0;closeTo(run(full,1),.3439179286761114,"Seek reproduces same take");

    definition->setProperty("chaos",.5);Render mild(model);
    const auto expected=.5+.5*.3439179286761114;
    closeTo(run(mild,1),expected,"Half Chaos blends levels");
    closeTo(run(mild,124),expected,"Half Chaos retains the original rhythm");
    definition->setProperty("chaos",1.);
    definition->setProperty("glide",1.);Render smooth(model);
    closeTo(run(smooth,1),.30596094420416403,"Glide starts from previous cycle tail");
    closeTo(run(smooth,25),.30596094420416403+.4*(.3439179286761114-.30596094420416403),"Glide to first target");
    closeTo(run(smooth,75),.3439179286761114+.6*(.6355642403517342-.3439179286761114),"Glide to secondary target");
    definition->setProperty("glide",0.);
    model["mods"][1].getDynamicObject()->setProperty("mode","envelope");Render envelope(model);envelope.playing=false;
    closeTo(run(envelope,17),0.,"Chaos waits for Trigger");
    envelope.playing=true;
    closeTo(run(envelope,1),.3439179286761114,"Chaos restarts on transport start");
    closeTo(run(envelope,1000),.5839774106159218,"Envelope holds last Chaos target");
    closeTo(run(envelope,250),.5839774106159218,"Held endpoint stays stable");

    definition->setProperty("chaos",.87654321);
    model["mods"][1].getDynamicObject()->setProperty("mode","free");
    Chain original;original.editPatch(model);auto document=original.snapshot("Chaos");
    expect(document->getIntAttribute("version")==18,"Declare Chaos snapshot");
    Chain restored;restored.restore(*parseXML(document->toString()));
    auto saved=restored.patch();
    closeTo(saved["mods"][0]["chaos"],.87654321,"Recall precise Chaos amount",1.e-12);
    Render before(model),after(saved);
    for(int i=0;i<30;++i){
        before.audio(97,1,32);after.audio(97,1,17);
        closeTo(after.value("text"),before.value("text"),"Recall matches across block sizes");
        closeTo(after.value("mix"),.75*before.value("text"),"Chaos target mapping");
    }
    auto legacy=original.snapshot("Pre-Chaos");
    legacy->setAttribute("version",16);
    auto* payload=legacy->getChildByName("Patch");
    auto oldPatch=JSON::parse(payload->getAllSubText());
    oldPatch["mods"][0].getDynamicObject()->removeProperty("chaos");
    payload->deleteAllChildElements();payload->addTextElement(JSON::toString(oldPatch,true));
    restored.restore(*legacy);
    Render old(restored.patch());closeTo(run(old,1),1.,"v16 snapshot with no Chaos field");
    closeTo(run(old,125),0.,"v16 rest");
    expect(restored.snapshot("Unchanged")->getIntAttribute("version")==16,"Retain v16 when Chaos is unused");
    // A zero-valued Chaos macro must still declare support in the snapshot.
    definition->setProperty("chaos",0.);
    model.getDynamicObject()->setProperty("controls",parse(R"([{"id":"macro","type":"knob","name":"Chaos","min":0,"max":100,"value":0,"maps":[{"node":"text","key":"chaos","low":0,"high":1}]}])"));
    Chain mapped;mapped.prepare(1000,32);mapped.editPatch(model);
    expect(mapped.snapshot("Mapped")->getIntAttribute("version")==18,"Zero-valued Chaos mapping requires v18");
    AudioBuffer<float> sample(2,1);sample.clear();mapped.process(sample);
    closeTo(mapped.modStatus()["levels"]["text"]["value"],1.,"Zero Chaos preserves original target");
    mapped.setControl("macro",100);mapped.process(sample);
    closeTo(mapped.modStatus()["levels"]["text"]["value"],.3439179286761114,"Mapped Chaos updates mid-step");
}
void textChaosSeed(){
    auto model=textPatch("9,9");
    auto* node=model["mods"][0].getDynamicObject();
    node->setProperty("chaos",1.);
    Chain live;live.prepare(1000,32);
    auto setSeed=[&](int seed){node->setProperty("seed",seed);live.editPatch(model.clone());};
    AudioBuffer<float> sample(2,1);
    auto read=[&]{sample.clear();live.process(sample);return double(live.modStatus()["levels"]["text"]["value"]);};
    setSeed(1);const double legacy=read();closeTo(legacy,.3439179286761114,"Seed 1 preserves v18 Chaos");
    setSeed(0);closeTo(read(),.6614557889594529,"Seed zero is a distinct take");
    setSeed(42);closeTo(read(),.38739618954567656,"Seed 42 selects another take");
    setSeed(1);closeTo(read(),legacy,"Changing Seed back restores the same take");
    setSeed(2147483647);closeTo(read(),.5798729848558867,"Maximum Seed");

    // Check both the recalled node and the mapped signal over several loops.
    node->setProperty("glide",.43);setSeed(42);
    auto snap=live.snapshot("Selected Seed");expect(snap->getIntAttribute("version")==19,"Seeded snapshot version");
    Chain restored;restored.restore(*parseXML(snap->toString()));
    expect((int)restored.patch()["mods"][0]["seed"]==42,"Exact integer Seed recalled");
    Render before(model),after(restored.patch());
    for(int i=0;i<64;++i){
        before.audio(37,1,17);after.audio(37,1,32);
        closeTo(after.value("text"),before.value("text"),"Recall seeded steps, splits and Glide");
        closeTo(after.value("mix"),.75*before.value("text"),"Recall seeded modulation mapping");
    }
    setSeed(1);auto old=live.snapshot("Old Chaos");
    expect(old->getIntAttribute("version")==18,"Default Seed keeps v18");
    auto* payload=old->getChildByName("Patch");auto patch=JSON::parse(payload->getAllSubText());
    patch["mods"][0].getDynamicObject()->removeProperty("seed");
    payload->deleteAllChildElements();payload->addTextElement(JSON::toString(patch,true));
    restored.restore(*old);
    expect((int)restored.patch()["mods"][0]["seed"]==1,"Older snapshot defaults to Seed 1");
    Render oldRun(restored.patch()),reference(model);
    oldRun.audio(611);reference.audio(611);closeTo(oldRun.value("text"),reference.value("text"),"v18 take preserved");
    node->setProperty("glide",0.);node->setProperty("chaos",0.);setSeed(42);
    closeTo(read(),1.,"Chaos zero ignores Seed");
    expect(live.snapshot("Prepared Seed")->getIntAttribute("version")==19,"Preserve chosen Seed while Chaos is zero");
    node->setProperty("chaos",1.);node->setProperty("seed",1);
    model.getDynamicObject()->setProperty("controls",parse(R"([{"id":"macro","type":"knob","name":"Seed","min":0,"max":100,"value":0,"maps":[{"node":"text","key":"seed","low":0,"high":1}]}])"));
    live.editPatch(model.clone());expect(live.snapshot("Mapped Seed")->getIntAttribute("version")==19,"Declare Seed mapping");
    live.setControl("macro",100);closeTo(read(),.5798729848558867,"Seed mapping invalidates current step");
    live.setControl("macro",0);closeTo(read(),.6614557889594529,"Seed mapping switches take mid-step");
}
void textSnapshotRecall(){
    const String source=String::fromUTF8("９雨雨👩🏽‍🚀éé，。\r\n𠮷<&");
    auto model=textPatch(source);
    const double amount=.123456789;
    model["mods"][0].getDynamicObject()->setProperty("glide",amount);
    Chain original;original.editPatch(model);auto snapshot=original.snapshot("Text");
    expect(snapshot->getIntAttribute("version")==16,"Text snapshot version");
    auto xml=parseXML(snapshot->toString());expect(bool(xml),"Serialized XML parses");
    Chain restored;restored.restore(*xml);const auto patch=restored.patch();
    const auto& node=patch["mods"][0];
    expect(node["text"].toString()==source && (int)node["algorithmVersion"]==1,"Restore exact Unicode text and algorithm");
    closeTo(node["glide"],amount,"Full Glide precision",1.e-12);
    expect(node["gates"][0].toString()=="clock" && patch["modRoutes"][0]["to"].toString()=="mix","Restore graph wiring");
    Render before(original.patch()),after(patch);
    std::vector<double> values;
    for(int i=0;i<15;++i){
        for(int n:{1,7,117}){
            before.audio(n,1,32);after.audio(n,1,17);
            closeTo(after.value("text"),before.value("text"),"Same restored waveform");
            closeTo(after.value("mix"),.75*before.value("text"),"Restored target receives saved depth");
        }
        values.push_back(after.value("text"));
    }
    closeTo(values[0],1.,"Fullwidth digit");closeTo(values[1],values[2],"Repeated glyph");
    closeTo(values[1],.17898826212133007,"Algorithm v1 Han reference");
    closeTo(values[3],.23349203849991132,"Algorithm v1 Emoji reference");
    closeTo(values[4],values[5],"Equivalent NFC graphemes");
    PanelArtwork artwork;
    artwork.theme=JSON::parse(String::fromUTF8(BinaryData::theme_json,BinaryData::theme_jsonSize))["dark"];
    auto preview=node.clone();preview.getDynamicObject()->setProperty("textValues",Array<var>{1.,0.,1./3});
    expect(artwork.drawing(artwork.call("bridgeModTrace",{preview,artwork.theme}))!=nullptr,"Native Text Modulator preview");
    for(int i=6;i<=10;++i)closeTo(values[i],0.,"Comma, sentence stop and CRLF");
    closeTo(values[14],1.,"Emoji and supplementary Han occupy one step");
    auto invalid=patch.clone();invalid["mods"][0].getDynamicObject()->setProperty("algorithmVersion",2);
    bool rejected=false;try{restored.editPatch(invalid);}catch(const std::exception&){rejected=true;}
    expect(rejected,"Unknown text algorithm is rejected");
}
void randomModulator(){
    auto model=patch(parse(R"([{"id":"rng","kind":"random","rate":10},{"id":"other","kind":"random","rate":10}])"));
    auto runStep=[](Render& r,int count){r.audio(count);return r.value("rng");};
    Render free(model);const double first=runStep(free,1);
    expect(first>=0 && first<=1 && first!=free.value("other"),"Independent unipolar Random streams");
    closeTo(runStep(free,99),first,"Hold until next clock tick");
    const double second=runStep(free,1);expect(first!=second,"Free-running Random advances");
    auto* random=model["mods"][0].getDynamicObject();
    random->setProperty("correlation",1.);Render hold(model);closeTo(runStep(hold,510),first,"Full feedback holds first draw");
    random->setProperty("correlation",-1.);Render alternate(model);closeTo(runStep(alternate,101),1-first,"Negative feedback mirrors");
    random->setProperty("correlation",0.);random->setProperty("slew",1.);Render smooth(model);
    closeTo(runStep(smooth,150),(first+second)*.5,"Smoothing spans one clock period");
    random->setProperty("slew",0.);random->setProperty("bipolar",true);random->setProperty("amount",.25);
    Render scaled(model);closeTo(runStep(scaled,1),.25*(2*first-1),"Bipolar Amount");
    random->setProperty("unit","bar");random->setProperty("rate",.5);
    Render bars(model);auto barStart=runStep(bars,1);closeTo(runStep(bars,999),barStart,"Half bar at 120 BPM");
    expect(runStep(bars,1)!=barStart,"Bar clock advances");
    model["mods"].getArray()->add(parse(R"({"id":"clock","kind":"trigger","unit":"hz","rate":5,"mode":"envelope"})"));
    random->setProperty("gates",Array<var>{"clock"});
    model.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"rng","to":"otherMix","key":"mix","depth":1}])"));
    model["mods"].getArray()->add(parse(R"({"id":"otherMix","kind":"modMixer"})"));
    Chain chain;chain.editPatch(model);auto snap=chain.snapshot("Random");
    expect(snap->getIntAttribute("version")==14,"Random snapshot version");
    Chain restored;restored.restore(*snap);Render ext(restored.patch());ext.playing=false;
    closeTo(runStep(ext,1300),0,"External clock waits for first trigger");
    ext.plan.modulation.audition("clock",true);
    closeTo(runStep(ext,1500),barStart,"One trigger produces one held value");
    ext.plan.modulation.audition("clock",false);ext.plan.modulation.audition("clock",true);
    closeTo(runStep(ext,1),.25*(2*second-1),"External retrigger advances independently of local Rate");
    closeTo(ext.value("otherMix"),ext.value("rng"),"Restored Random drives modulation target");
    random->setProperty("amount",0.);Render silent(model);silent.plan.modulation.audition("clock",true);
    closeTo(runStep(silent,1),0,"Zero Amount");
    auto mapped=patch(parse(R"([{"id":"rng","kind":"random","bipolar":true}])"),
        parse(R"([{"id":"level","type":"knob","name":"Level","min":0,"max":100,"value":100,"maps":[{"node":"rng","key":"amount","low":0,"high":1}]}])"));
    Chain controls;controls.prepare(1000,32);controls.editPatch(mapped);
    AudioBuffer<float> block(2,8);block.clear();controls.process(block);
    controls.setControl("level",30);controls.process(block);
    closeTo(controls.modStatus()["levels"]["rng"]["value"],.3*(2*first-1),"Mapped Amount updates held Random output");
    auto bypass=controls.patch();bypass["mods"][0].getDynamicObject()->setProperty("bypass",true);
    controls.editPatch(bypass);controls.process(block);
    closeTo(controls.modStatus()["levels"]["rng"]["value"],0,"Random bypass silences modulation");
}
void spectrumFollower(){
    auto model=patch(parse(R"([{"id":"s","kind":"spectrumFollower","attack":0,"release":0},{"id":"mix","kind":"modMixer"}])"));
    model.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"s","to":"mix","key":"mix","depth":1}])"));
    Chain chain;chain.prepare(48000,256);
    auto apply=[&]{chain.editPatch(model.clone());};apply();
    int frame=0;
    auto feed=[&](double bass,double treble,int blocks=32){
        AudioBuffer<float> block(2,256);
        for(int b=0;b<blocks;++b){
            for(int i=0;i<256;++i,++frame){
                double t=frame*MathConstants<double>::twoPi/48000.;
                float x=float(bass*std::sin(93.75*t)+treble*std::sin(1500*t));
                block.setSample(0,i,x);block.setSample(1,i,-x);
            }
            const float tail=block.getSample(1,255);chain.process(block);
            closeTo(block.getSample(1,255),tail,"Tap preserves main audio");
        }
        auto status=chain.modStatus()["levels"];double value=status["s"]["value"];
        closeTo(status["mix"]["value"],value,"Spectrum modulation routing");return value;
    };
    closeTo(feed(.1,0),(-23.0103+48)/36,"Absolute in-band stereo RMS",.002);
    closeTo(feed(0,.1),0,"Out-of-band rejection");
    auto* item=model["mods"][0].getDynamicObject();item->setProperty("mode","share");
    apply();closeTo(feed(.2,.2),.5,"Equal powers",.001);
    closeTo(feed(.02,.02),.5,"Gain-independent band share",.001);
    closeTo(feed(.0001,0),0,"Band Share silence gate");
    auto reading=chain.graphStatus(false)["levels"]["s"];
    expect(reading["spectrum"].size()==SpectrumFollower::columns,"Spectrum frame reaches editor");
    feed(0,.2);reading=chain.graphStatus(false)["levels"]["s"];
    const auto& bins=*reading["spectrum"].getArray();
    int peak=0;for(int i=1;i<bins.size();++i)if(double(bins[i])>double(bins[peak]))peak=i;
    const double peakHz=20*std::pow(1000.,(peak+.5)/bins.size());
    expect(double(bins[peak])>.6 && peakHz>1250 && peakHz<1750,"Live spectrum locates the test tone");
    feed(0,0);
    item->setProperty("attack",120);item->setProperty("release",160);apply();
    const double rising=feed(.2,0,16);expect(rising>0 && rising<.8,"Attack smoothing");
    feed(.2,0,256);const double falling=feed(0,0,32);expect(falling>.2 && falling<.9,"Release smoothing");
    auto snapshot=chain.snapshot("Spectrum Follower");expect(snapshot->getIntAttribute("version")==15,"Spectrum snapshot version");
    chain.restore(*snapshot);closeTo(feed(.1,.1,256),.5,"Restored detector and route",.002);
    item->setProperty("listen","");apply();closeTo(feed(.1,0),0,"Disconnected audio tap");
    item->setProperty("listen","IN");item->setProperty("bypass",true);apply();
    closeTo(feed(.2,0),0,"Spectrum bypass");

    // Inverse stereo cancels in Mid and survives in Side. The tap must respect its port.
    model["mods"].getArray()->add(parse(R"({"id":"split","kind":"msSplit"})"));
    model["links"].getArray()->add(parse(R"({"from":"IN","to":"split"})"));
    item->setProperty("listen","split");item->setProperty("listenPort",1);
    item->setProperty("bypass",false);item->setProperty("attack",0);item->setProperty("release",0);
    apply();closeTo(feed(.1,0),1,"Side tap selected",.001);
    item->setProperty("listenPort",0);apply();closeTo(feed(.1,0),0,"Mid tap selected");
    item->setProperty("listenPort",1);item->setProperty("lowHz",1000);item->setProperty("highHz",2000);
    apply();closeTo(feed(.1,0),0,"Edited band excludes bass");
    closeTo(feed(0,.1),1,"Edited band captures treble",.001);
    chain.restore(*chain.snapshot("Side band"));closeTo(feed(0,.1),1,"Split port and range restored",.001);
}
void modulationInvert(){
    auto model=patch(parse(R"([{"id":"negative","kind":"invert"},{"id":"positive","kind":"invert"},
                              {"id":"source","kind":"follower","smooth":0}])"));
    model.getDynamicObject()->setProperty("modRoutes",parse(R"([
        {"from":"source","to":"negative","key":"input","depth":1},
        {"from":"negative","to":"positive","key":"input","depth":1}])"));
    Render run(model);
    for(float x:{0.f,.37f,1.f}){
        run.audio(65,x);
        closeTo(run.value("negative"),-x,"Invert positive modulation");
        closeTo(run.value("positive"),x,"Invert negative modulation");
    }
    model["mods"][0].getDynamicObject()->setProperty("bypass",true);
    model["modRoutes"][0].getDynamicObject()->setProperty("depth",.5);
    Chain chain;chain.editPatch(model);auto snapshot=chain.snapshot("Invert");
    expect(snapshot->getIntAttribute("version")==13,"Invert snapshot version");
    Chain restored;restored.restore(*snapshot);
    Render bypass(restored.patch());bypass.audio(65,.8f);
    closeTo(bypass.value("negative"),.4,"Restored bypass passes mapped input");
    closeTo(bypass.value("positive"),-.4,"Restored downstream inversion");
    auto rejects=[&](const var& invalid){
        try{restored.editPatch(invalid);}catch(const std::exception&){return true;}
        return false;
    };
    for(const auto* key:{"links","midiLinks"}){
        auto invalid=model.clone();
        invalid.getDynamicObject()->setProperty(key,parse(R"([{"from":"IN","to":"negative"}])"));
        expect(rejects(invalid),"Reject non-modulation input");
    }
    auto invalid=model.clone();invalid["mods"][0].getDynamicObject()->setProperty("gates",parse(R"(["@beat"])"));
    expect(rejects(invalid),"Reject Gate input");
    invalid=model.clone();invalid["modRoutes"].getArray()->add(invalid["modRoutes"][0].clone());
    expect(rejects(invalid),"Reject duplicate Invert input");
    model["modRoutes"].getArray()->clear();Render disconnected(model);disconnected.audio(65);
    closeTo(disconnected.value("positive"),0,"Disconnected Invert outputs zero");
}
void modulationRoutePolarity(){
    auto model=patch(parse(R"([
        {"id":"lfo","kind":"lfo","wave":"saw","phase":0.2},
        {"id":"legacy","kind":"modMixer"},{"id":"uni","kind":"modMixer"},{"id":"bi","kind":"modMixer"},
        {"id":"f","kind":"filter"},{"id":"env","kind":"ar"}
    ])"),parse(R"([{"id":"cut","name":"Cutoff","type":"knob","min":0,"max":100,"value":50,
                     "maps":[{"node":"f","key":"cutoffHz","low":0,"high":1}]}])"));
    model.getDynamicObject()->setProperty("modRoutes",parse(R"([
        {"from":"lfo","to":"legacy","key":"mix","depth":1},
        {"from":"lfo","to":"uni","key":"mix","depth":1},
        {"from":"lfo","to":"bi","key":"mix","depth":1},
        {"from":"lfo","to":"f","key":"cutoffHz","depth":0},
        {"from":"env","to":"f","key":"resonance","depth":0}
    ])"));
    Chain chain;chain.prepare(1000,512);chain.editPatch(model);
    auto before=chain.snapshot("Follow source");
    expect(before->getIntAttribute("version")<55,"Legacy mappings retain the original snapshot version");
    const auto& routes=model["modRoutes"];
    chain.editModRoute(routes[1],object({{"polarity","unipolar"}}));
    chain.editModRoute(routes[2],object({{"polarity","bipolar"},{"depth",-0.5}}));
    expect(!chain.modRoute(routes[0]).hasProperty("polarity"),"Editing one route does not change its siblings");
    auto checkWave=[&](const var& modelToRender,bool sourceIsBipolar){
        Render run(modelToRender);
        run.audio(1);
        closeTo(run.value("legacy"),sourceIsBipolar?-.6:.2,"Follow source uses its saved polarity");
        closeTo(run.value("uni"),.2,"Unipolar and bipolar share one LFO waveform");
        closeTo(run.value("bi"),.3,"Negative depth reverses explicit bipolar modulation");
    };
    checkWave(chain.patch(),true);
    const auto withOverride=chain.snapshot("Per-route polarity");
    expect(withOverride->getIntAttribute("version")==55,"An explicit route polarity requires v55");
    Chain restored;restored.restore(*withOverride);
    checkWave(restored.patch(),true);
    auto reranged=restored.patch();
    reranged["mods"][0].getDynamicObject()->setProperty("bipolar",false);
    checkWave(reranged,false);
    reranged["mods"][0].getDynamicObject()->setProperty("bypass",true);
    Render silent(reranged);silent.audio(1);
    closeTo(silent.value("uni"),0.,"A bypassed LFO is silent in unipolar mode");
    closeTo(silent.value("bi"),0.,"A bypassed LFO is silent in bipolar mode");

    expect(chain.panelMeters()["cut"].isVoid(),"A zero-depth mapping does not show a range");
    chain.editModRoute(routes[3],object({{"depth",0.2},{"polarity","unipolar"}}));
    auto meters=chain.graphStatus(true)["levels"]["f"]["parameterMeters"]["cutoffHz"];
    closeTo(double(meters["high"])-double(meters["low"]),.2,"An in-place route edit updates the configured range");
    expect(chain.panelMeters().hasProperty("cut"),"A Panel meter follows a mapping activated in place");
    auto rejects=[&](const var& route,const var& settings){
        try{chain.editModRoute(route,settings);}catch(const std::exception&){return true;}
        return false;
    };
    expect(rejects(routes[3],object({{"depth",1.1}})) &&
           rejects(routes[4],object({{"depth",.2},{"polarity","bipolar"}})),
           "Reject invalid depth and unsupported polarity atomically");
    closeTo(chain.modRoute(routes[4])["depth"],0.,"A rejected edit preserves the previous depth");
    chain.editModRoute(routes[3],object({{"depth",0.},{"polarity",var()}}));
    expect(!chain.modRoute(routes[3]).hasProperty("polarity") && !chain.panelMeters().hasProperty("cut"),
           "Returning to Follow Source and zero depth clears the range");
    restored.restore(*before);
    expect(!restored.modRoute(routes[1]).hasProperty("polarity"),"Reading a legacy snapshot does not introduce an override");
}
void shapers(){
    auto mods=parse(R"([
        {"id":"src","kind":"follower","smooth":0},
        {"id":"ch","kind":"chebyshev","order":2},
        {"id":"ds","kind":"distortion","driveDb":6.0206},
        {"id":"hc","kind":"hardClip","driveDb":12.0412},
        {"id":"q","kind":"quantizer","stepDb":-6.0206},
        {"id":"w","kind":"wavefolder","driveDb":12.0412},
        {"id":"t","kind":"transfer","aa":false,"points":[{"x":0,"y":1,"step":true},{"x":0.7,"y":0},{"x":1,"y":0}]},
        {"id":"c","kind":"curve","points":[{"x":0.25,"y":0.25},{"x":0.75,"y":0.75}]}
    ])");
    auto model=patch(mods);Array<var> routes;
    for(int i=1;i<mods.size();++i)routes.add(object({{"from","src"},{"to",mods[i]["id"]},{"key","input"},{"depth",1.}}));
    routes.add(object({{"from","c"},{"to","fx"},{"key","id:gain"},{"depth",.5}}));
    auto fx=std::make_shared<Slot>();fx->id="fx";fx->fx=std::make_unique<Gain>();
    model.getDynamicObject()->setProperty("modRoutes",routes);
    Render r(model,48000,{fx});r.audio(640,.375f,37);
    closeTo(r.value("ch"),2*.375*.375-1,"Chebyshev polynomial");
    closeTo(r.value("ds"),.75/1.375,"Soft distortion");
    closeTo(r.value("hc"),1.,"Hard clipping");
    closeTo(r.value("q"),.5,"Quantizer resolution");
    closeTo(r.value("w"),.5,"Fold positive overload");
    closeTo(r.value("t"),1.,"Transfer holds the step");
    closeTo(r.value("c"),.375,"Curve remaps input");
    closeTo(fx->fx->getParameters()[0]->getValue(),.35+.375*.5,"Shaper reaches a hosted parameter");
    r.audio(128,1.f);closeTo(r.value("t"),-1.,"Transfer endpoint");closeTo(r.value("c"),.5,"Curve clamps above movable endpoint");

    auto multi=model.clone();
    multi["mods"][7].getDynamicObject()->setProperty("points",parse(R"([{"x":0.25,"y":0.25},{"x":0.5,"y":0.25,"bend":0.25},{"x":0.75,"y":0.75}])"));
    Render piecewise(multi,48000,{fx});piecewise.audio(128,.375f);
    closeTo(piecewise.value("c"),.0625,"Curve applies the bend of the segment after an interior point");

    // A jump from zero to one across a hard clip at x=.25 averages to .875 with ADAA.
    r.audio(64,0.f);r.audio(1,1.f);closeTo(r.value("hc"),.875,"Anti-aliased clip integral",.001);
    model["mods"][3].getDynamicObject()->setProperty("aa",false);
    model["mods"][1].getDynamicObject()->setProperty("dcBlock",true);
    Render toggled(model,48000,{fx});toggled.audio(64,0.f);toggled.audio(1,1.f);
    closeTo(toggled.value("hc"),1.,"AA off uses direct curve");
    toggled.audio(48000,1.f);closeTo(toggled.value("ch"),0.,"DC Block removes constant modulation",.00002);
    routes.removeLast();routes.getReference(6).getDynamicObject()->setProperty("from","w");
    model.getDynamicObject()->setProperty("modRoutes",routes);
    Chain chain;chain.editPatch(model);
    auto document=chain.snapshot("Shapers");expect(document->getIntAttribute("version")==7,"Shaper format version");
    Chain restored;restored.restore(*document);restored.prepare(48000,128);
    AudioBuffer<float> audio(2,128);
    for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(audio.getWritePointer(ch),.375f,128);
    restored.process(audio);closeTo(restored.modStatus()["levels"]["c"]["value"],.5,"Restored Wavefolder to Curve chain");
    auto cycle=restored.patch();
    (*cycle["modRoutes"].getArray())[4].getDynamicObject()->setProperty("from","c");
    bool rejected=false;try{restored.editPatch(cycle);}catch(const std::exception&){rejected=true;}
    expect(rejected,"Shaper cycle rejected");
}
void shaperAudioRouting(){
    auto model=patch(parse(R"([{"id":"f","kind":"follower","smooth":0},{"id":"clip","kind":"hardClip","driveDb":12.0411998266},
        {"id":"identity","kind":"curve","points":[{"x":0,"y":0},{"x":1,"y":1}]},{"id":"tap","kind":"follower","listen":"identity","smooth":0}])"));
    auto* graph=model.getDynamicObject();
    graph->setProperty("links",parse(R"([{"from":"IN","to":"clip"},{"from":"clip","to":"identity"},{"from":"identity","to":"OUT"}])"));
    graph->setProperty("modRoutes",parse(R"([{"from":"f","to":"identity","key":"input","depth":1},{"from":"identity","to":"clip","key":"input","depth":1}])"));
    graph->setProperty("analyzers",parse(R"([{"id":"meter","kind":"peak","source":"identity"}])"));
    Render r(model,48000);
    AudioBuffer<float> audio(2,1);
    auto sample=[&](float left){
        audio.setSample(0,0,left);audio.setSample(1,0,-.125f);
        r.plan.render(audio,r.slots,r.midi,nullptr,512);
    };
    sample(0.f);sample(1.f);
    closeTo(audio.getSample(0,0),.875,"Left channel antialiased clip");
    closeTo(audio.getSample(1,0),-.5,"Independent right channel history");
    closeTo(r.value("clip"),.84375/.875,"Independent modulation history with reverse modulation routing");
    closeTo(r.value("tap"),.875,"Follower reads processed Shaper audio");
    var meters=object({});CriticalSection lock;r.plan.analysis.appendReadings(meters,lock);
    closeTo(meters["meter"]["l"],Decibels::gainToDecibels(.875),"Left meter after Shaper");
    closeTo(meters["meter"]["r"],Decibels::gainToDecibels(.5),"Right meter after Shaper");
    Chain chain;auto m=chain.patch();auto* g=m.getDynamicObject();
    g->setProperty("mods",parse(R"([{"id":"s","kind":"chebyshev","order":2}])"));
    chain.editPatch(m);
    expect(chain.exportConnections()["issues"].size()==0 && chain.snapshot("Mod only")->getIntAttribute("version")==7,
           "An unwired audio pair is optional in a modulation-only preset");
    g->setProperty("links",parse(R"([{"from":"s","to":"OUT"}])"));chain.editPatch(m);
    chain.prepare(48000,32);audio.clear();chain.process(audio);
    closeTo(audio.getSample(0,0),0,"An unconnected audio input cannot emit a DC signal");
}
void envelopes(){
    auto p=patch(parse(R"([
      {"id":"a","kind":"adsr","attack":10,"decay":20,"sustain":0.25,"release":20,"gates":["key"]},
      {"id":"b","kind":"ad","attack":10,"decay":20,"gates":["key"]},
      {"id":"c","kind":"ar","attack":10,"release":20,"gates":["key"]}])"),
      parse(R"([{"id":"key","name":"Hold","type":"button","min":-7,"max":-2,"value":-7,"maps":[]}])"));
    Render r(p);r.audio(3);closeTo(r.value("a"),0,"idle");
    r.plan.modulation.panel("key",true);r.audio(10);
    closeTo(r.value("a"),1,"ADSR attack");closeTo(r.value("b"),1,"AD attack");closeTo(r.value("c"),1,"AR attack");
    r.audio(21);closeTo(r.value("a"),.25,"sustain");closeTo(r.value("b"),0,"one-shot finishes");closeTo(r.value("c"),1,"AR hold");
    r.plan.modulation.panel("key",false);r.audio(10);
    closeTo(r.value("a"),.125,"ADSR release");closeTo(r.value("c"),.5,"AR release");
    r.audio(12);r.plan.modulation.audition("b",true);r.plan.modulation.audition("b",false);
    r.audio(5);closeTo(r.value("b"),.5,"tap between callbacks");r.audio(30);closeTo(r.value("b"),0,"tap completes");
}
void acousticGates(){
    auto p=patch(parse(R"([
      {"id":"env","kind":"ar","attack":0,"release":0,"gates":["det"]},
      {"id":"random","kind":"sh","phaseMode":"reset","seed":17,"gates":["det"]},
      {"id":"det","kind":"follower","threshold":-12,"hysteresis":6,"hold":5,"smooth":0}])"));
    Render r(p);r.audio(4,0);auto idle=r.value("random");
    r.audio(16,.5f);closeTo(r.value("det"),.5,"continuous follower");closeTo(r.value("env"),1,"threshold opened gate");
    auto first=r.value("random");expect(first!=idle,"S/H changed on transient");
    r.audio(22,.2f);closeTo(r.value("env"),1,"hysteresis");closeTo(r.value("random"),first,"S/H holds");
    r.audio(4,0);closeTo(r.value("env"),1,"hold time");r.audio(5,0);closeTo(r.value("env"),0,"gate rearmed");
    r.audio(12,.9f);expect(r.value("random")!=first,"second step independent");
    Render again(p);again.audio(2,0);again.audio(5,.8f);closeTo(again.value("random"),first,"repeatable event seed");
}
void beatGridTiming(){
    for(const auto& row:beatGrid){
        const double length=beatLength(row.value);
        expect(length>=1./64 && length<=16,"Beat grid bounds");
        closeTo(arpBeatValue(row.rate,false),row.value,"Rate ID matches shared grid");
        closeTo(arpBeatValue(row.interval,true),row.value,"Interval ID matches shared grid");
        for(const auto& spec:builtinControls)if(spec.isDivision()){
            const double code=spec.scale==BuiltinControl::division?row.value:
                spec.scale==BuiltinControl::arpRateDivision?row.rate:row.interval;
            closeTo(spec.fromNormalized(spec.toNormalized(code)),code,"Mapped beat choice round trip");
        }
    }
    closeTo(beatLength(-4.,3.),12.,"Four bars in 3/4");
    closeTo(beatLength(4.,3.),4.,"Whole note in 3/4");
    closeTo(arpBeatValue(20,false),8.,"Legacy ARP rate");
    closeTo(arpBeatValue(12,true),-16.,"Legacy ARP retrigger");
    auto model=patch(parse(R"([{"id":"tr","kind":"trigger","unit":"beat","beats":-4},
        {"id":"l","kind":"lfo","wave":"saw","bipolar":false,"gates":["tr"]},
        {"id":"ar","kind":"ar","gates":["@beat"],"clockBeats":-1,"attack":0,"release":0}])"));
    Chain stored;stored.editPatch(model.clone());
    auto xml=stored.snapshot("Bar timing");expect(xml->getIntAttribute("version")==46,"Extended timing declares v46");
    stored.restore(*xml);closeTo(stored.patch()["mods"][0]["beats"],-4.,"Host bars survive recall");
    Render r(model);r.position=4000;r.audio(1);
    closeTo(r.value("l"),.5,"Trigger four-bar midpoint");
    closeTo(r.value("ar"),1.,"Beat Pulse at measure boundary");
    r.position=5100;r.audio(1);closeTo(r.value("ar"),0.,"Beat Pulse duty within measure");
    StereoDelay::Settings settings;settings.beats=-4;settings.mix=1;settings.feedback=0;
    StereoDelay delay(8000,settings);delay.setTempo(120,3);
    closeTo(delay.seconds(120),6.,"Four-bar delay in 3/4");
    for(int i=0;i<=48000;++i){
        float left=i==0?.5f:0.f,right=0;delay.frame(left,right);
        if(i==24000 || i==48000)closeTo(left,i==48000?.5:0.,"Long synchronized delay impulse");
    }
}
void clocksAndCurves(){
    auto p=patch(parse(R"([
      {"id":"clock","kind":"ar","attack":0,"release":0,"gates":["@beat"],"clockBeats":0.5,"width":0.5},
      {"id":"play","kind":"ar","attack":0,"release":0,"gates":["@play"]},
      {"id":"shape","kind":"curves","unit":"beat","beats":1,"phaseMode":"timeline","bipolar":false,"points":[{"x":0,"y":0},{"x":1,"y":1}]},
      {"id":"sh","kind":"sh","phaseMode":"timeline","unit":"beat","beats":0.25,"seed":31},
      {"id":"wave","kind":"wavetable","phaseMode":"timeline","rate":1,"bipolar":false,"index":0},
      {"id":"env","kind":"segments","mode":"hold","duration":1000,"loopEnd":1,"points":[{"x":0,"y":0},{"x":0.4,"y":1},{"x":1,"y":0}]}])"));
    Render r(p);r.audio(125);closeTo(r.value("clock"),1,"eighth-note high");
    r.audio(1);closeTo(r.value("clock"),0,"eighth-note duty");r.audio(125);closeTo(r.value("clock"),1,"eighth-note next pulse");
    closeTo(r.value("shape"),.5,"PPQ curve");closeTo(r.value("wave"),1,"wave table sine frame");
    r.plan.modulation.setBuiltinParameter(4,"index",0,1./3);r.position=250;r.audio(1);closeTo(r.value("wave"),.5,"interpolated table index");
    auto repeat=r.value("sh");r.position=250;r.audio(1);closeTo(r.value("sh"),repeat,"timeline random seek");
    r.bpm=60;r.position=250;r.audio(1);closeTo(r.value("shape"),.25,"tempo change");
    r.playing=false;r.audio(1);closeTo(r.value("play"),0,"transport stop");
    r.plan.modulation.audition("env",true);r.audio(200);auto mid=r.value("env");expect(mid>.49&&mid<.51,"segments initial ramp");
    r.plan.modulation.audition("env",false);r.audio(1);closeTo(r.value("env"),mid,"early release continuity");
    r.audio(610);closeTo(r.value("env"),0,"segments release end");
    for(auto mode:{"once","loop","pingpong"}){
        auto test=p.clone();test["mods"][5].getDynamicObject()->setProperty("mode",mode);
        Render curve(test);curve.plan.modulation.audition("env",true);curve.audio(1200);const auto v=curve.value("env");
        if(String(mode)=="once")closeTo(v,0,"one-shot end");else expect(v>=0&&v<=1,"bounded loop");
        curve.plan.modulation.audition("env",false);curve.audio(1020);closeTo(curve.value("env"),0,"loop release");
    }

    auto choices=patch(parse(R"([{"id":"cv","kind":"follower","smooth":0},
        {"id":"lfo","kind":"lfo","unit":"beat","beats":0.46,"bipolar":false,"phase":0.75},
        {"id":"trigger","kind":"trigger","unit":"beat","beats":1}])"));
    choices.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"cv","to":"lfo","key":"bipolar","depth":0.8},
        {"from":"cv","to":"lfo","key":"beats","depth":0.2},{"from":"cv","to":"trigger","key":"beats","depth":1}])"));
    Chain chain;chain.prepare(48000,64);chain.editPatch(choices.clone());
    auto renderChoices=[&](float input){
        AudioBuffer<float> block(2,64);
        for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(block.getWritePointer(ch),input,64);
        chain.process(block);return chain.graphStatus(true)["levels"].clone();
    };
    auto zero=renderChoices(0.f);
    auto active=renderChoices(1.f);
    const auto before=zero["lfo"]["parameterMeters"],after=active["lfo"]["parameterMeters"];
    expect(before["bipolar"].hasProperty("effectiveChoice") && (double)before["bipolar"]["effectiveChoice"]==0.,
           "Routing reports an active Unipolar option");
    closeTo(before["beats"]["effectiveChoice"],.46,"Zero CV preserves a legacy Beat Division");
    closeTo(after["bipolar"]["effectiveChoice"],1.,"Routing reports the applied Bipolar option");
    expect((double)active["lfo"]["value"]<-.9,"The oscillator uses the reported polarity");
    closeTo(after["beats"]["effectiveChoice"],8./3,"Routing reports the snapped LFO division");
    closeTo(active["trigger"]["parameterMeters"]["beats"]["effectiveChoice"],-4.,"Trigger reaches four host bars on the shared grid");
    closeTo(chain.patch()["mods"][1]["beats"],.46,"The applied division never overwrites the base");
    choices["mods"][0].getDynamicObject()->setProperty("bypass",true);
    chain.editPatch(choices);
    expect(renderChoices(1.f)["lfo"]["parameterMeters"].isVoid(),"Bypassed CV clears the live options");
}
void triggerModule(){
    auto model=patch(parse(R"([
        {"id":"wave","kind":"lfo","wave":"saw","bipolar":false,"rate":3,"gates":["clock"]},
        {"id":"gate","kind":"ar","attack":0,"release":0,"gates":["clock","@play"]},
        {"id":"clock","kind":"trigger","mode":"free","unit":"beat","beats":1,"gates":["trigger-button"]}
    ])"),parse(R"([{"id":"trigger-button","type":"button","buttonMode":"trigger","name":"Trigger","min":0,"max":1,"value":0,"maps":[]}])"));
    model.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"IN","to":"OUT"}])"));
    auto& clock=*model["mods"][2].getDynamicObject();
    Render free(model);free.position=125;free.midi.addEvent(MidiMessage::noteOn(1,60,.8f),0);
    free.audio(1);closeTo(free.value("wave"),.25,"Free follows PPQ and ignores notes");
    free.position=625;free.bpm=60;free.playing=false;free.audio(20);
    closeTo(free.value("wave"),.625,"Free seeks and holds at stopped transport");
    closeTo(free.value("gate"),0,"Free closes gate on stop");
    clock.setProperty("mode","retrig");clock.setProperty("unit","hz");clock.setProperty("rate",10.);
    Render retrig(model);retrig.playing=false;
    retrig.audio(37);closeTo(retrig.value("wave"),0,"Retrig waits for transport start");
    retrig.midi.addEvent(MidiMessage::noteOn(2,52,.8f),7);
    retrig.midi.addEvent(MidiMessage::noteOn(3,64,.9f),55);
    retrig.midi.addEvent(MidiMessage::noteOff(3,64),58);
    retrig.audio(64);
    closeTo(retrig.value("wave"),0,"MIDI input does not start Retrig");
    expect(retrig.midi.getNumEvents()==3,"Trigger leaves routed MIDI events intact");retrig.midi.clear();
    retrig.position=275;retrig.playing=true;retrig.audio(1);
    closeTo(retrig.value("wave"),0,"Retrig starts from phase zero at an off-grid playback position");
    retrig.audio(25);closeTo(retrig.value("wave"),.25,"Retrig advances at the selected Hz");
    retrig.position=1700;retrig.audio(101);closeTo(retrig.value("wave"),.26,"Seeking during continuous playback keeps the running cycle");
    retrig.playing=false;retrig.audio(5);
    retrig.playing=true;retrig.audio(1);closeTo(retrig.value("wave"),0,"Retrig restarts after stopping");
    clock.setProperty("mode","envelope");
    Render once(model);once.playing=false;once.audio(1);
    once.playing=true;once.audio(1);
    closeTo(once.value("wave"),0,"Envelope starts at first point when playback starts");
    closeTo(once.value("gate"),1,"Envelope opens its connected gate");
    once.audio(25);closeTo(once.value("wave"),.25,"Envelope uses clock Rate");
    once.audio(200);closeTo(once.value("wave"),1,"Envelope holds its final value");closeTo(once.value("gate"),0,"One-shot end releases gate");
    once.midi.addEvent(MidiMessage::noteOn(1,60,.8f),0);once.audio(1);once.midi.clear();
    closeTo(once.value("wave"),1,"MIDI input does not restart a completed Envelope");
    once.playing=false;once.audio(1);
    once.playing=true;once.audio(1);closeTo(once.value("wave"),0,"Envelope re-arms on the next playback start");
    once.playing=false;once.audio(5);
    once.plan.modulation.panel("trigger-button",true);once.audio(2);
    closeTo(once.value("wave"),.01,"A Panel button restarts the one-shot while stopped");
    Chain saved,restored;saved.editPatch(model);restored.restore(*saved.snapshot("Trigger"));
    const auto again=restored.patch()["mods"];
    expect(again[2]["mode"].toString()=="envelope" && (double)again[2]["rate"]==10.
        && again[0]["gates"][0].toString()=="clock" && again[1]["gates"][0].toString()=="clock"
        && again[2]["gates"][0].toString()=="trigger-button","Trigger settings, Panel button and fan-out restored");
}
void triggerOutputModes(const File& bundle={}){
    constexpr double sampleRate=1024;
    auto model=patch(parse(R"([
        {"id":"clock","kind":"trigger","mode":"free","unit":"beat","beats":1},
        {"id":"env","kind":"ar","attack":0,"release":0,"gates":["clock"]},
        {"id":"amp","kind":"gain"}
    ])"));
    model.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"amp"},{"from":"amp","to":"OUT"}])"));
    model.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"env","to":"amp","key":"amplitude","depth":1}])"));
    model.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"IN","to":"OUT"}])"));
    auto& clock=*model["mods"][0].getDynamicObject();
    Chain saved,restored;
    saved.editPatch(model);
    const auto legacy=saved.snapshot("Legacy Gate");
    expect(legacy->getIntAttribute("version")<43,"Gate retains its snapshot version");
    restored.restore(*legacy);
    Render gate(restored.patch(),sampleRate);
    const auto held=gate.audio(1200,1,17);
    for(int i=0;i<(int)held.size();++i)closeTo(held[i],i%512<256?1.:0.,"Legacy Gate duty cycle");

    clock.setProperty("outputMode","trigger");
    saved.editPatch(model);
    const auto pulse=saved.snapshot("Trigger Pulse");
    expect(pulse->getIntAttribute("version")==43,"Declare the new Trigger output in snapshots");
    restored.restore(*pulse);
    expect(restored.patch()["mods"][0]["outputMode"]==var("trigger"),"Restore Trigger output");
    std::vector<float> expected(1200);
    for(int sample:{0,512,1024})expected[sample]=1.f;
    for(int block:{17,127,512})
        expect(Render(restored.patch(),sampleRate).audio(1200,1,block)==expected,"Free emits one sample per cycle through a connected AR");
    Render stopped(model,sampleRate);stopped.playing=false;
    expect(stopped.audio(32)==std::vector<float>(32),"Free emits no pulse while stopped");

    Render pulseAfterEdit(restored.patch(),sampleRate);
    auto gateModel=restored.patch();gateModel["mods"][0].getDynamicObject()->setProperty("outputMode","gate");
    Render midGate(gateModel,sampleRate);midGate.audio(128);
    pulseAfterEdit.position=midGate.position;
    pulseAfterEdit.plan.modulation.install(&midGate.plan.modulation,model,false);
    std::vector<float> switched(430);switched[512-128]=1.f;
    expect(pulseAfterEdit.audio(430)==switched,"Switching a running Gate to Trigger waits for the next edge");

    clock.setProperty("unit","hz");clock.setProperty("rate",8.);
    for(bool repeats:{false,true}){
        clock.setProperty("mode",repeats?"retrig":"envelope");
        std::vector<float> expectedStart(328);expectedStart[0]=1.f;
        if(repeats)expectedStart[128]=expectedStart[256]=1.f;
        for(int block:{17,127,328}){
            Render transport(model,sampleRate);transport.playing=false;
            expect(transport.audio(32)==std::vector<float>(32),"No transport pulse before playback");
            transport.position=901;transport.playing=true;
            transport.midi.addEvent(MidiMessage::noteOn(1,60,.8f),9);
            expect(transport.audio(328,1,block)==expectedStart,"Transport pulses start at sample zero and follow the selected repeat mode");
            transport.midi.clear();transport.playing=false;transport.audio(1);
            transport.playing=true;
            expect(transport.audio(328,1,block)==expectedStart,"Stop and resume emits the same pulse sequence");
        }
    }

    Chain edited;edited.prepare(sampleRate,512);edited.editPatch(model.clone());
    auto process=[&](int size,AudioPlayHead* head){
        AudioBuffer<float> audio(2,size);
        for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(audio.getWritePointer(ch),1.f,size);
        edited.process(audio,head);
        return std::vector<float>(audio.getReadPointer(0),audio.getReadPointer(0)+size);
    };
    expect(process(16,nullptr)==std::vector<float>(16),"The fallback Free timeline does not synthesize transport start");
    BlockPlayHead host;host.position.setIsPlaying(true);host.position.setTimeInSamples(300);
    AudioBuffer<float> flush(2,0);edited.process(flush,&host);
    std::vector<float> initial(32);initial[0]=1.f;
    expect(process(32,&host)==initial,"First observed playing block starts the Trigger");
    auto changed=model.clone();changed["mods"].getArray()->add(parse(R"({"id":"unrelated","kind":"ad"})"));
    edited.editPatch(changed);host.position.setTimeInSamples(332);
    std::vector<float> continued(128);continued[96]=1.f;
    expect(process(128,&host)==continued,"Rebuilding the graph during playback preserves the running Trigger phase");

    if(bundle!=File{}){
        saved.editPatch(model);
        BlockPlayHead packagedHost;
        auto plugin=loadBouncePlugin(bundle,saved.snapshot("Transport Trigger")->toString());
        plugin->setPlayHead(&packagedHost);plugin->prepareToPlay(48000,32);
        const auto render=[&](bool playing,int64 position){
            packagedHost.position.setIsPlaying(playing);packagedHost.position.setTimeInSamples(position);
            AudioBuffer<float> audio(2,32);MidiBuffer midi;
            for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(audio.getWritePointer(ch),1.f,32);
            plugin->processBlock(audio,midi);
            return std::vector<float>(audio.getReadPointer(0),audio.getReadPointer(0)+32);
        };
        const std::vector<float> silence(32);
        expect(render(false,5000)==silence && render(true,5000)==initial && render(true,5032)==silence,
            "Packaged VST3 starts the pulse once when the host starts playing");
        expect(render(false,5000)==silence && render(true,5000)==initial,
            "Packaged VST3 restarts the pulse when host playback resumes");
        plugin->releaseResources();plugin->setPlayHead(nullptr);
    }
}
void audioTargets(){
    auto model=patch(parse(R"([{"id":"osc","kind":"lfo","rate":5},{"id":"wet","kind":"follower","listen":"fx","smooth":0}])"));
    model.getDynamicObject()->setProperty("controls",parse(R"([{"id":"dial","type":"knob","maps":[{"node":"fx","key":"id:gain","low":1,"high":0}]}])"));
    model.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"fx"},{"from":"fx","to":"OUT"}])"));
    auto routes=parse(R"([{"from":"osc","to":"fx","key":"id:gain","depth":0.1}])");
    model.getDynamicObject()->setProperty("modRoutes",routes);
    auto slot=std::make_shared<Slot>();slot->id="fx";slot->fx=std::make_unique<Gain>();
    Render r(model,48000,{slot});auto audio=r.audio(9600,1,511);
    for(int i=0;i<(int)audio.size();++i){
        double phase=(i-i%Modulation::quantum)*5./48000;
        closeTo(audio[i],.35+.1*std::sin(MathConstants<double>::twoPi*phase),"rendered gain");
    }
    closeTo(r.value("wet"),audio.back(),"downstream branch tap");
    CriticalSection meterLock;
    const auto dial=r.plan.modulation.panelMeters(meterLock)["dial"];
    closeTo(dial["low"],.55,"inverted meter lower bound");closeTo(dial["high"],.75,"inverted meter upper bound");
    closeTo(dial["value"],1-audio.back(),"meter tracks the last gain actually applied to audio");
    auto slot2=std::make_shared<Slot>();slot2->id="fx";slot2->fx=std::make_unique<Gain>();
    Render different(model,48000,{slot2});expect(audio==different.audio(9600,1,37),"buffer-independent render");
    auto* param=slot->fx->getParameters()[0];r.plan.modulation.setBase(param,.6);r.audio(100);closeTo(r.plan.modulation.baseOf(param),.6,"macro base");
    param->beginChangeGesture();param->setValueNotifyingHost(.42f);r.audio(100);
    closeTo(r.plan.modulation.panelMeters(meterLock)["dial"]["value"],.58,"meter follows the vendor editing gesture");
    closeTo(param->getValue(),.42,"vendor editor gesture");param->endChangeGesture();
    closeTo(r.plan.modulation.baseOf(param),.42,"vendor editor base");r.plan.modulation.setBase(param,.6);
    auto saved=object({});r.plan.modulation.writeBases(saved);closeTo(saved["modBases"][0]["value"],.6,"persisted underlying base");
    auto empty=patch(Array<var>{});RoutePlan replacement({slot},empty,512,48000);
    r.plan.modulation.restoreRemoved(replacement.modulation);closeTo(param->getValue(),.6,"disconnect restores base");
    routes.getArray()->add(parse(R"({"from":"wet","to":"fx","key":"id:gain","depth":-0.5})"));
    model.getDynamicObject()->setProperty("modRoutes",routes);
    bool cycle=false;try{Render bad(model,48000,{slot});}catch(const std::exception&){cycle=true;}
    expect(cycle,"reject feedback through follower and mapped parameter");
}
void combinedSources(){
    auto p=patch(parse(R"([{"id":"pos","kind":"lfo","wave":"square"},{"id":"neg","kind":"lfo","wave":"square"}])"));
    p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"fx"},{"from":"fx","to":"OUT"}])"));
    p.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"pos","to":"fx","key":"id:gain","depth":0.45},{"from":"neg","to":"fx","key":"id:gain","depth":-0.2}])"));
    auto s=std::make_shared<Slot>();s->id="fx";s->fx=std::make_unique<Gain>();
    Render sum(p,48000,{s});closeTo(sum.audio(48).back(),.6,"sum positive and negative depths around base");
    sum.plan.modulation.setBase(s->fx->getParameters()[0],.95);closeTo(sum.audio(48).back(),1,"clamp last");
    for(auto w:{"sine","triangle","saw","square"}){
        auto m=object({{"id","w"},{"kind","lfo"},{"wave",w},{"rate",1},{"bipolar",false},{"phaseMode","reset"}});
        Render wave(patch(Array<var>{m}));wave.audio(251);
        double y=String(w)=="triangle"?.5:String(w)=="saw"?.25:1.;
        closeTo(wave.value("w"),y,String("quarter-cycle ")+w);
        wave.plan.modulation.audition("w",true);wave.audio(1);
        double origin=String(w)=="sine"?.5:String(w)=="square"?1:0;
        closeTo(wave.value("w"),origin,"retrigger phase");
    }
}
void mixers(){
    auto p=patch(parse(R"([{"id":"bus","kind":"audioMixer"},{"id":"sum","kind":"modMixer"},
        {"id":"osc","kind":"lfo","wave":"square"},{"id":"env","kind":"follower","listen":"IN","smooth":0},
        {"id":"tap","kind":"follower","listen":"bus","smooth":0}])"));
    p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"bus","gainDb":-6},
        {"from":"IN","to":"fx"},{"from":"fx","to":"bus"},{"from":"bus","to":"OUT"}])"));
    p.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"osc","to":"sum","key":"mix","depth":0.75},
        {"from":"env","to":"sum","key":"mix","depth":-1},{"from":"sum","to":"fx","key":"id:gain","depth":0.5}])"));
    auto fx=std::make_shared<Slot>();fx->id="fx";fx->fx=std::make_unique<Gain>();
    testParameterPicking(fx);
    Render r(p,48000,{fx});
    const double expected=.5*(Decibels::decibelsToGain(-6.)+.35+.125);
    for(auto v:r.audio(113,.5f,37))closeTo(v,expected,"parallel audio and modulation mixes");
    closeTo(r.value("sum"),.25,"signed mixer inputs");closeTo(r.value("tap"),expected,"audio mixer tap");
    expect(!(bool)r.plan.exportConnections(r.slots)["blocked"],"mixer reaches output");
    auto switched=p.clone();
    auto checkMix=[&](double audio,double modulation){
        auto slot=std::make_shared<Slot>();slot->id="fx";slot->fx=std::make_unique<Gain>();
        Render mix(switched,48000,{slot});
        mix.audio(64,.5f);
        closeTo(mix.value("sum"),modulation,"Modulation Mixer solo and mute");
        closeTo(mix.value("tap"),audio,"Audio Mixer solo and mute");
    };
    const double direct=.5*Decibels::decibelsToGain(-6.);
    switched["links"][0].getDynamicObject()->setProperty("solo",true);
    switched["modRoutes"][0].getDynamicObject()->setProperty("solo",true);
    checkMix(direct,.75);
    switched["links"][2].getDynamicObject()->setProperty("solo",true);
    switched["modRoutes"][1].getDynamicObject()->setProperty("solo",true);
    checkMix(expected,.25);
    switched["links"][2].getDynamicObject()->setProperty("mute",true);
    switched["modRoutes"][0].getDynamicObject()->setProperty("mute",true);
    checkMix(direct,-.5);
    switched["links"][0].getDynamicObject()->setProperty("mute",true);
    switched["modRoutes"][1].getDynamicObject()->setProperty("mute",true);
    checkMix(0,0);
    p["links"][0].getDynamicObject()->setProperty("gainDb",-60.);
    r.plan.modulation.restoreRemoved(RoutePlan({fx},patch(Array<var>{}),512,48000).modulation);
    Render muted(p,48000,{fx});closeTo(muted.audio(1,.5f).front(),.5*(.35+.125),"mute mixer channel");
    p["modRoutes"].getArray()->add(parse(R"({"from":"sum","to":"sum","key":"mix","depth":1})"));
    bool rejected=false;try{Render invalid(p,48000,{fx});}catch(const std::exception&){rejected=true;}
    expect(rejected,"reject mixer feedback");
    Chain c;auto standalone=patch(parse(R"([{"id":"m","kind":"audioMixer"}])"));
    standalone.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"m","gainDb":-9},{"from":"m","to":"OUT"}])"));
    c.editPatch(standalone);auto snap=c.snapshot("mixer");expect(snap->getIntAttribute("version")==5,"mixer snapshot version");
    Chain restored;restored.restore(*snap);closeTo(restored.patch()["links"][0]["gainDb"],-9,"mixer snapshot gain");
    restored.prepare(48000,128);auto next=restored.patch();next["links"][0].getDynamicObject()->setProperty("gainDb",-60.);
    restored.editPatch(next);AudioBuffer<float> ramp(2,300);
    FloatVectorOperations::fill(ramp.getWritePointer(0),1.f,300);FloatVectorOperations::fill(ramp.getWritePointer(1),-.5f,300);
    restored.process(ramp,nullptr);closeTo(ramp.getSample(0,0),Decibels::decibelsToGain(-9.),"mixer fader starts at previous gain");
    closeTo(ramp.getSample(0,299),0,"mixer mute after ramp");
    for(int i=0;i<300;++i)closeTo(ramp.getSample(1,i),-.5*ramp.getSample(0,i),"coherent stereo fader");
    standalone["links"][0].getDynamicObject()->setProperty("mute",true);
    c.editPatch(standalone);auto saved=c.snapshot("mute");
    expect(saved->getIntAttribute("version")==47,"switched mixer snapshot version");
    Chain recalled;recalled.restore(*saved);
    expect((bool)recalled.patch()["links"][0]["mute"],"mixer mute restored");
    closeTo(recalled.patch()["links"][0]["gainDb"],-9,"mute preserves the fader");
}
void audioUtilities(){
    auto model=patch(parse(R"([{"kind":"gain","id":"g"},{"kind":"lrSplit","id":"s"},{"kind":"audioMixer","id":"bus"},
          {"kind":"follower","id":"listen","listen":"s","listenPort":1,"smooth":0}])"));
    auto* graph=model.getDynamicObject();
    graph->setProperty("links",parse(R"([{"from":"IN","to":"g"},{"from":"g","to":"s"},{"from":"s","to":"bus"},
        {"from":"s","fromPort":1,"to":"bus"},{"from":"bus","to":"OUT"}])"));
    graph->setProperty("analyzers",parse(R"([{"id":"meter","kind":"peak","name":"Right","source":"s","sourcePort":1,
        "bounds":{"x":0,"y":0,"width":100,"height":100}}])"));
    auto samples=[](float left,float right,int size=301){
        AudioBuffer<float> b(2,size);
        FloatVectorOperations::fill(b.getWritePointer(0),left,size);
        FloatVectorOperations::fill(b.getWritePointer(1),right,size);
        return b;
    };
    for(auto kind:{"lrSplit","msSplit"}){
        model["mods"][1].getDynamicObject()->setProperty("kind",kind);
        for(int solo:{0,1,2}){
            auto p=model.clone();
            if(solo!=2)p["links"].getArray()->remove(solo==0?3:2);
            Chain chain;chain.prepare(48000,43);chain.editPatch(p);
            auto b=samples(.75f,-.25f);chain.process(b,nullptr);
            const bool lr=String(kind)=="lrSplit";
            for(int i=0;i<b.getNumSamples();++i){
                closeTo(b.getSample(0,i),solo==2?.75:solo==0?(lr?.75:.25):(lr?0:.5),"stereo split left");
                closeTo(b.getSample(1,i),solo==2?-.25:solo==0?(lr?0:.25):(lr?-.25:-.5),"stereo split right");
            }
            auto meter=chain.panelMeters()["meter"];
            if(lr)expect(meter["l"].isVoid(),"right tap rejects left");
            closeTo(meter["r"],Decibels::gainToDecibels(lr?.25:.5),"analyzer follows selected port");
            closeTo(chain.modStatus()["levels"]["listen"]["value"],lr?.25:.5,"follower follows selected port");
        }
    }
    Chain chain;chain.prepare(48000,128);chain.editPatch(model);
    for(double db:{12.,-60.}){
        auto p=chain.patch();p["mods"][0].getDynamicObject()->setProperty("gainDb",db);
        chain.editPatch(p);auto b=samples(.25f,-.5f);chain.process(b,nullptr);
        closeTo(b.getSample(0,0),.25*(db==12?1.:Decibels::decibelsToGain(12.)),"previous gain starts ramp");
        closeTo(b.getSample(0,300),.25*Decibels::decibelsToGain(db,-60.),"gain reaches target");
        for(int i=0;i<301;++i)closeTo(b.getSample(1,i),-2*b.getSample(0,i),"coherent gain");
    }
    auto snapshot=chain.snapshot("Utilities");expect(snapshot->getIntAttribute("version")==6,"utility snapshot version");
    Chain restored;restored.restore(*snapshot);
    expect((double)restored.patch()["mods"][0]["gainDb"]==-60 && (int)restored.patch()["links"][3]["fromPort"]==1,"gain and port recall");
    auto invalid=model.clone();invalid["links"][3].getDynamicObject()->setProperty("fromPort",2);
    bool rejected=false;try{chain.editPatch(invalid);}catch(const std::exception&){rejected=true;}
    expect(rejected,"reject missing port");
}
void mixerAndSplitOutputFaders(){
    for(const bool lr:{true,false}){
        auto p=patch(parse(R"([{"id":"split","kind":"lrSplit"},{"id":"bus","kind":"audioMixer"},
            {"id":"source","kind":"follower","smooth":0},{"id":"sum","kind":"modMixer"}])"));
        p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"split"},{"from":"split","to":"bus"},
            {"from":"split","fromPort":1,"to":"bus"},{"from":"bus","to":"OUT"}])"));
        p.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"source","to":"sum","key":"mix","depth":0.5}])"));
        auto* split=p["mods"][0].getDynamicObject();
        split->setProperty("kind",lr?"lrSplit":"msSplit");
        split->setProperty(lr?"leftGainDb":"midGainDb",-3.2);
        split->setProperty(lr?"rightGainDb":"sideGainDb",6.1);
        p["mods"][1].getDynamicObject()->setProperty("outputGainDb",-6.7);
        p["mods"][3].getDynamicObject()->setProperty("outputDepth",-.432);
        Chain chain;chain.editPatch(p);
        auto snapshot=chain.snapshot("Output trims");
        expect(snapshot->getIntAttribute("version")==10,"Output trim snapshot version");
        Chain recalled;recalled.restore(*snapshot);recalled.prepare(48000,64);
        auto render=[&](){
            AudioBuffer<float> b(2,320);
            FloatVectorOperations::fill(b.getWritePointer(0),.75f,320);FloatVectorOperations::fill(b.getWritePointer(1),-.25f,320);
            recalled.process(b,nullptr);return b;
        };
        const double a=Decibels::decibelsToGain(-3.2),b=Decibels::decibelsToGain(6.1),master=Decibels::decibelsToGain(-6.7);
        const auto wet=render();
        closeTo(wet.getSample(0,319),master*(lr?.75*a:.25*a+.5*b),"Recalled first split gain and mixer output");
        closeTo(wet.getSample(1,319),master*(lr?-.25*b:.25*a-.5*b),"Recalled second split gain and mixer output");
        auto modValue=[&](){return (double)recalled.modStatus()["levels"]["sum"]["value"];};
        closeTo(modValue(),.75*.5*-.432,"Signed master depth after input depth");
        auto trim=recalled.patch();
        trim["mods"][0].getDynamicObject()->setProperty(lr?"rightGainDb":"sideGainDb",-60);
        trim["mods"][3].getDynamicObject()->setProperty("outputDepth",0.);
        recalled.editPatch(trim);
        auto trimmed=render();
        closeTo(trimmed.getSample(1,319),lr?0.:master*.25*a,"Second branch muted independently");
        closeTo(modValue(),0,"Modulation output muted");
        auto mute=recalled.patch();mute["mods"][1].getDynamicObject()->setProperty("outputGainDb",-60);
        recalled.editPatch(mute);
        auto tail=render();
        closeTo(tail.getSample(0,0),trimmed.getSample(0,319),"Master change starts from current audio gain");
        closeTo(tail.getSample(0,319),0,"Audio master mute");
    }
}
void stereoUtility(){
    auto model=patch(parse(R"([{"id":"u","kind":"utility"}])"));
    model.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"u"},{"from":"u","to":"OUT"}])"));
    auto settings=[&](const var& options){
        auto p=model.clone();
        for(const auto& prop:options.getDynamicObject()->getProperties())
            p["mods"][0].getDynamicObject()->setProperty(prop.name,prop.value);
        return p;
    };
    auto constant=[](float l,float r,int count){
        AudioBuffer<float> b(2,count);
        FloatVectorOperations::fill(b.getWritePointer(0),l,count);
        FloatVectorOperations::fill(b.getWritePointer(1),r,count);
        return b;
    };
    auto check=[&](const char* json,float l,float r,double expectL,double expectR){
        Chain c;c.prepare(48000,43);c.editPatch(settings(parse(json)));
        auto b=constant(l,r,113);c.process(b,nullptr);
        for(int i=0;i<b.getNumSamples();++i){
            closeTo(b.getSample(0,i),expectL,String(json)+" left");
            closeTo(b.getSample(1,i),expectR,String(json)+" right");
        }
    };
    check("{}",.75f,-.25f,.75,-.25);
    check(R"({"invertL":true})",.75f,-.25f,-.75,-.25);
    check(R"({"invertR":true})",.75f,-.25f,.75,.25);
    check(R"({"swapLR":true})",.75f,-.25f,-.25,.75);
    check(R"({"invertL":true,"swapLR":true})",.75f,-.25f,-.25,-.75);
    check(R"({"gainDb":6,"volumeDb":-3})",.5f,-.25f,.5*Decibels::decibelsToGain(3.),-.25*Decibels::decibelsToGain(3.));
    check(R"({"volumeDb":-60})",1,1,0,0);
    check(R"({"stereoWidth":0})",.75f,-.25f,.25,.25);
    check(R"({"stereoWidth":200})",.75f,-.25f,1.25,-.75);
    check(R"({"mono":true,"stereoWidth":180})",.75f,-.25f,.25,.25);
    check(R"({"pan":-100})",.75f,-.25f,.75,0);
    check(R"({"pan":50})",.75f,-.25f,.375,-.25);
    check(R"({"mono":true,"pan":100})",.75f,-.25f,0,.25);
    for(double rate:{44100.,96000.})for(double hz:{25.,5000.}){
        Chain c;c.prepare(rate,127);c.editPatch(settings(parse(R"({"bassMono":true,"bassHz":250})")));
        double energy=0,reference=0;
        for(int block=0;block<180;++block){
            AudioBuffer<float> b(2,127);
            for(int i=0;i<127;++i){
                float s=(float)(.25*std::sin(MathConstants<double>::twoPi*hz*(block*127+i)/rate));
                b.setSample(0,i,.25f+s);b.setSample(1,i,.25f-s);
                if(block>=90)reference+=(double)s*s;
            }
            c.process(b,nullptr);
            for(int i=0;i<127;++i){
                const double l=b.getSample(0,i),r=b.getSample(1,i);
                closeTo((l+r)*.5,.25,"Bass Mono preserves Mid");
                const double side=(l-r)*.5;
                if(block>=90)energy+=side*side;
            }
        }
        const double ratio=std::sqrt(energy/reference);
        expect(hz<250 ? ratio<.02 : std::abs(ratio-1)<.01,"Bass Mono rejects low Side and retains high Side");
    }
    Chain c;c.prepare(48000,64);c.editPatch(model);
    const auto saved=settings(parse(R"({"gainDb":2.3,"volumeDb":-3.5,"pan":42.1,"stereoWidth":153.6,"invertL":true,"invertR":true,"swapLR":true,"mono":true,"bassMono":true,"bassHz":180.5})"));
    c.editPatch(saved);
    auto b=constant(.5f,.5f,512);c.process(b,nullptr);
    expect(b.getSample(0,0)>.45f && b.getSample(0,511)<0,"Live switches ramp from the previous signal");
    auto xml=c.snapshot("Utility");expect(xml->getIntAttribute("version")==8,"Stereo Utility snapshot version");
    Chain restored;restored.prepare(48000,64);restored.restore(*xml);
    auto recalled=constant(.5f,.5f,513);restored.process(recalled,nullptr);
    for(int ch=0;ch<2;++ch)closeTo(recalled.getSample(ch,512),b.getSample(ch,511),"Utility audio after restore");
    const auto restoredNode=restored.patch()["mods"][0];
    for(const auto& prop:saved["mods"][0].getDynamicObject()->getProperties())
        expect(restoredNode[prop.name]==prop.value,"Utility restores "+prop.name.toString());
}
void frequencyBands(){
    auto p=patch(parse(R"([{"id":"s","kind":"bandSplit","cuts":[200,2000,6500]}])"));
    // Measure steady-state amplitude across independent bands and through their sum.
    for(int solo=-1;solo<4;++solo){
        Array<var> links{object({{"from","IN"},{"to","s"}})};
        for(int i=0;i<4;++i)if(solo<0 || i==solo)links.add(object({{"from","s"},{"fromPort",i},{"to","OUT"}}));
        p.getDynamicObject()->setProperty("links",links);
        for(int hz:{40,200,700,2000,3600,6500,14000}){
            Render run(p,48000);double sum=0;
            for(int block=0;block<200;++block){
                AudioBuffer<float> audio(2,96);
                for(int s=0;s<96;++s){
                    float sample=std::sin(MathConstants<double>::twoPi*hz*(block*96+s)/48000.);
                    audio.setSample(0,s,sample);audio.setSample(1,s,-sample/2);
                }
                run.plan.render(audio,run.slots,run.midi,nullptr,512);
                if(block<100)continue;
                for(int s=0;s<96;++s){
                    const auto l=audio.getSample(0,s);sum+=l*l;
                    closeTo(audio.getSample(1,s),-l/2,"crossover stereo phase",2.e-5);
                }
            }
            const auto magnitude=std::sqrt(2*sum/9600);
            if(solo<0)closeTo(magnitude,1,"flat summed bands at "+String(hz)+" Hz",.001);
            else if(hz==40 || hz==700 || hz==3600 || hz==14000){
                const int expected=hz<200?0:hz<2000?1:hz<6500?2:3;
                expect(solo==expected?magnitude>.82:magnitude<.14,"frequency isolation at "+String(hz)+" Hz band "+String(solo));
            }
        }
    }
    // Compare the editor's four meter channels against the actual soloed audio ports.
    for(int solo=0;solo<4;++solo){
        auto wired=p.clone();
        wired.getDynamicObject()->setProperty("links",Array<var>{
            object({{"from","IN"},{"to","s"}}),object({{"from","s"},{"fromPort",solo},{"to","OUT"}})});
        Chain metered;metered.prepare(48000,128);metered.editPatch(wired);metered.graphStatus(true);
        AudioBuffer<float> audio(2,128);float peak=0;
        for(int block=0;block<4;++block){
            audio.clear();if(block==0)audio.setSample(1,0,.75f);
            metered.process(audio,nullptr,false);peak=jmax(peak,audio.getMagnitude(0,128));
        }
        auto status=metered.graphStatus(true);
        const auto& peaks=status["ports"]["s"]["bandPeaks"];
        expect(peaks.size()==4 && peak>0,"one measured peak per crossover output");
        closeTo((double)peaks[solo],peak,"band peak matches soloed stereo output",1.e-6);
        expect(!metered.graphStatus(true)["ports"].hasProperty("s"),"no stale band peak after polling");
    }
    const Array<var> savedCuts{200.1,2000.7,6500.9};
    p["mods"][0].getDynamicObject()->setProperty("cuts",savedCuts);
    Chain c;c.editPatch(p);auto xml=c.snapshot("Bands");Chain r;r.restore(*xml);
    const auto restored=r.patch();
    expect(JSON::toString(restored["mods"][0]["cuts"])==JSON::toString(var(savedCuts)) &&
           (int)restored["links"][1]["fromPort"]==3,"precise crossovers and output routing survive snapshot restore");
    for(auto invalid:{R"([])",R"([500,20])",R"([20,20])",R"([23000])"}){
        auto bad=p.clone();bad["mods"][0].getDynamicObject()->setProperty("cuts",JSON::parse(invalid));
        bool rejected=false;try{c.editPatch(bad);}catch(const std::exception&){rejected=true;}expect(rejected,"invalid crossover");
    }
}
void graphAnimations(){
    Chain chain;chain.prepare(1000,37);
    auto p=patch(parse(R"([{"id":"split","kind":"lrSplit"},{"id":"mix","kind":"audioMixer"},
        {"id":"env","kind":"ad","attack":0,"decay":2},{"id":"follow","kind":"follower","listen":"split","listenPort":1,"smooth":0,"hold":0},
        {"id":"osc","kind":"lfo","rate":10},{"id":"curve","kind":"curves","points":[{"x":0,"y":0},{"x":1,"y":1}]}])"));
    p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"split"},{"from":"split","to":"mix"},
        {"from":"split","fromPort":1,"to":"mix","gainDb":-60},{"from":"mix","to":"OUT"}])"));
    p.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"IN","to":"OUT"}])"));
    chain.editPatch(p);auto before=chain.snapshot("Animation")->toString();
    const auto initial=chain.graphStatus(true);expect(!(bool)initial["rendered"],"idle before rendering");
    chain.audition("env",true);chain.audition("env",false);
    AudioBuffer<float> block(2,37);block.clear();block.setSample(1,9,1.f);
    MidiBuffer midi;midi.addEvent(MidiMessage::noteOn(1,60,.8f),12);
    chain.process(block,nullptr,false,&midi);
    auto report=chain.graphStatus(true);const auto& nodes=report["levels"];
    expect(report["rendered"] && report["ports"]["IN"]["midi"] && (int)report["ports"]["split"]["audio"]==2,"report MIDI event and only the right output");
    expect(report["links"][0] && !report["links"][1] && !report["links"][2] && !report["links"][3],"post-fader mute independent from the tap");
    expect(nodes["env"]["signal"] && (double)nodes["env"]["value"]==0 && nodes["env"]["trace"].size()==8,"finished AD retained between polls");
    expect((double)nodes["env"]["trace"][1]==1 && nodes["follow"]["gatePulse"] && !nodes["follow"]["gate"],"sub-frame peak and gate pulse");
    expect((double)nodes["curve"]["position"]>0 && nodes["osc"]["trace"].size()==8,"oscillator scope and editable curve phase");
    auto drained=chain.graphStatus(true);
    expect(!drained["rendered"] && !drained["ports"].hasProperty("IN") && !drained["levels"]["env"]["signal"] && drained["levels"]["env"]["trace"].size()==0,"consume events once");
    block.clear();block.setSample(0,18,-.7f);midi.clear();chain.process(block,nullptr,false,&midi);
    report=chain.graphStatus(true);
    expect(report["links"][1] && report["links"][3] && (int)report["ports"]["split"]["audio"]==1 && !report["ports"]["IN"]["midi"],"left branch transmits, no phantom MIDI");
    expect(!report["levels"]["follow"]["signal"] && !report["levels"]["follow"]["gatePulse"],"silent follower");
    expect(before==chain.snapshot("Animation")->toString(),"monitoring does not change snapshot");
    // Bounded collection when an editor is no longer reading.
    for(int i=0;i<50;++i){block.clear();chain.process(block,nullptr);}
    chain.graphStatus(true);
    ScopeWindow window;float samples[8]{-1,0,1,0,-1,0,1,0};
    for(int i=0;i<320;++i)window.collect(samples,8,8);
    expect(window.available==ScopeWindow::capacity && window.columns[window.head].low==-1 && window.columns[window.head].high==1,"bounded peak history");
}
void snapshotCompatibility(){
    const auto directory = File::getSpecialLocation(File::tempDirectory);
    expect(Chain::isModule(directory.getChildFile("RigLoom Bridge.vst3")), "allow Bridge in effect chains");
    expect(Chain::isModule(directory.getChildFile("SNAPSHOT RECALL.vst3")), "allow the legacy Bridge name");
    expect(Chain::isModule(directory.getChildFile("Other Bridge.vst3")), "allow other effect modules");
    Chain studio;auto p=patch(parse(R"([{"id":"a","kind":"ad","gates":["key"]},{"id":"w","kind":"wavetable","index":0.25}])"),
      parse(R"([{"id":"key","type":"button","buttonMode":"trigger","name":"Gate","min":-7,"max":-2,"value":-7,"maps":[{"node":"w","key":"index","low":0.25,"high":0.75}]}])"));
    studio.editPatch(p);studio.setControl("key",-2);
    auto xml=studio.snapshot("Test");expect(xml->getIntAttribute("version")==3,"v3 writer");
    Chain recalled;expect(recalled.restore(*xml),"release saved press");
    auto restored=recalled.patch();closeTo(restored["controls"][0]["value"],-7,"negative gate rest");
    closeTo(restored["mods"][1]["index"],.25,"mapped index return");
    expect(restored["mods"][1]["name"].toString()=="Wavetable LFO" && restored["mods"][1]["gates"].isArray(),"editable defaults for sparse v3 nodes");
    auto broken=restored.clone();broken["mods"][0].getDynamicObject()->setProperty("gates",parse(R"(["missing"])"));
    bool rejected=false;try{recalled.editPatch(broken);}catch(const std::exception&){rejected=true;}
    expect(rejected&&recalled.patch()["mods"][0]["gates"][0].toString()=="key","atomic failed edit");
    Chain plain;auto old=plain.snapshot("v2");expect(old->getIntAttribute("version")==2,"ordinary v2");
    recalled.restore(*old);XmlElement v1("VSPST");v1.setAttribute("version",1);recalled.restore(v1);
    expect(recalled.patch()["mods"].size()==0,"v1 and v2 load");
}
void vcaAndParameterModulation(){
    auto model=patch(parse(R"([{"id":"amp","kind":"gain","gainDb":-6},{"id":"carrier","kind":"lfo","wave":"saw","bipolar":false},
        {"id":"driver","kind":"lfo","wave":"square","rate":0.1}])"));
    model.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"amp"},{"from":"amp","to":"OUT"}])"));
    model.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"carrier","to":"amp","key":"amplitude","depth":0.8},
        {"from":"driver","to":"carrier","key":"rate","depth":0},{"from":"driver","to":"carrier","key":"phase","depth":0.1}])"));
    const double octave=std::log(2.)/std::log(50./.01);
    for(auto sign:{1.,-1.}){
        model["modRoutes"][1].getDynamicObject()->setProperty("depth",sign*octave);
        Render a(model,1000),b(model,1000);
        const auto samples=a.audio(300,1,17);
        expect(samples==b.audio(300,1,127),"Modulation chain must not depend on the DAW block size");
        for(int i=0;i<300;++i)
            closeTo(samples[i],Decibels::decibelsToGain(-6.)*.8*(.1+(sign>0?2.:.5)*i/1000.),"LFO to LFO Rate and Phase to VCA");
    }
    Chain chain;chain.prepare(1000,512);chain.editPatch(model);
    AudioBuffer<float> block(2,32);block.clear();chain.process(block);
    const auto meters=chain.graphStatus(true)["levels"]["carrier"]["parameterMeters"];
    const double rateBase=std::log(1./.01)/std::log(50./.01);
    expect(meters.hasProperty("rate") && meters.hasProperty("phase"),"Routing reports mapped LFO Rate and Phase");
    closeTo(meters["rate"]["low"],rateBase-octave,"LFO Rate shows the lower end of its bipolar range");
    closeTo(meters["rate"]["high"],rateBase+octave,"LFO Rate shows the upper end of its bipolar range");
    closeTo(meters["rate"]["value"],rateBase-octave,"LFO Rate follows the rendered square wave");
    const auto snap=chain.snapshot("Nested modulation");
    expect(snap->getIntAttribute("version")==20,"Declare nested parameter modulation");
    Chain restored;restored.prepare(1000,512);restored.restore(*snap);
    const auto state=restored.patch();
    expect(state["mods"][0]["name"].toString()=="VCA" && state["modRoutes"].size()==3,"Restore VCA and parameter targets");
    auto cycle=state.clone();
    cycle["modRoutes"].getArray()->add(parse(R"({"from":"carrier","to":"driver","key":"phase","depth":1})"));
    bool rejected=false;try{restored.editPatch(cycle);}catch(const std::exception&){rejected=true;}
    expect(rejected && restored.patch()["modRoutes"].size()==3,"Reject a feedback loop without changing the working graph");

    auto envelope=patch(parse(R"([{"id":"amp","kind":"gain"},{"id":"env","kind":"ar","attack":10,"release":0}])"),
        parse(R"([{"id":"trim","type":"knob","name":"Trim","min":0,"max":100,"value":0,"maps":[{"node":"amp","key":"gainDb","low":0,"high":1}]}])"));
    envelope.getDynamicObject()->setProperty("links",model["links"].clone());
    envelope.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"env","to":"amp","key":"amplitude","depth":1}])"));
    chain.editPatch(envelope);
    chain.setControl("trim",100.*54/84);
    auto sample=[&](int n){
        AudioBuffer<float> buffer(2,n);
        FloatVectorOperations::fill(buffer.getWritePointer(0),1.f,n);
        FloatVectorOperations::fill(buffer.getWritePointer(1),-.5f,n);
        chain.process(buffer);
        closeTo(buffer.getSample(1,n-1),-.5*buffer.getSample(0,n-1),"VCA stereo balance");
        return buffer.getSample(0,n-1);
    };
    closeTo(sample(8),0.,"Closed VCA");
    chain.audition("env",true);closeTo(sample(5),.5*Decibels::decibelsToGain(-6.),"Envelope and controller multiply");
    closeTo(sample(8),Decibels::decibelsToGain(-6.),"Open VCA");
    chain.audition("env",false);closeTo(sample(1),0.,"Release to silence");
    auto base=chain.patch();base.getDynamicObject()->removeProperty("modRoutes");
    chain.editPatch(base);closeTo(sample(8),Decibels::decibelsToGain(-6.),"Remove CV to restore trim");
    chain.graphStatus(true);
    AudioBuffer<float> peak(2,64);peak.clear();
    peak.setSample(1,0,-.9f);peak.setSample(0,63,.2f);
    chain.process(peak);
    closeTo((double)chain.graphStatus(true)["ports"]["amp"]["peak"],.9*Decibels::decibelsToGain(-6.),
            "VCA meter reports the largest output peak across both channels and sub-blocks");
    expect(!chain.graphStatus(true)["ports"].hasProperty("amp"),"VCA meter does not repeat a consumed peak");
    auto legacy=chain.snapshot("Old Gain");legacy->setAttribute("version",11);
    base["mods"][0].getDynamicObject()->setProperty("name","Gain");
    auto* body=legacy->getChildByName("Patch");body->deleteAllChildElements();body->addTextElement(JSON::toString(base));
    expect(chain.restore(*legacy) && chain.patch()["mods"][0]["name"].toString()=="VCA","Migrate old default name");
    closeTo(sample(8),Decibels::decibelsToGain(-6.),"Old Gain retains its level");
}
void nodeBypass(){
    Chain chain;chain.prepare(48000,64);
    auto model=patch(parse(R"([{"id":"gain","kind":"gain","gainDb":-60},{"id":"split","kind":"lrSplit"},
        {"id":"source","kind":"follower","smooth":0},{"id":"shape","kind":"hardClip","driveDb":20},
        {"id":"mix","kind":"modMixer","outputDepth":0.5},{"id":"clock","kind":"trigger"},
        {"id":"lfo","kind":"lfo","wave":"square","gates":["clock"]}])"));
    model.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"gain"},{"from":"gain","to":"split"},
        {"from":"split","to":"OUT"},{"from":"split","fromPort":1,"to":"OUT"}])"));
    model.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"source","to":"shape","key":"input","depth":1},
        {"from":"shape","to":"mix","key":"mix","depth":0.5}])"));
    chain.editPatch(model);
    auto render=[&](Chain& rig){
        AudioBuffer<float> b(2,512);FloatVectorOperations::fill(b.getWritePointer(0),.2f,512);
        FloatVectorOperations::fill(b.getWritePointer(1),-.3f,512);rig.process(b);return b;
    };
    auto toggle=[&](std::initializer_list<int> nodes,bool bypass){
        Array<var> changes;
        for(int i:nodes)changes.add(object({{"id",model["mods"][i]["id"]},{"value",bypass}}));
        expect(chain.bypassNodes(changes).size()==changes.size(),"Apply all changed module bypass states");
    };
    closeTo(render(chain).getSample(0,511),0.,"Legacy Gain is enabled");
    closeTo(chain.modStatus()["levels"]["mix"]["value"],.25,"Active shaper and mixer");
    toggle({0,1,3,4,5},true);
    auto dry=render(chain);closeTo(dry.getSample(0,511),.2,"Dry split left");
    closeTo(dry.getSample(1,511),-.3,"Summed dry branches carry stereo once");
    closeTo(chain.modStatus()["levels"]["mix"]["value"],.3,"Shaper and mixer pass the input");
    closeTo(chain.modStatus()["levels"]["lfo"]["value"],0.,"Bypassed Trigger stops clock-driven LFO");
    toggle({2},true);render(chain);
    closeTo(chain.modStatus()["levels"]["mix"]["value"],0.,"Bypassed Follower contributes zero");
    const auto snap=chain.snapshot("Bypass");expect(snap->getIntAttribute("version")==12,"Declare built-in bypass on save");
    Chain restored;restored.restore(*snap);restored.prepare(48000,64);
    closeTo(render(restored).getSample(1,511),-.3,"Restored dry audio path");
    expect((bool)restored.patch()["mods"][5]["bypass"],"Restore Trigger bypass");
    toggle({0,1,2,3,4,5},false);
    closeTo(render(chain).getSample(0,511),0.,"Re-enabled Gain uses its original trim");
    closeTo(chain.modStatus()["levels"]["mix"]["value"],.25,"Re-enabled mixer retains its weights");
    expect(chain.snapshot("Enabled")->getIntAttribute("version")<12,"Enabled modules retain older snapshot format");
    for(auto kind:{"msSplit","lrSplit","bandSplit"}){
        auto def=object({{"id","split"},{"kind",kind},{"bypass",true}});
        auto p=patch(Array<var>{def});
        p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"split"},{"from":"split","fromPort":1,"to":"OUT"}])"));
        Render extra(p,48000);closeTo(extra.audio(64).back(),0.,"Bypassed secondary split port");
    }
    auto fx=std::make_shared<Slot>();fx->id="fx";fx->fx=std::make_unique<Gain>();
    auto hosted=patch(Array<var>{});
    hosted.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"fx"},{"from":"fx","to":"OUT"}])"));
    Render live(hosted,48000,{fx});closeTo(live.audio(64).back(),.35,"Hosted effect enabled");
    fx->bypass=true;closeTo(live.audio(64).back(),1.,"Hosted effect bypassed");
}
void routingMultiDelete(const File& module){
    Chain chain;NodeClipboard clipboard;
    PluginDescription effect;effect.name="RigLoom";effect.pluginFormatName="VST3";
    effect.fileOrIdentifier=module.getFullPathName();effect.uniqueId=483787257;
    for(const auto* id:{"first","second","third"})clipboard.nodes.push_back({effect,id,{},false,{0,0}});
    const auto slots=chain.pasteNodes(clipboard,{0,0},{})["ids"];
    const auto first=slots[0],keep=slots[1],third=slots[2];
    auto model=chain.patch();auto* p=model.getDynamicObject();
    p->setProperty("mods",parse(R"([{"id":"split","kind":"lrSplit"},{"id":"follow","kind":"follower","listen":"split","listenPort":1},
        {"id":"clock","kind":"trigger"},{"id":"osc","kind":"lfo","gates":["clock"]}])"));
    p->setProperty("links",Array<var>{object({{"from","IN"},{"to",keep}}),object({{"from",keep},{"to","OUT"}}),
        object({{"from","IN"},{"to",first}}),object({{"from",first},{"to","split"}}),
        object({{"from","split"},{"to",third},{"fromPort",1}}),object({{"from",third},{"to",keep}})});
    p->setProperty("midiLinks",Array<var>{object({{"from","IN"},{"to",first}})});
    p->setProperty("modRoutes",Array<var>{object({{"from","osc"},{"to",third},{"key",Chain::parameterKey(chain.at(2),0)},{"depth",.5}})});
    p->setProperty("controls",parse(R"([{"id":"c","type":"knob","name":"Knob","min":0,"max":100,"value":0,"maps":[{"node":"split","key":"leftGainDb","low":0,"high":1}]}])"));
    p->setProperty("analyzers",parse(R"([{"id":"meter","kind":"peak","name":"Meter","source":"split","sourcePort":1,"bounds":{"x":0,"y":0,"width":128,"height":96}}])"));
    p->setProperty("controllerPosition",object({{"x",24},{"y",56}}));
    chain.editPatch(model);
    auto studio=makeHostedStudio(chain);
    const auto bypass=[&](const var& changes){return studio->run(object({{"cmd","bypassNodes"},{"changes",changes}}));};
    const auto changes=Array<var>{object({{"id",first},{"value",true}}),object({{"id","split"},{"value",true}})};
    auto invalid=changes;
    invalid.add(object({{"id","missing-node"},{"value",true}}));
    bool rejected=false;
    try { bypass(invalid); } catch (const std::runtime_error&) { rejected=true; }
    expect(rejected && !chain.at(0).bypass && !(bool)chain.patch()["mods"][0]["bypass"],
           "A batch with a missing node leaves every bypass state intact");
    auto bypassed=bypass(changes);
    expect((bool)bypassed["chain"][0]["bypass"] && (bool)bypassed["patch"]["mods"][0]["bypass"] &&
           !(bool)bypassed["chain"][1]["bypass"] && bypassed["previous"].size()==2,
           "Apply a mixed batch and capture the previous states in the same edit");
    expect(bypass(changes)["previous"].size()==0,"An identical batch makes no changes");
    bypass(bypassed["previous"]);
    expect(!chain.at(0).bypass && !(bool)chain.patch()["mods"][0]["bypass"],"Restore both previous bypass states");
    const Array<var> fixed{"IN","OUT","@controller","@analyzer"};
    auto remove=[&](Array<var> ids){return studio->run(object({{"cmd","remove"},{"ids",ids}}));};
    auto ids=fixed;for(const auto& id:Array<var>{first,third,"clock","split"})ids.add(id);
    const auto previous=chain.captureHistoryGraph(object({{"cmd","remove"},{"ids",ids}}));
    const auto retained=chain.findSlot(keep.toString());
    const auto result=remove(ids),next=result["patch"];
    auto backwards=object({{"cmd","historyChain"},{"graph",previous}});
    const auto forwards=chain.captureHistoryGraph(backwards);
    studio->run(backwards);
    expect(chain.summary().size()==3 && chain.at(0).id==first.toString() && chain.at(2).id==third.toString(),"Undo restores plug-in IDs and order");
    expect(chain.findSlot(keep.toString())==retained && JSON::toString(chain.patch()["modRoutes"])==JSON::toString(model["modRoutes"]),"Preserve live plug-in and restore its graph");
    studio->run(object({{"cmd","historyChain"},{"graph",forwards}}));
    expect(chain.summary().size()==1 && chain.findSlot(keep.toString())==retained,"Redo restores the deletion");
    expect(result["chain"].size()==1 && result["chain"][0]["id"]==keep,"Remove nonadjacent plugins and modules in one edit");
    expect(next["mods"].size()==2 && next["links"].size()==2 && next["links"][0]["to"]==keep,"Preserve unselected nodes and cables");
    expect(next["midiLinks"].size()==0 && next["modRoutes"].size()==0 && next["controls"][0]["maps"].size()==0,"Clear deleted targets");
    expect(next["mods"][0]["listen"]==var("") && !next["mods"][0].hasProperty("listenPort") && next["mods"][1]["gates"].size()==0,"Clear removed split and gate sources");
    expect(next["analyzers"][0]["source"]==var("") && !next["analyzers"][0].hasProperty("sourcePort"),"Disconnect and retain analyzer");
    ids=fixed;ids.add(keep);ids.add("follow");ids.add("osc");
    const auto all=remove(ids),empty=all["patch"];
    expect(all["chain"].size()==0 && empty["mods"].size()==0 && empty["links"].size()==1
        && empty["links"][0]["from"]==var("IN") && empty["links"][0]["to"]==var("OUT"),
        "Deleting the last effect reconnects IN to OUT");
    expect(empty["controls"].size()==1 && empty["analyzers"].size()==1 && (int)empty["controllerPosition"]["y"]==56,"Preserve fixed node contents and position");
    expect(JSON::toString(remove(fixed)["patch"])==JSON::toString(empty),"Fixed-node-only deletion leaves patch intact");

    auto branched=patch(parse(R"([{"id":"split","kind":"lrSplit"},{"id":"a","kind":"gain"},{"id":"b","kind":"gain"},
        {"id":"mix","kind":"audioMixer"},{"id":"scan","kind":"scanner"}])"));
    branched.getDynamicObject()->setProperty("links",parse(R"([
        {"from":"IN","to":"split"},{"from":"split","fromPort":1,"to":"a"},{"from":"split","fromPort":1,"to":"b"},
        {"from":"a","to":"b"},{"from":"a","to":"mix","gainDb":-6},{"from":"b","to":"mix","gainDb":-6},
        {"from":"b","to":"scan","toPort":2},{"from":"mix","to":"OUT"}])"));
    chain.prepare(48000,128);
    chain.editPatch(branched);
    const auto links=remove({"a","b"})["patch"]["links"];
    expect(links.size()==4 && links[2]["from"]==var("split") && (int)links[2]["fromPort"]==1
        && links[2]["to"]==var("mix") && (int)links[2]["gainDb"]==-6,
        "Collapsed parallel paths reconnect once with the surviving mixer input gain");
    expect(links[3]["from"]==var("split") && (int)links[3]["fromPort"]==1
        && links[3]["to"]==var("scan") && (int)links[3]["toPort"]==2,
        "Reconnection preserves both numbered ports and downstream branches");
    AudioBuffer<float> audio(2,128);
    for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(audio.getWritePointer(ch),.25f,128);
    chain.process(audio);
    closeTo(audio.getSample(0,127),0.,"A right output does not feed the left channel");
    closeTo(audio.getSample(1,127),.25*std::pow(10.,-.3),"Removing a parallel group leaves one audible signal");
}
void nodePowerMappings(){
    auto model=patch(parse(R"([{"id":"gain","kind":"gain","gainDb":-60}])"),
        parse(R"([{"id":"dial","type":"knob","name":"Power","min":0,"max":100,"value":0,
            "maps":[{"node":"gain","key":"@enabled","low":0,"high":1}]}])"));
    model.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"gain"},{"from":"gain","to":"OUT"}])"));
    Chain chain;chain.prepare(48000,512);chain.editPatch(model);
    auto render=[](Chain& c){
        AudioBuffer<float> b(2,512);
        for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(b.getWritePointer(ch),.25f,512);
        c.process(b);return b.getSample(0,511);
    };
    closeTo(render(chain),0,"Connecting preserves enabled power");
    for(double v:{0.,50.,50.1,51.,100.,50.}){
        chain.setControl("dial",v);
        closeTo(render(chain),v>50?0:.25,"Power threshold");
        expect(chain.panelMeters()["@readouts"]["dial"]["x"].toString()==(v>50?"On":"Off"),"Power readout");
    }
    auto saved=chain.snapshot("Power");
    expect(saved->getIntAttribute("version")==48,"Power snapshot version");
    Chain restored;restored.restore(*saved);restored.prepare(48000,512);
    closeTo(render(restored),.25,"Saved controller bypass");
    auto binding=restored.bindRecallControl(0);
    restored.applyRecallControl(binding,.51,0);closeTo(render(restored),0,"Automated on");
    restored.applyRecallControl(binding,.5,0);closeTo(render(restored),.25,"Automated off");
    auto p=patch(parse(R"([{"id":"env","kind":"follower","listen":"IN","smooth":0},{"id":"gain","kind":"gain","gainDb":-60,"bypass":true}])"));
    p.getDynamicObject()->setProperty("links",model["links"]);
    p.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"env","to":"gain","key":"@enabled","depth":1}])"));
    Render builtin(p,48000);
    for(float x:{.5f,.51f,.2f,.8f})closeTo(builtin.audio(64,x).back(),x>.5f?0:x,"Modulated built-in power");
    auto fx=std::make_shared<Slot>();fx->id="fx";fx->fx=std::make_unique<Gain>();
    p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"fx"},{"from":"fx","to":"OUT"}])"));
    p["modRoutes"][0].getDynamicObject()->setProperty("to","fx");
    Render hosted(p,48000,{fx});
    for(float x:{.5f,.51f,.2f,.8f})closeTo(hosted.audio(64,x).back(),x>.5f?.35*x:x,"Hosted power follows source");
    expect(!fx->bypass,"Modulation preserves the saved plug-in switch");
    p["mods"].getArray()->getReference(0)=parse(R"({"id":"env","kind":"lfo","wave":"saw","rate":1,"bipolar":false})");
    Render lfo(p,1000,{fx});
    const auto wave=lfo.audio(1056);
    closeTo(wave[480],1,"LFO low bypass");closeTo(wave[544],.35,"LFO high enable");
    closeTo(wave[1024],1,"LFO returns to bypass on the next cycle");
}
void builtinControlMappings(){
    Chain chain;chain.prepare(48000,512);
    auto p=patch(parse(R"([{"id":"gain","kind":"gain"},{"id":"lfo","kind":"lfo","wave":"saw","bipolar":false},
        {"id":"clip","kind":"hardClip"},{"id":"split","kind":"bandSplit"},{"id":"curve","kind":"curve"}])"),
        parse(R"([{"id":"macro","type":"knob","name":"Macro","min":0,"max":100,"value":0,"maps":[
        {"node":"gain","key":"gainDb","low":0,"high":1},{"node":"lfo","key":"rate","low":0,"high":1},
        {"node":"split","key":"cut1","low":0,"high":1},{"node":"curve","key":"point2","low":1,"high":0}]},
        {"id":"xy","type":"vector","vectorMode":"xy","name":"XY","min":-100,"max":100,"value":-100,"y":-100,"maps":[
        {"node":"clip","key":"driveDb","low":0,"high":1,"output":1}]}])"));
    p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"clip"},{"from":"clip","to":"gain"},{"from":"gain","to":"OUT"}])"));
    chain.editPatch(p,"macro");
    auto render=[&](float input){
        AudioBuffer<float> audio(2,512);
        for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(audio.getWritePointer(ch),input,512);
        chain.process(audio);return audio.getSample(0,511);
    };
    closeTo(render(.25f),0.,"Mapped Gain mutes input");
    const auto recall=chain.bindRecallControl(0);
    chain.applyRecallControl(recall,60./84.,0.);
    closeTo(render(.25f),.25,"Snapshot recall reaches unity Gain");
    chain.setVector("xy",{},100.);
    closeTo(render(.25f),1.,"Vector Y changes the active shaper drive");
    chain.setControl("macro",100.);
    auto current=chain.patch();
    closeTo(current["mods"][1]["rate"],50.,"Log Rate endpoint");
    closeTo(current["mods"][3]["cuts"][0],2499.9,"Adjacent crossover remains ordered");
    closeTo(current["mods"][4]["points"][1]["y"],0.,"Reverse Point Output mapping");
    expect(!current["mods"][0].hasProperty("index"),"Gain cannot acquire a wavetable field");
    const auto snapshot=chain.snapshot("Macro");expect(snapshot->getIntAttribute("version")==11,"New built-in mapping format");
    Chain reopened;reopened.restore(*snapshot);reopened.setControl("macro",0.);
    closeTo(reopened.patch()["mods"][0]["gainDb"],-60.,"Restored mapping still controls Gain");
    closeTo(reopened.patch()["mods"][4]["points"][1]["y"],1.,"Restored reverse Point Output");
    auto invalid=reopened.patch();
    invalid["controls"][0]["maps"][0].getDynamicObject()->setProperty("key","index");
    bool rejected=false;try{reopened.editPatch(invalid);}catch(const std::exception&){rejected=true;}
    expect(rejected && reopened.patch()["controls"][0]["maps"][0]["key"].toString()=="gainDb","Reject incompatible target atomically");
    // Changing a shaper parameter must update the antialiased path as well as its static curve.
    for(const String kind:{"distortion","hardClip","wavefolder","quantizer","transfer"}){
        const bool quantized=kind=="quantizer";
        const auto key=quantized?"stepDb":"driveDb";
        const double db=quantized?-9.:17.;
        auto def=object({{"id","shape"},{"kind",kind},{key,quantized?-60.:0.}});
        auto model=patch(Array<var>{def});
        Modulation::completeDefinitions(model);
        model.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"shape"},{"from":"shape","to":"OUT"}])"));
        Render live(model,48000);
        def.getDynamicObject()->setProperty(key,db);
        Render reference(model,48000);
        live.plan.modulation.setBuiltinParameter(0,key,0,db);
        for(float input:{-.84f,.32f,.93f,-.73f,.01f})
            closeTo(live.audio(1,input)[0],reference.audio(1,input)[0],kind+" mapped AA",.0005);
    }
}
void panelPercentageRanges(){
    const auto old=patch(parse(R"([{"id":"wave","kind":"wavetable"}])"),parse(R"([
        {"id":"macro","type":"knob","name":"Macro","min":-31173518.9,"max":68623261.7,"value":-30175551.1,
         "maps":[{"node":"wave","key":"index","low":0.2,"high":0.8}]},
        {"id":"positive","type":"slider","name":"Trim","min":200,"max":300,"value":225,"maps":[]},
        {"id":"button","type":"button","name":"Mute","min":-300,"max":-200,"value":-200,"maps":[]},
        {"id":"custom","type":"knob","name":"Small","min":2,"max":8,"value":4.2,"maps":[]}
    ])"));
    XmlElement doc("VSPST");doc.setAttribute("version",3);doc.createNewChildElement("Patch")->addTextElement(JSON::toString(old));
    Chain chain;expect(chain.restore(doc),"Discard cached project XML after migrating a legacy range");
    const auto p=chain.patch();const auto& controls=p["controls"];
    const auto positions=captureSnapshotValues(controls);
    const double t=(-30175551.1+31173518.9)/(68623261.7+31173518.9);
    closeTo(controls[0]["min"],-100.,"Bound old bipolar minimum");closeTo(controls[0]["max"],100.,"Bound old bipolar maximum");
    closeTo(positions.at("macro").x,t,"Preserve normalized position for automation and Snapshot");
    closeTo(controls[1]["value"],25.,"Entirely positive legacy range");
    closeTo(controls[2]["value"],0.,"Entirely negative legacy button remains on");
    closeTo(controls[3]["value"],4.2,"Keep existing percentage subrange");
    chain.setControl("macro",controls[0]["value"]);
    closeTo(chain.patch()["mods"][0]["index"],.2+.6*t,"Percentage migration preserves mapping");
    Chain reopened;reopened.restore(*chain.snapshot("Percentage"));
    closeTo(reopened.patch()["controls"][0]["value"],controls[0]["value"],"Resaving keeps converted value");
    for(const auto [index,key,value]:{std::tuple{0,"min",-100.1},std::tuple{1,"min",-.1},std::tuple{1,"max",100.1}}){
        auto edited=reopened.patch();edited["controls"][index].getDynamicObject()->setProperty(key,value);
        bool rejected=false;try{reopened.editPatch(edited);}catch(const std::exception&){rejected=true;}
        expect(rejected,"Reject out-of-range percentage in live graph");
    }
    auto switched=reopened.patch();
    auto& control=*switched["controls"][0].getDynamicObject();
    control.setProperty("bipolar",false);control.setProperty("min",0.);control.setProperty("value",95.);
    reopened.setControl("macro",-42.25);
    const auto bipolar=reopened.snapshot("Bipolar");
    reopened.editPatch(switched,"macro");
    auto converted=reopened.patch();
    closeTo(converted["controls"][0]["value"],28.875,"Polarity uses the latest live control position");
    closeTo(converted["mods"][0]["index"],.2+.6*.28875,"Polarity preserves the mapped parameter");
    const auto unipolar=reopened.snapshot("Unipolar");
    reopened.restore(*unipolar);
    converted=reopened.patch();
    expect(converted["controls"][0]["bipolar"]==var(false),"Recall converted control polarity");
    closeTo(converted["controls"][0]["value"],28.875,"Recall precise converted control value");
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    const auto checkHost=[&](const XmlElement& snapshot,double initial,const String& text){
        const auto xml=snapshot.toString();
        processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
        auto* knob=processor->getParameters()[1];
        closeTo(knob->getValue(),.28875,"DAW automation retains the same position");
        closeTo(knob->getDefaultValue(),initial,"DAW default follows the control's scale");
        expect(knob->getText(.25f,0)==text,"DAW parameter reports the converted scale");
    };
    checkHost(*bipolar,.5,"-50.0");
    checkHost(*unipolar,0.,"25.0");
}
void panelLayoutsAndMappings(){
    Chain original;
    auto model=patch(parse(R"([{"id":"a","kind":"wavetable"},{"id":"b","kind":"wavetable"}])"),
        parse(R"([{"id":"macro","name":"横向双极推子 1","type":"slider","min":-50,"max":50,"value":0,"maps":[
            {"node":"a","key":"index","label":"Wet","low":0.1,"high":0.9},
            {"node":"b","key":"index","label":"Mix","low":0.9,"high":0.1}]},
            {"id":"custom","name":"Space","type":"knob","min":0,"max":1,"value":0,"maps":[]}])"));
    original.editPatch(model);original.setControl("macro",25);
    auto p=original.patch();
    expect(p["controls"][0]["name"].toString()=="Wet +1" && !(bool)p["controls"][1]["autoName"],"legacy automatic and custom names");
    expect((int)p["controls"][0]["bounds"]["x"]==16 && (int)p["controls"][1]["bounds"]["x"]==176,"legacy panel order");
    closeTo(p["mods"][0]["index"],.7,"first mapped value");closeTo(p["mods"][1]["index"],.3,"inverted second value");
    const auto bounds=parse(R"({"x":137,"y":89,"width":348,"height":152})");
    p["controls"][0].getDynamicObject()->setProperty("bounds",bounds);
    original.editPatch(p);
    Chain recalled;recalled.restore(*original.snapshot("Panel"));auto saved=recalled.patch();
    expect(JSON::toString(saved["controls"][0]["bounds"])==JSON::toString(bounds),"exact free-positioned layout round trip");
    recalled.setControl("macro",-25);saved=recalled.patch();
    closeTo(saved["mods"][0]["index"],.3,"recalled first target");closeTo(saved["mods"][1]["index"],.7,"recalled second target");
    auto bad=saved.clone();bad["controls"][0]["bounds"].getDynamicObject()->setProperty("width",-1);
    bool rejected=false;try{recalled.editPatch(bad);}catch(const std::exception&){rejected=true;}
    expect(rejected && (int)recalled.patch()["controls"][0]["bounds"]["width"]==348,"reject invalid layout atomically");
    saved["controls"][0]["maps"].getArray()->remove(0);recalled.editPatch(saved);
    expect(recalled.patch()["controls"][0]["name"].toString()=="Mix","next target becomes the automatic name");
    saved=recalled.patch();saved["controls"][0]["maps"].getArray()->clear();recalled.editPatch(saved);
    expect(recalled.patch()["controls"][0]["name"].toString()==String("Horizontal Bipolar Fader 1"),"restore unmapped preset name");
}
void knobPresetNames(){
    auto model=patch(parse(R"([{"id":"wave","kind":"wavetable"}])"),parse(R"([
        {"id":"plain","type":"knob","orientation":"horizontal","name":"横向旋钮 12","min":0,"max":100,"value":17,"maps":[]},
        {"id":"mapped","type":"knob","orientation":"horizontal","name":"横向位置","autoName":true,"defaultName":"横向双极旋钮 3","min":-50,"max":50,"value":-9,
         "maps":[{"node":"wave","key":"index","label":"横向位置","low":0,"high":1}]},
        {"id":"manual","type":"knob","orientation":"horizontal","name":"横向旋钮 4","autoName":false,"defaultName":"横向旋钮 4","min":0,"max":100,"value":51,"maps":[]},
        {"id":"vertical","type":"knob","orientation":"vertical","name":"纵向双极旋钮 8","min":-50,"max":50,"value":-21,"maps":[]}
    ])"));
    Chain chain;chain.editPatch(model);
    Chain restored;restored.restore(*chain.snapshot("Knobs"));
    auto saved=restored.patch();
    const auto& knobs=saved["controls"];
    expect(knobs[0]["name"].toString()==String("Knob 12"),"numbered horizontal knob default");
    expect(knobs[1]["name"].toString()==String::fromUTF8("横向位置"),"mapped knob keeps parameter name");
    expect(knobs[2]["name"].toString()==String::fromUTF8("横向旋钮 4") && !(bool)knobs[2]["autoName"],"explicit knob name survives migration");
    expect(knobs[3]["name"].toString()==String("Bipolar Knob 8") && knobs[3]["orientation"].toString()=="vertical"
           && (double)knobs[3]["value"]==-21,"existing vertical knob survives round trip");
    auto* map=saved["controls"][1]["maps"][0].getDynamicObject();
    map->setProperty("label",String::fromUTF8("波表位置"));
    saved["mods"].getArray()->add(parse(R"({"id":"mix","kind":"modMixer"})"));
    saved["mods"].getArray()->add(parse(R"({"id":"source","kind":"lfo"})"));
    saved.getDynamicObject()->setProperty("modRoutes",parse(R"([
        {"from":"source","to":"mix","key":"mix","depth":0.5,"label":"混合输入"},
        {"from":"source","to":"wave","key":"index","depth":-0.25,"label":"波表位置"}])"));
    restored.editPatch(saved);
    saved=restored.patch();
    expect(saved["controls"][1]["name"].toString()=="Position","legacy built-in parameter label");
    expect(saved["modRoutes"][0]["label"].toString()=="Mixer Input" && saved["modRoutes"][1]["label"].toString()=="Position","legacy modulation target labels");
    closeTo(saved["modRoutes"][1]["depth"],-0.25,"preserve depth when updating label");
    saved["controls"][1]["maps"].getArray()->clear();restored.editPatch(saved);
    expect(restored.patch()["controls"][1]["name"].toString()==String("Bipolar Knob 3"),"unmapped knob returns to renamed default");
}
void panelColoursAndMeters(){
    Chain chain;
    auto p=patch(parse(R"([{"id":"osc","kind":"lfo","wave":"square","bipolar":false},
                           {"id":"a","kind":"wavetable","index":0.5},{"id":"b","kind":"wavetable","index":0.5}])"),
                 parse(R"([{"id":"dial","type":"knob","color":"#39A676","name":"Macro","min":-50,"max":50,"value":0,"maps":[
                             {"node":"a","key":"index","low":0,"high":1},{"node":"b","key":"index","low":0.9,"high":0.1}]}])"));
    p.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"osc","to":"b","key":"index","depth":-0.2}])"));
    chain.editPatch(p);
    AudioBuffer<float> silence(2,64);silence.clear();chain.process(silence);
    auto meter=chain.panelMeters()["dial"];expect((int)meter["mapping"]==1,"first modulated mapping");
    closeTo(meter["low"],.5,"unipolar reverse lower");closeTo(meter["high"],.75,"unipolar reverse upper");closeTo(meter["value"],.75,"live wavetable index");
    auto actual=chain.patch();closeTo(actual["controls"][0]["value"],0,"display preserves bipolar macro value");
    closeTo(actual["mods"][2]["index"],.5,"display preserves wavetable base");
    Chain recalled;recalled.restore(*chain.snapshot("Panel"));expect(recalled.patch()["controls"][0]["color"].toString()=="#39A676","colour recall");
    auto invalid=actual.clone();invalid["controls"][0].getDynamicObject()->setProperty("color","not a colour");
    bool rejected=false;try{chain.editPatch(invalid);}catch(const std::exception&){rejected=true;}
    expect(rejected && chain.hasPanelMeters(),"invalid colour rejected atomically");
    actual["controls"][0]["maps"].getArray()->remove(1);chain.editPatch(actual);
    expect(!chain.hasPanelMeters() && !chain.panelMeters().hasProperty("dial"),"remapping clears meter without rebuilding the audio graph");

    auto curves=patch(parse(R"([{"id":"curve","kind":"curves","points":[{"x":0,"y":0.25},{"x":1,"y":0.75}]},
                                {"id":"env","kind":"ad","attack":0,"decay":10000},{"id":"w","kind":"wavetable","index":0.7}])"),
                      parse(R"([{"id":"fader","name":"Mix","type":"slider","min":0,"max":1,"value":0.7,
                                "maps":[{"node":"w","key":"index","low":0,"high":1}]}])"));
    curves.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"curve","to":"w","key":"index","depth":0.4},
                                                                 {"from":"env","to":"w","key":"index","depth":-0.1}])"));
    chain.editPatch(curves);chain.process(silence);
    auto before=chain.panelMeters()["fader"];
    closeTo(before["low"],.4,"custom curve and negative envelope lower bound");
    closeTo(before["high"],.9,"custom curve and negative envelope upper bound");
    chain.audition("env",true);chain.process(silence);
    expect((double)chain.panelMeters()["fader"]["value"]<(double)before["value"]-.09,"triggered envelope moves the meter");
}
void exportConnections(){
    Chain chain;
    expect(!chain.exportConnections()["blocked"] && chain.exportConnections()["issues"].size()==0,"empty serial chain passes audio through");
    auto empty=chain.patch();
    empty.getDynamicObject()->setProperty("links",Array<var>{});
    chain.editPatch(empty);
    expect((bool)chain.exportConnections()["blocked"] && chain.snapshot("Draft")!=nullptr,"disconnected layout remains editable and serializable");

    Slots slots;
    for(const auto* id:{"a","b","c"}){
        auto slot=std::make_shared<Slot>();slot->id=id;slot->type.name="Delay";slot->fx=std::make_unique<Gain>();
        slots.push_back(std::move(slot));
    }
    auto inspect=[&](std::initializer_list<std::pair<String,String>> wires,var mods=Array<var>{},var routes=Array<var>{}){
        auto model=patch(mods);Array<var> links;
        for(const auto& wire:wires)links.add(object({{"from",wire.first},{"to",wire.second}}));
        model.getDynamicObject()->setProperty("links",links);
        model.getDynamicObject()->setProperty("modRoutes",routes);
        RoutePlan plan(slots,model,64,48000);
        return plan.exportConnections(slots);
    };
    auto verify=[](const var& check,bool blocked,std::initializer_list<const char*> ports){
        StringArray actual,wanted;
        for(const auto& issue:*check["issues"].getArray())actual.add(issue["node"].toString()+"/"+issue["port"].toString());
        for(const auto* port:ports)wanted.add(port);
        expect((bool)check["blocked"]==blocked && actual==wanted,"export connections: "+JSON::toString(check));
    };
    verify(inspect({}),true,{"IN/output","OUT/input"});
    verify(inspect({{"a","OUT"}}),true,{"IN/output"});
    verify(inspect({{"IN","b"}}),true,{"OUT/input"});
    const auto follower=parse(R"([{"id":"env","kind":"follower","listen":"a"}])");
    const auto modulation=parse(R"([{"from":"env","to":"b","key":"id:gain","depth":0.1}])");
    verify(inspect({{"IN","a"},{"b","OUT"}},follower,modulation),true,{"a/output","b/input"});
    auto loose=inspect({{"IN","OUT"},{"IN","a"},{"b","OUT"}});
    verify(loose,false,{"a/output","b/input","c/input","c/output"});
    expect(loose["issues"][0]["label"].toString()=="01 · Delay" && loose["issues"][1]["label"].toString()=="02 · Delay","identify repeated plugin instances");
    verify(inspect({{"IN","OUT"},{"b","a"},{"a","c"}}),false,{"b/input","c/output"});
    slots[2]->bypass=true;
    verify(inspect({{"IN","c"},{"IN","b"},{"c","a"},{"b","a"},{"a","OUT"},{"c","OUT"}}),false,{});
    verify(inspect({{"IN","a"},{"IN","c"},{"c","b"},{"b","OUT"}},follower,modulation),false,{});
}
void auxiliaryInsertChannels(){
    struct AuxProbe final : Gain {
        void processBlock(AudioBuffer<float>& buffer,MidiBuffer&) override{
            expect(buffer.getNumChannels()==6,"The processor receives all active input and output channels");
            for(int ch=2;ch<6;++ch){
                expect(buffer.getMagnitude(ch,0,buffer.getNumSamples())==0.f,"Unrouted auxiliary channels start silent on every slice");
                FloatVectorOperations::fill(buffer.getWritePointer(ch),8.f,buffer.getNumSamples());
            }
        }
    };
    auto slot=std::make_shared<Slot>();slot->id="fx";slot->fx=std::make_unique<AuxProbe>();
    slot->fx->setPlayConfigDetails(4,6,48000,128);
    auto model=patch(Array<var>{});
    model.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"fx"},{"from":"fx","to":"OUT"}])"));
    Slots slots{slot};RoutePlan plan(slots,model,128,48000);
    plan.observeWires=true;plan.observeSamples=2048;
    MidiBuffer midi;
    for(const int size:{128,19,273,128}){
        AudioBuffer<float> audio(2,size);
        for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(audio.getWritePointer(ch),ch==0?.25f:-.5f,size);
        plan.render(audio,slots,midi,nullptr,128);
        for(int ch=0;ch<2;++ch)for(int i=0;i<size;++i)
            expect(audio.getSample(ch,i)==(ch==0?.25f:-.5f),"Only the main stereo output reaches OUT");
        expect(plan.stages[plan.stageFor[0]].activity.peaks[0]==.5f,"Cable activity excludes auxiliary outputs");
    }
}
void midiSourceSignals(){
    auto model=patch(parse(R"([
        {"kind":"midi","id":"keys","ccs":[0,74,127]},
        {"kind":"ar","id":"env","gates":["keys"],"attack":0,"release":0}
    ])"));
    model.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"keys","to":"OUT"}])"));
    model.getDynamicObject()->setProperty("panelWidgets",parse(R"([{"id":"scope","kind":"modulationScope",
        "name":"CC","source":"keys","sourcePort":78,"bounds":{"x":0,"y":0,"width":220,"height":100}}])"));
    Array<var> routes;
    for(int port:{0,1,2,3,4,78,131}){
        const auto id="cv"+String(port);
        model["mods"].getArray()->add(object({{"id",id},{"kind","modMixer"}}));
        routes.add(object({{"from","keys"},{"fromPort",port},{"to",id},{"key","mix"},{"depth",1.}}));
    }
    model.getDynamicObject()->setProperty("modRoutes",routes);
    Chain synth(true,true);synth.prepare(48000,47);synth.editPatch(model.clone());synth.graphStatus(true);
    auto render=[&](int count,MidiBuffer events){
        const auto original=events;
        AudioBuffer<float> audio(2,count);audio.clear();
        synth.process(audio,nullptr,false,&events);
        expect(events.getNumEvents()==original.getNumEvents(),"MIDI source sends each event exactly once");
        auto expected=original.begin();
        for(const auto event:events){
            const auto reference=*expected++;
            expect(event.samplePosition==reference.samplePosition && event.numBytes==reference.numBytes
                && std::memcmp(event.data,reference.data,event.numBytes)==0,"MIDI bytes, channel and sample offset");
        }
        return synth.graphStatus(true)["levels"].clone();
    };
    MidiBuffer input;
    input.addEvent(MidiMessage::noteOn(2,48,(uint8)54),3);
    input.addEvent(MidiMessage::controllerEvent(2,0,31),31);
    input.addEvent(MidiMessage::controllerEvent(2,1,89),32);
    input.addEvent(MidiMessage::controllerEvent(2,74,117),47);
    input.addEvent(MidiMessage::pitchWheel(2,0),51);
    input.addEvent(MidiMessage::noteOn(5,67,(uint8)102),63);
    input.addEvent(MidiMessage::channelPressureChange(5,72),82);
    input.addEvent(MidiMessage::controllerEvent(5,127,64),96);
    auto levels=render(97,input);
    closeTo(levels["cv0"]["value"],67./127,"Last note pitch");
    closeTo(levels["cv1"]["value"],102./127,"Velocity");
    closeTo(levels["cv2"]["value"],89./127,"Modwheel");
    closeTo(levels["cv3"]["value"],-1,"Pitchwheel minimum");
    closeTo(levels["cv4"]["value"],31./127,"CC 0");
    closeTo(levels["cv78"]["value"],117./127,"CC 74");
    closeTo(levels["cv131"]["value"],64./127,"CC 127");
    closeTo(levels["env"]["value"],1,"MIDI Gate drives an envelope");
    expect((int)levels["keys"]["midiValues"]["78"]["value"]==117 && (bool)levels["keys"]["midiValues"]["78"]["active"],"CC activity and raw readout");
    auto edited=synth.patch();
    edited["mods"][0]["ccs"].getArray()->remove(0);
    edited["modRoutes"].getArray()->remove(4);
    synth.editPatch(edited);
    input.clear();
    input.addEvent(MidiMessage::noteOff(5,67),0);
    input.addEvent(MidiMessage::pitchWheel(2,16383),1);
    levels=render(512,input);
    closeTo(levels["cv0"]["value"],48./127,"Return to previous held key");
    closeTo(levels["cv1"]["value"],54./127,"Restore previous velocity");
    closeTo(levels["cv3"]["value"],1,"Pitchwheel maximum");
    closeTo(levels["cv78"]["value"],117./127,"Deleting CC 0 preserves CC 74");
    expect((bool)levels["keys"]["gate"] && synth.panelMeters()["scope"]["high"].size()>0,"Held note and CC scope survive live graph edits");
    input.clear();input.addEvent(MidiMessage::noteOn(2,48,(uint8)0),0);
    input.addEvent(MidiMessage::pitchWheel(2,8192),0);
    levels=render(1,input);
    closeTo(levels["cv3"]["value"],0,"Pitchwheel centre");
    closeTo(levels["env"]["value"],0,"Zero velocity releases the last key");
    input.clear();input.addEvent(MidiMessage::noteOn(3,60,(uint8)118),0);
    input.addEvent(MidiMessage::noteOn(4,60,(uint8)110),0);input.addEvent(MidiMessage::allNotesOff(4),1);
    levels=render(2,input);
    closeTo(levels["cv1"]["value"],118./127,"All Notes Off respects the MIDI channel");
    auto saved=synth.snapshot("Keys");expect(saved->getIntAttribute("version")==44,"MIDI source format");
    Chain restored;restored.restore(*saved);
    for(auto key:{"mods","modRoutes","midiLinks","panelWidgets"})
        expect(JSON::toString(restored.patch()[key])==JSON::toString(synth.patch()[key]),"Recall MIDI "+String(key));
    expect(!(bool)restored.graphStatus(true)["levels"]["keys"]["gate"],"A snapshot must not restore held keys");
    synth.resetTimeEffects();levels=render(17,{});
    expect(!(bool)levels["keys"]["gate"] && (double)levels["cv78"]["value"]==0.,"Host reset clears notes and CCs");
    for(auto bad:{"[1]","[74,74]","[74.5]","[-1]","[128]","[0]"}){
        auto invalid=synth.patch();invalid["mods"][0].getDynamicObject()->setProperty("ccs",parse(bad));
        bool rejected=false;try{synth.editPatch(invalid);}catch(const std::exception&){rejected=true;}
        expect(rejected,"Reject duplicate, invalid or missing routed CC");
    }
    for(bool instrument:{false,true}){
        Chain chain(true,instrument);
        auto first=patch(parse(R"([{"kind":"osc","id":"osc"}])"));
        first.getDynamicObject()->setProperty("links",parse(R"([{"from":"osc","to":"OUT"}])"));
        chain.editPatch(first,{},parse(R"({"id":"osc","midiPosition":{"x":40,"y":56}})"));
        auto p=chain.patch();
        const String source=p["midiLinks"][0]["from"].toString();
        expect(p["mods"].size()==(instrument?2:1) && (instrument?source==p["mods"][1]["id"].toString():source=="IN"),
               "Only RigLoom Instrument inserts a MIDI node");
        expect(!chain.exportConnections()["blocked"],"Automatically connected instrument is playable");
        if(!instrument){
            Chain legacy(true,true);legacy.restore(*chain.snapshot("Legacy"));
            expect(legacy.patch()["midiLinks"][0]["from"]==var("IN") && legacy.patch()["mods"].size()==1,"Legacy IN cables stay intact");
            continue;
        }
        p["mods"].getArray()->add(parse(R"({"kind":"operatorFm","id":"second"})"));
        chain.editPatch(p,{},object({{"id","second"}}));
        p=chain.patch();
        expect(p["mods"].size()==3 && p["midiLinks"].size()==2 && p["midiLinks"][1]["from"]==var(source),"Two instruments share one source");
        const auto copied=chain.copyNodes(parse(R"({"osc":{"x":384,"y":56}})"));
        const auto pasted=chain.pasteNodes(copied,{384,216},{});
        expect(pasted["patch"]["midiLinks"].size()==3 && pasted["patch"]["midiLinks"][2]["from"]==var(source)
            && pasted["patch"]["midiLinks"][2]["to"]==pasted["ids"][0],"Duplicate an instrument without losing its MIDI source");
        p["midiLinks"].getArray()->remove(0);chain.editPatch(p);
        expect(chain.patch()["midiLinks"].size()==1,"Do not reconnect a manually disconnected instrument");
    }
}
void midiSourceInHost(const File& bundle){
    Chain instrument(true,true);
    auto p=patch(parse(R"([{"kind":"osc","id":"osc"},{"kind":"gain","id":"amp"}])"));
    p.getDynamicObject()->setProperty("links",parse(R"([{"from":"osc","to":"amp"},{"from":"amp","to":"OUT"}])"));
    instrument.editPatch(p,{},object({{"id","osc"}}));
    p=instrument.patch();
    auto& source=p["mods"][2];
    source.getDynamicObject()->setProperty("ccs",Array<var>{74});
    p.getDynamicObject()->setProperty("modRoutes",Array<var>{object({{"from",source["id"]},{"fromPort",78},
        {"to","amp"},{"key","amplitude"},{"depth",1.}})});
    instrument.editPatch(p);
    const auto state=instrument.snapshot("MIDI performance");
    auto host=loadBouncePlugin(bundle,state->toString(),true);
    host->prepareToPlay(48000,512);
    AudioBuffer<float> audio(2,512);audio.clear();
    MidiBuffer events;
    events.addEvent(MidiMessage::noteOn(1,60,(uint8)110),3);
    events.addEvent(MidiMessage::controllerEvent(1,74,127),79);
    events.addEvent(MidiMessage::controllerEvent(1,74,0),403);
    host->processBlock(audio,events);
    expect(audio.getMagnitude(0,79)==0 && audio.getMagnitude(79,324)>.001f && audio.getMagnitude(403,109)==0,
           "RigLoom Instrument restores the MIDI bus and sample-accurate CC mapping from DAW state");
    host->releaseResources();
}
void midiAndBypass(){
    midiSourceSignals();
    struct Voice final : Gain {
        bool acceptsMidi() const override{return true;}
        bool producesMidi() const override{return true;}
        bool held=false;
        std::vector<int> blocks;
        void processBlock(AudioBuffer<float>& audio,MidiBuffer& midi) override{
            blocks.push_back(audio.getNumSamples());
            auto event=midi.begin();
            for(int i=0;i<audio.getNumSamples();++i){
                while(event!=midi.end() && (*event).samplePosition==i){
                    const auto m=(*event++).getMessage();
                    if(m.isNoteOn())held=true;
                    if(m.isNoteOff() || m.isAllNotesOff())held=false;
                }
                for(int ch=0;ch<audio.getNumChannels();++ch)audio.setSample(ch,i,held?.125f:0.f);
            }
        }
    };
    auto voice=std::make_shared<Slot>(),fx=std::make_shared<Slot>();
    voice->id="voice";voice->type.isInstrument=true;voice->fx=std::make_unique<Voice>();
    fx->id="fx";fx->fx=std::make_unique<Gain>();
    Slots slots{voice,fx};
    {
        auto graph=patch(parse(R"([{"id":"host","kind":"midi"}])"));
        graph.getDynamicObject()->setProperty("links",parse(R"([{"from":"voice","to":"OUT"}])"));
        graph.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"host","to":"voice"}])"));
        RoutePlan plan(slots,graph,47,48000);
        AudioBuffer<float> audio(2,107);audio.clear();MidiBuffer events;
        events.addEvent(MidiMessage::noteOn(3,51,(uint8)96),17);events.addEvent(MidiMessage::noteOff(3,51),83);
        plan.render(audio,slots,events,nullptr,47);
        expect(static_cast<Voice*>(voice->fx.get())->blocks==std::vector<int>{47,47,13},"MIDI thru preserves hosted processing blocks");
        for(int i=0;i<107;++i)closeTo(audio.getSample(0,i),i>=17 && i<83?.125:0,"Hosted voice MIDI timing");
    }
    auto model=patch(Array<var>{});
    model.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"IN","to":"voice"},{"from":"voice","to":"OUT"},{"from":"IN","to":"OUT"}])"));
    for(bool parallel:{false,true})for(bool bypass:{false,true})for(bool muteVoice:{false,true}){
        fx->bypass=bypass;voice->bypass=muteVoice;
        model.getDynamicObject()->setProperty("links",parse(R"([{"from":"voice","to":"fx"},{"from":"fx","to":"OUT"}])"));
        if(parallel)model["links"].getArray()->add(object({{"from","IN"},{"to","OUT"}}));
        RoutePlan plan(slots,model,32,48000);
        expect(!plan.exportConnections(slots)["blocked"],"instrument is a valid audio source");
        MidiBuffer midi;
        midi.addEvent(MidiMessage::noteOn(3,63,(uint8)96),17);midi.addEvent(MidiMessage::noteOff(3,63),83);
        AudioBuffer<float> audio(2,117);
        for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(audio.getWritePointer(ch),ch==0?.25f:-.5f,117);
        plan.render(audio,slots,midi,nullptr,32);
        for(int ch=0;ch<2;++ch)for(int i=0;i<117;++i){
            const double synth=!muteVoice && i>=17 && i<83?.125:0;
            closeTo(audio.getSample(ch,i),synth*(bypass?1.:.35)+(parallel?(ch==0?.25:-.5):0.),"per-node bypass and sample-accurate MIDI");
        }
        expect(midi.getNumEvents()==4,"MIDI branches merge at OUT");
        int n=0;for(const auto e:midi){
            expect(e.samplePosition==(n++<2?17:83) && e.getMessage().getChannel()==3 && e.getMessage().getNoteNumber()==63,"MIDI timestamps and channel");}
    }
    Chain saved,reopened;
    auto through=saved.patch();
    through.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"IN","to":"OUT"}])"));
    saved.editPatch(through);
    auto snapshot=saved.snapshot("MIDI thru");expect(snapshot->getIntAttribute("version")==4,"MIDI snapshot version");
    reopened.restore(*snapshot);
    expect(reopened.patch()["midiLinks"].size()==1,"MIDI cable survives snapshot restore");
    model.getDynamicObject()->setProperty("midiLinks",Array<var>{});
    model["links"].getArray()->removeLast();
    RoutePlan silent(slots,model,32,48000);
    expect((bool)silent.exportConnections(slots)["blocked"],"disconnected instrument input is reported");
}
void panelRegions(){
    Chain studio,recall;
    auto model=studio.patch();
    auto regions=parse(R"([{"id":"drive","name":"失真区","bounds":{"x":8,"y":16,"width":328,"height":224}},
                           {"id":"space","name":"混响区","bounds":{"x":352,"y":16,"width":328,"height":224}}])");
    model.getDynamicObject()->setProperty("regions",regions);
    studio.editPatch(model);
    auto file=studio.snapshot("Sections");
    expect(file->getIntAttribute("version")==2,"visual regions retain v2 compatibility");
    recall.restore(*file);
    auto restored=recall.patch();
    expect(restored["controls"].size()==0 && JSON::toString(restored["regions"])==JSON::toString(regions),"regions-only snapshot round trip");
    auto controls=parse(R"([{"id":"knob","name":"Drive","type":"knob","min":0,"max":1,"value":0.4,"maps":[],
                                  "bounds":{"x":24,"y":56,"width":144,"height":144}}])");
    restored.getDynamicObject()->setProperty("controls",controls);recall.editPatch(restored);
    auto saved=recall.patch();
    auto reject=[&](var bad){
        bool rejected=false;
        try{recall.editPatch(bad);}catch(const std::exception&){rejected=true;}
        expect(rejected && JSON::toString(recall.patch())==JSON::toString(saved),"invalid region edit is atomic");
    };
    auto bad=saved.clone();bad["regions"][0].getDynamicObject()->setProperty("id","knob");reject(bad);
    bad=saved.clone();bad["regions"][0].getDynamicObject()->setProperty("name","  ");reject(bad);
    bad=saved.clone();bad["regions"][0]["bounds"].getDynamicObject()->setProperty("height",0);reject(bad);
    bad=saved.clone();bad.getDynamicObject()->setProperty("regions","invalid");reject(bad);
    auto edit=saved.clone();edit["regions"].getArray()->remove(0);recall.editPatch(edit);
    expect(JSON::toString(saved["controls"])==JSON::toString(recall.patch()["controls"]),"deleting a background preserves its controls");
}

Component* findNamedComponent(Component& parent,const String& name){
    if(parent.getName()==name || parent.getTitle()==name)return &parent;
    for(auto* child:parent.getChildren())
        if(auto* match=findNamedComponent(*child,name))return match;
    return nullptr;
}
void panelTextItems(){
    Chain chain;
    const auto old=chain.snapshot("Empty");
    auto patch=chain.patch();
    const String label=String::fromUTF8("Parallel Drum Bus");
    const String comment=String::fromUTF8("鼓组并行压缩\n先调整 Attack 保留鼓头，再用 Mix 混入压缩信号。");
    auto items=Array<var>{
        object({{"id","label"},{"kind","label"},{"text",label},{"color","#A8DDFD"},
                {"bounds",object({{"x",8},{"y",8},{"width",352},{"height",32}})}}),
        object({{"id","comment"},{"kind","comment"},{"text",comment},
                {"bounds",object({{"x",8},{"y",48},{"width",352},{"height",96}})}})
    };
    patch.getDynamicObject()->setProperty("texts",items);chain.editPatch(patch);
    auto state=chain.snapshot("Text")->toString();
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    processor->setStateInformation(state.toRawUTF8(),(int)state.getNumBytesAsUTF8());
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    for(auto text:{label,comment}){
        auto* item=findNamedComponent(*editor,text);
        expect(item && item->isVisible() && editor->getLocalBounds().contains(editor->getLocalArea(item,item->getLocalBounds())),"Readable native text-only panel");
    }
    auto file=SystemStats::getEnvironmentVariable("RIGLOOM_TEXT_PREVIEW",{});
    if(file.isNotEmpty()){
        MemoryOutputStream png;
        expect(PNGImageFormat().writeImageToStream(editor->createComponentSnapshot(editor->getLocalBounds()),png)
               && File(file).replaceWithData(png.getData(),png.getDataSize()),"Save native text panel preview");
    }
    MemoryBlock saved;processor->getStateInformation(saved);
    Chain restored;restored.restore(*parseXML(saved.toString()));
    expect(JSON::toString(restored.patch()["texts"])==JSON::toString(items) && restored.panelControls().size()==0,
           "Project retains text, colour and geometry without automation slots");
    restored.restore(*old);expect(restored.patch()["texts"].size()==0,"Legacy project clears panel text");
}
void analyzerTaps(){
    auto model=patch(Array<var>{});
    const auto rect=object({{"x",12},{"y",16},{"width",192},{"height",128}});
    auto meter=[&](String id,String kind,String source){return object({{"id",id},{"name",id},{"kind",kind},{"source",source},{"bounds",rect}});};
    model.getDynamicObject()->setProperty("analyzers",Array<var>{
        meter("dry","peak","IN"),meter("processed","peak","fx"),meter("loud","loudness","fx"),
        meter("reference","loudness","IN"),meter("mono","monoPeak","IN"),meter("unpatched","peak","")});
    model.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"OUT"},{"from":"IN","to":"fx"}])"));
    auto fx=std::make_shared<Slot>();fx->id="fx";fx->fx=std::make_unique<Gain>();fx->fx->getParameters()[0]->setValue(.5);
    for(const int rate:{44100,48000,96000}){
        Render run(model,rate,{fx});CriticalSection audioLock;
        auto read=[&](){auto result=object({});run.plan.analysis.appendReadings(result,audioLock);return result;};
        expect(read()["dry"]["l"].isVoid() && !read().hasProperty("unpatched"),"silent and unpatched readings");
        for(int start=0;start<rate*4;){
            int n=jmin(317,rate*4-start);AudioBuffer<float> buffer(2,n);
            for(int i=0;i<n;++i){
                const auto t=(float)std::sin(MathConstants<double>::twoPi*1000*(start+i)/rate);
                buffer.setSample(0,i,t*.5f);buffer.setSample(1,i,t*.25f);
            }
            AudioBuffer<float> dry;dry.makeCopyOf(buffer);
            run.plan.render(buffer,run.slots,run.midi,nullptr,512);
            for(int ch=0;ch<2;++ch)expect(std::equal(buffer.getReadPointer(ch),buffer.getReadPointer(ch)+n,dry.getReadPointer(ch)),"analysis branch changed audio output");
            start+=n;
            if(start<rate*3)expect(read()["loud"]["s"].isVoid(),"premature short-term loudness");
            if(start<rate*.4)expect(read()["reference"]["i"].isVoid(),"premature integrated loudness");
        }
        const auto result=read();
        closeTo(result["dry"]["l"],-6.0206,"input peak",.01);closeTo(result["dry"]["r"],-12.0412,"right input peak",.01);
        closeTo(result["processed"]["l"],-12.0412,"post-plugin peak",.01);
        closeTo(result["mono"]["mono"],Decibels::gainToDecibels(.375), "sample peak of the mono fold-down",.01);
        closeTo(result["reference"]["m"],-8.1,"FFmpeg 1 kHz stereo momentary reference",.06);
        closeTo(result["reference"]["s"],-8.1,"FFmpeg 1 kHz stereo short-term reference",.06);
        closeTo(result["reference"]["i"],-8.1,"gated integrated loudness of reference tone",.11);
        closeTo((double)result["loud"]["m"]-(double)result["reference"]["m"],-6.0206,"relative branch loudness");
        expect(run.plan.exportConnections(run.slots)["issues"].size()==0,"analyzer is a valid branch destination");
    }
    Chain studio,recall;studio.prepare(48000,512);auto p=studio.patch();
    auto mono=meter("Mono meter","monoPeak","IN");
    mono.getDynamicObject()->setProperty("bounds",object({{"x",220},{"y",16},{"width",192},{"height",96}}));
    p.getDynamicObject()->setProperty("analyzers",Array<var>{meter("Input loudness","loudness","IN"),mono});
    p.getDynamicObject()->setProperty("analyzerPosition",object({{"x",-64},{"y",128}}));
    studio.editPatch(p);
    auto tone=[&](int blocks,float left,float right){
        AudioBuffer<float> b(2,480);
        for(int n=0;n<blocks;++n){
            for(int i=0;i<480;++i){
                const auto x=(float)std::sin(MathConstants<double>::twoPi*i/48.);
                b.setSample(0,i,left*x);b.setSample(1,i,right*x);
            }
            studio.process(b);
        }
    };
    tone(10,.5f,-.5f);
    expect(studio.panelMeters()["Mono meter"]["mono"].isVoid(),"opposite polarities cancel in mono");
    tone(10,.5f,0.f);
    closeTo(studio.panelMeters()["Mono meter"]["mono"],Decibels::gainToDecibels(.25),"single-sided mono peak",.001);
    tone(800,.5f,.5f);
    closeTo(studio.panelMeters()["Mono meter"]["mono"],Decibels::gainToDecibels(.5),"dual mono unity",.001);
    auto legacyModel=studio.patch();
    legacyModel["analyzers"].getArray()->remove(1);
    const auto reference=(double)studio.panelMeters()["Input loudness"]["i"];
    p=studio.patch();
    p["analyzers"][0].getDynamicObject()->setProperty("orientation","vertical");
    for(const auto key:{"showI","showM","showS"})p["analyzers"][0].getDynamicObject()->setProperty(key,false);
    studio.editPatch(p);
    closeTo(studio.panelMeters()["Input loudness"]["i"],reference,"visibility keeps programme history");
    p=studio.patch();p["analyzers"].getArray()->add(meter("Scope","oscilloscope","IN"));
    studio.editPatch(p);
    closeTo(studio.panelMeters()["Input loudness"]["i"],reference,"adding a different tap preserves programme history");
    tone(500,.005f,.005f);
    const auto quiet=studio.panelMeters()["Input loudness"];
    expect((double)quiet["s"]<reference-35.,"short-term follows quiet programme");
    closeTo(quiet["i"],reference,"relative gate excludes quiet programme",.15);
    tone(500,0.f,0.f);
    closeTo(studio.panelMeters()["Input loudness"]["i"],reference,"silence does not dilute integrated loudness",.15);
    p=studio.patch();p["analyzers"][0].getDynamicObject()->setProperty("showI",true);
    studio.editPatch(p);auto xml=studio.snapshot("Meters");recall.restore(*xml);
    expect(recall.patch()["analyzers"][0]["orientation"]==var("vertical"),"Meter orientation retained in snapshot");
    expect(recall.patch()["analyzerPosition"]["x"]==var(-64) && recall.hasPanelMeters(),"analyzer snapshot round trip");
    auto processor=std::unique_ptr<AudioProcessor>(createPluginFilter());const auto state=xml->toString();
    processor->setStateInformation(state.toRawUTF8(),(int)state.getNumBytesAsUTF8());
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    auto* widget=findNamedComponent(*editor,"Input loudness");
    expect(widget && editor->getLocalBounds().contains(editor->getLocalArea(widget,widget->getLocalBounds())),"Recall analyzer-only authored panel");
    auto* monoWidget=findNamedComponent(*editor,"Mono meter");
    expect(widget->getDescription()=="I" && monoWidget && monoWidget->getDescription()=="MONO","native panel honours saved visible readings");
    MemoryBlock saved;processor->getStateInformation(saved);
    auto reopened=std::unique_ptr<AudioProcessor>(createPluginFilter());
    reopened->setStateInformation(saved.getData(),(int)saved.getSize());
    std::unique_ptr<AudioProcessorEditor> reopenedEditor(reopened->createEditor());
    auto* reopenedMeter=findNamedComponent(*reopenedEditor,"Input loudness");
    expect(reopenedMeter && reopenedMeter->getDescription()=="I","DAW state round-trip preserves visible rows");
    studio.editPatch(legacyModel);
    auto legacy=studio.snapshot("No visibility fields")->toString();
    auto oldSession=std::unique_ptr<AudioProcessor>(createPluginFilter());
    oldSession->setStateInformation(legacy.toRawUTF8(),(int)legacy.getNumBytesAsUTF8());
    std::unique_ptr<AudioProcessorEditor> oldEditor(oldSession->createEditor());
    auto* oldMeter=findNamedComponent(*oldEditor,"Input loudness");
    expect(oldMeter && oldMeter->getDescription()=="M, S, I","missing visibility fields default to all readings");
    p["analyzers"][0].getDynamicObject()->setProperty("source","missing");
    bool rejected=false;try{recall.editPatch(p);}catch(const std::exception&){rejected=true;}
    expect(rejected && recall.patch()["analyzers"][0]["source"]==var("IN"),"stale analyzer input rejected atomically");
}
void verticalMeterRecall(){
    Chain studio;
    auto model=studio.patch(); Array<var> meters;
    for(const String kind:{"peak","monoPeak","loudness"}){
        auto rect=object({{"x",meters.size()*168},{"y",0},{"width",160},{"height",208}});
        meters.add(object({{"id",kind},{"kind",kind},{"name",kind=="peak"?"Stereo Peak":kind=="monoPeak"?"Mono Peak":"Loudness"},
                           {"orientation","vertical"},{"source","IN"},{"showName",kind=="monoPeak"},{"bounds",rect}}));
    }
    model.getDynamicObject()->setProperty("analyzers",meters);
    studio.editPatch(model);
    const auto xml=studio.snapshot("Vertical meters")->toString();
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    MemoryBlock saved; processor->getStateInformation(saved);
    processor.reset(createPluginFilter()); processor->setStateInformation(saved.getData(),(int)saved.getSize());
    processor->prepareToPlay(48000,480);
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    AudioBuffer<float> buffer(2,480); MidiBuffer midi;
    for(int n=0;n<410;++n){
        for(int i=0;i<480;++i){
            const auto sample=(float)std::sin(MathConstants<double>::twoPi*i/48.);
            buffer.setSample(0,i,.5f*sample);buffer.setSample(1,i,.125f*sample);
        }
        processor->processBlock(buffer,midi);
    }
    for(const auto& m:meters){
        auto* widget=findNamedComponent(*editor,m["name"].toString());
        expect(widget!=nullptr,"Vertical meter restored from host state");
        const int expected=m["kind"]==var("peak")?2:m["kind"]==var("monoPeak")?1:3;
        const int nearTop=(bool)m["showName"]?54:31;
        int columns=0;const auto deadline=Time::getMillisecondCounterHiRes()+1500.;
        while(columns!=expected && Time::getMillisecondCounterHiRes()<deadline){
            dispatchEditorTestFrame();
            const auto image=widget->createComponentSnapshot(widget->getLocalBounds());
            const auto filled=[&](int x,int y){
                const auto p=image.getPixelAt(x,y);
                return p.getGreen()>p.getRed()+35 && p.getGreen()>p.getBlue()+6;
            };
            columns=0;
            for(int x=1;x<image.getWidth();++x){
                // A partially filled vertical rail is active near its base and empty near its top.
                if(filled(x,152) && !filled(x-1,152)){++columns;expect(!filled(x,nearTop),"Vertical rail grows from its base");}
            }
        }
        expect(columns==expected,"Native live columns for "+m["name"].toString()+": "+String(columns));
    }
    if(const auto path=SystemStats::getEnvironmentVariable("RIGLOOM_VERTICAL_METER_PREVIEW",{});path.isNotEmpty()){
        MemoryOutputStream png;
        expect(PNGImageFormat().writeImageToStream(editor->createComponentSnapshot(editor->getLocalBounds()),png)
               && File(path).replaceWithData(png.getData(),png.getDataSize()),"Capture native vertical meters");
    }
    processor->releaseResources();
}
void recallScopeAnimation(){
    Chain forge;forge.editPatch(patch(parse(R"([{"id":"lfo","name":"Test scope","kind":"lfo","rate":3}])")));
    const auto xml=forge.snapshot("Scope")->toString();
    std::unique_ptr<AudioProcessor> bridge(createPluginFilter());
    bridge->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    bridge->prepareToPlay(48000,512);
    std::unique_ptr<AudioProcessorEditor> editor(bridge->createEditor());
    auto* widget=findNamedComponent(*editor,"Test scope");expect(widget!=nullptr,"native scope component");
    const auto area=widget->getLocalBounds().reduced(12,0).withTrimmedTop(39).withHeight(32);
    auto frame=[&]{return widget->createComponentSnapshot(area);};
    const auto idle=frame();
    auto tick=[](){Thread::sleep(55);Timer::callPendingTimersSynchronously();};
    tick();MidiBuffer midi;AudioBuffer<float> buffer(2,512);
    auto run=[&]{for(int i=0;i<12;++i){buffer.clear();bridge->processBlock(buffer,midi);}tick();return frame();};
    auto changes=[&](const Image& a,const Image& b){
        int different=0;
        for(int y=0;y<a.getHeight();++y)for(int x=0;x<a.getWidth();++x)different+=a.getPixelAt(x,y)!=b.getPixelAt(x,y);
        return different;
    };
    // The first UI poll subscribes to scope samples. Wait for two actual
    // changes without assuming a particular timer tick armed that subscription.
    auto nextFrame=[&](const Image& previous) {
        for (int attempt=0;attempt<8;++attempt) {
            auto image=run();
            if (changes(previous,image)>12) return image;
        }
        throw std::runtime_error("Bridge waveform did not advance offscreen.");
    };
    const auto first=nextFrame(idle);
    nextFrame(first);
    bridge->releaseResources();
}
void recallPanelFaces(){
    PanelArtwork artwork;
    const auto palette=JSON::parse(String::fromUTF8(BinaryData::theme_json,BinaryData::theme_jsonSize));
    const auto accent=Colour::fromRGB(55,171,120);
    auto closeColour=[](Colour a,Colour b){
        return a.getAlpha()>200 && std::abs(a.getRed()-b.getRed())<8 && std::abs(a.getGreen()-b.getGreen())<8
                                && std::abs(a.getBlue()-b.getBlue())<8;
    };
    for(const char* mode:{"dark","graphite"}){
        artwork.theme=palette[mode];
        for(bool region:{false,true}){
            Image card(Image::ARGB,128,96,true);
            { Graphics g(card); artwork.surfaceCard(g,card.getBounds().toFloat(),region); }
            const auto top=card.getPixelAt(14,14),bottom=card.getPixelAt(114,82);
            if(String(mode)=="dark")
                expect(region ? top.getRed()+6<bottom.getRed() : top.getRed()>bottom.getRed()+6,
                       String(region?"Inset region":"Raised control")+" lighting from "+top.toDisplayString(true)+" to "+bottom.toDisplayString(true));
            else expect(top==bottom,"Graphic Realism surfaces keep their flat finish");
        }
        for(const char* type:{"knob","slider","toggle","trigger"}){
            const bool button=String(type)=="toggle" || String(type)=="trigger";
            const auto model=object({{"type",button?"button":type},{"orientation","horizontal"},{"buttonMode",type},
                                     {"min",-50},{"max",50},{"color","#37AB78"}});
            ControlArtwork face(artwork,model);
            auto render=[&](double t){
                Image image(Image::ARGB,112,78,true); Graphics g(image);
                face.paint(g,image.getBounds(),t);return image;
            };
            const auto low=render(0.), high=render(1.);
            const auto svg=artwork.call("bridgeFaceValue",{artwork.nextId,1.}).toString();
            expect(!svg.contains("<text") && svg.contains("<svg"),"No fixed numeric labels on "+String(type));
            int changed=0,coloured=0;
            for(int y=0;y<high.getHeight();++y)for(int x=0;x<high.getWidth();++x){
                const auto pixel=high.getPixelAt(x,y);
                changed+=low.getPixelAt(x,y)!=pixel; coloured+=closeColour(pixel,accent);
            }
            expect(changed>20 && coloured>4,"Visible shared artwork and state change for "+String(type)+" in "+mode);
            if(!button){
                face.setMeter(object({{"low",.12},{"high",.88},{"value",.6}}));
                const auto metered=render(1.);int rangePixels=0;
                for(int y=0;y<high.getHeight();++y)for(int x=0;x<high.getWidth();++x)
                    if(metered.getPixelAt(x,y)!=high.getPixelAt(x,y) && closeColour(metered.getPixelAt(x,y),artwork.colour("modRange")))++rangePixels;
                expect(rangePixels>4,"Visible modulation range for "+String(type));
            }
        }
    }
}

Slider* findPanelKnob(Component& root) {
    if (auto* slider=dynamic_cast<Slider*>(&root); slider && slider->isRotary()) return slider;
    for (auto* child:root.getChildren()) if (auto* found=findPanelKnob(*child)) return found;
    return nullptr;
}

void checkPanelPointerFocus(Component& control) {
    auto cueIsVisible=[&] {
        Image overlay(Image::ARGB,control.getWidth(),control.getHeight(),true);
        {Graphics g(overlay);control.paintOverChildren(g);}
        return overlay.getPixelAt(control.getWidth()/2,1).getAlpha()>0;
    };
    expect(control.getWidth()>10 && control.getHeight()>10,"Panel focus fixture has a visible face: "+control.getTitle()+" "+control.getBounds().toString());
    expect(control.getWantsKeyboardFocus() && !control.hasFocusOutline(),"Panel control keeps keyboard focus without the native yellow outline");
    control.focusGained(Component::focusChangedByMouseClick);
    expect(!cueIsVisible(),"A click does not paint a focus cue");
    control.focusGained(Component::focusChangedByTabKey);
    expect(cueIsVisible(),"Tab traversal paints a keyboard cue on "+control.getTitle());
    const auto now=Time::getCurrentTime();
    const auto start=control.getLocalBounds().getCentre().toFloat();
    auto event=[&](Point<float> position,int flags){
        return MouseEvent(Desktop::getInstance().getMainMouseSource(),position,ModifierKeys(flags),
                          0,0,0,0,0,&control,&control,now,start,now,1,position!=start);
    };
    control.mouseDown(event(start,ModifierKeys::leftButtonModifier));
    expect(!cueIsVisible(),"Clicking the already keyboard-focused control clears the cue");
    if(auto* slider=dynamic_cast<Slider*>(&control)){
        const auto before=slider->getValue();
        control.mouseDrag(event(start.translated(0,-15),ModifierKeys::leftButtonModifier));
        expect(slider->getValue()>before && !cueIsVisible(),"Upward knob drag increases value without a border");
    }
    control.mouseUp(event(start,0));
    control.focusGained(Component::focusChangedByTabKey);
    control.focusLost(Component::focusChangedDirectly);
    expect(!cueIsVisible(),"Leaving the control clears the keyboard cue");
}

void vectorControlPads(){
    for(const int count:{2,4,8}){
        Array<var> mods,maps;
        for(int i=0;i<count;++i){
            const auto id="wave"+String(i);
            mods.add(object({{"id",id},{"kind","wavetable"},{"index",0.}}));
            maps.add(object({{"node",id},{"key","index"},{"output",i},{"low",0.},{"high",1.}}));
        }
        auto pad=object({{"id","pad"},{"name","Pad"},{"type","vector"},{"vectorMode",count==2?String("xy"):String(count)},
                         {"min",-100},{"max",100},{"value",0},{"y",0},{"maps",maps}});
        Chain chain;chain.editPatch(patch(mods,Array<var>{pad}),"pad");
        auto weights=[&]{
            auto model=chain.patch();std::vector<double> w;
            for(const auto& m:*model["mods"].getArray())w.push_back((double)m["index"]);
            return w;
        };
        for(double w:weights())closeTo(w,count==2?.5:1./count,"centred vector mix");
        if(count==2){
            chain.setVector("pad",-50.,std::nullopt);
            closeTo(weights()[0],.25,"independent X");closeTo(weights()[1],.5,"unchanged Y");
            chain.setVector("pad",std::nullopt,75.);
            closeTo(weights()[0],.25,"unchanged X");closeTo(weights()[1],.875,"independent Y");
        }else{
            const std::array<Point<int>,8> ring{{{-100,100},{0,100},{100,100},{100,0},{100,-100},{0,-100},{-100,-100},{-100,0}}};
            for(int i=0;i<count;++i){
                const auto a=ring[i*(8/count)];chain.setVector("pad",a.x,a.y);
                const auto w=weights();for(int j=0;j<count;++j)closeTo(w[j],i==j?1.:0.,"isolated vector anchor");
            }
            chain.setVector("pad",28.4,-53.7);double sum=0.;
            for(double w:weights()){expect(w>0. && w<1.,"interior blend");sum+=w;}
            closeTo(sum,1.,"normalised vector mix");
        }
        const auto xml=chain.snapshot("Vector")->toString();
        std::unique_ptr<AudioProcessor> host(createPluginFilter());
        host->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
        const auto& params=host->getParameters();
        expect(params[1]->getName(64)=="Pad X" && params[2]->getName(64)=="Pad Y","two named vector automation lanes");
        std::unique_ptr<AudioProcessorEditor> editor(host->createEditor());
        auto* component=findNamedComponent(*editor,"Pad");expect(component!=nullptr,"native vector application control");
        expect(component->keyPressed(KeyPress(KeyPress::homeKey)),"native vector centre reset");
        closeTo(params[1]->getValue(),.5,"reset X");closeTo(params[2]->getValue(),.5,"reset Y");
        params[1]->setValue(.875f);params[2]->setValue(.35f);
        MemoryBlock saved;host->getStateInformation(saved);
        auto doc=parseXML(String::fromUTF8((const char*)saved.getData(),(int)saved.getSize()));
        auto model=JSON::parse(doc->getChildByName("Patch")->getAllSubText());
        closeTo(model["controls"][0]["value"],75.,"project X");closeTo(model["controls"][0]["y"],-30.,"project Y");
        expect(model["controls"][0]["maps"].size()==count,"all vector mappings persist");
        std::unique_ptr<AudioProcessor> recalled(createPluginFilter());
        recalled->setStateInformation(saved.getData(),(int)saved.getSize());
        closeTo(recalled->getParameters()[2]->getValue(),.35,"reloaded Y automation");
    }
}

void checkButtonReadouts(){
    Chain chain;
    auto controls=parse(R"([{"id":"t","name":"Visible Toggle","type":"button","min":12,"max":83,"value":83,"maps":[]},
        {"id":"h","name":"Hidden Toggle","type":"button","buttonMode":"toggle","showValue":false,"min":0,"max":100,"value":0,"maps":[]},
        {"id":"g","name":"Trigger","type":"button","buttonMode":"trigger","min":0,"max":100,"value":0,"maps":[]}])");
    chain.editPatch(patch(Array<var>{},controls));
    const auto xml=chain.snapshot("Button readouts")->toString();
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    for(const auto& model:*controls.getArray()){
        auto* button=dynamic_cast<Button*>(findNamedComponent(*editor,model["name"].toString()));
        expect(button!=nullptr,"Restored button");
        Label* readout=nullptr;
        for(auto* child:button->getParentComponent()->getChildren())
            if(auto* label=dynamic_cast<Label*>(child);label && label->isVisible())readout=label;
        if(model["id"].toString()=="t"){
            expect(readout && readout->getText()=="On","Legacy toggle shows On at its custom high endpoint");
            button->setToggleState(false,sendNotificationSync);
            expect(readout->getText()=="Off","Toggle updates to Off");
        }else expect(!readout,"Hidden toggle and trigger omit the value row");
    }
}

void recallHostAutomation() {
    checkButtonReadouts();
    Chain studio;
    auto controls = parse(R"([{"id":"g","name":"Gate","type":"button","min":-7,"max":-2,"value":-2,"maps":[]},
                              {"id":"d","name":"Drive","type":"knob","orientation":"horizontal","min":-50,"max":50,"value":12,
                               "maps":[{"node":"w","key":"index","low":1,"high":0}]}])");
    studio.editPatch(patch(parse(R"([{"id":"w","kind":"wavetable","index":0.5}])"), controls));
    auto doc = studio.snapshot("Automated panel");
    doc->setAttribute("bridgeAutomationSlots", "1,0");
    const auto xml = doc->toString();
    std::unique_ptr<AudioProcessor> bridge(createPluginFilter());
    bridge->setStateInformation(xml.toRawUTF8(), static_cast<int>(xml.getNumBytesAsUTF8()));
    const auto& parameters = bridge->getParameters();
    expect(parameters[0] == bridge->getBypassParameter(), "existing bypass parameter");
    expect(parameters[1]->getName(32) == "Drive" && parameters[2]->getName(32) == "Gate", "restore slot identities");
    expect(parameters[2]->isBoolean() && parameters[2]->getNumSteps() == 2, "host button metadata");
    expect(parameters[2]->getText(0,24)=="Off" && parameters[2]->getText(1,24)=="On" &&
           parameters[2]->getLabel().isEmpty() && parameters[2]->getValueForText("On")==1.f,"Toggle host state labels");
    {
        std::unique_ptr<AudioProcessorEditor> editor(bridge->createEditor());
        auto* knob=findPanelKnob(*editor);
        expect(knob && knob->getSliderStyle()==Slider::RotaryVerticalDrag,"legacy knob uses vertical drag");
        knob->setValue(knob->getValueFromText("6.5"),dontSendNotification);
        knob->startedDragging();
        closeTo(knob->snapValue(6.8,Slider::absoluteDrag),6.5,"sub-step drag holds typed value");
        closeTo(knob->snapValue(7.2,Slider::absoluteDrag),7.5,"one percent up from a typed value");
        closeTo(knob->snapValue(5.6,Slider::absoluteDrag),5.5,"one percent down from a typed value");
        closeTo(knob->snapValue(50.,Slider::absoluteDrag),50.,"off-grid endpoint");
        expect(knob->getTextFromValue(7.)=="+7.0%" && knob->getTextFromValue(-.012)=="0.0%","one decimal knob percentage");
        auto reset=[](Component& target,int clicks=1){
            const auto now=Time::getCurrentTime();
            auto event=[&](int mods){return MouseEvent(Desktop::getInstance().getMainMouseSource(),{8.f,8.f},
                ModifierKeys(mods),0,0,0,0,0,&target,&target,now,{8.f,8.f},now,clicks,false);};
            target.mouseDown(event((clicks==1?ModifierKeys::ctrlModifier:0)|ModifierKeys::leftButtonModifier));
            target.mouseDrag(event(ModifierKeys::leftButtonModifier));
            target.mouseUp(event(0));
        };
        closeTo(parameters[1]->getValue(),.62,"saved knob position");
        reset(*knob);
        closeTo(knob->getValue(),0,"Ctrl-click restores the bipolar knob centre");
        closeTo(parameters[1]->getValue(),.5,"reset reaches host automation");
        knob->setValue(18.,sendNotificationSync);
        closeTo(parameters[1]->getValue(),.68,"changed knob reaches host automation");
        reset(*knob,2);
        closeTo(knob->getValue(),0,"Double-click restores the bipolar knob centre");
        closeTo(parameters[1]->getValue(),.5,"double-click reset reaches host automation");
        auto* gate=dynamic_cast<Button*>(findNamedComponent(*editor,"Gate"));
        expect(gate && gate->getToggleState(),"saved toggle is on");
        reset(*gate);
        expect(!gate->getToggleState(),"Ctrl-click releases the toggle");
        closeTo(parameters[2]->getValue(),0,"button reset reaches host automation");
        checkPanelPointerFocus(*knob);
        checkPanelPointerFocus(*gate);
        const auto beforeArrow=knob->getValue();
        expect(knob->keyPressed(KeyPress(KeyPress::downKey)) && knob->getValue()<beforeArrow,"Keyboard adjustment remains available after a drag");
    }
    expect(parameters[1]->getText(.75f,24)=="25.0" && parameters[1]->getLabel()=="%","one decimal host percentage display");
    closeTo(parameters[1]->getValueForText("6.54"),.565,"host decimal text entry");
    bridge->prepareToPlay(48000, 64);
    parameters[1]->setValue(0.750678f);
    parameters[2]->setValue(0.9f);
    AudioBuffer<float> audio(2, 64);
    MidiBuffer midi;
    audio.clear();
    bridge->processBlock(audio, midi);
    MemoryBlock saved;
    bridge->getStateInformation(saved);
    std::unique_ptr<AudioProcessor> reopened(createPluginFilter());
    reopened->setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    expect(reopened->getParameters()[1]->getName(32) == "Drive", "reopened envelope targets the same control");
    closeTo(reopened->getParameters()[1]->getValue(), .750678, "reopened host value");
    closeTo(reopened->getParameters()[1]->getDefaultValue(),.5,"reopening preserves the factory knob default");
    closeTo(reopened->getParameters()[2]->getDefaultValue(),0,"custom-range button defaults to released");
    auto restored = parseXML(String::fromUTF8(static_cast<const char*>(saved.getData()), static_cast<int>(saved.getSize())));
    expect(restored != nullptr && restored->getChildByName("Patch") != nullptr, "serialized panel state");
    const auto model = JSON::parse(restored->getChildByName("Patch")->getAllSubText());
    closeTo(model["controls"][0]["value"], -2, "automated button endpoint");
    closeTo(model["controls"][1]["value"], 25.0678, "bipolar automation");
    closeTo(model["mods"][0]["index"], .249322, "automation reaches reversed mapping");
    bridge->releaseResources();
}
void recallPresetStartup(){
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    std::unique_ptr<AudioProcessorEditor> editor;
    auto reopen=[&] { editor.reset();editor.reset(processor->createEditor()); };
    auto presets=[&]() -> TextButton& {
        auto* button=dynamic_cast<TextButton*>(findNamedComponent(*editor,"Preset Library"));
        if(!button)throw std::runtime_error("Missing Presets button");
        return *button;
    };
    auto checkPage=[&](bool browsing){
        expect(presets().getToggleState()==browsing,"Expected the Presets button to reflect the pending window");
        for(auto* child:editor->getChildren())
            expect(dynamic_cast<PresetBrowser*>(child)==nullptr && child->getTitle()!="Load","Presets and file loading are outside the editor");
    };

    reopen();checkPage(true);
    MemoryBlock initial;
    processor->getStateInformation(initial);
    editor.reset();
    processor->setStateInformation(initial.getData(),(int)initial.getSize());
    reopen();checkPage(true);
    presets().setToggleState(false,dontSendNotification);presets().onClick();checkPage(false);
    reopen();checkPage(false);

    Chain studio;
    auto model=studio.patch();
    model.getDynamicObject()->setProperty("regions",parse(R"([{"id":"room","name":"Preset panel","bounds":{"x":0,"y":0,"width":480,"height":304}}])"));
    studio.editPatch(model);
    const auto xml=studio.snapshot("Load on startup")->toString();
    editor.reset();processor.reset(createPluginFilter());reopen();checkPage(true);
    processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    const auto deadline=Time::getMillisecondCounterHiRes()+2000.;
    while(presets().getToggleState() && Time::getMillisecondCounterHiRes()<deadline)dispatchEditorTestFrame();
    checkPage(false);
    expect(findNamedComponent(*editor,"Preset panel")!=nullptr,"Host state arriving after opening restores the panel");
    reopen();checkPage(false);
}
void recallEditorFit(){
    auto measure=[](int x,int y){
        Chain studio;
        auto model=studio.patch();auto* objectModel=model.getDynamicObject();
        const auto bounds=object({{"x",x},{"y",y},{"width",480},{"height",304}});
        objectModel->setProperty("regions",Array<var>{object({{"id","room"},{"name","QA panel"},{"bounds",bounds}})});
        auto knob=parse(R"({"id":"gain","type":"knob","name":"Level","min":0,"max":100,"value":65,"maps":[]})");
        knob.getDynamicObject()->setProperty("bounds",object({{"x",x+16},{"y",y+48},{"width",192},{"height",206}}));
        objectModel->setProperty("controls",Array<var>{knob});
        auto meter=object({{"id","out"},{"kind","peak"},{"name","Output"},{"source","IN"},
                           {"bounds",object({{"x",x+224},{"y",y+48},{"width",240},{"height",132}})}});
        objectModel->setProperty("analyzers",Array<var>{meter});
        objectModel->setProperty("mods",parse(R"([{"id":"env","kind":"ad","name":"AD"}])"));
        studio.editPatch(model);
        const auto xml=studio.snapshot("Layout")->toString();
        std::unique_ptr<AudioProcessor> processor(createPluginFilter());
        processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
        std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
        auto frame=[&](){
            auto* region=findNamedComponent(*editor,"QA panel");expect(region!=nullptr,"restored region");
            return editor->getLocalArea(region,region->getLocalBounds());
        };
        auto tight=[&](){
            const auto r=frame(),b=editor->getLocalBounds();
            auto* presets=dynamic_cast<Button*>(findNamedComponent(*editor,"Preset Library"));
            auto* save=dynamic_cast<Button*>(findNamedComponent(*editor,"Snapshot save menu"));
            expect(presets && save && presets->isVisible() && save->isVisible() && save->getParentComponent()->isVisible(),
                   "Presets and Save are visible in the application toolbar");
            const auto left=editor->getLocalArea(presets,presets->getLocalBounds());
            const auto right=editor->getLocalArea(save,save->getLocalBounds());
            expect(right.getRight()==b.getRight()-12 && right.getWidth()==32,"Save at the right toolbar margin");
            const int expectedGap=b.getWidth()>=821 && b.getWidth()<=1280 ? 4 : 7;
            expect(left.getRight()+expectedGap==right.getX() && left.getY()==right.getY() && left.getHeight()==right.getHeight(),
                   "Presets and Save are aligned with the responsive toolbar gap");
            expect(std::abs(r.getX()-4)<=1 && std::abs(b.getRight()-r.getRight()-4)<=1,"no panel side gutters");
            expect(std::abs(r.getY()-48)<=1 && std::abs(b.getBottom()-r.getBottom()-4)<=1,"fixed toolbar and bottom rim");
            closeTo(double(r.getWidth())/r.getHeight(),480./304.,"uniform panel scale",.01);
        };
        std::vector<Rectangle<int>> result{editor->getLocalBounds()};tight();
        auto resize=[&](int width,int height,bool changeWidth,bool changeHeight){
            auto r=editor->getBounds().withSize(width,height);
            editor->getConstrainer()->checkBounds(r,editor->getBounds(),{0,0,1920,1440},false,false,changeHeight,changeWidth);
            editor->setSize(r.getWidth(),r.getHeight());tight();result.push_back(frame());
        };
        resize(editor->getConstrainer()->getMinimumWidth(),editor->getHeight(),true,false);
        resize(editor->getWidth(),463,false,true);
        const auto preview=SystemStats::getEnvironmentVariable("RIGLOOM_PANEL_FIT_PREVIEW",{});
        if(preview.isNotEmpty() && x==16){
            processor->prepareToPlay(48000,128);
            AudioBuffer<float> buffer(2,128);MidiBuffer midi;
            for(int i=0;i<32;++i){for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(buffer.getWritePointer(ch),.501187f,128);
                processor->processBlock(buffer,midi);}
            Thread::sleep(55);Timer::callPendingTimersSynchronously();
            auto image=editor->createComponentSnapshot(editor->getLocalBounds());
            MemoryOutputStream out;expect(PNGImageFormat().writeImageToStream(image,out),"encode panel preview");
            expect(File(preview).replaceWithData(out.getData(),out.getDataSize()),"write panel preview");processor->releaseResources();
        }
        resize(705,editor->getHeight(),true,false);
        resize(930,640,true,true);
        const auto chosen=editor->getLocalBounds();
        auto* presets=dynamic_cast<Button*>(findNamedComponent(*editor,"Preset Library"));
        expect(presets!=nullptr,"Preset toggle");
        presets->setToggleState(true,dontSendNotification);presets->onClick();
        expect(presets->getToggleState() && editor->getLocalBounds()==chosen,"Opening Presets preserves panel zoom");
        tight();
        presets->setToggleState(false,dontSendNotification);presets->onClick();
        expect(editor->getLocalBounds()==chosen,"Closing Presets preserves panel zoom");tight();
        for(int i=0;i<3;++i){
            editor.reset();editor.reset(processor->createEditor());tight();
            expect(editor->getLocalBounds()==chosen,"remember fitted size without rounding drift");
        }
        editor->setSize(900,370);const auto forced=frame();
        expect(editor->getLocalBounds().contains(forced),"an imposed host rectangle keeps the whole panel visible");
        closeTo(double(forced.getWidth())/forced.getHeight(),480./304.,"uniform forced scale",.01);
        return result;
    };
    expect(measure(16,16)==measure(2432,1720),"Studio canvas origin must not affect Recall framing");
}
void multimodeFilter(){
    auto makePatch=[](String style,String mode){
        auto p=patch(Array<var>{object({{"id","f"},{"kind","filter"},{"style",style},{"mode",mode},{"cutoffHz",1000.},{"resonance",.2}})});
        p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"f"},{"from":"f","to":"OUT"}])"));
        return p;
    };
    auto impulse=[](Chain& chain,float amplitude=.001f){
        AudioBuffer<float> b(2,4096);b.clear();b.setSample(0,0,amplitude);chain.process(b);
        expect(b.getMagnitude(1,0,b.getNumSamples())==0,"Filter channel isolation");
        return std::vector<float>(b.getReadPointer(0),b.getReadPointer(0)+b.getNumSamples());
    };
    auto response=[](const std::vector<float>& signal,double hz){
        std::complex<double> sum{};
        for(int i=0;i<(int)signal.size();++i)
            sum+=std::polar(1.,-MathConstants<double>::twoPi*hz*i/48000.)*double(signal[i]);
        return sum/.001;
    };
    std::vector<std::vector<float>> lpResponses;
    for(String style:{"ladder","ms20","ripples"})for(String mode:{"lp","bp","hp","ap","notch"}){
        Chain chain;chain.prepare(48000,83);chain.editPatch(makePatch(style,mode));
        const auto signal=impulse(chain);
        const auto low=std::abs(response(signal,80)),mid=std::abs(response(signal,1000)),high=std::abs(response(signal,10000));
        const auto label=style+" "+mode;
        if(mode=="lp"){expect(low>.25 && high<low*.04,label+" rejects treble");lpResponses.push_back(signal);}
        if(mode=="hp")expect(high>.25 && low<high*.04,label+" rejects bass");
        if(mode=="bp")expect(mid>.1 && low<.55*mid && high<.55*mid,label+" passes the cutoff band");
        if(mode=="ap"){
            for(double hz:{40.,500.,1000.,3200.,16000.})closeTo(std::abs(response(signal,hz)),1,label+" unity magnitude",.0001);
            expect(std::abs(response(signal,500)-1.)>.4,label+" rotates phase");
        }
        if(mode=="notch")expect(mid<.005 && low>.9 && high>.9,label+" rejects the cutoff band");
        auto xml=chain.snapshot(label);expect(xml->getIntAttribute("version")==24,"Filter snapshot version");
        Chain restored;restored.prepare(48000,17);restored.restore(*xml);
        expect(impulse(restored)==signal,label+" exact snapshot recall across block sizes");
        auto* patchElement=xml->getChildByName("Patch");
        auto legacy=JSON::parse(patchElement->getAllSubText());
        legacy["mods"][0].getDynamicObject()->removeProperty("slope");
        legacy["mods"][0].getDynamicObject()->removeProperty("inputGainDb");
        patchElement->deleteAllChildElements();patchElement->addTextElement(JSON::toString(legacy));
        xml->setAttribute("version",23);
        Chain old;old.prepare(48000,51);old.restore(*xml);
        const int legacySlope=(style=="ladder" && mode!="notch") || (style=="ripples" && mode=="lp")?24:12;
        expect((int)old.patch()["mods"][0]["slope"]==legacySlope && impulse(old)==signal,label+" v23 response");

        double shallowStop=0;
        for(int slope:{12,24}){
            auto selected=makePatch(style,mode);
            auto* f=selected["mods"][0].getDynamicObject();f->setProperty("slope",slope);f->setProperty("inputGainDb",6.123456);
            Chain stage;stage.prepare(48000,64);stage.editPatch(selected);
            const auto curve=stage.graphStatus(false)["levels"]["f"]["filterPlot"];
            expect(curve["values"].size()>50 && (int)curve["slope"]==slope,label+" response plot");
            const auto ir=impulse(stage);
            for(int i:{7,35,(int)curve["cutIndex"],78}){
                const double hz=i==(int)curve["cutIndex"]?(double)curve["cutoff"]:20*std::pow(double(curve["maxHz"])/20,double(i)/(curve["values"].size()-1));
                const auto h=response(ir,hz);
                const double shown=curve["values"][i];
                if(mode=="ap"){
                    closeTo(std::abs(h),Decibels::decibelsToGain(6.123456),label+" AP input gain",.001);
                    closeTo(std::abs(std::polar(1.,degreesToRadians(shown))-h/std::abs(h)),0.,label+" phase plot",.002);
                }else if(shown>-52)closeTo(Decibels::gainToDecibels(std::abs(h)),shown,label+" magnitude plot",.18);
            }
            const double testHz=mode=="hp"?120.:mode=="notch"?850.:6000.;
            const double stop=std::abs(response(ir,testHz));
            if(slope==12)shallowStop=stop;
            else if(mode!="ap")expect(stop<shallowStop*.8,label+" steeper attenuation");
            Chain copy;copy.prepare(48000,17);copy.restore(*stage.snapshot(label));
            closeTo(copy.patch()["mods"][0]["inputGainDb"],6.123456,label+" exact Gain",1.e-9);
            expect((int)copy.patch()["mods"][0]["slope"]==slope && impulse(copy)==ir,label+" slope and drive recall");
        }
    }
    for(int a=0;a<3;++a)for(int b=0;b<a;++b){
        const auto difference=std::abs(response(lpResponses[a],1000)-response(lpResponses[b],1000));
        expect(difference>.05,"Each filter style has a distinct response");
    }
    for(double fs:{32000.,44100.,96000.})for(auto style:{MultimodeFilter::ladder,MultimodeFilter::ms20,MultimodeFilter::ripples})
        for(auto mode:{MultimodeFilter::lp,MultimodeFilter::bp,MultimodeFilter::hp,MultimodeFilter::ap,MultimodeFilter::notch}){
            MultimodeFilter processor(style,mode,fs,20000.,1.);
            for(int i=0;i<4096;++i){
                if(i%256==0){processor.setCutoff(i%512?20.:20000.);processor.setResonance(i%512?0.:1.);}
                float l=(float)std::sin(.41*i),r=(float)std::cos(1.37*i);
                processor.frame(l,r);
                expect(std::isfinite(l) && std::isfinite(r) && std::abs(l)<64.f && std::abs(r)<64.f,"Stable filter sweep");
            }
        }

    // A rapid second edit must keep the in-flight crossfade, even across graph replacements.
    Chain switched,reference;
    for(auto* chain:{&switched,&reference}){
        chain->prepare(48000,32);chain->editPatch(makePatch("ms20","lp"));
    }
    auto constant=[](Chain& chain,int count){
        AudioBuffer<float> b(2,count);for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(b.getWritePointer(ch),.25f,count);
        chain.process(b);return b.getSample(0,count-1);
    };
    constant(switched,1024);constant(reference,1024);
    auto moving=makePatch("ladder","hp");
    switched.editPatch(moving.clone());reference.editPatch(moving.clone());
    constant(switched,30);constant(reference,30);
    switched.editPatch(makePatch("ms20","ap"));
    switched.editPatch(makePatch("ripples","lp"));
    closeTo(constant(switched,120),constant(reference,120),"Rapid selection preserves audible fade");
    constant(switched,3000);
    expect(constant(switched,1)>.1 && std::abs(constant(reference,3001))<.001,"Last selected mode becomes audible");

    auto p=makePatch("ms20","bp");
    p["mods"][0].getDynamicObject()->setProperty("cutoffHz",1735.812345);
    p["mods"].getArray()->add(parse(R"({"id":"lfo","kind":"lfo","wave":"square","bipolar":false})"));
    p.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"lfo","to":"f","key":"cutoffHz","depth":0.2},
        {"from":"lfo","to":"f","key":"resonance","depth":0.6},{"from":"lfo","to":"f","key":"inputGainDb","depth":0.25}])"));
    Chain modded;modded.prepare(48000,43);modded.editPatch(p.clone());
    Chain restored;restored.prepare(48000,128);restored.restore(*modded.snapshot("Filter modulation"));
    closeTo(restored.patch()["mods"][0]["cutoffHz"],1735.812345,"Retain cutoff precision",1.e-9);
    expect(restored.patch()["modRoutes"].size()==3,"Recall all filter mappings");
    auto mapped=impulse(modded);
    closeTo(modded.filterPlot("f")["gainDb"],12,"Modulated input Gain reaches the processor");
    const auto live=modded.graphStatus(true)["levels"]["f"];
    const auto cutoff=live["parameterMeters"]["cutoffHz"];
    const auto cutoffPosition=[](double hz){return std::log(hz/20)/std::log(1000.);};
    const double base=cutoffPosition(p["mods"][0]["cutoffHz"]);
    expect(cutoff.isObject(),"Routing reports the mapped Cutoff without a Panel control");
    closeTo(cutoff["low"],base,"Cutoff range starts at the logarithmic base");
    closeTo(cutoff["high"],base+.2,"Cutoff range includes the unipolar depth");
    closeTo(cutoff["value"],cutoffPosition(live["filterPlot"]["cutoff"]),"Cutoff meter follows the rendered response");
    expect(mapped==impulse(restored),"Recall modulated audio");
    {
        const auto xml=modded.snapshot("Filter performance")->toString();
        std::unique_ptr<AudioProcessor> plugin(createPluginFilter());
        plugin->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
        MemoryBlock saved;plugin->getStateInformation(saved);
        plugin.reset(createPluginFilter());plugin->setStateInformation(saved.getData(),(int)saved.getSize());
        plugin->prepareToPlay(48000,128);
        MidiBuffer midi;AudioBuffer<float> block(2,128);block.clear();block.setSample(0,0,.001f);
        plugin->processBlock(block,midi);
        expect(std::equal(mapped.begin(),mapped.begin()+128,block.getReadPointer(0)),"DAW state restores Filter audio");
        std::unique_ptr<AudioProcessorEditor> editor(plugin->createEditor());
        auto* card=findNamedComponent(*editor,"Filter");
        expect(card && card->createComponentSnapshot(card->getLocalBounds()).isValid(),"Render native Filter card offscreen");
        editor.reset();plugin->releaseResources();
    }
    auto unmodulated=p.clone();unmodulated["modRoutes"].getArray()->clear();
    Chain plain;plain.prepare(48000,43);plain.editPatch(unmodulated.clone());
    expect(mapped!=impulse(plain),"Filter modulation changes audio");
    expect(plain.graphStatus(true)["levels"]["f"]["parameterMeters"].isVoid(),"No meter for an unmodulated Filter");
    auto bypass=p.clone();bypass["mods"][0].getDynamicObject()->setProperty("bypass",true);
    modded.editPatch(bypass);const auto dry=impulse(modded);
    expect(dry[0]==.001f && std::all_of(dry.begin()+1,dry.end(),[](float v){return v==0;}),"Filter bypass passes dry audio");
    expect(modded.graphStatus(true)["levels"]["f"]["parameterMeters"].isVoid(),"Bypass hides the Filter meters");
    for(auto key:{"mode","style"}){
        auto invalid=p.clone();invalid["mods"][0].getDynamicObject()->setProperty(key,"unknown");
        bool rejected=false;try{modded.editPatch(invalid);}catch(const std::exception&){rejected=true;}
        expect(rejected && (bool)modded.patch()["mods"][0]["bypass"],"Invalid filter option preserves working graph");
    }
    auto badSlope=p.clone();badSlope["mods"][0].getDynamicObject()->setProperty("slope",18);
    bool rejected=false;try{modded.editPatch(badSlope);}catch(const std::exception&){rejected=true;}
    expect(rejected,"Reject unsupported slope");
    // The AP magnitude is flat, so a change of crest-to-small-signal gain isolates the input saturation.
    for(String style:{"ladder","ms20","ripples"}){
        auto driven=makePatch(style,"ap");driven["mods"][0].getDynamicObject()->setProperty("inputGainDb",18.);
        Chain quiet,loud;
        for(auto* c:{&quiet,&loud}){c->prepare(48000,64);c->editPatch(driven.clone());}
        const auto small=impulse(quiet,.001f),large=impulse(loud,1.f);
        expect(std::abs(large.front())<std::abs(small.front())*300,style+" Gain drives input saturation");
    }
}

void stereoDelay(const File& package={},const File& evidence={}){
    constexpr int fs=48000;
    auto model=[](String mode,int heads=1,double feedback=0.){
        auto p=patch(Array<var>{object({{"id","d"},{"kind","delay"},{"mode",mode},{"heads",heads},
            {"feedback",feedback},{"timeBase","free"},{"timeMs",10.},{"age",0.},{"wetMix",1.}})});
        p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"d"},{"from":"d","to":"OUT"}])"));
        return p;
    };
    auto render=[](Chain& chain,int samples,bool impulse,AudioPlayHead* head=nullptr){
        AudioBuffer<float> audio(2,samples);audio.clear();
        if(impulse)audio.setSample(0,0,.75f);
        chain.process(audio,head);expect(audio.getMagnitude(1,0,samples)==0,"Delay stereo isolation");return audio;
    };
    for(int mask=1;mask<8;++mask){
        auto p=model("tape",mask);Chain chain;chain.prepare(fs,83);chain.editPatch(p);
        auto audio=render(chain,1920,true);
        for(int i=1;i<=3;++i){
            const int at=i*480;
            expect((audio.getSample(0,at)>.01)==((mask&(1<<(i-1)))!=0),"Tape head at exact sample, mask "+String(mask));
            expect(audio.getMagnitude(0,at-60,60)<1.e-7,"Quiet before each head");
        }
        auto ring=model("tape",mask,.5);chain.restore(*chain.snapshot("Reset"));chain.editPatch(ring);
        auto feedback=render(chain,4800,true);
        const int last=(mask&4)?3:(mask&2)?2:1;
        const int first=(mask&1)?1:(mask&2)?2:3;
        const int repeated=(first+last)*480;
        expect(feedback.getMagnitude(0,repeated,12)>.01,"Last enabled head returns feedback, mask "+String(mask));
        for(int i=0;i<repeated;++i)
            closeTo(feedback.getSample(0,i),i<audio.getNumSamples()?audio.getSample(0,i):0,"No early feedback",2.e-6);
    }
    for(String mode:{"clean","digital","tape"})for(int block:{17,257}){
        auto p=model(mode);auto* d=p["mods"][0].getDynamicObject();
        d->setProperty("timeBase","sync");d->setProperty("division",.5);p.getDynamicObject()->setProperty("bpm",100);
        BlockPlayHead host;host.position.setIsPlaying(true);host.position.setBpm(150.);
        for(bool hosted:{false,true}){
            Chain c;c.prepare(fs,block);c.editPatch(p.clone());
            auto audio=render(c,16000,true,hosted?&host:nullptr);const int at=hosted?9600:14400;
            expect(audio.getMagnitude(0,0,at)==0 && audio.getSample(0,at)>.05,"Exact synced echo "+mode);
        }
        Chain changed;changed.prepare(fs,block);changed.editPatch(p.clone());render(changed,20000,false,&host);
        host.position.setBpm(80.);render(changed,24000,false,&host);
        auto after=render(changed,19000,true,&host);
        expect(after.getMagnitude(0,0,17999)<1.e-7 && after.getSample(0,18000)>.05,"Host tempo change "+mode);
    }
    for(int sampleRate:{32000,48000,96000})for(double division:{1./3,.75}){
        auto p=model("clean");p["mods"][0].getDynamicObject()->setProperty("timeBase","sync");
        p["mods"][0].getDynamicObject()->setProperty("division",division);
        Chain c;c.prepare(sampleRate,79);c.editPatch(p);
        const double exact=sampleRate*division*.5;const int at=(int)std::floor(exact);
        auto signal=render(c,at+3,true);
        closeTo(signal.getSample(0,at),.75*(1.-(exact-at)),"Dotted/triplet fractional tap",.001);
        closeTo(signal.getSample(0,at+1),.75*(exact-at),"Fractional tap interpolation",.001);
    }
    {
        auto sweep=[&](String mode,double age){
            Chain c;c.prepare(fs,113);auto p=model(mode,3,.62);
            p["mods"][0].getDynamicObject()->setProperty("age",age);c.editPatch(p);
            AudioBuffer<float> result(2,9600);
            for(int i=0;i<9600;++i){const float s=(float)(.6*std::sin(i*.31)+.2*std::sin(i*.91));
                result.setSample(0,i,s);result.setSample(1,i,-s);}
            for(int i=0;i<9600;i+=480){
                if(i==4800){p["mods"][0].getDynamicObject()->setProperty("timeMs",40.);c.editPatch(p.clone());}
                float* channels[]={result.getWritePointer(0,i),result.getWritePointer(1,i)};
                AudioBuffer<float> block(channels,2,480);c.process(block);
            }
            for(int i=0;i<9600;++i)expect(std::isfinite(result.getSample(0,i))&&std::abs(result.getSample(0,i))<3,
                "Stable Delay during time change");
            return result;
        };
        const auto fresh=sweep("tape",0),worn=sweep("tape",1),clean=sweep("clean",0);
        auto distance=[&](const AudioBuffer<float>& a,const AudioBuffer<float>& b){
            double sum=0;for(int i=5000;i<9000;++i)sum+=std::abs(a.getSample(0,i)-b.getSample(0,i));return sum/4000;
        };
        expect(distance(fresh,worn)>.04 && distance(fresh,clean)>.04,"Tape Age and varispeed produce distinct repeats");
    }
    {
        Chain c;c.prepare(fs,64);auto p=model("clean");c.editPatch(p);
        render(c,200,true);p["mods"][0].getDynamicObject()->setProperty("feedback",.3);c.editPatch(p.clone());
        closeTo(render(c,300,false).getSample(0,280),.75,"Editing keeps delay history");
        render(c,200,true);c.resetTimeEffects();
        expect(render(c,600,false).getMagnitude(0,0,600)==0,"Host reset clears buffered echoes");
        render(c,200,true);p["mods"][0].getDynamicObject()->setProperty("bypass",true);c.editPatch(p.clone());
        closeTo(render(c,100,true).getSample(0,0),.75,"Bypass dry");closeTo(c.tail(),0,"Bypass tail");
        p["mods"][0].getDynamicObject()->setProperty("bypass",false);c.editPatch(p.clone());
        expect(render(c,1500,false).getMagnitude(0,0,1500)==0,"Bypass clears old echoes");
        for(int mask:{0,8}){
            auto invalid=p.clone();invalid["mods"][0].getDynamicObject()->setProperty("heads",mask);bool rejected=false;
            try{c.editPatch(invalid);}catch(const std::exception&){rejected=true;}expect(rejected,"Invalid heads rejected");
        }
    }
    {
        auto p=model("digital");auto* d=p["mods"][0].getDynamicObject();d->setProperty("bandwidthHz",3200.);
        for(int bits:{8,12,16}){
            Chain c;c.prepare(fs,31);d->setProperty("bits",bits);c.editPatch(p.clone());auto audio=render(c,960,true);
            const double step=std::ldexp(1.,bits-1);int nonzero=0;
            for(int i=480;i<960;++i){double v=audio.getSample(0,i)*step;closeTo(v,std::round(v),"PCM resolution");nonzero+=v!=0;}
            expect(nonzero>1,"Digital bandwidth shapes impulse");
        }
        Chain wide,narrow;wide.prepare(fs,64);narrow.prepare(fs,64);narrow.editPatch(p.clone());
        d->setProperty("bandwidthHz",19000.);wide.editPatch(p.clone());
        expect(render(wide,481,true).getSample(0,480)>2*render(narrow,481,true).getSample(0,480),"PCM bandwidth audible");
        auto wet=p.clone();wet["mods"][0].getDynamicObject()->setProperty("wetMix",0.);
        Chain dry;dry.prepare(fs,64);dry.editPatch(wet.clone());closeTo(dry.tail(),0,"Fully dry delay adds no export tail");
        wet["mods"].getArray()->add(object({{"id","lfo"},{"kind","lfo"},{"phase",.25},{"rate",.01},{"bipolar",false}}));
        wet.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"lfo","to":"d","key":"wetMix","depth":1}])"));
        Chain mapped;mapped.prepare(fs,47);mapped.editPatch(wet);render(mapped,1024,false);
        expect(render(mapped,600,true).getMagnitude(0,480,60)>.3,"LFO modulates Delay Mix");
    }
    {
        Chain c;c.prepare(fs,32);auto p=model("clean",1,.5);c.editPatch(p.clone());const double one=c.tail();
        auto extra=p["mods"][0].clone();extra.getDynamicObject()->setProperty("id","two");p["mods"].getArray()->add(extra);
        p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"d"},{"from":"d","to":"two"},{"from":"two","to":"OUT"}])"));
        c.editPatch(p.clone());closeTo(c.tail(),2*one,"Series tails add");
        p.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"d"},{"from":"d","to":"OUT"},{"from":"IN","to":"two"},{"from":"two","to":"OUT"}])"));
        c.editPatch(p);closeTo(c.tail(),one,"Parallel tails use longest path");
    }
    // Offline host bounce: use the processor's tail report as the write limit,
    // reopen the PCM file, then render beyond its end to detect truncated repeats.
    if(package!=File{}){
        Chain source;auto p=model("tape",5);p["mods"][0].getDynamicObject()->setProperty("timeBase","sync");
        p.getDynamicObject()->setProperty("bpm",80.);source.editPatch(p);
        BlockPlayHead host;host.position.setIsPlaying(true);host.position.setBpm(120.);
        auto fx=loadBouncePlugin(package,source.snapshot("Host clock")->toString());
        fx->setPlayHead(&host);fx->setNonRealtime(true);fx->prepareToPlay(fs,127);
        const double before=fx->getTailLengthSeconds();MidiBuffer midi;AudioBuffer<float> result(2,37000);result.clear();
        result.setSample(0,0,.75f);
        for(int pos=0;pos<37000;pos+=127){
            const int n=jmin(127,37000-pos);host.position.setTimeInSamples(pos);host.position.setTimeInSeconds(pos/double(fs));
            // The final head must ring out even when the transport has stopped.
            host.position.setIsPlaying(pos==0);
            float* ptrs[]={result.getWritePointer(0,pos),result.getWritePointer(1,pos)};AudioBuffer<float> block(ptrs,2,n);
            fx->processBlock(block,midi);
        }
        expect(result.getMagnitude(0,0,12000)==0 && result.getSample(0,12000)>.05
            && result.getMagnitude(0,23990,20)<1.e-6 && result.getSample(0,36000)>.05,"VST3 clock: echoes at 250 and 750 ms only");
        const double tail=fx->getTailLengthSeconds();expect(tail>=.75 && tail<.8 && before>=tail,"VST3 tail follows host clock");
        fx->releaseResources();fx->setPlayHead(nullptr);
    }
    for(String mode:{"clean","digital","tape"}){
        Chain source;source.prepare(fs,128);auto p=model(mode,5,.5);
        if(mode=="digital"){p["mods"][0].getDynamicObject()->setProperty("bits",8);p["mods"][0].getDynamicObject()->setProperty("bandwidthHz",5000.);}
        p["mods"][0].getDynamicObject()->setProperty("timeMs",65.);source.editPatch(p);
        const auto xml=source.snapshot("Delay bounce");expect(xml->getIntAttribute("version")==25,"Delay snapshot version");
        const auto state=xml->toString();std::unique_ptr<AudioProcessor> plugin;
        if(package!=File{})plugin=loadBouncePlugin(package,state);
        else{
            plugin.reset(createPluginFilter());plugin->setStateInformation(state.toRawUTF8(),(int)state.getNumBytesAsUTF8());
            MemoryBlock saved;plugin->getStateInformation(saved);plugin.reset(createPluginFilter());
            plugin->setStateInformation(saved.getData(),(int)saved.getSize());
        }
        plugin->setNonRealtime(true);plugin->prepareToPlay(fs,113);
        if(package==File{} && mode=="tape")verifyNativeEffectCard(*plugin,"Delay");
        const int inputLength=1440,frames=inputLength+int(std::ceil(fs*plugin->getTailLengthSeconds()));
        const int lastHead=mode=="tape"?3:1;expect(frames>lastHead*3120*4,"Host reports feedback tail");
        TemporaryFile file(".wav");WavAudioFormat wav;auto stream=file.getFile().createOutputStream();
        std::unique_ptr<AudioFormatWriter> writer(wav.createWriterFor(stream.get(),fs,2,24,{},0));expect(writer!=nullptr,"Open bounce WAV");stream.release();
        MidiBuffer midi;
        for(int pos=0;pos<frames;){
            const int n=jmin(113,frames-pos);AudioBuffer<float> b(2,n);b.clear();
            for(int i=0;i<n && pos+i<inputLength;++i){
                const int t=pos+i;
                b.setSample(0,i,(float)((.48*std::cos(t*.14)+.23*std::cos(t*.61)+.18*std::cos(t*1.15))*std::exp(-t/180.)));
            }
            plugin->processBlock(b,midi);expect(writer->writeFromAudioSampleBuffer(b,0,n),"Write offline bounce");pos+=n;
        }
        writer.reset();std::unique_ptr<AudioFormatReader> reader(wav.createReaderFor(file.getFile().createInputStream().release(),true));
        expect(reader && reader->lengthInSamples==frames && reader->sampleRate==fs,"Reopen full-length bounce");
        AudioBuffer<float> check(2,frames);expect(reader->read(&check,0,frames,0,true,true),"Read bounce samples");
        expect(check.getMagnitude(0,0,3120)==0 && check.getMagnitude(0,3120,240)>.05,"File contains first wet echo after input ended");
        expect(check.getMagnitude(0,4*lastHead*3120,240)>.005 && check.getMagnitude(1,0,frames)==0,"Late repeats and stereo isolation in WAV");
        for(int i=0;i<jmax(1,2*lastHead*3120/113+1);++i){
            AudioBuffer<float> b(2,113);b.clear();plugin->processBlock(b,midi);
            expect(b.getMagnitude(0,0,113)<1.e-6,"No audible tail beyond reported end");
        }
        std::cout<<mode<<": offline WAV "<<frames<<" frames at 48000 Hz, final echo verified.\n";
        if(evidence!=File{}){
            expect(evidence.isDirectory(),"Expected an existing WAV evidence directory");
            expect(file.getFile().copyFileTo(evidence.getNonexistentChildFile(mode,".wav",false)),"Keep verified WAV bounce");
        }
        plugin->releaseResources();
    }
}

void verifySamplerReset(const File& fixture,const File& bundle){
    Chain chain;
    chain.prepare(48000,17);
    const auto sample=chain.importSample(fixture);
    for(const bool tiny:{false,true}){
        auto model=patch(Array<var>{object({{"id","s"},{"kind",tiny?"tinySampler":"sampler"},{"sample",sample},
            {"playback",tiny?"once":"loop"},{"release",0.},{"gates",Array<var>{"held"}}})},
            parse(R"([{"id":"held","name":"Gate","type":"button","min":0,"max":1,"value":0,"maps":[]}])"));
        model.getDynamicObject()->setProperty("links",parse(R"([{"from":"s","to":"OUT"}])"));
        model.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"IN","to":"s"}])"));
        chain.editPatch(model);
        auto previewPeak=[&]{
            AudioBuffer<float> audio(2,19);audio.clear();chain.process(audio);
            return audio.getMagnitude(0,19);
        };
        chain.audition("s",true);
        chain.resetTimeEffects();
        expect(previewPeak()==0.,"Reset cancels a queued audition");
        chain.setControl("held",1.);
        chain.resetTimeEffects();
        expect(previewPeak()==0.,"A queued panel Gate does not re-trigger after Reset");
        chain.setControl("held",0.);previewPeak();
        chain.setControl("held",1.);
        expect(previewPeak()>0.,"A fresh panel Gate triggers the sampler");
        chain.resetTimeEffects();
        expect(previewPeak()==0.,"Reset stops a playing sample even while its panel Gate is held");
        chain.setControl("held",0.);

        const auto xml=chain.snapshot("Sampler host Reset")->toString();
        auto verify=[&](AudioProcessor& processor){
            processor.prepareToPlay(48000,31);
            auto render=[&](int count,MidiBuffer midi={}){
                AudioBuffer<float> audio(2,count);audio.clear();processor.processBlock(audio,midi);return audio;
            };
            MidiBuffer midi;
            midi.addEvent(MidiMessage::controllerEvent(1,64,127),0);
            midi.addEvent(MidiMessage::noteOn(1,60,(uint8)127),1);
            midi.addEvent(MidiMessage::noteOff(1,60),5);
            const auto before=render(31,midi);
            expect(before.getSample(0,30)>0. && before.getSample(1,30)<0.,"Sample is still sounding before host Reset");
            processor.reset();
            const auto stopped=render(31);
            expect(stopped.getMagnitude(0,0,31)==0. && stopped.getMagnitude(1,0,31)==0.,
                   "Host Reset clears the stereo sample without another MIDI event");
            midi.clear();
            midi.addEvent(MidiMessage::noteOn(1,60,(uint8)127),7);
            midi.addEvent(MidiMessage::noteOff(1,60),12);
            const auto restarted=render(31,midi);
            expect(restarted.getMagnitude(0,7)==0.,"Reset does not leave queued note-ons");
            closeTo(restarted.getSample(0,7),1./128.,"A new note starts at the original sample position");
            closeTo(restarted.getSample(1,7),-1./256.,"A new note preserves stereo playback");
            if(!tiny)expect(restarted.getMagnitude(12,19)==0.,"The previous sustain pedal no longer holds the new note");
            processor.releaseResources();
        };
        std::unique_ptr<AudioProcessor> native(createPluginFilter());
        native->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
        verify(*native);
        if(bundle!=File{}){
            auto instrument=loadBouncePlugin(bundle,xml,true);
            expect(instrument->getTotalNumInputChannels()==0,"Exercise the packaged RigLoom Instrument class");
            verify(*instrument);
        }
    }
}

void samplerPlayback(const File& bundle={}){
    TemporaryFile file(".wav");
    auto stream=file.getFile().createOutputStream();
    WavAudioFormat wav;
    std::unique_ptr<AudioFormatWriter> writer(wav.createWriterFor(stream.get(),24000,2,24,{},0));
    expect(writer!=nullptr,"Create sampler fixture");stream.release();
    AudioBuffer<float> pcm(2,64);
    for(int i=0;i<64;++i){pcm.setSample(0,i,(i+1)/128.f);pcm.setSample(1,i,-(i+1)/256.f);}
    expect(writer->writeFromAudioSampleBuffer(pcm,0,64),"Write sampler fixture");writer.reset();
    verifySamplerReset(file.getFile(),bundle);
    Chain chain;chain.prepare(48000,17);
    auto desc=chain.importSample(file.getFile());
    expect(desc["peaks"].size()==128 && (int)desc["frames"]==64,"Decoded sampler overview");
    auto tiny=object({{"id","tiny"},{"kind","tinySampler"},{"sample",desc}});
    auto full=object({{"id","keys"},{"kind","sampler"},{"sample",desc},{"release",0.}});
    auto follower=object({{"id","follow"},{"kind","follower"},{"listen","tiny"},{"smooth",0}});
    auto model=patch(Array<var>{tiny,full,follower});
    auto field=[&](const char* key,const char* json){model.getDynamicObject()->setProperty(key,parse(json));};
    field("links",R"([{"from":"IN","to":"OUT"},{"from":"tiny","to":"OUT"}])");
    field("midiLinks",R"([{"from":"IN","to":"tiny"}])");
    chain.editPatch(model.clone());
    auto render=[](Chain& c,int count,MidiBuffer events={},float input=0.f){
        AudioBuffer<float> b(2,count);
        for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(b.getWritePointer(ch),input,count);
        c.process(b,nullptr,false,&events);return b;
    };
    auto note=[](int key,int offset=0){MidiBuffer m;m.addEvent(MidiMessage::noteOn(1,key,(uint8)127),offset);return m;};
    {
        Chain lab;lab.prepare(24000,7);
        auto sample=lab.importSample(file.getFile());
        expect((int)sample["channels"]==2 && (double)sample["rate"]==24000 && sample["extrema"].size()==128
               && (int)sample["extrema"][126]<0 && (int)sample["extrema"][127]>0,"Signed stereo waveform and source format");
        auto instrument=patch(Array<var>{object({{"kind","sampler"},{"id","s"},{"sample",sample},{"playback","loop"},
            {"start",4./64},{"end",16./64},{"loopIn",8./64},{"loopOut",12./64},{"loopStyle","pingpong"}})});
        instrument.getDynamicObject()->setProperty("links",parse(R"([{"from":"s","to":"OUT"}])"));
        instrument.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"IN","to":"s"}])"));
        auto* settings=instrument["mods"][0].getDynamicObject();
        auto sequence=[&](std::initializer_list<int> indices){
            lab.editPatch(instrument.clone());lab.stopSample("s");
            const auto output=render(lab,(int)indices.size(),note(60));int i=0;
            for(int index:indices){
                closeTo(output.getSample(0,i),(index+1)/128.,"Loop source position");
                closeTo(output.getSample(1,i++),-(index+1)/256.,"Loop stereo position");
            }
        };
        sequence({4,5,6,7,8,9,10,11,10,9,8,9,10,11});
        settings->setProperty("reverse",true);sequence({15,14,13,12,11,10,9,8,9,10,11,10});
        settings->setProperty("reverse",false);settings->setProperty("tune",48.);
        sequence({4,8,10,10,8}); // One host frame can cross several turnarounds.
        settings->setProperty("loopOut",9./64);sequence({4,8,8,8});
        settings->setProperty("tune",0.);settings->setProperty("loopOut",16./64);
        settings->setProperty("loopStyle","wrap");settings->setProperty("loopCrossfade",.5);
        sequence({4,5,6,7,8,9,10,11,12,12,12,12,12});
        settings->setProperty("reverse",true);sequence({15,14,13,12,12,12,12,12,12});
        settings->setProperty("reverse",false);settings->setProperty("loopStyle","pingpong");
        settings->setProperty("loopOut",12./64);settings->setProperty("keyTrack",0.);
        settings->setProperty("velocityAmount",0.);settings->setProperty("release",1000.);
        lab.editPatch(instrument.clone());lab.stopSample("s");
        MidiBuffer quiet;quiet.addEvent(MidiMessage::noteOn(1,72,(uint8)32),0);
        auto dry=render(lab,10,quiet);
        closeTo(dry.getSample(0,1),6./128.,"Zero Key Track and zero velocity response");
        MidiBuffer off;off.addEvent(MidiMessage::noteOff(1,72),0);
        dry=render(lab,10,off);
        expect(dry.getSample(0,4)>dry.getSample(0,0) && dry.getSample(0,8)==0.f,"Release leaves ping-pong in playback direction");
        settings->setProperty("velocityAmount",.5);settings->setProperty("keyTrack",.5);
        lab.editPatch(instrument.clone());lab.stopSample("s");
        dry=render(lab,20,quiet);
        closeTo(dry.getSample(0,1),(5.+std::sqrt(2.))/128.*(.5+16./127.),"Partial key and velocity tracking");
        auto tuned=lab.snapshot("Loop performance");
        expect(tuned->getIntAttribute("version")==22,"Extended sampler snapshot version");
        Chain copy;copy.prepare(24000,13);copy.restore(*tuned);
        auto recalled=render(copy,20,quiet);
        for(int ch=0;ch<2;++ch)for(int i=0;i<20;++i)closeTo(recalled.getSample(ch,i),dry.getSample(ch,i),"New parameters recall across blocks");
        auto mapped=instrument.clone();
        mapped.getDynamicObject()->setProperty("controls",parse(R"([{"id":"macro","type":"knob","name":"Performance","min":0,"max":100,"value":0,"maps":[
            {"node":"s","key":"keyTrack","low":0,"high":1},{"node":"s","key":"velocityAmount","low":0,"high":1},
            {"node":"s","key":"loopCrossfade","low":0,"high":1}]}])"));
        copy.editPatch(mapped,"macro");copy.setControl("macro",100.);
        const auto settingsAfter=copy.patch()["mods"][0];
        closeTo(settingsAfter["keyTrack"],1.,"Mapped Key Track");
        closeTo(settingsAfter["velocityAmount"],1.,"Mapped Velocity");
        closeTo(settingsAfter["loopCrossfade"],.5,"Mapped Crossfade");
        copy.stopSample("s");auto tracked=render(copy,2,quiet);
        closeTo(tracked.getSample(0,1),7./128.*32./127.,"Mapped controls reach audio");
        auto* tinyDef=instrument["mods"][0].getDynamicObject();
        tinyDef->setProperty("kind","tinySampler");tinyDef->setProperty("invertPolarity",true);
        lab.editPatch(instrument.clone());auto inverted=render(lab,9,note(72));
        closeTo(inverted.getSample(0,8),-9./128.,"Invert left kick layer");
        closeTo(inverted.getSample(1,8),9./256.,"Invert right kick layer");
        copy.restore(*lab.snapshot("Inverted layer"));
        auto layer=render(copy,9,note(72));
        closeTo(layer.getSample(0,8),inverted.getSample(0,8),"Inverted layer snapshot recall");
        closeTo(lab.snapSample(sample["id"].toString(),.51,0,1),.51,"No nearby left-channel crossing preserves edit");
        TemporaryFile bipolar(".wav");auto output=bipolar.getFile().createOutputStream();
        std::unique_ptr<AudioFormatWriter> crossing(wav.createWriterFor(output.get(),24000,2,24,{},0));expect(crossing!=nullptr,"Create crossing fixture");output.release();
        for(int i=0;i<64;++i){pcm.setSample(0,i,(i-18)/100.f);pcm.setSample(1,i,(i-24)/100.f);}
        expect(crossing->writeFromAudioSampleBuffer(pcm,0,64),"Write crossing fixture");crossing.reset();
        auto crossingId=lab.importSample(bipolar.getFile())["id"].toString();
        closeTo(lab.snapSample(crossingId,24./64,0,1),18./64,"Snap uses left channel");
        closeTo(lab.snapSample(crossingId,24./64,20./64,1),24./64,"Snap respects adjacent marker");
    }
    auto notes=note(84,15);
    notes.addEvent(MidiMessage::noteOff(1,84),17);notes.addEvent(MidiMessage::noteOn(2,36,(uint8)127),36);
    auto out=render(chain,45,notes,.25f);
    for(int i=0;i<45;++i){
        double value=i<15?0:(1.+(i-(i<36?15:36))*.5)/128.;
        closeTo(out.getSample(0,i),.25+value,"One-shot layering and sample-accurate retrigger");
        closeTo(out.getSample(1,i),.25-value*.5,"Stereo sample");
    }
    closeTo(chain.modStatus()["levels"]["follow"]["value"],5./128.,"Follower receives only Tiny audio");
    expect(!(bool)chain.exportConnections()["blocked"],"Parallel layer exports");
    // Editing another node must not reset an active hit.
    model["mods"][2].getDynamicObject()->setProperty("threshold",-36.);chain.editPatch(model.clone());
    closeTo(render(chain,1).getSample(0,0),5.5/128.,"Preserve playhead across graph edits");
    render(chain,180);
    field("midiLinks","[]");
    model["mods"].getArray()->add(object({{"id","clock"},{"kind","trigger"},{"mode","envelope"}}));
    model["mods"][0].getDynamicObject()->setProperty("gates",Array<var>{"clock"});
    chain.editPatch(model.clone());
    auto beforePlay=render(chain,29);
    closeTo(beforePlay.getSample(0,28),0,"Tiny waits for Trigger");
    BlockPlayHead start;start.position.setTimeInSamples(29);start.position.setIsPlaying(true);
    AudioBuffer<float> hit(2,11);hit.clear();chain.process(hit,&start);
    closeTo(hit.getSample(0,0),1./128.,"Wired Trigger onset at transport start");
    field("links",R"([{"from":"keys","to":"OUT"}])");
    field("midiLinks",R"([{"from":"IN","to":"keys"}])");
    chain.editPatch(model.clone());
    expect(!(bool)chain.exportConnections()["blocked"],"Sampler-only instrument can export");
    notes=note(60,3);notes.addEvent(MidiMessage::noteOn(1,72,(uint8)127),5);
    notes.addEvent(MidiMessage::noteOff(1,60),8);
    out=render(chain,12,notes);
    closeTo(out.getSample(0,3),1./128.,"Root note onset");closeTo(out.getSample(0,4),1.5/128.,"24 kHz source at 48 kHz");
    closeTo(out.getSample(0,7),6./128.,"Independent pitched voices");
    closeTo(out.getSample(0,8),4./128.,"Note off releases matching voice");
    auto* def=model["mods"][1].getDynamicObject();
    def->setProperty("playback","loop");def->setProperty("reverse",true);def->setProperty("start",.125);
    def->setProperty("end",.75);def->setProperty("loopIn",.25);def->setProperty("loopOut",.5);
    def->setProperty("rootNote",48);def->setProperty("tune",12.);
    chain.editPatch(model.clone());
    out=render(chain,52,note(48));
    for(int i=0;i<52;++i)closeTo(out.getSample(0,i),(i<32?48-i:32-(i-32)%16)/128.,"Reverse attack and sustain loop");
    notes.clear();notes.addEvent(MidiMessage::noteOff(1,48),0);
    closeTo(render(chain,8,notes).getMagnitude(0,8),0,"Loop stops on release");
    auto doc=chain.snapshot("Sampler fixture");
    expect(doc->getIntAttribute("version")==21 && doc->getChildByName("Samples")->getNumChildElements()==1,"Embed shared source once");
    expect(file.getFile().deleteFile(),"Remove temporary source before recall");
    auto* patchElement=doc->getChildByName("Patch");
    auto legacy=JSON::parse(patchElement->getAllSubText());
    for(auto& m:*legacy["mods"].getArray())if(auto* s=m["sample"].getDynamicObject())
        for(const char* key:{"extrema","rate","channels"})s->removeProperty(key);
    patchElement->deleteAllChildElements();patchElement->addTextElement(JSON::toString(legacy,true));
    Chain restored;restored.prepare(48000,71);
    restored.restore(*parseXML(doc->toString()));
    expect(restored.patch()["mods"][0]["sample"]["extrema"].size()==128,"Legacy sample recovers waveform from embedded data");
    auto after=render(restored,52,note(48));
    for(int ch=0;ch<2;++ch)for(int i=0;i<52;++i)closeTo(after.getSample(ch,i),out.getSample(ch,i),"Portable restore across block sizes");
    expect(restored.patch()["mods"][0]["gates"][0].toString()=="clock","Recall trigger route");
    {
        const auto xml=doc->toString();
        std::unique_ptr<AudioProcessor> processor(createPluginFilter());
        processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
        MemoryBlock state;processor->getStateInformation(state);
        processor.reset(createPluginFilter());processor->setStateInformation(state.getData(),(int)state.getSize());
        processor->prepareToPlay(48000,71);
        AudioBuffer<float> audio(2,52);audio.clear();auto midi=note(48);processor->processBlock(audio,midi);
        for(int ch=0;ch<2;++ch)for(int i=0;i<52;++i)closeTo(audio.getSample(ch,i),out.getSample(ch,i),"DAW project audio round trip");
        std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
        for(const char* name:{"Sampler","Tiny Sampler"}){
            auto* card=findNamedComponent(*editor,name);expect(card!=nullptr,"Native sampler card");
            const auto image=card->createComponentSnapshot(card->getLocalBounds());
            expect(image.isValid() && image.getWidth()>80,"Render sampler card offscreen");
            bool play=false;
            for(auto* child:card->getChildren())if(auto* button=dynamic_cast<TextButton*>(child))
                play|=button->isEnabled() && button->getButtonText()==String::fromUTF8("Audition");
            expect(play,"Native sampler audition is available");
        }
        editor.reset();processor->releaseResources();
    }
    restored.stopSample("keys");closeTo(render(restored,16).getMagnitude(0,16),0,"Stop a held loop");
    auto edited=restored.patch();
    edited["mods"][0].getDynamicObject()->setProperty("gates",Array<var>{});
    edited.getDynamicObject()->setProperty("links",parse(R"([{"from":"tiny","to":"OUT"}])"));
    edited.getDynamicObject()->setProperty("midiLinks",Array<var>{});
    restored.editPatch(edited.clone());
    restored.audition("tiny",true);restored.audition("tiny",false);
    closeTo(render(restored,5).getSample(0,4),3./128.,"Manual One-Shot even with a short press");
    restored.stopSample("tiny");closeTo(render(restored,8).getMagnitude(0,8),0,"Stop a One-Shot");
    auto* osc=edited["mods"].getArray();
    osc->add(object({{"id","fixed"},{"kind","curves"},{"points",parse(R"([{"x":0,"y":1},{"x":1,"y":1}])")}}));
    edited.getDynamicObject()->setProperty("modRoutes",parse(R"([{"from":"fixed","to":"tiny","key":"gainDb","depth":-1}])"));
    restored.editPatch(edited.clone());render(restored,512);
    restored.audition("tiny",true);
    closeTo(render(restored,64).getMagnitude(0,64),0,"Live Gain modulation reaches silence");
    restored.audition("tiny",false);
    doc->getChildByName("Samples")->deleteAllChildElements();
    bool rejected=false;try{restored.restore(*doc);}catch(const std::exception&){rejected=true;}
    expect(rejected && (int)restored.patch()["mods"][1]["rootNote"]==48,"Incomplete recall preserves previous graph");
}
void hostedPreview() {
    TemporaryFile media(".wav");
    auto stream=media.getFile().createOutputStream();
    WavAudioFormat wav;
    std::unique_ptr<AudioFormatWriter> writer(wav.createWriterFor(stream.get(),48000,1,16,{},0));
    expect(writer!=nullptr,"Create preview fixture"); stream.release();
    AudioBuffer<float> clip(1,2048);
    FloatVectorOperations::fill(clip.getWritePointer(0),.5f,clip.getNumSamples());
    expect(writer->writeFromAudioSampleBuffer(clip,0,clip.getNumSamples()),"Write preview fixture"); writer.reset();
    Chain chain;
    auto studio=makeHostedStudio(chain);
    studio->prepare(128,48000);
    const auto info=studio->run(object({{"cmd","audio"},{"path",media.getFile().getFullPathName()}}));
    expect((int)info["channels"]==1,"Imported preview");
    studio->run(object({{"cmd","play"}}));
    AudioBuffer<float> audio(2,128); MidiBuffer midi; BlockPlayHead host;
    bool met=false;
    for(int i=0;i<64;++i) {
        audio.clear();
        const auto* head=studio->render(audio,midi,&host);
        if(head!=&host && audio.getSample(0,127)>.49f && audio.getSample(1,127)>.49f) met=true;
        Thread::sleep(2);
    }
    expect(met,"Preview can feed the live stereo processing block");
    FloatVectorOperations::fill(audio.getWritePointer(0),.23f,128);
    expect(studio->render(audio,midi,&host)==&host,"Preview returned the DAW playhead at EOF");
    closeTo(audio.getSample(0,127),.23,"Track input resumes after preview");
    studio->closeViews(); studio->release();
}

// Driven by the WebView integration test on a private Windows desktop.
// Exercise the packaged performance view with a cached plug-in class, without library discovery.
void sharinganPluginHost(const File& work) {
    const auto descriptor=JSON::parse(work.getChildFile("fixture.json"));
    PluginDescription type;
    type.fileOrIdentifier=descriptor["path"].toString();type.name=descriptor["name"].toString();
    type.uniqueId=(int)descriptor["uid"];type.pluginFormatName="VST3";
    Chain chain;
    auto model=chain.patch();
    model.getDynamicObject()->setProperty("mirrors",parse(R"([{"id":"eye1","kind":"sharingan","source":"fx","bounds":{"x":0,"y":0,"width":320,"height":220}},{"id":"eye2","kind":"sharingan","source":"fx","bounds":{"x":340,"y":0,"width":320,"height":220}}])"));
    auto record=object({{"description",type.createXml()->toString()},{"state",var(MemoryBlock())}});
    chain.restoreHistoryGraph(object({{"order",Array<var>{"fx"}},{"removed",object({{"fx",record}})},{"patch",model}}));
    auto studio=makeHostedStudio(chain);
    auto slot=chain.findSlot("fx");
    Component root;root.setSize(660,220);root.addToDesktop(0);root.setVisible(true);
    EmbeddedEditor view([&](const var& req)->var{
        const auto cmd=req["cmd"].toString();
        if(cmd=="appearance")return object({{"mode","dark"},{"palette","dark"},{"gpu",true}});
        if(cmd=="editorBoot")return object({{"active",true},{"sharingan",true},{"palette","dark"}});
        if(cmd=="editorPresented"||cmd=="editContext")return object({});
        return studio->run(req);
    });
    root.addAndMakeVisible(view);view.setBounds(root.getLocalBounds());
    view.start(Chain::bridgeModule().getChildFile("Contents/Resources/Editor/RigLoom Editor.exe"),Colours::black);
    const auto until=Time::getMillisecondCounterHiRes()+60000;
    while(!work.getChildFile("verified").existsAsFile() && Time::getMillisecondCounterHiRes()<until)dispatchEditorTestFrame();
    expect(work.getChildFile("verified").existsAsFile(),"Third-party Sharingan timed out");
    expect(chain.summary().size()==1 && slot->fx->getActiveEditor()!=nullptr,"Mirror owns the original live editor");
    view.disconnect();studio->closeViews();
    work.getChildFile("passed").replaceWithText("ok");
}

void routingPluginHost(const File& work) {
    const auto fixture=JSON::parse(work.getChildFile("fixture.json"));
    Chain chain;
    auto patch=chain.patch(),removed=object({});
    Array<var> order;
    for(const auto& plugin:*fixture["routingPlugins"].getArray()){
        PluginDescription type;
        type.fileOrIdentifier=plugin["path"].toString();type.name=plugin["name"].toString();
        type.uniqueId=(int)plugin["uid"];type.pluginFormatName=plugin["format"].toString();
        const auto id=plugin["id"].toString();
        removed.getDynamicObject()->setProperty(id,object({{"description",type.createXml()->toString()},{"state",var(MemoryBlock())}}));
        patch["positions"].getDynamicObject()->setProperty(id,plugin["position"]);
        order.add(id);
    }
    chain.restoreHistoryGraph(object({{"order",order},{"removed",removed},{"patch",patch}}));
    auto studio=makeHostedStudio(chain);
    struct HostWindow : Component {
        void resized() override {if(auto* child=getChildComponent(0))child->setBounds(getLocalBounds());}
    } root;
    root.setBounds(32,40,1450,860);
    root.addToDesktop(ComponentPeer::windowHasTitleBar|ComponentPeer::windowIsResizable);
    root.setVisible(true);
    EmbeddedEditor view([&](const var& req)->var{
        const auto cmd=req["cmd"].toString();
        if(cmd=="appearance")return object({{"mode","dark"},{"palette","dark"},{"gpu",true}});
        if(cmd=="editorBoot")return object({{"active",true},{"palette","dark"}});
        if(cmd=="editorPresented" || cmd=="editContext")return object({});
        if(cmd=="scan" || cmd=="categoryScan" || cmd=="inspect")throw std::runtime_error("Plug-in scans are disabled in this fixture");
        return studio->run(req);
    });
    root.addAndMakeVisible(view);root.resized();
    view.start(Chain::bridgeModule().getChildFile("Contents/Resources/Editor/RigLoom Editor.exe"),Colours::black);
    work.getChildFile("workspace-hwnd").replaceWithText(String((juce::int64)reinterpret_cast<intptr_t>(root.getWindowHandle())));
    const auto until=Time::getMillisecondCounterHiRes()+90000.;
    while(!work.getChildFile("verified").existsAsFile() && Time::getMillisecondCounterHiRes()<until)dispatchEditorTestFrame();
    expect(work.getChildFile("verified").existsAsFile(),"Third-party Routing test timed out");
    view.disconnect();studio->closeViews();
    work.getChildFile("passed").replaceWithText("ok");
}
PresetBrowserWindow* visiblePresetWindow();
void openApplicationPresets(AudioProcessorEditor&);

// Load a Sharingan preset from the native Modulators page on a private desktop.
class TransportProbe {
public:
    explicit TransportProbe(const File& work) : counts(work.getChildFile("transport-counts.json")) {
        if(!work.getChildFile("transport-test").existsAsFile())return;
        window.setSize(1120,760);
        window.addToDesktop(0);window.setVisible(true);
        expect(SetWindowSubclass(handle(),countKeys,1,reinterpret_cast<DWORD_PTR>(this)),"Attach the test DAW key receiver");
        writeCounts();
    }
    ~TransportProbe() {if(handle())RemoveWindowSubclass(handle(),countKeys,1);}
    HWND handle() const {return static_cast<HWND>(window.getWindowHandle());}
    void pressSpace(HWND destination,bool hold=false) {
        const LPARAM key=1 | (MapVirtualKeyW(VK_SPACE,0)<<16);
        expect(PostMessageW(destination,WM_KEYDOWN,VK_SPACE,key),"Queue Space in the test editor");
        if(hold)PostMessageW(destination,WM_KEYDOWN,VK_SPACE,key | (1L<<30));
        PostMessageW(destination,WM_KEYUP,VK_SPACE,key | (1LL<<30) | (1LL<<31));
        dispatchEditorTestFrame();
    }
    void checkHostedControls() {
        const auto makeWindow=[](const wchar_t* type,DWORD style,HWND parent){
            auto created=CreateWindowExW(0,type,L"",style,0,0,60,28,parent,nullptr,GetModuleHandleW(nullptr),nullptr);
            expect(created!=nullptr,"Create a test plug-in control");
            return created;
        };
        const auto inlineView=makeWindow(L"STATIC",WS_CHILD,handle());
        const auto floatingView=makeWindow(L"STATIC",WS_POPUP,handle());
        const auto button=makeWindow(L"BUTTON",WS_CHILD,inlineView);
        const auto edit=makeWindow(L"EDIT",WS_CHILD,inlineView);
        const auto combo=makeWindow(L"COMBOBOX",WS_CHILD|CBS_DROPDOWNLIST,floatingView);
        EditorTransportKeys keys;
        keys.bind(inlineView,handle());keys.bind(floatingView,handle());
        const auto before=down;
        pressSpace(button,true);
        expect(down==before+1 && up==down,"An inline plug-in button forwards held Space once");
        pressSpace(edit);
        expect(down==before+1 && up==down,"A native text field keeps Space inside the plug-in");
        pressSpace(combo);
        expect(down==before+2 && up==down,"A closed dropdown in a floating editor forwards Space");
        EditorTransportKeys::unbind(inlineView);EditorTransportKeys::unbind(floatingView);
        DestroyWindow(floatingView);DestroyWindow(inlineView);
    }
    int down=0,up=0;
private:
    void writeCounts() const {counts.replaceWithText(JSON::toString(object({{"down",down},{"up",up}}),true));}
    static LRESULT CALLBACK countKeys(HWND window,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR arg) {
        if(w==VK_SPACE && (msg==WM_KEYDOWN || msg==WM_KEYUP)){
            auto& probe=*reinterpret_cast<TransportProbe*>(arg);
            if(msg==WM_KEYDOWN)++probe.down;else ++probe.up;
            probe.writeCounts();return 0;
        }
        return DefSubclassProc(window,msg,w,l);
    }
    Component window;
    File counts;
};

void sharinganHost(const File& work) {
    Chain initial;
    auto model=initial.patch();
    model.getDynamicObject()->setProperty("mods",parse(R"([{"id":"osc","name":"Test LFO","kind":"lfo","rate":1.25}])"));
    model.getDynamicObject()->setProperty("regions",parse(R"([{"id":"qa-panel","kind":"region","name":"QA Panel","bounds":{"x":0,"y":0,"width":400,"height":328}}])"));
    model.getDynamicObject()->setProperty("mirrors",parse(R"([{"id":"eye","kind":"sharingan","source":"osc","bounds":{"x":40,"y":24,"width":320,"height":288}}])"));
    initial.editPatch(model);
    const auto folder=work.getChildFile("presets");
    const auto prefs=rigLoomDataFolder().getChildFile("preset-directory.txt");
    expect(folder.createDirectory().wasOk() && prefs.getParentDirectory().createDirectory().wasOk()
           && prefs.replaceWithText(folder.getFullPathName()),"Use an isolated Sharingan preset directory");
    const auto preset=folder.getChildFile("Sharingan.vspst");
    expect(PresetLibrary::writeNew(preset,initial.snapshot("Sharingan")->toString(),{}).wasOk(),"Save the Sharingan fixture");
    model.getDynamicObject()->setProperty("mirrors",Array<var>{});
    initial.editPatch(model);
    const auto xml=initial.snapshot("Previous preset")->toString();
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    processor->prepareToPlay(48000,128);
    TransportProbe transport(work);
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    editor->addToDesktop(0,transport.handle());editor->setVisible(true);
    TextButton* modes=nullptr;
    for(auto* child:editor->getChildren())if(auto* button=dynamic_cast<TextButton*>(child))
        if(button->getButtonText()=="Mods" || button->getButtonText()=="Modulators")modes=button;
    expect(modes && modes->onClick,"The previous preset offers a Modulators page");
    modes->onClick();
    expect(modes->getButtonText()=="Panel","Start the preset switch from Modulators");
    openApplicationPresets(*editor);
    const auto findMirror=[](Component& root,auto&& recurse)->EmbeddedEditor* {
        for(auto* child:root.getChildren()){
            if(auto* view=dynamic_cast<EmbeddedEditor*>(child))return view;
            if(auto* view=recurse(*child,recurse))return view;
        }
        return nullptr;
    };
    Component::SafePointer<EmbeddedEditor> warmed(findMirror(*editor,findMirror));
    expect(warmed && !warmed->isShowing(),"Opening Presets warms an invisible Sharingan shell");
    auto* window=visiblePresetWindow();
    auto* browser=window?dynamic_cast<PresetBrowser*>(window->getContentComponent()):nullptr;
    expect(browser && browser->onLoad,"Open the native Presets browser");
    browser->onLoad(preset);
    const auto until=Time::getMillisecondCounterHiRes()+60000;
    AudioBuffer<float> audio(2,128);MidiBuffer midi;
    while(!work.getChildFile("verified").existsAsFile() && Time::getMillisecondCounterHiRes()<until){
        audio.clear();processor->processBlock(audio,midi);dispatchEditorTestFrame();
    }
    expect(work.getChildFile("verified").existsAsFile(),"Sharingan performance view timed out");
    expect(warmed && warmed->isShowing() && warmed->getWidth()>100 && warmed->getHeight()>100,
           "Present the prewarmed Sharingan shell at the preset's card size");
    expect(modes->getButtonText()!="Panel","The Sharingan handoff presents the loaded preset's Panel");
    MemoryBlock saved;processor->getStateInformation(saved);
    auto state=parseXML(saved.toString());expect(state!=nullptr,"Sharingan host state");
    auto body=state->getChildByName("Patch");expect(body!=nullptr,"Sharingan host patch");
    auto patch=JSON::parse(body->getAllSubText());
    closeTo(patch["mods"][0]["rate"],2.73,"Mirrored Rate persisted on the source");
    expect(patch["mods"].size()==1 && patch["mirrors"][0]["source"].toString()=="osc","Mirror source survived host save");
    work.getChildFile("passed").replaceWithText("ok");
}
PresetBrowserWindow* visiblePresetWindow() {
    for(int i=0;i<TopLevelWindow::getNumTopLevelWindows();++i)
        if(auto* window=dynamic_cast<PresetBrowserWindow*>(TopLevelWindow::getTopLevelWindow(i));window && window->isVisible())
            return window;
    return nullptr;
}

void openApplicationPresets(AudioProcessorEditor& editor) {
    auto* button=dynamic_cast<TextButton*>(findNamedComponent(editor,"Preset Library"));
    expect(button && button->isVisible(),"DAW has a Presets entry point");
    button->setToggleState(true,dontSendNotification);
    button->onClick();
}

template <typename Control>
Control* findPresetControl(Component& parent, const String& title) {
    if (auto* control=dynamic_cast<Control*>(&parent);control && control->getTitle()==title) return control;
    for (auto* child:parent.getChildren())
        if (auto* control=findPresetControl<Control>(*child,title)) return control;
    return nullptr;
}

template <typename Control>
Control& presetWindowControl(PresetBrowserWindow& window,const String& title) {
    auto* control=findPresetControl<Control>(*window.getContentComponent(),title);
    expect(control!=nullptr,"Missing Presets control: "+title);
    return *control;
}

void verifyApplicationSave(const File& work) {
    const auto folder=work.getChildFile("presets");
    const auto prefs=rigLoomDataFolder();
    expect(folder.createDirectory().wasOk() && prefs.createDirectory().wasOk(),"Create private save test folders");
    expect(prefs.getChildFile("preset-directory.txt").replaceWithText(folder.getFullPathName()),"Use a private preset directory");
    const auto appearance=prefs.getChildFile("appearance.txt");
    expect(appearance.replaceWithText("dark"),"Use the dark palette for the first capture");
    const bool instrument=work.getChildFile("instrument").existsAsFile();
    const ScopedValueSetter<bool> mode(rigLoomInstrument,instrument);
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    const auto waitFor=[](auto&& condition,const String& failure){
        const auto deadline=Time::getMillisecondCounterHiRes()+16000.;
        while(!condition() && Time::getMillisecondCounterHiRes()<deadline)dispatchEditorTestFrame();
        expect(condition(),failure);
    };
    const auto readChain=[](const File& file){
        ZipFile archive(file);
        const auto* entry=archive.getEntry("chain.xml");
        expect(entry!=nullptr,"Find chain.xml in the saved snapshot");
        std::unique_ptr<InputStream> content(archive.createStreamForEntry(*entry));
        expect(content!=nullptr,"Read the snapshot created in Application Mode");
        return content->readEntireStreamAsString();
    };
    const auto revision=[](const String& xml){return PresetLibrary::chainRevision(xml.toRawUTF8(),xml.getNumBytesAsUTF8());};
    const auto restore=[&](const String& nodeName,bool connected, bool loose, const File& source=File(), const String& digest=String()){
        Chain chain;
        auto graph=patch(Array<var>{object({{"id","source"},{"kind",instrument?"osc":"gain"},{"name",nodeName}})});
        graph.getDynamicObject()->setProperty("links", !connected ? var(Array<var>{}) : instrument
            ? parse(R"([{"from":"source","to":"OUT"}])") : parse(R"([{"from":"IN","to":"source"},{"from":"source","to":"OUT"}])"));
        if (instrument) graph.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"IN","to":"source"}])"));
        if (loose) graph["mods"].getArray()->add(object({{"id","loose"},{"kind","gain"},{"name","Unwired Gain"}}));
        chain.editPatch(graph);
        const auto state=chain.snapshot(source==File()?"":source.getFileNameWithoutExtension());
        if (source!=File()) {
            state->setAttribute("bridgeSource",source.getFullPathName());
            state->setAttribute("bridgeSourceRevision",digest);
        }
        state->setAttribute("rigLoomPresetEdited",true);
        const auto xml=state->toString();
        processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    };
    restore("Draft Source",false,false);
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    editor->setSize(480,325);
    editor->addToDesktop(0);
    editor->setVisible(true);
    const auto button=[&](const String& title)->Button& {
        auto* found=findPresetControl<Button>(*editor,title);
        expect(found!=nullptr,"Find Application Mode control: "+title);
        return *found;
    };
    auto& trigger=button("Snapshot save menu");
    auto& save=button("Save");
    auto& saveAs=button(String::fromUTF8(u8"Save As…"));
    const auto menuClick=[&](Button& item) {
        trigger.onClick();
        expect(item.isShowing() && item.isEnabled(),"Save menu opens on the native toolbar");
        item.onClick();
    };
    const auto alert=[] { return dynamic_cast<AlertWindow*>(Component::getCurrentlyModalComponent()); };
    menuClick(save);
    waitFor([&]{return alert()!=nullptr;},"Blocked routing opens the save check");
    expect(alert()->getName()=="Could Not Save Snapshot" && alert()->getButton("Save Anyway")==nullptr,
           "An absent route to OUT blocks saving");
    alert()->getButton("Cancel")->triggerClick();
    waitFor([&]{return trigger.isEnabled();},"Cancel the blocked save");

    restore("Draft Source",true,true);
    menuClick(save);
    waitFor([&]{return alert()!=nullptr;},"Partially connected routing opens the save check");
    auto* anyway=alert()->getButton("Save Anyway");
    expect(anyway!=nullptr,"An optional routing warning can be accepted");
    anyway->triggerClick();
    waitFor([]{return visiblePresetWindow()!=nullptr;},"First save opens the shared preset metadata form");
    auto* window=visiblePresetWindow();
    auto& name=presetWindowControl<TextEditor>(*window,"Name");
    expect(name.isShowing() && !presetWindowControl<TextEditor>(*window,"Search presets").isShowing(),
           "Save opens the metadata form directly");
    const auto original=folder.getChildFile("Application Draft.vspst");
    name.setText("Application Draft",false);
    presetWindowControl<Button>(*window,"Cancel").onClick();
    expect(trigger.isEnabled() && !visiblePresetWindow() && !original.exists(),"Canceling first save leaves the draft in Application Mode");

    restore("Draft Source",true,false);
    menuClick(save);
    window=visiblePresetWindow();
    expect(window!=nullptr,"Retry opens the metadata form");
    presetWindowControl<TextEditor>(*window,"Name").setText("Application Draft",false);
    presetWindowControl<TextEditor>(*window,"Author").setText("RigLoom QA",false);
    presetWindowControl<Button>(*window,"Save").onClick();
    expect(trigger.isEnabled() && !visiblePresetWindow() && original.existsAsFile(),"Save the first preset without entering Edit Mode");
    const auto first=readChain(original);
    expect(first.contains("Draft Source"),"The new file contains the live graph");
    auto metadata=PresetLibrary::metadataForFile(original,folder);
    expect(metadata.author=="RigLoom QA" && metadata.kind==(instrument?PresetLibrary::Kind::instrument:PresetLibrary::Kind::effect),
           "The first save keeps metadata and the hosted plugin type");

    restore("Updated Source",true,false,original,revision(first));
    expect(editor->keyPressed(KeyPress('S',ModifierKeys::ctrlModifier,0)),"Ctrl+S invokes native Save");
    const auto updated=readChain(original);
    expect(updated.contains("Updated Source") && PresetLibrary::metadataForFile(original,folder)==metadata,
           "Save replaces the chain while preserving preset metadata");

    const auto verifyToolbar=[&](int width) {
        editor->setSize(width,325);
        const auto saveBounds=editor->getLocalArea(&trigger,trigger.getLocalBounds());
        auto& presets=button("Preset Library");
        const auto presetsBounds=editor->getLocalArea(&presets,presets.getLocalBounds());
        const int actualWidth=editor->getWidth();
        const int expectedGap=actualWidth>=821 && actualWidth<=1280 ? 4 : 7;
        expect(presetsBounds.getHeight()==32 && saveBounds.getHeight()==32 && presetsBounds.getY()==saveBounds.getY()
               && saveBounds.getX()-presetsBounds.getRight()==expectedGap && saveBounds.getRight()<=actualWidth,
               "Presets and Save match the Edit Mode toolbar height, alignment and gap");
    };
    const auto capture=[&](const String& theme,int width) {
        expect(appearance.replaceWithText(theme),"Change the isolated palette");
        const auto palettes=JSON::parse(String::fromUTF8(BinaryData::theme_json,BinaryData::theme_jsonSize));
        const auto colours=palettes[Identifier(theme)];
        const auto expected=Colour::fromString("ff"+colours["panel"].toString().substring(1));
        waitFor([&]{return editor->createComponentSnapshot({1,1,1,1}).getPixelAt(0,0)==expected;},"Apply the palette to native chrome");
        const auto buttonInk=colours[colours.hasProperty("buttonActive")?"buttonActive":"accent"].toString();
        expect(trigger.findColour(TextButton::buttonColourId)==Colour::fromString("ff"+buttonInk.substring(1)),
               "Use the current accent on the native Save button");
        verifyToolbar(width);
        trigger.onClick();
        expect(save.isShowing(),"The save menu opens beneath the toolbar");
        const auto clip=Rectangle<int>(0,0,editor->getWidth(),116);
        const auto image=editor->createComponentSnapshot(clip);
        MemoryOutputStream png;
        const auto previewName="save-menu-"+theme+(width<400?"-compact":"")+".png";
        expect(PNGImageFormat().writeImageToStream(image,png)
            && work.getChildFile(previewName).replaceWithData(png.getData(),png.getDataSize()),
            "Capture the application save menu");
    };
    capture("dark",480);
    for (int width:{820,821,1280,1281}) verifyToolbar(width);
    capture("graphite",480);
    capture("graphite",310);

    trigger.grabKeyboardFocus();
    auto* peer=editor->getPeer();
    expect(peer->handleKeyPress(KeyPress(KeyPress::returnKey)) && save.hasKeyboardFocus(false),
           "Enter opens Save and focuses the first action");
    expect(peer->handleKeyPress(KeyPress(KeyPress::downKey)) && saveAs.hasKeyboardFocus(false),
           "Down moves to Save As");
    expect(peer->handleKeyPress(KeyPress(KeyPress::escapeKey)) && !save.isShowing() && trigger.hasKeyboardFocus(false),
           "Escape closes the save menu and returns focus");

    const auto external=updated.replace("Updated Source","External Source");
    expect(PresetLibrary::replaceChain(original,external,revision(updated)).wasOk(),"Simulate a competing chain write");
    expect(editor->keyPressed(KeyPress('S',ModifierKeys::ctrlModifier,0)),"Retry Save after a competing edit");
    const auto* notice=dynamic_cast<Label*>(findNamedComponent(*editor,"Save status"));
    expect(readChain(original)==external && notice && notice->getText().contains("changed elsewhere"),
           "A concurrent chain edit is preserved and the save conflict is visible");

    std::cout<<"PASS: Application Mode save menu, routing checks, first save, overwrite, keyboard navigation and revision conflict."<<std::endl;
}

void verifyPresetSwitchSafety(const File& work) {
    const auto folder=work.getChildFile("switch-presets");
    expect(folder.createDirectory().wasOk(),"Create an isolated preset directory");
    const auto preference=rigLoomDataFolder().getChildFile("preset-directory.txt");
    expect(preference.getParentDirectory().createDirectory().wasOk() && preference.replaceWithText(folder.getFullPathName()),
           "Use the isolated preset directory");
    const auto original=folder.getChildFile("Original.vspst");
    const auto target=folder.getChildFile("Destination.vspst");
    const auto invalid=folder.getChildFile("Incompatible.vspst");
    const String baseline(R"(<VSPST version="1" name="Original"/>)");
    const PresetLibrary::Metadata info{"Original", "QA", "Preset author", PresetLibrary::Kind::effect,
                                       "Long release.\nFor the outro.", 4, {"Outro", "Sustain"}};
    expect(PresetLibrary::writeNew(original,baseline,{},&info).wasOk(),"Write current preset fixture");
    expect(PresetLibrary::writeNew(target,R"(<VSPST version="1"/>)",{}).wasOk(),"Write target preset fixture");
    expect(PresetLibrary::writeNew(invalid,R"(<VSPST version="99"/>)",{}).wasOk(),"Write an incompatible target fixture");

    auto readChain=[](const File& file){
        ZipFile archive(file);
        const auto* entry=archive.getEntry("chain.xml");
        expect(entry!=nullptr,"The preset has a chain entry");
        std::unique_ptr<InputStream> stream(archive.createStreamForEntry(*entry));
        expect(stream!=nullptr,"Read the saved chain");
        return stream->readEntireStreamAsString();
    };
    auto revision=[](const String& xml){ return PresetLibrary::chainRevision(xml.toRawUTF8(),xml.getNumBytesAsUTF8()); };
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    processor->prepareToPlay(48000,128);
    auto restoreDraft=[&](const String& name,const String& sourceRevision){
        Chain chain;
        auto model=chain.patch();
        model.getDynamicObject()->setProperty("mods",Array<var>{object({{"id","draft"},{"kind","gain"},{"name",name},{"gainDb",-7.}})});
        model.getDynamicObject()->setProperty("links",parse(R"([{"from":"IN","to":"draft"},{"from":"draft","to":"OUT"}])"));
        chain.editPatch(model);
        auto project=chain.snapshot("Original");
        project->setAttribute("bridgeSource",original.getFullPathName());
        if(sourceRevision.isNotEmpty())project->setAttribute("bridgeSourceRevision",sourceRevision);
        project->setAttribute("rigLoomPresetEdited",true);
        auto xml=project->toString();
        processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    };
    auto state=[&]{
        MemoryBlock bytes;
        processor->getStateInformation(bytes);
        auto project=parseXML(bytes.toString());
        expect(project!=nullptr,"Read DAW project state");
        return project;
    };
    auto expectDraft=[&](const String& label){
        const auto doc=state();
        expect(doc->getBoolAttribute("rigLoomPresetEdited") && doc->toString().contains(label),"The draft is still unsaved and present");
    };
    restoreDraft("First draft",revision(baseline));
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    editor->addToDesktop(0);
    editor->setVisible(true);
    auto browser=[&]() -> PresetBrowser& {
        if (!visiblePresetWindow()) openApplicationPresets(*editor);
        auto* window=visiblePresetWindow();
        auto* content=window?dynamic_cast<PresetBrowser*>(window->getContentComponent()):nullptr;
        expect(content!=nullptr,"Open the DAW Presets window");
        return *content;
    };
    auto button=[&](const char* title) -> Button& {
        auto* action=dynamic_cast<Button*>(findNamedComponent(browser(),String::fromUTF8(title)));
        expect(action && action->isShowing(),"Show the expected Preset action");
        return *action;
    };
    auto press=[&](const char* title){
        auto& action=button(title);
        expect(action.isEnabled(),"Enable the available Preset action");
        action.onClick();
    };
    auto expectTarget=[&]{
        const auto doc=state();
        expect(!visiblePresetWindow() && doc->getStringAttribute("bridgeSource")==target.getFullPathName() &&
               !doc->getBoolAttribute("rigLoomPresetEdited"),"The target loaded and the Presets window closed");
    };

    browser().onEditContent(target);
    auto& review=browser();
    const auto capture=review.createComponentSnapshot(review.getLocalBounds());
    auto screenshot=work.getChildFile("preset-switch-review.png").createOutputStream();
    expect(screenshot && PNGImageFormat().writeImageToStream(capture,*screenshot),"Capture the switch review offscreen");
    press(u8"Cancel");
    expectDraft("First draft");
    expect(readChain(original)==baseline,"Cancel leaves the original file intact");
    press(u8"New");
    expect(button(u8"Discard").isEnabled(),"Starting a new preset offers to protect the current edits");
    press(u8"Cancel");
    expectDraft("First draft");
    browser().onLoad(invalid);
    press(u8"Discard");
    expect(visiblePresetWindow()!=nullptr,"Keep Presets open when the target cannot load");
    expectDraft("First draft");
    expect(readChain(original)==baseline,"An invalid target does not alter the current file");

    browser().onLoad(target);
    press(u8"Save");
    expectTarget();
    const auto firstSave=readChain(original);
    expect(firstSave.contains("First draft") && PresetLibrary::metadataForFile(original,folder).comments==info.comments,
           "Save writes the draft and preserves preset comments before switching");

    restoreDraft("Second draft",revision(firstSave));
    browser().onLoad(target);
    const String external(R"(<VSPST version="1" name="Other instance"/>)");
    expect(PresetLibrary::replaceChain(original,external,revision(firstSave)).wasOk(),"A second writer updates the original");
    press(u8"Save");
    expectDraft("Second draft");
    expect(readChain(original)==external && button(u8"Save As").isEnabled(),"A conflicting Save leaves both versions available");
    press(u8"Save As");
    press(u8"Cancel");
    expect(button(u8"Discard").isShowing(),"Cancel Save As returns to the switch review");
    press(u8"Save As");
    auto* name=findPresetControl<TextEditor>(browser(),"Name");
    expect(readChain(original)==external && name && name->isShowing(),"Save As uses the native Preset form");
    name->setText("Recovered draft",false);
    press(u8"Save");
    expectTarget();
    const auto copy=folder.getChildFile("Recovered draft.vspst");
    const auto copiedInfo=PresetLibrary::metadataForFile(copy,folder);
    expect(readChain(copy).contains("Second draft") && readChain(original)==external &&
           copiedInfo.author==info.author && copiedInfo.comments==info.comments && copiedInfo.rating==info.rating
           && copiedInfo.tags==info.tags,"Save As preserves a draft and its metadata independently");

    restoreDraft("Legacy draft",{});
    browser().onLoad(target);
    expect(!button(u8"Save").isEnabled(),"A legacy project without a source revision can use Save As");
    press(u8"Discard");
    expectTarget();
    expect(readChain(original)==external,"Discard does not overwrite the original");
    std::cout<<"PASS: DAW preset switch Save, Save As, Discard, Cancel, stale source and invalid target.\n";
}

void verifyPresetWindow(AudioProcessor& processor,AudioProcessorEditor& editor,const File& work) {
    const auto waitFor=[](auto&& condition,const String& message){
        const auto deadline=Time::getMillisecondCounterHiRes()+4000.;
        while(!condition() && Time::getMillisecondCounterHiRes()<deadline)dispatchEditorTestFrame();
        expect(condition(),message);
    };
    const auto original=editor.getLocalBounds();
    MemoryBlock project;processor.getStateInformation(project);
    const auto preferences=rigLoomDataFolder().getChildFile("preset-layout.json");
    expect(preferences.replaceWithText(R"({"width":1000,"height":680})"),"Start with window preferences saved before position support");
    openApplicationPresets(editor);
    auto* window=visiblePresetWindow();
    expect(window && window->isOnDesktop() && !window->getParentComponent() && editor.isShowing(),"Preset Library has its own native window");
    const auto hwnd=static_cast<HWND>(window->getWindowHandle());
    expect(GetWindow(hwnd,GW_OWNER)==GetAncestor(static_cast<HWND>(editor.getWindowHandle()),GA_ROOT),
           "Preset Library is owned by its host editor");
    const auto initial=window->getLocalBounds();
    auto* browser=dynamic_cast<PresetBrowser*>(window->getContentComponent());
    expect(browser!=nullptr,"Independent window contains the preset library");
    auto* rows=dynamic_cast<ListBox*>(findNamedComponent(*browser,"Presets"));
    expect(rows!=nullptr,"Independent window has a preset table");
    auto& search=presetWindowControl<TextEditor>(*window,"Search presets");
    auto& type=presetWindowControl<ComboBox>(*window,"Filter by preset type");
    auto& category=presetWindowControl<ComboBox>(*window,"Filter by preset category");
    auto& rating=presetWindowControl<ComboBox>(*window,"Filter by preset rating");
    auto& tags=presetWindowControl<ComboBox>(*window,"Filter by preset tag");
    waitFor([&]{return rows->getModel()->getNumRows()==26;},"Library lists the fixture presets");
    expect(search.getText().isEmpty() && type.getSelectedItemIndex()==0 && category.getSelectedItemIndex()==0,
           "A layout saved before filter support opens with the standard filters");
    const auto initialPosition=window->getBounds().getPosition();
    waitFor([&]{
        const auto layout=JSON::parse(preferences);
        return layout["x"].isInt() && layout["y"].isInt() && (int)layout["x"]==initialPosition.x && (int)layout["y"]==initialPosition.y
            && (int)layout["width"]==1000 && (int)layout["height"]==680;
    },"A preferences file without coordinates records the first position and keeps the saved size");
    const auto& displays=Desktop::getInstance().getDisplays();
    const auto* display=displays.getDisplayForRect(editor.getScreenBounds());
    expect(display!=nullptr,"The private test desktop has a display");
    if(display->userArea.getWidth()>=1060 && display->userArea.getHeight()>=750)
        expect(initial.getWidth()==1000 && initial.getHeight()==680 && rows->getNumRowsOnScreen()>=15,"Default window shows at least 15 preset rows");
    expect(findNamedComponent(*browser,String::fromUTF8(u8"Open File"))!=nullptr,"File loading is available inside the preset window");
    auto* header=dynamic_cast<TableHeaderComponent*>(rows->getHeaderComponent());
    expect(header && header->getNumColumns(true)==5 && header->getColumnName(5)=="Rating","The native table includes the Rating column");
    const auto gesture=[&](int column,int delta){
        const auto cell=header->getColumnPosition(header->getIndexOfColumnId(column,true));
        const auto start=Point<float>((float)(delta==0?cell.getCentreX():cell.getRight()-2),cell.getCentreY());
        const auto end=start.translated((float)delta,0.f);
        const auto time=Time::getCurrentTime();
        const auto source=Desktop::getInstance().getMainMouseSource();
        const auto event=[&](Point<float> at,int modifiers,bool dragged){
            return MouseEvent(source,at,ModifierKeys(modifiers),0.f,0.f,0.f,0.f,0.f,header,header,time,start,time,1,dragged);
        };
        // Deliver JUCE component events without moving the system pointer.
        header->mouseMove(event(start,0,false));
        header->mouseDown(event(start,ModifierKeys::leftButtonModifier,false));
        if(delta!=0)header->mouseDrag(event(end,ModifierKeys::leftButtonModifier,true));
        header->mouseUp(event(end,0,delta!=0));
    };
    auto& model=*rows->getModel();
    gesture(1,0);
    waitFor([&]{return model.getNameForRow(0).startsWith("Open Plate");},"Clicking Name sorts descending");
    expect(model.getNameForRow(rows->getSelectedRow()).startsWith("Afterimage Keys"),"Selected preset stays selected after sorting");
    gesture(1,0);
    waitFor([&]{return model.getNameForRow(0).startsWith("Afterimage Keys");},"Clicking Name again sorts ascending");

    const auto checkListFocus=[&]{
        const auto frame=rows->getBounds();
        const auto frameColour=[&]{
            return browser->createComponentSnapshot({frame.getCentreX(),frame.getY(),1,1}).getPixelAt(0,0);
        };
        const auto rowFill=[&]{
            Image image(Image::ARGB,rows->getWidth(),rows->getRowHeight(),true,SoftwareImageType{});
            {
                Graphics g(image);
                model.paintListBoxItem(rows->getSelectedRow(),g,image.getWidth(),image.getHeight(),true);
            }
            const int x=8;
            const auto fill=image.getPixelAt(x,4).getAlpha();
            const auto edge=image.getPixelAt(x,1).getAlpha();
            expect(fill>0 && edge<=fill,"The selected preset row has a fill without a stronger stroke along its edge ("
                +String((int)fill)+", "+String((int)edge)+")");
            return fill;
        };
        search.grabKeyboardFocus();
        expect(search.hasKeyboardFocus(false),"Search takes keyboard focus");
        const auto unfocused=frameColour();
        const auto inactiveRowFill=rowFill();
        rows->grabKeyboardFocus();
        expect(rows->hasKeyboardFocus(false) && frameColour()==unfocused,"Keyboard focus does not outline the preset table");
        expect(rowFill()>inactiveRowFill,"The selected row fill still distinguishes keyboard focus");
        const auto selected=rows->getSelectedRow();
        expect(rows->keyPressed(KeyPress(KeyPress::downKey)) && rows->getSelectedRow()==selected+1,
               "The preset table still navigates with the keyboard");
        rows->selectRow(selected,true);
    };
    const auto previewDir=SystemStats::getEnvironmentVariable("RIGLOOM_PRESET_WINDOW_PREVIEW_DIR",{});
    const auto capture=[&](const char* name) {
        if(previewDir.isEmpty())return;
        MemoryOutputStream png;
        expect(PNGImageFormat().writeImageToStream(window->createComponentSnapshot(window->getLocalBounds()),png)
               && File(previewDir).getChildFile(name).replaceWithData(png.getData(),png.getDataSize()),"Capture the independent Presets window");
    };
    const auto checkControlFocus=[&](Component& control,Component& other){
        const Rectangle<int> sample(7,0,1,6);
        other.grabKeyboardFocus();
        const auto normal=control.createComponentSnapshot(sample).getPixelAt(0,5);
        control.grabKeyboardFocus();
        const auto focused=control.createComponentSnapshot(sample);
        const auto title=control.getTitle();
        expect(control.hasKeyboardFocus(true) && focused.getPixelAt(0,5)!=normal,title+" takes focus and changes its fill");
        for(int y=0;y<3;++y)
            expect(focused.getPixelAt(0,y).getSaturation()<.23f,title+" has a neutral edge when focused");
    };
    const auto checkPresetFocus=[&](const char* formPreview){
        checkControlFocus(search,*rows);
        if(type.isShowing())checkControlFocus(type,*rows);
        checkControlFocus(presetWindowControl<Button>(*window,"New"),*rows);
        browser->openNewPresetForm({});
        auto& cancel=presetWindowControl<Button>(*window,"Cancel");
        checkControlFocus(presetWindowControl<TextEditor>(*window,"Name"),cancel);
        checkControlFocus(presetWindowControl<Button>(*window,"Rate 3 stars"),cancel);
        presetWindowControl<TextEditor>(*window,"Name").grabKeyboardFocus();
        capture(formPreview);
        browser->opened();
    };
    checkListFocus();
    capture("presets-columns-dark.png");
    checkPresetFocus("presets-form-focus-dark.png");
    RigLoomAppearance appearance;
    const auto previous=appearance.current();
    const auto corner=[&]{return browser->createComponentSnapshot({0,0,1,1}).getPixelAt(0,0);};
    const auto dark=corner();
    expect(appearance.save("graphite").wasOk(),"Use Graphic Realism in the private test profile");
    waitFor([&]{return corner()!=dark;},"An open preset window follows theme changes");
    checkListFocus();
    capture("presets-columns-graphite.png");
    checkPresetFocus("presets-form-focus-graphite.png");
    expect(appearance.save(previous).wasOk(),"Restore the original test palette");

    for(int column=1;column<=5;++column){
        const int width=header->getColumnWidth(column);
        gesture(column,12);
        expect(header->getColumnWidth(column)==width+12,"Dragging the "+header->getColumnName(column)+" separator adjusts its column");
        dispatchEditorTestFrame();
    }
    gesture(1,220);
    waitFor([&]{return rows->getHorizontalScrollBar().isVisible() && header->getWidth()>=header->getTotalWidth();},
            "Wider columns expose a horizontal scrollbar and expand the header");
    rows->getViewport()->setViewPosition(header->getTotalWidth(),0);
    expect(header->getX()==-rows->getViewport()->getViewPositionX() && header->getX()<0,"Headers and rows scroll together");
    gesture(4,0);
    waitFor([&]{return header->getSortColumnId()==4 && model.getNameForRow(1).contains("RigLoom QA");},"The Author header is sortable after scrolling");
    const int customNameWidth=header->getColumnWidth(1);

    PostMessageW(hwnd,WM_SYSCOMMAND,SC_MAXIMIZE,0);
    waitFor([&]{return IsZoomed(hwnd);},"Presets maximizes through its native caption");
    PostMessageW(hwnd,WM_SYSCOMMAND,SC_RESTORE,0);
    waitFor([&]{return !IsZoomed(hwnd);},"Presets restores its regular window size");
    const Point<int> resized{jmin(initial.getWidth(),780),jmin(initial.getHeight(),520)};
    window->setSize(resized.x,resized.y);
    expect(window->getLocalBounds().getBottomRight()==resized && editor.getLocalBounds()==original,"Resizing Presets leaves the DAW editor at its own size");
    capture("presets-compact.png");
    waitFor([&]{
        const auto layout=JSON::parse(preferences);
        return (int)layout["width"]==resized.x && (int)layout["height"]==resized.y
            && (int)layout["sortColumn"]==4 && (int)layout["columnWidths"][0]==customNameWidth;
    },"Preset layout is saved while the window remains open");

    const auto frame=window->getPeer()->getFrameSizeIfPresent();
    const auto client=frame?frame->subtractedFrom(display->userArea):display->userArea;
    const auto beforeMove=window->getBounds();
    auto target=beforeMove.withPosition(client.getPosition().translated(24,24)).constrainedWithin(client);
    if(target==beforeMove)target=beforeMove.withPosition(client.getBottomRight()-resized).constrainedWithin(client);
    const auto outer=frame?frame->addedTo(target):target;
    const auto physical=displays.logicalToPhysical(outer.getPosition(),display);
    expect(SetWindowPos(hwnd,nullptr,physical.x,physical.y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE),"Move the native caption window in the private desktop");
    waitFor([&]{return window->getBounds().getPosition()!=beforeMove.getPosition();},"The native move updates the Presets position");
    const auto position=window->getBounds().getPosition();
    waitFor([&]{
        const auto layout=JSON::parse(preferences);
        return (int)layout["x"]==position.x && (int)layout["y"]==position.y;
    },"Moving Presets without resizing saves the new position");

    const int selectedRow=21;
    const auto selectedName=model.getNameForRow(selectedRow);
    const auto selectedPath=File(model.getTooltipForRow(selectedRow).fromLastOccurrenceOf("\n",false,false))
        .getRelativePathFrom(work.getChildFile("presets"));
    const Point<int> scroll{23,rows->getRowHeight()*4+9};
    rows->selectRow(selectedRow,true);
    rows->getViewport()->setViewPosition(scroll);
    expect(rows->getViewport()->getViewPosition()==scroll,"Both scroll bars can move independently of the selected preset");
    waitFor([&]{
        const auto browse=JSON::parse(preferences)["browsePosition"];
        return browse["selected"].toString()==selectedPath && (int)browse["scrollX"]==scroll.x && (int)browse["scrollY"]==scroll.y;
    },"Selection and scroll position save while the Presets window is open");
    PostMessageW(hwnd,WM_CLOSE,0,0);
    waitFor([]{return !visiblePresetWindow();},"The native close button dismisses the scrolled Presets window");
    openApplicationPresets(editor);
    expect(visiblePresetWindow()==window && model.getNameForRow(rows->getSelectedRow())==selectedName
           && rows->getViewport()->getViewPosition()==scroll,"Reopening Presets restores the selection and both scroll offsets");

    const String query("  haLo  ");
    search.setText(query,true);
    type.setText("Instrument",sendNotificationSync);
    category.setText("Keys",sendNotificationSync);
    rating.setSelectedId(6,sendNotificationSync);
    tags.setText("Bright",sendNotificationSync);
    expect(model.getNumRows()==1 && model.getNameForRow(0).startsWith("Halo Strings"),"Search and all four facets narrow the table");
    waitFor([&]{
        const auto layout=JSON::parse(preferences);
        return layout["search"].toString()==query && (int)layout["typeFilter"]==type.getSelectedId() && layout["categoryFilter"].toString()=="Keys"
            && (int)layout["ratingFilter"]==6 && layout["tagFilter"].toString()=="Bright";
    },"Filter edits save while Presets remains open");

    PostMessageW(static_cast<HWND>(window->getWindowHandle()),WM_CLOSE,0,0);
    waitFor([]{return !visiblePresetWindow();},"The native close button dismisses Presets");
    expect(editor.getLocalBounds()==original,"Closing Presets leaves the DAW editor at its own size");
    openApplicationPresets(editor);
    expect(visiblePresetWindow()==window && window->getLocalBounds().getBottomRight()==resized,"Reopening reuses the selected window size");
    expect(window->getBounds().getPosition()==position,"Reopening Presets restores its last position");
    expect(header->getColumnWidth(1)==customNameWidth && header->getSortColumnId()==4,"Custom widths and sort survive reopening Presets");
    expect(search.getText()==query && type.getText()=="Instrument" && category.getText()=="Keys" && rating.getSelectedId()==6
           && tags.getText()=="Bright" && model.getNumRows()==1,"Reopening Presets restores the search and all four facets");
    browser->onLoad(work.getChildFile("missing.vspst"));
    expect(visiblePresetWindow()==window,"A failed file load keeps Presets open");
    browser->onLoad(work.getChildFile("presets/library-01.vspst"));
    expect(!visiblePresetWindow(),"A successful load closes Presets");
    MemoryBlock loaded;processor.getStateInformation(loaded);
    expect(loaded.toString().contains("library-01.vspst"),"DAW loaded the selected library file");

    expect(preferences.replaceWithText(R"({"width":780,"height":520,"columnWidths":[163,82,76,103]})"),
           "Seed a valid layout with the previous minimum widths for Type and Category");
    openApplicationPresets(editor);
    expect(visiblePresetWindow()==window && header->getColumnWidth(1)==163 && header->getColumnWidth(4)==103 && header->getColumnWidth(5)>0,
           "Restoring legacy widths preserves Name and Author and adds a Rating width");
    const SharedResourcePointer<PanelFonts> fonts;
    const auto fitsLabel=[&](int column,const String& label,float size){
        return GlyphArrangement::getStringWidthInt(fonts->font(size),label)<=header->getColumnWidth(column)-20;
    };
    expect(fitsLabel(2,"Unspecified",12) && fitsLabel(3,"Uncategorized",13),
           "Legacy Type and Category widths are widened enough to show the full status labels");
    browser->onClose();
    processor.setStateInformation(project.getData(),(int)project.getSize());
    std::cout<<"PASS: Native Presets ownership, table, themes, size and position, caption close and file loading.\n";
}

TableHeaderComponent& presetWindowHeader(PresetBrowserWindow& window) {
    auto* rows=dynamic_cast<ListBox*>(findNamedComponent(*window.getContentComponent(),"Presets"));
    auto* header=rows?dynamic_cast<TableHeaderComponent*>(rows->getHeaderComponent()):nullptr;
    expect(header!=nullptr,"Preset layout has a table header");
    return *header;
}

void expectSavedPresetLayout(PresetBrowserWindow& window,const var& wanted,int rowsInsertedAbove=0) {
    auto& header=presetWindowHeader(window);
    expect(header.getSortColumnId()==(int)wanted["sortColumn"] && header.isSortedForwards()==(bool)wanted["ascending"],
           "Restore the edited preset sort");
    for(int i=0;i<5;++i)
        expect(header.getColumnWidth(i+1)==(int)wanted["columnWidths"][i],"Restore each edited preset column width");
    expect(window.isFullScreen()==(bool)wanted["maximised"],"Restore the maximised Presets state");
    if(window.isFullScreen())window.setFullScreen(false);
    expect(window.getWidth()==(int)wanted["width"] && window.getHeight()==(int)wanted["height"],
           "Restore the regular Presets size");
    expect(window.getX()==(int)wanted["x"] && window.getY()==(int)wanted["y"],"Restore the regular Presets position");
    if((bool)wanted["maximised"])window.setFullScreen(true);

    auto& search=presetWindowControl<TextEditor>(window,"Search presets");
    auto& type=presetWindowControl<ComboBox>(window,"Filter by preset type");
    auto& category=presetWindowControl<ComboBox>(window,"Filter by preset category");
    auto& rows=presetWindowControl<ListBox>(window,"Presets");
    auto& model=*rows.getModel();
    const auto deadline=Time::getMillisecondCounterHiRes()+4000.;
    while(category.getText()!=wanted["category"].toString() && Time::getMillisecondCounterHiRes()<deadline)dispatchEditorTestFrame();
    expect(search.getText()==wanted["search"].toString() && type.getText()=="Effect" && category.getText()==wanted["category"].toString(),
           "Restore the search, type and category after the preset index becomes available");
    expect(model.getNumRows()==(int)wanted["matches"]+rowsInsertedAbove,"Restored filters show the expected results");
    const auto scroll=rows.getViewport()->getViewPosition();
    expect(model.getNameForRow(rows.getSelectedRow())==wanted["selectedName"].toString(),"Restore the selection by file identity");
    expect(model.getNameForRow(scroll.y/rows.getRowHeight())==wanted["topName"].toString()
           && scroll.x==(int)wanted["scrollX"] && scroll.y==(int)wanted["scrollY"]+rowsInsertedAbove*rows.getRowHeight(),
           "Restore the same top preset and both scroll offsets after relaunching");
}

void verifyPresetLayoutAcrossEditors(AudioProcessor& processor,std::unique_ptr<AudioProcessorEditor>& editor,const File& work) {
    openApplicationPresets(*editor);
    auto* window=visiblePresetWindow();
    expect(window!=nullptr,"Open Presets to write layout preferences");
    auto& header=presetWindowHeader(*window);
    header.setSortColumnId(2,false);
    const auto* limits=window->getConstrainer();
    const auto* display=Desktop::getInstance().getDisplays().getDisplayForRect(window->getScreenBounds());
    expect(display!=nullptr,"Choose a position on the test display");
    const auto area=display->userArea;
    const int widths[]{jmax(451,area.getWidth()+80),142,237,193,122};
    for(int i=0;i<5;++i)header.setColumnWidth(i+1,widths[i]);
    window->setBounds(area.withSizeKeepingCentre(jmin(824,limits->getMaximumWidth()),jmin(552,limits->getMaximumHeight())));
    const auto size=window->getLocalBounds().getBottomRight();
    const auto position=window->getBounds().getPosition();
    window->setFullScreen(true);
    const auto query=String::fromUTF8(u8"  颗粒  "), categoryName=String::fromUTF8(u8"Strings 采样");
    presetWindowControl<TextEditor>(*window,"Search presets").setText(query,true);
    presetWindowControl<ComboBox>(*window,"Filter by preset type").setText("Effect",sendNotificationSync);
    presetWindowControl<ComboBox>(*window,"Filter by preset category").setText(categoryName,sendNotificationSync);
    auto& rows=presetWindowControl<ListBox>(*window,"Presets");
    auto& model=*rows.getModel();
    const int extraPresets=jmax(32,area.getHeight()/rows.getRowHeight()+20);
    for(int i=1;i<=extraPresets;++i){
        const auto path=work.getChildFile("presets/take-"+String(i)+".vspst");
        const PresetLibrary::Metadata metadata{"Grain Take "+String(i),categoryName,query.trim(),PresetLibrary::Kind::effect};
        expect(PresetLibrary::writeNew(path,R"(<VSPST version="1" name="Browsing QA"/>)",{},&metadata).wasOk(),
               "Make the filtered fixture list scrollable in the maximised window");
    }
    const auto deadline=Time::getMillisecondCounterHiRes()+4000.;
    while(model.getNumRows()!=extraPresets+1 && Time::getMillisecondCounterHiRes()<deadline)dispatchEditorTestFrame();
    expect(model.getNumRows()==extraPresets+1,"Index the long filtered fixture list");
    rows.selectRow(extraPresets-1,true);
    const Point<int> scroll{24,rows.getRowHeight()*7+11};
    rows.getViewport()->setViewPosition(scroll);
    expect(rows.getViewport()->getViewPosition()==scroll,"Place the viewport independently of the selected row before editor close");
    Array<var> columns;
    for(const auto width:widths)columns.add(width);
    const auto expected=object({{"sortColumn",2},{"ascending",false},{"columnWidths",columns},
                                {"width",size.x},{"height",size.y},{"x",position.x},{"y",position.y},{"maximised",true},
                                {"search",query},{"category",categoryName},{"matches",extraPresets+1},
                                {"selectedName",model.getNameForRow(rows.getSelectedRow())},{"topName",model.getNameForRow(scroll.y/rows.getRowHeight())},
                                {"scrollX",scroll.x},{"scrollY",scroll.y}});

    // Close the plug-in editor while Presets is still open, before its debounce timer runs.
    editor.reset();
    expect(visiblePresetWindow()==nullptr,"Closing the plug-in removes the Presets window");
    editor.reset(processor.createEditor());
    editor->addToDesktop(0);
    editor->setTopLeftPosition(area.getPosition().translated(40,50));
    editor->setVisible(true);
    openApplicationPresets(*editor);
    window=visiblePresetWindow();
    expect(window!=nullptr,"Open Presets in the recreated plug-in editor");
    expectSavedPresetLayout(*window,expected);
    const auto preferences=rigLoomDataFolder().getChildFile("preset-layout.json");
    expect(preferences.copyFileTo(work.getChildFile("saved-preset-layout.json")),"Keep the settings written by the closing editor for the next host process");
    presetWindowControl<TextEditor>(*window,"Search presets").setText({},true);
    presetWindowControl<ComboBox>(*window,"Filter by preset type").setSelectedItemIndex(0,sendNotificationAsync);
    presetWindowControl<ComboBox>(*window,"Filter by preset category").setSelectedItemIndex(0,sendNotificationAsync);
    dynamic_cast<PresetBrowser&>(*window->getContentComponent()).onClose();
    const auto cleared=JSON::parse(preferences);
    expect(cleared["search"].toString().isEmpty() && (int)cleared["typeFilter"]==1 && !cleared.hasProperty("categoryFilter"),
           "Clearing the filters saves the unfiltered state for the Edit Mode picker");
    expect(work.getChildFile("expected-preset-layout.json").replaceWithText(JSON::toString(expected)), "Record expected layout for the next host process");
}

void verifyPresetLayoutAfterRestart(const File& work) {
    const auto expected=JSON::parse(work.getChildFile("expected-preset-layout.json"));
    expect(expected.isObject(),"Read the requested layout from the preceding host process");
    const String project("<VSPST version=\"1\" name=\"Preset layout restart\"/>");
    const PresetLibrary::Metadata earlierCategory{"Inserted category","Ambient","",PresetLibrary::Kind::effect};
    expect(PresetLibrary::writeNew(work.getChildFile("presets/new-category.vspst"),project,{},&earlierCategory).wasOk(),
           "Insert a category before the saved one in the drop-down order");
    const PresetLibrary::Metadata earlierPreset{"Grain A",expected["category"].toString(),expected["search"].toString().trim(),PresetLibrary::Kind::effect};
    expect(PresetLibrary::writeNew(work.getChildFile("presets/earlier-preset.vspst"),project,{},&earlierPreset).wasOk(),
           "Insert a matching preset above the saved browsing position");
    expect(PresetLibrary::writeNew(work.getChildFile("presets/uncategorized.vspst"),project,{}).wasOk(),
           "Add a preset without type or category metadata");
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    processor->setStateInformation(project.toRawUTF8(),(int)project.getNumBytesAsUTF8());
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    editor->addToDesktop(0);
    editor->setVisible(true);
    openApplicationPresets(*editor);
    auto* window=visiblePresetWindow();
    expect(window!=nullptr,"Open Presets in a fresh host process");
    expectSavedPresetLayout(*window,expected,1);

    const auto preferences=rigLoomDataFolder().getChildFile("preset-layout.json");
    auto external=JSON::parse(preferences);
    expect(external.isObject(),"Read saved Presets preferences");
    const int externalX=(int)expected["x"]+37, externalY=(int)expected["y"]-47;
    external.getDynamicObject()->setProperty("sortColumn",3);
    external.getDynamicObject()->setProperty("ascending",true);
    external.getDynamicObject()->setProperty("x",externalX);
    external.getDynamicObject()->setProperty("y",externalY);
    external.getDynamicObject()->setProperty("search","Afterimage");
    external.getDynamicObject()->setProperty("typeFilter",3);
    external.getDynamicObject()->setProperty("categoryFilter","Keys");
    external.getDynamicObject()->setProperty("browsePosition",object({{"folder",work.getChildFile("presets").getFullPathName()},
        {"selected","library-01.vspst"},{"top",""},{"scrollX",0},{"scrollY",0}}));
    expect(preferences.replaceWithText(JSON::toString(external)),"Simulate layout, filters and browsing changes in another open host");
    window->setFullScreen(false);
    window->setSize((int)expected["width"]-16,(int)expected["height"]-16);
    dynamic_cast<PresetBrowser&>(*window->getContentComponent()).onClose();
    const auto merged=JSON::parse(preferences);
    expect((int)merged["sortColumn"]==3 && (bool)merged["ascending"] && (int)merged["width"]==(int)expected["width"]-16
           && (int)merged["x"]==externalX && (int)merged["y"]==externalY && merged["search"].toString()=="Afterimage"
           && (int)merged["typeFilter"]==3 && merged["categoryFilter"].toString()=="Keys"
           && merged["browsePosition"]["selected"].toString()=="library-01.vspst",
           "Saving the window size preserves newer layout, filters and browsing position chosen in another instance");

    // Simulate a disconnected monitor using saved coordinates outside the desktop.
    const auto testState=JSON::toString(object({{"width",12000},{"height",12000},{"x",-30000},{"y",-30000},{"sortColumn",99},
                                               {"ascending",false},{"columnWidths",Array<var>{430,-1,200,200}},
                                               {"search",42},{"typeFilter",99},{"categoryFilter",false}}),true);
    expect(preferences.replaceWithText(testState),"Set a missing monitor, oversized window and invalid table settings in the isolated profile");
    openApplicationPresets(*editor);
    window=visiblePresetWindow();
    expect(window && !window->isFullScreen(),"Invalid settings still allow the preset browser to open");
    const auto outerBounds=[](PresetBrowserWindow& presetWindow){
        const auto bounds=presetWindow.getScreenBounds();
        const auto border=presetWindow.getPeer()->getFrameSizeIfPresent();
        return border?border->addedTo(bounds):bounds;
    };
    const auto& displays=Desktop::getInstance().getDisplays();
    const auto* display=displays.getDisplayForRect(editor->getScreenBounds());
    expect(display && display->userArea.contains(outerBounds(*window)),"The oversized offscreen window and its caption fit on the host editor's display");
    auto& header=presetWindowHeader(*window);
    expect(header.getSortColumnId()==1 && header.isSortedForwards() && header.getColumnWidth(2)>=82,
           "Invalid sort and widths fall back to the standard table layout");
    expect(presetWindowControl<TextEditor>(*window,"Search presets").getText().isEmpty()
           && presetWindowControl<ComboBox>(*window,"Filter by preset type").getSelectedItemIndex()==0
           && presetWindowControl<ComboBox>(*window,"Filter by preset category").getSelectedItemIndex()==0,
           "Invalid saved filter values fall back to the standard filters");
    dynamic_cast<PresetBrowser&>(*window->getContentComponent()).onClose();
    auto reopenedSettings=JSON::parse(preferences);
    expect(reopenedSettings.isObject(),"Read the preferences after opening on a smaller display");
    reopenedSettings.getDynamicObject()->removeProperty("browsePosition");
    expect(JSON::toString(reopenedSettings,true)==testState,"Opening on a smaller display keeps the saved size and position");

    const auto rightmost=std::max_element(displays.displays.begin(),displays.displays.end(),[](const auto& a,const auto& b){
        return a.userArea.getRight()<b.userArea.getRight();
    })->userArea;
    const int clippedX=rightmost.getRight()-32;
    const auto missingBrowse=object({{"folder",work.getChildFile("presets").getFullPathName()},{"selected","removed.vspst"},
                                     {"top","removed-anchor.vspst"},{"scrollX",100000},{"scrollY",100000}});
    const auto clipped=object({{"width",720},{"height",480},{"x",clippedX},{"y",rightmost.getCentreY()-100},
                               {"search","Afterimage"},{"typeFilter",3},{"categoryFilter","Removed category"},
                               {"browsePosition",missingBrowse}});
    expect(preferences.replaceWithText(JSON::toString(clipped)),"Set a position partially beyond the current desktop edge");
    openApplicationPresets(*editor);
    window=visiblePresetWindow();
    expect(window!=nullptr,"Open Presets with a partially visible saved rectangle");
    const auto framed=outerBounds(*window);
    const auto* fittedDisplay=displays.getDisplayForRect(framed);
    expect(fittedDisplay && fittedDisplay->userArea.contains(framed) && window->getX()<clippedX,
           "Clamp a partially visible window fully into the display work area");
    auto& search=presetWindowControl<TextEditor>(*window,"Search presets");
    auto& type=presetWindowControl<ComboBox>(*window,"Filter by preset type");
    auto& category=presetWindowControl<ComboBox>(*window,"Filter by preset category");
    expect(search.getText()=="Afterimage" && type.getText()=="Instrument" && category.getSelectedItemIndex()==0,
           "A removed category falls back to all categories while restoring the search and type");
    const auto& fallback=presetWindowControl<ListBox>(*window,"Presets");
    expect(fallback.getViewport()->getViewPosition().isOrigin() && fallback.getSelectedRow()==0
           && fallback.getModel()->getNameForRow(0).startsWith("Afterimage Keys"),
           "Clamp stale scroll offsets and select the visible preset when the saved files are missing");
    search.setText("uncategorized",true);
    type.setText(String::fromUTF8(u8"Unspecified"),sendNotificationSync);
    category.setText(String::fromUTF8(u8"Uncategorized"),sendNotificationSync);
    dynamic_cast<PresetBrowser&>(*window->getContentComponent()).onClose();
    openApplicationPresets(*editor);
    expect(visiblePresetWindow()==window && type.getText()==String::fromUTF8(u8"Unspecified") && category.getText()==String::fromUTF8(u8"Uncategorized")
           && presetWindowControl<ListBox>(*window,"Presets").getModel()->getNumRows()==1,
           "Unspecified type and uncategorized presets survive reopening as distinct filter choices");
    dynamic_cast<PresetBrowser&>(*window->getContentComponent()).onClose();
    expect(work.getChildFile("preset-restart-passed").replaceWithText("ok"),"Record the restart result");
}

void editModeHost(const File& work) {
    const bool historyOnly=work.getChildFile("history-only").existsAsFile();
    const bool graphitePreview=work.getChildFile("graphite-preview").existsAsFile();
    const bool captureGraphiteNative=work.getChildFile("graphite-native-preview").existsAsFile();
    if(captureGraphiteNative)expect(RigLoomAppearance().current()=="graphite","Use the saved Graphite appearance for native capture");
    if(!historyOnly || work.getChildFile("check-window-size").existsAsFile())testHostedWindowSize(work.getChildFile("RigLoom.vst3"));
    TransportProbe transport(work);
    const ScopedValueSetter<bool> instrumentScope(rigLoomInstrument,(bool)JSON::parse(work.getChildFile("fixture.json"))["instrumentHost"]);
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    int graphiteSample=0;
    const auto feedGraphiteSignal=[&]{
        AudioBuffer<float> audio(2,128);MidiBuffer midi;
        for(int i=0;i<audio.getNumSamples();++i){
            const auto t=MathConstants<double>::twoPi*graphiteSample++/48000.;
            audio.setSample(0,i,(float)(.66*std::sin(180*t)));
            audio.setSample(1,i,(float)(.53*std::sin(220*t+.4)));
        }
        processor->processBlock(audio,midi);
    };
    {
        Chain initial;
        if(transport.handle()) {
            auto model=initial.patch();
            model.getDynamicObject()->setProperty("controls",parse(R"([{"id":"transport-trigger","type":"button","buttonMode":"trigger",
                "name":"Transport Trigger","min":0,"max":100,"value":0,"maps":[],"bounds":{"x":20,"y":24,"width":132,"height":88}}])"));
            initial.editPatch(model);
        }
        if(captureGraphiteNative){
            auto model=initial.patch();
            model.getDynamicObject()->setProperty("controls",parse(R"([
                {"id":"level","type":"knob","name":"Blend","min":0,"max":100,"value":65,"maps":[],"bounds":{"x":24,"y":24,"width":168,"height":172}},
                {"id":"trim","type":"slider","orientation":"vertical","name":"Output Trim","min":0,"max":100,"value":45,"maps":[],"bounds":{"x":208,"y":24,"width":168,"height":172}},
                {"id":"enable","type":"button","buttonMode":"toggle","name":"Enable","min":0,"max":100,"value":100,"maps":[],"bounds":{"x":392,"y":24,"width":168,"height":172}},
                {"id":"graphite-vector","type":"vector","vectorMode":"8","name":"Vector-8","showName":true,"min":-100,"max":100,"value":50,"y":35,"maps":[],"bounds":{"x":24,"y":344,"width":168,"height":172}}
            ])"));
            model.getDynamicObject()->setProperty("analyzers",parse(R"([
                {"id":"peak","kind":"peak","name":"Input Peak","showName":true,"source":"IN","bounds":{"x":24,"y":216,"width":250,"height":112}},
                {"id":"scope","kind":"oscilloscope","name":"Input Waveform","showName":true,"source":"IN","bounds":{"x":290,"y":216,"width":270,"height":112}}
            ])"));
            initial.editPatch(model);
        }
        auto doc=initial.snapshot("Portable");
        PanelSnapshots bank;bank.rows.push_back({"qa-take","Warm",{{"level",{"knob",.38,0.}}}});bank.active="qa-take";
        bank.write(*doc,175.);
        const auto file=work.getChildFile("portable.vspst");
        const auto chainXml=doc->toString();
        expect(PresetLibrary::writeNew(file,chainXml,{}).wasOk(),"Create the initial preset used for Save");
        doc->setAttribute("bridgeSource",file.getFullPathName());
        doc->setAttribute("bridgeSourceRevision",PresetLibrary::chainRevision(chainXml.toRawUTF8(),chainXml.getNumBytesAsUTF8()));
        auto xml=doc->toString();processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    }
    processor->prepareToPlay(48000,128);
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    editor->addToDesktop(0,transport.handle());
    editor->setVisible(true);
    if(captureGraphiteNative){
        try {
            auto capture=[&](Component& component,const char* name){
                MemoryOutputStream png;
                expect(PNGImageFormat().writeImageToStream(component.createComponentSnapshot(component.getLocalBounds()),png)
                    && work.getChildFile(name).replaceWithData(png.getData(),png.getDataSize()),"Capture Graphite native UI");
            };
            editor->setSize(680,590);
            const auto* blend=findPresetControl<Slider>(*editor,"Blend");
            const auto* trim=findPresetControl<Slider>(*editor,"Output Trim");
            expect(blend && blend->findColour(Slider::textBoxTextColourId)==Colour(0xffa6e956),"Graphite native knob readout follows the theme arc");
            expect(trim && trim->findColour(Slider::textBoxTextColourId)==Colour(0xffa6e956),"Graphite native fader readout follows the theme fill");
            openApplicationPresets(*editor);
            auto* window=visiblePresetWindow();
            expect(window!=nullptr,"Open Graphite native Presets window");
            auto* rows=dynamic_cast<ListBox*>(findNamedComponent(*window->getContentComponent(),"Presets"));
            expect(rows!=nullptr,"Find the Graphite preset list");
            const auto deadline=Time::getMillisecondCounterHiRes()+4000.;
            while(rows->getModel()->getNumRows()==0 && Time::getMillisecondCounterHiRes()<deadline)dispatchEditorTestFrame();
            expect(rows->getModel()->getNumRows()>0,"Show the seeded Graphite preset library");
            rows->selectRow(0);
            expect(presetWindowControl<Button>(*window,"Load").isEnabled(),"Enable Load for the selected preset");
            const auto signalDeadline=Time::getMillisecondCounterHiRes()+120.;
            while(Time::getMillisecondCounterHiRes()<signalDeadline){
                for(int block=0;block<12;++block)feedGraphiteSignal();
                dispatchEditorTestFrame();
            }
            capture(*editor,"Graphite-daw.png");
            auto* vector=findNamedComponent(*editor,"Vector-8");
            expect(vector!=nullptr,"Find the Graphite native Vector-8 pad");
            capture(*vector,"Graphite-vector-daw.png");
            capture(*window,"Graphite-presets.png");
            editor.reset();
            processor->releaseResources();
            return;
        } catch(const std::exception& e) {
            work.getChildFile("failure.txt").replaceWithText(String::fromUTF8(e.what()));
            throw;
        }
    }
    if(transport.handle()){
        transport.checkHostedControls();
        auto* trigger=dynamic_cast<Button*>(findNamedComponent(*editor,"Transport Trigger"));
        expect(trigger!=nullptr,"Find the native Panel trigger");
        trigger->grabKeyboardFocus();
        const auto before=transport.down;
        transport.pressSpace(static_cast<HWND>(editor->getWindowHandle()));
        expect(transport.down==before+1 && transport.up==transport.down,"The native Panel trigger forwards Space to the DAW");
        openApplicationPresets(*editor);
        auto* window=visiblePresetWindow();
        expect(window!=nullptr,"Open the native preset browser for the Space test");
        presetWindowControl<Button>(*window,"Open File").grabKeyboardFocus();
        transport.pressSpace(static_cast<HWND>(window->getWindowHandle()));
        expect(transport.down==before+2 && transport.up==transport.down,"Preset browser buttons forward Space to the DAW");
        auto& search=presetWindowControl<TextEditor>(*window,"Search presets");
        search.grabKeyboardFocus();
        transport.pressSpace(static_cast<HWND>(window->getWindowHandle()));
        expect(search.getText()==" " && transport.down==before+2 && transport.up==transport.down,
               "Preset search keeps Space as text");
        dynamic_cast<PresetBrowser&>(*window->getContentComponent()).onClose();
    }
    const bool checkPresets=work.getChildFile("preset-window-check").existsAsFile();
    if(checkPresets){
        try {
            verifyPresetWindow(*processor,*editor,work);
            verifyPresetLayoutAcrossEditors(*processor,editor,work);
        } catch(const std::exception& e) {
            work.getChildFile("failure.txt").replaceWithText(String::fromUTF8(e.what()));
            throw;
        }
    }
    const bool checkTheme=work.getChildFile("check-theme").existsAsFile();
    auto panelUses=[&](const char* mode) {
        const auto palettes=JSON::parse(String::fromUTF8(BinaryData::theme_json,BinaryData::theme_jsonSize));
        const auto expected=Colour::fromString("ff"+palettes[mode]["panel"].toString().substring(1));
        return editor->createComponentSnapshot({1,1,1,1}).getPixelAt(0,0)==expected;
    };
    if (checkTheme) {
        expect(panelUses("dark"),"Fresh native panel uses Neumorphism");
        RigLoomAppearance appearance;
        expect(appearance.save("light").failed() && appearance.save("system").failed(),"Retired themes cannot be saved");
    }
    auto press=[&](const String& title){
        for(auto* child:editor->getChildren())
            if(auto* button=dynamic_cast<TextButton*>(child); button && button->getTitle()==title) {
                expect(button->getButtonText()==title,"Visible mode button label matches its accessible title");
                button->onClick(); return;
            }
        throw std::runtime_error(("Missing button: "+title).toStdString());
    };
    auto recreateEditor=[&] {
        editor.reset();
        editor.reset(processor->createEditor());
        editor->addToDesktop(0,transport.handle()); editor->setVisible(true);
    };
    auto workspace=[&]() -> HWNDComponent* {
        for (auto* child:editor->getChildren())
            if (auto* embed=dynamic_cast<HWNDComponent*>(child)) return embed;
        return nullptr;
    };
    const Point<int> appSize{709,463}, editSize{1048,653};
    if(!transport.handle()){
        RigLoomAppearance graphicsPreference;
        expect(graphicsPreference.gpuEnabled(),"Default GPU acceleration");
        expect(graphicsPreference.saveGpu(false).wasOk(),"Persist software rendering preference");
        recreateEditor();
        auto* softwarePeer=editor->getPeer();
        expect(softwarePeer->getAvailableRenderingEngines()[softwarePeer->getCurrentRenderingEngine()]=="Software Renderer",
               "Software preference applies on reopening the editor");
        expect(graphicsPreference.saveGpu(true).wasOk(),"Restore hardware rendering in the private test profile");
        editor->setSize(appSize.x,appSize.y);
        recreateEditor();
        expect(editor->getLocalBounds().getBottomRight()==appSize,"Application dimensions survive DAW window recreation");
        for (int i=0;i<4;++i) {
            press("Edit");
            expect(workspace() && !workspace()->isVisible(),"No native placeholder during cold startup");
            press("Back");
            expect((!workspace() || !workspace()->isVisible()) && editor->getLocalBounds().getBottomRight()==appSize,
                   "Cancelled opening keeps the application view and its dimensions");
        }
    }
    if(checkPresets){
        openApplicationPresets(*editor);
        auto* window=visiblePresetWindow();
        expect(window!=nullptr,"Open application Presets before starting a new draft");
        presetWindowControl<Button>(*window,"New").onClick();
        expect(!visiblePresetWindow() && workspace(),"New goes directly from application Presets into Edit Mode");
    }else press("Edit");
    MemoryBlock saved;
    int stage=0;
    int bandTestSample=0;
    struct Poll : Timer { std::function<void()> check; void timerCallback() override { check(); } } poll;
    String failure;
    auto until=Time::getMillisecondCounterHiRes()+240000;
    poll.check=[&]{
        try {
            expect(Time::getMillisecondCounterHiRes()<until,"Timed out in stage "+String(stage));
            const auto pickerAction=work.getChildFile("preset-action.txt");
            if(stage==0 && pickerAction.existsAsFile()){
                if(auto* window=visiblePresetWindow()){
                    auto* browser=dynamic_cast<PresetBrowser*>(window->getContentComponent());
                    expect(browser && workspace() && workspace()->isVisible() && window->isOnDesktop() &&
                           GetWindow(static_cast<HWND>(window->getWindowHandle()),GW_OWNER)==editor->getWindowHandle(),
                           "Edit Mode remains visible behind its own Presets window");
                    const auto action=pickerAction.loadFileAsString().trim();
                    if(action=="new-draft"){
                        auto& button=presetWindowControl<Button>(*window,"New");
                        expect(button.isShowing() && button.isEnabled(),"New is available in the Edit Mode picker");
                        pickerAction.deleteFile();
                        button.onClick();
                    }else if(action=="cancel-first-save" || action=="save-first-preset"){
                        auto& name=presetWindowControl<TextEditor>(*window,"Name");
                        expect(name.isShowing() && !presetWindowControl<TextEditor>(*window,"Search presets").isShowing(),
                               "The first Save shows the full metadata form");
                        if(action=="save-first-preset"){
                            name.setText("Routing Draft QA",false);
                            presetWindowControl<ComboBox>(*window,"Category").setText("QA Routing",dontSendNotification);
                            presetWindowControl<TextEditor>(*window,"Author").setText("RigLoom QA",false);
                            presetWindowControl<TextEditor>(*window,"Tags").setText("Routing, Draft",false);
                            presetWindowControl<TextEditor>(*window,"Comments").setText("First save.\nKeep the routing.",false);
                            presetWindowControl<Button>(*window,"Rate 4 stars").onClick();
                        }
                        pickerAction.deleteFile();
                        presetWindowControl<Button>(*window,action=="save-first-preset"?"Save":"Cancel").onClick();
                        if(visiblePresetWindow()){
                            StringArray feedback;
                            for(auto* child:browser->getChildren())
                                if(auto* label=dynamic_cast<Label*>(child);label && label->isShowing())
                                    feedback.add(label->getText());
                            expect(false,"The first Save form should close: "+feedback.joinIntoString(" | "));
                        }
                    }else if(action=="rename"){
                        expect(browser->keyPressed(KeyPress(KeyPress::F2Key)),"Open metadata for the current preset");
                        presetWindowControl<TextEditor>(*window,"Name").setText("Picker Renamed",false);
                        presetWindowControl<ComboBox>(*window,"Category").setText("QA Collection",dontSendNotification);
                        presetWindowControl<TextEditor>(*window,"Author").setText("RigLoom QA",false);
                        pickerAction.replaceWithText("after-rename");
                        presetWindowControl<Button>(*window,"Save").onClick();
                    }else if(action=="cancel" || (action=="after-rename" && browser->canClose())){
                        pickerAction.deleteFile();browser->keyPressed(KeyPress(KeyPress::escapeKey));
                    }else for(auto* control:browser->getChildren()){
                        if(auto* rows=dynamic_cast<ListBox*>(control)){
                            auto* model=rows->getModel();
                            for(int i=0;i<model->getNumRows();++i)if(model->getNameForRow(i)==action){
                                pickerAction.deleteFile();rows->selectRow(i);model->returnKeyPressed(i);break;
                            }
                        }
                    }
                }
            }
            if(stage==0 && work.getChildFile("arpeggio-monitor").existsAsFile()){
                AudioBuffer<float> audio(2,128);MidiBuffer events;
                const auto start=work.getChildFile("arpeggio-start");
                if(start.existsAsFile()){
                    for(int note:{60,64,67,71})events.addEvent(MidiMessage::noteOn(3,note,(uint8)94),0);
                    start.deleteFile();
                }
                for(int block=0;block<12;++block){
                    audio.clear();processor->processBlock(audio,events);events.clear();
                }
            }
            if(stage==0 && work.getChildFile("midi-monitor").existsAsFile()){
                AudioBuffer<float> audio(2,128);audio.clear();MidiBuffer events;
                events.addEvent(MidiMessage::noteOn(1,60,(uint8)101),12);
                events.addEvent(MidiMessage::controllerEvent(1,1,72),30);
                events.addEvent(MidiMessage::controllerEvent(1,74,92),50);
                events.addEvent(MidiMessage::pitchWheel(1,6144),80);
                processor->processBlock(audio,events);
            }
            if(stage==0 && work.getChildFile("band-monitor").existsAsFile()){
                AudioBuffer<float> audio(2,128); MidiBuffer midi;
                for(int block=0;block<18;++block){
                    for(int s=0;s<128;++s){
                        const double t=MathConstants<double>::twoPi*(bandTestSample++)/48000.;
                        const float v=(float)(.48*std::sin(80*t)+.14*std::sin(900*t)+.03*std::sin(9000*t));
                        audio.setSample(0,s,v);audio.setSample(1,s,v);
                    }
                    processor->processBlock(audio,midi);
                }
            }
            if(historyOnly){
                if(work.getChildFile("verified").existsAsFile()){MessageManager::getInstance()->stopDispatchLoop();return;}
                if(graphitePreview){for(int block=0;block<18;++block)feedGraphiteSignal();}
                const auto ready=work.getChildFile("workspace-ready");
                if(workspace() && workspace()->isVisible() && !ready.existsAsFile()) ready.replaceWithText("ok");
                const auto action=work.getChildFile("history-action");
                if(!action.existsAsFile() || !workspace() || !workspace()->isVisible())return;
                auto status=object({});const auto command=action.loadFileAsString().trim();
                Button* back=nullptr;
                for(auto* c:editor->getChildren())if(c->getTitle()=="Back")back=dynamic_cast<Button*>(c);
                for(auto* c:editor->getChildren()){
                    auto* b=dynamic_cast<DrawableButton*>(c);
                    if(!b || (b->getName()!="Undo" && b->getName()!="Redo"))continue;
                    expect(back && b->getX()>=back->getRight() && b->getY()==back->getY() && b->isVisible(),
                        "History button "+b->getName()+" "+b->getBounds().toString()+" beside Back "+(back?back->getBounds().toString():"missing"));
                    status.getDynamicObject()->setProperty(b->getName(),b->isEnabled());
                    if(command==b->getName() && b->isEnabled())b->triggerClick();
                }
                work.getChildFile("history-status").replaceWithText(JSON::toString(status));action.deleteFile();return;
            }
            if(stage==0 && work.getChildFile("automate-vector").existsAsFile()){
                const auto& lanes=processor->getParameters();
                expect(lanes[1]->getName(64)=="Vector-XY 1 X","automate the first pad");
                lanes[1]->setValue(.875f);
                AudioBuffer<float> buffer(2,128);buffer.clear();MidiBuffer midi;
                processor->processBlock(buffer,midi);
                work.getChildFile("automate-vector").deleteFile();
            }
            if(stage==0 && work.getChildFile("edited").existsAsFile() && workspace() && workspace()->isVisible()) {
                AudioBuffer<float> audio(2,128); MidiBuffer midi;
                for(int block=0;block<16;++block){
                    for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(audio.getWritePointer(ch),1.f,128);
                    processor->processBlock(audio,midi);
                }
                closeTo(audio.getSample(0,127),Decibels::decibelsToGain(-6.f),"Live track gain",.001);
                processor->getStateInformation(saved);
                expect(saved.toString().contains("qa-gain"),"DAW saved the edited graph while editing");
                editor->setSize(editSize.x,editSize.y);
                recreateEditor();
                expect(editor->getLocalBounds().getBottomRight()==editSize,"Edit dimensions survive DAW window recreation");
                expect(!findNamedComponent(*editor,"QA panel"),"The application panel is never built during Edit Mode restoration");
                for(auto* child:editor->getChildren())
                    if(child->getTitle()=="Preset Library" || child->getTitle()=="Snapshot")
                        expect(!child->isVisible(),"Application toolbar hidden on the first restore frame");
                const auto waiting=editor->createComponentSnapshot(editor->getLocalBounds());
                const auto background=waiting.getPixelAt(1,1);
                expect(background!=Colours::white && waiting.getPixelAt(editSize.x/2,editSize.y/2)==background,
                       "The edit workspace starts with a solid themed background");
                ++stage;
            } else if(stage==1 && workspace() && workspace()->isVisible()) {
                expect(editor->getLocalBounds().getBottomRight()==editSize,"Restored Edit Mode remains at chosen size");
                press("Back"); ++stage;
            } else if(stage==2 && (!workspace() || !workspace()->isVisible()) && findNamedComponent(*editor,"QA panel")) {
                if (checkTheme) expect(panelUses("graphite"),"Native panel uses the saved Graphic Realism palette");
                auto* region=findNamedComponent(*editor,"QA panel");
                const auto r=editor->getLocalArea(region,region->getLocalBounds());
                expect(std::abs(r.getX()-4)<=1 && std::abs(editor->getWidth()-r.getRight()-4)<=1,"newly authored panel fits on explicit exit");
                auto* peer=editor->getPeer();
                expect(editor->isOpaque() && peer->getAvailableRenderingEngines()[peer->getCurrentRenderingEngine()]=="Direct2D",
                       "Fresh installs use the Direct2D renderer");
                const auto original=editor->getLocalBounds();
                for(const int delta:{80,-20,160,-45,120,0}){
                    editor->setSize(original.getWidth()+delta,original.getHeight()+delta);
                    const auto border=editor->createComponentSnapshot({1,1,1,1}).getPixelAt(0,0);
                    const auto wanted=(editor->getLocalBounds().toFloat()*float(peer->getPlatformScaleFactor())).toNearestInt();
                    bool painted=false;
                    const auto deadline=Time::getMillisecondCounterHiRes()+150.;
                    do{
                        const auto image=createSnapshotOfNativeWindow(editor->getWindowHandle());
                        painted=image.isValid() && image.getBounds()==wanted &&
                            image.getPixelAt(image.getWidth()-2,image.getHeight()/2)==border &&
                            image.getPixelAt(image.getWidth()/2,image.getHeight()-2)==border;
                        if(!painted)dispatchEditorTestFrame();
                    }while(!painted && Time::getMillisecondCounterHiRes()<deadline);
                    expect(painted,"Resized GPU frame covers both newly exposed edges at the granted size");
                }
                openApplicationPresets(*editor);
                if(auto* window=visiblePresetWindow()){
                    auto* browser=dynamic_cast<PresetBrowser*>(window->getContentComponent());
                    expect(browser!=nullptr,"Native preset browser opened after editing");
                    browser->onLoad(work.getChildFile("portable.vspst"));MemoryBlock portable;
                    processor->getStateInformation(portable);auto doc=parseXML(portable.toString());double ms=0.;
                    auto bank=PanelSnapshots::read(*doc,ms);
                    const auto model=JSON::parse(doc->getChildByName("Patch")->getAllSubText());
                    expect(model["texts"][0]["text"].toString()=="Drum Bus" &&
                           model["texts"][1]["text"].toString()==String::fromUTF8("第一行\nMix <50% & stereo>"),"Portable file retains panel text");
                    expect(bank.rows.size()==1 && bank.active=="qa-take" && ms==175.,"portable Snapshot recalled through preset browser");
                    const auto copy=work.getChildFile("New preset.vspst");
                    const PresetLibrary::Metadata info{"New preset", "QA", "RigLoom QA", PresetLibrary::Kind::effect};
                    String reviewed;
                    auto created=browser->onCreate(copy,info,reviewed);
                    if(created.failed()&&reviewed.isNotEmpty())created=browser->onCreate(copy,info,reviewed);
                    expect(created.wasOk(),"New saves the live RigLoom configuration");
                    browser->onLoad(copy);MemoryBlock recalled;processor->getStateInformation(recalled);
                    const auto restored=parseXML(recalled.toString());
                    expect(restored&&restored->getStringAttribute("name")=="New preset"&&
                           restored->getStringAttribute("bridgeSource")==copy.getFullPathName()&&
                           restored->getStringAttribute("rigLoomSnapshots")==doc->getStringAttribute("rigLoomSnapshots")&&
                           restored->getChildByName("Patch")->getAllSubText()==doc->getChildByName("Patch")->getAllSubText(),
                           "New preset reopens with its panel, mappings and Snapshot bank");
                }
                // Queue another cold open and cancel it before the helper replies.
                press("Edit"); press("Back"); press("Edit"); ++stage;
            } else if(stage==3 && workspace() && workspace()->isVisible()) {
                expect(editor->getLocalBounds().getBottomRight()==editSize,"Most recent edit request wins");
                press("Back"); ++stage;
            } else if(stage==4 && (!workspace() || !workspace()->isVisible())) {
                work.getChildFile("application-visible").replaceWithText("ok");
                if (!work.getChildFile("application-checked").existsAsFile()) return;
                editor.reset();
                processor->releaseResources();
                processor.reset(createPluginFilter());
                processor->setStateInformation(saved.getData(),(int)saved.getSize());
                processor->prepareToPlay(48000,128);
                editor.reset(processor->createEditor());
                expect(findNamedComponent(*editor,"QA panel")!=nullptr,"Restored panel");
                expect(findNamedComponent(*editor,"Drum Bus") && findNamedComponent(*editor,String::fromUTF8("第一行\nMix <50% & stereo>")),"DAW reopen retains both text widgets");
                editor->addToDesktop(0); editor->setVisible(true);
                press("Edit"); work.getChildFile("reopened").replaceWithText("ok"); ++stage;
            } else if(stage==5 && work.getChildFile("verified").existsAsFile()) {
                MessageManager::getInstance()->stopDispatchLoop();
            }
        } catch(const std::exception& e) { failure=String::fromUTF8(e.what()); MessageManager::getInstance()->stopDispatchLoop(); }
    };
    poll.startTimer(50);
    MessageManager::getInstance()->runDispatchLoop();
    poll.stopTimer(); work.getChildFile("dispatch-ended").replaceWithText("ok");
    editor.reset(); work.getChildFile("view-closed").replaceWithText("ok");
    processor->releaseResources();
    if(failure.isNotEmpty()) {work.getChildFile("failure.txt").replaceWithText(failure);throw std::runtime_error(failure.toStdString());}
    work.getChildFile("passed").replaceWithText("ok");
}

}
void verifyNativeEffectCard(AudioProcessor& fx,const String& name,const String& description){
    std::unique_ptr<AudioProcessorEditor> editor(fx.createEditor());
    auto* card=editor?findNamedComponent(*editor,name):nullptr;
    if(editor && !card)for(auto* child:editor->getChildren()){
        auto* button=dynamic_cast<TextButton*>(child);
        if(button && (button->getButtonText()=="Modulators" || button->getButtonText()=="Mods") && button->onClick){
            button->onClick();
            card=findNamedComponent(*editor,name);
            break;
        }
    }
    if(description.isNotEmpty()){
        const auto deadline=Time::getMillisecondCounterHiRes()+2000.;
        while(card && card->getDescription()!=description && Time::getMillisecondCounterHiRes()<deadline){
            dispatchEditorTestFrame();
            card=findNamedComponent(*editor,name);
        }
        expect(card && card->getDescription()==description,"Native "+name+" describes the active unwired input");
    }
    expect(card && card->createComponentSnapshot(card->getLocalBounds()).isValid(),"Render native "+name+" card offscreen");
}
void verifyNativeEffectCard(AudioProcessor& fx,const String& name){verifyNativeEffectCard(fx,name,{});}
void testPanelSnapshots();
void testPerformanceComponents();
void testReverb(const File&,const File&);
void testTimeEffectMix();
void testEQ(const File&,const File&);
void testSaturator(const File&,const File&);
void testScanner(const File&);
void testAltWarper(const File&);
void testPhaseDispersion(const File&);
void testMacroOscillator(const File&);
void testOscillator(const File&,const File&);
void compareLegacyOscPulse(const File&);
void benchmarkSaturator(const File&);
void testAnalysisPlots();
void testOperatorSynth(const File&);
void testImageScanner(const File&);
void testPatchModules(const File&);
void testArpTiming(const File&);
void renderCrystalComparison(const File&,const File&,const File&);
void testNestedBridge(const File&, const StringArray&);
void testVst2Insert(const File&,const File&);
void testInstrument(const File&,const File&);
void testPresetLibrary();
void testCanvasEditor(const String& path,const String& name,int uid,const File& work);
void runEmbeddedStartupChild(const String& parentHandle);
void testEmbeddedStartup();
int wmain(int argc, wchar_t** argv){
    try{
        ScopedJuceInitialiser_GUI init;
        if(argc==3 && String(argv[1])=="--embedded"){runEmbeddedStartupChild(argv[2]);return 0;}
        if(argc==3 && String(argv[1])=="--window-size"){
            testHostedWindowSize(File(String(argv[2])));
            std::cout<<"PASS: VST3 wide resize, edge anchoring, editor reopen and panel aspect ratio.\n";return 0;
        }
        if(argc==3 && String(argv[1])=="--beat-grid"){
            const File bundle{String(argv[2])};
            beatGridTiming();clocksAndCurves();triggerModule();triggerOutputModes(bundle);randomModulator();testArpTiming(bundle);
            std::cout<<"PASS: shared beat grid, delay, clocks, Trigger, ARP and snapshots.\n";return 0;
        }
        if(argc==2 && String(argv[1])=="--embedded-startup"){testEmbeddedStartup();return 0;}
        if(argc==2 && String(argv[1])=="--panel-components"){testPerformanceComponents();return 0;}
        if(argc==3 && String(argv[1])=="--osc-compare"){compareLegacyOscPulse(File(String(argv[2])));return 0;}
        if(argc>=2 && argc<=4 && String(argv[1])=="--osc"){
            testOscillator(argc>=3?File(String(argv[2])):File{},argc==4?File(String(argv[3])):File{});
            std::cout<<"PASS: OSC timbre, MIDI, routing, parameter mappings and snapshot recall.\n";return 0;
        }
        if(argc>=2 && argc<=3 && String(argv[1])=="--alt-warper"){
            testAltWarper(argc==3?File(String(argv[2])):File{});
            std::cout<<"PASS: All 15 Alt Warper modes, neutral/bypass, PDC, mappings and DAW recall.\n";
            return 0;
        }
        if(argc==3 && String(argv[1])=="--phase-dispersion"){
            testPhaseDispersion(File(String(argv[2])));
            std::cout<<"PASS: Phase Dispersion response, modulation, bypass, graph edits and DAW recall.\n";
            return 0;
        }
        if(argc==3 && String(argv[1])=="--macro-oscillator"){
            testMacroOscillator(File(String(argv[2])));
            std::cout<<"PASS: Macro Oscillator factory models, tuning, routing, trigger, snapshots and Instrument state.\n";
            return 0;
        }
        if(argc==3 && String(argv[1])=="--operator"){
            testOperatorSynth(File(String(argv[2])));
            std::cout<<"PASS: Operator SysEx, FM voices, MIDI, macros, ENV routing and Instrument state.\n";
            return 0;
        }
        if(argc==3 && String(argv[1])=="--image-scanner"){
            testImageScanner(File(String(argv[2])));
            return 0;
        }
        if(argc==3 && String(argv[1])=="--patch-modules"){
            midiSourceInHost(File(String(argv[2])));
            testPatchModules(File(String(argv[2])));
            std::cout<<"PASS: Patch modules, Arpeggiator, ports, assets and VST3 recall.\n";
            return 0;
        }
        if(argc==5 && String(argv[1])=="--render-crystal"){
            renderCrystalComparison(File(String(argv[2])),File(String(argv[3])),File(String(argv[4])));
            return 0;
        }
        if(argc>=2 && argc<=3 && String(argv[1])=="--scanner"){
            testScanner(argc==3?File(String(argv[2])):File{});
            std::cout<<"PASS: Scanner port isolation, CV, transitions, bypass, sparse wiring and snapshot recall.\n";
            return 0;
        }
        if(argc==3 && String(argv[1])=="--saturator-bench"){benchmarkSaturator(File(String(argv[2])));return 0;}
        if(argc>=2 && argc<=4 && String(argv[1])=="--saturator"){
            testSaturator(argc>=3?File(String(argv[2])):File{},argc==4?File(String(argv[3])):File{});
            std::cout<<"PASS: Saturator Focus, loudness match, drive null, alias and delay compensation.\n";return 0;
        }
        if(argc>=2 && argc<=4 && String(argv[1])=="--eq"){
            testEQ(argc>=3?File(String(argv[2])):File{},argc==4?File(String(argv[3])):File{});
            std::cout<<"PASS: EQ, band identity, Passive Low, sweep and graph response.\n";return 0;
        }
        if(argc>=2 && argc<=4 && String(argv[1])=="--reverb"){
            testReverb(argc>=3?File(String(argv[2])):File{},argc==4?File(String(argv[3])):File{});
            std::cout<<"PASS: Reverb Bloom, decay, mono fold and offline bounce.\n";return 0;
        }
        if(argc==2 && String(argv[1])=="--time-effect-mix"){
            testTimeEffectMix();
            std::cout<<"PASS: time-effect Mix curves, legacy recall, dry gain, modulation, bypass, and parallel latency.\n";return 0;
        }
        if(argc>=2 && argc<=4 && String(argv[1])=="--delay"){
            stereoDelay(argc>=3?File(String(argv[2])):File{},argc==4?File(String(argv[3])):File{});
            std::cout<<"PASS: Delay tempo, seven heads, feedback, PCM, snapshots and WAV bounce.\n";return 0;
        }
        if(argc==2 && String(argv[1])=="--filter"){
            multimodeFilter();std::cout<<"PASS: Filter responses, stability, stereo, modulation, bypass and snapshots.\n";return 0;
        }
        if(argc>=2 && argc<=3 && String(argv[1])=="--samplers"){
            samplerPlayback(argc==3?File(String(argv[2])):File{});
            std::cout<<"PASS: Sampler and Tiny Sampler playback, host Reset, fresh triggers and portable snapshots.\n";return 0;
        }
        if(argc==2 && String(argv[1])=="--text-seed"){
            textChaosSeed();std::cout<<"PASS: Chaos Seed selection, live switching, mapping and snapshot recall.\n";return 0;
        }
        if(argc==2 && String(argv[1])=="--text-chaos"){
            textChaos();std::cout<<"PASS: Chaos rhythm, Glide, synchronization, snapshot and control mapping.\n";return 0;
        }
        if(argc==2 && String(argv[1])=="--text-trigger"){
            textTriggerSync();std::cout<<"PASS: Text Modulator Trigger sync, Glide and live edits.\n";return 0;
        }
        if(argc==2 && String(argv[1])=="--text-snapshot"){
            textSnapshotRecall();std::cout<<"PASS: Text Modulator Unicode, snapshot and routed output.\n";return 0;
        }
        if(argc==2 && String(argv[1])=="--analysis-plots"){
            testAnalysisPlots();std::cout<<"PASS: analysis signal, snapshot and native panel rendering.\n";return 0;
        }
        if(argc==3 && String(argv[1])=="--routing-delete"){
            routingMultiDelete(File(String(argv[2])));
            std::cout<<"PASS: audio reconnection, numbered ports, mixed routing deletion and fixed node protection.\n";return 0;
        }
        if(argc==2 && String(argv[1])=="--node-bypass"){
            nodeBypass();midiAndBypass();frequencyBands();builtinControlMappings();
            std::cout<<"PASS: node bypass, routing, modulation and snapshot recall.\n";return 0;
        }
        if(argc==2 && String(argv[1])=="--builtin-controls"){
            builtinControlMappings();vcaAndParameterModulation();spectrumFollower();randomModulator();modulationInvert();shapers();shaperAudioRouting();clocksAndCurves();mixerAndSplitOutputFaders();snapshotCompatibility();
            std::cout<<"PASS: built-in control mapping, audio output and snapshot recall.\n";return 0;
        }
        if (argc==4 && String(argv[1])=="--vst2-insert") {
            testVst2Insert(File(String(argv[2])),File(String(argv[3])));return 0;
        }
        if (argc==6 && String(argv[1])=="--canvas-editor") {
            testCanvasEditor(argv[2],argv[3],String(argv[4]).getHexValue32(),File(String(argv[5])));
            return 0;
        }
        if (argc==3 && String(argv[1])=="--sharingan-plugin") { sharinganPluginHost(File(String(argv[2])));return 0; }
        if (argc==3 && String(argv[1])=="--third-party-routing") { routingPluginHost(File(String(argv[2])));return 0; }
        if (argc==3 && String(argv[1])=="--sharingan-host") { sharinganHost(File(String(argv[2])));return 0; }
        if (argc==3 && String(argv[1])=="--edit-mode") {
            editModeHost(File(String(argv[2]))); return 0;
        }
        if (argc==3 && String(argv[1])=="--preset-switch") {
            verifyPresetSwitchSafety(File(String(argv[2]))); return 0;
        }
        if (argc==3 && String(argv[1])=="--application-save") {
            const File work{String(argv[2])};
            try { verifyApplicationSave(work); }
            catch(const std::exception& e) {
                work.getChildFile("application-save-failure.txt").replaceWithText(String::fromUTF8(e.what()));
                throw;
            }
            return 0;
        }
        if (argc==3 && String(argv[1])=="--preset-layout-restart") {
            const File work{String(argv[2])};
            try { verifyPresetLayoutAfterRestart(work); }
            catch(const std::exception& e) {
                work.getChildFile("preset-restart-failure.txt").replaceWithText(String::fromUTF8(e.what()));
                throw;
            }
            return 0;
        }
        if ((argc==3 || argc==4) && String(argv[1])=="--instrument") {
            testInstrument(File(String(argv[2])),argc==4?File(String(argv[3])):File{});
            return 0;
        }
        if (argc == 2 && String(argv[1]) == "--preset-library") {
            testPresetLibrary();
            std::cout<<"PASS: preset browsing, filtering, metadata edits, archive preservation and folder persistence.\n";
            return 0;
        }
        if (argc >= 3 && String(argv[1]) == "--nested-bridge") {
            StringArray archives;
            for (int i = 3; i < argc; ++i) archives.add(String(argv[i]));
            testNestedBridge(File(String(argv[2])), archives);
            return 0;
        }
        multimodeFilter();
        modulationRoutePolarity();
        stereoDelay();testReverb({},{});testEQ({},{});testSaturator({},{});
        samplerPlayback();textTriggerSync();textSnapshotRecall();textChaos();textChaosSeed();hostedPreview();envelopes();acousticGates();clocksAndCurves();triggerModule();triggerOutputModes();audioTargets();combinedSources();spectrumFollower();randomModulator();modulationInvert();mixers();audioUtilities();mixerAndSplitOutputFaders();stereoUtility();frequencyBands();graphAnimations();snapshotCompatibility();nodeBypass();nodePowerMappings();builtinControlMappings();vcaAndParameterModulation();panelPercentageRanges();panelLayoutsAndMappings();panelRegions();panelColoursAndMeters();exportConnections();
        auxiliaryInsertChannels();midiAndBypass();knobPresetNames();recallScopeAnimation();recallPanelFaces();testPanelSnapshots();recallPresetStartup();recallEditorFit();vectorControlPads();recallHostAutomation();analyzerTaps();verticalMeterRecall();testAnalysisPlots();panelTextItems();shapers();shaperAudioRouting();
        std::cout<<"PASS: audio modulation, panel geometry, regions, cross-target ranges, naming, snapshot compatibility and export routing checks.\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
