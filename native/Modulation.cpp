#include "Chain.h"
#include "MixerInputs.h"
#include "TextPattern.h"
#include <map>
#include <set>

namespace vstools {
namespace {
const StringArray kindIds{"adsr","ad","ar","segments","follower","spectrumFollower","lfo","curves","wavetable","sh","random","audioMixer","modMixer","gain","msSplit","lrSplit","bandSplit","utility","filter","phaseDispersion","delay","reverb","eq","saturator","scanner","altWarper","osc","macroOscillator","operatorFm","sampler","tinySampler","trigger","invert","textModulator","harmonicBand","crystal","loom","cistern","slide","paperTrace","wake","strata","imageScanner","midi","arpeggiator","clouds","typhoon","mesoTyphoon","ametista","spectralCompressor","ott","fet76","opto2a","gBus","el8","eqp1a","limiter","typhoonUnified","scanner8","chebyshev","distortion","hardClip","quantizer","wavefolder","transfer","curve"};
const StringArray kindTitles{"ADSR","AD","AR","Segments","Follower","Spectrum Follower","LFO","Curves","Wavetable LFO","Sample & Hold LFO","Random","Audio Mixer","Modulation Mixer","VCA","MS Split","LR Split","Freq Band Split","Utility","Filter","Phase Dispersion","Delay","Reverb","EQ","Saturator","Scanner-4","Alt Warper","OSC","Macro Oscillator","Operator","Sampler","Tiny Sampler","Trigger","Invert","Text Modulator","Band","Crystal","Loom","Cistern","Slide","Trace","Wake","Strata","Image Scanner","MIDI","Arpeggiator","Clouds","Typhoon","MesoTyphoon","Ametista","Spectral Compressor","OTT","FET 76","Opto 2A","G Bus Compressor","EL8 Dynamics","Passive EQP-1A","Limiter","Typhoon","Scanner-8","Chebyshev","Distortion","Hard Clip","Quantizer","Wavefolder","Transfer","Curve"};
double numberOr(const var& item,const char* key,double initial,double lo,double hi) {
    if (!item.hasProperty(key)) return initial;
    const auto& v=item[key];
    require((v.isInt() || v.isInt64() || v.isDouble()) && std::isfinite((double)v)
            && (double)v>=lo && (double)v<=hi, String("Invalid module parameter: ")+key);
    return (double)v;
}
int choice(const var& item,const char* key,const StringArray& options,int fallback=0) {
    if (!item.hasProperty(key)) return fallback;
    int i=options.indexOf(item[key].toString());
    require(i>=0,String("Invalid module option: ")+key); return i;
}
const Array<var>& list(const var& v) {
    static const Array<var> empty;
    if (v.isVoid()) return empty;
    require(v.isArray(),"Invalid component list."); return *v.getArray();
}
auto filterStyle(const var& m){return static_cast<MultimodeFilter::Style>(choice(m,"style",{"ladder","ms20","ripples"}));}
auto filterMode(const var& m){return static_cast<MultimodeFilter::Mode>(choice(m,"mode",{"lp","bp","hp","ap","notch"}));}
int effectIndex(const Slots& slots,const String& id) {
    for (int i=0;i<(int)slots.size();++i) if (slots[i]->id==id) return i;
    return -1;
}
double unit(double p) { return p-std::floor(p); }
// A held OSC note can be carried into an edited graph if the same MIDI
// sources are still responsible for its eventual Note Off.
auto upstreamMidiLinks(const var& model,const String& node){
    std::vector<std::tuple<String,String,int>> path;
    const auto* edges=model["midiLinks"].getArray();
    if(!edges)return path;
    StringArray pending{node};
    for(int i=0;i<pending.size();++i)for(const auto& edge:*edges){
        if(edge["to"].toString()!=pending[i])continue;
        auto from=edge["from"].toString();
        path.emplace_back(from,pending[i],(int)edge["fromPort"]);
        if(from!="IN")pending.addIfNotAlreadyThere(from);
    }
    std::sort(path.begin(),path.end());return path;
}
double limitTarget(double value,int steps) {
    value=jlimit(0.,1.,value);
    return steps>=2 && steps<0x7fffffff?std::round(value*(steps-1))/(steps-1):value;
}
double shaped(double t,double bend) {
    if (bend==0) return t;
    return bend>0 ? std::pow(t,1+4*bend) : 1-std::pow(1-t,1-4*bend);
}
double wave(int shape,double p) {
    switch(shape) {
        case 1: return 1-std::abs(2*p-1);
        case 2: return p;
        case 3: return p<.5?1:0;
        default: return .5+.5*std::sin(MathConstants<double>::twoPi*p);
    }
}
const auto& waveBank() {
    static const auto bank=[]{
        std::array<std::array<double,257>,4> b{};
        for(int i=0;i<256;++i){
            double p=i/256.;
            b[0][i]=wave(0,p); b[1][i]=wave(1,p);
            b[2][i]=.65*wave(0,p)+.35*wave(0,unit(3*p));
            b[3][i]=.55*wave(2,p)+.45*wave(3,unit(2*p));
        }
        for(auto& frame:b)frame.back()=frame.front();
        return b;
    }(); return bank;
}
double tableSample(double index,double phase) {
    const auto& bank=waveBank();
    double f=jlimit(0.,1.,index)*3, pos=phase*256;
    int i=jmin(2,(int)f), k=jmin(255,(int)pos);
    auto at=[&](int row){return jmap(pos-k,bank[row][k],bank[row][k+1]);};
    return jmap(f-i,at(i),at(i+1));
}
double randomStep(int seed,int64 step) {
    uint64_t z=(uint64_t)step+(uint64_t)(unsigned)seed*0x9e3779b97f4a7c15ULL;
    z=(z^(z>>30))*0xbf58476d1ce4e5b9ULL; z=(z^(z>>27))*0x94d049bb133111ebULL;
    return (double)((z^(z>>31))>>11)*(1./9007199254740992.);
}
}
bool hasBuiltinAudioPorts(const String& kind){
    if(const auto* type=patchModuleType(kind))return type->audio.size()!=0;
    return kind=="audioMixer" || kind=="filter" || kind=="phaseDispersion" || kind=="delay" || kind=="reverb" || kind=="eq" || kind=="saturator" || Scanner::inputCountFor(kind)>0 || kind=="altWarper" || kind=="osc" || kind=="macroOscillator" || kind=="operatorFm" || kind=="imageScanner" || isAudioUtility(kind) || isSamplerKind(kind) || Modulation::isShaperKind(kind);
}
int audioNodeIndex(const Slots& slots,const var& model,const String& id){
    const int effect=effectIndex(slots,id);if(effect>=0)return effect;
    const auto& mods=model["mods"];
    for(int i=0;i<mods.size();++i)
        if(mods[i]["id"].toString()==id && hasBuiltinAudioPorts(mods[i]["kind"].toString()))return (int)slots.size()+1+i;
    return -1;
}
bool Modulation::isShaperKind(const String& kind){return kindIds.indexOf(kind)>=chebyshev;}
int Modulation::valuePort(const var& definition,const var& port){
    const auto kind=definition["kind"].toString();
    if(kind=="midi"){
        const int index=readOutputPort(port,MidiSource::portCount);
        require(index<MidiSource::firstCC || list(definition["ccs"]).contains(index-MidiSource::firstCC),
                "This MIDI CC output does not exist.");
        return index;
    }
    const auto* type=patchModuleType(kind);
    return readOutputPort(port,type?(int)type->values.size():1);
}
void Modulation::completeDefinitions(var& model) {
    auto* mods=model["mods"].getArray();
    if(!mods)return;
    for(auto& m:*mods){
        auto* definition=m.getDynamicObject();
        int kind=kindIds.indexOf(m["kind"].toString());
        if(!definition || kind<0)continue;
        const auto name=m["name"].toString();
        if(name.trim().isEmpty() || (kind==scannerFx && name=="Scanner"))definition->setProperty("name",kindTitles[kind]);
        if(!m.hasProperty("gates"))definition->setProperty("gates",Array<var>{});
        if(kind==midiSource && !m.hasProperty("ccs"))definition->setProperty("ccs",Array<var>{});
        if(hasOscillatorPitch(kindIds[kind])){
            const auto reference=oscillatorPitchReference(m,kindIds[kind]);
            const OscillatorPitch pitch(reference);
            if(!m.hasProperty("pitchReference"))definition->setProperty("pitchReference",reference);
            if(!m.hasProperty("pitchOctave"))definition->setProperty("pitchOctave",pitch.octave);
            if(!m.hasProperty("pitchCents"))definition->setProperty("pitchCents",pitch.cents);
        }
        if(const auto* type=patchModuleType(m["kind"].toString())){
            for(const auto& spec:builtinControls)if(spec.supports(type->id) && !m.hasProperty(spec.key))
                definition->setProperty(spec.key,spec.scale==BuiltinControl::toggle?var(spec.initial!=0.):var(spec.initial));
        }
        if(kind==textMod){
            if(!m.hasProperty("text"))definition->setProperty("text","");
            if(!m.hasProperty("algorithmVersion"))definition->setProperty("algorithmVersion",1);
            if(!m.hasProperty("glide"))definition->setProperty("glide",0.);
            if(!m.hasProperty("chaos"))definition->setProperty("chaos",0.);
            if(!m.hasProperty("seed"))definition->setProperty("seed",1);
        }
        if(kind==randomMod && !m.hasProperty("bipolar"))definition->setProperty("bipolar",false);
        if(kind==bandSplit && !m.hasProperty("cuts"))definition->setProperty("cuts",Array<var>{250,2500});
        if(kind==osc){
            const AnalogOscillator::Settings defaults;
            const auto params=object({{"oscWave",AnalogOscillator::waveIds()[defaults.wave]},{"tune",defaults.coarseSemitones},
                {"fineTune",defaults.fineCents},{"detune",defaults.detune},{"pulseWidth",defaults.pulseWidth},
                {"sub",defaults.sub},{"warmth",defaults.warmth},{"outputDb",defaults.outputDb}});
            for(const auto& p:params.getDynamicObject()->getProperties())
                if(!m.hasProperty(p.name))definition->setProperty(p.name,p.value);
        }
        if(kind==macroOscillator){
            const MacroOscillator::Settings s;
            const auto params=object({{"macroModel",s.model},{"macroMode",MacroOscillator::modeIds()[(int)s.mode]},
                {"rootNote",s.rootNote},{"macroTune",s.tune},{"harmonics",s.harmonics},{"timbre",s.timbre},{"morph",s.morph},
                {"macroLevel",s.level},{"macroDecay",s.decay},{"lpgColour",s.colour},{"pitchEnvelope",s.pitchEnvelope},
                {"timbreEnvelope",s.timbreEnvelope},{"morphEnvelope",s.morphEnvelope},{"outputDb",s.outputDb}});
            for(const auto& p:params.getDynamicObject()->getProperties())
                if(!m.hasProperty(p.name))definition->setProperty(p.name,p.value);
        }
        if(kind==operatorFm){
            const OperatorSynth::Settings s;
            const auto defaults=object({{"operatorBank",s.bank},{"operatorVoice",s.voice},{"rootNote",s.rootNote},
                {"operatorTune",s.tune},{"brightness",s.brightness},{"feedbackOffset",s.feedback},
                {"muteMask",s.muteMask},{"triggerVelocity",s.triggerVelocity},{"outputDb",s.outputDb}});
            for(const auto& p:defaults.getDynamicObject()->getProperties())
                if(!m.hasProperty(p.name))definition->setProperty(p.name,p.value);
        }
        if(kind==scannerFx || kind==scanner8Fx){
            if(!m.hasProperty("scan"))definition->setProperty("scan",0.);
            if(!m.hasProperty("scanInverted"))definition->setProperty("scanInverted",false);
        }
        if(kind==imageScan)ImageScanner::completeDefinition(m);
        if(kind==phaseDispersionFx){
            const PhaseDispersion::Settings defaults;
            if(!m.hasProperty("dispersionHz"))definition->setProperty("dispersionHz",defaults.frequency);
            if(!m.hasProperty("dispersionAmount"))definition->setProperty("dispersionAmount",defaults.amount);
            if(!m.hasProperty("pinch"))definition->setProperty("pinch",defaults.pinch);
        }
        if(kind==altWarperFx){
            if(!m.hasProperty("warpMode"))definition->setProperty("warpMode","bendPlus");
            if(!m.hasProperty("warpAmount"))definition->setProperty("warpAmount",AltWarper::defaultAmount);
            if(!m.hasProperty("windowMs"))definition->setProperty("windowMs",AltWarper::defaultWindowMs);
            if(!m.hasProperty("points"))definition->setProperty("points",Array<var>{
                object({{"x",0.},{"y",0.}}),object({{"x",.35},{"y",.13}}),
                object({{"x",.70},{"y",.80}}),object({{"x",1.},{"y",1.}})});
        }
        if(kind==eqFx && !m.hasProperty("bands")){
            Array<var> bands;int id=0;
            for(int hz:{90,400,1600,6500})bands.add(object({{"id",++id},{"type","bell"},{"freqHz",hz}}));
            definition->setProperty("bands",bands);
        }
        if(kind==filter && !m.hasProperty("slope"))
            definition->setProperty("slope",MultimodeFilter::legacySlope(filterStyle(m),filterMode(m)));
        if((kind==transfer || kind==curve) && !m.hasProperty("points"))
            definition->setProperty("points",Array<var>{object({{"x",0.},{"y",0.}}),object({{"x",1.},{"y",1.}})});
        if(kind!=segments && kind!=curves)continue;
        int points=m["points"].size();
        if(!m.hasProperty("loopStart"))definition->setProperty("loopStart",0);
        if(!m.hasProperty("loopEnd"))definition->setProperty("loopEnd",jmax(1,points-2));
    }
    if(auto* routes=model["modRoutes"].getArray())for(auto& route:*routes){
        const auto key=route["key"].toString();
        if(isBuiltinRootParameter(key.toRawUTF8()) && route["label"]==var("Root Note")){
            for(const auto& target:*mods)if(target["id"]==route["to"] && builtinBinding(target,key).spec){
                route.getDynamicObject()->setProperty("label","Root");break;
            }
        }
        if(key=="tune" && route["label"]==var("Tune")){
            for(const auto& target:*mods)if(target["id"]==route["to"] && target["kind"]==var("osc")){
                route.getDynamicObject()->setProperty("label","Coarse");break;
            }
        }
        if(key!="mix" && key!="index")continue;
        const bool mixer=key=="mix";
        const auto label=route["label"].toString();
        if(label.isNotEmpty() && !(mixer?label==String::fromUTF8("混合输入"):isLegacyWavetablePositionLabel(label)))continue;
        for(const auto& target:*mods)if(target["id"]==route["to"] && target["kind"].toString()==(mixer?"modMixer":"wavetable")){
            route.getDynamicObject()->setProperty("label",mixer?"Mixer Input":"Position");
            break;
        }
    }
}
int Modulation::find(const String& id) const {
    for(int i=0;i<size();++i) if(nodes[i].id==id)return i;
    return -1;
}
Modulation::Modulation(const Slots& slots,const var& model,double rate,SampleBank* samples,const Modulation* previous,ImageBank* images)
    : fxTargets(slots.size()),sampleRate(rate) {
    lastTempo=tempo=numberOr(model,"bpm",120,20,400);
    const auto& definitions=list(model["mods"]);
    require(definitions.size()<=maxNodes,"Up to 128 built-in components are supported.");
    if(samples)samples->validateSize(model["mods"]);
    if(images)images->validateSize(model["mods"]);
    const auto& routes=list(model["modRoutes"]);
    require(routes.size()<=4096,"Too many modulation mappings.");
    routeBindings.reserve((size_t)routes.size());
    // Capture resolved patch-unit values while reading sparse definitions, including kind-specific defaults.
    std::map<String,NamedValueSet> parameterBases;
    for(const auto& route:routes)parameterBases.try_emplace(route["to"].toString());
    for(const auto& m:definitions){
        Node n; n.id=m["id"].toString();
        require(n.id.isNotEmpty() && !n.id.startsWithChar('@') && n.id!="IN" && n.id!="OUT"
            && effectIndex(slots,n.id)<0 && find(n.id)<0 && m["kind"].isString(),"Invalid component ID.");
        for(const auto& c:list(model["controls"]))require(c["id"].toString()!=n.id,"A control and a node share the same ID.");
        auto base=parameterBases.find(n.id);
        auto readNumber=[&](const char* key,double initial,double lo,double hi){
            const double value=numberOr(m,key,initial,lo,hi);
            if(base!=parameterBases.end())base->second.set(key,value);
            return value;
        };
        auto readDivision=[&](const char* key,double initial,double legacyMin,double legacyMax){
            const auto v=readNumber(key,initial,-4.,legacyMax);
            require(v>=legacyMin || (v<0 && beatEntry(v)),String("Invalid beat division: ")+key);
            return v;
        };
        n.kind=(Kind)choice(m,"kind",kindIds);
        if(n.kind>=lfo && n.kind<=randomMod)n.polaritySignals=std::make_unique<PolaritySignals>();
        OscillatorPitch pitch;
        if(hasOscillatorPitch(kindIds[n.kind])){
            const auto reference=numberOr(m,"pitchReference",oscillatorPitchReference(m,kindIds[n.kind]),-49,49);
            pitch=OscillatorPitch(reference);
            pitch.octave=readNumber("pitchOctave",pitch.octave,-OscillatorPitch::octaveLimit,OscillatorPitch::octaveLimit);
            pitch.cents=readNumber("pitchCents",pitch.cents,-OscillatorPitch::centLimit,OscillatorPitch::centLimit);
            require(pitch.octave==std::floor(pitch.octave),"Octave adjustment must be a whole number.");
        }
        require(!m.hasProperty("bypass") || m["bypass"].isBool(),"Invalid module bypass state.");
        n.bypassed=(bool)m["bypass"];
        if(n.kind==midiSource){
            require(list(m["gates"]).isEmpty(),"MIDI has no Gate input.");
            n.midi=std::make_unique<MidiSignals>();
            std::array<bool,128> used{};
            used[1]=true; // Modwheel
            for(const auto& value:list(m["ccs"])){
                const double cc=value;
                require((value.isInt() || value.isInt64() || value.isDouble()) && cc>=0 && cc<=127 && cc==std::floor(cc),
                        "CC must be an integer from 0 to 127.");
                require(!std::exchange(used[(int)cc],true),"This MIDI CC already has an output.");
                n.midi->ports.push_back(MidiSource::firstCC+(int)cc);
            }
        }
        if(const auto* type=patchModuleType(m["kind"].toString())){
            for(const auto& spec:builtinControls)if(spec.supports(type->id)){
                if(spec.scale==BuiltinControl::toggle){
                    require(!m.hasProperty(spec.key) || m[spec.key].isBool(),String("Invalid module switch: ")+spec.key);
                    if(base!=parameterBases.end())base->second.set(spec.key,m.getProperty(spec.key,spec.initial));
                }else {
                    const auto value=readNumber(spec.key,spec.initial,spec.low,spec.high);
                    require(!spec.discreteId() || value==std::floor(value),String("Invalid module choice: ")+spec.key);
                }
            }
            const auto old=previous?previous->find(n.id):-1;
            n.module=makePatchModule(*type,rate,m,old>=0 && previous->nodes[old].kind==n.kind?previous->patchModule(old):nullptr);
            n.moduleSignals=std::make_unique<ModuleSignals>();
            if(type->instrument || type->midiEffect || type->midiInput)n.oscMidiPath=upstreamMidiLinks(model,n.id);
        }
        if(n.kind==osc){
            require(list(m["gates"]).isEmpty(),"OSC takes MIDI input.");
            AnalogOscillator::Settings s;
            s.pitch=pitch;
            s.wave=(AnalogOscillator::Wave)choice(m,"oscWave",AnalogOscillator::waveIds());
            s.coarseSemitones=readNumber("tune",s.coarseSemitones,-48,48);
            s.fineCents=readNumber("fineTune",s.fineCents,-100,100);
            s.detune=readNumber("detune",s.detune,0,20);
            s.pulseWidth=readNumber("pulseWidth",s.pulseWidth,.05,.95);
            s.sub=readNumber("sub",s.sub,0,1);s.warmth=readNumber("warmth",s.warmth,0,1);
            s.outputDb=readNumber("outputDb",s.outputDb,-60,0);
            n.audioOsc=std::make_unique<AnalogOscillator>(rate,s);
            n.oscMidiPath=upstreamMidiLinks(model,n.id);
        }
        if(n.kind==macroOscillator){
            MacroOscillator::Settings s;
            s.pitch=pitch;
            const auto modelIndex=readNumber("macroModel",s.model,0,MacroOscillator::modelCount-1);
            const auto root=readNumber("rootNote",s.rootNote,0,120);
            require(modelIndex==std::floor(modelIndex) && root==std::floor(root),"Invalid macro oscillator model or root note.");
            s.model=(int)modelIndex;s.rootNote=(int)root;
            s.mode=(MacroOscillator::PlayMode)choice(m,"macroMode",MacroOscillator::modeIds());
            s.tune=readNumber("macroTune",s.tune,-48,48);
            s.harmonics=readNumber("harmonics",s.harmonics,0,1);s.timbre=readNumber("timbre",s.timbre,0,1);s.morph=readNumber("morph",s.morph,0,1);
            s.level=readNumber("macroLevel",s.level,0,1);s.decay=readNumber("macroDecay",s.decay,0,1);s.colour=readNumber("lpgColour",s.colour,0,1);
            s.pitchEnvelope=readNumber("pitchEnvelope",s.pitchEnvelope,-1,1);
            s.timbreEnvelope=readNumber("timbreEnvelope",s.timbreEnvelope,-1,1);
            s.morphEnvelope=readNumber("morphEnvelope",s.morphEnvelope,-1,1);
            s.outputDb=readNumber("outputDb",s.outputDb,-60,0);
            n.macroOsc=std::make_unique<MacroOscillator>(rate,s);
            n.oscMidiPath=upstreamMidiLinks(model,n.id);
        }
        if(n.kind==operatorFm){
            OperatorSynth::Settings s;
            s.pitch=pitch;
            const auto integer=[&](const char* key,int initial,int minimum,int maximum){
                const auto value=readNumber(key,initial,minimum,maximum);
                require(value==std::floor(value), String("Invalid Operator parameter: ")+key);
                return (int)value;
            };
            s.bank=integer("operatorBank",s.bank,0,OperatorSynth::maxBanks-1);
            s.voice=integer("operatorVoice",s.voice,0,OperatorSynth::programsPerBank-1);
            s.rootNote=integer("rootNote",s.rootNote,0,127);
            s.feedback=integer("feedbackOffset",s.feedback,-7,7);
            s.muteMask=integer("muteMask",s.muteMask,0,63);
            s.tune=readNumber("operatorTune",s.tune,-12,12);
            s.brightness=readNumber("brightness",s.brightness,-1,1);
            s.triggerVelocity=readNumber("triggerVelocity",s.triggerVelocity,0,1);
            s.outputDb=readNumber("outputDb",s.outputDb,-60,0);
            const auto old=previous?previous->find(n.id):-1;
            n.operatorSynth=std::make_unique<OperatorSynth>(rate,s,m["operatorBanks"],old<0?nullptr:previous->operatorSynth(old));
            n.oscMidiPath=upstreamMidiLinks(model,n.id);
        }
        if(const int count=Scanner::inputCountFor(m["kind"].toString());count>0){
            require(!m.hasProperty("scanInverted") || m["scanInverted"].isBool(),"Invalid Scan CV polarity.");
            require(list(m["gates"]).isEmpty(),"Scanner accepts Scan CV modulation.");
            n.scanner=std::make_unique<Scanner>(count,rate,quantum,readNumber("scan",0.,0.,1.),(bool)m["scanInverted"],n.bypassed);
        }
        if(n.kind==imageScan){
            n.imageScanner=std::make_unique<ImageScanner>(rate,m,images,n.bypassed);
            for(const auto& spec:builtinControls)if(spec.supports("imageScanner"))
                readNumber(spec.key,spec.initial,spec.low,spec.high);
        }
        if(n.kind==sampler || n.kind==tinySampler){
            n.player=std::make_unique<SamplePlayer>(m,rate,samples);
            readNumber("gainDb",0,-60,24);
            if(n.kind==sampler){
                readNumber("tune",0,-48,48);readNumber("keyTrack",1,0,1);
                readNumber("velocityAmount",1,0,1);readNumber("loopCrossfade",0,0,.5);
            }
        }
        if(n.kind==modMixer){
            n.outputDepth.reset(sampleRate,.005);
            n.outputDepth.setCurrentAndTargetValue(readNumber("outputDepth",1,-1,1));
        }
        n.name=m.getProperty("name",kindTitles[n.kind]).toString();
        n.attack=readNumber("attack",10,0,60000)*.001;
        n.decay=readNumber("decay",160,0,60000)*.001;
        n.sustain=readNumber("sustain",.65,0,1);
        n.release=readNumber("release",n.kind==spectrumFollower?160:200,0,60000)*.001;
        n.wave=choice(m,"wave",{"sine","triangle","saw","square"});
        n.sync=choice(m,"phaseMode",{"free","timeline","reset"});
        if(n.kind==triggerClock){
            n.mode=choice(m,"mode",{"free","retrig","envelope"});
            n.triggerPulse=choice(m,"outputMode",{"gate","trigger"})==1;
        }else if(n.kind==spectrumFollower){
            n.mode=choice(m,"mode",{"level","share"});
            n.lowHz=readNumber("lowHz",45,20,20000);n.highHz=readNumber("highHz",120,20,20000);
            n.floorDb=readNumber("floorDb",-48,-96,0);n.ceilingDb=readNumber("ceilingDb",-12,-96,0);
            require(n.lowHz<n.highHz && n.floorDb<n.ceilingDb,"Invalid Spectrum Follower range.");
            n.attackPole=n.attack>0?std::exp(-1./(sampleRate*n.attack)):0.;
            n.releasePole=n.release>0?std::exp(-1./(sampleRate*n.release)):0.;
            n.spectrum=std::make_shared<SpectrumFollower>(sampleRate);
            n.tapId=m.getProperty("listen","IN").toString();
            require(list(m["gates"]).isEmpty(),"Spectrum Follower accepts an audio tap.");
        }else if(n.kind==saturatorFx){
            Saturator::Settings s;
            s.driveDb=readNumber("driveDb",0,0,24);s.focus=readNumber("focus",0,-1,1);
            s.mix=readNumber("wetMix",1,0,1);s.outputDb=readNumber("outputDb",0,-24,12);
            require(list(m["gates"]).isEmpty(),"Saturator accepts audio and parameter modulation");
            const int old=previous && previous->sampleRate==rate?previous->find(n.id):-1;
            const auto* source=old>=0 && previous->power[previous->fxTargets.size()+1+old].baseOff==n.bypassed?previous->saturatorProcessor(old):nullptr;
            n.saturator=std::make_unique<Saturator>(rate,quantum,s,source);
        }else if(n.kind==eqFx){
            ParametricEQ::Bands bands;
            require(m["bands"].isArray() && m["bands"].size()<=4,"EQ accepts up to four bands");
            for(const auto& b:list(m["bands"])){
                const double id=numberOr(b,"id",0,1,4);
                require(id>=1 && std::floor(id)==id,"Invalid EQ band ID");
                auto& band=bands[(size_t)id-1];require(band.type==ParametricEQ::off,"Duplicate EQ band ID");
                band.type=(ParametricEQ::Type)(1+choice(b,"type",{"bell","lowShelf","highShelf","hp","lp","passiveLow"}));
                auto read=[&](const char* key,double initial,double lo,double hi){
                    const double v=numberOr(b,key,initial,lo,hi);
                    if(base!=parameterBases.end())base->second.set(eqBandKey((int)id-1,key),v);
                    return v;
                };
                band.freqHz=read("freqHz",1000,20,20000);band.gainDb=read("gainDb",0,-18,18);
                band.q=read("q",1,.2,12);band.boostDb=read("boostDb",0,0,18);band.attenDb=read("attenDb",0,0,18);
                const auto slope=numberOr(b,"slope",12,12,24);require(slope==12 || slope==24,"Invalid EQ slope");band.slope=(int)slope;
            }
            require(list(m["gates"]).isEmpty(),"EQ accepts audio and parameter modulation");
            n.eq=std::make_unique<ParametricEQ>(rate,bands);
        }else if(n.kind==reverbFx){
            StereoReverb::Settings s;
            s.preDelayMs=readNumber("preDelayMs",15,0,250);s.decaySec=readNumber("decaySec",1.8,.2,12);
            s.bloom=readNumber("bloom",.2,0,1);s.mix=readNumber("wetMix",.2,0,1);
            s.mixCurve=(TimeEffectMixCurve)choice(m,"mixCurve",{"linear","equalPower"});
            s.size=readNumber("roomSize",.5,0,1);s.damping=readNumber("damping",.35,0,1);
            s.modDepth=readNumber("modDepth",.15,0,1);
            require(list(m["gates"]).isEmpty(),"Reverb accepts audio and parameter modulation.");
            const int old=previous && previous->sampleRate==rate?previous->find(n.id):-1;
            const auto* source=old>=0 && previous->power[previous->fxTargets.size()+1+old].baseOff==n.bypassed?previous->reverbProcessor(old):nullptr;
            n.reverb=std::make_unique<StereoReverb>(rate,s,source);
        }else if(n.kind==delayFx){
            StereoDelay::Settings s;
            s.mode=(StereoDelay::Mode)choice(m,"mode",{"clean","digital","tape"});
            s.sync=choice(m,"timeBase",{"sync","free"})==0;
            s.beats=readDivision("division",.5,1./64,6.);
            const double heads=numberOr(m,"heads",1,1,7),bits=numberOr(m,"bits",12,8,16);
            require(heads==std::floor(heads) && (bits==8 || bits==12 || bits==16),"Invalid Delay heads or PCM resolution.");
            s.heads=(int)heads;s.bits=(int)bits;
            s.timeMs=readNumber("timeMs",250,1,3000);s.feedback=readNumber("feedback",.25,0,.9);
            s.mix=readNumber("wetMix",.2,0,1);s.age=readNumber("age",.25,0,1);
            s.mixCurve=(TimeEffectMixCurve)choice(m,"mixCurve",{"linear","equalPower"});
            s.bandwidth=readNumber("bandwidthHz",11000,1000,20000);
            require(list(m["gates"]).isEmpty(),"Delay accepts audio and parameter modulation.");
            const int old=previous && previous->sampleRate==rate?previous->find(n.id):-1;
            const auto* source=old>=0 && previous->power[previous->fxTargets.size()+1+old].baseOff==n.bypassed?previous->delayProcessor(old):nullptr;
            n.delay=std::make_unique<StereoDelay>(rate,s,source);
        }else if(n.kind==phaseDispersionFx){
            PhaseDispersion::Settings s;
            s.frequency=readNumber("dispersionHz",s.frequency,PhaseDispersion::minHz,PhaseDispersion::maxHz);
            s.amount=readNumber("dispersionAmount",s.amount,0.,1.);
            s.pinch=readNumber("pinch",s.pinch,0.,1.);
            require(list(m["gates"]).isEmpty(),"Phase Dispersion accepts audio and parameter modulation.");
            n.phaseDispersion=std::make_unique<PhaseDispersion>(rate,s,n.bypassed);
        }else if(n.kind==filter){
            const auto style=filterStyle(m);
            const auto mode=filterMode(m);
            const double slope=numberOr(m,"slope",MultimodeFilter::legacySlope(style,mode),12,24);
            require(slope==12 || slope==24,"Filter Slope must be 12 or 24 dB/oct.");
            n.audioFilter=std::make_unique<MultimodeFilter>(style,mode,rate,
                readNumber("cutoffHz",1000,20,20000),readNumber("resonance",.2,0,1),(int)slope,readNumber("inputGainDb",0,-24,24));
            require(list(m["gates"]).isEmpty(),"Filter accepts audio and parameter modulation.");
        }else n.mode=choice(m,"mode",{"once","hold","loop","pingpong"});
        n.bars=n.kind==randomMod && m["unit"].toString()=="bar";
        n.inBeats=!n.bars && choice(m,"unit",{"hz","beat"},n.kind==triggerClock?1:0)==1;
        n.rate=readNumber("rate",1,n.kind==randomMod?.02:.01,50);
        n.beats=readDivision("beats",1,n.kind==triggerClock?1./96:1./64,64);
        n.clockBeats=readDivision("clockBeats",1,1./64,64);
        n.offset=readNumber("phase",0,0,1);
        n.width=readNumber("width",.5,.01,.99);
        n.period=readNumber("duration",1000,1,60000)*.001;
        n.bipolar=n.imageScanner?(bool)m.getProperty("imageBipolar",true):!n.midi && (bool)m.getProperty("bipolar",n.kind!=randomMod);
        if(n.kind==textMod){
            readNumber("algorithmVersion",1,1,1);
            require(!m.hasProperty("text") || m["text"].isString(),"Invalid Text Modulator input.");
            n.text=std::make_shared<TextPattern>(m["text"].toString());
            n.glide=readNumber("glide",0,0,1);
            n.chaos=readNumber("chaos",0,0,1);
            n.bipolar=false;
        }
        if(n.kind==randomMod){
            n.correlation=readNumber("correlation",0,-1,1);
            n.randomSlew=readNumber("slew",0,0,1);
            n.amount=readNumber("amount",1,0,1);
        }
        n.index=readNumber("index",0,0,1);
        const double seed=readNumber("seed",1,0,2147483647);
        n.seed=(int)seed;
        require(n.kind!=textMod || seed==n.seed,"Text Modulator Seed must be an integer.");
        if(n.kind==randomMod)n.seed=n.id.hashCode();
        n.hold=readNumber("hold",35,0,2000)*.001;
        double ms=readNumber("smooth",n.kind==follower?12:0,0,2000);
        n.smoothing=ms==0?0:std::exp(-1./(sampleRate*.001*ms));
        n.high=Decibels::decibelsToGain(readNumber("threshold",-24,-96,0));
        n.hysteresisRatio=Decibels::decibelsToGain(-readNumber("hysteresis",6,.1,48));
        n.low=n.high*n.hysteresisRatio;
        const bool audioFollower=n.kind==follower || n.kind==spectrumFollower;
        if(audioFollower && m.hasProperty("listen") && m["listen"].toString()!="IN"){
            auto listen=m["listen"].toString();n.tap=listen.isEmpty()?-2:audioNodeIndex(slots,model,listen);
            require(n.tap!=-1,"The Follower audio source does not exist.");
        }
        if(audioFollower)n.tapPort=readOutputPort(m["listenPort"],n.tap>(int)slots.size()?utilityOutputs(definitions[n.tap-(int)slots.size()-1]):1);
        if(n.kind==segments || n.kind==curves || n.kind==transfer || n.kind==curve || n.kind==altWarperFx){
            const auto& points=list(m["points"]);
            require(points.size()>=2 && points.size()<=64,"A curve requires 2 to 64 breakpoints.");
            for(const auto& pt:points){
                require(pt.hasProperty("x") && pt.hasProperty("y"),"Missing breakpoint coordinates.");
                Point p{numberOr(pt,"x",0,0,1),numberOr(pt,"y",0,0,1),numberOr(pt,"bend",0,-1,1)};
                p.step=n.kind==transfer && (bool)pt["step"];
                require(n.points.empty() || p.x>n.points.back().x,"Breakpoints must be in chronological order.");n.points.push_back(p);
            }
            if(n.kind!=curve)require(n.points.front().x==0 && n.points.back().x==1,"The curve must span the entire input range.");
            if(n.kind==altWarperFx){
                require(list(m["gates"]).isEmpty(),"Alt Warper accepts audio and parameter modulation.");
                require(n.points.front().y==0 && n.points.back().y==1,"Alt Warper curve endpoints must be (0, 0) and (1, 1).");
                AltWarper::Algorithm algorithm{(AltWarper::Mode)choice(m,"warpMode",AltWarper::modeIds()),{}};
                const int last=(int)algorithm.curve.size()-1;
                for(int i=0;i<=last;++i)algorithm.curve[i]=(float)shape(n,(double)i/last);
                const auto amount=readNumber("warpAmount",AltWarper::defaultAmount,0,1);
                const auto window=readNumber("windowMs",AltWarper::defaultWindowMs,AltWarper::minWindowMs,AltWarper::maxWindowMs);
                n.altWarper=std::make_unique<AltWarper>(rate,algorithm,amount,window,n.bypassed);
            }else{
                n.loopStart=(int)readNumber("loopStart",0,0,points.size()-1);
                n.loopEnd=(int)readNumber("loopEnd",jmax(1,points.size()-2),0,points.size()-1);
            }
            if(n.kind==segments && n.mode!=0)
                require(n.loopStart<n.loopEnd && n.loopEnd<points.size()-1,"Hold and loop modes require a release segment.");
        }
        if(n.kind>=chebyshev){
            n.order=readNumber("order",1,1,32);
            n.drive=std::pow(10.,readNumber("driveDb",0,n.kind==transfer?-24.:0.,n.kind==transfer?24.:40.)/20.);
            n.interval=std::pow(10.,readNumber("stepDb",-60,-60,0)/20.);
            n.polarity=choice(m,"inputRange",{"bipolar","clip","reflect"});
            if(n.kind==chebyshev && (bool)m["dcBlock"])n.dcPole=std::exp(-MathConstants<double>::twoPi*2./sampleRate);
            n.antialias=n.kind!=chebyshev && n.kind!=curve && (bool)m.getProperty("aa",true);
            if(n.antialias){
                // A Transfer curve at unity drive can serve the whole Drive range.
                const double drive=n.drive;if(n.kind==transfer)n.drive=1.;
                constexpr int cells=8192;n.integral.resize(cells+1);
                double area=0,previous=0;
                for(int i=0;i<=cells;++i){
                    const double v=transferValue(n,2.*i/cells-1.);
                    if(i)area+=(previous+v)/cells;
                    n.integral[i]={v,area};previous=v;
                }
                n.drive=drive;
            }
        }
        nodes.push_back(std::move(n));
    }
    std::set<int> selectorFilters;
    for(const auto& item:list(model["panelWidgets"])){
        if(item["kind"].toString()=="modulationScope"){
            const int index=find(item["source"].toString());
            if(index>=0){
                auto& node=nodes[index];
                const int port=valuePort(definitions[index],item["sourcePort"]);
                auto& trace=node.traceFor(port);
                if(!trace)trace=std::make_unique<PanelTrace>();
            }
        }else if(item["kind"].toString()=="modeSelector" && item["key"].toString()=="mode"){
            const int index=find(item["node"].toString());
            if(index>=0 && nodes[index].audioFilter && selectorFilters.insert(index).second)nodes[index].audioFilter->prepareModeSelection();
        }
    }
    for(int i=0;i<size();++i){
        auto& n=nodes[i];std::set<std::tuple<String,int,int>> seen;
        if(n.kind==invert)require(list(definitions[i]["gates"]).isEmpty(),"Invert accepts only a modulation input.");
        for(const auto& gate:list(definitions[i]["gates"])){
            auto id=gateSourceId(gate);
            const int source=find(id);
            const auto* origin=source>=0?patchModule(source):nullptr;
            require(!origin || origin->type.gates.size()!=0,"Select a Gate output.");
            require(!n.module || n.module->type.triggers.size()!=0,"This module has no Gate input.");
            const int fromPort=readOutputPort(gate["fromPort"],origin?(int)origin->type.gates.size():1);
            const int toPort=readOutputPort(gate["toPort"],n.module?(int)n.module->type.triggers.size():1);
            require(seen.emplace(id,fromPort,toPort).second,"Duplicate gate source.");
            if(n.kind==textMod)require(source>=0 && nodes[source].kind==triggerClock,"Text Modulator requires a Trigger clock.");
            if(n.imageScanner)require(source>=0 && nodes[source].kind==triggerClock,"Connect a Trigger output to Image Scanner.");
            if(n.kind==triggerClock)require(!id.startsWithChar('@') && find(id)<0,"A Trigger source must be a Panel button.");
            if(id=="@beat" || id=="@play"){
                require(!n.module,"Use a Trigger output for this module.");
                if(id=="@beat")n.clock=true;else n.play=true;
                continue;
            }
            if(source>=0){
                if(nodes[source].kind==triggerClock && !n.module){
                    require(n.player || n.macroOsc || n.operatorSynth || n.imageScanner || n.kind==textMod || n.kind<=segments || (n.kind>=lfo && n.kind<=randomMod),"This module does not accept Trigger.");
                    require(n.timingSource<0,"A module can follow one Trigger clock.");n.timingSource=source;
                }else require(origin || nodes[source].midi || nodes[source].kind==follower || nodes[source].kind==triggerClock,"Select a Gate output.");
                n.gates.push_back({id,source,false,fromPort,toPort});continue;
            }
            bool found=false;
            for(const auto& c:list(model["controls"]))if(c["id"].toString()==id && c["type"].toString()=="button"){
                n.gates.push_back({id,-1,(double)c["value"]==(double)c["max"],fromPort,toPort});found=true;break;
            }
            require(found,"Gate source unavailable.");
        }
    }
    power.resize(slots.size()+1+nodes.size());
    for(size_t i=0;i<slots.size();++i)power[i].baseOff=power[i].off=slots[i]->bypass;
    for(size_t i=0;i<nodes.size();++i)power[slots.size()+1+i].baseOff=power[slots.size()+1+i].off=nodes[i].bypassed;
    const auto powerIndex=[&](const String& id){
        const int fx=effectIndex(slots,id);
        if(fx>=0)return fx;
        const int mod=find(id);
        require(mod>=0,"On/Off target unavailable.");
        return (int)slots.size()+1+mod;
    };
    for(const auto& control:list(model["controls"]))for(const auto& m:list(control["maps"]))
        if(m["key"]==var(powerKey))power[powerIndex(m["node"].toString())].mapped=true;
    const MixerInputs mixerInputs(routes);
    for(const auto& r:routes){
        int src=find(r["from"].toString());auto dest=r["to"].toString(),key=r["key"].toString();
        const auto* module=src>=0?patchModule(src):nullptr;
        require(src>=0 && (module?module->type.values.size()!=0:(!isAudioOnly(src) || operatorSynth(src) || imageScanner(src)))
            && nodes[src].kind!=triggerClock && r.hasProperty("depth"),"Invalid modulation source or depth.");
        const int port=valuePort(definitions[src],r["fromPort"]);
        const auto polarity=routePolarity(r,src);
        const auto matches=[&](const Source& s){return s.index==src && s.port==port;};
        if(key==powerKey){
            const auto index=powerIndex(dest);
            auto& target=power[index];
            require(std::none_of(target.sources.begin(),target.sources.end(),matches),"Duplicate On/Off mapping.");
            target.mapped=true;
            routeBindings.push_back({RouteBinding::power,index,target.sources.size()});
            target.sources.push_back({src,numberOr(r,"depth",1,-1,1),port,polarity});
            continue;
        }
        const int destMod=find(dest);
        if(destMod>=0 && ((key=="input" && (nodes[destMod].kind==invert || nodes[destMod].kind>=chebyshev)) ||
                         (key=="scanCv" && nodes[destMod].scanner))){
            auto& inputs=nodes[destMod].mixInputs;
            require(inputs.empty(),"This module accepts one modulation input.");
            routeBindings.push_back({RouteBinding::input,destMod,inputs.size()});
            inputs.push_back({src,numberOr(r,"depth",1,-1,1),port,polarity});continue;
        }
        if(destMod>=0 && ((nodes[destMod].kind==modMixer && key=="mix") || (nodes[destMod].kind==gain && key=="amplitude"))){
            auto& inputs=nodes[destMod].mixInputs;
            require(std::none_of(inputs.begin(),inputs.end(),matches),"Duplicate modulation input.");
            const double depth=numberOr(r,"depth",1,-1,1);
            const bool audible=key!="mix" || mixerInputs.audible(r);
            routeBindings.push_back({RouteBinding::input,destMod,inputs.size(),audible});
            inputs.push_back({src,audible?depth:0.,port,polarity});continue;
        }
        int ti=0;while(ti<(int)targets.size() && (targets[ti].node!=dest || targets[ti].key!=key))++ti;
        if(ti==(int)targets.size()){
            Target t;t.node=dest;t.key=key;t.effect=effectIndex(slots,dest);
            if(t.effect>=0){
                const auto& slot=*slots[t.effect];auto& params=slot.fx->getParameters();
                t.bypassed=slot.bypass;
                for(int p=0;p<params.size();++p)if(Chain::parameterKey(slot,p)==key){t.parameter=params[p];break;}
                require(t.parameter!=nullptr && t.parameter->isAutomatable(),"The target parameter does not support modulation.");
                t.steps=t.parameter->isDiscrete()?t.parameter->getNumSteps():0;
                fxTargets[t.effect].push_back(ti);
            }else{
                require(destMod>=0 && (!isAudioOnly(destMod) || patchModule(destMod) || imageScanner(destMod) || isBuiltinInstrument(destMod) || isFilter(destMod) || phaseDispersionProcessor(destMod) || delayProcessor(destMod) || reverbProcessor(destMod) || eqProcessor(destMod) || saturatorProcessor(destMod) || altWarperProcessor(destMod)),"Modulation target unavailable.");
                t.mod=destMod;
                auto& node=nodes[t.mod];
                t.binding=builtinBinding(definitions[t.mod],key);
                const auto* spec=t.binding.spec;
                require(spec,"Modulation parameter unavailable.");
                if(node.module)node.module->connectParameter(spec->key);
                if(spec->scale==BuiltinControl::point)t.physicalBase=node.points[t.binding.element].y;
                else if(key=="bipolar")t.physicalBase=node.bipolar?1.:0.;
                else {
                    const auto& values=parameterBases.at(dest);
                    require(values.contains(key),"Missing modulation parameter base.");
                    t.physicalBase=values[key];
                }
                t.base=spec->toNormalized(t.physicalBase);
                t.lastApplied=t.base;
                t.bypassed=node.bypassed;
                node.parameterTargets.push_back(ti);
            }
            targets.push_back(std::move(t));
        }
        auto& sources=targets[ti].sources;
        require(std::none_of(sources.begin(),sources.end(),matches),"Duplicate modulation mapping.");
        routeBindings.push_back({RouteBinding::target,ti,sources.size()});
        sources.push_back({src,numberOr(r,"depth",0,-1,1),port,polarity});
        const auto offsets=modulationOffsets(sources.back());
        targets[ti].minOffset+=offsets.getStart();
        targets[ti].maxOffset+=offsets.getEnd();
    }
    bindPanel(model);
    waveBank();
}
Modulation::RoutePolarity Modulation::routePolarity(const var& definition,int source) const {
    if(!definition.hasProperty("polarity"))return RoutePolarity::inherit;
    const auto& polarity=definition["polarity"];
    require(nodes[source].polaritySignals && (polarity==var("bipolar") || polarity==var("unipolar")),
        "Invalid LFO mapping polarity.");
    return polarity==var("bipolar")?RoutePolarity::bipolar:RoutePolarity::unipolar;
}
void Modulation::editRoute(int index,const var& definition){
    const auto& binding=routeBindings[(size_t)index];
    auto& source=(binding.group==RouteBinding::target?targets[binding.owner].sources:
                  binding.group==RouteBinding::power?power[binding.owner].sources:nodes[binding.owner].mixInputs)[binding.source];
    const auto polarity=routePolarity(definition,source.index);
    const double depth=numberOr(definition,"depth",0,-1,1);
    source.depth=binding.audible?depth:0.;
    source.polarity=polarity;
    if(binding.group!=RouteBinding::target)return;
    auto& target=targets[binding.owner];
    target.minOffset=target.maxOffset=0;
    for(const auto& route:target.sources){
        const auto offsets=modulationOffsets(route);
        target.minOffset+=offsets.getStart();
        target.maxOffset+=offsets.getEnd();
    }
}
void Modulation::dependencies(std::vector<std::vector<int>>& deps,const std::vector<int>& stages) const {
    for(int i=0;i<size();++i){
        if(nodes[i].tap>=0)deps[stages[i]].push_back(nodes[i].tap);
        for(const auto& g:nodes[i].gates)if(g.source>=0)deps[stages[i]].push_back(stages[g.source]);
        for(const auto& s:nodes[i].mixInputs)deps[stages[i]].push_back(stages[s.index]);
    }
    for(int i=0;i<(int)power.size();++i)for(const auto& source:power[i].sources){
        deps[i].push_back(stages[source.index]);
        const int mod=i-(int)fxTargets.size()-1;
        if(mod>=0 && stages[mod]!=i)deps[stages[mod]].push_back(stages[source.index]);
    }
    for(const auto& t:targets)for(const auto& s:t.sources){
        deps[t.effect>=0?t.effect:stages[t.mod]].push_back(stages[s.index]);
        if(t.mod>=0 && isShaper(t.mod)){
            const int audioStage=(int)fxTargets.size()+1+t.mod;
            if(audioStage!=stages[t.mod])deps[audioStage].push_back(stages[s.index]);
        }
    }
}
Modulation::~Modulation(){
    for(auto& t:targets)if(t.listener)t.parameter->removeListener(t.listener.get());
}
double Modulation::shape(const Node& n,double x) {
    auto end=std::lower_bound(n.points.begin()+1,n.points.end(),x,[](const Point& p,double v){return p.x<v;});
    if(end==n.points.end())return n.points.back().y;
    const auto& a=*(end-1);
    if(a.step && x<end->x)return a.y;
    return jmap(shaped(jlimit(0.,1.,(x-a.x)/(end->x-a.x)),a.bend),a.y,end->y);
}
double Modulation::transferValue(const Node& n,double x){
    switch(n.kind){
        case chebyshev:{
            const int harmonic=(int)n.order;
            const double angle=std::acos(x),fraction=n.order-harmonic;
            return jmap(fraction,std::cos(harmonic*angle),std::cos((harmonic+1)*angle));
        }
        case distortion:return n.drive*x/(1.+(n.drive-1.)*std::abs(x));
        case hardClip:return jlimit(-1.,1.,n.drive*x);
        case quantizer:return jlimit(-1.,1.,std::round(x/n.interval)*n.interval);
        case wavefolder:return 1.-std::abs(4.*unit((n.drive*x+1.)*.25)-2.);
        case transfer:
            if(n.polarity==1)return shape(n,jlimit(0.,1.,x*n.drive));
            if(n.polarity==2)return (x<0?-1.:1.)*shape(n,jmin(1.,std::abs(x)*n.drive));
            return 2.*shape(n,.5+.5*jlimit(-1.,1.,x*n.drive))-1.;
        case curve:return 2.*shape(n,.5+.5*x)-1.;
        default:return x;
    }
}
double Modulation::shaperPrimitive(const Node& n,double x){
    // First-order ADAA uses an antiderivative evaluated at both input samples
    // with the current parameters, including during a panel Snapshot transition.
    if(!n.shapeEdited || n.kind==transfer){
        const double scale=n.kind==transfer?n.drive:1.,v=x*scale;
        if(v<=-1.)return (v+1.)*n.integral.front().value/scale;
        if(v>=1.)return (n.integral.back().area+(v-1.)*n.integral.back().value)/scale;
        const int cells=(int)n.integral.size()-1;
        const double pos=(v+1.)*.5*cells;
        const int i=jmin(cells-1,(int)pos);
        const double t=pos-i;
        const auto& a=n.integral[i];
        return (a.area+t*(2.*a.value+t*(n.integral[i+1].value-a.value))/cells)/scale;
    }
    const double a=std::abs(x);
    switch(n.kind){
        case distortion:{
            const double u=(n.drive-1.)*a;
            if(u<.0001)return .5*n.drive*a*a*(1.-2.*u/3.+.5*u*u);
            return n.drive*(u-std::log1p(u))/((n.drive-1.)*(n.drive-1.));
        }
        case hardClip:return a*n.drive<=1.?.5*n.drive*a*a:a-.5/n.drive;
        case quantizer:{
            const double step=n.interval,k=std::floor(a/step+.5);
            return .5*step*step*k*(k-1.)+jmin(1.,k*step)*(a-(k-.5)*step);
        }
        case wavefolder:{
            const double t=std::fmod(a*n.drive,4.);
            if(t<=1.)return .5*t*t/n.drive;
            if(t<=3.)return (1.-.5*(t-2.)*(t-2.))/n.drive;
            return .5*(t-4.)*(t-4.)/n.drive;
        }
        default:return 0.;
    }
}
double Modulation::renderShaper(const Node& n,ShaperHistory& r,double x){
    double value=n.antialias && r.started && std::abs(x-r.previousInput)>1.e-5
        ?(shaperPrimitive(n,x)-shaperPrimitive(n,r.previousInput))/(x-r.previousInput):transferValue(n,x);
    if(n.dcPole>0){
        const double filtered=r.started?value-r.dcInput+n.dcPole*r.dcOutput:0.;
        r.dcInput=value;r.dcOutput=filtered;value=filtered;
    }
    r.previousInput=x;r.started=true;
    return jlimit(-1.,1.,value);
}
void Modulation::renderShaperAudio(int index,AudioBuffer<float>& audio,int count){
    auto& n=nodes[index];
    for(int i=0;i<count;++i){
        applyBuiltinTargets(index,i);
        for(int ch=0;ch<2;++ch){
            auto* data=audio.getWritePointer(ch);
            data[i]=(float)renderShaper(n,n.audioHistory[ch],jlimit(-1.,1.,(double)data[i]));
        }
    }
}
void Modulation::applyVca(int index,AudioBuffer<float>& audio,int count,AudioBuffer<float>* dry) const {
    const auto& n=nodes[index];
    if(n.kind!=gain || n.mixInputs.empty())return;
    auto* left=audio.getWritePointer(0);auto* right=audio.getWritePointer(1);
    const int dryChannels=dry?dry->getNumChannels():0;
    auto* drySamples=dry?dry->getArrayOfWritePointers():nullptr;
    for(int i=0;i<count;++i){
        double cv=0;
        for(const auto& input:n.mixInputs)cv+=input.depth*sourceSample(input,i);
        const float amplitude=(float)jlimit(0.,1.,cv);
        left[i]*=amplitude;right[i]*=amplitude;
        for(int ch=0;ch<dryChannels;++ch)drySamples[ch][i]*=amplitude;
    }
}
void Modulation::renderScanner(int index,AudioBuffer<float>& output,int count,bool observe){
    const auto& node=nodes[index];
    const auto* cv=node.mixInputs.empty()?nullptr:&node.mixInputs.front();
    const float* signal=nullptr;
    std::array<float,quantum> portSignal;
    if(cv){
        const auto& source=nodes[cv->index];
        signal=source.signal.data();
        if(source.midi || source.moduleSignals || cv->polarity!=RoutePolarity::inherit){
            for(int i=0;i<count;++i)portSignal[i]=sourceSample(*cv,i);
            signal=portSignal.data();
        }
    }
    node.scanner->process(output,count,signal,cv?cv->depth:0.,observe);
}
void Modulation::renderImageScanner(int index,AudioBuffer<float>& buffer,int count,const ModClock& clock,bool observe){
    auto& node=nodes[index];
    const auto* trigger=node.timingSource<0?nullptr:&nodes[node.timingSource].riseSignal;
    auto* left=buffer.getWritePointer(0);
    for(int i=0;i<count;++i){
        applyBuiltinTargets(index,i);
        const bool reset=node.run.pending>0 || (trigger && (*trigger)[i]);
        if(node.run.pending>0)--node.run.pending;
        node.imageScanner->frame(left[i],node.signal[i],reset,observe);
    }
    buffer.copyFrom(1,0,buffer,0,0,count);
    node.run.level=node.signal[count-1];
    if(node.panelTrace)node.panelTrace->feed(node.signal.data(),count,clock.bpm*(PanelTrace::buckets/4)/(60.*sampleRate));
}
void Modulation::readScanner(int index,Scanner::Reading& reading,bool fresh){
    const auto& node=nodes[index];
    reading.modulated=!node.mixInputs.empty();
    const auto offsets=node.bypassed || node.mixInputs.empty()?Range<double>{}:modulationOffsets(node.mixInputs.front());
    node.scanner->read(reading,fresh,offsets);
}
double Modulation::envelope(Node& n,bool gate,bool trigger) {
    auto& r=n.run;
    bool hit=n.timingSource>=0 || n.kind==ad || (n.kind==segments && n.mode==0)?trigger:gate&&!r.gate;
    if(n.kind==segments){
        if(hit){r.stage=1;r.path=0;r.direction=1;}
        double end=n.points[(size_t)n.loopEnd].x;
        if(n.mode!=0 && r.gate && !gate && r.stage==1){r.stage=2;r.releaseLevel=r.level;r.path=end;r.direction=1;}
        if(r.stage==0)return 0;
        r.curvePosition=r.path;
        double y=shape(n,r.path);
        if(r.stage==2 && r.path<=n.points[n.loopEnd+1].x){
            const auto& next=n.points[n.loopEnd+1];double t=(r.path-end)/(next.x-end);
            y=jmap(shaped(jlimit(0.,1.,t),n.points[n.loopEnd].bend),r.releaseLevel,next.y);
        }
        double stride=1./(sampleRate*n.period);
        if(r.path>=1 && r.direction>0){r.stage=0;return y;}
        r.path+=r.direction*stride;
        if(r.stage==1 && gate && n.mode!=0){
            double begin=n.points[n.loopStart].x, span=end-begin;
            if(n.mode==1)r.path=jmin(r.path,end);
            else if(r.path>=end || (r.direction<0 && r.path<=begin)){
                if(n.mode==2)r.path=begin+unit((r.path-begin)/span)*span;
                else{
                    double u=unit(((r.direction>0?r.path-begin:2*span-(r.path-begin))/(2*span)))*2;
                    r.direction=u<1?1:-1;r.path=begin+(u<1?u:2-u)*span;
                }
            }
        }
        r.path=jlimit(0.,1.,r.path);return y;
    }
    if(hit){r.stage=1;r.start=r.level;r.progress=0;}
    if(n.kind!=ad && r.gate && !gate){r.stage=4;r.start=r.level;r.progress=0;}
    if(r.stage==0)return 0;
    if(r.stage==3)return n.kind==ar?1:n.sustain;
    double seconds=r.stage==1?n.attack:r.stage==4?n.release:n.decay;
    double dest=r.stage==1?1:r.stage==2 && n.kind==adsr?n.sustain:0;
    r.progress=jmin(1.,r.progress+(seconds>0?1./(seconds*sampleRate):1.));
    double y=jmap(r.progress,r.start,dest);
    if(r.progress>=1-1.e-12){
        r.stage=r.stage==1?(n.kind==ar?3:2):r.stage==2 && n.kind==adsr?3:0;
        r.progress=0;r.start=dest;
    }
    return y;
}
void Modulation::renderTrigger(Node& n,const ModClock& c,int sample,int offset,bool restart,bool& gate,bool& hit){
    auto& r=n.run;
    const double hz=n.inBeats?c.bpm/(60*beatLength(n.beats,c.beatsPerBar)):n.rate;
    n.clockIntervals[sample]=1./hz;
    double position;
    if(n.mode==0){
        const double elapsed=c.playing?offset/sampleRate:0.;
        position=n.inBeats?(c.beat+elapsed*c.bpm/60)/beatLength(n.beats,c.beatsPerBar):(c.seconds+elapsed)*hz;
    }else{
        if(restart){r.phase=0;r.stage=1;}
        if(!r.stage){
            n.positions[sample]=std::numeric_limits<double>::quiet_NaN();gate=hit=false;return;
        }
        position=r.phase;
        r.phase+=hz/sampleRate;
    }
    n.positions[sample]=position;
    if(n.mode==2)position=jmin(1.,position);
    const auto cycle=(int64)std::floor(position+1.e-10);
    const bool running=n.mode!=0 || c.playing;
    const bool high=running && (n.mode==2?position<1.:position-cycle<.5);
    hit=high && (!r.clockGate || cycle!=r.lastClockStep || (n.mode!=0 && restart));
    r.clockGate=high;
    r.lastClockStep=cycle;
    gate=n.triggerPulse?hit:high;
}
double Modulation::renderText(Node& n,const ModClock& c,int sample) {
    auto& r=n.run;
    r.curvePosition=-1;
    if(n.timingSource<0)return 0.;
    const auto& clock=nodes[n.timingSource];
    const double position=clock.positions[sample];
    if(!std::isfinite(position)){r.textRunning=false;return 0.;}
    const auto tick=(int64)std::floor(position+1.e-10);
    const bool restart=clock.mode!=0 && tick==0 && clock.riseSignal[sample];
    const bool seek=r.clockSeen && tick<r.lastClockStep;
    if(restart || seek || tick!=r.lastClockStep)r.textEntryValue.reset();
    if(restart || seek)r.textOrigin=0;
    if(n.waitingForWrap){
        const auto length=(int64)n.previousText->values.size();
        const bool wrap=length>0 && std::floor(double(tick-r.textOrigin)/length)!=std::floor(double(r.lastClockStep-r.textOrigin)/length);
        if(restart || seek || !r.textRunning || length==0 || (wrap && clock.mode!=2)){
            n.waitingForWrap=false;
            n.cachedChaos=-1;
            r.textEntryValue=r.level;
            r.textOrigin=seek?0:tick;
        }
    }
    r.clockSeen=true;r.lastClockStep=tick;
    const auto& pattern=*(n.waitingForWrap?n.previousText:n.text);
    const auto& steps=pattern.values;
    const auto count=(int64)steps.size();
    r.textRunning=count>0 && (clock.mode!=0 || c.playing);
    if(count==0)return 0.;
    const auto local=tick-r.textOrigin;
    const bool endpoint=clock.mode==2 && local>=count;
    const auto index=endpoint?count-1:((local%count)+count)%count;
    const double phase=endpoint?1.:jlimit(0.,1.,position-double(tick));
    // A queued edit already has its own preview. Show the cursor once it is audible.
    if(!n.waitingForWrap)r.curvePosition=(index+phase)/double(count);
    const auto ordinal=endpoint?count-1:local;
    r.textCycleStart=ordinal-index;
    if(n.chaos>0){
        if(n.cachedChaos!=n.chaos || n.chaosTick!=ordinal){
            const auto shape=pattern.stepAt((size_t)index,ordinal,n.chaos,n.seed);
            const auto previous=(size_t)((index+count-1)%count);
            n.chaosFrom=pattern.stepAt(previous,ordinal-1,n.chaos,n.seed).last;
            n.chaosFirst=shape.first;n.chaosLast=shape.last;n.chaosSpan=shape.firstSpan;
            n.chaosTick=ordinal;n.cachedChaos=n.chaos;
        }
        const bool second=n.chaosSpan<1. && phase>=n.chaosSpan;
        const double target=second?n.chaosLast:n.chaosFirst;
        if(n.glide==0)return target;
        const double progress=second?(phase-n.chaosSpan)/(1.-n.chaosSpan):phase/n.chaosSpan;
        const double from=second?n.chaosFirst:r.textEntryValue.value_or(n.chaosFrom);
        return jmap(jmin(1.,progress/n.glide),from,target);
    }
    if(n.glide==0)return steps[(size_t)index];
    const auto previous=(index+count-1)%count;
    return jmap(jmin(1.,phase/n.glide),r.textEntryValue.value_or(steps[(size_t)previous]),steps[(size_t)index]);
}
double Modulation::randomValue(Node& n,bool hit,double interval){
    auto& r=n.run;
    if(hit){
        const auto draw=randomStep(n.seed,r.step++);
        const auto previous=r.randomTarget;
        const auto feedback=n.correlation<0?1.-previous:previous;
        r.randomTarget=r.step==1?draw:jmap(std::abs(n.correlation),draw,feedback);
        r.randomFrom=r.step==1?r.randomTarget:r.heldValue;
        r.randomProgress=0;
    }
    if(r.step==0)return std::numeric_limits<double>::quiet_NaN();
    r.randomProgress=n.randomSlew==0?1.:jmin(1.,r.randomProgress+1./(sampleRate*interval*n.randomSlew));
    const auto t=r.randomProgress;
    r.heldValue=jmap(t*t*(3.-2.*t),r.randomFrom,r.randomTarget);
    return r.heldValue;
}
double Modulation::oscillator(Node& n,bool trigger,const ModClock& c,int offset,int sample) {
    auto& r=n.run; double dt=1./sampleRate,position=r.phase;
    bool endpoint=false,triggeredRandom=n.sync==2;
    if(n.timingSource>=0){
        const auto& source=nodes[n.timingSource];position=source.positions[sample];
        if(!std::isfinite(position))return position;
        if(source.mode==2)position=jmin(1.,position);
        endpoint=source.mode==2 && position>=1.;
        triggeredRandom=source.mode!=0;
        if(triggeredRandom && trigger && n.kind==sampleHold)++r.step;
    }else if(n.sync==1){
        double t=c.playing?offset*dt:0;
        position=n.inBeats?(c.beat+t*c.bpm/60)/beatLength(n.beats,c.beatsPerBar):(c.seconds+t)*n.rate;
    }else if(n.sync==2 && trigger){r.phase=position=0;if(n.kind==sampleHold)++r.step;}
    double p=endpoint && (n.offset==0 || n.offset==1)?1.:unit(position+n.offset), value=0;
    if(n.kind==sampleHold){
        int64 step=triggeredRandom?r.step:(int64)std::floor(position+n.offset);
        value=randomStep(n.seed,step);
        r.heldValue=value+n.smoothing*(r.heldValue-value);value=r.heldValue;
    }else if(n.kind==curves){r.curvePosition=p;value=shape(n,p);}
    else if(n.kind==wavetable)value=tableSample(n.index,p);
    else value=wave(n.wave,p);
    if(n.timingSource<0 && n.sync!=1)r.phase+=(n.inBeats?c.bpm/(60*beatLength(n.beats,c.beatsPerBar)):n.rate)*dt;
    return value;
}
void Modulation::renderNode(int index,int count,const float* left,const float* right,const ModClock& c,int offset) {
    auto& n=nodes[index];auto& r=n.run;
    const auto traceStep=c.bpm*(PanelTrace::buckets/4)/(60.*sampleRate);
    if(n.bypassed && n.kind<chebyshev && n.kind!=modMixer && n.kind!=invert){
        r.level=0;r.gate=false;r.pending=0;
        std::fill_n(n.signal.begin(),count,0.f);
        if(n.polaritySignals)for(auto& signal:*n.polaritySignals)std::fill_n(signal.begin(),count,0.f);
        std::fill_n(n.gateSignal.begin(),count,false);
        std::fill_n(n.riseSignal.begin(),count,false);
        if(n.kind==triggerClock){
            r.clockGate=false;
            std::fill_n(n.positions.begin(),count,std::numeric_limits<double>::quiet_NaN());
            std::fill_n(n.clockIntervals.begin(),count,n.inBeats?60.*beatLength(n.beats,c.beatsPerBar)/c.bpm:1./n.rate);
        }
        if(n.panelTrace)n.panelTrace->feed(n.signal.data(),count,traceStep);
        return;
    }
    for(int i=0;i<count;++i){
        if(!n.player)applyBuiltinTargets(index,i);
        bool gate=false,hit=false;
        if(n.kind>=chebyshev){
            if(n.mixInputs.empty())r.level=0;
            else{
                const auto& input=n.mixInputs.front();
                const double x=jlimit(-1.,1.,input.depth*sourceSample(input,i));
                r.curvePosition=n.kind==transfer && n.polarity!=0?jlimit(0.,1.,n.drive*(n.polarity==2?std::abs(x):x)):.5+.5*jlimit(-1.,1.,x*(n.kind==transfer?n.drive:1.));
                r.level=n.bypassed?x:renderShaper(n,r.shaper,x);
            }
        }else if(n.kind==textMod){
            r.level=renderText(n,c,i);
        }else if(n.kind==invert){
            const auto& inputs=n.mixInputs;
            const double x=inputs.empty()?0.:inputs.front().depth*sourceSample(inputs.front(),i);
            r.level=n.bypassed?x:-x;
        }else if(n.kind==modMixer){
            double value=0;for(const auto& s:n.mixInputs)value+=(n.bypassed?1.:s.depth)*sourceSample(s,i);
            r.level=jlimit(-1.,1.,value)*(n.bypassed?1.:n.outputDepth.getNextValue());
        }else if(n.kind==spectrumFollower){
            const double target=n.spectrum->push(left?left[i]:0.f,right?right[i]:0.f,jmin(n.lowHz,n.highHz-.1),n.highHz,n.mode==1,n.floorDb,n.ceilingDb);
            const double pole=target>r.level?n.attackPole:n.releasePole;
            r.level=target+pole*(r.level-target);
        }else if(n.kind==follower){
            double level=left?jlimit(0.,1.,(double)jmax(std::abs(left[i]),std::abs(right[i]))):0;
            r.level=level+n.smoothing*(r.level-level);
            if(r.level>=n.high)r.threshold=true;
            if(r.threshold && r.level>=n.low)r.holdSamples=(int)(sampleRate*n.hold);
            else if(r.holdSamples>0)--r.holdSamples;
            else r.threshold=false;
            gate=r.threshold;hit=gate&&!r.gate;
        }else if(n.kind==triggerClock){
            const bool restart=(i==0 && c.transportStarted) || r.pending>0;
            if(r.pending)--r.pending;
            renderTrigger(n,c,i,offset+i,restart,gate,hit);
            r.level=gate?1.:0.;
        }else{
            if(n.timingSource>=0){
                // A connected clock owns timing. Stored legacy gates resume on disconnect.
                const auto& source=nodes[n.timingSource];
                gate=source.gateSignal[i];hit=source.riseSignal[i];
                if(n.player){hit|=r.pending>0;gate|=r.manual||hit;}
                r.pending=0;
            }else{
                if(r.pending){hit=true;--r.pending;}
                gate=r.manual;
                for(const auto& g:n.gates){
                    if(g.source<0)gate|=g.level;
                    else{gate|=sourceGate(g,i,false);hit|=sourceGate(g,i,true);}
                }
                if(n.play){gate|=c.playing;hit|=c.playing&&!r.playing;}
                if(n.clock){
                    double beat=c.beat+(c.playing?(offset+i)*c.bpm/(60*sampleRate):0);
                    double cycle=beat/beatLength(n.clockBeats,c.beatsPerBar);
                    bool high=c.playing && unit(cycle)<n.width;
                    auto step=(int64)std::floor(cycle);
                    hit|=high && (!r.clockGate || !r.clockSeen || step!=r.lastClockStep);
                    gate|=high;r.clockSeen=true;r.lastClockStep=step;r.clockGate=high;
                }
                hit|=gate&&!r.gate;gate|=hit;
            }
            if(n.player || n.macroOsc || n.operatorSynth)r.level=0;
            else if(n.polaritySignals){
                double waveValue,amplitude=1.;
                if(n.kind==randomMod){
                    double interval;
                    if(n.timingSource>=0){
                        const auto& clock=nodes[n.timingSource];
                        interval=clock.clockIntervals[i];
                    }else if(!n.gates.empty() || n.play || n.clock){
                        if(hit){if(r.step>0)r.eventInterval=jmax(1./sampleRate,r.eventAge);r.eventAge=0;}
                        r.eventAge+=1./sampleRate;interval=r.eventInterval;
                    }else{
                        interval=n.bars?60.*c.beatsPerBar*n.rate/c.bpm:n.inBeats?60.*beatLength(n.beats,c.beatsPerBar)/c.bpm:1./n.rate;
                        if(r.phase>=1. || r.step==0){hit=true;r.phase=unit(r.phase);}
                        r.phase+=1./(sampleRate*interval);
                    }
                    waveValue=randomValue(n,hit,interval);
                    amplitude=n.amount;
                }else waveValue=oscillator(n,hit,c,offset+i,i);
                const bool active=std::isfinite(waveValue);
                const double unipolar=active?amplitude*waveValue:0.;
                const double bipolar=active?amplitude*(2.*waveValue-1.):0.;
                (*n.polaritySignals)[0][i]=(float)unipolar;
                (*n.polaritySignals)[1][i]=(float)bipolar;
                r.level=n.bipolar?bipolar:unipolar;
            }else if(n.kind<=segments)r.level=envelope(n,gate,hit);
            else{
                const auto value=oscillator(n,hit,c,offset+i,i);
                r.level=std::isfinite(value)?(n.bipolar?2.*value-1.:value):0.;
            }
        }
        n.signal[i]=(float)r.level;n.gateSignal[i]=gate;n.riseSignal[i]=hit;
        r.gate=gate;r.playing=c.playing;
    }
    if(n.panelTrace && !n.operatorSynth)n.panelTrace->feed(n.signal.data(),count,traceStep);
}
void Modulation::renderFilter(int index,AudioBuffer<float>& buffer,int count){
    auto& processor=*nodes[index].audioFilter;
    auto* left=buffer.getWritePointer(0);auto* right=buffer.getWritePointer(1);
    for(int i=0;i<count;++i){
        applyBuiltinTargets(index,i);
        processor.frame(left[i],right[i]);
    }
}
void Modulation::renderPhaseDispersion(int index,AudioBuffer<float>& buffer,int count){
    auto& node=nodes[index];
    auto& processor=*node.phaseDispersion;
    auto* left=buffer.getWritePointer(0);auto* right=buffer.getWritePointer(1);
    for(int i=0;i<count;++i){
        PhaseDispersion::Offsets offsets;
        for(int target:node.parameterTargets){
            auto& t=targets[target];
            const double value=targetValue(t,i);
            t.lastApplied=value;
            const double offset=value-t.base;
            if(t.key=="dispersionHz")offsets.frequency=offset;
            else if(t.key=="dispersionAmount")offsets.amount=offset;
            else if(t.key=="pinch")offsets.pinch=offset;
        }
        processor.frame(left[i],right[i],offsets);
    }
}
double Modulation::phaseDispersionTail(int index) const {
    const auto& node=nodes[index];
    auto low=node.phaseDispersion->targetSettings(),high=low;
    for(int target:node.parameterTargets){
        const auto& t=targets[target];
        const auto* spec=t.binding.spec;
        const double maximum=spec->fromNormalized(t.base+t.maxOffset);
        if(t.key=="dispersionHz"){
            low.frequency=spec->fromNormalized(t.base+t.minOffset);
            high.frequency=maximum;
        }else if(t.key=="dispersionAmount")high.amount=maximum;
        else if(t.key=="pinch")high.pinch=maximum;
    }
    return node.phaseDispersion->tail(low,high);
}
void Modulation::renderSaturator(int index,AudioBuffer<float>& buffer,int count){
    auto& sat=*nodes[index].saturator;auto* left=buffer.getWritePointer(0);auto* right=buffer.getWritePointer(1);
    for(int i=0;i<count;++i){applyBuiltinTargets(index,i);sat.stageSample(i,left[i],right[i]);}
    sat.finish(buffer,count);
}
void Modulation::renderAltWarper(int index,AudioBuffer<float>& buffer,int count){
    auto& warper=*nodes[index].altWarper;
    auto* left=buffer.getWritePointer(0);auto* right=buffer.getWritePointer(1);
    for(int i=0;i<count;++i){applyBuiltinTargets(index,i);warper.frame(left[i],right[i]);}
}
void Modulation::renderEQ(int index,AudioBuffer<float>& buffer,int count){
    auto& eq=*nodes[index].eq;auto* left=buffer.getWritePointer(0);auto* right=buffer.getWritePointer(1);
    for(int i=0;i<count;++i){applyBuiltinTargets(index,i);eq.frame(left[i],right[i]);}
}
void Modulation::renderReverb(int index,AudioBuffer<float>& buffer,int count,float* dryGains){
    auto& reverb=*nodes[index].reverb;
    auto* left=buffer.getWritePointer(0);auto* right=buffer.getWritePointer(1);
    for(int i=0;i<count;++i){
        applyBuiltinTargets(index,i);
        const float dry=reverb.frame(left[i],right[i]);
        if(dryGains)dryGains[i]=dry;
    }
}
double Modulation::reverbTail(int index) const {
    const auto& n=nodes[index];const auto& s=n.reverb->settings();
    double pre=s.preDelayMs,decay=s.decaySec,mix=s.mix;
    for(int i:n.parameterTargets){
        const auto& t=targets[i];const double maximum=t.binding.spec->fromNormalized(t.base+t.maxOffset);
        if(t.key=="preDelayMs")pre=jmax(pre,maximum);
        if(t.key=="decaySec")decay=jmax(decay,maximum);
        if(t.key=="wetMix")mix=jmax(mix,maximum);
    }
    return n.reverb->tail(pre,decay,mix);
}
void Modulation::renderDelay(int index,AudioBuffer<float>& buffer,int count,const ModClock& clock,float* dryGains){
    auto& delay=*nodes[index].delay;delay.setTempo(clock.bpm,clock.beatsPerBar);
    auto* left=buffer.getWritePointer(0);auto* right=buffer.getWritePointer(1);
    for(int i=0;i<count;++i){
        applyBuiltinTargets(index,i);
        const float dry=delay.frame(left[i],right[i]);
        if(dryGains)dryGains[i]=dry;
    }
}
double Modulation::delayTail(int index,bool host) const {
    const auto& n=nodes[index];const auto& settings=n.delay->settings();
    double feedback=settings.feedback,timeMs=settings.timeMs,mix=settings.mix;
    for(int i:n.parameterTargets){
        const auto& t=targets[i];const auto* spec=t.binding.spec;
        const double maximum=spec->fromNormalized(t.base+t.maxOffset);
        if(t.key=="feedback")feedback=jmax(feedback,maximum);
        if(t.key=="timeMs")timeMs=jmax(timeMs,maximum);
        if(t.key=="wetMix")mix=jmax(mix,maximum);
    }
    // Hosts may request the export length before the first transport callback.
    const double bpm=lastHostTempo?lastTempo:host?0.:tempo;
    return n.delay->tail(bpm,feedback,timeMs,mix);
}
void Modulation::renderOsc(int index,AudioBuffer<float>& buffer,int count,const MidiBuffer& events){
    auto& synth=*nodes[index].audioOsc;
    auto event=events.cbegin();auto* left=buffer.getWritePointer(0);
    for(int i=0;i<count;++i){
        applyBuiltinTargets(index,i);
        while(event!=events.cend() && (*event).samplePosition<=i)synth.midi(*event++);
        left[i]=synth.frame();
    }
    buffer.copyFrom(1,0,left,count);
}
void Modulation::renderMacroOsc(int index,AudioBuffer<float>& buffer,AudioBuffer<float>& aux,int count,const MidiBuffer& events,const ModClock& clock){
    auto& n=nodes[index];
    renderNode(index,count,nullptr,nullptr,clock,0);
    const bool triggerPatched=hasVoiceTrigger(index);
    const bool levelPatched=std::any_of(n.parameterTargets.begin(),n.parameterTargets.end(),[&](int i){
        const auto& target=targets[i];
        return target.key=="macroLevel" && std::any_of(target.sources.begin(),target.sources.end(),[&](const Source& source){
            return source.depth!=0. && !nodes[source.index].bypassed;
        });
    });
    auto event=events.cbegin();
    auto* out=buffer.getWritePointer(0);auto* alt=aux.getWritePointer(0);
    for(int i=0;i<count;++i){
        applyBuiltinTargets(index,i);
        while(event!=events.cend() && (*event).samplePosition<=i)n.macroOsc->midi(*event++);
        const auto sample=n.macroOsc->frame(n.gateSignal[i],n.riseSignal[i],triggerPatched,levelPatched);
        out[i]=sample.out;alt[i]=sample.aux;
    }
    buffer.copyFrom(1,0,out,count);
    aux.copyFrom(1,0,alt,count);
}
void Modulation::renderOperator(int index,AudioBuffer<float>& buffer,AudioBuffer<float>& aux,int count,
                               const MidiBuffer& events,const ModClock& clock,bool vcoConnected){
    auto& n=nodes[index];
    renderNode(index,count,nullptr,nullptr,clock,0);
    if(!n.bypassed){
        auto event=events.cbegin();
        auto* out=buffer.getWritePointer(0);
        auto* vco=aux.getWritePointer(0);
        for(int i=0;i<count;++i){
            applyBuiltinTargets(index,i);
            while(event!=events.cend() && (*event).samplePosition<=i)n.operatorSynth->midi(*event++);
            const auto sample=n.operatorSynth->frame(n.gateSignal[i],n.riseSignal[i],vcoConnected);
            out[i]=sample.audio;vco[i]=sample.vco;n.signal[i]=sample.env;
        }
        buffer.copyFrom(1,0,out,count);
        aux.copyFrom(1,0,vco,count);
        n.run.level=n.signal[count-1];
    }
    if(n.panelTrace)n.panelTrace->feed(n.signal.data(),count,clock.bpm*(PanelTrace::buckets/4)/(60.*sampleRate));
}
double Modulation::operatorTail(int index) const {
    const auto& n=nodes[index];
    bool bankMapped=false,voiceMapped=false;
    for(int t:n.parameterTargets){
        bankMapped|=targets[t].key=="operatorBank";
        voiceMapped|=targets[t].key=="operatorVoice";
    }
    return n.operatorSynth->tail(bankMapped,voiceMapped);
}
bool Modulation::modulationOutputUsed(int index) const {
    const auto uses=[=](const auto& sources){
        return std::any_of(sources.begin(),sources.end(),[=](const Source& source){return source.index==index;});
    };
    const auto& source=nodes[index];
    const auto* module=source.moduleSignals.get();
    return source.panelTrace
        || (module && std::any_of(module->panelTraces.begin(),module->panelTraces.end(),[](const auto& trace){return trace!=nullptr;}))
        || std::any_of(targets.begin(),targets.end(),[&](const auto& target){return uses(target.sources);})
        || std::any_of(nodes.begin(),nodes.end(),[&](const auto& node){
            return uses(node.mixInputs) || (module && std::any_of(node.gates.begin(),node.gates.end(),
                [index](const Gate& gate){return gate.source==index;}));
        });
}
double Modulation::macroTail(int index) const {
    const auto& n=nodes[index];const auto& s=n.macroOsc->parameters();
    double decay=s.decay,colour=s.colour;
    for(int i:n.parameterTargets){
        const auto& t=targets[i];
        if(t.key=="macroDecay")decay=t.binding.spec->fromNormalized(t.base+t.maxOffset);
        else if(t.key=="lpgColour")colour=t.binding.spec->fromNormalized(t.base+t.minOffset);
    }
    return n.macroOsc->tail(decay,colour);
}
void Modulation::renderSampler(int index,AudioBuffer<float>& buffer,int count,const MidiBuffer& events,const ModClock& clock){
    auto& n=nodes[index];
    renderNode(index,count,nullptr,nullptr,clock,0);
    auto event=events.cbegin();
    auto* left=buffer.getWritePointer(0);auto* right=buffer.getWritePointer(1);
    for(int i=0;i<count;++i){
        applyBuiltinTargets(index,i);
        while(event!=events.cend() && (*event).samplePosition<=i)n.player->midi(*event++);
        n.player->frame(left[i],right[i],n.gateSignal[i],n.riseSignal[i]);
    }
}
void Modulation::renderMidiSource(int index,int count,const MidiBuffer& events,const ModClock& clock,int scopeWidth){
    auto& node=nodes[index];
    auto& midi=*node.midi;
    auto event=events.cbegin();
    const double step=clock.bpm*(PanelTrace::buckets/4)/(60.*sampleRate);
    for(int start=0;start<count;start+=quantum){
        const int frames=jmin(count-start,quantum);
        for(int i=0;i<frames;++i){
            bool hit=false;
            while(event!=events.cend() && (*event).samplePosition<=start+i)hit|=midi.input.apply(*event++);
            node.gateSignal[i]=!node.bypassed && midi.input.heldCount>0;
            node.riseSignal[i]=!node.bypassed && hit;
            for(int port:midi.ports){
                const float value=node.bypassed?0.f:midi.input.normalized(port);
                midi.samples[port][i]=value;
                midi.active[port]|=value!=0;
            }
            node.signal[i]=midi.samples[MidiSource::pitch][i];
        }
        node.run.level=node.signal[frames-1];
        node.run.gate=node.gateSignal[frames-1];
        for(int port:midi.ports)if(auto& trace=node.traceFor(port))trace->feed(midi.samples[port].data(),frames,step);
        if(scopeWidth)collectScope(index,frames,scopeWidth);
    }
}
void Modulation::resetMidiSources(){
    for(auto& node:nodes)if(node.midi){
        node.midi->input.reset();
        node.midi->active.fill(false);
        node.run.gate=false;node.run.level=0;
        node.scope={};
    }
}
MidiSource::Reading Modulation::takeMidiReading(int index){
    auto& node=nodes[index];
    MidiSource::Reading result;
    if(!node.bypassed)result.values=node.midi->input.values;
    result.active=std::exchange(node.midi->active,{});
    return result;
}
void Modulation::renderPatchModule(int index,AudioBuffer<float>& main,std::vector<AudioBuffer<float>>& extra,
                                   int count,const MidiBuffer& midi,const ModClock& clock,MidiBuffer* output,bool restartMidi,const AudioBuffer<float>* sidechain) {
    auto& n=nodes[index];
    auto& signals=*n.moduleSignals;
    const auto& type=n.module->type;
    if(type.midiEffect){
        jassert(output);
        auto event=midi.cbegin();
        for(int i=0;i<count;++i){
            if(!n.bypassed)applyBuiltinTargets(index,i);
            n.module->processMidiSample(event,midi.cend(),*output,i,clock,n.bypassed,i==0 && restartMidi);
        }
        return;
    }
    float* left=type.audio.size()?main.getWritePointer(0):nullptr;
    float* right=type.audio.size()?main.getWritePointer(1):nullptr;
    uint16_t connected=0;
    for(const auto& gate:n.gates)connected|=uint16_t(1u<<gate.toPort);
    const double traceStep=clock.bpm*(PanelTrace::buckets/4)/(60.*sampleRate);
    auto event=midi.begin();
    const bool processLatency=n.module->latency()>0;
    for(int i=0;i<count;++i){
        ModuleFrame result;
        if(!n.bypassed || processLatency){
            if(!n.bypassed)applyBuiltinTargets(index,i);
            while(event!=midi.end() && (*event).samplePosition<=i)n.module->midi(*event++);
            ModuleInput input;
            if(left){input.left=left[i];input.right=right[i];}
            if(sidechain && sidechain->getNumChannels()){
                input.sideLeft=sidechain->getSample(0,i);input.sideRight=sidechain->getSample(1,i);input.hasSidechain=true;
            }
            input.bypassed=n.bypassed;
            input.bpm=clock.bpm;input.playing=clock.playing;input.connected=connected;
            for(auto& gate:n.gates){
                if(sourceGate(gate,i,false))input.gates|=uint16_t(1u<<gate.toPort);
                if(sourceGate(gate,i,true))input.hits|=uint16_t(1u<<gate.toPort);
                gate.pending=false;
            }
            result=n.module->frame(input);
            if(left){left[i]=result.audio[0].left;right[i]=result.audio[0].right;}
            for(size_t port=0;port<extra.size();++port){
                extra[port].setSample(0,i,result.audio[port+1].left);
                extra[port].setSample(1,i,result.audio[port+1].right);
            }
        }
        signals.values[i]=result.values;signals.gates[i]=result.gates;signals.hits[i]=result.hits;
        if(output)n.module->writeMidi(result,*output,i,restartMidi && i==0);
        signals.observedGates|=result.gates|result.hits;
        for(size_t port=0;port<type.values.size();++port){
            if(std::abs(result.values[port])>PortActivity::floor)signals.observedValues|=uint16_t(1u<<port);
            if(auto& trace=signals.panelTraces[port])trace->feed(&result.values[port],1,traceStep);
        }
        n.signal[i]=result.values[0];
        n.gateSignal[i]=(result.gates&1)!=0;n.riseSignal[i]=(result.hits&1)!=0;
    }
    n.run.level=n.signal[count-1];n.run.gate=n.gateSignal[count-1];
    if(n.panelTrace)n.panelTrace->feed(n.signal.data(),count,traceStep);
}

std::pair<uint16_t,uint16_t> Modulation::takeModuleActivity(int i) {
    auto* signals=nodes[(size_t)i].moduleSignals.get();
    return signals?std::pair{std::exchange(signals->observedValues,0),std::exchange(signals->observedGates,0)}
                  :std::pair<uint16_t,uint16_t>{};
}

float Modulation::sourceSample(const Source& source,int sample) const {
    const auto& n=nodes[source.index];
    if(source.polarity!=RoutePolarity::inherit)return (*n.polaritySignals)[source.polarity==RoutePolarity::bipolar][sample];
    if(n.midi)return n.midi->samples[source.port][sample];
    return n.moduleSignals?n.moduleSignals->values[sample][(size_t)source.port]:n.signal[sample];
}

bool Modulation::sourceGate(const Gate& gate,int sample,bool edge) const {
    if(gate.source<0)return edge?gate.pending:gate.level;
    const auto& n=nodes[gate.source];
    if(const auto* signals=n.moduleSignals.get())
        return ((edge?signals->hits[sample]:signals->gates[sample])&(1u<<gate.fromPort))!=0;
    return edge?n.riseSignal[sample]:n.gateSignal[sample];
}

Range<double> Modulation::modulationOffsets(const Source& route) const {
    const auto& source=nodes[route.index];
    double lo=0,hi=1;
    if(source.kind==curves || source.kind==segments){
        lo=source.kind==segments?0:1;hi=0;
        for(const auto& pt:source.points){lo=jmin(lo,pt.y);hi=jmax(hi,pt.y);}
    }
    const bool bipolar=route.polarity==RoutePolarity::inherit?source.kind>=lfo && source.bipolar:route.polarity==RoutePolarity::bipolar;
    if(source.kind==invert || source.kind==modMixer || source.kind>=chebyshev || bipolar){lo=2*lo-1;hi=2*hi-1;}
    if(source.kind==modMixer){hi=source.bypassed?1.:std::abs(source.outputDepth.getTargetValue());lo=-hi;}
    if(source.module && source.module->bipolar(route.port))lo=-1.;
    if(source.midi && route.port==MidiSource::pitchwheel)lo=-1.;
    if(source.bypassed && source.kind<chebyshev && source.kind!=modMixer && source.kind!=invert)lo=hi=0;
    return Range<double>::between(lo*route.depth,hi*route.depth);
}
void Modulation::applyPower(int i,bool off){
    auto& p=power[i];
    if(p.off==off)return;
    p.off=off;
    const int mod=i-(int)fxTargets.size()-1;
    if(mod<0)return;
    auto& n=nodes[mod];
    n.bypassed=off;
    if(n.scanner)n.scanner->setBypassed(off);
    if(n.imageScanner)n.imageScanner->setBypassed(off);
    if(n.phaseDispersion)n.phaseDispersion->setBypassed(off);
    if(n.altWarper)n.altWarper->setBypassed(off);
    if(off){
        if(n.player)resetSample(n);
        if(n.audioOsc)n.audioOsc->reset();
        if(n.macroOsc)n.macroOsc->reset();
        if(n.operatorSynth)n.operatorSynth->reset();
    }
}
void Modulation::setPowerBase(int i,bool off){
    power[i].baseOff=off;
    applyPower(i,off);
}
void Modulation::updatePower(int i){
    const auto& p=power[i];
    if(p.sources.empty())return;
    // Full depth follows the source independently of the saved switch. Negative
    // depth reverses its polarity. At zero depth the manual base wins.
    const double base=p.baseOff?0.:1.;
    double value=base;
    for(const auto& source:p.sources){
        const double x=jlimit(0.,1.,(double)sourceSample(source,0));
        value+=std::abs(source.depth)*((source.depth<0?1.-x:x)-base);
    }
    applyPower(i,value<=.5);
}
double Modulation::targetValue(const Target& t,int sample) const {
    double v=t.listener?(double)t.listener->value.load():t.base;
    for(const auto& s:t.sources)v+=s.depth*sourceSample(s,sample);
    return limitTarget(v,t.steps);
}
void Modulation::collectScope(int index,int count,int width) {
    auto& node=nodes[index];auto& window=node.scope;
    window.collect(node.signal.data(),count,width);
    if(node.bypassed)return;
    window.gate|=std::any_of(node.gateSignal.begin(),node.gateSignal.begin()+count,[](bool high){return high;});
    if(node.kind==textMod){
        window.position=node.run.curvePosition;
        if(node.chaos>0)window.textCycleStart=node.run.textCycleStart;
    }
    if(((node.kind==curve || node.kind==transfer) && !node.mixInputs.empty()) || node.kind==curves || (node.kind==segments && (node.run.stage!=0 || node.run.level!=0 ||
            std::any_of(node.riseSignal.begin(),node.riseSignal.begin()+count,[](bool hit){return hit;})))){
        window.position=node.run.curvePosition;window.positionValue=node.run.level;
    }
}
void Modulation::applyTargets(int effect) {
    for(auto i:fxTargets[effect]){
        auto& t=targets[i];if(t.listener && t.listener->editing.load())continue;
        float v=(float)targetValue(t,0);
        if(t.parameter->getValue()!=v)t.parameter->setValue(v);
        t.lastApplied=v;
    }
}
void Modulation::install(Modulation* old,const var& model,bool restoring) {
    if(old){
        subOffset=old->subOffset;localBeat=old->localBeat;localSeconds=old->localSeconds;
        if(old->lastHostTempo){lastHostTempo=true;lastTempo=old->lastTempo;}
        for(auto& n:nodes){
            int i=old->find(n.id);
            if(i>=0 && n.midi && old->nodes[i].midi && !restoring){
                auto& before=*old->nodes[i].midi;
                n.midi->input=before.input;
                for(int port:n.midi->ports)if(n.midi->panelTraces[port] && before.panelTraces[port])
                    n.midi->panelTraces[port].swap(before.panelTraces[port]);
            }
            if(i>=0 && n.module && old->nodes[i].kind==n.kind && !restoring && n.oscMidiPath==old->nodes[i].oscMidiPath
                && (n.kind==paperTrace || (sampleRate==old->sampleRate
                    && (n.kind==limiter || n.bypassed==old->nodes[i].bypassed || n.module->type.midiOutputs.size()))))
                n.module->inherit(*old->nodes[i].module);
            if(i>=0 && n.scanner && old->nodes[i].scanner && !restoring && sampleRate==old->sampleRate)
                n.scanner->inherit(*old->nodes[i].scanner);
            if(i>=0 && n.imageScanner && old->nodes[i].imageScanner && !restoring && sampleRate==old->sampleRate)
                n.imageScanner->inherit(*old->nodes[i].imageScanner);
            if(i>=0 && n.altWarper && old->nodes[i].altWarper && !restoring && sampleRate==old->sampleRate)
                n.altWarper->inherit(*old->nodes[i].altWarper);
            if(i>=0 && n.phaseDispersion && old->nodes[i].phaseDispersion && !restoring && sampleRate==old->sampleRate)
                n.phaseDispersion->inherit(*old->nodes[i].phaseDispersion);
            if(i>=0 && old->nodes[i].kind==n.kind && old->nodes[i].bypassed==n.bypassed){
                auto& before=old->nodes[i];n.run=before.run;
                if(n.moduleSignals && sampleRate==old->sampleRate && !restoring){
                    for(size_t p=1;p<n.moduleSignals->panelTraces.size();++p){
                        auto& next=n.moduleSignals->panelTraces[p];auto& oldTrace=before.moduleSignals->panelTraces[p];
                        if(next && oldTrace)next.swap(oldTrace);
                    }
                }
                if(n.panelTrace && before.panelTrace && !restoring && sampleRate==old->sampleRate)n.panelTrace.swap(before.panelTrace);
                if(n.player)n.player->inherit(*before.player);
                if(n.audioOsc && !restoring && sampleRate==old->sampleRate && n.oscMidiPath==before.oscMidiPath)
                    n.audioOsc->inherit(*before.audioOsc);
                if(n.macroOsc && !restoring && sampleRate==old->sampleRate && n.oscMidiPath==before.oscMidiPath)
                    n.macroOsc->inherit(*before.macroOsc);
                if(n.operatorSynth && !restoring && sampleRate==old->sampleRate && n.oscMidiPath==before.oscMidiPath)
                    n.operatorSynth->inherit(*before.operatorSynth);
                if(n.audioFilter && !restoring && sampleRate==old->sampleRate)n.audioFilter->inherit(*before.audioFilter);
                if(n.saturator && !restoring && sampleRate==old->sampleRate)n.saturator->inherit(*before.saturator);
                if(n.eq && !restoring)n.eq->inherit(*before.eq);
                if(n.reverb && !restoring && sampleRate==old->sampleRate)n.reverb->inherit(*before.reverb);
                if(n.delay && !restoring && sampleRate==old->sampleRate)n.delay->inherit(*before.delay);
                if(n.spectrum){
                    if(!restoring && n.tapId==before.tapId && n.tapPort==before.tapPort && sampleRate==old->sampleRate)
                        n.spectrum=before.spectrum;
                    else n.run=Run{};
                }
                if(n.kind==textMod){
                    const bool sameClock=n.timingSource>=0 && before.timingSource>=0
                        && nodes[n.timingSource].id==old->nodes[before.timingSource].id
                        && nodes[n.timingSource].mode==old->nodes[before.timingSource].mode;
                    if(restoring || !sameClock)n.run=Run{};
                    else if(before.run.textRunning){
                        const auto& sounding=before.waitingForWrap?before.previousText:before.text;
                        if(sounding->text!=n.text->text){
                            n.previousText=sounding;
                            n.waitingForWrap=true;
                        }
                    }
                }
                if(n.kind==randomMod && restoring)n.run=Run{};
                if(n.kind==triggerClock && (restoring || n.mode!=before.mode))n.run=Run{};
                if(n.kind==modMixer && sampleRate==old->sampleRate){
                    const auto target=n.outputDepth.getTargetValue();
                    n.outputDepth=before.outputDepth;n.outputDepth.setTargetValue(target);
                }
                if(n.kind>=chebyshev && (n.dcPole!=before.dcPole || n.mixInputs.empty() || before.mixInputs.empty()
                   || nodes[n.mixInputs.front().index].id!=old->nodes[before.mixInputs.front().index].id))
                    n.run.shaper.started=false;
                if(n.audioConnected && before.audioConnected && n.dcPole==before.dcPole && sampleRate==old->sampleRate)
                    n.audioHistory=before.audioHistory;
                if(sampleRate==old->sampleRate)n.scope=before.scope;
                if(n.kind==segments && (n.mode!=before.mode || n.loopEnd!=before.loopEnd || n.points.size()!=before.points.size())){
                    n.run.stage=0;n.run.path=0;n.run.gate=false;
                }
            }
        }
    }
    for(auto& t:targets){
        if(t.parameter)t.base=old?old->baseOf(t.parameter):t.parameter->getValue();
        if(restoring && t.parameter){
            for(const auto& b:list(model["modBases"]))if(b["node"].toString()==t.node && b["key"].toString()==t.key){
                t.base=numberOr(b,"value",t.base,0,1);break;
            }
        }
    }
    for(auto& t:targets)if(t.parameter){
        if(restoring)t.parameter->setValueNotifyingHost((float)t.base);
        t.listener=std::make_unique<BaseListener>();t.listener->value=(float)t.base;
        t.lastApplied=t.parameter->getValue();
        t.parameter->addListener(t.listener.get());
    }
}
void Modulation::restoreRemoved(const Modulation& next) const {
    for(const auto& t:targets)if(t.parameter){
        bool retained=std::any_of(next.targets.begin(),next.targets.end(),[&](const Target& n){return n.parameter==t.parameter;});
        if(!retained)t.parameter->setValueNotifyingHost((float)baseOf(t.parameter));
    }
}
bool Modulation::setBase(AudioProcessorParameter* p,double value) {
    for(auto& t:targets)if(t.parameter==p){t.base=value;if(t.listener)t.listener->value=(float)value;return true;}
    return false;
}
double Modulation::baseOf(AudioProcessorParameter* p) const {
    for(const auto& t:targets)if(t.parameter==p)return t.listener?(double)t.listener->value.load():t.base;
    return p->getValue();
}
void Modulation::writeBases(var& model) const {
    Array<var> values;
    for(const auto& t:targets)if(t.parameter)values.add(object({{"node",t.node},{"key",t.key},{"value",t.listener?(double)t.listener->value.load():t.base}}));
    if(!values.isEmpty())model.getDynamicObject()->setProperty("modBases",values);
    else model.getDynamicObject()->removeProperty("modBases");
}
void Modulation::saveModule(var& definition) const {
    const auto i=find(definition["id"].toString());
    if(i>=0 && patchModule(i))patchModule(i)->save(definition);
}
void Modulation::panel(const String& id,bool high) {
    for(auto& n:nodes)for(auto& g:n.gates)if(g.source<0 && g.id==id){
        if(high && !g.level){
            if(n.module)g.pending=true;
            else n.run.pending=jmin(n.run.pending+1,1024u);
        }
        g.level=high;
    }
}
void Modulation::audition(const String& id,bool high) {
    int i=find(id);
    if (i<0 && !high) return; // A release may arrive after the editor removed its node.
    require(i>=0,"The component has been removed.");auto& r=nodes[i].run;
    if(high && !r.manual)r.pending=jmin(r.pending+1,1024u);
    r.manual=high;
}
void Modulation::stopSample(const String& id){
    const int i=find(id);
    if(i>=0 && player(i))resetSample(nodes[i]);
}
void Modulation::resetSamplers(){
    for(auto& node:nodes)if(node.player)resetSample(node);
}
void Modulation::resetSample(Node& node){
    node.player->reset();
    node.run.manual=false;
    node.run.pending=0;
    node.run.level=0.;
    // A panel gate held through Reset must not act as another rising edge.
    node.run.gate|=std::any_of(node.gates.begin(),node.gates.end(),[](const Gate& gate){return gate.source<0 && gate.level;});
    node.scope.position=-1.;
    node.scope.gate=false;
}
void Modulation::setBuiltinParameter(int i,std::string_view key,int element,double value) {
    auto& n=nodes[i];
    if(n.macroOsc && key=="macroModel")n.macroOsc->setBaseModel((int)value);
    if(n.phaseDispersion)n.phaseDispersion->setParameter(key,value);
    for(int target:n.parameterTargets){
        auto& t=targets[target];
        if(key==t.binding.spec->key && element==t.binding.element){
            t.physicalBase=value;t.base=t.binding.spec->toNormalized(value);
            t.lastApplied=std::numeric_limits<double>::quiet_NaN();return;
        }
    }
    writeBuiltin(n,key,element,value);
}
void Modulation::setPanelMode(int index,int choice){
    auto& node=nodes[index];
    if(node.audioFilter)node.audioFilter->setMode((MultimodeFilter::Mode)choice);
    else if(node.delay)node.delay->setParameter("mode",choice);
    else if(node.audioOsc)node.audioOsc->setParameter("oscWave",choice);
}
double Modulation::builtinPanelValue(int index,const String& key,double base) const {
    for(int target:nodes[index].parameterTargets){
        const auto& t=targets[target];
        if(t.key==key && std::isfinite(t.lastApplied) && t.lastApplied!=t.base)
            return t.binding.spec->fromNormalized(t.lastApplied);
    }
    return base;
}
void Modulation::PanelTrace::feed(const float* samples,int count,double step){
    for(int i=0;i<count;++i){
        low=std::min(low,samples[i]);high=std::max(high,samples[i]);phase+=step;
        if(phase<1.)continue;
        phase-=1.;data[write]={low,high};write=(write+1)%buckets;
        filled=std::min(buckets,filled+1);++sequence;low=1.f;high=-1.f;
    }
}
var Modulation::panelTrace(const String& source,int port,const CriticalSection& audioLock) const {
    const auto index=find(source);
    if(index<0)return {};
    const auto& node=nodes[index];
    const auto* trace=node.panelTrace.get();
    if(port>0){
        if(node.midi && port<MidiSource::portCount)trace=node.midi->panelTraces[port].get();
        else if(node.moduleSignals && port<(int)node.moduleSignals->panelTraces.size())trace=node.moduleSignals->panelTraces[port].get();
        else return {};
    }
    if(!trace)return {};
    PanelTrace frame;
    {const ScopedLock lock(audioLock);frame=*trace;}
    Array<var> low,high;
    for(int i=0;i<frame.filled;++i){
        const auto& point=frame.data[(frame.write+PanelTrace::buckets-frame.filled+i)%PanelTrace::buckets];
        low.add(point[0]);high.add(point[1]);
    }
    return object({{"low",low},{"high",high},{"capacity",PanelTrace::buckets},{"sequence",frame.sequence}});
}
void Modulation::applyBuiltinTargets(int index,int sample){
    auto& n=nodes[index];
    for(int target:n.parameterTargets){
        auto& t=targets[target];
        const auto v=targetValue(t,sample);
        if(v==t.lastApplied)continue;
        const auto* spec=t.binding.spec;
        writeBuiltin(n,spec->key,t.binding.element,t.builtinValue(v));
        t.lastApplied=v;
    }
}
void Modulation::writeBuiltin(Node& n,std::string_view key,int element,double value){
    if(n.audioOsc)n.audioOsc->setParameter(key,value);
    else if(n.macroOsc)n.macroOsc->setParameter(key,value);
    else if(n.operatorSynth)n.operatorSynth->setParameter(key,value);
    else if(n.module)n.module->set(key,value);
    else if(n.saturator)n.saturator->setParameter(key,value);
    else if(n.scanner && key=="scan")n.scanner->setScan(value);
    else if(n.imageScanner)n.imageScanner->setParameter(key,value);
    else if(n.altWarper)n.altWarper->setParameter(key,value);
    else if(n.eq)n.eq->setParameter(element,key,value);
    else if(n.reverb)n.reverb->setParameter(key,value);
    else if(n.delay)n.delay->setParameter(key,value);
    else if(n.audioFilter && key=="cutoffHz")n.audioFilter->setCutoff(value);
    else if(n.audioFilter && key=="resonance")n.audioFilter->setResonance(value);
    else if(n.audioFilter && key=="inputGainDb")n.audioFilter->setGain(value);
    else if(n.player && key=="gainDb")n.player->setGain(value);
    else if(n.player && key=="tune")n.player->setTune(value);
    else if(n.player && key=="keyTrack")n.player->setKeyTrack(value);
    else if(n.player && key=="velocityAmount")n.player->setVelocityAmount(value);
    else if(n.player && key=="loopCrossfade")n.player->setCrossfade(value);
    else if(key=="index")n.index=value;
    else if(n.spectrum && (key=="attack" || key=="release")){
        const double pole=value>0?std::exp(-1000./(sampleRate*value)):0.;
        if(key=="attack")n.attackPole=pole;else n.releasePole=pole;
    }else if(key=="lowHz")n.lowHz=value;
    else if(key=="highHz")n.highHz=value;
    else if(key=="attack")n.attack=value*.001;
    else if(key=="decay")n.decay=value*.001;
    else if(key=="release")n.release=value*.001;
    else if(key=="sustain")n.sustain=value;
    else if(key=="duration")n.period=value*.001;
    else if(key=="rate")n.rate=value;
    else if(key=="beats")n.beats=value;
    else if(key=="phase")n.offset=value;
    else if(key=="bipolar")n.bipolar=value!=0;
    else if(key=="correlation")n.correlation=value;
    else if(key=="glide")n.glide=value;
    else if(key=="chaos")n.chaos=value;
    else if(key=="slew")n.randomSlew=value;
    else if(key=="amount")n.amount=value;
    else if(key=="seed" && n.seed!=(int)value){n.seed=(int)value;n.cachedChaos=-1;}
    else if(key=="smooth")n.smoothing=value==0?0:std::exp(-1./(sampleRate*.001*value));
    else if(key=="threshold" || key=="hysteresis"){
        if(key=="threshold")n.high=Decibels::decibelsToGain(value);
        else n.hysteresisRatio=Decibels::decibelsToGain(-value);
        n.low=n.high*n.hysteresisRatio;
    }else if(key=="hold")n.hold=value*.001;
    else if(key=="order")n.order=value;
    else if(key=="driveDb"){n.drive=std::pow(10.,value/20.);n.shapeEdited=true;}
    else if(key=="stepDb"){n.interval=std::pow(10.,value/20.);n.shapeEdited=true;}
    else if(key=="point")n.points[element].y=value;
    else if(key=="outputDepth")n.outputDepth.setTargetValue(value);
}
var Modulation::status() const {
    auto levels=object({});
    for(const auto& n:nodes)levels.getDynamicObject()->setProperty(n.id,object({{"value",n.run.level},{"gate",n.run.gate}}));
    return object({{"levels",levels},{"bpm",lastTempo},{"host",lastHostClock},{"hostTempo",lastHostTempo}});
}
void Modulation::readBuiltinMeters(std::vector<ParameterMeter>& readings) const {
    for(const auto& t:targets){
        if(t.mod<0 || !t.hasMeterRange())continue;
        const auto value=std::isfinite(t.lastApplied)?t.lastApplied:t.base;
        const auto scale=t.binding.spec->scale;
        std::optional<double> choice;
        if(scale==BuiltinControl::toggle || t.binding.spec->isDivision())
            choice=t.builtinValue(value);
        if(t.key=="operatorBank" || t.key=="operatorVoice"){
            const auto selected=operatorSynth(t.mod)->reading(false);
            choice=t.key=="operatorBank"?selected.bank:selected.voice;
        }
        readings.push_back({t.mod,t.key,
            limitTarget(t.base+t.minOffset,t.steps),limitTarget(t.base+t.maxOffset,t.steps),value,choice});
    }
}
void Modulation::bindPanel(const var& model) {
    std::map<std::pair<String,String>,size_t> lookup;
    for(size_t i=0;i<targets.size();++i){
        const auto& t=targets[i];
        lookup.emplace(std::make_pair(t.node,t.key),i);
    }
    std::vector<PanelBinding> next;
    if(!lookup.empty())for(const auto& c:list(model["controls"])){
        if(c["type"].toString()=="button" || c["type"].toString()=="vector")continue;
        const auto& maps=list(c["maps"]);
        for(int i=0;i<maps.size();++i){
            const auto& m=maps[i];double low=m["low"],span=(double)m["high"]-low;
            const auto target=lookup.find({m["node"].toString(),m["key"].toString()});
            if(span!=0 && target!=lookup.end()){
                next.push_back({Identifier(c["id"].toString()),target->second,i,low,span});
            }
        }
    }
    panelBindings.swap(next);
}
var Modulation::panelMeters(const CriticalSection& audioLock) const {
    struct Reading { double base,value; };
    std::vector<Reading> readings(panelBindings.size());
    {
        const ScopedLock guard(audioLock);
        for(size_t i=0;i<panelBindings.size();++i){
            const auto& t=targets[panelBindings[i].target];
            const double base=t.listener?(double)t.listener->value.load():t.base;
            readings[i]={base,t.listener && t.listener->editing.load()?base:(std::isfinite(t.lastApplied)?t.lastApplied:base)};
        }
    }
    auto result=object({});
    for(size_t i=0;i<readings.size();++i){
        const auto& m=panelBindings[i];const auto& t=targets[m.target];const auto sample=readings[i];
        if(!t.hasMeterRange() || result.hasProperty(m.id))continue;
        auto project=[&](double v){return jlimit(0.,1.,(v-m.low)/m.span);};
        const double a=project(limitTarget(sample.base+t.minOffset,t.steps)),b=project(limitTarget(sample.base+t.maxOffset,t.steps));
        result.getDynamicObject()->setProperty(m.id,object({{"low",jmin(a,b)},{"high",jmax(a,b)},{"value",project(sample.value)},{"mapping",m.mapping}}));
    }
    return result;
}
}
