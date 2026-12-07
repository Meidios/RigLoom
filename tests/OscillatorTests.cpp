#include "Chain.h"
#include <complex>
#include <iostream>

using namespace vstools;
std::unique_ptr<AudioPluginInstance> loadBouncePlugin(const File&,const String&,bool);
void verifyNativeEffectCard(AudioProcessor&,const String&);
namespace {
constexpr int rate=48000;
var patch(){
    return JSON::parse(R"({"mods":[{"id":"voice","kind":"osc"}],"links":[{"from":"voice","to":"OUT"}],
        "midiLinks":[{"from":"IN","to":"voice"}],"controls":[],"positions":{}})");
}
void set(var& model,const char* key,var value){model["mods"][0].getDynamicObject()->setProperty(key,value);}
MidiBuffer note(int number=69,int offset=0,int channel=1,int velocity=127){
    MidiBuffer events;events.addEvent(MidiMessage::noteOn(channel,number,(uint8)velocity),offset);return events;
}
template<class Process>
AudioBuffer<float> render(int frames,int block,const MidiBuffer& sequence,Process process){
    AudioBuffer<float> result(2,frames);result.clear();
    for(int start=0;start<frames;start+=block){
        const int n=jmin(block,frames-start);
        AudioBuffer<float> part(result.getArrayOfWritePointers(),2,start,n);
        MidiBuffer events;events.addEvents(sequence,start,n,-start);
        process(part,events);
    }
    return result;
}
AudioBuffer<float> play(Chain& chain,int frames,int block,const MidiBuffer& sequence={}){
    return render(frames,block,sequence,[&](auto& audio,auto& midi){chain.process(audio,nullptr,false,&midi);});
}
double difference(const AudioBuffer<float>& a,const AudioBuffer<float>& b){
    double peak=0;
    for(int ch=0;ch<2;++ch)for(int i=0;i<a.getNumSamples();++i)
        peak=std::max(peak,std::abs((double)a.getSample(ch,i)-b.getSample(ch,i)));
    return peak;
}
std::complex<double> coefficient(const AudioBuffer<float>& audio,int start,int count,double hz){
    double re=0.,im=0.;
    for(int i=0;i<count;++i){
        const double phase=MathConstants<double>::twoPi*hz*i/rate,x=audio.getSample(0,start+i);
        re+=x*std::cos(phase);im+=x*std::sin(phase);
    }
    return std::complex<double>{re,im}*(2./count);
}
double partial(const AudioBuffer<float>& audio,int start,int count,double hz){
    return std::abs(coefficient(audio,start,count,hz));
}
AudioBuffer<float> steady(const var& model,int n=69){
    Chain chain;chain.prepare(rate,127);chain.editPatch(model.clone());
    return play(chain,24000,127,note(n));
}
void verifyTimbre(){
    auto model=patch();set(model,"sub",0.);set(model,"detune",0.);set(model,"warmth",0.);
    double sawHigh=0.,hybridHigh=0.,triangleHigh=0.;
    for(const auto& wave:AnalogOscillator::waveIds()){
        set(model,"oscWave",wave);
        auto signal=steady(model);
        const auto harmonic=[&](int n){return partial(signal,12000,12000,440.*n);};
        require(harmonic(1)>.15 && std::abs(partial(signal,12000,12000,0.))<1.e-5,"All waveforms are pitched at A4 with no DC offset");
        const double high=harmonic(2)/harmonic(1);
        if(wave=="saw")sawHigh=high;
        if(wave=="triSaw")hybridHigh=high;
        if(wave=="triangle")triangleHigh=high;
        if(wave=="pulse")require(harmonic(3)/harmonic(1)>.21 && high>.18,"Pulse has a rectangular duty cycle");
    }
    require(sawHigh>.45 && hybridHigh>triangleHigh+.1 && hybridHigh<sawHigh && triangleHigh<.001,
            "Tri-Saw sits between Triangle and Saw in second harmonic content");
    set(model,"oscWave","saw");
    const auto dry=steady(model);
    set(model,"warmth",1.);const auto warm=steady(model);
    auto brightness=[](const AudioBuffer<float>& audio){
        double power=0.;
        for(int h=10;h<=28;++h)power+=std::pow(partial(audio,12000,12000,440.*h),2.);
        return std::sqrt(power)/partial(audio,12000,12000,440.);
    };
    const double change=20.*std::log10(brightness(warm)/brightness(dry));
    require(change<-6.,"Warmth rolls off upper partials relative to the fundamental");
    set(model,"sub",1.);const auto sub=steady(model);
    require(partial(sub,12000,12000,220.)>.1 && partial(warm,12000,12000,220.)<1.e-5,"Sub adds a stable lower octave");
    set(model,"sub",0.);set(model,"warmth",0.);
    set(model,"detune",1200.*std::log2(442./440.));
    Chain beating;beating.prepare(rate,257);beating.editPatch(model.clone());
    const auto detuned=play(beating,rate+12000,257,note());
    const double sideband=partial(detuned,12000,rate,442.)/partial(detuned,12000,rate,440.);
    require(sideband>.30 && sideband<.33,"Detune adds the tuned second oscillator at a lower level than the main");
    set(model,"detune",0.);
    constexpr double highHz=9004.;
    set(model,"tune",12.*std::log2(highHz/3520.));
    for(auto wave:{"saw","pulse"}){
        set(model,"oscWave",wave);set(model,"pulseWidth",.23781);
        const auto high=steady(model,105);
        const auto first=coefficient(high,12000,12000,highHz),second=coefficient(high,12000,12000,2.*highHz);
        double error=0.,power=0.;
        for(int i=0;i<12000;++i){
            const auto phasor=std::polar(1.,-MathConstants<double>::twoPi*highHz*i/rate);
            const double x=high.getSample(0,12000+i),e=x-std::real(first*phasor+second*phasor*phasor);
            error+=e*e;power+=x*x;
        }
        const double residualDb=10.*std::log10(error/power);
        require(std::abs(first)>.15 && residualDb<-60.,"9 kHz oscillator remains band-limited");
        std::cout<<"9 kHz "<<wave<<" non-harmonic residual: "<<residualDb<<" dB\n";
    }
    set(model,"tune",48.);
    require(steady(model,127).getMagnitude(0,24000)==0.f,"Above-Nyquist pitches stay silent");
    std::cout<<"Warmth upper-partial change: "<<change<<" dB\n";
}
void verifyPulseWidth(){
    auto model=patch();set(model,"oscWave","pulse");set(model,"detune",0.);set(model,"sub",0.);
    set(model,"warmth",0.);set(model,"outputDb",0.);
    for(double duty:{.05,.125,.25,.42,.5,.75,.875,.95}){
        set(model,"pulseWidth",duty);
        const auto audio=steady(model,57);
        const auto* begin=audio.getReadPointer(0,12000);
        const auto* end=begin+12000;
        const auto [low,high]=std::minmax_element(begin,end);
        const double midpoint=(*high+*low)*.5;
        const double measured=std::count_if(begin,end,[&](float x){return x>midpoint;})/12000.;
        const double fundamental=partial(audio,12000,12000,220.);
        const double harmonic=partial(audio,12000,12000,440.)/fundamental;
        require(std::abs(measured-duty)<.006 && fundamental>.045,"Rendered positive duty and pitch follow Pulse Width");
        require(std::abs(harmonic-std::abs(std::cos(MathConstants<double>::pi*duty)))<.002,"The even harmonic follows the pulse spectrum");
        require(partial(audio,12000,12000,0.)<.00005 && audio.getMagnitude(0,24000)<1.001f,"Pulse is DC-free and keeps output headroom");
        if(duty==.05 || duty==.5 || duty==.95)std::cout<<"Pulse Width "<<100*duty<<"% measured "<<measured*100<<"%\n";
    }
    // The edge must stay continuous when leaving the old fixed-width table.
    set(model,"pulseWidth",.42);const auto factory=steady(model);
    set(model,"pulseWidth",.42000001);
    require(difference(factory,steady(model))<.0001,"PWM crosses the factory width continuously");
    for(auto wave:{"triSaw","saw","triangle"}){
        set(model,"oscWave",wave);set(model,"pulseWidth",.05);const auto narrow=steady(model);
        set(model,"pulseWidth",.95);
        require(difference(narrow,steady(model))==0.,"Width affects only Pulse");
    }
    set(model,"oscWave","pulse");set(model,"pulseWidth",.5);
    auto sequence=note();
    Chain fixed;fixed.prepare(rate,127);fixed.editPatch(model.clone());
    const auto dry=play(fixed,rate+12000,127,sequence);
    model["mods"].getArray()->add(object({{"kind","lfo"},{"id","motion"},{"rate",2.},{"bipolar",true}}));
    model.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([{"from":"motion","to":"voice","key":"pulseWidth","depth":0.2}])"));
    Chain modulated;modulated.prepare(rate,127);modulated.editPatch(model);
    const auto pwm=play(modulated,rate+12000,127,sequence);
    for(double hz:{438.,442.}){
        require(partial(dry,12000,rate,hz)<1.e-5 && partial(pwm,12000,rate,hz)>.01,"A 2 Hz LFO produces the expected PWM sidebands");
    }
    modulated.graphStatus(true);
    const auto livePlot=[&]{
        play(modulated,rate/8,127);
        return modulated.graphStatus(true)["levels"]["voice"]["oscPlot"];
    };
    const auto firstPlot=livePlot(),secondPlot=livePlot();
    require(std::abs((double)secondPlot["hz"]-440.)<.001 && firstPlot["points"].size()==129 &&
            firstPlot["points"]!=secondPlot["points"],"Live PWM moves the scope while the carrier stays at A4");
    set(model,"pulseWidth",.42);
    model["modRoutes"][0].getDynamicObject()->setProperty("depth",0.);
    modulated.editPatch(model.clone());
    require(modulated.snapshot("Mapped PWM")->getIntAttribute("version")==34,"A PWM mapping needs a new reader even at zero depth");
    model.getDynamicObject()->setProperty("modRoutes",Array<var>{});
    model.getDynamicObject()->setProperty("controls",JSON::parse(R"([{"id":"width","name":"Width","type":"knob","min":5,"max":95,
        "value":42,"maps":[{"node":"voice","key":"pulseWidth","low":0,"high":1}]}])"));
    modulated.editPatch(model.clone());
    require(modulated.snapshot("Width control")->getIntAttribute("version")==34,"A panel binding with the legacy base needs a new reader");
    modulated.setControl("width",25.);
    const auto controlled=play(modulated,24000,127);
    const double ratio=partial(controlled,12000,12000,880.)/partial(controlled,12000,12000,440.);
    require(std::abs(ratio-std::sqrt(.5))<.002,"Panel Pulse Width on a held note changes the rendered harmonics");
}
void verifyPlaying(){
    auto model=patch();set(model,"detune",0.);set(model,"sub",0.);
    set(model,"oscWave","triangle");
    Chain chain;chain.prepare(rate,127);chain.editPatch(model.clone());
    require(play(chain,300,17).getMagnitude(0,300)==0.f,"MIDI is required for output");
    auto events=note(57,19);
    events.addEvent(MidiMessage::noteOn(2,69,(uint8)110),6000);
    events.addEvent(MidiMessage::noteOff(2,69),12000);
    events.addEvent(MidiMessage::controllerEvent(1,64,127),18100);
    events.addEvent(MidiMessage::noteOff(1,57),18200);
    events.addEvent(MidiMessage::controllerEvent(1,64,0),24000);
    auto signal=play(chain,27500,127,events);
    require(signal.getMagnitude(0,19)==0 && signal.getMagnitude(19,2)>0,"Respect Note On sample offsets");
    for(auto pair:{std::pair{1200,220.},std::pair{7200,440.},std::pair{13200,220.},std::pair{19200,220.}})
        require(partial(signal,pair.first,4800,pair.second)>.19,"Last-note priority, held-note fallback and sustain preserve pitch");
    require(signal.getMagnitude(26000,1500)==0,"Pedal up completes the release");
    for(int i=0;i<signal.getNumSamples();++i)
        require(signal.getSample(0,i)==signal.getSample(1,i),"OSC stereo outputs are phase-coherent");
    auto bent=note();
    bent.addEvent(MidiMessage::pitchWheel(1,16383),100);
    auto bend=play(chain,18000,127,bent);
    require(partial(bend,6000,12000,440.*std::exp2(2./12.))>.25,"Pitch bend reaches two semitones");
    MidiBuffer panic;panic.addEvent(MidiMessage::allSoundOff(1),61);
    require(play(chain,256,127,panic).getMagnitude(61,195)==0.f,"All Sound Off silences at its sample offset");
    play(chain,512,17,note());chain.resetTimeEffects();
    require(play(chain,256,17).getMagnitude(0,256)==0.f,"Host Reset clears held notes");
    const auto soft=play(chain,12000,127,note(69,0,1,48));chain.resetTimeEffects();
    const auto loud=play(chain,12000,127,note());
    const double ratio=soft.getRMSLevel(0,2400,9600)/loud.getRMSLevel(0,2400,9600);
    require(std::abs(ratio-48./127)<.001,"MIDI velocity controls gain");
    play(chain,256,127,note());
    set(model,"bypass",true);chain.editPatch(model.clone());
    require(play(chain,256,127).getMagnitude(0,256)==0.f,"Node bypass silences the instrument");
    set(model,"bypass",false);chain.editPatch(model.clone());
    require(play(chain,256,127).getMagnitude(0,256)==0.f,"Unbypass does not resurrect a held note");
    play(chain,2000,17,note());
    model.getDynamicObject()->setProperty("midiLinks",Array<var>{});chain.editPatch(model);
    require(play(chain,500,17,note()).getMagnitude(0,500)==0.f && (bool)chain.exportConnections()["blocked"],
            "Disconnecting MIDI releases notes and reports the missing route");
}
double measuredPitch(const AudioBuffer<float>& audio){
    const auto* samples=audio.getReadPointer(0);
    double first=0.,last=0.;int crossings=0;
    // Discard the pitch smoother's settling time and interpolate rising zero crossings.
    for(int i=1024;i<audio.getNumSamples();++i)if(samples[i-1]<0 && samples[i]>=0){
        last=i-1.-samples[i-1]/(samples[i]-samples[i-1]);
        if(crossings++==0)first=last;
    }
    require(crossings>1,"Expected a pitched waveform during the held note");
    return rate*(crossings-1)/(last-first);
}
void verifyFineTune(){
    auto model=patch();
    set(model,"oscWave","triangle");set(model,"detune",0.);set(model,"sub",0.);
    model.getDynamicObject()->setProperty("controls",JSON::parse(R"([{"id":"trim","type":"knob","name":"Pitch Trim",
        "min":-100,"max":100,"value":0,"maps":[{"node":"voice","key":"fineTune","low":0,"high":1}]}])"));
    Chain chain;chain.prepare(rate,127);chain.editPatch(model);
    require(chain.snapshot("Centre")->getIntAttribute("version")==32,"A mapped Tune requires v32 even at zero cents");
    play(chain,1024,127,note());
    const double concertA=1200.*std::log2(442./440.);
    for(double cents:{-100.,-.1,0.,.1,concertA,100.}){
        chain.setControl("trim",cents);
        const double hz=measuredPitch(play(chain,24000,127));
        require(std::abs(hz-440.*std::exp2(cents/1200.))<.001,"Held A4 follows the cent offset from a panel control");
        if(cents==concertA)std::cout<<"A4 after "<<cents<<" ct: "<<hz<<" Hz\n";
    }
    auto fine=patch();set(fine,"tune",12.375);set(fine,"fineTune",-34.56789);
    set(fine,"sub",.8);set(fine,"detune",11.4);
    auto coarse=fine.clone();set(coarse,"fineTune",0.);set(coarse,"tune",12.375-.3456789);
    Chain actual,reference;
    actual.prepare(rate,17);reference.prepare(rate,257);
    actual.editPatch(fine);reference.editPatch(coarse);
    auto sequence=note(57,13);
    sequence.addEvent(MidiMessage::pitchWheel(1,11765),2800);
    require(difference(play(actual,12000,17,sequence),play(reference,12000,257,sequence))<1.e-6,
            "Fine and coarse tuning sum in pitch space for main, detuned and sub oscillators with Pitch Bend");
}
void verifyLegacyTune(){
    auto model=patch();set(model,"tune",-7.123456);
    model["mods"].getArray()->add(object({{"kind","lfo"},{"id","mod"}}));
    model.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([{"from":"mod","to":"voice","key":"tune","depth":0,"label":"Tune"}])"));
    model.getDynamicObject()->setProperty("controls",JSON::parse(R"([{"id":"old","type":"knob","name":"Transpose Macro",
        "min":0,"max":1,"value":0.5,"maps":[{"node":"voice","key":"tune","label":"Tune","low":0,"high":1}]}])"));
    XmlElement legacy("VSPST");legacy.setAttribute("version",31);
    legacy.createNewChildElement("Patch")->addTextElement(JSON::toString(model,true));
    Chain restored;restored.prepare(rate,127);restored.restore(legacy);
    const auto saved=restored.patch();
    require((double)saved["mods"][0]["fineTune"]==0. && std::abs((double)saved["mods"][0]["tune"]+7.123456)<1.e-10 &&
            saved["modRoutes"][0]["label"]==var("Coarse") && saved["controls"][0]["maps"][0]["label"]==var("Coarse") &&
            saved["controls"][0]["name"]==var("Transpose Macro"),"v31 recalls fractional semitones, the old mapping labels and the user's control name");
    require(restored.snapshot("Legacy")->getIntAttribute("version")==31,"An OSC using only legacy controls still writes v31");
    restored.setControl("old",.625);
    auto reference=patch();set(reference,"tune",12.);
    require(difference(play(restored,24000,127,note()),steady(reference))<1.e-6,"The old macro still transposes by semitones");
    auto routeOnly=restored.patch();
    routeOnly["modRoutes"][0].getDynamicObject()->setProperty("key","fineTune");
    routeOnly["modRoutes"][0].getDynamicObject()->setProperty("label","Tune");
    restored.editPatch(routeOnly);
    require(restored.snapshot("Fine mapping")->getIntAttribute("version")==32,"Fine modulation writes v32 even at zero base and depth");
}
void verifySplitPitch(const File& bundle){
    constexpr double fine=-432.1234;
    for(const auto& [kind,key]:std::array<std::pair<const char*,const char*>,4>{{
            {"osc","tune"},{"macroOscillator","macroTune"},{"operatorFm","operatorTune"},{"strata","strataTune"}}}){
        auto legacy=patch();set(legacy,"kind",kind);set(legacy,key,12.+fine/100.);
        auto split=patch();set(split,"kind",kind);set(split,"pitchOctave",1);set(split,"pitchCents",fine);
        const auto expected=steady(legacy,57),actual=steady(split,57);
        require(expected.getMagnitude(0,24000)>.001f && difference(expected,actual)<2.e-6,
                String(kind)+" plays the same pitch from octave and fractional cents as from semitones.");
    }
    for(const auto* kind:{"loom","slide"}){
        auto split=patch();set(split,"kind",kind);set(split,"stringRoot",57);
        set(split,"pitchOctave",1);set(split,"pitchCents",-200.);
        auto manual=patch();set(manual,"kind",kind);set(manual,"stringRoot",67);
        Chain a,b;a.prepare(rate,127);b.prepare(rate,127);a.editPatch(split);b.editPatch(manual);
        a.strikePatchModule("voice",3,1.f);b.strikePatchModule("voice",3,1.f);
        const auto expected=play(b,6000,127),actual=play(a,6000,127);
        require(expected.getMagnitude(0,6000)>.001f && difference(expected,actual)<2.e-6,
                String(kind)+" transposes the central pitch of an open string.");
        const auto midiExpected=steady(manual,67),midiActual=steady(split,57);
        require(midiExpected.getMagnitude(0,24000)>.001f && difference(midiExpected,midiActual)<2.e-6,
                String(kind)+" uses the same global tuning on MIDI and open strings.");
    }

    // Keep a legacy absolute mapping active while editing and recalling the split pitch.
    auto model=patch();set(model,"oscWave","triangle");set(model,"sub",0.);set(model,"detune",0.);
    set(model,"tune",7.25);set(model,"fineTune",12.34);
    model.getDynamicObject()->setProperty("controls",JSON::parse(R"([{"id":"old","type":"knob","name":"Legacy Tune",
        "min":0,"max":1,"value":0.5,"maps":[{"node":"voice","key":"tune","low":0,"high":1}]}])"));
    Chain live;live.prepare(rate,127);live.editPatch(model);
    auto split=live.patch();const double originalFine=split["mods"][0]["pitchCents"];
    require((int)split["mods"][0]["pitchOctave"]==1 && std::abs(originalFine+462.66)<1.e-9,
            "An old fractional pitch splits into the nearest octave and exact cent remainder.");
    set(split,"pitchCents",originalFine+31.23456);live.editPatch(split);
    live.setControl("old",.625);
    const auto tuned=440.*std::exp2((12.+.1234+.3123456)/12.);
    const auto snapshot=live.snapshot("Octave and Fine");
    require(snapshot->getIntAttribute("version")==52,"Split pitch writes snapshot v52.");
    Chain restored;restored.prepare(rate,127);restored.restore(*snapshot);
    require(std::abs((double)restored.patch()["mods"][0]["pitchCents"]-(originalFine+31.23456))<1.e-9,
            "Snapshot recall preserves fractional cents.");
    require(std::abs(measuredPitch(play(live,24000,127,note()))-tuned)<.001
        && std::abs(measuredPitch(play(restored,24000,127,note()))-tuned)<.001,
        "Legacy mapped semitones keep their range after editing Fine and recalling the patch.");
    if(bundle!=File{}){
        auto fx=loadBouncePlugin(bundle,snapshot->toString(),true);
        fx->prepareToPlay(rate,127);
        const auto audio=render(24000,127,note(),[&](auto& a,auto& m){fx->processBlock(a,m);});
        require(std::abs(measuredPitch(audio)-tuned)<.001,"The packaged VST3 recalls split pitch and the legacy mapping.");
    }
}
void verifyRecall(const File& bundle){
    auto model=patch();set(model,"detune",5.43218);set(model,"warmth",.637821);set(model,"fineTune",-12.34567);
    set(model,"oscWave","pulse");set(model,"pulseWidth",.3776543);
    model["mods"].getArray()->add(object({{"kind","lfo"},{"id","motion"},{"rate",2.3},{"bipolar",true}}));
    model.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([{"from":"motion","to":"voice","key":"warmth","depth":0.23},
        {"from":"motion","to":"voice","key":"fineTune","depth":0.11},
        {"from":"motion","to":"voice","key":"pulseWidth","depth":0.18}])"));
    model.getDynamicObject()->setProperty("controls",JSON::parse(R"([{"id":"macro","type":"knob","name":"Body","min":0,"max":1,"value":0.22,"maps":[{"node":"voice","key":"sub","low":0,"high":1}]}])"));
    Chain source;source.prepare(rate,127);source.editPatch(model);
    require(!(bool)source.exportConnections()["blocked"],"MIDI to instrument to OUT exports");
    source.setControl("macro",.60123);
    const auto snapshot=source.snapshot("OSC");const auto xml=snapshot->toString();
    require(snapshot->getIntAttribute("version")==34,"PWM snapshots use version 34");
    for(int fs:{32000,44100,48000,96000}){
        for(int block:{17,127,257}){
            Chain restored;restored.prepare(fs,block);restored.restore(*snapshot);
            const auto stored=restored.patch();
            require(std::abs((double)stored["mods"][0]["detune"]-5.43218)<1.e-9 &&
                    std::abs((double)stored["mods"][0]["sub"]-.60123)<1.e-9 &&
                    std::abs((double)stored["mods"][0]["fineTune"]+12.34567)<1.e-10 &&
                    std::abs((double)stored["mods"][0]["pulseWidth"]-.3776543)<1.e-10 &&
                    stored["modRoutes"].size()==3 && stored["controls"][0]["maps"].size()==1,"Snapshot retains precision and both mapping types");
            Chain reference;reference.prepare(fs,257);reference.restore(*snapshot);
            const auto expected=play(reference,7000,257,note(42,13));
            const auto actual=play(restored,7000,block,note(42,13));
            require(expected.getMagnitude(0,7000)>.08 && difference(expected,actual)<1.e-6,"Recall is independent of host block size");
            auto edit=restored.patch();
            edit["mods"].getArray()->add(object({{"kind","ad"},{"id","unused"}}));
            edit["midiLinks"].getArray()->add(object({{"from","IN"},{"to","OUT"}}));
            restored.editPatch(edit);
            require(difference(play(reference,3000,127),play(restored,3000,block))<1.e-6,"Live graph edits keep OSC phase and the held note");
        }
    }
    Chain reference;reference.prepare(rate,127);reference.restore(*snapshot);
    const auto expected=play(reference,12000,127,note(52,17));
    auto noPitch=reference.patch();noPitch["modRoutes"].getArray()->remove(1);
    Chain withoutPitchMod;withoutPitchMod.prepare(rate,127);withoutPitchMod.editPatch(noPitch);
    require(difference(expected,play(withoutPitchMod,12000,127,note(52,17)))>.01,"Tune modulation changes the audio independently of Warmth");
    auto unmapped=reference.patch();unmapped.getDynamicObject()->setProperty("modRoutes",Array<var>{});
    Chain staticVoice;staticVoice.prepare(rate,127);staticVoice.editPatch(unmapped);
    require(difference(expected,play(staticVoice,12000,127,note(52,17)))>.001,"LFO mapping changes the rendered tone");
    if(bundle!=File{}){
        auto fx=loadBouncePlugin(bundle,xml,true);
        fx->prepareToPlay(rate,257);
        const auto recalled=render(12000,257,note(52,17),[&](auto& a,auto& m){fx->processBlock(a,m);});
        require(difference(recalled,expected)<2.e-6,"Packaged RigLoom Instrument restores the same OSC audio");
    }else{
        std::unique_ptr<AudioProcessor> fx(createPluginFilter());
        fx->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
        verifyNativeEffectCard(*fx,"OSC");
    }
}
void bounce(const File& bundle,const File& destination){
    Chain chain;chain.editPatch(patch());
    auto fx=loadBouncePlugin(bundle,chain.snapshot("OSC")->toString(),true);
    fx->prepareToPlay(rate,257);
    constexpr int beat=rate/2;
    MidiBuffer events;
    auto hit=[&](double start,double length,int pitch,int velocity){
        events.addEvent(MidiMessage::noteOn(1,pitch,(uint8)velocity),roundToInt(start*beat));
        events.addEvent(MidiMessage::noteOff(1,pitch),roundToInt((start+length)*beat));
    };
    hit(0,1.4,36,119);hit(1.5,.4,43,111);hit(2,.7,46,117);hit(2.75,.2,43,96);
    hit(3,.8,36,120);hit(4,1.4,41,116);hit(5.5,.4,44,105);hit(6,1.75,43,120);
    hit(8,1.55,60,113);hit(9.5,.55,63,110);hit(10,1.15,67,116);hit(11,.7,70,102);
    hit(12,1.55,67,121);hit(13.5,.55,65,105);hit(14,1.8,60,117);
    const auto audio=render(16*beat,257,events,[&](auto& a,auto& m){fx->processBlock(a,m);});
    TemporaryFile tmp(destination);WavAudioFormat wav;auto stream=tmp.getFile().createOutputStream();
    require(stream!=nullptr,"Create OSC demo stream");
    std::unique_ptr<AudioFormatWriter> writer(wav.createWriterFor(stream.get(),rate,2,24,{},0));
    require(writer!=nullptr,"Create 24-bit OSC demo");stream.release();
    require(writer->writeFromAudioSampleBuffer(audio,0,audio.getNumSamples()),"Render OSC demo");
    writer.reset();require(tmp.overwriteTargetFileWithTemporary(),"Save OSC demo");
}
}
void testOscillator(const File& bundle,const File& destination){
    verifyTimbre();verifyPlaying();verifyFineTune();verifyPulseWidth();verifyLegacyTune();verifySplitPitch(bundle);verifyRecall(bundle);
    if(destination!=File{})bounce(bundle,destination);
}
void compareLegacyOscPulse(const File& reference){
    double maxError=0.;
    for(double warmth:{0.,.65,1.}){
        auto model=patch();set(model,"oscWave","pulse");set(model,"warmth",warmth);
        XmlElement legacy("VSPST");legacy.setAttribute("version",31);
        legacy.createNewChildElement("Patch")->addTextElement(JSON::toString(model,true));
        Chain current;current.prepare(rate,127);current.restore(legacy);
        require(current.snapshot("Pulse")->getIntAttribute("version")==31 && (double)current.patch()["mods"][0]["pulseWidth"]==.42,
                "A legacy Pulse recalls its factory width and remains compatible");
        auto plugin=loadBouncePlugin(reference,legacy.toString(),true);plugin->prepareToPlay(rate,127);
        const auto playing=note(52,17);
        const auto previous=render(12000,127,playing,[&](auto& a,auto& m){plugin->processBlock(a,m);});
        maxError=std::max(maxError,difference(previous,play(current,12000,127,playing)));
    }
    require(maxError<1.e-6,"Legacy 42% Pulse matches the reference VST3");
    std::cout<<"Legacy Pulse maximum sample difference: "<<maxError<<"\n";
}
