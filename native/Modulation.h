#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <vector>
#include "GraphActivity.h"

namespace vstools {
struct Slot;
using Slots = std::vector<std::shared_ptr<Slot>>;
// Graph indices are plug-ins, OUT, then built-ins in snapshot order.
int audioNodeIndex(const Slots&,const juce::var& model,const juce::String& id);
bool hasBuiltinAudioPorts(const juce::String& kind);

struct ModClock {
    double beat = 0, bpm = 120, seconds = 0;
    bool playing = false, hostBeat = false;
    juce::uint32 noteOns = 0;
};

class Modulation {
public:
    static constexpr int quantum = 32;
    static constexpr int maxNodes = 128;
    static bool isShaperKind(const juce::String&);
    static void completeDefinitions(juce::var& model);
    Modulation(const Slots&, const juce::var&, double rate);
    ~Modulation();
    int size() const { return (int) nodes.size(); }
    void dependencies(std::vector<std::vector<int>>&, const std::vector<int>& modulationStages) const;
    int audioTap(int mod) const { return nodes[(size_t)mod].tap; }
    int tapPort(int i) const {return nodes[(size_t)i].tapPort;}
    bool isAudioOnly(int i) const {auto k=nodes[(size_t)i].kind;return k==audioMixer || (k>=gain && k<=utility);}
    bool isShaper(int i) const {return nodes[(size_t)i].kind>=chebyshev;}
    bool hasAudioPorts(int i) const {return isAudioOnly(i) || isShaper(i);}
    void setShaperAudioInput(int i,bool connected){nodes[i].audioConnected=connected;}
    void renderShaperAudio(int index,juce::AudioBuffer<float>&,int count);
    const juce::String& id(int i) const {return nodes[(size_t)i].id;}
    const juce::String& name(int i) const {return nodes[(size_t)i].name;}
    void reportAudioPeak(int i,float peak) {nodes[(size_t)i].run.level=peak;}
    void renderNode(int index, int count, const float* left, const float* right, const ModClock&, int offset);
    void collectScope(int index,int count,int width);
    ScopeWindow& scope(int index){return nodes[index].scope;}
    double level(int index) const {return nodes[index].run.level;}
    bool gateHigh(int index) const {return nodes[index].run.gate;}
    bool needsNotes() const {return hasTrigger;}
    void applyTargets(int effect);
    void install(const Modulation* previous, const juce::var& model, bool restoring);
    void restoreRemoved(const Modulation& next) const;
    bool setBase(juce::AudioProcessorParameter*, double);
    double baseOf(juce::AudioProcessorParameter*) const;
    void writeBases(juce::var&) const;
    void panel(const juce::String& control, bool high);
    void audition(const juce::String& id, bool high);
    void tableIndex(const juce::String& id, double value);
    juce::var status() const;
    void bindPanel(const juce::var& model);
    bool hasPanelMeters() const { return !panelBindings.empty(); }
    juce::var panelMeters(const juce::CriticalSection& audioLock) const;
    double tempo = 120;
    int subOffset = 0;
    double localBeat = 0;
    double localSeconds = 0;
    bool lastHostClock = false;
    bool lastHostTempo = false;
    double lastTempo = 120;
private:
    enum Kind { adsr, ad, ar, segments, follower, lfo, curves, wavetable, sampleHold, audioMixer, modMixer, gain, msSplit, lrSplit, bandSplit, utility, triggerClock, chebyshev, distortion, hardClip, quantizer, wavefolder, transfer, curve };
    struct Point { double x,y,bend; bool step=false; };
    struct Gate { juce::String id; int source=-1; bool level=false; };
    struct ShaperHistory {
        double previousInput=0,dcInput=0,dcOutput=0;
        bool started=false;
    };
    struct Run {
        double phase=0, curvePosition=0, level=0, start=0, progress=0, heldValue=0, path=0, releaseLevel=0;
        ShaperHistory shaper;
        int stage=0, holdSamples=0, direction=1;
        juce::int64 step=0, lastClockStep=0;
        unsigned pending=0;
        bool manual=false, gate=false, threshold=false, clockGate=false, playing=false, clockSeen=false;
    };
    struct Source { int index; double depth; };
    struct Node {
        juce::String id,name;
        Kind kind{};
        int wave=0, sync=0, mode=0, tap=-1, tapPort=0, loopStart=0, loopEnd=1, seed=1;
        int timingSource=-1;
        double attack=0, decay=0, sustain=1, release=0, smoothing=0, high=0, low=0;
        double rate=1, beats=1, clockBeats=1, offset=0, width=.5, period=1, index=0, hold=0;
        bool clock=false, play=false, bipolar=false, inBeats=false;
        double drive=1,order=1,interval=.001,dcPole=0;
        int polarity=0;
        struct IntegralPoint {double value,area;};
        std::vector<IntegralPoint> integral;
        std::vector<Point> points;
        std::vector<Gate> gates;
        std::vector<Source> mixInputs;
        juce::SmoothedValue<double> outputDepth;
        std::array<ShaperHistory,2> audioHistory{};
        bool audioConnected=false;
        Run run;
        ScopeWindow scope;
        std::array<float,quantum> signal{};
        std::array<double,quantum> positions{};
        std::array<bool,quantum> gateSignal{}, riseSignal{};
    };
    struct BaseListener final : juce::AudioProcessorParameter::Listener {
        std::atomic<float> value{0};
        std::atomic<bool> editing{false};
        void parameterGestureChanged(int,bool active) override {editing.store(active);}
        void parameterValueChanged(int,float v) override {if(editing.load())value.store(v);}
    };
    struct Target {
        int effect=-1, mod=-1;
        juce::String node,key;
        juce::AudioProcessorParameter* parameter=nullptr;
        double base=0,lastApplied=0,minOffset=0,maxOffset=0;
        bool bypassed=false;
        int steps=0;
        std::vector<Source> sources;
        std::unique_ptr<BaseListener> listener;
    };
    struct PanelBinding { juce::Identifier id; size_t target; int mapping; double low,span; };
    int find(const juce::String&) const;
    double targetValue(const Target&, int sample) const;
    static double transferValue(const Node&,double);
    static double renderShaper(const Node&,ShaperHistory&,double);
    static double shape(const Node&,double);
    double envelope(Node&,bool gate,bool trigger);
    void renderTrigger(Node&,const ModClock&,int sample,int offset,bool note,bool& gate,bool& hit);
    double oscillator(Node&,bool trigger,const ModClock&,int offset,int sample);
    std::vector<Node> nodes;
    std::vector<Target> targets;
    std::vector<PanelBinding> panelBindings;
    std::vector<std::vector<int>> fxTargets;
    std::vector<int> indexTargets;
    double sampleRate;
    bool hasTrigger=false;
};
}
