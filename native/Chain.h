#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <optional>
#include <stdexcept>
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
struct RoutePlan {
    struct Input {
        int source = -1, fromPort = 0;
        SmoothedValue<float> gain{1.f};
        AudioBuffer<float> delay;
        int cursor = 0;
        bool transmitting=false;
        void mix(AudioBuffer<float>& dest, const AudioBuffer<float>& src, int offset, int count,bool observe);
    };
    struct Stage {
        int index;
        int modulationNode=-1;
        PortActivity activity;
        std::vector<Input> inputs;
        std::vector<int> midiSources;
        MidiBuffer events;
        AudioBuffer<float> buffer;
        std::unique_ptr<AudioUtility> utility;
        const AudioBuffer<float>& output(int port) const { return port==0?buffer:utility->extra[(size_t)port-1]; }
    };
    RoutePlan(const Slots&, const var& model, int block, double rate,SampleBank* samples=nullptr);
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
    bool usesShaperAudio=false;
    MidiBuffer midiOutput;
    bool releaseMidi = false;
    bool releaseMidiOutput = false;
    Modulation modulation;
    Analysis analysis;
    double sampleRate;
    BlockPlayHead sliceHead;
    Optional<int64> expectedPosition;
    bool wasPlaying=false;
    int latency = 0;
    double tailLength(const Slots&) const;
    var exportConnections(const Slots&) const;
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
class Chain {
public:
    explicit Chain(bool compensateBypass = false);
    static FileSearchPath roots();
    static File bridgeModule();
    static bool isModule(const File&);
    static const int maxSlots = 64;
    static constexpr int maxState = 64 * 1024 * 1024;
    Array<PluginDescription> inspect(const File&);
    void add(const File&, int uid, const var& position = {}, const var& outputPosition = {}, const var& insertEdge = {});
    NodeClipboard copyNodes(const var& positions);
    var pasteNodes(const NodeClipboard&, Point<int> position, const var& outputPosition);
    void removeNodes(const juce::Array<juce::var>& ids);
    var captureHistoryGraph(const var& edit);
    void restoreHistoryGraph(const var& state);
    void move(int index, int target);
    void bypass(int index, bool enabled);
    Slot& at(int index);
    std::shared_ptr<Slot> findSlot(const String& id);
    var summary();
    var exportConnections() const;
    var panelControls() const { const ScopedLock guard(editLock); return layout["controls"].clone(); }
    var patch() const { const ScopedLock guard(editLock); return layout.clone(); }
    void refreshTiming();
    void editPatch(var next, const String& changedControl = {});
    void setControl(const String& id, double value);
    void setVector(const String& id,std::optional<double> x,std::optional<double> y);
    struct RecallBinding {
        struct Target { AudioProcessorParameter* parameter; var mod; int modIndex; BuiltinBinding binding; double low,span; int output; };
        var control; std::vector<Target> targets; int outputs=0; bool toggle=false; String id;
        double low=0,span=1;
    };
    RecallBinding bindRecallControl(int index);
    void applyRecallControl(const RecallBinding&,double x,double y);
    Point<double> panelPosition(const String& id) const;
    void audition(const String& id, bool high);
    void stopSample(const String& id) {const ScopedLock guard(lock);plan->modulation.stopSample(id);}
    var importSample(const File& file) { const ScopedLock guard(editLock);return samples.importFile(file); }
    double snapSample(const String& asset,double value,double low,double high) {
        const ScopedLock guard(editLock);return samples.snap(asset,value,low,high);
    }
    bool hasModulators() const { const ScopedLock guard(lock); return plan->modulation.size()!=0; }
    var modStatus();
    var graphStatus(bool wires);
    var panelMeters();
    bool hasPanelMeters() const { const ScopedLock guard(editLock);return plan->analysis.active() || plan->modulation.hasPanelMeters(); }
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
    double tail();
private:
    std::unique_ptr<Slot> instantiate(const PluginDescription&);
    void configure(AudioPluginInstance&, bool instrument);
    AudioPluginFormatManager formats;
    SampleBank samples;
    Slots slots;
    var layout;
    std::unique_ptr<RoutePlan> plan;
    void rebuild();
    void installPlan(std::unique_ptr<RoutePlan>,var&,bool restoring=false);
    void replaceNodes(Slots next, var model);
    static var serialLayout(const Slots&);
    static bool prepareLayout(const Slots&, var&, bool restoring=false);
    static bool releaseSavedTriggers(const Slots&, var&);
    mutable CriticalSection editLock;
    CriticalSection lock;
    MidiBuffer midi;
    bool wasBypassed = false;
    const bool compensateBypass;
    BypassDelay dryDelay;
    double sampleRate = 44100;
    int blockSize = 512;
    bool active = true;
};
}
