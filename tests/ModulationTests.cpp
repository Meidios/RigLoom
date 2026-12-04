#include "HostedStudio.h"
#include "EmbeddedEditor.h"
#include "RigLoomAppearance.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include "PanelArtwork.h"
#include "PanelSnapshots.h"
#include "PresetBrowser.h"
#include <iostream>

using namespace vstools;
void testHostedWindowSize(const File& module);
void dispatchEditorTestFrame();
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
        trigger->setProperty("mode",mode);Render notes(model);
        notes.audio(79);closeTo(notes.value("text"),0,"Wait for Note On");
        notes.midi.addEvent(MidiMessage::noteOn(1,60,(uint8)100),3);
        notes.audio(4);notes.midi.clear();closeTo(notes.value("text"),1,"Sample-offset Note On");
        notes.audio(125);closeTo(notes.value("text"),1./3,"Next character");
        notes.audio(250);closeTo(notes.value("text"),String(mode)=="retrig"?1.:0.,"Loop or hold last character");
        notes.midi.addEvent(MidiMessage::noteOn(1,65,(uint8)100),0);
        notes.audio(1);closeTo(notes.value("text"),1,"Restart at first character");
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
    model["mods"][1].getDynamicObject()->setProperty("mode","envelope");Render envelope(model);
    closeTo(run(envelope,17),0.,"Chaos waits for Trigger");
    envelope.midi.addEvent(MidiMessage::noteOn(1,60,(uint8)100),6);
    closeTo(run(envelope,7),.3439179286761114,"Chaos restarts on Note On");envelope.midi.clear();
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
    Chain restored;restored.restore(*snap);Render ext(restored.patch());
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
}
void triggerModule(){
    auto model=patch(parse(R"([
        {"id":"wave","kind":"lfo","wave":"saw","bipolar":false,"rate":3,"gates":["clock"]},
        {"id":"gate","kind":"ar","attack":0,"release":0,"gates":["clock","@play"]},
        {"id":"clock","kind":"trigger","mode":"free","unit":"beat","beats":1}
    ])"));
    model.getDynamicObject()->setProperty("midiLinks",parse(R"([{"from":"IN","to":"OUT"}])"));
    auto& clock=*model["mods"][2].getDynamicObject();
    Render free(model);free.position=125;free.midi.addEvent(MidiMessage::noteOn(1,60,.8f),0);
    free.audio(1);closeTo(free.value("wave"),.25,"Free follows PPQ and ignores notes");
    free.position=625;free.bpm=60;free.playing=false;free.audio(20);
    closeTo(free.value("wave"),.625,"Free seeks and holds at stopped transport");
    closeTo(free.value("gate"),0,"Free closes gate on stop");
    clock.setProperty("mode","retrig");clock.setProperty("unit","hz");clock.setProperty("rate",10.);
    Render retrig(model);retrig.playing=false;
    retrig.audio(37);closeTo(retrig.value("wave"),0,"Retrig waits for a note");
    retrig.midi.addEvent(MidiMessage::noteOn(2,52,.8f),7);
    retrig.midi.addEvent(MidiMessage::noteOn(3,64,.9f),55);
    retrig.midi.addEvent(MidiMessage::noteOff(3,64),58);
    retrig.audio(64);
    closeTo(retrig.value("wave"),.08,"Overlapping notes retrigger at actual block offsets");
    expect(retrig.midi.getNumEvents()==3,"Trigger leaves routed MIDI events intact");retrig.midi.clear();
    retrig.audio(100);closeTo(retrig.value("wave"),.08,"Retrig loops at selected Hz after note-off");
    clock.setProperty("mode","envelope");
    Render once(model);once.midi.addEvent(MidiMessage::noteOn(1,48,.5f),12);once.audio(13);
    closeTo(once.value("wave"),0,"Envelope starts at first point");once.midi.clear();
    closeTo(once.value("gate"),1,"Envelope opens its connected gate");
    once.audio(25);closeTo(once.value("wave"),.25,"Envelope uses clock Rate");
    once.audio(200);closeTo(once.value("wave"),1,"Envelope holds its final value");closeTo(once.value("gate"),0,"One-shot end releases gate");
    once.midi.addEvent(MidiMessage::noteOn(1,60,(uint8)0),0);once.audio(1);once.midi.clear();
    closeTo(once.value("wave"),1,"Velocity-zero note-on does not retrigger");
    once.plan.modulation.audition("clock",true);once.audio(2);closeTo(once.value("wave"),.01,"Manual note restarts the one-shot");
    Chain saved,restored;saved.editPatch(model);restored.restore(*saved.snapshot("Trigger"));
    const auto again=restored.patch()["mods"];
    expect(again[2]["mode"].toString()=="envelope" && (double)again[2]["rate"]==10.
        && again[0]["gates"][0].toString()=="clock" && again[1]["gates"][0].toString()=="clock","Trigger settings and fan-out restored");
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
    Render r(p,48000,{fx});
    const double expected=.5*(Decibels::decibelsToGain(-6.)+.35+.125);
    for(auto v:r.audio(113,.5f,37))closeTo(v,expected,"parallel audio and modulation mixes");
    closeTo(r.value("sum"),.25,"signed mixer inputs");closeTo(r.value("tap"),expected,"audio mixer tap");
    expect(!(bool)r.plan.exportConnections(r.slots)["blocked"],"mixer reaches output");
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
        auto next=chain.patch();
        for(int i:nodes)next["mods"][i].getDynamicObject()->setProperty("bypass",bypass);
        chain.editPatch(next);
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
        object({{"from",first},{"to","split"}}),object({{"from","split"},{"to",third},{"fromPort",1}})});
    p->setProperty("midiLinks",Array<var>{object({{"from","IN"},{"to",first}})});
    p->setProperty("modRoutes",Array<var>{object({{"from","osc"},{"to",third},{"key",Chain::parameterKey(chain.at(2),0)},{"depth",.5}})});
    p->setProperty("controls",parse(R"([{"id":"c","type":"knob","name":"Knob","min":0,"max":100,"value":0,"maps":[{"node":"split","key":"leftGainDb","low":0,"high":1}]}])"));
    p->setProperty("analyzers",parse(R"([{"id":"meter","kind":"peak","name":"Meter","source":"split","sourcePort":1,"bounds":{"x":0,"y":0,"width":128,"height":96}}])"));
    p->setProperty("controllerPosition",object({{"x",24},{"y",56}}));
    chain.editPatch(model);
    auto studio=makeHostedStudio(chain);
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
    expect(all["chain"].size()==0 && empty["mods"].size()==0 && empty["links"].size()==0,"Delete every editable node");
    expect(empty["controls"].size()==1 && empty["analyzers"].size()==1 && (int)empty["controllerPosition"]["y"]==56,"Preserve fixed node contents and position");
    expect(JSON::toString(remove(fixed)["patch"])==JSON::toString(empty),"Fixed-node-only deletion leaves patch intact");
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
void midiAndBypass(){
    struct Voice final : Gain {
        bool acceptsMidi() const override{return true;}
        bool producesMidi() const override{return true;}
        bool held=false;
        void processBlock(AudioBuffer<float>& audio,MidiBuffer& midi) override{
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
                           {"orientation","vertical"},{"source","IN"},{"bounds",rect}}));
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
                if(filled(x,152) && !filled(x-1,152)){++columns;expect(!filled(x,54),"Vertical rail grows from its base");}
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
    for(const char* mode:{"dark","light"}){
        artwork.theme=palette[mode];
        for(bool region:{false,true}){
            Image card(Image::ARGB,128,96,true);
            { Graphics g(card); artwork.surfaceCard(g,card.getBounds().toFloat(),region); }
            const auto top=card.getPixelAt(14,14),bottom=card.getPixelAt(114,82);
            if(String(mode)=="dark")
                expect(region ? top.getRed()+6<bottom.getRed() : top.getRed()>bottom.getRed()+6,
                       String(region?"Inset region":"Raised control")+" lighting from "+top.toDisplayString(true)+" to "+bottom.toDisplayString(true));
            else expect(top==bottom,"Light surfaces keep their flat finish");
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

void recallHostAutomation() {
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
        auto reset=[](Component& target){
            const auto now=Time::getCurrentTime();
            auto event=[&](int mods){return MouseEvent(Desktop::getInstance().getMainMouseSource(),{8.f,8.f},
                ModifierKeys(mods),0,0,0,0,0,&target,&target,now,{8.f,8.f},now,1,false);};
            target.mouseDown(event(ModifierKeys::ctrlModifier|ModifierKeys::leftButtonModifier));
            target.mouseDrag(event(ModifierKeys::leftButtonModifier));
            target.mouseUp(event(0));
        };
        closeTo(parameters[1]->getValue(),.62,"saved knob position");
        reset(*knob);
        closeTo(knob->getValue(),0,"Ctrl-click restores the bipolar knob centre");
        closeTo(parameters[1]->getValue(),.5,"reset reaches host automation");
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
    auto browser=[&]() -> PresetBrowser& {
        for(auto* child:editor->getChildren())
            if(auto* picker=dynamic_cast<PresetBrowser*>(child))return *picker;
        throw std::runtime_error("Missing preset browser");
    };
    auto checkPage=[&](bool browsing){
        expect(browser().isVisible()==browsing,"Expected preset browser visibility");
        for(auto* child:editor->getChildren())if(auto* b=dynamic_cast<Button*>(child)){
            if(b->getButtonText()=="Presets")expect(b->getToggleState()==browsing,"Presets toggle matches page");
            if(b->getButtonText()=="Load")expect(b->isVisible()==browsing,"Load belongs to the browser");
        }
    };

    reopen();checkPage(true);
    MemoryBlock initial;
    processor->getStateInformation(initial);
    editor.reset();
    processor->setStateInformation(initial.getData(),(int)initial.getSize());
    reopen();checkPage(true);
    browser().onClose();checkPage(false);
    reopen();checkPage(false);

    Chain studio;
    auto model=studio.patch();
    model.getDynamicObject()->setProperty("regions",parse(R"([{"id":"room","name":"Preset panel","bounds":{"x":0,"y":0,"width":480,"height":304}}])"));
    studio.editPatch(model);
    const auto xml=studio.snapshot("Load on startup")->toString();
    TemporaryFile preset(".vspst");
    editor.reset();processor.reset(createPluginFilter());reopen();
    browser().onLoad(preset.getFile());checkPage(true);
    expect(PresetLibrary::writeNew(preset.getFile(),xml,{}).wasOk(),"Write startup preset");
    browser().onLoad(preset.getFile());checkPage(false);
    expect(findNamedComponent(*editor,"Preset panel")!=nullptr,"Selected preset provides the application panel");
    reopen();checkPage(false);

    MemoryBlock configured;
    processor->getStateInformation(configured);
    editor.reset();processor.reset(createPluginFilter());reopen();checkPage(true);
    processor->setStateInformation(configured.getData(),(int)configured.getSize());
    const auto deadline=Time::getMillisecondCounterHiRes()+2000.;
    while(browser().isVisible() && Time::getMillisecondCounterHiRes()<deadline)dispatchEditorTestFrame();
    checkPage(false);
    expect(findNamedComponent(*editor,"Preset panel")!=nullptr,"Host state arriving after opening restores the panel");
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
            for(auto* child:editor->getChildren())if(auto* button=dynamic_cast<Button*>(child)){
                if(button->getButtonText().startsWith("Load"))
                    expect(!button->isVisible(),"Load is hidden on the application panel");
                if(button->getButtonText()=="Presets")
                    expect(button->isVisible()&&button->getRight()==b.getRight()-12,"Presets at the right toolbar margin");
            }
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
        auto* presets=dynamic_cast<Button*>(findNamedComponent(*editor,"Presets"));
        if(!presets)for(auto* c:editor->getChildren())if(auto* b=dynamic_cast<Button*>(c);b&&b->getButtonText()=="Presets")presets=b;
        expect(presets!=nullptr,"preset toggle");presets->setToggleState(true,dontSendNotification);presets->onClick();
        for(const int width:{430,710}){
            editor->setSize(width,405);
            Button* load=nullptr;
            for(auto* c:editor->getChildren())if(auto* b=dynamic_cast<Button*>(c);b&&b->getButtonText()=="Load")load=b;
            expect(load && load->isVisible() && load->isEnabled() && load->getRight()+6==presets->getX()
                   && presets->getRight()==editor->getWidth()-12,"Load sits immediately left of Presets in wide and narrow layouts");
            expect(load->findColour(TextButton::buttonColourId)==presets->findColour(TextButton::buttonColourId)
                   && load->findColour(TextButton::buttonColourId)!=presets->findColour(TextButton::buttonOnColourId)
                   && presets->getToggleState(),"Load uses the neutral face beside the selected Presets toggle");
        }
        presets->setToggleState(false,dontSendNotification);presets->onClick();
        expect(editor->getLocalBounds()==chosen,"return from presets restores panel zoom");tight();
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
void samplerPlayback(){
    TemporaryFile file(".wav");
    auto stream=file.getFile().createOutputStream();
    WavAudioFormat wav;
    std::unique_ptr<AudioFormatWriter> writer(wav.createWriterFor(stream.get(),24000,2,24,{},0));
    expect(writer!=nullptr,"Create sampler fixture");stream.release();
    AudioBuffer<float> pcm(2,64);
    for(int i=0;i<64;++i){pcm.setSample(0,i,(i+1)/128.f);pcm.setSample(1,i,-(i+1)/256.f);}
    expect(writer->writeFromAudioSampleBuffer(pcm,0,64),"Write sampler fixture");writer.reset();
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
    auto hit=render(chain,40,note(48,29));
    closeTo(hit.getSample(0,28),0,"Tiny waits for Trigger");closeTo(hit.getSample(0,29),1./128.,"Wired Trigger onset");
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
                play|=button->isEnabled() && button->getButtonText()==String::fromUTF8("试听");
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
        if(cmd=="appearance")return object({{"mode","dark"},{"dark",true},{"gpu",true}});
        if(cmd=="editorBoot")return object({{"active",true},{"sharingan",true},{"dark",true}});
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
// A private-desktop host for the performance Panel. Its fixture contains only a built-in LFO.
void sharinganHost(const File& work) {
    Chain initial;
    auto model=initial.patch();
    model.getDynamicObject()->setProperty("mods",parse(R"([{"id":"osc","name":"Test LFO","kind":"lfo","rate":1.25}])"));
    model.getDynamicObject()->setProperty("mirrors",parse(R"([{"id":"eye","kind":"sharingan","source":"osc","bounds":{"x":40,"y":24,"width":320,"height":288}}])"));
    initial.editPatch(model);
    auto xml=initial.snapshot("Sharingan")->toString();
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    processor->prepareToPlay(48000,128);
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    editor->addToDesktop(0);editor->setVisible(true);
    const auto until=Time::getMillisecondCounterHiRes()+60000;
    AudioBuffer<float> audio(2,128);MidiBuffer midi;
    while(!work.getChildFile("verified").existsAsFile() && Time::getMillisecondCounterHiRes()<until){
        audio.clear();processor->processBlock(audio,midi);dispatchEditorTestFrame();
    }
    expect(work.getChildFile("verified").existsAsFile(),"Sharingan performance view timed out");
    MemoryBlock saved;processor->getStateInformation(saved);
    auto state=parseXML(saved.toString());expect(state!=nullptr,"Sharingan host state");
    auto body=state->getChildByName("Patch");expect(body!=nullptr,"Sharingan host patch");
    auto patch=JSON::parse(body->getAllSubText());
    closeTo(patch["mods"][0]["rate"],2.73,"Mirrored Rate persisted on the source");
    expect(patch["mods"].size()==1 && patch["mirrors"][0]["source"].toString()=="osc","Mirror source survived host save");
    work.getChildFile("passed").replaceWithText("ok");
}
void editModeHost(const File& work) {
    const bool historyOnly=work.getChildFile("history-only").existsAsFile();
    if(!historyOnly)testHostedWindowSize(work.getChildFile("RigLoom.vst3"));
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    {
        Chain initial;auto doc=initial.snapshot("Portable");
        PanelSnapshots bank;bank.rows.push_back({"qa-take","Warm",{{"level",{"knob",.38,0.}}}});bank.active="qa-take";
        bank.write(*doc,175.);doc->setAttribute("bridgeSource",work.getChildFile("portable.vspst").getFullPathName());
        auto xml=doc->toString();processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    }
    processor->prepareToPlay(48000,128);
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    editor->addToDesktop(0);
    editor->setVisible(true);
    const bool checkTheme=work.getChildFile("check-theme").existsAsFile();
    auto panelUses=[&](const char* mode) {
        const auto palettes=JSON::parse(String::fromUTF8(BinaryData::theme_json,BinaryData::theme_jsonSize));
        const auto expected=Colour::fromString("ff"+palettes[mode]["panel"].toString().substring(1));
        return editor->createComponentSnapshot({1,1,1,1}).getPixelAt(0,0)==expected;
    };
    if (checkTheme) {
        expect(panelUses("dark"),"Fresh native panel uses the dark palette");
        for (bool systemDark:{false,true}) {
            expect(RigLoomAppearance::usesDarkPalette("dark",systemDark),"Forced dark appearance");
            expect(!RigLoomAppearance::usesDarkPalette("light",systemDark),"Forced light appearance");
            expect(RigLoomAppearance::usesDarkPalette("system",systemDark)==systemDark,"Follow system appearance");
        }
        work.getChildFile("system-palette").replaceWithText(Desktop::getInstance().isDarkModeActive() ? "dark" : "light");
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
        editor->addToDesktop(0); editor->setVisible(true);
    };
    auto workspace=[&]() -> HWNDComponent* {
        for (auto* child:editor->getChildren())
            if (auto* embed=dynamic_cast<HWNDComponent*>(child)) return embed;
        return nullptr;
    };
    const Point<int> appSize{709,463}, editSize{1048,653};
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
    press("Edit");
    MemoryBlock saved;
    int stage=0;
    int bandTestSample=0;
    struct Poll : Timer { std::function<void()> check; void timerCallback() override { check(); } } poll;
    String failure;
    auto until=Time::getMillisecondCounterHiRes()+240000;
    poll.check=[&]{
        try {
            expect(Time::getMillisecondCounterHiRes()<until,"Timed out in stage "+String(stage));
            if(historyOnly){
                if(work.getChildFile("verified").existsAsFile()){MessageManager::getInstance()->stopDispatchLoop();return;}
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
            const auto pickerAction=work.getChildFile("preset-action.txt");
            if(stage==0 && pickerAction.existsAsFile()){
                for(auto* child:editor->getChildren()){
                    auto* browser=dynamic_cast<PresetBrowser*>(child);
                    if(!browser || !browser->isShowing())continue;
                    expect(workspace() && !workspace()->isVisible() && browser->isEnabled() && browser->getWidth()>300,
                           "The native preset library replaces the editing canvas");
                    const auto action=pickerAction.loadFileAsString().trim();
                    if(action=="cancel"){
                        pickerAction.deleteFile();browser->keyPressed(KeyPress(KeyPress::escapeKey));
                    }else for(auto* control:browser->getChildren()){
                        if(auto* rows=dynamic_cast<ListBox*>(control)){
                            auto* model=rows->getModel();
                            for(int i=0;i<model->getNumRows();++i)if(model->getNameForRow(i)==action){
                                pickerAction.deleteFile();model->returnKeyPressed(i);break;
                            }
                        }
                    }
                }
            }
            if(stage==0 && work.getChildFile("automate-vector").existsAsFile()){
                const auto& lanes=processor->getParameters();
                expect(lanes[1]->getName(64)=="Vector-XY 1 X","automate the first pad");
                lanes[1]->setValue(.875f);
                AudioBuffer<float> buffer(2,128);buffer.clear();MidiBuffer midi;
                processor->processBlock(buffer,midi);
                work.getChildFile("automate-vector").deleteFile();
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
                if (checkTheme) expect(panelUses("light"),"Native panel uses the saved light palette");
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
                for(auto* child:editor->getChildren())if(auto* browser=dynamic_cast<PresetBrowser*>(child)){
                    browser->onLoad(work.getChildFile("portable.vspst"));MemoryBlock portable;
                    processor->getStateInformation(portable);auto doc=parseXML(portable.toString());double ms=0.;
                    auto bank=PanelSnapshots::read(*doc,ms);
                    const auto model=JSON::parse(doc->getChildByName("Patch")->getAllSubText());
                    expect(model["texts"][0]["text"].toString()=="Drum Bus" &&
                           model["texts"][1]["text"].toString()==String::fromUTF8("第一行\nMix <50% & stereo>"),"Portable file retains panel text");
                    expect(bank.rows.size()==1 && bank.active=="qa-take" && ms==175.,"portable Snapshot recalled through preset browser");
                    const auto copy=work.getChildFile("New preset.vspst");
                    String reviewed;
                    auto created=browser->onCreate(copy,reviewed);
                    if(created.failed()&&reviewed.isNotEmpty())created=browser->onCreate(copy,reviewed);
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
void testPanelSnapshots();
void testAnalysisPlots();
void testNestedBridge(const File&, const StringArray&);
void testVst2Insert(const File&,const File&);
void testInstrument(const File&,const File&);
void testPresetLibrary();
void testCanvasEditor(const String& path,const String& name,int uid,const File& work);
int wmain(int argc, wchar_t** argv){
    try{
        ScopedJuceInitialiser_GUI init;
        if(argc==2 && String(argv[1])=="--samplers"){
            samplerPlayback();std::cout<<"PASS: Sampler and Tiny Sampler DSP, routing and portable snapshots.\n";return 0;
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
            std::cout<<"PASS: mixed routing deletion and fixed node protection.\n";return 0;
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
        if (argc==3 && String(argv[1])=="--sharingan-host") { sharinganHost(File(String(argv[2])));return 0; }
        if (argc==3 && String(argv[1])=="--edit-mode") {
            editModeHost(File(String(argv[2]))); return 0;
        }
        if ((argc==3 || argc==4) && String(argv[1])=="--instrument") {
            testInstrument(File(String(argv[2])),argc==4?File(String(argv[3])):File{});
            return 0;
        }
        if (argc == 2 && String(argv[1]) == "--preset-library") {
            testPresetLibrary();
            std::cout<<"PASS: preset discovery, changes, folder selection and persistence.\n";
            return 0;
        }
        if (argc >= 3 && String(argv[1]) == "--nested-bridge") {
            StringArray archives;
            for (int i = 3; i < argc; ++i) archives.add(String(argv[i]));
            testNestedBridge(File(String(argv[2])), archives);
            return 0;
        }
        samplerPlayback();textTriggerSync();textSnapshotRecall();textChaos();textChaosSeed();hostedPreview();envelopes();acousticGates();clocksAndCurves();triggerModule();audioTargets();combinedSources();spectrumFollower();randomModulator();modulationInvert();mixers();audioUtilities();mixerAndSplitOutputFaders();stereoUtility();frequencyBands();graphAnimations();snapshotCompatibility();nodeBypass();builtinControlMappings();vcaAndParameterModulation();panelPercentageRanges();panelLayoutsAndMappings();panelRegions();panelColoursAndMeters();exportConnections();
        auxiliaryInsertChannels();midiAndBypass();knobPresetNames();recallScopeAnimation();recallPanelFaces();testPanelSnapshots();recallPresetStartup();recallEditorFit();vectorControlPads();recallHostAutomation();analyzerTaps();verticalMeterRecall();testAnalysisPlots();panelTextItems();shapers();shaperAudioRouting();
        std::cout<<"PASS: audio modulation, panel geometry, regions, cross-target ranges, naming, snapshot compatibility and export routing checks.\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
