#include "Chain.h"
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
    for(auto key:{"x","y","width","height"}){
        const auto& v=rect[key];
        const bool size=std::strcmp(key,"width")==0 || std::strcmp(key,"height")==0;
        const double value=(double)v;
        require(number(v) && std::floor(value)==value && value>=(std::strcmp(key,"height")==0?minimumHeight:size?80:0) && value<=(size?4096:65536),
                String::fromUTF8("控件位置或尺寸超出画布范围。"));
    }
}
void validatePanelColour(const var& item) {
    if(!item.hasProperty("color"))return;
    const auto hex=item["color"].toString();
    require(item["color"].isString() && hex.length()==7 && hex.startsWithChar('#')
            && hex.substring(1).containsOnly("0123456789abcdefABCDEF"),String::fromUTF8("控件颜色须为六位 RGB 色值。"));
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

RoutePlan::RoutePlan(const Slots& slots, const var& model, int block,double rate,SampleBank* samples)
    : modulation(slots,model,rate,samples),analysis(slots,model,rate),sampleRate(rate) {
    scopeWidth=jmax(1,roundToInt(rate*.008));
    const auto& links=model["links"];
    int out = (int) slots.size();
    const int nodeCount=out+1+modulation.size();
    for (const auto& slot : slots) nodeLatency.push_back(slot->fx->getLatencySamples());
    std::vector<std::vector<int>> incoming(nodeCount),fromPorts(nodeCount),linkIndices(nodeCount);
    std::vector<std::vector<float>> inputGains(nodeCount);
    std::vector<bool> tapped(nodeCount);
    std::set<std::tuple<int,int,int>> unique;
    require(links.isArray() && links.size() <= 16*nodeCount*nodeCount, "Invalid audio connections.");
    for (const auto& link : *links.getArray()) {
        auto from = link["from"].toString(), to = link["to"].toString();
        int src = from == "IN" ? -1 : audioNodeIndex(slots,model,from);
        int dst = to == "OUT" ? out : audioNodeIndex(slots,model,to);
        require((src >= 0 || from == "IN") && dst >= 0 && src != dst, "Invalid audio ports.");
        require(dst>=out || !slots[dst]->type.isInstrument,"Instrument nodes take MIDI input.");
        require(dst<=out || !modulation.player(dst-out-1),"Samplers take MIDI or Gate input.");
        const int port=readOutputPort(link["fromPort"],src>out?utilityOutputs(model["mods"][src-out-1]):1);
        fromPorts[dst].push_back(port);
        require(unique.emplace(src,port,dst).second, "This audio connection already exists.");
        incoming[dst].push_back(src);
        if(src>=0)tapped[src]=true;
        float gain=1;
        if(link.hasProperty("gainDb")){
            const auto& db=link["gainDb"];
            require(dst>out && model["mods"][dst-out-1]["kind"].toString()=="audioMixer" && number(db) && (double)db>=-60 && (double)db<=12,"Invalid mixer input gain.");
            if(!modulation.bypassed(dst-out-1))gain=Decibels::decibelsToGain((float)(double)db,-60.f);
        }
        inputGains[dst].push_back(gain);
        linkIndices[dst].push_back((int)audioInputs.size());audioInputs.emplace_back();
    }
    for(int i=0;i<modulation.size();++i)
        if(const int tap=modulation.audioTap(i);tap>=0)tapped[tap]=true;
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
    std::vector<std::vector<int>> midiIncoming(nodeCount);
    if (model.hasProperty("midiLinks")) {
        const auto& edges=model["midiLinks"];
        require(edges.isArray() && edges.size()<=(out+1)*nodeCount,"Invalid MIDI connections.");
        unique.clear();
        for(const auto& edge:*edges.getArray()){
            const String from=edge["from"].toString(),to=edge["to"].toString();
            const int src=slotIndex(slots,from),dst=to=="OUT"?out:audioNodeIndex(slots,model,to);
            require(from=="IN" || (src>=0 && slots[src]->fx->producesMidi()),"Invalid MIDI output.");
            require(dst==out || (dst>out && modulation.player(dst-out-1)) ||
                    (dst>=0 && dst<out && (slots[dst]->type.isInstrument || slots[dst]->fx->acceptsMidi())),"Invalid MIDI input.");
            require(src!=dst && unique.emplace(src,0,dst).second,"Invalid or duplicate MIDI connection.");
            midiIncoming[dst].push_back(src);
            dependencies[dst].push_back(src);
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
            }
            if(i<nodeCount){
                for(int src:midiIncoming[i])stage.midiSources.push_back(src<0?-1:stageFor[src]);
                if(!stage.midiSources.empty() || (i<out && slots[i]->fx->producesMidi()))stage.events.ensureSize(4096);
            }
            for (int s : sources) {
                Input edge;
                auto ordinal=stage.inputs.size();
                audioInputs[linkIndices[i][ordinal]]={(int)stages.size(),(int)ordinal};
                edge.gain.reset(rate,.005);edge.gain.setCurrentAndTargetValue(inputGains[i][ordinal]);
                edge.fromPort=fromPorts[i][ordinal];
                edge.source = s < 0 ? -1 : stageFor[s];
                int samples = longest - (s < 0 ? 0 : arrival[s]);
                delaySamples += (size_t) samples;
                require(delaySamples <= 32u * 1024u * 1024u, "Parallel latency compensation exceeds available delay storage.");
                if (samples) { edge.delay.setSize(2,samples); edge.delay.clear(); }
                stage.inputs.push_back(std::move(edge));
            }
            auto* fx = i < out && !slots[i]->bypass ? slots[i]->fx.get() : nullptr;
            int64 total = (int64) longest + (fx ? jmax(0,fx->getLatencySamples()) : 0);
            require(total <= std::numeric_limits<int>::max(), "Plug-in latency is too large.");
            arrival[i] = (int)total;
            stageFor[i] = (int) stages.size(); stages.push_back(std::move(stage));
        }
        require(stages.size() > before, "Feedback loops are not supported.");
    }
    latency = arrival[out];
    if(!midiIncoming[out].empty())midiOutput.ensureSize(4096);
}
var RoutePlan::exportConnections(const Slots& slots) const {
    // Inputs refer to earlier stages in processing order. Only audio edges carry the main signal.
    std::vector<bool> fromInput(stages.size()), outputConnected(stages.size());
    bool mainInputConnected = false;
    std::vector<bool> midiReachable(stages.size());
    for (size_t i = 0; i < stages.size(); ++i) {
        const int node=stages[i].index;
        if(node>(int)slots.size() && node<=(int)slots.size()+modulation.size() && modulation.player(node-(int)slots.size()-1))fromInput[i]=true;
        midiReachable[i]=std::any_of(stages[i].midiSources.begin(),stages[i].midiSources.end(),[&](int src){return src<0 || midiReachable[src];});
        if (node<(int)slots.size()){
            if(slots[node]->type.isInstrument && midiReachable[i])fromInput[i]=true;
            if(slots[node]->fx->producesMidi() && !slots[node]->fx->acceptsMidi())midiReachable[i]=true;
        }
        for (const auto& edge : stages[i].inputs) {
            if (edge.source < 0) {
                mainInputConnected = true;
                fromInput[i] = true;
            } else {
                outputConnected[edge.source] = true;
                if (fromInput[edge.source]) fromInput[i] = true;
            }
        }
    }
    const int out = stageFor[slots.size()];
    const bool blocked = !fromInput[out];
    Array<var> issues;
    auto report = [&](const String& node, const String& label, const char* port) {
        issues.add(object({{"node",node},{"label",label},{"port",port}}));
    };
    const bool hasInstrument=std::any_of(slots.begin(),slots.end(),[](const auto& s){return s->type.isInstrument;});
    bool hasSampler=false;
    for(int i=0;i<modulation.size();++i)hasSampler|=modulation.player(i)!=nullptr;
    if (!mainInputConnected && !hasInstrument && !hasSampler) report("IN", "IN", "output");
    if (stages[out].inputs.empty()) report("OUT", "OUT", "input");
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
            const bool instrument=mod<0 && slots[i]->type.isInstrument;
            const auto& id=mod<0?slots[i]->id:modulation.id(mod);
            const auto label=mod<0?String(i+1).paddedLeft('0',2)+" · "+slots[i]->type.name:modulation.name(mod);
            if(instrument && !midiReachable[stage])report(id,label,"midi");
            if(!instrument && !(mod>=0 && modulation.player(mod)) && stages[stage].inputs.empty() && (!blocked || toOutput[stage]))
                report(id,label,"input");
            if (!outputConnected[stage] && (!blocked || fromInput[stage]))
                report(id,label,"output");
        }
    }
    return object({{"blocked",blocked},{"issues",issues}});
}
var Chain::exportConnections() const {
    const ScopedLock guard(editLock);
    return plan->exportConnections(slots);
}
double RoutePlan::tailLength(const Slots& slots) const {
    std::array<double,Chain::maxSlots+2*Modulation::maxNodes+1> tails{};
    for (size_t i=0;i<stages.size();++i) {
        const auto& stage=stages[i];
        for (const auto& edge : stage.inputs)
            if (edge.source>=0) tails[i]=jmax(tails[i],tails[(size_t)edge.source]);
        if (stage.index<(int)slots.size() && !slots[stage.index]->bypass)
            tails[i]+=slots[stage.index]->fx->getTailLengthSeconds();
        const int mod=stage.index-(int)slots.size()-1;
        if(mod>=0 && mod<modulation.size() && modulation.player(mod) && !modulation.bypassed(mod))tails[i]=modulation.player(mod)->tail();
    }
    return tails[stages.size()-1];
}

void RoutePlan::inheritInputs(RoutePlan& previous){
    for(size_t i=0;i<audioInputs.size();++i){
        const auto [stage,port]=audioInputs[i];const auto [oldStage,oldPort]=previous.audioInputs[i];
        auto& next=stages[stage].inputs[port];auto& old=previous.stages[oldStage].inputs[oldPort];
        const auto target=next.gain.getTargetValue();next.gain=old.gain;next.gain.setTargetValue(target);
        if(next.delay.getNumSamples()==old.delay.getNumSamples()){
            std::swap(next.delay,old.delay);next.cursor=old.cursor;
        }
    }
}
void RoutePlan::Input::mix(AudioBuffer<float>& dest, const AudioBuffer<float>& src, int offset, int count,bool observe) {
    const int size = delay.getNumSamples();
    for (int done = 0; done < count;) {
        const int n=size?jmin(size-cursor,count-done):count;
        const float start=gain.getCurrentValue(),end=gain.skip(n);
        for (int ch = 0; ch < 2; ++ch) {
            const auto* samples=size?delay.getReadPointer(ch,cursor):src.getReadPointer(ch,offset+done);
            if(observe && !transmitting){
                if(start==end && start!=0){
                    const auto range=FloatVectorOperations::findMinAndMax(samples,n);
                    transmitting=jmax(-range.getStart(),range.getEnd())*start>PortActivity::floor;
                }else if(start!=end){
                    for(int k=0;k<n && !transmitting;++k)
                        transmitting=std::abs(samples[k]*(start+(end-start)*k/n))>PortActivity::floor;
                }
            }
            if(start==end)dest.addFrom(ch,done,samples,n,end);
            else dest.addFromWithRamp(ch,done,samples,n,start,end);
            if(size)delay.copyFrom(ch,cursor,src,ch,offset+done,n);
        }
        done+=n;if(size)cursor=(cursor+n)%size;
    }
}
void RoutePlan::render(AudioBuffer<float>& audio, Slots& slots, MidiBuffer& midi, AudioPlayHead* head, int block,const std::function<void(int)>& advance,int remaining) {
    midiOutput.clear();
    const bool observe=observeSamples>0, wires=observe && observeWires;
    if(observe){
        observeSamples=jmax(0,observeSamples-audio.getNumSamples());rendered=true;
        if(wires){
            inputActivity.peaks[0]=jmax(inputActivity.peaks[0],audio.getMagnitude(0,audio.getNumSamples()));
            inputActivity.midi|=!midi.isEmpty();
        }
    }
    const bool modded=modulation.size()>0;
    auto noteEvent=midi.cbegin();
    const auto timing=(modded || advance) && head?head->getPosition():Optional<AudioPlayHead::PositionInfo>{};
    ModClock start{modulation.localBeat,modulation.tempo,modulation.localSeconds,true,false};
    bool reanchor=false;
    if(timing){
        start.playing=timing->getIsPlaying();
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
        wasPlaying=start.playing;
    }
    modulation.lastTempo=start.bpm;modulation.lastHostClock=start.hostBeat;
    modulation.lastHostTempo=timing && timing->getBpm() && *timing->getBpm()>0;
    for (int offset=0;offset<audio.getNumSamples();) {
        int count=jmin(block,audio.getNumSamples()-offset);
        ModClock clock=start;
        AudioPlayHead* childHead=head;
        if(modded || advance){
            count=jmin(count,Modulation::quantum-(modded?modulation.subOffset:0));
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
        if(modulation.needsNotes()){
            while(noteEvent!=midi.cend()){
                const auto event=*noteEvent;
                if(event.samplePosition>=offset+count)break;
                if(event.samplePosition>=offset && event.numBytes==3 && (event.data[0]&0xf0)==0x90 && event.data[2]>0)
                    clock.noteOns|=juce::uint32(1)<<(event.samplePosition-offset);
                ++noteEvent;
            }
        }
        if(analysis.active())analysis.process(-1,audio,offset,count);
        for (auto& stage : stages) {
            if(stage.modulationNode>=0){
                const int index=stage.modulationNode,tap=modulation.audioTap(index);
                const auto& input=tap<0?audio:stages[stageFor[tap]].output(modulation.tapPort(index));
                const int begin=tap<0?offset:0;
                modulation.renderNode(index,count,tap==-2?nullptr:input.getReadPointer(0,begin),tap==-2?nullptr:input.getReadPointer(1,begin),clock,0);
                if(observe)modulation.collectScope(index,count,scopeWidth);
                continue;
            }
            if(stage.buffer.getNumChannels()){
                // Keep the preallocated storage. Mix only L/R; every other enabled input receives silence.
                if(stage.index<(int)slots.size())
                    stage.buffer.setSize(stage.buffer.getNumChannels(),count,false,false,true);
                stage.buffer.clear(0,count);
                for(auto& input:stage.inputs){
                    const bool external=input.source<0;
                    input.mix(stage.buffer,external?audio:stages[input.source].output(input.fromPort),external?offset:0,count,wires);
                }
            }
            if(stage.index>(int)slots.size()){
                const int index=stage.index-(int)slots.size()-1;
                const bool shaper=modulation.isShaper(index);
                if(modulation.bypassed(index)){
                    // A bypassed splitter carries the dry stereo signal on its first port only.
                    if(stage.utility)for(auto& output:stage.utility->extra)output.clear(0,count);
                }else if(auto* player=modulation.player(index)){
                    stage.events.clear();
                    if(offset==0 && releaseMidi)player->reset();
                    for(int src:stage.midiSources){
                        if(src<0)stage.events.addEvents(midi,offset,count,-offset);
                        else stage.events.addEvents(stages[src].events,0,count,0);
                    }
                    modulation.renderSampler(index,stage.buffer,count,stage.events,clock);
                    if(observe)modulation.scope(index).position=player->playhead();
                    if(wires)stage.activity.midi|=!stage.events.isEmpty();
                }else if(stage.utility){
                    stage.utility->process(stage.buffer,count);
                    modulation.applyVca(index,stage.buffer,count);
                }
                else if(shaper && !stage.inputs.empty())modulation.renderShaperAudio(index,stage.buffer,count);
                float peak=0;
                const int ports=stage.utility?1+(int)stage.utility->extra.size():1;
                for(int p=0;p<ports;++p){
                    const auto& output=stage.output(p);
                    if(!shaper || wires){
                        const float magnitude=output.getMagnitude(0,count);
                        peak=jmax(peak,magnitude);
                        if(wires)stage.activity.peaks[p]=jmax(stage.activity.peaks[p],magnitude);
                    }
                    if(analysis.active())analysis.process(stage.index,output,0,count,p);
                }
                if(!shaper)modulation.reportAudioPeak(index,peak);
                continue;
            }
            stage.events.clear();
            const bool output=stage.index==(int)slots.size();
            const bool accepts= !output && (slots[stage.index]->type.isInstrument || slots[stage.index]->fx->acceptsMidi());
            if(offset==0 && ((releaseMidi && accepts) || (!output && slots[stage.index]->resetMidi) || (releaseMidiOutput && output)))
                for(int ch=1;ch<=16;++ch){
                    stage.events.addEvent(MidiMessage::controllerEvent(ch,64,0),0);
                    stage.events.addEvent(MidiMessage::allNotesOff(ch),0);
                }
            if(!output)slots[stage.index]->resetMidi=false;
            for(int src:stage.midiSources){
                if(src<0) stage.events.addEvents(midi,offset,count,-offset);
                else stage.events.addEvents(stages[src].events,0,count,0);
            }
            if (stage.index == (int) slots.size()) {
                midiOutput.addEvents(stage.events,0,count,offset);
                for (int ch=0; ch<2; ++ch) audio.copyFrom(ch,offset,stage.buffer,ch,0,count);
            } else if (auto& slot = slots[stage.index]; !slot->bypass) {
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
    if(model.hasProperty("mirrors")){
        const auto* mirrors=model["mirrors"].getArray();
        require(mirrors!=nullptr,"Invalid Sharingan collection.");
        for(const auto& m:*mirrors){
            const auto id=m["id"].toString(),source=m["source"].toString();
            require(m["id"].isString() && id.trim().isNotEmpty() && ids.insert(id).second && m["kind"].toString()=="sharingan" && m["source"].isString(),"Invalid Sharingan.");
            bool exists=source.isEmpty() || slotIndex(nodes,source)>=0;
            if(auto* mods=model["mods"].getArray())for(const auto& mod:*mods)exists|=mod["id"].toString()==source;
            require(exists,"Unknown Sharingan source.");validatePanelBounds(m["bounds"]);
        }
    }
    if(model.hasProperty("analyzers")){
        const auto* meters=model["analyzers"].getArray();
        require(meters!=nullptr,"Invalid panel analyzers.");
        for(const auto& m:*meters){
            const auto id=m["id"].toString(),kind=m["kind"].toString(),source=m["source"].toString();
            require(m["id"].isString() && id.trim().isNotEmpty() && ids.insert(id).second
                    && m["name"].isString() && m["name"].toString().trim().isNotEmpty()
                    && (kind=="peak" || kind=="monoPeak" || kind=="loudness" || kind=="oscilloscope" || kind=="spectrum"),"Invalid analyzer.");
            if(m.hasProperty("orientation") && (kind=="peak" || kind=="monoPeak" || kind=="loudness"))
                require(m["orientation"]==var("vertical") || m["orientation"]==var("horizontal"),"Invalid meter orientation.");
            if(kind=="loudness")for(const char* key:{"showM","showS","showI"})
                require(!m.hasProperty(key) || m[key].isBool(),"Invalid loudness reading visibility.");
            require(m["source"].isString() && (source.isEmpty() || source=="IN" || audioNodeIndex(nodes,model,source)>=0),"Unknown analyzer input.");
            validatePanelBounds(m["bounds"]);validatePanelColour(m);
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
                    String::fromUTF8("区域需要有效的名称和唯一标识。"));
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
        auto* control=c.getDynamicObject();
        if(!c.hasProperty("autoName"))control->setProperty("autoName",stockControlName(c["name"].toString()).isNotEmpty());
        require(c["autoName"].isBool(),String::fromUTF8("无效的控件命名方式。"));
        if(!c.hasProperty("defaultName"))control->setProperty("defaultName",c["name"].toString());
        require(c["defaultName"].isString() && c["defaultName"].toString().trim().isNotEmpty(),String::fromUTF8("缺少控件的默认名称。"));
        if((bool)c["autoName"]){
            const auto stock=stockControlName(c["defaultName"].toString());
            if(stock.isNotEmpty())control->setProperty("defaultName",stock);
        }
        if (c.hasProperty("orientation")) {
            auto axis = c["orientation"].toString();
            require(type!="button" && (axis=="horizontal" || axis=="vertical"), "Invalid control orientation.");
        }
        if (c.hasProperty("buttonMode")) {
            auto mode = c["buttonMode"].toString();
            require(type=="button" && (mode=="toggle" || mode=="trigger"), "Invalid button mode.");
        }
        require(number(c["min"]) && number(c["max"]) && number(c["value"]), "请输入有效的控件数值。");
        double lo=c["min"], hi=c["max"], value=c["value"];
        require(lo<hi && std::isfinite(hi-lo) && value>=lo && value<=hi, "最小值必须小于最大值，当前值须位于范围内。");
        require(type!="button" || value==lo || value==hi, "按钮值须为关闭值或开启值。");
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
            BuiltinBinding binding;
            if(i<0 && mods)for(const auto& mod:*mods)if(mod["id"].toString()==node){binding=builtinBinding(mod,key);break;}
            auto* target=i>=0?parameter(*nodes[i],key):nullptr;
            require(binding.spec || target,"The mapped parameter is unavailable.");
            const auto savedLabel=m["label"].toString();
            if(savedLabel.trim().isEmpty() || (binding.spec && key=="index" && isLegacyWavetablePositionLabel(savedLabel))){
                const auto label=binding.spec?binding.spec->label(binding.element):target->getName(96);
                m.getDynamicObject()->setProperty("label",label.isEmpty()?key:label);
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
void Chain::installPlan(std::unique_ptr<RoutePlan> next,var& model,bool restoring) {
    const ScopedLock guard(lock);
    if(plan){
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
    plan.swap(next);
}
void Chain::rebuild() { installPlan(std::make_unique<RoutePlan>(slots,layout,blockSize,sampleRate,&samples),layout); }
void Chain::editPatch(var next, const String& changedControl) {
    const ScopedLock edit(editLock);
    prepareLayout(slots,next);
    if (changedControl.isNotEmpty()) controlById(next,changedControl);
    std::unique_ptr<RoutePlan> replacement;
    static constexpr const char* graphKeys[]={"links","midiLinks","mods","modRoutes","bpm"};
    const bool graphChanged=std::any_of(std::begin(graphKeys),std::end(graphKeys),[&](const char* key){
        return JSON::toString(next[key])!=JSON::toString(layout[key]);
    });
    if(graphChanged || Analysis::routingChanged(layout,next) || (next["mods"].size()>0 && panelGates(next)!=panelGates(layout)))
        replacement=std::make_unique<RoutePlan>(slots,next,blockSize,sampleRate,&samples);
    else plan->modulation.bindPanel(next);
    const auto& before=layout["links"];const auto& after=next["links"];
    bool sameInputs=replacement && before.size()==after.size();
    for(int i=0;sameInputs && i<after.size();++i)
        sameInputs=before[i]["from"]==after[i]["from"] && before[i]["to"]==after[i]["to"] && (int)before[i]["fromPort"]==(int)after[i]["fromPort"];
    { const ScopedLock guard(lock);
      if(sameInputs)replacement->inheritInputs(*plan);
      if(replacement)installPlan(std::move(replacement),next);layout=std::move(next); }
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
    require(std::isfinite(value) && value>=lo && value<=hi, "数值超出控件范围。");
    require(c["type"].toString()!="button" || value==lo || value==hi, "Invalid button state.");
    const int outputs=c["type"].toString()=="vector"?vectorOutputs(c["vectorMode"].toString()):0;
    for (const auto& m : *c["maps"].getArray()) {
        double a=m["low"], b=m["high"];
        const double t=outputs?vectorWeight(outputs,(int)m["output"],value,(double)c["y"]):(value-lo)/(hi-lo);
        double base=a+t*(b-a);auto node=m["node"].toString(),key=m["key"].toString();
        int i=slotIndex(nodes,node);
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
                p->beginChangeGesture();p->setValueNotifyingHost((float)base);p->endChangeGesture();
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
        if(slot>=0)target.parameter=parameter(*slots[slot],m["key"].toString());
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
        if(auto* p=target.parameter){
            if(!plan->modulation.setBase(p,value))p->setValueNotifyingHost((float)value);
        }else if(target.binding.spec){
            auto mod=target.mod;
            const double actual=target.binding.spec->write(mod,target.binding.element,value);
            plan->applyBuiltin(target.modIndex,target.binding,actual,mod);
        }
    }
    if(b.toggle)plan->modulation.panel(b.id,x>=.5);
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
var Chain::modStatus(){const ScopedLock guard(lock);return plan->modulation.status();}
var Chain::graphStatus(bool wires){
    // Keep the plan stable, then release the audio lock before formatting the UI reply.
    const ScopedLock edit(editLock);
    auto& graph=*plan;
    std::vector<ScopeWindow> scopes(graph.modulation.size());
    std::vector<uint8_t> gates(scopes.size()),links(wires?graph.audioInputs.size():0);
    std::vector<PortActivity> sources(wires?1+graph.stages.size():0);
    std::vector<std::optional<SpectrumFollower::Display>> spectra(scopes.size());
    bool rendered;
    {
        const ScopedLock guard(lock);
        const double now=Time::getMillisecondCounterHiRes();
        const bool fresh=now-graph.lastPollMs<600;graph.lastPollMs=now;
        rendered=graph.rendered && fresh;graph.rendered=false;
        graph.observeWires=wires;graph.observeSamples=jmax(1,roundToInt(sampleRate*.5));
        for(size_t i=0;i<scopes.size();++i){
            auto& window=graph.modulation.scope((int)i);
            if(fresh)scopes[i]=window;else window.partial=0;
            spectra[i]=graph.modulation.spectrumPower((int)i);
            window.consumed();
            scopes[i].value=graph.modulation.level((int)i);
            gates[i]=graph.modulation.gateHigh((int)i);
        }
        if(wires){
            sources[0]=std::exchange(graph.inputActivity,PortActivity{});
            for(size_t i=0;i<links.size();++i){
                const auto [stage,port]=graph.audioInputs[i];
                links[i]=std::exchange(graph.stages[stage].inputs[port].transmitting,false);
            }
            for(auto& stage:graph.stages)sources[1+stage.index]=std::exchange(stage.activity,PortActivity{});
        }
    }
    auto levels=object({});
    for(size_t i=0;i<scopes.size();++i){
        const auto& s=scopes[i];Array<var> trace;trace.ensureStorageAllocated(s.available*2);
        for(int n=0;n<s.available;++n){
            const auto& bin=s.columns[(s.head-s.available+n+ScopeWindow::capacity)%ScopeWindow::capacity];
            trace.add(bin.low);trace.add(bin.high);
        }
        auto reading=object({
            {"value",s.value},{"gate",gates[i]!=0},{"signal",s.signal},{"gatePulse",s.gate},
            {"position",s.position},{"positionValue",s.positionValue},{"trace",trace}});
        if(s.textCycleStart)reading.getDynamicObject()->setProperty("textCycleStart",*s.textCycleStart);
        if(spectra[i]){
            Array<var> bins;bins.ensureStorageAllocated(SpectrumFollower::columns);
            for(auto power:*spectra[i])bins.add(jlimit(0.,1.,1.+std::log10(std::max(1.e-12,double(power)))/8.));
            reading.getDynamicObject()->setProperty("spectrum",bins);
            reading.getDynamicObject()->setProperty("maxHz",std::min(20000.,sampleRate*.5));
        }
        levels.getDynamicObject()->setProperty(graph.modulation.id((int)i),reading);
    }
    auto result=object({{"levels",levels},{"rendered",rendered}});
    if(wires){
        Array<var> activeLinks;for(auto active:links)activeLinks.add(rendered && active!=0);
        auto ports=object({});
        auto add=[&](const String& id,const PortActivity& source,int bands=0,bool showPeak=false){
            if(!rendered)return;
            int mask=0;for(int p=0;p<16;++p)if(source.peaks[p]>PortActivity::floor)mask|=1<<p;
            if(!mask && !source.midi && !bands)return;
            auto port=object({{"audio",mask},{"midi",source.midi}});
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
        for(int i=0;i<graph.modulation.size();++i)if(graph.modulation.hasAudioPorts(i)){
            const auto stage=slots.size()+1+i;
            const auto& utility=graph.stages[graph.stageFor[stage]].utility;
            const int bands=utility && utility->kind=="bandSplit" ? 1+(int)utility->extra.size() : 0;
            add(graph.modulation.id(i),sources[stage+1],bands,graph.modulation.isShaper(i));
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
    for(const auto& c:*layout["controls"].getArray())if(c["type"].toString()=="vector"){
        readings.getDynamicObject()->setProperty(c["id"].toString(),object({{"x",c["value"]},{"y",c["y"]}}));
    }
    return readings;
}
double Chain::previewTempo() const {const ScopedLock guard(lock);return plan->modulation.tempo;}
double Chain::parameterBase(AudioProcessorParameter* p){const ScopedLock guard(lock);return plan->modulation.baseOf(p);}
void Chain::changeParameter(AudioProcessorParameter* p,double value){
    const ScopedLock guard(lock);
    if(!plan->modulation.setBase(p,value)){p->beginChangeGesture();p->setValueNotifyingHost((float)value);p->endChangeGesture();}
}
}
