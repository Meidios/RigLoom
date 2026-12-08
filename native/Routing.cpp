#include "Chain.h"
#include "MixerInputs.h"
#include "HostedParameterEdit.h"
#include "PanelTargets.h"
#include "VectorPad.h"
#include <map>
#include <set>

namespace vstools {
namespace {
int slotIndex(const Slots& slots, const String& id) {
    for (int i = 0; i < (int) slots.size(); ++i) if (slots[i]->id == id) return i;
    return -1;
}
bool number(const var& n) {
    return (n.isDouble() || n.isInt() || n.isInt64()) && std::isfinite((double) n);
}
AudioProcessorParameter* parameter(const Slot& slot, const String& key) {
    const auto& params = slot.fx->getParameters();
    for (int i = 0; i < params.size(); ++i)
        if (Chain::parameterKey(slot, i) == key) return params[i];
    return nullptr;
}
struct PanelTarget {
    int mod=-1;
    var definition;
    AudioProcessorParameter* hosted=nullptr;
    BuiltinBinding binding;
    const std::vector<PanelChoice>& modes=panelModeChoices({});
    StringArray choices() const {
        if(hosted)return pluginPanelChoices(*hosted);
        StringArray labels;
        for(const auto& mode:modes)labels.add(mode.label);
        if(binding.spec && binding.spec->scale==BuiltinControl::toggle){labels.add("Off");labels.add("On");}
        return labels;
    }
    int selected(const Modulation& modulation,int count) const {
        if(hosted)return jlimit(0,count-1,roundToInt(modulation.baseOf(hosted)*(count-1)));
        if(!modes.empty())return panelModeIndex(definition,modes);
        return builtinPanelBase(definition,binding)>=.5?1:0;
    }
};
PanelTarget panelTarget(const Slots& slots,const var& layout,const var& widget){
    const auto id=widget["node"].toString(),key=widget["key"].toString();
    const int slot=slotIndex(slots,id);
    if(slot>=0){PanelTarget target;target.hosted=parameter(*slots[slot],key);return target;}
    for(int i=0;i<layout["mods"].size();++i){
        const auto& node=layout["mods"][i];
        if(node["id"].toString()!=id)continue;
        const auto kind=node["kind"].toString();
        return {i,node,nullptr,builtinBinding(node,key),panelModeChoices(key==panelModeKey(kind)?kind:String())};
    }
    return {};
}
Array<var> panelOptions(const StringArray& options){
    Array<var> values;for(const auto& text:options)values.add(text);
    return values;
}
var& controlById(var& layout, const String& id) {
    for (auto& control : *layout["controls"].getArray()) if (control["id"].toString() == id) return control;
    throw std::runtime_error("Control no longer exists.");
}
String numberedPresetTitle(const String& name) {
    const auto suffix=name.fromLastOccurrenceOf(" ",false,false);
    if(suffix.isEmpty() || !suffix.containsOnly("0123456789"))return {};
    return name.upToLastOccurrenceOf(" ",false,false);
}
// Only numbered stock names participate in automatic naming. Explicit titles stay user-owned.
String stockControlName(const String& name) {
    const auto title=numberedPresetTitle(name);
    if(title.isEmpty())return {};
    static const std::pair<const char*,const char*> titles[]={
        {"推子","Fader"},{"旋钮","Knob"},{"双极旋钮","Bipolar Knob"},{"按钮","Button"},
        {"切换按钮","Toggle Button"},{"触发按钮","Trigger Button"},
        {"纵向推子","Vertical Fader"},{"横向推子","Horizontal Fader"},
        {"纵向双极推子","Vertical Bipolar Fader"},{"横向双极推子","Horizontal Bipolar Fader"},
        {"横向旋钮","Knob"},{"纵向旋钮","Knob"},
        {"横向双极旋钮","Bipolar Knob"},{"纵向双极旋钮","Bipolar Knob"}
    };
    for(const auto& [legacy,current]:titles)
        if(title==String::fromUTF8(legacy)||title==current)return String(current)+name.substring(title.length());
    return {};
}
void validatePanelBounds(const var& rect,int minimumHeight=80) {
    // Keep the full signed span at 4x zoom below Chromium's layout limit (see panel-layout.js).
    constexpr int positionLimit=1<<21;
    for(auto key:{"x","y","width","height"}){
        const auto& v=rect[key];
        const bool size=std::strcmp(key,"width")==0 || std::strcmp(key,"height")==0;
        const double value=(double)v;
        require(number(v) && std::floor(value)==value && value>=(size?(std::strcmp(key,"height")==0?minimumHeight:80):-positionLimit) && value<=(size?4096:positionLimit),
                "Control position or size is outside the canvas bounds.");
    }
}
void validatePanelColour(const var& item) {
    if(!item.hasProperty("color"))return;
    const auto hex=item["color"].toString();
    require(item["color"].isString() && hex.length()==7 && hex.startsWithChar('#')
            && hex.substring(1).containsOnly("0123456789abcdefABCDEF"),"The control color must be a six-digit RGB hex value.");
}
void validatePanelNameVisibility(const var& item) {
    require(!item.hasProperty("showName") || item["showName"].isBool(),"Invalid Panel name visibility.");
}
void prepareControlBounds(var& c,int index,int columns) {
    if(!c.hasProperty("bounds"))
        c.getDynamicObject()->setProperty("bounds",object({{"x",16+(index%columns)*160},{"y",16+(index/columns)*160},{"width",144},{"height",144}}));
    validatePanelBounds(c["bounds"]);
}
std::map<String,bool> panelGates(const var& model) {
    std::map<String,bool> gates;
    for(const auto& c:*model["controls"].getArray())
        if(c["type"].toString()=="button")gates.emplace(c["id"].toString(),(double)c["value"]==(double)c["max"]);
    return gates;
}
}
String Chain::parameterKey(const Slot& slot, int index) {
    auto* p = slot.fx->getHostedParameter(index);
    if (p && p->getParameterID().isNotEmpty()) return "id:" + p->getParameterID();
    return "index:" + String(index);
}
var Chain::serialLayout(const Slots& slots) {
    Array<var> links;
    StringArray tails;
    tails.add("IN");
    for (auto& slot : slots) {
        if (slot->type.isInstrument) {
            if (tails.size()==1 && tails[0]=="IN") tails.clear();
        } else {
            for(const auto& tail:tails) links.add(object({{"from",tail},{"to",slot->id}}));
            tails.clear();
        }
        tails.add(slot->id);
    }
    for(const auto& tail:tails) links.add(object({{"from",tail},{"to","OUT"}}));
    return object({{"links", links}, {"positions", object({})}, {"controls", Array<var>{}}});
}

RoutePlan::RoutePlan(const Slots& slots, const var& model, int block,double rate,SampleBank* samples,const Modulation* previous,ImageBank* images)
    : modulation(slots,model,rate,samples,previous,images),analysis(slots,model,rate),sampleRate(rate) {
    scopeWidth=jmax(1,roundToInt(rate*.008));
    const auto& links=model["links"];
    int out = (int) slots.size();
    const int nodeCount=out+1+modulation.size();
    for (const auto& slot : slots) nodeLatency.push_back(slot->fx->getLatencySamples());
    std::vector<std::vector<int>> incoming(nodeCount),fromPorts(nodeCount),toPorts(nodeCount),linkIndices(nodeCount);
    std::vector<std::vector<float>> inputGains(nodeCount);
    std::vector<bool> tapped(nodeCount), vcoConnected(nodeCount);
    require(links.isArray() && links.size() <= 16*nodeCount*nodeCount, "Invalid audio connections.");
    const MixerInputs mixerInputs(*links.getArray());
    for (const auto& link : *links.getArray()) {
        auto from = link["from"].toString(), to = link["to"].toString();
        int src = from == "IN" ? -1 : audioNodeIndex(slots,model,from);
        int dst = to == "OUT" ? out : audioNodeIndex(slots,model,to);
        require((src >= 0 || from == "IN") && dst >= 0 && src != dst, "Invalid audio ports.");
        require(dst>=out || !slots[dst]->type.isInstrument,"Instrument nodes take MIDI input.");
        require(dst<=out || !modulation.isBuiltinInstrument(dst-out-1),"Built-in instruments do not take audio input.");
        require(dst<=out || !modulation.imageScanner(dst-out-1),"Image Scanner has no audio input.");
        const int port=readOutputPort(link["fromPort"],src>out?utilityOutputs(model["mods"][src-out-1]):1);
        const auto& inputPort=link["toPort"];
        const double destPort=inputPort.isVoid()?0.:(double)inputPort;
        const auto* module=dst>out?modulation.patchModule(dst-out-1):nullptr;
        const auto* scanner=dst>out?modulation.scannerProcessor(dst-out-1):nullptr;
        const int inputCount=scanner?scanner->channelCount():module?module->type.audioInputCount():1;
        require((inputPort.isVoid() || number(inputPort)) && destPort==std::floor(destPort) && destPort>=0 && destPort<inputCount,
                "Unknown audio input port.");
        fromPorts[dst].push_back(port);
        toPorts[dst].push_back((int)destPort);
        require(inputsByLink.emplace(std::make_tuple(from,port,to,(int)destPort),audioInputs.size()).second,
                "This audio connection already exists.");
        incoming[dst].push_back(src);
        if(src>=0)tapped[src]=true;
        if(src>out && port==1 && modulation.operatorSynth(src-out-1))vcoConnected[src]=true;
        float gain=1;
        if(link.hasProperty("gainDb")){
            const auto& db=link["gainDb"];
            require(dst>out && model["mods"][dst-out-1]["kind"].toString()=="audioMixer" && number(db) && (double)db>=-60 && (double)db<=12,"Invalid mixer input gain.");
            if(modulation.hasPower(dst) || !modulation.bypassed(dst-out-1))gain=Decibels::decibelsToGain((float)(double)db,-60.f);
        }
        if(dst>out && model["mods"][dst-out-1]["kind"]==var("audioMixer")
           && (modulation.hasPower(dst) || !modulation.bypassed(dst-out-1)) && !mixerInputs.audible(link))gain=0;
        inputGains[dst].push_back(gain);
        linkIndices[dst].push_back((int)audioInputs.size());audioInputs.emplace_back();
    }
    for(int i=0;i<modulation.size();++i)
        if(const int tap=modulation.audioTap(i);tap>=0){
            tapped[tap]=true;
            if(tap>out && modulation.tapPort(i)==1 && modulation.operatorSynth(tap-out-1))vcoConnected[tap]=true;
        }
    std::vector<int> modulationStages(modulation.size()),shaperControls;
    for(int i=0;i<modulation.size();++i){
        // Schedule the audio and modulation sides independently only when a Shaper's audio ports are in use.
        const int node=out+1+i;
        modulationStages[i]=node;
        if(modulation.isShaper(i) && (!incoming[node].empty() || tapped[node] || analysis.listensTo(node))){
            modulation.setShaperAudioInput(i,!incoming[node].empty());
            modulationStages[i]=nodeCount+(int)shaperControls.size();
            shaperControls.push_back(i);
        }
    }
    usesShaperAudio=!shaperControls.empty();
    const int totalStages=nodeCount+(int)shaperControls.size();
    incoming.resize(totalStages);
    auto dependencies=incoming;
    std::vector<std::vector<MidiInput>> midiIncoming(nodeCount);
    std::vector<bool> midiOutgoing(nodeCount);
    // A MIDI source reads the host bus directly, without a visible IN cable.
    midiThruOnly=modulation.size()>0 && model["modRoutes"].size()==0;
    for(int i=0;i<modulation.size();++i){
        if(modulation.isMidiSource(i))midiIncoming[out+1+i].push_back({-1,0});
        else midiThruOnly=false;
        if(modulation.isMidiEffect(i))midiEffectInput.ensureSize(4096);
    }
    if (model.hasProperty("midiLinks")) {
        const auto& edges=model["midiLinks"];
        int availablePorts=out+1;
        for(int i=0;i<modulation.size();++i)availablePorts+=modulation.midiOutputCount(i);
        require(edges.isArray() && edges.size()<=availablePorts*nodeCount,"Invalid MIDI connections.");
        std::map<std::pair<int,int>,unsigned> routed;
        for(const auto& edge:*edges.getArray()){
            const String from=edge["from"].toString(),to=edge["to"].toString();
            const int target=modulation.find(to);
            const int dst=to=="OUT"?out:target>=0?out+1+target:slotIndex(slots,to);
            int src=slotIndex(slots,from),ports=1;
            if(src<0 && from!="IN"){
                const int mod=modulation.find(from);
                ports=mod<0?0:modulation.midiOutputCount(mod);
                require(ports>0,"Invalid MIDI output.");
                src=out+1+mod;
            }else require(src<0 || slots[src]->fx->producesMidi(),"Invalid MIDI output.");
            require(dst==out || (dst>out && modulation.acceptsBuiltinMidi(dst-out-1)) ||
                    (dst>=0 && dst<out && (slots[dst]->type.isInstrument || slots[dst]->fx->acceptsMidi())),"Invalid MIDI input.");
            const int port=readOutputPort(edge["fromPort"],ports);
            const unsigned channels=port?1u<<(port-1):(ports>1?(1u<<(ports-1))-1u:1u);
            auto& used=routed[{src,dst}];
            require(src!=dst && (used&channels)==0,"Invalid or overlapping MIDI connection.");
            used|=channels;
            midiIncoming[dst].push_back({src,port});
            dependencies[dst].push_back(src);
            if(src>=0)midiOutgoing[src]=true;
        }
    }
    modulation.dependencies(dependencies,modulationStages);
    stageFor.assign(totalStages,-1);
    std::vector<int> arrival(totalStages);
    size_t delaySamples = 0;
    while ((int) stages.size() < totalStages) {
        auto before = stages.size();
        for (int i = 0; i < totalStages; ++i) {
            if (stageFor[i] >= 0 || (i == out && (int) stages.size() != totalStages-1)) continue;
            const auto& sources = incoming[i];
            const auto& deps=dependencies[i];
            if (std::any_of(deps.begin(),deps.end(),[&](int s){return s >= 0 && stageFor[s] < 0;})) continue;
            int longest = 0;
            for (int s : sources) if (s >= 0) {
                longest = jmax(longest,arrival[s]);
            }
            Stage stage{i};
            if(i<out){
                const auto& fx=*slots[i]->fx;
                stage.buffer.setSize(jmax(2,fx.getTotalNumInputChannels(),fx.getTotalNumOutputChannels()),block);
            }else if(i==out)stage.buffer.setSize(2,block);
            else if(i>=nodeCount)stage.modulationNode=shaperControls[i-nodeCount];
            else if(modulation.isAudioOnly(i-out-1) || modulationStages[i-out-1]!=i)stage.buffer.setSize(2,jmin(block,Modulation::quantum));
            else stage.modulationNode=i-out-1;
            if(i>out && i<nodeCount){
                const auto& def=model["mods"][i-out-1];
                const auto kind=def["kind"].toString();
                if(isAudioUtility(kind) || kind=="audioMixer")stage.utility=std::make_unique<AudioUtility>(def,block,rate);
                if(!stage.utility){
                    stage.extra.resize((size_t)jmax(0,utilityOutputs(def)-1));
                    for(auto& output:stage.extra)output.setSize(2,jmin(block,Modulation::quantum));
                }
                if(const auto* module=modulation.patchModule(i-out-1);module && module->type.stereoSidechain
                    && std::find(toPorts[i].begin(),toPorts[i].end(),1)!=toPorts[i].end())
                    stage.sidechain.setSize(2,jmin(block,Modulation::quantum));
                if(modulation.operatorSynth(i-out-1))stage.vcoConnected=vcoConnected[i] || analysis.listensToPort(i,1);
            }
            if(i<nodeCount){
                for(const auto& edge:midiIncoming[i])
                    stage.midiSources.push_back({edge.source<0?-1:stageFor[edge.source],edge.port});
                stage.midiOutputConnected=midiOutgoing[i];
                if(i==out || !stage.midiSources.empty() || stage.midiOutputConnected
                    || (i<out && (slots[i]->type.isInstrument || slots[i]->fx->acceptsMidi() || slots[i]->fx->producesMidi())))
                    stage.events.ensureSize(4096);
            }
            for (int s : sources) {
                Input edge;
                auto ordinal=stage.inputs.size();
                audioInputs[linkIndices[i][ordinal]]={(int)stages.size(),(int)ordinal};
                edge.activeGain=inputGains[i][ordinal];
                edge.gain.reset(rate,.005);edge.gain.setCurrentAndTargetValue(i>out && modulation.hasPower(i) && modulation.powerOff(i)?1.f:edge.activeGain);
                edge.fromPort=fromPorts[i][ordinal];
                edge.toPort=toPorts[i][ordinal];
                if(const auto* module=i>out && i<nodeCount?modulation.patchModule(i-out-1):nullptr;
                    module && !module->type.stereoSidechain)edge.monoChannel=edge.toPort-1;
                edge.source = s < 0 ? -1 : stageFor[s];
                int samples = longest - (s < 0 ? 0 : arrival[s]);
                delaySamples += (size_t) samples;
                require(delaySamples <= 32u * 1024u * 1024u, "Parallel latency compensation exceeds available delay storage.");
                if (samples) { edge.delay.setSize(2,samples); edge.delay.clear(); }
                stage.inputs.push_back(std::move(edge));
            }
            auto* fx = i < out && (!slots[i]->bypass || modulation.hasPower(i)) ? slots[i]->fx.get() : nullptr;
            int64 total = (int64) longest + (fx ? jmax(0,fx->getLatencySamples()) : 0);
            if(i>out && i<nodeCount){
                const int mod=i-out-1;
                if(auto* warper=modulation.altWarperProcessor(mod))total+=warper->latency();
                if(auto* macro=modulation.macroOsc(mod))total+=macro->latency();
                if(auto* sat=modulation.saturatorProcessor(mod);sat && (modulation.hasPower(i) || !modulation.bypassed(mod)))total+=sat->latency();
                if(modulation.imageScanner(mod))total+=ImageScanner::latencySamples;
                if(auto* module=modulation.patchModule(mod))total+=module->latency();
            }
            require(total <= std::numeric_limits<int>::max(), "Plug-in latency is too large.");
            if(i<nodeCount && modulation.hasPower(i) && (i<out || (i>out && modulation.saturatorProcessor(i-out-1)))){
                delaySamples+=(size_t)(total-longest);
                require(delaySamples<=32u*1024u*1024u,"On/Off latency compensation exceeds available storage.");
                stage.powerDelay.prepare((int)(total-longest));
            }
            arrival[i] = (int)total;
            stageFor[i] = (int) stages.size(); stages.push_back(std::move(stage));
        }
        require(stages.size() > before, "Feedback loops are not supported.");
    }
    latency = arrival[out];
    midiOutput.ensureSize(4096);
    if((bool)model["dryCompensation"])prepareDryCompensation(out,block,delaySamples);
}

void RoutePlan::prepareDryCompensation(int outputNode,int block,size_t delaySamples){
    const auto isTimeEffect=[&](const Stage& stage){
        const int index=stage.index-outputNode-1;
        return index>=0 && index<modulation.size()
            && (modulation.delayProcessor(index) || modulation.reverbProcessor(index));
    };
    std::vector<bool> reachesOutput(stages.size());
    reachesOutput.back()=true;
    // Trace the final time-effect routes through summing and gain stages. Other processors
    // act as dry sources so compensation cannot bypass their processing.
    for(size_t i=stages.size();i-- >0;){
        if(!reachesOutput[i])continue;
        for(const auto& edge:stages[i].inputs){
            if(edge.source<0)continue;
            const auto& source=stages[edge.source];
            if(isTimeEffect(source) || (source.utility && (source.utility->kind=="audioMixer" || source.utility->kind=="gain")))
                reachesOutput[edge.source]=true;
        }
    }
    for(size_t i=0;i<stages.size();++i){
        if(!reachesOutput[i])continue;
        auto& stage=stages[i];
        bool tracksDry=isTimeEffect(stage);
        for(auto& edge:stage.inputs){
            if(edge.source<0 || stages[edge.source].dry.getNumChannels()==0)continue;
            tracksDry=true;
            const int samples=edge.delay.getNumSamples();
            if(samples==0)continue;
            delaySamples+=2u*(size_t)samples;
            require(delaySamples<=32u*1024u*1024u,"Parallel latency compensation exceeds available delay storage.");
            edge.dryDelay.setSize(4,samples);edge.dryDelay.clear();
        }
        if(tracksDry)stage.dry.setSize(4,jmin(block,Modulation::quantum));
    }
}
var RoutePlan::exportConnections(const Slots& slots) const {
    // Inputs refer to earlier stages in processing order. Only audio edges carry the main signal.
    std::vector<bool> fromInput(stages.size()), outputConnected(stages.size());
    bool mainInputConnected = false, internalAudioSource=false;
    std::vector<bool> midiReachable(stages.size());
    for (size_t i = 0; i < stages.size(); ++i) {
        const int node=stages[i].index;
        if(node>(int)slots.size() && node<=(int)slots.size()+modulation.size() && modulation.player(node-(int)slots.size()-1))fromInput[i]=true;
        midiReachable[i]=std::any_of(stages[i].midiSources.begin(),stages[i].midiSources.end(),
            [&](const MidiInput& edge){return edge.source<0 || midiReachable[edge.source];});
        if(node>(int)slots.size() && node<=(int)slots.size()+modulation.size() && modulation.audioOsc(node-(int)slots.size()-1))fromInput[i]=midiReachable[i];
        if(node>(int)slots.size() && node<=(int)slots.size()+modulation.size()){
            const int mod=node-(int)slots.size()-1;
            if(modulation.midiOutputCount(mod) && !modulation.isMidiEffect(mod) && !modulation.bypassed(mod))midiReachable[i]=true;
            if(auto* macro=modulation.macroOsc(mod))
                fromInput[i]=midiReachable[i] || modulation.hasVoiceTrigger(mod) || macro->parameters().mode==MacroOscillator::PlayMode::drone;
            if(modulation.operatorSynth(mod))fromInput[i]=midiReachable[i] || modulation.hasVoiceTrigger(mod);
            if(const auto* image=modulation.imageScanner(mod);image && !modulation.bypassed(mod)){
                fromInput[i]=image->hasImage();
                internalAudioSource|=fromInput[i];
            }
            if(const auto* module=modulation.patchModule(mod);module && !modulation.bypassed(mod)){
                fromInput[i]=module->autonomous() || ((module->type.instrument || module->type.midiInput) && midiReachable[i]);
                internalAudioSource|=fromInput[i];
            }
        }
        if (node<(int)slots.size()){
            if(slots[node]->type.isInstrument && midiReachable[i])fromInput[i]=true;
            if(slots[node]->fx->producesMidi() && !slots[node]->fx->acceptsMidi())midiReachable[i]=true;
        }
        for (const auto& edge : stages[i].inputs) {
            const bool sidechain=edge.toPort==1 && stages[i].sidechain.getNumChannels()!=0;
            if(edge.source>=0)outputConnected[edge.source]=true;
            if(sidechain)continue;
            if (edge.source < 0) {
                mainInputConnected = true;
                fromInput[i] = true;
            } else {
                if (fromInput[edge.source]) fromInput[i] = true;
            }
        }
    }
    const int out = stageFor[slots.size()];
    const bool midiOnly=stages[out].inputs.empty() && midiReachable[out];
    const bool blocked = !fromInput[out] && !midiOnly;
    Array<var> issues;
    auto report = [&](const String& node, const String& label, const char* port) {
        issues.add(object({{"node",node},{"label",label},{"port",port}}));
    };
    const bool hasInstrument=std::any_of(slots.begin(),slots.end(),[](const auto& s){return s->type.isInstrument;});
    bool hasBuiltinInstrument=false;
    for(int i=0;i<modulation.size();++i)hasBuiltinInstrument|=modulation.isBuiltinInstrument(i);
    if (!midiOnly && !mainInputConnected && !hasInstrument && !hasBuiltinInstrument && !internalAudioSource)
        report("IN", "IN", "output");
    if (!midiOnly && stages[out].inputs.empty()) report("OUT", "OUT", "input");
    if (issues.isEmpty()) {
        std::vector<bool> toOutput(stages.size());
        if (blocked) {
            // Both terminals are wired. Find loose ends on the IN and OUT branches.
            toOutput[out] = true;
            for (int i = out; i >= 0; --i) {
                if (toOutput[i])
                    for (const auto& edge : stages[i].inputs)
                        if (edge.source >= 0) toOutput[edge.source] = true;
            }
        } else {
            // A Follower can be the intended destination of an effect's output.
            for (int i = 0; i < modulation.size(); ++i) {
                const int tap = modulation.audioTap(i);
                if (tap >= 0) outputConnected[stageFor[tap]] = true;
            }
            for(const auto& stage:stages)
                if(stage.buffer.getNumChannels() && stage.index!=(int)slots.size() && analysis.listensTo(stage.index))
                    outputConnected[stageFor[stage.index]]=true;
        }
        for(int i=0;i<(int)slots.size()+1+modulation.size();++i){
            const int mod=i-(int)slots.size()-1;
            if(i==(int)slots.size() || (mod>=0 && !modulation.hasAudioPorts(mod)))continue;
            const int stage=stageFor[i];
            if(mod>=0 && modulation.isShaper(mod) && stages[stage].inputs.empty() && !outputConnected[stage])continue;
            const auto* module=mod>=0?modulation.patchModule(mod):nullptr;
            const bool instrument=mod<0?slots[i]->type.isInstrument:modulation.audioOsc(mod) || modulation.macroOsc(mod)
                || modulation.operatorSynth(mod) || (module && module->type.instrument);
            const auto& id=mod<0?slots[i]->id:modulation.id(mod);
            const auto label=mod<0?String(i+1).paddedLeft('0',2)+" · "+slots[i]->type.name:modulation.name(mod);
            const bool standalone=module && (module->autonomous() || (module->type.midiInput && midiReachable[stage]));
            const bool controlUsed=mod>=0 && (module || modulation.operatorSynth(mod) || modulation.imageScanner(mod))
                && modulation.modulationOutputUsed(mod);
            if(instrument && !midiReachable[stage] && !(module && controlUsed && !outputConnected[stage])
                && !(mod>=0 && (modulation.macroOsc(mod) || modulation.operatorSynth(mod) || standalone) && fromInput[stage]))
                report(id,label,"midi");
            const auto& inputs=stages[stage].inputs;
            const bool hasProgramInput=std::any_of(inputs.begin(),inputs.end(),[&](const Input& edge){
                return !stages[stage].sidechain.getNumChannels() || edge.toPort==0;
            });
            if(!instrument && !standalone && !(mod>=0 && (modulation.player(mod) || modulation.imageScanner(mod)))
                && !hasProgramInput && (!blocked || toOutput[stage]))
                report(id,label,"input");
            if (!outputConnected[stage] && !controlUsed
                && (!blocked || fromInput[stage]))
                report(id,label,"output");
        }
    }
    return object({{"blocked",blocked},{"issues",issues}});
}
var Chain::exportConnections() const {
    const ScopedLock guard(editLock);
    const ScopedLock audio(lock);
    return plan->exportConnections(slots);
}
double RoutePlan::tailLength(const Slots& slots,bool host) const {
    std::array<double,Chain::maxSlots+2*Modulation::maxNodes+1> tails{};
    for (size_t i=0;i<stages.size();++i) {
        const auto& stage=stages[i];
        for (const auto& edge : stage.inputs)
            if (edge.source>=0) tails[i]=jmax(tails[i],tails[(size_t)edge.source]);
        if (stage.index<(int)slots.size() && !slots[stage.index]->bypass)
            tails[i]+=slots[stage.index]->fx->getTailLengthSeconds();
        const int mod=stage.index-(int)slots.size()-1;
        if(mod>=0 && mod<modulation.size() && modulation.player(mod) && !modulation.bypassed(mod))tails[i]=modulation.player(mod)->tail();
        if(mod>=0 && mod<modulation.size() && modulation.audioOsc(mod) && !modulation.bypassed(mod))tails[i]=AnalogOscillator::releaseSeconds;
        if(mod>=0 && mod<modulation.size() && modulation.macroOsc(mod) && !modulation.bypassed(mod))tails[i]=modulation.macroTail(mod);
        if(mod>=0 && mod<modulation.size() && modulation.operatorSynth(mod) && !modulation.bypassed(mod))tails[i]=modulation.operatorTail(mod);
        if(mod>=0 && mod<modulation.size() && modulation.delayProcessor(mod) && !modulation.bypassed(mod))tails[i]+=modulation.delayTail(mod,host);
        if(mod>=0 && mod<modulation.size() && modulation.reverbProcessor(mod) && !modulation.bypassed(mod))tails[i]+=modulation.reverbTail(mod);
        if(mod>=0 && mod<modulation.size() && modulation.phaseDispersionProcessor(mod) && !modulation.bypassed(mod))
            tails[i]+=modulation.phaseDispersionTail(mod);
        if(mod>=0 && mod<modulation.size() && !modulation.bypassed(mod))
            if(auto* warper=modulation.altWarperProcessor(mod))tails[i]+=warper->tail();
        if(mod>=0 && mod<modulation.size() && !modulation.bypassed(mod))
            if(auto* module=modulation.patchModule(mod))tails[i]+=module->tail();
    }
    return tails[stages.size()-1];
}

void RoutePlan::inheritInputs(RoutePlan& previous){
    if(sampleRate!=previous.sampleRate)return;
    // Stage and link ordinals can change when an unrelated connection is edited.
    auto oldLink=previous.inputsByLink.begin();
    for(const auto& [link,index]:inputsByLink){
        while(oldLink!=previous.inputsByLink.end() && oldLink->first<link)++oldLink;
        if(oldLink==previous.inputsByLink.end())break;
        if(oldLink->first!=link)continue;
        const auto [stage,port]=audioInputs[index];
        const auto [oldStage,oldPort]=previous.audioInputs[oldLink->second];
        auto& next=stages[stage].inputs[port];auto& old=previous.stages[oldStage].inputs[oldPort];
        const auto target=next.gain.getTargetValue();next.gain=old.gain;next.gain.setTargetValue(target);
        if(next.delay.getNumSamples()==old.delay.getNumSamples()){
            std::swap(next.delay,old.delay);next.cursor=old.cursor;
            if(next.dryDelay.getNumSamples()==old.dryDelay.getNumSamples())
                std::swap(next.dryDelay,old.dryDelay);
        }
    }
}
void RoutePlan::Input::mix(AudioBuffer<float>& dest, const AudioBuffer<float>& src, int offset, int count, bool observe,
                          AudioBuffer<float>* dry, const AudioBuffer<float>* sourceDry) {
    const int size = delay.getNumSamples();
    for (int done = 0; done < count;) {
        const int n=size?jmin(size-cursor,count-done):count;
        const float start=gain.getCurrentValue(),end=gain.skip(n);
        const auto add=[&](AudioBuffer<float>& target,int channel,const float* samples){
            if(start==end)target.addFrom(channel,done,samples,n,end);
            else target.addFromWithRamp(channel,done,samples,n,start,end);
        };
        const auto read=[&](int ch){return size?delay.getReadPointer(ch,cursor):src.getReadPointer(ch,offset+done);};
        const auto addAudio=[&](int ch,const float* samples){
            if(observe && !transmitting){
                if(start==end && start!=0){
                    const auto range=FloatVectorOperations::findMinAndMax(samples,n);
                    transmitting=jmax(-range.getStart(),range.getEnd())*start>PortActivity::floor;
                }else if(start!=end){
                    for(int k=0;k<n && !transmitting;++k)
                        transmitting=std::abs(samples[k]*(start+(end-start)*k/n))>PortActivity::floor;
                }
            }
            add(dest,ch,samples);
            if(dry && !sourceDry)add(*dry,ch,samples);
        };
        if(monoChannel>=0){
            std::array<float,Modulation::quantum> mono;
            const auto* left=read(0);
            const auto* right=read(1);
            jassert(n<=(int)mono.size());
            for(int i=0;i<n;++i)mono[(size_t)i]=.5f*(left[i]+right[i]);
            addAudio(monoChannel,mono.data());
        }else{
            addAudio(0,read(0));
            addAudio(1,read(1));
        }
        if(size)for(int ch=0;ch<2;++ch)delay.copyFrom(ch,cursor,src,ch,offset+done,n);
        if(sourceDry){
            for(int ch=0;ch<sourceDry->getNumChannels();++ch){
                const auto* samples=size?dryDelay.getReadPointer(ch,cursor):sourceDry->getReadPointer(ch,done);
                add(*dry,ch,samples);
                if(size)dryDelay.copyFrom(ch,cursor,*sourceDry,ch,done,n);
            }
        }
        done+=n;if(size)cursor=(cursor+n)%size;
    }
}
void RoutePlan::render(AudioBuffer<float>& audio, Slots& slots, MidiBuffer& midi, AudioPlayHead* head, int block,const std::function<void(int)>& advance,int remaining) {
    midiOutput.clear();
    const MidiBuffer noMidi;
    const auto collectMidi=[&](Stage& stage,int offset,int count){
        for(const auto& edge:stage.midiSources){
            if(edge.source<0)stage.events.addEvents(midi,offset,count,-offset);
            else {
                const auto& source=stages[edge.source].events;
                if(edge.port==0)stage.events.addEvents(source,0,count,0);
                else for(const auto event:source)
                    if(event.getMessage().getChannel()==edge.port)
                        stage.events.addEvent(event.data,event.numBytes,event.samplePosition);
            }
        }
    };
    const bool observe=observeSamples>0, wires=observe && observeWires;
    if(observe){
        observeSamples=jmax(0,observeSamples-audio.getNumSamples());rendered=true;
        if(wires){
            inputActivity.peaks[0]=jmax(inputActivity.peaks[0],audio.getMagnitude(0,audio.getNumSamples()));
            inputActivity.midi|=!midi.isEmpty();
        }
    }
    const bool modded=modulation.size()>0;
    const auto timing=(modded || advance) && head?head->getPosition():Optional<AudioPlayHead::PositionInfo>{};
    ModClock start{modulation.localBeat,modulation.tempo,modulation.localSeconds,true,false};
    bool reanchor=false;
    if(timing){
        start.playing=timing->getIsPlaying();
        start.transportStarted=start.playing && !wasPlaying;
        if(auto sig=timing->getTimeSignature();sig && sig->numerator>0 && sig->denominator>0)
            start.beatsPerBar=4.*sig->numerator/sig->denominator;
        if(auto bpm=timing->getBpm();bpm && *bpm>0 && std::isfinite(*bpm))start.bpm=*bpm;
        if(auto sec=timing->getTimeInSeconds())start.seconds=*sec;
        else if(auto samples=timing->getTimeInSamples())start.seconds=*samples/sampleRate;
        if(auto ppq=timing->getPpqPosition()){start.beat=*ppq;start.hostBeat=timing->getBpm().hasValue();}
        else if(timing->getTimeInSeconds() || timing->getTimeInSamples())start.beat=start.seconds*start.bpm/60;
        if(auto samples=timing->getTimeInSamples()){
            reanchor=!expectedPosition || std::abs((double)*samples-(double)*expectedPosition)>1 || start.playing!=wasPlaying;
            if(reanchor)modulation.subOffset=(int)((*samples%Modulation::quantum+Modulation::quantum)%Modulation::quantum);
            expectedPosition=*samples+(start.playing?audio.getNumSamples():0);
        }
    }
    const bool transportPlaying=timing && start.playing;
    if(!transportPlaying || audio.getNumSamples()>0)wasPlaying=transportPlaying;
    modulation.lastTempo=start.bpm;modulation.lastHostClock=start.hostBeat;
    modulation.lastHostTempo=timing && timing->getBpm() && *timing->getBpm()>0;
    for (int offset=0;offset<audio.getNumSamples();) {
        int count=jmin(block,audio.getNumSamples()-offset);
        ModClock clock=start;
        clock.transportStarted=start.transportStarted && offset==0;
        AudioPlayHead* childHead=head;
        if(modded || advance){
            // A host MIDI cable alone must not split the block seen by every plug-in.
            if(!midiThruOnly || advance)count=jmin(count,Modulation::quantum-(modded?modulation.subOffset:0));
            double elapsed=start.playing?offset/sampleRate:0;
            clock.beat+=elapsed*clock.bpm/60;clock.seconds+=elapsed;
            if(timing && timing->getIsLooping() && clock.playing){
                if(auto loop=timing->getLoopPoints();loop && loop->ppqEnd>loop->ppqStart){
                    double span=loop->ppqEnd-loop->ppqStart;
                    if(clock.beat>=loop->ppqEnd){
                        double skipped=std::floor((clock.beat-loop->ppqStart)/span)*span;
                        clock.beat-=skipped;clock.seconds-=skipped*60/clock.bpm;
                    }
                    double until=(loop->ppqEnd-clock.beat)*60*sampleRate/clock.bpm;
                    if(until>0 && until<count)count=jmax(1,(int)std::ceil(until-1.e-8));
                }
            }
            if(timing){
                sliceHead.position=*timing;sliceHead.position.setPpqPosition(clock.beat);
                sliceHead.position.setTimeInSeconds(clock.seconds);
                sliceHead.position.setTimeInSamples((int64)std::llround(clock.seconds*sampleRate));
                childHead=&sliceHead;
            }
        }
        if(advance && remaining>0)count=jmin(count,remaining);
        if(analysis.active())analysis.process(-1,audio,offset,count);
        for (auto& stage : stages) {
            const int powerIndex=stage.modulationNode>=0?(int)slots.size()+1+stage.modulationNode:stage.index;
            const bool switched=modulation.hasPower(powerIndex);
            if(switched)modulation.updatePower(powerIndex);
            if(stage.modulationNode>=0){
                const int index=stage.modulationNode,tap=modulation.audioTap(index);
                if(modulation.isMidiSource(index)){
                    // Keep forwarding the original messages on bypass, including Note Off.
                    stage.events.clear();
                    collectMidi(stage,offset,count);
                    modulation.renderMidiSource(index,count,stage.events,clock,observe?scopeWidth:0);
                    if(wires)stage.activity.midi|=!stage.events.isEmpty();
                    continue;
                }else if(modulation.isMidiEffect(index)){
                    stage.events.clear();
                    collectMidi(stage,offset,count);
                    midiEffectInput.swapWith(stage.events);
                    stage.events.clear();
                    modulation.renderPatchModule(index,stage.buffer,stage.extra,count,midiEffectInput,clock,
                                                  &stage.events,offset==0 && releaseMidi);
                    if(wires)stage.activity.midi|=!stage.events.isEmpty();
                    continue;
                }else if(modulation.patchModule(index)){
                    auto* output=stage.midiOutputConnected?&stage.events:nullptr;
                    if(output)output->clear();
                    modulation.renderPatchModule(index,stage.buffer,stage.extra,count,noMidi,clock,output,offset==0 && releaseMidi);
                    if(output && wires && !output->isEmpty()){
                        stage.activity.midi=true;
                        for(const auto event:*output)
                            if(const int channel=event.getMessage().getChannel();channel>0)
                                stage.activity.midiChannels|=uint16_t(1u<<(channel-1));
                    }
                }else{
                    const auto& input=tap<0?audio:stages[stageFor[tap]].output(modulation.tapPort(index));
                    const int begin=tap<0?offset:0;
                    modulation.renderNode(index,count,tap==-2?nullptr:input.getReadPointer(0,begin),tap==-2?nullptr:input.getReadPointer(1,begin),clock,0);
                }
                if(observe)modulation.collectScope(index,count,scopeWidth);
                continue;
            }
            const int modIndex=stage.index-(int)slots.size()-1;
            auto* scanner=modIndex>=0?modulation.scannerProcessor(modIndex):nullptr;
            auto* dry=stage.dry.getNumChannels()?&stage.dry:nullptr;
            if(dry)dry->clear(0,count);
            if(stage.buffer.getNumChannels()){
                // Keep the preallocated storage. Mix only L/R; every other enabled input receives silence.
                if(stage.index<(int)slots.size())
                    stage.buffer.setSize(stage.buffer.getNumChannels(),count,false,false,true);
                stage.buffer.clear(0,count);
                if(scanner)scanner->clearInputs(count);
                stage.sidechain.clear();
                for(auto& input:stage.inputs){
                    if(switched && modIndex>=0)input.gain.setTargetValue(modulation.powerOff(powerIndex)?1.f:input.activeGain);
                    const bool external=input.source<0;
                    const bool side=input.toPort==1 && stage.sidechain.getNumChannels()!=0;
                    auto& destination=side?stage.sidechain:scanner?scanner->input(input.toPort):stage.buffer;
                    auto* dryDestination=side?nullptr:dry;
                    const auto* sourceDry=dryDestination && !external && stages[input.source].dry.getNumChannels()?&stages[input.source].dry:nullptr;
                    input.mix(destination,external?audio:stages[input.source].output(input.fromPort),external?offset:0,count,wires,dryDestination,sourceDry);
                }
            }
            if(switched && (stage.index<(int)slots.size() || (modIndex>=0 && modulation.saturatorProcessor(modIndex)))){
                AudioBuffer<float> stereo(stage.buffer.getArrayOfWritePointers(),2,count);
                stage.powerDelay.process(stereo,modulation.powerOff(powerIndex));
            }
            if(stage.index>(int)slots.size()){
                const int index=modIndex;
                const bool shaper=modulation.isShaper(index);
                const bool fm=modulation.operatorSynth(index)!=nullptr;
                const bool image=modulation.imageScanner(index)!=nullptr;
                for(auto& output:stage.extra)output.clear(0,count);
                if(auto* module=modulation.patchModule(index)){
                    if(module->type.instrument || module->type.midiInput){
                        stage.events.clear();
                        // install() already discards voices when their MIDI path changes.
                        // A later reset here would eat a manual strike before the first block.
                        collectMidi(stage,offset,count);
                        if(wires)stage.activity.midi|=!stage.events.isEmpty();
                    }
                    modulation.renderPatchModule(index,stage.buffer,stage.extra,count,stage.events,clock,nullptr,false,&stage.sidechain);
                }else if(scanner){
                    modulation.renderScanner(index,stage.buffer,count,observe);
                }else if(modulation.altWarperProcessor(index)){
                    modulation.renderAltWarper(index,stage.buffer,count);
                }else if(modulation.phaseDispersionProcessor(index)){
                    modulation.renderPhaseDispersion(index,stage.buffer,count);
                }else if(image){
                    modulation.renderImageScanner(index,stage.buffer,count,clock,observe);
                }else if(modulation.bypassed(index)){
                    // A bypassed splitter carries the dry stereo signal on its first port only.
                    if(stage.utility)for(auto& output:stage.utility->extra)output.clear(0,count);
                    if(fm)modulation.renderOperator(index,stage.buffer,stage.extra.front(),count,stage.events,clock,false);
                }else if(modulation.isBuiltinInstrument(index)){
                    stage.events.clear();
                    collectMidi(stage,offset,count);
                    if(modulation.audioOsc(index)){
                        modulation.renderOsc(index,stage.buffer,count,stage.events);
                    }else if(modulation.macroOsc(index)){
                        modulation.renderMacroOsc(index,stage.buffer,stage.extra.front(),count,stage.events,clock);
                    }else if(fm){
                        modulation.renderOperator(index,stage.buffer,stage.extra.front(),count,stage.events,clock,stage.vcoConnected);
                    }else{
                        auto* player=modulation.player(index);
                        if(offset==0 && releaseMidi)player->reset();
                        modulation.renderSampler(index,stage.buffer,count,stage.events,clock);
                        if(observe)modulation.scope(index).position=player->playhead();
                    }
                    if(wires)stage.activity.midi|=!stage.events.isEmpty();
                }else if(modulation.saturatorProcessor(index)){
                    modulation.renderSaturator(index,stage.buffer,count);
                }else if(modulation.eqProcessor(index)){
                    modulation.renderEQ(index,stage.buffer,count);
                }else if(modulation.reverbProcessor(index) || modulation.delayProcessor(index)){
                    std::array<float,Modulation::quantum> dryGains;
                    auto* gains=dry?dryGains.data():nullptr;
                    if(modulation.reverbProcessor(index))modulation.renderReverb(index,stage.buffer,count,gains);
                    else modulation.renderDelay(index,stage.buffer,count,clock,gains);
                    if(dry)for(int ch=0;ch<2;++ch){
                        auto* remaining=dry->getWritePointer(ch);
                        auto* removed=dry->getWritePointer(ch+2);
                        for(int i=0;i<count;++i){
                            const float next=remaining[i]*dryGains[i];
                            removed[i]+=remaining[i]-next;
                            remaining[i]=next;
                        }
                    }
                }else if(modulation.isFilter(index)){
                    modulation.renderFilter(index,stage.buffer,count);
                }else if(stage.utility){
                    stage.utility->process(stage.buffer,count,dry);
                    modulation.applyVca(index,stage.buffer,count,dry);
                }
                else if(shaper && !stage.inputs.empty())modulation.renderShaperAudio(index,stage.buffer,count);
                float peak=0;
                const int ports=stage.outputCount();
                for(int p=0;p<ports;++p){
                    const auto& output=stage.output(p);
                    if(!shaper || wires){
                        const float magnitude=scanner?jmax(output.getMagnitude(0,0,count),output.getMagnitude(1,0,count)):output.getMagnitude(0,count);
                        peak=jmax(peak,magnitude);
                        if(wires)stage.activity.peaks[p]=jmax(stage.activity.peaks[p],magnitude);
                    }
                    if(analysis.active())analysis.process(stage.index,output,0,count,p);
                }
                if((fm || image || modulation.patchModule(index)) && observe)modulation.collectScope(index,count,scopeWidth);
                if(!shaper && !fm && !image && !modulation.patchModule(index))modulation.reportAudioPeak(index,peak);
                continue;
            }
            stage.events.clear();
            const bool output=stage.index==(int)slots.size();
            const bool accepts= !output && (slots[stage.index]->type.isInstrument || slots[stage.index]->fx->acceptsMidi());
            const bool off=!output && (switched?modulation.powerOff(stage.index):slots[stage.index]->bypass);
            const bool resumed=stage.wasOff && !off && accepts;
            stage.wasOff=off;
            if(resumed || (offset==0 && ((releaseMidi && accepts) || (!output && slots[stage.index]->resetMidi) || (releaseMidiOutput && output))))
                for(int ch=1;ch<=16;++ch){
                    stage.events.addEvent(MidiMessage::controllerEvent(ch,64,0),0);
                    stage.events.addEvent(MidiMessage::allNotesOff(ch),0);
                }
            if(!output)slots[stage.index]->resetMidi=false;
            collectMidi(stage,offset,count);
            if (stage.index == (int) slots.size()) {
                midiOutput.addEvents(stage.events,0,count,offset);
                if(dry)for(int ch=0;ch<2;++ch)stage.buffer.addFrom(ch,0,*dry,ch+2,0,count);
                for (int ch=0; ch<2; ++ch) audio.copyFrom(ch,offset,stage.buffer,ch,0,count);
            } else if (auto& slot = slots[stage.index]; !off) {
                const bool mono=slot->type.isInstrument && slot->fx->getTotalNumOutputChannels()==1;
                if(modded && (modulation.subOffset==0 || reanchor))modulation.applyTargets(stage.index);
                slot->fx->setPlayHead(childHead);
                if(mono){
                    AudioBuffer<float> view(stage.buffer.getArrayOfWritePointers(),1,count);
                    slot->fx->processBlock(view,stage.events);
                    stage.buffer.copyFrom(1,0,stage.buffer,0,0,count);
                }else slot->fx->processBlock(stage.buffer,stage.events);
            }
            if(wires && !output){
                stage.activity.peaks[0]=jmax(stage.activity.peaks[0],stage.buffer.getMagnitude(0,0,count),
                                             stage.buffer.getMagnitude(1,0,count));
                stage.activity.midi|=!stage.events.isEmpty();
            }
            if(analysis.active() && stage.index<(int)slots.size())analysis.process(stage.index,stage.buffer,0,count);
        }
        if(advance && remaining>0){advance(count);remaining-=count;}
        offset+=count;
        reanchor=false;
        if(modded){
            modulation.subOffset=(modulation.subOffset+count)%Modulation::quantum;
            double dt=clock.playing?count/sampleRate:0;
            modulation.localBeat=clock.beat+dt*clock.bpm/60;modulation.localSeconds=clock.seconds+dt;
        }
    }
    midi.swapWith(midiOutput);
    releaseMidi=false;
    releaseMidiOutput=false;
}
bool Chain::prepareLayout(const Slots& nodes, var& model, bool restoring) {
    bool migratedRange=false;
    Modulation::completeDefinitions(model);
    require(!model.hasProperty("dryCompensation") || model["dryCompensation"].isBool(),"Invalid Dry Compensation setting.");
    auto* positions = model["positions"].getDynamicObject();
    require(positions && model["controls"].isArray(), "Invalid patch layout.");
    if(model.hasProperty("editorScales")){
        auto* scales=model["editorScales"].getDynamicObject();
        require(scales!=nullptr,"Invalid editor scales.");
        for(const auto& entry:scales->getProperties())
            require(slotIndex(nodes,entry.name.toString())>=0 && number(entry.value) && (double)entry.value>=0.25 && (double)entry.value<=4.0,
                    "Invalid editor scale.");
    }
    for(const char* field:{"controllerPosition","analyzerPosition"})if(model.hasProperty(field)){
        for(const char* axis:{"x","y"}){
            const var& v=model[field][axis];
            require(number(v) && std::abs((double)v)<=65536,"Invalid system node position.");
        }
    }
    for (auto& prop : positions->getProperties()) {
        auto id = prop.name.toString();
        auto* mods=model["mods"].getArray();
        bool isMod=mods && std::any_of(mods->begin(),mods->end(),[&](const var& m){return m["id"].toString()==id;});
        require(id == "IN" || id == "OUT" || slotIndex(nodes,id) >= 0 || isMod, "Unknown node position.");
        for (auto key : {"x","y"}) require(number(prop.value[key]) && std::abs((double)prop.value[key])<=65536, "Invalid node position.");
    }
    std::set<String> ids;
    if(model.hasProperty("panelWidgets")){
        const auto* widgets=model["panelWidgets"].getArray();
        require(widgets && widgets->size()<=128,"Invalid Panel component collection.");
        for(const auto& item:*widgets){
            const auto id=item["id"].toString(),kind=item["kind"].toString();
            require(item["id"].isString() && id.trim().isNotEmpty() && ids.insert(id).second &&
                    item["name"].isString() && item["name"].toString().trim().isNotEmpty(),"Invalid Panel component.");
            validatePanelBounds(item["bounds"],kind=="modulationScope"?74:50);validatePanelColour(item);
            validatePanelNameVisibility(item);
            if(kind=="snapshotBar"){
                auto* entries=item["snapshots"].getArray();std::set<String> unique;
                require(entries && entries->size()<=8,"Invalid Snapshot Bar entries.");
                for(const auto& entry:*entries)require(entry.isString() && entry.toString().isNotEmpty() && unique.insert(entry.toString()).second,"Invalid Snapshot Bar entry.");
            }else if(kind=="snapshotMorph"){
                require(item["a"].isString() && item["b"].isString() && number(item["value"]) &&
                        (double)item["value"]>=0. && (double)item["value"]<=1.,"Invalid Snapshot Morph settings.");
            }else if(kind=="modulationScope"){
                const auto source=item["source"].toString();
                require(item["source"].isString(),"Invalid Modulation Scope source.");
                bool available=source.isEmpty();
                if(auto* mods=model["mods"].getArray())for(const auto& mod:*mods){
                    const auto type=mod["kind"].toString();
                    if(mod["id"].toString()!=source)continue;
                    const auto* module=patchModuleType(type);
                    available=module?module->values.size()!=0:type!="trigger" && (!hasBuiltinAudioPorts(type) || Modulation::isShaperKind(type) || type=="operatorFm" || type=="imageScanner");
                    if(available)Modulation::valuePort(mod,item["sourcePort"]);
                }
                require(available,"Unknown Modulation Scope source.");
            }else{
                require((kind=="modeSelector" || kind=="parameterReadout") && item["node"].isString() && item["key"].isString(),"Invalid Panel parameter binding.");
                require(!item.hasProperty("showBase") || item["showBase"].isBool(),"Invalid base value visibility.");
                // A missing target (for example a removed EQ band) is an unbound display.
            }
        }
    }
    if(model.hasProperty("mirrors")){
        const auto* mirrors=model["mirrors"].getArray();
        require(mirrors!=nullptr,"Invalid Sharingan collection.");
        for(const auto& m:*mirrors){
            const auto id=m["id"].toString(),source=m["source"].toString();
            require(m["id"].isString() && id.trim().isNotEmpty() && ids.insert(id).second && m["kind"].toString()=="sharingan" && m["source"].isString(),"Invalid Sharingan.");
            bool exists=source.isEmpty() || slotIndex(nodes,source)>=0;
            if(auto* mods=model["mods"].getArray())for(const auto& mod:*mods)exists|=mod["id"].toString()==source;
            require(exists,"Unknown Sharingan source.");validatePanelBounds(m["bounds"]);
            validatePanelNameVisibility(m);
        }
    }
    if(model.hasProperty("analyzers")){
        const auto* meters=model["analyzers"].getArray();
        require(meters!=nullptr,"Invalid panel analyzers.");
        for(const auto& m:*meters){
            const auto id=m["id"].toString(),kind=m["kind"].toString(),source=m["source"].toString();
            require(m["id"].isString() && id.trim().isNotEmpty() && ids.insert(id).second
                    && m["name"].isString() && m["name"].toString().trim().isNotEmpty()
                    && (kind=="peak" || kind=="monoPeak" || kind=="loudness" || kind=="oscilloscope" || kind=="spectrum" || kind=="correlation"),"Invalid analyzer.");
            if(m.hasProperty("orientation") && (kind=="peak" || kind=="monoPeak" || kind=="loudness"))
                require(m["orientation"]==var("vertical") || m["orientation"]==var("horizontal"),"Invalid meter orientation.");
            if(kind=="loudness")for(const char* key:{"showM","showS","showI"})
                require(!m.hasProperty(key) || m[key].isBool(),"Invalid loudness reading visibility.");
            require(m["source"].isString() && (source.isEmpty() || source=="IN" || audioNodeIndex(nodes,model,source)>=0),"Unknown analyzer input.");
            validatePanelBounds(m["bounds"]);validatePanelColour(m);
            validatePanelNameVisibility(m);
        }
    }
    if(model.hasProperty("texts")){
        const auto* texts=model["texts"].getArray();
        require(texts!=nullptr,"Invalid panel text collection.");
        for(const auto& item:*texts){
            const auto id=item["id"].toString(),kind=item["kind"].toString();
            require(item["id"].isString() && id.trim().isNotEmpty() && ids.insert(id).second
                    && (kind=="label" || kind=="comment") && item["text"].isString(),"Invalid panel text.");
            require(kind!="label" || !item["text"].toString().containsAnyOf("\r\n"),"A Label must be single-line.");
            validatePanelBounds(item["bounds"],kind=="label"?24:40);
            validatePanelColour(item);
        }
    }
    if(model.hasProperty("regions")){
        const auto* regions=model["regions"].getArray();
        require(regions!=nullptr,"Invalid panel regions.");
        for(const auto& region:*regions){
            const auto& id=region["id"];
            require(id.isString() && id.toString().trim().isNotEmpty() && ids.insert(id.toString()).second
                    && region["name"].isString() && region["name"].toString().trim().isNotEmpty(),
                    "A region needs a valid name and a unique ID.");
            validatePanelBounds(region["bounds"]);
            validatePanelColour(region);
        }
    }
    auto& controls=*model["controls"].getArray();
    const int legacyColumns=jmax(3,(controls.size()+409)/410);
    for (int index=0;index<controls.size();++index) {
        auto& c=controls.getReference(index);
        auto id = c["id"].toString(), type = c["type"].toString();
        require(id.isNotEmpty() && ids.insert(id).second && c["name"].toString().trim().isNotEmpty(), "Invalid panel control.");
        require(type=="slider" || type=="button" || type=="knob" || type=="vector", "Unknown panel control type.");
        prepareControlBounds(c,index,legacyColumns);
        validatePanelColour(c);
        validatePanelNameVisibility(c);
        auto* control=c.getDynamicObject();
        if(!c.hasProperty("autoName"))control->setProperty("autoName",stockControlName(c["name"].toString()).isNotEmpty());
        require(c["autoName"].isBool(),"Invalid control naming mode.");
        if(!c.hasProperty("defaultName"))control->setProperty("defaultName",c["name"].toString());
        require(c["defaultName"].isString() && c["defaultName"].toString().trim().isNotEmpty(),"The control is missing its default name.");
        if((bool)c["autoName"]){
            const auto stock=stockControlName(c["defaultName"].toString());
            if(stock.isNotEmpty())control->setProperty("defaultName",stock);
        }
        if (c.hasProperty("orientation")) {
            auto axis = c["orientation"].toString();
            require(type!="button" && (axis=="horizontal" || axis=="vertical"), "Invalid control orientation.");
        }
        if(c.hasProperty("showValue"))require(type=="button" && c["showValue"].isBool(),"Invalid button value visibility.");
        if (c.hasProperty("buttonMode")) {
            auto mode = c["buttonMode"].toString();
            require(type=="button" && (mode=="toggle" || mode=="trigger"), "Invalid button mode.");
        }
        require(number(c["min"]) && number(c["max"]) && number(c["value"]), "Enter a valid control value.");
        double lo=c["min"], hi=c["max"], value=c["value"];
        require(lo<hi && std::isfinite(hi-lo) && value>=lo && value<=hi, "Minimum must be below Maximum, and the current value must be within that range.");
        require(type!="button" || value==lo || value==hi, "The button value must match its Off or On value.");
        if(type!="vector"){
            // Older presets had arbitrary units and inferred polarity from the endpoints.
            if(!c.hasProperty("bipolar"))control->setProperty("bipolar",lo<0.);
            require(c["bipolar"].isBool(),"Invalid panel control polarity.");
            const double floor=(bool)c["bipolar"]?-100.:0.;
            if(restoring && (lo<floor || hi>100.)){
                const double position=(value-lo)/(hi-lo);
                double low=jlimit(floor,100.,lo),high=jlimit(floor,100.,hi);
                if(high-low<.1){low=hi<=0.?floor:0.;high=hi<=0. && floor<0.?0.:100.;}
                control->setProperty("min",low);control->setProperty("max",high);
                control->setProperty("value",value==lo?low:value==hi?high:jlimit(low,high,low+position*(high-low)));
                migratedRange=true;
            }else require(lo>=floor && hi<=100.,"Panel control endpoints exceed the percentage range.");
        }
        const int outputs=type=="vector"?vectorOutputs(c["vectorMode"].toString()):0;
        if(type=="vector")require(outputs && lo==-100 && hi==100 && number(c["y"]) &&
            (double)c["y"]>=lo && (double)c["y"]<=hi,"Invalid vector pad coordinates or mode.");
        require(c["maps"].isArray(), "Invalid control mappings.");
        std::set<std::pair<String,String>> used;
        auto& maps=*c["maps"].getArray();
        for (auto& m : maps) {
            if(outputs)require(m["output"].isInt() && (int)m["output"]>=0 && (int)m["output"]<outputs,"Invalid vector output.");
            auto node=m["node"].toString(), key=m["key"].toString();
            int i = slotIndex(nodes,node);
            auto* mods=model["mods"].getArray();
            if(key==Modulation::powerKey){
                if(i<0){
                    require(mods!=nullptr,"On/Off target unavailable.");
                    auto it=std::find_if(mods->begin(),mods->end(),[&](const var& mod){return mod["id"].toString()==node;});
                    require(it!=mods->end(),"On/Off target unavailable.");
                    // Reserve the property before a DAW automation callback can write it.
                    if(!it->hasProperty("bypass"))it->getDynamicObject()->setProperty("bypass",false);
                }
                m.getDynamicObject()->setProperty("label","On/Off");
            }else{
                BuiltinBinding binding;
                if(i<0 && mods)for(const auto& mod:*mods)if(mod["id"].toString()==node){binding=builtinBinding(mod,key);break;}
                auto* target=i>=0?parameter(*nodes[i],key):nullptr;
                require(binding.spec || target,"The mapped parameter is unavailable.");
                const auto savedLabel=m["label"].toString();
                const bool oldOscTune=binding.spec && key=="tune" && savedLabel=="Tune" && binding.spec->supports("osc");
                const bool oldRoot=binding.spec && isBuiltinRootParameter(binding.spec->key) && savedLabel=="Root Note";
                if(savedLabel.trim().isEmpty() || oldOscTune || oldRoot || (binding.spec && key=="index" && isLegacyWavetablePositionLabel(savedLabel))){
                    const auto label=binding.spec?binding.spec->label(binding.element):target->getName(96);
                    m.getDynamicObject()->setProperty("label",label.isEmpty()?key:label);
                }
            }
            require(used.emplace(node,key).second,String::fromUTF8("This parameter is already mapped to the control."));
            for (auto k : {"low","high"}) require(number(m[k]) && (double)m[k]>=0 && (double)m[k]<=1,String::fromUTF8("Target range must be within 0–100%."));
        }
        if((bool)c["autoName"]){
            auto title=maps.isEmpty()?c["defaultName"].toString():maps[0]["label"].toString();
            if(maps.size()>1)title+=" +"+String(maps.size()-1);
            control->setProperty("name",title);
        }
    }
    if(model.hasProperty("controlGroups")){
        const auto* groups=model["controlGroups"].getArray();
        require(groups!=nullptr,"Invalid panel control groups.");
        std::map<String,String> available;
        for(const auto& c:controls)available.emplace(c["id"].toString(),c["type"].toString());
        for(const auto& group:*groups){
            const auto id=group["id"].toString(),type=group["type"].toString();
            require(group["id"].isString() && id.trim().isNotEmpty() && ids.insert(id).second &&
                    group["name"].isString() && group["name"].toString().trim().isNotEmpty() &&
                    (type=="slider" || type=="knob" || type=="button"),"Invalid panel control group.");
            validatePanelBounds(group["bounds"]);
            validatePanelNameVisibility(group);
            const auto* members=group["members"].getArray();
            require(members && (members->size()==2 || members->size()==4),"Expected two or four control channels.");
            for(const auto& member:*members){
                const auto it=available.find(member.toString());
                require(member.isString() && it!=available.end() && it->second==type,"Missing, duplicated or incompatible control channel.");
                available.erase(it);
            }
        }
    }
    return migratedRange;
}
void Chain::installPlan(std::unique_ptr<RoutePlan> next,var& model,PlanInstall reason) {
    const bool restoring=reason==PlanInstall::restore;
    const ScopedLock guard(lock);
    if(plan){
        if(reason!=PlanInstall::prepare)next->wasPlaying=plan->wasPlaying;
        next->releaseMidi=plan->releaseMidi || restoring || JSON::toString(layout["midiLinks"])!=JSON::toString(model["midiLinks"]);
        next->releaseMidiOutput=plan->releaseMidiOutput || (next->releaseMidi && !plan->stages.back().midiSources.empty());
    }
    if (compensateBypass) dryDelay.prepare(next->latency);
    next->modulation.install(!restoring && plan?&plan->modulation:nullptr,model,restoring);
    if(plan && !restoring){
        next->analysis.inherit(plan->analysis);
        next->observeSamples=plan->observeSamples;next->observeWires=plan->observeWires;next->lastPollMs=plan->lastPollMs;
        next->rendered=plan->rendered && plan->sampleRate==next->sampleRate;
        if(plan->sampleRate==next->sampleRate)for(auto& stage:next->stages)if(stage.utility)
            for(auto& old:plan->stages)if(old.utility && old.utility->id==stage.utility->id){
                stage.utility->inherit(*old.utility);break;
            }
    }
    if(plan && !restoring)plan->modulation.restoreRemoved(next->modulation);
    if(plan && reason==PlanInstall::liveEdit)next->inheritInputs(*plan);
    plan.swap(next);
}
void Chain::rebuild(PlanInstall reason) {
    installPlan(std::make_unique<RoutePlan>(slots,layout,blockSize,sampleRate,&samples,nullptr,&images),layout,reason);
}
namespace {
struct BuiltinEdit {int index; BuiltinBinding binding; double value;};

int modRouteIndex(const var& layout,const var& identity){
    const auto& routes=layout["modRoutes"];
    for(int i=0;i<routes.size();++i){
        const auto& route=routes[i];
        if(route["from"]==identity["from"] && route["to"]==identity["to"] &&
           route["key"]==identity["key"] && (int)route["fromPort"]==(int)identity["fromPort"])return i;
    }
    throw std::runtime_error("The modulation mapping no longer exists.");
}

bool collectBuiltinEdits(const var& previous,const var& next,std::vector<BuiltinEdit>& edits){
    if(!previous.isArray() || !next.isArray() || previous.size()!=next.size())return false;
    for(int i=0;i<next.size();++i){
        const auto& before=previous[i];const auto& after=next[i];
        if(JSON::toString(before)==JSON::toString(after))continue;
        const auto kind=before["kind"].toString();
        const auto* moduleType=patchModuleType(kind);
        if(before["kind"]!=after["kind"])return false;
        const bool scanner=Scanner::inputCountFor(kind)>0, lfo=kind=="lfo", segments=kind=="segments";
        if(!moduleType && kind!="phaseDispersion" && !scanner && !lfo && !segments)return false;
        auto comparison=after.clone();
        auto* object=comparison.getDynamicObject();
        for(const auto& entry:after.getDynamicObject()->getProperties()){
            const auto& candidate=entry.value;
            const auto& prior=before[entry.name];
            if(candidate.equalsWithSameType(prior))continue;
            const auto key=entry.name.toString();
            // These controls change running DSP state without altering the route plan.
            if(scanner && key!="scan")return false;
            if(lfo && key!="rate" && key!="phase")return false;
            if(segments && key!="duration")return false;
            if(key.startsWith("traceUnipolar"))return false;
            if(moduleType && key=="textureMode" &&
                (isTexturePendulum(moduleType->kind,(int)prior) || isTexturePendulum(moduleType->kind,(int)candidate)))return false;
            const auto binding=builtinBinding(after,key);
            if(!binding.spec)return false;
            object->setProperty(entry.name,prior);
            const double value=candidate;
            const auto& spec=*binding.spec;
            const auto validType=spec.scale==BuiltinControl::toggle?candidate.isBool():number(candidate);
            require(validType && value>=spec.low && value<=spec.high
                && (!spec.discreteId() || value==std::floor(value)),
                "Invalid module parameter: "+key);
            edits.push_back({i,binding,value});
        }
        if(JSON::toString(before)!=JSON::toString(comparison))return false;
    }
    return true;
}
}
var Chain::modRoute(const var& identity) const {
    const ScopedLock edit(editLock);
    return layout["modRoutes"][modRouteIndex(layout,identity)].clone();
}
var Chain::editModRoute(const var& identity,const var& settings){
    const ScopedLock edit(editLock);
    require(settings.isObject() && (settings.hasProperty("depth") || settings.hasProperty("polarity")),
        "Invalid modulation mapping edit.");
    const int index=modRouteIndex(layout,identity);
    auto& routes=*layout["modRoutes"].getArray();
    auto next=routes[index].clone();
    auto* definition=next.getDynamicObject();
    if(settings.hasProperty("depth"))definition->setProperty("depth",settings["depth"]);
    if(settings.hasProperty("polarity")){
        if(settings["polarity"].isVoid())definition->removeProperty("polarity");
        else definition->setProperty("polarity",settings["polarity"]);
    }
    auto result=next.clone();
    const ScopedLock guard(lock);
    plan->modulation.editRoute(index,next);
    routes.set(index,std::move(next));
    return result;
}
void Chain::editPatch(var next, const String& changedControl,const var& newInstrument) {
    const ScopedLock edit(editLock);
    // Only explicit add operations request a cable. Undo, recall and manual edits keep their exact graph.
    if(newInstrument.isObject())connectInstrument(next,newInstrument["id"].toString(),newInstrument["midiPosition"]);
    // Persisted EQ targets address numbered slots, never positions in the visible list.
    // Remove obsolete targets in the same edit as deleting or retyping a band.
    if(auto* mods=next["mods"].getArray())for(const auto& m:*mods){
        if(m["kind"].toString()!="eq" || !m["bands"].isArray())continue;
        const auto nodeId=m["id"].toString();
        const int old=plan->modulation.find(nodeId);
        if(old<0 || !plan->modulation.eqProcessor(old))continue;
        const auto& before=layout["mods"][old];
        for(int slot=0;slot<4;++slot){
            const auto* prior=eqBand(before,slot);const auto* now=eqBand(m,slot);
            if(!prior || (now && prior->getProperty("type","bell")==now->getProperty("type","bell")))continue;
            for(const auto& spec:builtinControls){
                if(!spec.bandParameter() || !spec.activeForBand(*prior) || (now && spec.activeForBand(*now)))continue;
                const auto key=eqBandKey(slot,spec.key);
                auto remove=[&](var& array,const char* destination){
                    if(auto* rows=array.getArray())rows->removeIf([&](const var& row){return row[destination]==m["id"] && row["key"]==var(key);});
                };
                var routes=next["modRoutes"],bases=next["modBases"];remove(routes,"to");remove(bases,"node");
                if(auto* controls=next["controls"].getArray())for(const auto& c:*controls){var maps=c["maps"];remove(maps,"node");}
            }
        }
    }
    prepareLayout(slots,next);
    if(changedControl.isNotEmpty()){
        auto& control=controlById(next,changedControl);
        const auto type=control["type"].toString();
        if(type=="slider" || type=="knob"){
            const auto& previous=*layout["controls"].getArray();
            const auto prior=std::find_if(previous.begin(),previous.end(),[&](const var& c){
                return c["id"]==control["id"] && c["type"]==control["type"];
            });
            if(prior!=previous.end() && (*prior)["bipolar"]!=control["bipolar"]){
                // Convert the current position, including automation newer than the editor's copy.
                const double oldMin=(*prior)["min"],oldMax=(*prior)["max"],oldValue=(*prior)["value"];
                const double lo=control["min"],hi=control["max"];
                const double position=(oldValue-oldMin)/(oldMax-oldMin);
                control.getDynamicObject()->setProperty("value",jlimit(lo,hi,lo+position*(hi-lo)));
            }
        }
    }
    std::unique_ptr<RoutePlan> replacement;
    static constexpr const char* graphKeys[]={"links","midiLinks","modRoutes","bpm","dryCompensation"};
    bool graphChanged=std::any_of(std::begin(graphKeys),std::end(graphKeys),[&](const char* key){
        return JSON::toString(next[key])!=JSON::toString(layout[key]);
    });
    std::vector<BuiltinEdit> builtinEdits;
    if(!graphChanged && JSON::toString(next["mods"])!=JSON::toString(layout["mods"]))
        graphChanged=!collectBuiltinEdits(layout["mods"],next["mods"],builtinEdits);
    const auto panelSources=[](const var& patch){
        std::set<std::tuple<String,String,int>> sources;
        if(auto* widgets=patch["panelWidgets"].getArray())for(const auto& w:*widgets){
            const auto kind=w["kind"].toString();
            if(kind=="modulationScope" && w["source"].toString().isNotEmpty())sources.emplace(kind,w["source"].toString(),(int)w["sourcePort"]);
            if(kind=="modeSelector" && w["key"].toString()=="mode")sources.emplace(kind,w["node"].toString(),0);
        }
        for(const auto& c:*patch["controls"].getArray())for(const auto& m:*c["maps"].getArray())
            if(m["key"]==var(Modulation::powerKey))sources.emplace(Modulation::powerKey,m["node"].toString(),0);
        return sources;
    };
    if(graphChanged || Analysis::routingChanged(layout,next) || panelSources(layout)!=panelSources(next) ||
       (next["mods"].size()>0 && panelGates(next)!=panelGates(layout)))
        replacement=std::make_unique<RoutePlan>(slots,next,blockSize,sampleRate,&samples,&plan->modulation,&images);
    else plan->modulation.bindPanel(next);
    {
        const ScopedLock guard(lock);
        if(replacement)installPlan(std::move(replacement),next);
        else for(const auto& change:builtinEdits)
            plan->applyBuiltin(change.index,change.binding,change.value,next["mods"][change.index]);
        layout=std::move(next);
    }
    if (changedControl.isNotEmpty()) setControl(changedControl,(double)controlById(layout,changedControl)["value"]);
}
void RoutePlan::applyBuiltin(int index,const BuiltinBinding& binding,double value,const var& definition){
    auto& stage=stages[stageFor[nodeLatency.size()+1+index]];
    if(stage.utility)stage.utility->setParameter(binding.spec->key,binding.element,value,definition,sampleRate);
    else modulation.setBuiltinParameter(index,binding.spec->key,binding.element,value);
}
static void applyControlValue(const Slots& nodes,var& model,var& c,double value,RoutePlan* plan=nullptr) {
    auto* modulation=plan?&plan->modulation:nullptr;
    double lo=c["min"], hi=c["max"];
    require(std::isfinite(value) && value>=lo && value<=hi, "The value is outside the control range.");
    require(c["type"].toString()!="button" || value==lo || value==hi, "Invalid button state.");
    const int outputs=c["type"].toString()=="vector"?vectorOutputs(c["vectorMode"].toString()):0;
    for (const auto& m : *c["maps"].getArray()) {
        double a=m["low"], b=m["high"];
        const double t=outputs?vectorWeight(outputs,(int)m["output"],value,(double)c["y"]):(value-lo)/(hi-lo);
        double base=a+t*(b-a);auto node=m["node"].toString(),key=m["key"].toString();
        int i=slotIndex(nodes,node);
        if(key==Modulation::powerKey){
            const bool off=base<=.5;
            if(i>=0)nodes[i]->bypass=off;
            else for(int j=0;j<model["mods"].size();++j)if(model["mods"][j]["id"].toString()==node){
                model["mods"][j].getDynamicObject()->setProperty("bypass",off);
                i=(int)nodes.size()+1+j;break;
            }
            if(plan && i>=0)plan->modulation.setPowerBase(i,off);
            continue;
        }
        if(i<0){
            const auto& mods=model["mods"];
            for(int j=0;j<mods.size();++j)if(mods[j]["id"].toString()==node){
                auto mod=mods[j];const auto binding=builtinBinding(mod,key);
                require(binding.spec!=nullptr,"The mapped module parameter is unavailable.");
                const auto actual=binding.spec->write(mod,binding.element,base);
                if(plan)plan->applyBuiltin(j,binding,actual,mod);
                break;
            }
        }else{
            auto* p=parameter(*nodes[i],key);require(p!=nullptr,"Mapped parameter is unavailable.");
            if(!modulation || !modulation->setBase(p,base)){
                writeHostedParameter(*p,(float)base);
            }
            if(!modulation)if(auto* bases=model["modBases"].getArray())
                for(auto& v:*bases)if(v["node"].toString()==node && v["key"].toString()==key)v.getDynamicObject()->setProperty("value",base);
        }
    }
    if(modulation && c["type"].toString()=="button")modulation->panel(c["id"].toString(),value==hi);
    c.getDynamicObject()->setProperty("value",value);
}
bool Chain::releaseSavedTriggers(const Slots& nodes, var& model) {
    // A snapshot taken during a press must release the gate in the restored effects as well.
    bool released=false;
    for (auto& c : *model["controls"].getArray())
        if (c["buttonMode"].toString()=="trigger" && (double)c["value"]!=(double)c["min"]) {
            applyControlValue(nodes,model,c,(double)c["min"]);
            released=true;
        }
    return released;
}
Chain::RecallBinding Chain::bindRecallControl(int index){
    const ScopedLock edit(editLock);
    const auto& c=layout["controls"][index];
    RecallBinding b;
    b.control=c;b.id=c["id"].toString();b.low=c["min"];b.span=double(c["max"])-b.low;
    b.toggle=c["type"].toString()=="button";
    if(c["type"].toString()=="vector")b.outputs=vectorOutputs(c["vectorMode"].toString());
    for(const auto& m:*c["maps"].getArray()){
        const auto node=m["node"].toString();const int slot=slotIndex(slots,node);
        RecallBinding::Target target{nullptr,{},-1,{},m["low"],double(m["high"])-double(m["low"]),(int)m["output"]};
        if(m["key"]==var(Modulation::powerKey)){
            if(slot>=0)target.powerIndex=slot;
            else for(int j=0;j<layout["mods"].size();++j)if(layout["mods"][j]["id"].toString()==node){
                target.mod=layout["mods"][j];target.powerIndex=(int)slots.size()+1+j;break;
            }
        }else if(slot>=0)target.parameter=parameter(*slots[slot],m["key"].toString());
        else for(int j=0;j<layout["mods"].size();++j){
            const auto& mod=layout["mods"][j];if(mod["id"].toString()!=node)continue;
            target.mod=mod;target.modIndex=j;target.binding=builtinBinding(mod,m["key"].toString());break;
        }
        b.targets.push_back(std::move(target));
    }
    return b;
}
void Chain::applyRecallControl(const RecallBinding& b,double x,double y){
    const ScopedLock edit(editLock);const ScopedLock guard(lock);
    const double vx=b.low+b.span*x,vy=b.low+b.span*y;
    b.control.getDynamicObject()->setProperty("value",vx);
    if(b.outputs)b.control.getDynamicObject()->setProperty("y",vy);
    for(const auto& target:b.targets){
        const double t=b.outputs?vectorWeight(b.outputs,target.output,vx,vy):x;
        const double value=target.low+t*target.span;
        if(target.powerIndex>=0){
            const bool off=value<=.5;
            if(target.powerIndex<(int)slots.size())slots[target.powerIndex]->bypass=off;
            else target.mod.getDynamicObject()->setProperty("bypass",off);
            plan->modulation.setPowerBase(target.powerIndex,off);
        }else if(auto* p=target.parameter){
            if(!plan->modulation.setBase(p,value))p->setValueNotifyingHost((float)value);
        }else if(target.binding.spec){
            auto mod=target.mod;
            const double actual=target.binding.spec->write(mod,target.binding.element,value);
            plan->applyBuiltin(target.modIndex,target.binding,actual,mod);
        }
    }
    if(b.toggle)plan->modulation.panel(b.id,x>=.5);
}
void Chain::applyRecallPositions(const std::vector<RecallPosition>& positions){
    const ScopedLock edit(editLock);const ScopedLock guard(lock);
    for(const auto& position:positions)applyRecallControl(*position.binding,position.x,position.y);
}
Point<double> Chain::panelPosition(const String& id) const {
    const ScopedLock guard(editLock);
    for(const auto& c:*layout["controls"].getArray())if(c["id"].toString()==id)return {double(c["value"]),double(c["y"])};
    return {};
}
void Chain::setControl(const String& id, double value) {
    const ScopedLock edit(editLock);
    const ScopedLock guard(lock);
    applyControlValue(slots,layout,controlById(layout,id),value,plan.get());
    refreshTiming();
}
void Chain::setVector(const String& id,std::optional<double> x,std::optional<double> y) {
    const ScopedLock edit(editLock);
    const ScopedLock guard(lock);
    auto& c=controlById(layout,id);
    const double vx=x.value_or((double)c["value"]),vy=y.value_or((double)c["y"]);
    require(c["type"].toString()=="vector" && vx>=-100 && vx<=100 && vy>=-100 && vy<=100,"Invalid vector position.");
    c.getDynamicObject()->setProperty("y",vy);
    applyControlValue(slots,layout,c,vx,plan.get());
    refreshTiming();
}
void Chain::refreshTiming() {
    const ScopedLock edit(editLock);
    for (size_t i=0;i<slots.size();++i) {
        auto& fx=*slots[i]->fx;
        if (fx.getLatencySamples()==plan->nodeLatency[i]) continue;
        rebuild();
        break;
    }
}
void Chain::audition(const String& id,bool high){const ScopedLock guard(lock);plan->modulation.audition(id,high);}
void Chain::strikePatchModule(const String& id,int port,float velocity){
    require(std::isfinite(velocity) && velocity>=0.f && velocity<=1.f,"Invalid strike velocity.");
    const ScopedLock guard(lock);
    const auto index=plan->modulation.find(id);
    auto* module=index>=0?plan->modulation.patchModule(index):nullptr;
    require(module && port>=0 && port<(int)module->type.triggers.size(),"The trigger input is unavailable.");
    if(!plan->modulation.bypassed(index))module->strike(port,velocity);
}
var Chain::drawPatchModule(const String& id,int lane,const var& stroke,float pressure){
    const auto* values=stroke.getArray();
    require(values && values->size()>=1 && values->size()<=256 && lane>=0 && lane<4
        && std::isfinite(pressure) && pressure>=-2.f && pressure<=1.f,"Invalid Trace stroke.");
    std::array<Point<float>,256> points;
    for(int i=0;i<values->size();++i){
        const auto& value=values->getReference(i);
        const float x=(float)value["x"],y=(float)value["y"];
        require(number(value["x"]) && number(value["y"]) && x>=0.f && x<=1.f && y>=-1.f && y<=1.f,
                "Invalid Trace point.");
        points[i]={x,y};
    }
    const ScopedLock edit(editLock);
    {
        const ScopedLock audio(lock);
        const int index=plan->modulation.find(id);
        auto* module=index>=0?plan->modulation.patchModule(index):nullptr;
        require(module && module->type.kind==PatchModuleKind::trace,"The Trace lane is unavailable.");
        for(int i=0;i<values->size();++i)module->draw(lane,points[jmax(0,i-1)],points[i],pressure);
        auto& definition=layout["mods"].getArray()->getReference(index);
        module->commitContent(definition);
    }
    return layout.clone();
}
var Chain::modStatus(){const ScopedLock guard(lock);return plan->modulation.status();}
var Chain::saturatorPlot(const String& id){
    const ScopedLock edit(editLock);const int index=plan->modulation.find(id);
    auto* sat=index>=0?plan->modulation.saturatorProcessor(index):nullptr;
    if(!sat)return {};
    Saturator::Settings s;{const ScopedLock guard(lock);s=sat->settings();}
    return sat->plot(s);
}
var Chain::oscPlot(const String& id){
    const ScopedLock edit(editLock);const int index=plan->modulation.find(id);
    const auto* osc=index>=0?plan->modulation.audioOsc(index):nullptr;
    if(!osc)return {};
    AnalogOscillator::Reading reading;
    {const ScopedLock guard(lock);reading=osc->reading(false);}
    return osc->plot(reading);
}
var Chain::macroOscStatus(const String& id){
    const ScopedLock edit(editLock);const int index=plan->modulation.find(id);
    const auto* macro=index>=0?plan->modulation.macroOsc(index):nullptr;
    if(!macro)return {};
    MacroOscillator::Reading reading;
    {const ScopedLock guard(lock);reading=macro->reading(false);}
    return MacroOscillator::status(reading);
}
var Chain::altWarperPlot(const String& id){
    const ScopedLock edit(editLock);
    const int index=plan->modulation.find(id);
    const auto* warper=index>=0?plan->modulation.altWarperProcessor(index):nullptr;
    if(!warper)return {};
    AltWarper::Reading reading;
    {const ScopedLock guard(lock);reading=warper->reading(false);}
    return AltWarper::plot(reading);
}
var Chain::eqPlot(const String& id){
    const ScopedLock edit(editLock);const int index=plan->modulation.find(id);
    auto* eq=index>=0?plan->modulation.eqProcessor(index):nullptr;
    if(!eq)return {};
    ParametricEQ::Bands bands;{const ScopedLock guard(lock);bands=eq->settings();}
    return eq->plot(bands);
}
var Chain::reverbPlot(const String& id){
    const ScopedLock edit(editLock);const int i=plan->modulation.find(id);
    auto* reverb=i>=0?plan->modulation.reverbProcessor(i):nullptr;
    if(!reverb)return {};
    StereoReverb::Settings settings;
    {const ScopedLock guard(lock);settings=reverb->settings();}
    return reverb->plot(settings);
}
var Chain::filterPlot(const String& id){
    const ScopedLock edit(editLock);
    const int index=plan->modulation.find(id);
    auto* processor=index>=0?plan->modulation.filterProcessor(index):nullptr;
    if(!processor)return {};
    MultimodeFilter::Response settings;
    {const ScopedLock guard(lock);settings=processor->response();}
    return processor->plot(settings);
}
static PhaseDispersion::Response dispersionBaseResponse(double rate,const var& node){
    return PhaseDispersion::response(rate,{(double)node["dispersionHz"],(double)node["dispersionAmount"],(double)node["pinch"]});
}
var Chain::phaseDispersionPlot(const String& id){
    const ScopedLock edit(editLock);
    const int index=plan->modulation.find(id);
    auto* processor=index>=0?plan->modulation.phaseDispersionProcessor(index):nullptr;
    if(!processor)return {};
    PhaseDispersion::Response response;
    {const ScopedLock guard(lock);response=dispersionBaseResponse(sampleRate,layout["mods"][index]);}
    return processor->plot(response);
}
var Chain::graphStatus(bool wires){
    // Keep the plan stable, then release the audio lock before formatting the UI reply.
    const ScopedLock edit(editLock);
    auto& graph=*plan;
    std::vector<ScopeWindow> scopes(graph.modulation.size());
    std::vector<std::pair<int,bool>> powerStates;
    powerStates.reserve(slots.size()+scopes.size());
    std::vector<uint8_t> gates(scopes.size()),links(wires?graph.audioInputs.size():0);
    std::vector<PortActivity> sources(wires?1+graph.stages.size():0);
    std::vector<std::optional<SpectrumFollower::Display>> spectra(scopes.size());
    std::vector<std::optional<MultimodeFilter::Response>> filters(scopes.size());
    std::vector<std::optional<PhaseDispersion::Response>> dispersion(scopes.size());
    std::vector<Modulation::ParameterMeter> parameterMeters;
    if(wires)parameterMeters.reserve(graph.modulation.parameterTargetCount());
    std::vector<double> delayMs(scopes.size());
    std::vector<std::optional<Saturator::Settings>> saturators(scopes.size());
    std::vector<std::optional<AnalogOscillator::Reading>> oscillators(scopes.size());
    std::vector<std::optional<MacroOscillator::Reading>> macros(scopes.size());
    std::vector<std::optional<OperatorSynth::Reading>> operators(scopes.size());
    std::vector<std::optional<ParametricEQ::Bands>> eqs(scopes.size());
    std::vector<std::optional<StereoReverb::Settings>> reverbs(scopes.size());
    std::vector<std::pair<int,Scanner::Reading>> scanners;
    std::vector<std::pair<int,ImageScanner::Reading>> imageScanners;
    std::vector<std::pair<int,AltWarper::Reading>> warpers;
    struct PatchReading {int index;ModuleReading display;std::pair<uint16_t,uint16_t> activity;};
    std::vector<PatchReading> modules;
    std::vector<std::pair<int,MidiSource::Reading>> midiSources;
    for(int i=0;i<graph.modulation.size();++i)if(graph.modulation.isMidiSource(i))midiSources.emplace_back(i,MidiSource::Reading{});
    for(int i=0;i<graph.modulation.size();++i)if(graph.modulation.scannerProcessor(i))scanners.emplace_back(i,Scanner::Reading{});
    for(int i=0;i<graph.modulation.size();++i)if(graph.modulation.imageScanner(i))imageScanners.emplace_back(i,ImageScanner::Reading{});
    for(int i=0;i<graph.modulation.size();++i)if(graph.modulation.altWarperProcessor(i))warpers.emplace_back(i,AltWarper::Reading{});
    for(int i=0;i<graph.modulation.size();++i)if(graph.modulation.patchModule(i))modules.push_back({i,{},{}});
    bool rendered;
    {
        const ScopedLock guard(lock);
        const double now=Time::getMillisecondCounterHiRes();
        for(int i=0;i<(int)slots.size()+1+graph.modulation.size();++i)
            if(graph.modulation.hasPower(i))powerStates.emplace_back(i,graph.modulation.powerOff(i));
        const bool fresh=now-graph.lastPollMs<600;graph.lastPollMs=now;
        rendered=graph.rendered && fresh;graph.rendered=false;
        graph.observeWires=wires;graph.observeSamples=jmax(1,roundToInt(sampleRate*.5));
        for(size_t i=0;i<scopes.size();++i){
            auto& window=graph.modulation.scope((int)i);
            if(fresh)scopes[i]=window;else window.partial=0;
            spectra[i]=graph.modulation.spectrumPower((int)i);
            if(auto* filter=graph.modulation.filterProcessor((int)i))filters[i]=filter->response();
            if(auto* processor=graph.modulation.phaseDispersionProcessor((int)i))
                dispersion[i]=rendered && !graph.modulation.bypassed((int)i)?processor->response():dispersionBaseResponse(sampleRate,layout["mods"][(int)i]);
            if(auto* sat=graph.modulation.saturatorProcessor((int)i))saturators[i]=sat->settings();
            if(auto* osc=graph.modulation.audioOsc((int)i))oscillators[i]=osc->reading(rendered);
            if(auto* macro=graph.modulation.macroOsc((int)i))macros[i]=macro->reading(rendered && !graph.modulation.bypassed((int)i));
            if(auto* op=graph.modulation.operatorSynth((int)i))operators[i]=op->reading(rendered && !graph.modulation.bypassed((int)i));
            if(auto* eq=graph.modulation.eqProcessor((int)i))eqs[i]=eq->settings();
            if(auto* reverb=graph.modulation.reverbProcessor((int)i))reverbs[i]=reverb->settings();
            if(auto* delay=graph.modulation.delayProcessor((int)i))
                delayMs[i]=1000*delay->seconds(graph.modulation.lastHostTempo?graph.modulation.lastTempo:graph.modulation.tempo);
            window.consumed();
            scopes[i].value=graph.modulation.level((int)i);
            gates[i]=graph.modulation.gateHigh((int)i);
        }
        for(auto& [index,reading]:scanners)graph.modulation.readScanner(index,reading,fresh);
        for(auto& [index,reading]:midiSources){
            reading=graph.modulation.takeMidiReading(index);
            if(!fresh || !rendered)reading.active.fill(false);
        }
        for(auto& [index,reading]:imageScanners)reading=graph.modulation.imageScanner(index)->reading();
        for(auto& [index,reading]:warpers)reading=graph.modulation.altWarperProcessor(index)->reading(rendered);
        for(auto& entry:modules){
            entry.display=graph.modulation.patchModule(entry.index)->reading();
            entry.activity=graph.modulation.takeModuleActivity(entry.index);
            if(!fresh || !rendered)entry.activity={};
        }
        if(wires){
            graph.modulation.readBuiltinMeters(parameterMeters);
            sources[0]=std::exchange(graph.inputActivity,PortActivity{});
            for(size_t i=0;i<links.size();++i){
                const auto [stage,port]=graph.audioInputs[i];
                links[i]=std::exchange(graph.stages[stage].inputs[port].transmitting,false);
            }
            for(auto& stage:graph.stages)sources[1+stage.index]=std::exchange(stage.activity,PortActivity{});
        }
    }
    auto levels=object({});
    const auto traceData=[](const ScopeWindow& s){
        Array<var> trace;trace.ensureStorageAllocated(s.available*2);
        for(int n=0;n<s.available;++n){
            const auto& bin=s.columns[(s.head-s.available+n+ScopeWindow::capacity)%ScopeWindow::capacity];
            trace.add(bin.low);trace.add(bin.high);
        }
        return trace;
    };
    for(size_t i=0;i<scopes.size();++i){
        const auto& s=scopes[i];
        auto reading=object({
            {"value",s.value},{"gate",gates[i]!=0},{"signal",s.signal},{"gatePulse",s.gate},
            {"position",s.position},{"positionValue",s.positionValue},{"trace",traceData(s)}});
        if(s.textCycleStart)reading.getDynamicObject()->setProperty("textCycleStart",*s.textCycleStart);
        if(delayMs[i]>0)reading.getDynamicObject()->setProperty("delayMs",delayMs[i]);
        if(saturators[i])reading.getDynamicObject()->setProperty("saturatorPlot",graph.modulation.saturatorProcessor((int)i)->plot(*saturators[i]));
        if(oscillators[i])reading.getDynamicObject()->setProperty("oscPlot",graph.modulation.audioOsc((int)i)->plot(*oscillators[i]));
        if(macros[i])reading.getDynamicObject()->setProperty("macroOsc",MacroOscillator::status(*macros[i]));
        if(operators[i])reading.getDynamicObject()->setProperty("operatorFm",graph.modulation.operatorSynth((int)i)->status(*operators[i]));
        if(eqs[i])reading.getDynamicObject()->setProperty("eqPlot",graph.modulation.eqProcessor((int)i)->plot(*eqs[i]));
        if(reverbs[i])reading.getDynamicObject()->setProperty("reverbPlot",graph.modulation.reverbProcessor((int)i)->plot(*reverbs[i]));
        if(filters[i])reading.getDynamicObject()->setProperty("filterPlot",graph.modulation.filterProcessor((int)i)->plot(*filters[i]));
        if(dispersion[i]){
            const auto& node=layout["mods"][(int)i];
            reading.getDynamicObject()->setProperty("phaseDispersionBase",Array<var>{node["dispersionHz"],node["dispersionAmount"],node["pinch"]});
            reading.getDynamicObject()->setProperty("phaseDispersionPlot",graph.modulation.phaseDispersionProcessor((int)i)->plot(*dispersion[i]));
        }
        if(spectra[i]){
            Array<var> bins;bins.ensureStorageAllocated(SpectrumFollower::columns);
            for(auto power:*spectra[i])bins.add(jlimit(0.,1.,1.+std::log10(std::max(1.e-12,double(power)))/8.));
            reading.getDynamicObject()->setProperty("spectrum",bins);
            reading.getDynamicObject()->setProperty("maxHz",std::min(20000.,sampleRate*.5));
        }
        levels.getDynamicObject()->setProperty(graph.modulation.id((int)i),reading);
    }
    for(const auto& meter:parameterMeters){
        auto* reading=levels[Identifier(graph.modulation.id(meter.node))].getDynamicObject();
        auto meters=reading->getProperty("parameterMeters");
        if(meters.isVoid()){
            meters=object({});
            reading->setProperty("parameterMeters",meters);
        }
        auto data=object({{"low",meter.low},{"high",meter.high},{"value",meter.value}});
        if(meter.effectiveChoice)data.getDynamicObject()->setProperty("effectiveChoice",*meter.effectiveChoice);
        meters.getDynamicObject()->setProperty(meter.key,data);
    }
    for(const auto& [index,scan]:scanners){
        Array<var> inputs;
        const int count=graph.modulation.scannerProcessor(index)->channelCount();
        for(int i=0;i<count;++i)inputs.add(traceData(scan.traces[i]));
        int connectedInputs=0;
        const auto& stage=graph.stages[graph.stageFor[slots.size()+1+index]];
        for(const auto& input:stage.inputs)connectedInputs|=1<<input.toPort;
        auto reading=object({{"position",scan.position},{"manualPosition",scan.manualPosition},
            {"inputs",inputs},{"connectedInputs",connectedInputs},{"modulated",scan.modulated}});
        if(scan.modulationRange)reading.getDynamicObject()->setProperty("modulationRange",object({
            {"low",scan.modulationRange->getStart()},{"high",scan.modulationRange->getEnd()}}));
        levels[Identifier(graph.modulation.id(index))].getDynamicObject()->setProperty("scanner",reading);
    }
    for(const auto& [index,reading]:warpers)
        levels[Identifier(graph.modulation.id(index))].getDynamicObject()->setProperty("altWarperPlot",AltWarper::plot(reading));
    for(const auto& [index,scan]:imageScanners)
        levels[Identifier(graph.modulation.id(index))].getDynamicObject()->setProperty("imageScanner",object({
            {"x",scan.x},{"y",scan.y},{"lowX",scan.lowX},{"highX",scan.highX},{"lowY",scan.lowY},{"highY",scan.highY},
            {"fastX",scan.fastX},{"fastY",scan.fastY}}));
    for(const auto& [index,reading]:midiSources){
        auto values=object({});
        for(int port:graph.modulation.midiPorts(index))
            values.getDynamicObject()->setProperty(String(port),object({{"value",reading.values[port]},{"active",reading.active[port]}}));
        levels[Identifier(graph.modulation.id(index))].getDynamicObject()->setProperty("midiValues",values);
    }
    for(const auto& entry:modules){
        auto* reading=levels[Identifier(graph.modulation.id(entry.index))].getDynamicObject();
        reading->setProperty("patchModule",entry.display.asVar());
        reading->setProperty("valueMask",(int)entry.activity.first);
        reading->setProperty("gateMask",(int)entry.activity.second);
    }
    auto switches=object({});
    for(auto [i,off]:powerStates){
        const auto id=i<(int)slots.size()?slots[i]->id:graph.modulation.id(i-(int)slots.size()-1);
        switches.getDynamicObject()->setProperty(id,off);
    }
    auto result=object({{"levels",levels},{"rendered",rendered},{"bypassed",switches}});
    if(wires){
        Array<var> activeLinks;for(auto active:links)activeLinks.add(rendered && active!=0);
        auto ports=object({});
        auto add=[&](const String& id,const PortActivity& source,int bands=0,bool showPeak=false){
            if(!rendered)return;
            int mask=0;for(int p=0;p<16;++p)if(source.peaks[p]>PortActivity::floor)mask|=1<<p;
            if(!mask && !source.midi && !bands)return;
            auto port=object({{"audio",mask},{"midi",source.midi}});
            if(source.midiChannels)port.getDynamicObject()->setProperty("midiChannels",(int)source.midiChannels);
            if(showPeak)port.getDynamicObject()->setProperty("peak",source.peaks[0]);
            if(bands){
                Array<var> peaks;
                for(int p=0;p<bands;++p)peaks.add(source.peaks[p]);
                port.getDynamicObject()->setProperty("bandPeaks",peaks);
            }
            ports.getDynamicObject()->setProperty(id,port);
        };
        add("IN",sources.front());
        for(size_t i=0;i<slots.size();++i)add(slots[i]->id,sources[1+i]);
        for(int i=0;i<graph.modulation.size();++i)if(graph.modulation.hasAudioPorts(i) || graph.modulation.midiOutputCount(i)){
            const auto stage=slots.size()+1+i;
            const auto& utility=graph.stages[graph.stageFor[stage]].utility;
            const int bands=utility && utility->kind=="bandSplit" ? 1+(int)utility->extra.size() : 0;
            const bool showPeak=graph.modulation.isShaper(i) || (utility && utility->kind=="gain");
            add(graph.modulation.id(i),sources[stage+1],bands,showPeak);
        }
        result.getDynamicObject()->setProperty("ports",ports);
        result.getDynamicObject()->setProperty("links",activeLinks);
    }
    return result;
}
var Chain::panelMeters(){
    const ScopedLock edit(editLock);
    auto readings=plan->modulation.panelMeters(lock);
    plan->analysis.appendReadings(readings,lock);
    // Read actual bases, including untouched targets at connection time. Never
    // infer a parameter from the knob position or write it during a UI poll.
    auto labels=object({});
    for(const auto& c:*layout["controls"].getArray()){
        const auto id=c["id"].toString();
        const bool vector=c["type"]==var("vector");
        if(vector)readings.getDynamicObject()->setProperty(id,object({{"x",c["value"]},{"y",c["y"]}}));
        if(c["type"]==var("button") || (vector && c["vectorMode"]!=var("xy")))continue;
        const auto& maps=*c["maps"].getArray();
        if(maps.isEmpty() || (!vector && maps.size()!=1))continue;
        auto axes=object({});
        for(int axis=0;axis<(vector?2:1);++axis){
            const var* only=nullptr;
            for(const auto& mapping:maps){
                if(vector && (int)mapping["output"]!=axis)continue;
                if(only){
                    axes.getDynamicObject()->setProperty(axis?"y":"x",String((double)c[axis?"y":"value"],1)+"%");
                    only=nullptr;
                    break;
                }
                only=&mapping;
            }
            if(!only)continue;
            if((*only)["key"]==var(Modulation::powerKey)){
                const auto id=(*only)["node"].toString();
                int i=slotIndex(slots,id);
                if(i<0)i=(int)slots.size()+1+plan->modulation.find(id);
                const ScopedLock guard(lock);
                axes.getDynamicObject()->setProperty(axis?"y":"x",plan->modulation.powerOff(i)?"Off":"On");
                continue;
            }
            const auto target=panelTarget(slots,layout,*only);
            String text;
            if(target.hosted){
                double base;
                {const ScopedLock guard(lock);base=plan->modulation.baseOf(target.hosted);}
                text=pluginPanelText(*target.hosted,base);
            }else if(target.binding.spec){
                text=builtinPanelText(target.definition,*target.binding.spec,builtinPanelBase(target.definition,target.binding));
            }
            if(text.isNotEmpty())axes.getDynamicObject()->setProperty(axis?"y":"x",text);
        }
        labels.getDynamicObject()->setProperty(id,axes);
    }
    readings.getDynamicObject()->setProperty("@readouts",labels);
    if(auto* widgets=layout["panelWidgets"].getArray())for(const auto& item:*widgets){
        const auto kind=item["kind"].toString();var reading;
        if(kind=="modulationScope")reading=plan->modulation.panelTrace(item["source"].toString(),(int)item["sourcePort"],lock);
        else if(kind=="snapshotMorph")reading=object({{"value",item["value"]},{"a",item["a"]},{"b",item["b"]}});
        else if(kind=="modeSelector" || kind=="parameterReadout"){
            const auto target=panelTarget(slots,layout,item);
            if(kind=="modeSelector"){
                const auto choices=target.choices();
                if(!choices.isEmpty()){
                    const ScopedLock guard(lock);
                    reading=object({{"choices",panelOptions(choices)},{"selected",target.selected(plan->modulation,choices.size())},
                        {"modeValue",target.hosted?var():target.definition.getProperty(Identifier(item["key"].toString()),{})}});
                }
            }else if(target.hosted){
                double base,value;
                {const ScopedLock guard(lock);base=plan->modulation.baseOf(target.hosted);value=target.hosted->getValue();}
                reading=object({{"base",pluginPanelText(*target.hosted,base)},{"value",pluginPanelText(*target.hosted,value)}});
            }else if(!target.modes.empty()){
                const auto text=target.modes[(size_t)panelModeIndex(target.definition,target.modes)].label;
                reading=object({{"base",text},{"value",text}});
            }else if(target.binding.spec){
                const auto base=builtinPanelBase(target.definition,target.binding);
                double value;
                {const ScopedLock guard(lock);value=plan->modulation.builtinPanelValue(target.mod,item["key"].toString(),base);}
                reading=object({{"base",builtinPanelText(target.definition,*target.binding.spec,base)},
                    {"value",builtinPanelText(target.definition,*target.binding.spec,value)}});
            }
        }
        if(!reading.isVoid())readings.getDynamicObject()->setProperty(item["id"].toString(),reading);
    }
    return readings;
}
var Chain::panelTargetParameters(const String& id,bool modesOnly) const {
    const ScopedLock edit(editLock);
    Array<var> parameters;
    auto add=[&](const String& key,const String& name){ parameters.add(object({{"key",key},{"name",name}})); };
    const int slot=slotIndex(slots,id);
    if(slot>=0){
        const auto& list=slots[slot]->fx->getParameters();
        for(int i=0;i<list.size();++i)if(!modesOnly || !pluginPanelChoices(*list[i]).isEmpty())add(parameterKey(*slots[slot],i),list[i]->getName(96));
    }else if(auto* mods=layout["mods"].getArray())for(const auto& node:*mods){
        if(node["id"].toString()!=id)continue;
        const auto kind=node["kind"].toString();
        if(!panelModeChoices(kind).empty())add(panelModeKey(kind),kind=="osc"?"Waveform":"Mode");
        for(const auto& spec:builtinControls)if(spec.supports(kind) && !builtinLatencySetting(spec.key) && (!modesOnly || spec.scale==BuiltinControl::toggle)){
            if(spec.bandParameter()){
                for(int band=0;band<4;++band)if(const auto* b=eqBand(node,band);b && spec.activeForBand(*b))add(eqBandKey(band,spec.key),spec.label(band));
            }else for(int i=0;i<spec.count(node);++i)add(spec.parameterKey(i),spec.label(i));
        }
        break;
    }
    return parameters;
}
var Chain::panelAutomationControls() const {
    const ScopedLock edit(editLock);
    auto models=layout["controls"].clone();
    if(auto* widgets=layout["panelWidgets"].getArray())for(const auto& item:*widgets){
        if(item["kind"].toString()!="modeSelector")continue;
        const auto target=panelTarget(slots,layout,item);const auto choices=target.choices();
        if(choices.isEmpty())continue;
        const ScopedLock guard(lock);
        models.getArray()->add(object({{"id",item["id"]},{"name",item["name"]},{"type","selector"},{"min",0},
            {"max",choices.size()-1},{"value",target.selected(plan->modulation,choices.size())},{"choices",panelOptions(choices)}}));
    }
    return models;
}
void Chain::setPanelMode(const String& id,int choice){
    const ScopedLock edit(editLock);
    auto* widgets=layout["panelWidgets"].getArray();
    if(!widgets)return;
    for(const auto& item:*widgets){
        if(item["id"].toString()!=id || item["kind"].toString()!="modeSelector")continue;
        const auto target=panelTarget(slots,layout,item);
        int steps=(int)target.modes.size();
        if(target.hosted && target.hosted->isDiscrete())steps=target.hosted->getNumSteps();
        if(target.binding.spec && target.binding.spec->scale==BuiltinControl::toggle)steps=2;
        require(steps>=2 && steps<=16 && isPositiveAndBelow(choice,steps),"Mode Selector target is unavailable.");
        const ScopedLock guard(lock);
        if(target.selected(plan->modulation,steps)==choice)return;
        if(target.hosted)changeParameter(target.hosted,double(choice)/(steps-1));
        else if(!target.modes.empty()){
            target.definition.getDynamicObject()->setProperty(item["key"].toString(),target.modes[(size_t)choice].value);
            plan->modulation.setPanelMode(target.mod,choice);
        }else{
            auto node=target.definition;
            const auto value=target.binding.spec->write(node,target.binding.element,choice);
            plan->applyBuiltin(target.mod,target.binding,value,node);
        }
        refreshTiming();return;
    }
}
bool Chain::setPanelMorphPosition(const String& id,double value){
    const ScopedLock edit(editLock);
    if(auto* widgets=layout["panelWidgets"].getArray())for(auto& item:*widgets){
        if(item["id"].toString()!=id || item["kind"].toString()!="snapshotMorph")continue;
        const bool changed=double(item["value"])!=value;
        item.getDynamicObject()->setProperty("value",value);return changed;
    }
    return false;
}
double Chain::previewTempo() const {const ScopedLock guard(lock);return plan->modulation.tempo;}
double Chain::parameterBase(AudioProcessorParameter* p){const ScopedLock guard(lock);return plan->modulation.baseOf(p);}
void Chain::changeParameter(AudioProcessorParameter* p,double value){
    const ScopedLock guard(lock);
    if(!plan->modulation.setBase(p,value))writeHostedParameter(*p,(float)value);
}
}
