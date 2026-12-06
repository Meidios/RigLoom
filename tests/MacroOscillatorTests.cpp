#include "Chain.h"
#include <iostream>

std::unique_ptr<juce::AudioPluginInstance> loadBouncePlugin(const juce::File&,const juce::String&,bool instrument);
void verifyNativeEffectCard(juce::AudioProcessor&,const juce::String&);

using namespace vstools;

namespace {
var patch(int model,int output=0,const char* mode="gate") {
    auto node=object({{"id","macro"},{"kind","macroOscillator"},{"macroModel",model},{"macroMode",mode}});
    return object({{"mods",Array<var>{node}},{"links",Array<var>{object({{"from","macro"},{"to","OUT"},{"fromPort",output}})}},
                   {"midiLinks",Array<var>{object({{"from","IN"},{"to","macro"}})}},{"controls",Array<var>{}},{"positions",object({})}});
}

void send(MacroOscillator& osc,const MidiMessage& event){
    osc.midi({event.getRawData(),event.getRawDataSize(),0});
}

template<class Process>
AudioBuffer<float> render(int count,int block,const MidiBuffer& track,Process process){
    AudioBuffer<float> result(2,count);result.clear();
    for(int start=0;start<count;start+=block){
        const int size=jmin(block,count-start);
        AudioBuffer<float> buffer(result.getArrayOfWritePointers(),2,start,size);
        MidiBuffer midi;midi.addEvents(track,start,size,-start);
        process(buffer,midi,start);
    }
    return result;
}
AudioBuffer<float> render(Chain& chain,int count,int block,const MidiBuffer& track){
    return render(count,block,track,[&](auto& b,auto& m,int){chain.process(b,nullptr,false,&m);});
}
double difference(const AudioBuffer<float>& a,const AudioBuffer<float>& b){
    double peak=0.;
    for(int ch=0;ch<2;++ch)for(int i=0;i<a.getNumSamples();++i)
        peak=jmax(peak,std::abs((double)a.getSample(ch,i)-b.getSample(ch,i)));
    return peak;
}

void verifyFactory(){
    int programs=0,distinctOutputs=0;
    for(int model=0;model<MacroOscillator::modelCount;++model){
        const bool bank=model>=2 && model<=4;
        for(int program=0;program<(bank?32:1);++program){
            MacroOscillator::Settings settings;
            settings.model=model;settings.timbre=.59;settings.morph=.45;
            if(bank)settings.harmonics=(program+.5)/(32.*1.02);
            MacroOscillator osc(48000.,settings);
            float out=0.f,aux=0.f,delta=0.f;
            for(int i=0;i<16000;++i){
                if(i==31)send(osc,MidiMessage::noteOn(1,48,(uint8)114));
                if(i==9200)send(osc,MidiMessage::noteOn(1,60,(uint8)97));
                const auto frame=osc.frame(false,false,false,false);
                require(std::isfinite(frame.out) && std::isfinite(frame.aux),"Factory model returned non-finite audio");
                out=jmax(out,std::abs(frame.out));aux=jmax(aux,std::abs(frame.aux));
                delta=jmax(delta,std::abs(frame.out-frame.aux));
            }
            require(osc.reading(true).model==model && out>.0001f && aux>.0001f,
                    "Factory model or FM program did not sound: "+String(model)+" / "+String(program));
            if(bank)++programs;
            else if(delta>.001f)++distinctOutputs;
        }
    }
    require(programs==96 && distinctOutputs>=19,"All three factory FM banks and the two model outputs are available");
    std::cout<<"Rendered 24 factory models and "<<programs<<" six-operator FM programs. "<<distinctOutputs<<" non-FM models produced distinct outputs.\n";
}

double frequency(const AudioBuffer<float>& audio,int rate){
    int crossings=0;double first=0.,last=0.;
    for(int i=rate/10;i<audio.getNumSamples();++i){
        const double a=audio.getSample(0,i-1),b=audio.getSample(0,i);
        if(a<=0. && b>0.){
            last=i-1-a/(b-a);
            if(crossings++==0)first=last;
        }
    }
    return crossings>1?(crossings-1)*rate/(last-first):0.;
}
void verifyPitchAndPorts(){
    double maxError=0.;
    for(int rate:{32000,44100,48000,96000}){
        Chain main,aux,other;
        auto model=patch(10);
        model["mods"][0].getDynamicObject()->setProperty("timbre",0.);
        main.prepare(rate,127);main.editPatch(model.clone());
        other.prepare(rate,17);other.editPatch(model.clone());
        model["links"][0].getDynamicObject()->setProperty("fromPort",1);
        aux.prepare(rate,257);aux.editPatch(model);
        MidiBuffer notes;notes.addEvent(MidiMessage::noteOn(1,69,(uint8)112),37);
        const auto out=render(main,rate/3,127,notes),alternate=render(aux,rate/3,257,notes);
        maxError=jmax(maxError,std::abs(frequency(out,rate)-440.),std::abs(frequency(alternate,rate)-220.));
        require(out.getMagnitude(0,37)==0.f && out.getMagnitude(0,rate/3)>.1f && difference(out,alternate)>.1,
                "The main and sub outputs are independent mono ports with MIDI onset");
        for(int i=0;i<out.getNumSamples();++i)
            require(out.getSample(0,i)==out.getSample(1,i) && alternate.getSample(0,i)==alternate.getSample(1,i),"A single port is mirrored to L and R");
        require(difference(out,render(other,rate/3,17,notes))==0.,"Host buffer size does not change the voice");
        require(main.latency()>0 && main.latency()==aux.latency(),"Both ports report the same resampling latency");
    }
    require(maxError<.15,"Virtual A4 and its AUX sub stay in tune across rates");
    std::cout<<"Maximum A4 or AUX sub pitch error at four rates: "<<maxError<<" Hz.\n";
}

void verifyPerformance(){
    MacroOscillator::Settings s;s.model=8;
    MacroOscillator osc(48000.,s);
    auto run=[&]{for(int i=0;i<800;++i)osc.frame(false,false,false,false);};
    send(osc,MidiMessage::noteOn(1,69,(uint8)100));run();
    osc.setParameter("macroModel",10.);run();
    require(osc.reading(true).model==8,"Model CV holds its selection during a note");
    send(osc,MidiMessage::noteOn(1,72,(uint8)105));run();
    require(osc.reading(true).model==10 && osc.reading(true).note==72,"The next note samples Model CV and takes pitch priority");
    send(osc,MidiMessage::controllerEvent(1,64,127));
    send(osc,MidiMessage::noteOff(1,72));run();
    require(osc.reading(true).note==72,"Sustain holds the latest note");
    send(osc,MidiMessage::controllerEvent(1,64,0));run();
    require(osc.reading(true).note==69,"Lifting Sustain returns to the held note");
    send(osc,MidiMessage::pitchWheel(1,16383));run();
    require(osc.reading(true).note==71,"Pitch Bend applies to the active MIDI channel");
    send(osc,MidiMessage::allSoundOff(1));
    for(int i=0;i<800;++i)require(osc.frame(false,false,false,false).out==0.f,"All Sound Off clears the voice and resampler");

    MacroOscillator gateVoice(48000.,s);
    for(int i=0;i<1200;++i)gateVoice.frame(true,i==0,true,false);
    require(gateVoice.reading(true).active,"The connected Gate opens the voice");
    gateVoice.reset();
    for(int i=0;i<1200;++i)require(gateVoice.frame(true,false,true,false).out==0.f,"Reset ignores a Gate held high");
    gateVoice.frame(false,false,true,false);
    for(int i=0;i<1200;++i)gateVoice.frame(true,i==0,true,false);
    require(gateVoice.reading(true).active,"A new Trigger opens the voice after Reset");

    auto kick=patch(21,0,"strike");
    kick.getDynamicObject()->setProperty("midiLinks",Array<var>{});
    kick["mods"][0].getDynamicObject()->setProperty("gates",Array<var>{"clock"});
    kick["mods"].getArray()->add(object({{"id","clock"},{"kind","trigger"},{"mode","free"},{"beats",.5},{"width",.05}}));
    Chain drum;drum.prepare(48000,127);drum.editPatch(kick);
    const auto beat=render(18000,127,{},[&](auto& audio,auto& midi,int offset){
        BlockPlayHead head;head.position.setIsPlaying(true);head.position.setBpm(120.);head.position.setPpqPosition(offset/24000.);
        head.position.setTimeInSamples(offset);drum.process(audio,&head,false,&midi);
    });
    require(beat.getMagnitude(100,3000)>.04f && beat.getMagnitude(12100,3000)>.04f && !(bool)drum.exportConnections()["blocked"],
            "A Trigger clock drives both strikes without a MIDI cable");

    auto noise=patch(17);
    Chain reference,edited;
    MidiBuffer note;note.addEvent(MidiMessage::noteOn(1,52,(uint8)110),0);
    for(auto* chain:{&reference,&edited}){chain->prepare(48000,127);chain->editPatch(noise.clone());}
    require(difference(render(reference,4096,127,note),render(edited,4096,17,note))==0.,"Noise state is independent across voices");
    noise["mods"].getArray()->add(object({{"id","unrelated"},{"kind","filter"}}));
    edited.editPatch(noise);
    require(difference(render(reference,3000,127,{}),render(edited,3000,17,{}))==0.,"Unrelated graph edits preserve the held voice and random state");
    auto bypassed=edited.patch();bypassed["mods"][0].getDynamicObject()->setProperty("bypass",true);edited.editPatch(bypassed);
    require(render(edited,1030,17,note).getMagnitude(0,1030)==0.f,"Node bypass mutes the instrument");
    edited.resetTimeEffects();
    require(render(edited,1024,127,{}).getMagnitude(0,1024)==0.f,"Host Reset clears active MIDI events");
}

void verifyRestore(const File& bundle){
    auto model=patch(10,1);
    auto* settings=model["mods"][0].getDynamicObject();
    settings->setProperty("macroTune",-1.272946);settings->setProperty("morph",.5112345);
    model["mods"].getArray()->add(object({{"id","lfo"},{"kind","lfo"},{"rate",3.},{"bipolar",true}}));
    model.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([{"from":"lfo","to":"macro","key":"timbre","depth":0.26}])"));
    model.getDynamicObject()->setProperty("controls",JSON::parse(R"([
        {"id":"level","name":"Level","type":"knob","min":0,"max":1,"value":0.92,"maps":[{"node":"macro","key":"macroLevel","low":0,"high":1}]}
    ])"));
    Chain chain;chain.prepare(48000,127);chain.editPatch(model);
    const auto doc=chain.snapshot("Macro Oscillator");
    require(doc->getIntAttribute("version")==37,"Macro Oscillator uses snapshot v37");
    Chain restored;restored.prepare(48000,17);restored.restore(*doc);
    const auto saved=restored.patch();
    require((int)saved["links"][0]["fromPort"]==1 && saved["modRoutes"].size()==1 && saved["midiLinks"].size()==1 &&
            std::abs((double)saved["mods"][0]["macroTune"]+1.272946)<1.e-10 && std::abs((double)saved["mods"][0]["morph"]-.5112345)<1.e-10,
            "Snapshot restores precise settings, AUX routing, MIDI and modulation");
    MidiBuffer track;track.addEvent(MidiMessage::noteOn(1,60,(uint8)109),63);track.addEvent(MidiMessage::noteOff(1,60),3333);
    const auto expected=render(restored,6000,17,track);
    require(difference(expected,render(chain,6000,127,track))==0.,"Recalling the snapshot preserves the stereo render");
    restored.setControl("level",.46);
    require(std::abs((double)restored.patch()["mods"][0]["macroLevel"]-.46)<1.e-10,"The Panel mapping reaches Level");

    const auto xml=doc->toString();
    std::unique_ptr<AudioProcessor> native(createPluginFilter());
    native->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    native->prepareToPlay(48000,127);verifyNativeEffectCard(*native,"Macro Oscillator");
    auto synth=loadBouncePlugin(bundle,xml,true);
    synth->setNonRealtime(true);synth->prepareToPlay(48000,127);
    MemoryBlock state;synth->getStateInformation(state);
    auto reopened=loadBouncePlugin(bundle,xml,true);
    reopened->setStateInformation(state.getData(),(int)state.getSize());
    reopened->setNonRealtime(true);reopened->prepareToPlay(48000,257);
    const auto output=render(6000,257,track,[&](auto& audio,auto& midi,int){reopened->processBlock(audio,midi);});
    require(reopened->getTotalNumInputChannels()==0 && reopened->getLatencySamples()==chain.latency() && difference(expected,output)<1.e-6,
            "The delivered Instrument VST3 restores the same modulated AUX audio");
}
}

void testMacroOscillator(const File& bundle){
    verifyFactory();
    verifyPitchAndPorts();
    verifyPerformance();
    verifyRestore(bundle);
}
