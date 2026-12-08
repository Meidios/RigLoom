#include "HostedStudio.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include "CanvasEditors.h"
using namespace vstools;
namespace vstools { var declaredTypes(const File&); }

namespace {
class Clip final : public PositionableAudioSource {
public:
    explicit Clip(std::unique_ptr<AudioFormatReader> r) : reader(std::move(r)), end(reader->lengthInSamples) {}
    void prepareToPlay(int, double) override {}
    void releaseResources() override {}
    int64 getTotalLength() const override { return end - begin; }
    int64 getNextReadPosition() const override { return cursor; }
    void setNextReadPosition(int64 n) override {
        const auto length=getTotalLength();
        cursor=loop && length>0 ? jmax<int64>(0,n)%length : jlimit<int64>(0,length,n);
    }
    bool isLooping() const override { return loop; }
    void getNextAudioBlock(const AudioSourceChannelInfo& info) override {
        const ScopedLock guard(readerLock);
        int done = 0;
        info.clearActiveBufferRegion();
        while (done < info.numSamples && getTotalLength() > 0) {
            if (cursor >= getTotalLength()) { if (!loop) break; cursor = 0; }
            const int count = (int) jmin<int64>(info.numSamples - done, getTotalLength() - cursor);
            reader->read(info.buffer, info.startSample + done, count, begin + cursor, true, true);
            if (reader->numChannels == 1 && info.buffer->getNumChannels() > 1)
                info.buffer->copyFrom(1, info.startSample + done, *info.buffer, 0, info.startSample + done, count);
            cursor += count; done += count;
        }
    }
    CriticalSection readerLock;
    std::unique_ptr<AudioFormatReader> reader;
    int64 begin = 0, end = 0, cursor = 0;
    bool loop = false;
};

class Studio final : public HostedStudio {
    NodeClipboard clipboard;
    StringArray heldGates;
    static constexpr int initialBlock=512;
    static constexpr double initialRate=44100.;

    void startPlayback() {
        require(clip != nullptr, "Import audio first.");
        if (transport.getCurrentPosition() >= transport.getLengthInSeconds() - 0.001) transport.setPosition(0);
        transport.start();
    }
    var playbackClock() const {
        return object({{"position", transport.getCurrentPosition()}, {"playing", transport.isPlaying()}});
    }
public:
    explicit Studio(Chain& c) : chain(c) {
        formats.registerBasicFormats();
        midiQueue.reset(initialRate);
        previewMidi.ensureSize(4096);
        transport.prepareToPlay(initialBlock,initialRate);
    }
    ~Studio() override {
        if(midiInput)midiInput->stop();
        transport.setSource(nullptr);
    }
    void prepare(int block, double rate) override {
        deviceRate=rate; midiQueue.reset(rate);
        transport.prepareToPlay(block, rate);
    }
    void release() override { transport.releaseResources(); }
    AudioPlayHead* render(AudioBuffer<float>& buffer, MidiBuffer& midi, AudioPlayHead* host) override {
        const bool playing=transport.isPlaying();
        if (playing) {
            const auto tempo=chain.previewTempo();
            const auto seconds=regionStart.load()+transport.getCurrentPosition();
            previewHead.position.setIsPlaying(true);
            previewHead.position.setTimeInSeconds(seconds);
            previewHead.position.setTimeInSamples((int64)std::llround(seconds*deviceRate));
            previewHead.position.setBpm(tempo); previewHead.position.setPpqPosition(seconds*tempo/60);
            previewHead.position.setIsLooping(regionLoop.load());
            if (regionLoop.load()) previewHead.position.setLoopPoints(AudioPlayHead::LoopPoints{
                regionStart.load()*tempo/60,(regionStart.load()+regionLength.load())*tempo/60});
        }
        if (playing || wasPlaying) transport.getNextAudioBlock({&buffer, 0, buffer.getNumSamples()});
        wasPlaying=playing;
        if (midiEnabled.load()) {
            previewMidi.clear();
            midiQueue.removeNextBlockOfMessages(previewMidi,buffer.getNumSamples());
            midi.addEvents(previewMidi,0,buffer.getNumSamples(),0);
        }
        return playing ? &previewHead : host;
    }
    void closeViews() override {
        canvasEditors.clear();
        for (const auto& id:heldGates) chain.audition(id,false);
        heldGates.clear();
        if (midiInput) { midiInput->stop(); midiInput.reset(); panic(); }
        for(int note=0;note<128;++note) if(heldNotes[note]) {
            sendMidi(MidiMessage::noteOff(1,note)); heldNotes[note]=false;
        }
        installClip(nullptr,0);
    }
    std::unique_ptr<Clip> readClip(const File& file) {
        std::unique_ptr<AudioFormatReader> reader(formats.createReaderFor(file));
        require(reader && reader->lengthInSamples > 0 && reader->sampleRate > 0 && reader->numChannels <= 2,
                "Cannot read this mono/stereo audio file.");
        return std::make_unique<Clip>(std::move(reader));
    }
    void setRegion(Clip& c, double start, double end, bool loop) {
        auto rate = c.reader->sampleRate;
        require(std::isfinite(start) && std::isfinite(end) && start >= 0 && end > start
            && end <= c.reader->lengthInSamples / rate + 0.00001, "Invalid preview region.");
        c.begin = std::llround(start * rate); c.end = jmin(c.reader->lengthInSamples, std::llround(end * rate));
        require(c.end > c.begin, "Region is shorter than one sample."); c.cursor = 0; c.loop = loop;
    }
    void updateRegionClock() {
        regionStart=clip?clip->begin/clip->reader->sampleRate:0;
        regionLength=clip?clip->getTotalLength()/clip->reader->sampleRate:0;
        regionLoop=clip && clip->loop;
    }
    void attachClip() {
        if (!readAhead.isThreadRunning()) readAhead.startThread();
        transport.setSource(clip.get(),32768,&readAhead,clip->reader->sampleRate,2);
    }
    void installClip(std::unique_ptr<Clip> next, double db) {
        transport.stop(); transport.setSource(nullptr);
        clip = std::move(next);
        updateRegionClock();
        if (clip) attachClip();
        else if (readAhead.isThreadRunning()) readAhead.stopThread(-1);
        transport.setGain(Decibels::decibelsToGain((float) db));
    }
    var clipInfo() {
        if (!clip) return {};
        const ScopedLock guard(clip->readerLock);
        auto& r = *clip->reader;
        Array<var> peaks;
        AudioBuffer<float> probe(2, 256);
        // Sample evenly spaced windows for an overview without decoding a long file twice.
        for (int i = 0; i < 512; ++i) {
            auto start = r.lengthInSamples * i / 512;
            int length = (int) jmin<int64>(256, r.lengthInSamples - start);
            r.read(&probe, 0, length, start, true, true);
            peaks.add(probe.getMagnitude(0, length));
        }
        return object({{"duration", r.lengthInSamples / r.sampleRate}, {"rate", r.sampleRate},
                       {"channels", (int) r.numChannels}, {"peaks", peaks}});
    }
    var run(const var& request) override {
        String cmd = request["cmd"].toString();
        int index = (int) request["index"];
        if(cmd=="midiInputs"){
            Array<var> inputs;
            for(const auto& d:MidiInput::getAvailableDevices())inputs.add(object({{"id",d.identifier},{"name",d.name}}));
            return object({{"inputs",inputs},{"selected",midiInput?midiInput->getIdentifier():String()}});
        }
        if(cmd=="midiInput"){
            const String id=request["device"].toString();
            std::unique_ptr<MidiInput> next;
            if(id.isNotEmpty()){
                midiEnabled=true;
                next=MidiInput::openDevice(id,&midiQueue);
                require(next!=nullptr,String::fromUTF8("Could not open the MIDI input device."));
            }
            if(midiInput) { midiInput->stop(); panic(); }
            midiInput=std::move(next);
            if(midiInput)midiInput->start();
            return {};
        }
        if(cmd=="midiPanic"){panic();return {};}
        if(cmd=="midiNote"){
            const int note=(int)request["note"];
            require(isPositiveAndBelow(note,128),"Invalid MIDI note.");
            const bool on=(bool)request["on"];
            heldNotes[note]=on;
            sendMidi(on?MidiMessage::noteOn(1,note,(uint8)100):MidiMessage::noteOff(1,note));
            return {};
        }
        if (cmd == "patch") return chain.patch();
        if (cmd == "importSample") return chain.importSample(File(request["path"].toString()));
        if (cmd == "importImage") return chain.importImage(request["filename"].toString(),request["data"].toString());
        if (cmd == "imagePreview") return chain.imagePreview(request["asset"].toString());
        if (cmd == "importOperatorBank") return OperatorSynth::importSysex(request["filename"].toString(), request["data"].toString());
        if (cmd == "importStrataWave") return importStrataWave(request["filename"].toString(),request["data"].toString(),
            (int)request["frameSize"],(bool)request["square"]);
        if (cmd == "strikePatchModule") {
            chain.strikePatchModule(request["id"].toString(),(int)request["port"],(float)request.getProperty("velocity",1.));
            return {};
        }
        if (cmd == "drawPatchModule") return chain.drawPatchModule(request["id"].toString(),(int)request["lane"],
            request["stroke"],(float)request["pressure"]);
        if (cmd == "snapSample") return chain.snapSample(request["asset"].toString(),request["value"],request["low"],request["high"]);
        if (cmd == "stopSample") {chain.stopSample(request["id"].toString());return {};}
        if (cmd == "historyChain") {
            const auto prior=chain.summary();chain.restoreHistoryGraph(request["graph"]);
            for(int i=0;i<prior.size();++i){
                auto id=prior[i]["id"].toString();if(!chain.findSlot(id))canvasEditors.erase(id);
            }
            return {};
        }
        if (cmd == "bypassNodes") {
            const auto* changes=request["changes"].getArray();
            require(changes!=nullptr,"Expected node bypass changes.");
            auto previous=chain.bypassNodes(*changes);
            return object({{"chain",chain.summary()},{"patch",chain.patch()},{"previous",std::move(previous)}});
        }
        if (cmd == "exportConnections") return chain.exportConnections();
#ifndef RIGLOOM_HOSTED
        if (cmd == "declaredTypes") return declaredTypes(File(request["path"].toString()));
#endif
        if (cmd == "editPatch") {
            chain.editPatch(request["patch"],request["changed"].toString(),request["newInstrument"]);
            return chain.patch();
        }
        if (cmd == "editModRoute") return chain.editModRoute(request["route"],request["settings"]);
        if (cmd == "controlValue") {
            const auto id=request["id"].toString();
            if(request.hasProperty("y"))chain.setVector(id,(double)request["value"],(double)request["y"]);
            else chain.setControl(id,(double)request["value"]);
            return {};
        }
        if (cmd == "modGate") {
            const auto id=request["id"].toString();
            const bool high=request["high"];
            chain.audition(id,high);
            if (high) heldGates.addIfNotAlreadyThere(id); else heldGates.removeString(id);
            return {};
        }
        if (cmd == "graphStatus") return chain.graphStatus(true);
        if (cmd == "modStatus") return chain.modStatus();
        if (cmd == "panelMeters") return chain.panelMeters();
        if (cmd == "panelParameters") return chain.panelTargetParameters(request["node"].toString(),(bool)request["modesOnly"]);
        if (cmd == "panelMode") { chain.setPanelMode(request["id"].toString(),(int)request["value"]);return {}; }
        if (cmd == "panelSnapshots") return object({{"rows",Array<var>{}},{"active",""},{"supported",false}});
        if (cmd == "floatingEditors") return canvasEditors.floatingIds();
        if (cmd == "editorTransportKey") {
            auto hwnd=reinterpret_cast<HWND>(static_cast<intptr_t>((juce::int64)request["hwnd"]));
            return canvasEditors.canRouteTransportKey(hwnd);
        }
        if (cmd == "canvasNodeForWindow") {
            auto hwnd=reinterpret_cast<HWND>(static_cast<intptr_t>((juce::int64)request["hwnd"]));
            return canvasEditors.nodeForWindow(hwnd);
        }
        if (cmd == "canvasEditorStatus") {
            // A Bridge editor can replace its entire chain and change a parallel branch's latency.
            chain.refreshTiming();
            return canvasEditors.status();
        }
        if (cmd == "canvasEditors") {
            auto parent=reinterpret_cast<HWND>(static_cast<intptr_t>((juce::int64)request["parent"]));
            const auto transportWindow=reinterpret_cast<HWND>(static_cast<intptr_t>((juce::int64)request["transportWindow"]));
            return canvasEditors.sync(chain,request,parent,transportWindow);
        }
        if (cmd == "bridgeModule") return Chain::bridgeModule().getFullPathName();
        if (cmd == "inspect") {
            Array<var> found;
            for (auto type : chain.inspect(File(request["path"].toString())))
                found.add(object({{"name", type.name}, {"uid", type.uniqueId}, {"vendor", type.manufacturerName},{"instrument",type.isInstrument}}));
            return found;
        }
        if (cmd == "copyNodes") { clipboard = chain.copyNodes(request["positions"]); return {}; }
        if (cmd == "pasteNodes" || cmd == "duplicateNodes") {
            const Point<int> position{(int)request["x"], (int)request["y"]};
            const auto& out=request["outputPosition"];
            auto result=cmd=="duplicateNodes" ? chain.pasteNodes(chain.copyNodes(request["positions"]),position,out)
                                              : chain.pasteNodes(clipboard,position,out);
            return result;
        }
        if (cmd == "add") chain.add(File(request["path"].toString()), (int) request["uid"], request["position"], request["outputPosition"], request["insertEdge"],request["midiPosition"]);
        else if (cmd == "remove") {
            if(request.hasProperty("ids")){
                const auto* ids=request["ids"].getArray();
                require(ids!=nullptr,"Expected routing node IDs.");
                chain.removeNodes(*ids);
                for(const auto& id:*ids)canvasEditors.erase(id.toString());
                return object({{"chain",chain.summary()},{"patch",chain.patch()}});
            }
            const auto id=chain.at(index).id;
            chain.removeNodes({id});canvasEditors.erase(id);
        }
        else if (cmd == "move") chain.move(index, (int) request["to"]);
        else if (cmd == "bypass") chain.bypass(index, (bool) request["value"]);
        else if (cmd == "editor") {
            const auto id=request.hasProperty("node")?request["node"].toString():chain.at(index).id;
            auto owner=reinterpret_cast<HWND>(static_cast<intptr_t>((juce::int64)request["owner"]));
            const auto transportWindow=reinterpret_cast<HWND>(static_cast<intptr_t>((juce::int64)request["transportWindow"]));
            canvasEditors.open(chain.findSlot(id),owner,transportWindow);
        } else if (cmd == "parameters") {
            if((bool)request["builtinCatalog"]){
                auto result=object({});
                for(const auto& s:builtinControls){
                    auto entry=object({{"key",s.key},{"name",s.name},{"min",s.low},{"max",s.high},
                        {"scale",StringArray{"linear","log","toggle","integer","cut","point","choice","choice","choice"}[(int)s.scale]}});
                    auto* properties=entry.getDynamicObject();
                    properties->setProperty("initial",s.initial);
                    properties->setProperty("unit",String::fromUTF8(s.unit));
                    properties->setProperty("front",s.front);
                    if(s.names[0]!='\0'){
                        Array<var> names;
                        for(const auto& name:StringArray::fromTokens(String::fromUTF8(s.names),"|",""))names.add(name);
                        properties->setProperty("names",names);
                    }
                    if(s.isDivision()){
                        Array<var> values;for(double value:s.divisions())values.add(value);
                        entry.getDynamicObject()->setProperty("choices",values);
                    }
                    if(std::string_view(s.key)=="macroModel"){
                        Array<var> names;for(const auto& name:MacroOscillator::modelNames())names.add(name);
                        entry.getDynamicObject()->setProperty("choices",names);
                    }
                    for(const auto& kind:StringArray::fromTokens(s.kinds,"|","")){
                        if(kind.isEmpty())continue;
                        auto* catalog=result.getDynamicObject();
                        if(!catalog->hasProperty(kind))catalog->setProperty(kind,Array<var>{});
                        if(hasOscillatorPitch(kind) && isLegacyOscillatorPitch(s.key)){
                            auto legacy=entry.clone();
                            legacy.getDynamicObject()->setProperty("legacy",true);
                            catalog->getProperty(kind).getArray()->add(legacy);
                        }else catalog->getProperty(kind).getArray()->add(entry);
                    }
                }
                Array<var> grid;
                for(const auto& row:beatGrid)grid.add(object({{"label",row.label},{"modifier",row.modifier},
                    {"value",row.value},{"arpRate",row.rate},{"arpInterval",row.interval}}));
                result.getDynamicObject()->setProperty("beatGrid",grid);
                result.getDynamicObject()->setProperty("operatorCatalog",OperatorSynth::catalog());
                result.getDynamicObject()->setProperty("instrumentHost",chain.instrumentHost);
                result.getDynamicObject()->setProperty("patchModules",patchModuleCatalog());
                return result;
            }
            if(request.hasProperty("parameterWatch"))
                canvasEditors.watchParameter(chain.at(index).id,request["parameterWatch"].toString());
            Array<var> values;
            auto& fx=*chain.at(index).fx;
            const auto* bypass=fx.getBypassParameter();
            const auto& params=fx.getParameters();
            for (int i = 0; i < params.size(); ++i) {
                auto* p = params[i];
                float base=(float)chain.parameterBase(p);
                values.add(object({{"id", i}, {"key", Chain::parameterKey(chain.at(index), i)}, {"name", p->getName(96)}, {"value", base},
                    {"defaultValue",p->getDefaultValue()},{"text", p->getText(base,48)}, {"unit", p->getLabel()},{"automatable",p->isAutomatable()},{"globalBypass",p==bypass}}));
            }
            return values;
        } else if (cmd == "parameter") {
            auto& params = chain.at(index).fx->getParameters();
            int id = (int) request["id"];
            require(isPositiveAndBelow(id, params.size()), "Invalid parameter.");
            auto* p = params[id];float v=jlimit(0.f,1.f,(float)request["value"]);
            chain.changeParameter(p,v);chain.refreshTiming();return p->getText(v,48);
        } else if (cmd == "snapshot") {
            auto xml = chain.snapshot(request["name"].toString())->toString();
            require(xml.getNumBytesAsUTF8() <= Chain::maxState, "Chain state exceeds 64 MiB."); return xml;
        } else if (cmd == "restore" || cmd == "preview") {
            String path = request["path"].toString();
            auto next = path.isEmpty() ? nullptr : readClip(File(path));
            if (next) setRegion(*next, request["start"], request["end"], request["loop"]);
            if (cmd == "restore") {
                auto xml = parseXML(request["xml"].toString());
                require(xml != nullptr, "Invalid chain XML.");
                chain.restore(*xml);canvasEditors.clear();heldGates.clear();
            }
            installClip(std::move(next), (double) request["gain"]);

            return object({{"chain", chain.summary()}, {"audio", clipInfo()}});
        } else if (cmd == "audio") {
            installClip(readClip(File(request["path"].toString())), 0); return clipInfo();
        } else if (cmd == "region") {
            require(clip != nullptr, "Import audio first.");
            bool playing = transport.isPlaying();
            transport.stop();
            transport.setSource(nullptr);
            try { setRegion(*clip, request["start"], request["end"], request["loop"]); }
            catch (...) { attachClip(); throw; }
            attachClip();
            updateRegionClock();
            if (playing) transport.start();
        } else if (cmd == "gain") transport.setGain(Decibels::decibelsToGain((float) request["value"]));
        else if (cmd == "seek") transport.setPosition((double) request["value"]);
        else if (cmd == "play") startPlayback();
        else if (cmd == "pause") transport.stop();
        else if (cmd == "togglePlayback") {
            if (transport.isPlaying()) transport.stop();
            else if (clip) startPlayback();
            return playbackClock();
        } else if (cmd == "clock") return playbackClock();
        else if (cmd == "formats") return String(
#if JUCE_PLUGINHOST_VST
            "VST2 / VST3"
#else
            "VST3"
#endif
        );
        else if (cmd != "chain") require(false, "Unknown command.");
        return chain.summary();
    }
    Chain& chain;
    void sendMidi(MidiMessage msg){
        midiEnabled=true;
        msg.setTimeStamp(Time::getMillisecondCounterHiRes()*0.001);
        midiQueue.addMessageToQueue(msg);
    }
    void panic(){

        for(int ch=1;ch<=16;++ch){
            sendMidi(MidiMessage::controllerEvent(ch,64,0));
            sendMidi(MidiMessage::allNotesOff(ch));
            sendMidi(MidiMessage::allSoundOff(ch));
        }
    }
    std::array<bool,128> heldNotes{};
    std::atomic<bool> midiEnabled{false};
    BlockPlayHead previewHead;
    double deviceRate=initialRate;
    bool wasPlaying=false;
    MidiMessageCollector midiQueue;
    MidiBuffer previewMidi;
    std::unique_ptr<MidiInput> midiInput;
    AudioFormatManager formats;
    std::unique_ptr<Clip> clip;
    TimeSliceThread readAhead{"RigLoom preview reader"};
    AudioTransportSource transport;
    std::atomic<double> regionStart{0},regionLength{0};
    std::atomic<bool> regionLoop{false};
    CanvasEditors canvasEditors;
};
#ifndef RIGLOOM_HOSTED
struct Session {
    ScopedJuceInitialiser_GUI gui;
    Chain chain;
    Studio studio{chain};
    String response;
};
#endif
}
std::unique_ptr<HostedStudio> vstools::makeHostedStudio(Chain& chain) { return std::make_unique<Studio>(chain); }
#ifndef RIGLOOM_HOSTED
#define API extern "C" __declspec(dllexport)
API void* studio_open() { try { return new Session; } catch (...) { return nullptr; } }
API void studio_close(Session* session) { delete session; }
API const char* studio_command(Session* s, const char* json) {
    try { s->response = JSON::toString(object({{"ok", true}, {"data", s->studio.run(JSON::parse(String::fromUTF8(json)))}}), true); }
    catch (const std::exception& e) { s->response = JSON::toString(object({{"ok", false}, {"error", String::fromUTF8(e.what())}}), true); }
    return s->response.toRawUTF8();
}


#endif
