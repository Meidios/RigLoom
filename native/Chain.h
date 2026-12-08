#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <map>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <vector>
#include "Modulation.h"
#include "BuiltinControl.h"
#include "Analysis.h"
#include "AudioUtility.h"

namespace vstools {
using namespace juce;
inline void require(bool ok, const String& reason) {
    if (!ok) throw std::runtime_error(reason.toStdString());
}
inline var object(std::initializer_list<std::pair<Identifier, var>> fields) {
    auto* result = new DynamicObject;
    for (const auto& field : fields) result->setProperty(field.first, field.second);
    return var(result);
}
struct Slot {
    PluginDescription type;
    std::unique_ptr<AudioPluginInstance> fx;
    bool bypass = false;
    String id = Uuid().toString();
    bool resetMidi=false;
};
struct CopiedNode {
    PluginDescription type;
    String sourceId;
    MemoryBlock state;
    bool bypass;
    Point<int> position;
    double editorScale=1;
};
struct NodeClipboard {
    std::vector<CopiedNode> nodes;
    Array<var> links, midiLinks;
    Array<var> mods, routes, bases;
};
struct BlockPlayHead final : AudioPlayHead {
    PositionInfo position;
    Optional<PositionInfo> getPosition() const override { return position; }
};
class BypassDelay {
public:
    void prepare(int samples);
    void reset() { history.clear(); cursor = 0; }
    void process(AudioBuffer<float>&, bool bypassed);
private:
    AudioBuffer<float> history;
    int cursor = 0;
};
struct RoutePlan {
    struct Input {
        int source = -1, fromPort = 0, toPort = 0;
        int monoChannel = -1;
        SmoothedValue<float> gain{1.f};
        float activeGain=1.f;
        AudioBuffer<float> delay;
        AudioBuffer<float> dryDelay;
        int cursor = 0;
        bool transmitting=false;
        void mix(AudioBuffer<float>& dest, const AudioBuffer<float>& src, int offset, int count, bool observe,
                 AudioBuffer<float>* dry, const AudioBuffer<float>* sourceDry);
    };
    struct MidiInput { int source, port; };
    struct Stage {
        int index;
        int modulationNode=-1;
        BypassDelay powerDelay;
        bool wasOff=false;
        PortActivity activity;
        std::vector<Input> inputs;
        std::vector<MidiInput> midiSources;
        bool midiOutputConnected=false;
        MidiBuffer events;
        AudioBuffer<float> buffer, sidechain;
        std::vector<AudioBuffer<float>> extra;
        bool vcoConnected=false;
        // Channels 0/1 carry the remaining dry signal, 2/3 carry the dry signal removed by Mix.
        AudioBuffer<float> dry;
        std::unique_ptr<AudioUtility> utility;
        int outputCount() const {return 1+(int)(utility?utility->extra.size():extra.size());}
        const AudioBuffer<float>& output(int port) const {return port==0?buffer:(utility?utility->extra:extra)[(size_t)port-1];}
    };
    RoutePlan(const Slots&, const var& model, int block, double rate,SampleBank* samples=nullptr,
              const Modulation* previous=nullptr,ImageBank* images=nullptr);
    void render(AudioBuffer<float>&, Slots&, MidiBuffer&, AudioPlayHead*, int block,const std::function<void(int)>& advance={},int remaining=0);
    std::vector<Stage> stages;
    std::vector<int> nodeLatency;
    std::vector<int> stageFor;
    void applyBuiltin(int index,const BuiltinBinding&,double value,const var& definition);
    std::vector<std::pair<int,int>> audioInputs;
    void inheritInputs(RoutePlan& previous);
    PortActivity inputActivity;
    int observeSamples=0, scopeWidth=1;
    double lastPollMs=-10000;
    bool observeWires=false,rendered=false;
    bool usesShaperAudio=false, midiThruOnly=false;
    MidiBuffer midiOutput, midiEffectInput;
    bool releaseMidi = false;
    bool releaseMidiOutput = false;
    Modulation modulation;
    Analysis analysis;
    double sampleRate;
    BlockPlayHead sliceHead;
    Optional<int64> expectedPosition;
    bool wasPlaying=false;
    int latency = 0;
    double tailLength(const Slots&,bool host=false) const;
    var exportConnections(const Slots&) const;
private:
    void prepareDryCompensation(int outputNode,int block,size_t delaySamples);
    std::map<std::tuple<String,int,String,int>,size_t> inputsByLink;
};
class Chain {
public:
    explicit Chain(bool compensateBypass = false, bool instrumentHost = false);
    const bool instrumentHost;
    static FileSearchPath roots();
    static File bridgeModule();
    static bool isModule(const File&);
    static const int maxSlots = 64;
    static constexpr int maxState = 64 * 1024 * 1024;
    Array<PluginDescription> inspect(const File&);
    void add(const File&, int uid, const var& position = {}, const var& outputPosition = {}, const var& insertEdge = {}, const var& midiPosition = {});
    NodeClipboard copyNodes(const var& positions);
    var pasteNodes(const NodeClipboard&, Point<int> position, const var& outputPosition);
    void removeNodes(const juce::Array<juce::var>& ids);
    var captureHistoryGraph(const var& edit);
    void restoreHistoryGraph(const var& state);
    void move(int index, int target);
    void bypass(int index, bool enabled);
    Array<var> bypassNodes(const Array<var>& changes);
    Slot& at(int index);
    std::shared_ptr<Slot> findSlot(const String& id);
    var summary();
    var exportConnections() const;
    var panelControls() const { const ScopedLock guard(editLock); return layout["controls"].clone(); }
    var panelAutomationControls() const;
    var panelTargetParameters(const String& node,bool modesOnly) const;
    void setPanelMode(const String& id,int choice);
    bool setPanelMorphPosition(const String& id,double value);
    var patch(bool captureModuleContent=false) const;
    void refreshTiming();
    void editPatch(var next, const String& changedControl = {}, const var& newInstrument = {});
    var modRoute(const var& identity) const;
    var editModRoute(const var& identity,const var& settings);
    void setControl(const String& id, double value);
    void setVector(const String& id,std::optional<double> x,std::optional<double> y);
    struct RecallBinding {
        struct Target { AudioProcessorParameter* parameter; var mod; int modIndex; BuiltinBinding binding; double low,span; int output; int powerIndex=-1; };
        var control; std::vector<Target> targets; int outputs=0; bool toggle=false; String id;
        double low=0,span=1;
    };
    RecallBinding bindRecallControl(int index);
    void applyRecallControl(const RecallBinding&,double x,double y);
    struct RecallPosition { const RecallBinding* binding; double x,y; };
    void applyRecallPositions(const std::vector<RecallPosition>&);
    Point<double> panelPosition(const String& id) const;
    void audition(const String& id, bool high);
    void strikePatchModule(const String& id,int port,float velocity);
    var drawPatchModule(const String& id,int lane,const var& stroke,float pressure);
    void stopSample(const String& id) {const ScopedLock guard(lock);plan->modulation.stopSample(id);}
    var importSample(const File& file) { const ScopedLock guard(editLock);return samples.importFile(file); }
    var importImage(const String& name,const String& data) { const ScopedLock guard(editLock);return images.importImage(name,data); }
    String imagePreview(const String& id) { const ScopedLock guard(editLock);return images.preview(id); }
    double snapSample(const String& asset,double value,double low,double high) {
        const ScopedLock guard(editLock);return samples.snap(asset,value,low,high);
    }
    bool hasModulators() const { const ScopedLock guard(lock); return plan->modulation.size()!=0; }
    var modStatus();
    var graphStatus(bool wires);
    var saturatorPlot(const String& id);
    var altWarperPlot(const String& id);
    var oscPlot(const String& id);
    var macroOscStatus(const String& id);
    var eqPlot(const String& id);
    var reverbPlot(const String& id);
    var filterPlot(const String& id);
    var phaseDispersionPlot(const String& id);
    var panelMeters();
    bool hasPanelMeters() const { const ScopedLock guard(editLock);return plan->analysis.active() || plan->modulation.hasPanelMeters() || layout["panelWidgets"].size()>0; }
    double previewTempo() const;
    double parameterBase(AudioProcessorParameter*);
    void changeParameter(AudioProcessorParameter*,double);
    static String parameterKey(const Slot&, int index);
    std::unique_ptr<XmlElement> snapshot(const String& title);
    bool restore(const XmlElement&);
    void prepare(double rate, int block);
    void release();
    void process(AudioBuffer<float>&, AudioPlayHead* = nullptr, bool bypassed = false, MidiBuffer* = nullptr,const std::function<void(int)>& advance={},int remaining=0);
    int latency();
    double tail(bool host=false);
    void resetTimeEffects();
private:
    enum class PlanInstall { liveEdit, prepare, restore };
    std::unique_ptr<Slot> instantiate(const PluginDescription&);
    void connectInstrument(var&,const String& target,const var& midiPosition) const;
    void configure(AudioPluginInstance&, bool instrument);
    AudioPluginFormatManager formats;
    SampleBank samples;
    ImageBank images;
    Slots slots;
    var layout;
    std::unique_ptr<RoutePlan> plan;
    void rebuild(PlanInstall = PlanInstall::liveEdit);
    void installPlan(std::unique_ptr<RoutePlan>,var&,PlanInstall = PlanInstall::liveEdit);
    void replaceNodes(Slots next, var model);
    static var serialLayout(const Slots&);
    static bool prepareLayout(const Slots&, var&, bool restoring=false);
    static bool releaseSavedTriggers(const Slots&, var&);
    mutable CriticalSection editLock;
    mutable CriticalSection lock;
    MidiBuffer midi;
    bool wasBypassed = false;
    const bool compensateBypass;
    BypassDelay dryDelay;
    double sampleRate = 44100;
    int blockSize = 512;
    bool active = true;
};
}
