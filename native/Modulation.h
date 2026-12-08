#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <optional>
#include <tuple>
#include <vector>
#include "GraphActivity.h"
#include "MidiSource.h"
#include "SpectrumFollower.h"
#include "BuiltinControl.h"
#include "Sampler.h"
#include "AnalogOscillator.h"
#include "MacroOscillator.h"
#include "OperatorSynth.h"
#include "MultimodeFilter.h"
#include "PhaseDispersion.h"
#include "StereoDelay.h"
#include "StereoReverb.h"
#include "ParametricEQ.h"
#include "Saturator.h"
#include "Scanner.h"
#include "ImageScanner.h"
#include "AltWarper.h"
#include "PatchModules.h"

namespace vstools {
struct TextPattern;
struct Slot;
using Slots = std::vector<std::shared_ptr<Slot>>;
// Graph indices are plug-ins, OUT, then built-ins in snapshot order.
int audioNodeIndex(const Slots&,const juce::var& model,const juce::String& id);
bool hasBuiltinAudioPorts(const juce::String& kind);

struct ModClock {
    double beat = 0, bpm = 120, seconds = 0;
    bool playing = false, hostBeat = false;
    bool transportStarted = false;
    double beatsPerBar = 4;
};

class Modulation {
public:
    static constexpr auto powerKey="@enabled";
    // Power indices use the routing order: hosted effects, OUT, built-ins.
    bool hasPower(int i) const {return power[i].mapped;}
    bool powerOff(int i) const {return power[i].off;}
    void setPowerBase(int i,bool off);
    void updatePower(int i);
    static constexpr int quantum = 32;
    static constexpr int maxNodes = 128;
    static bool isShaperKind(const juce::String&);
    static void completeDefinitions(juce::var& model);
    Modulation(const Slots&, const juce::var&, double rate,SampleBank* samples=nullptr,
               const Modulation* previous=nullptr,ImageBank* images=nullptr);
    ~Modulation();
    int size() const { return (int) nodes.size(); }
    void dependencies(std::vector<std::vector<int>>&, const std::vector<int>& modulationStages) const;
    int audioTap(int mod) const { return nodes[(size_t)mod].tap; }
    int tapPort(int i) const {return nodes[(size_t)i].tapPort;}
    bool isAudioOnly(int i) const {
        const auto& n=nodes[(size_t)i];
        return n.kind==audioMixer || (n.kind>=gain && n.kind<=tinySampler) || n.scanner || n.imageScanner || (n.module && n.module->type.audio.size()!=0);
    }
    SamplePlayer* player(int i) const {return nodes[(size_t)i].player.get();}
    AnalogOscillator* audioOsc(int i) const {return nodes[i].audioOsc.get();}
    MacroOscillator* macroOsc(int i) const {return nodes[i].macroOsc.get();}
    OperatorSynth* operatorSynth(int i) const {return nodes[i].operatorSynth.get();}
    PatchModule* patchModule(int i) const {return nodes[(size_t)i].module.get();}
    bool isMidiSource(int i) const {return nodes[i].midi!=nullptr;}
    bool isMidiEffect(int i) const {const auto* m=patchModule(i);return m && m->type.midiEffect;}
    void renderMidiSource(int,int,const juce::MidiBuffer&,const ModClock&,int scopeWidth);
    void resetMidiSources();
    MidiSource::Reading takeMidiReading(int);
    const std::vector<int>& midiPorts(int i) const {return nodes[i].midi->ports;}
    static int valuePort(const juce::var& definition,const juce::var& port);
    int midiOutputCount(int i) const {
        if(isMidiSource(i))return 1;
        const auto* module=patchModule(i);
        return module?(int)module->type.midiOutputs.size():0;
    }
    bool isBuiltinInstrument(int i) const {
        const auto* module=patchModule(i);
        return audioOsc(i) || macroOsc(i) || operatorSynth(i) || player(i) || (module && module->type.instrument);
    }
    bool acceptsBuiltinMidi(int i) const {
        const auto* module=patchModule(i);
        return isBuiltinInstrument(i) || (module && (module->type.midiInput || module->type.midiEffect));
    }
    bool hasVoiceTrigger(int i) const {const auto& n=nodes[i]; return !n.gates.empty() || n.play || n.clock;}
    void renderMacroOsc(int,juce::AudioBuffer<float>&,juce::AudioBuffer<float>&,int,const juce::MidiBuffer&,const ModClock&);
    double macroTail(int index) const;
    void renderOperator(int,juce::AudioBuffer<float>&,juce::AudioBuffer<float>&,int,const juce::MidiBuffer&,const ModClock&,bool);
    double operatorTail(int index) const;
    bool modulationOutputUsed(int index) const;
    void renderPatchModule(int,juce::AudioBuffer<float>&,std::vector<juce::AudioBuffer<float>>&,
                           int,const juce::MidiBuffer&,const ModClock&,juce::MidiBuffer* output=nullptr,
                           bool restartMidi=false,const juce::AudioBuffer<float>* sidechain=nullptr);
    std::pair<uint16_t,uint16_t> takeModuleActivity(int);
    bool isFilter(int i) const {return nodes[i].kind==filter;}
    MultimodeFilter* filterProcessor(int i) const {return nodes[i].audioFilter.get();}
    int find(const juce::String&) const;
    void renderFilter(int,juce::AudioBuffer<float>&,int);
    PhaseDispersion* phaseDispersionProcessor(int i) const {return nodes[i].phaseDispersion.get();}
    void renderPhaseDispersion(int,juce::AudioBuffer<float>&,int);
    double phaseDispersionTail(int index) const;
    StereoDelay* delayProcessor(int i) const {return nodes[i].delay.get();}
    void renderDelay(int,juce::AudioBuffer<float>&,int,const ModClock&,float* dryGains);
    double delayTail(int,bool host) const;
    Saturator* saturatorProcessor(int i) const {return nodes[i].saturator.get();}
    void renderSaturator(int,juce::AudioBuffer<float>&,int);
    Scanner* scannerProcessor(int i) const {return nodes[i].scanner.get();}
    ImageScanner* imageScanner(int i) const {return nodes[i].imageScanner.get();}
    void renderImageScanner(int,juce::AudioBuffer<float>&,int,const ModClock&,bool observe);
    void renderScanner(int,juce::AudioBuffer<float>&,int,bool observe);
    void readScanner(int,Scanner::Reading&,bool fresh);
    AltWarper* altWarperProcessor(int i) const {return nodes[i].altWarper.get();}
    void renderAltWarper(int,juce::AudioBuffer<float>&,int);
    ParametricEQ* eqProcessor(int i) const {return nodes[i].eq.get();}
    void renderEQ(int,juce::AudioBuffer<float>&,int);
    StereoReverb* reverbProcessor(int i) const {return nodes[i].reverb.get();}
    void renderReverb(int,juce::AudioBuffer<float>&,int,float* dryGains);
    double reverbTail(int) const;
    void renderSampler(int,juce::AudioBuffer<float>&,int,const juce::MidiBuffer&,const ModClock&);
    void renderOsc(int,juce::AudioBuffer<float>&,int,const juce::MidiBuffer&);
    bool isShaper(int i) const {return nodes[(size_t)i].kind>=chebyshev;}
    bool hasAudioPorts(int i) const {return isAudioOnly(i) || isShaper(i);}
    bool bypassed(int i) const {return nodes[i].bypassed;}
    void setShaperAudioInput(int i,bool connected){nodes[i].audioConnected=connected;}
    void renderShaperAudio(int index,juce::AudioBuffer<float>&,int count);
    void applyVca(int index,juce::AudioBuffer<float>&,int count,juce::AudioBuffer<float>* dry) const;
    const juce::String& id(int i) const {return nodes[(size_t)i].id;}
    const juce::String& name(int i) const {return nodes[(size_t)i].name;}
    void reportAudioPeak(int i,float peak) {nodes[(size_t)i].run.level=peak;}
    void renderNode(int index, int count, const float* left, const float* right, const ModClock&, int offset);
    void collectScope(int index,int count,int width);
    ScopeWindow& scope(int index){return nodes[index].scope;}
    std::optional<SpectrumFollower::Display> spectrumPower(int index) const {
        const auto& s=nodes[index].spectrum;
        if(s)return s->displayPower();
        return std::nullopt;
    }
    double level(int index) const {return nodes[index].run.level;}
    bool gateHigh(int index) const {return nodes[index].run.gate;}
    void applyTargets(int effect);
    void install(Modulation* previous, const juce::var& model, bool restoring);
    void restoreRemoved(const Modulation& next) const;
    bool setBase(juce::AudioProcessorParameter*, double);
    double baseOf(juce::AudioProcessorParameter*) const;
    void writeBases(juce::var&) const;
    void saveModule(juce::var&) const;
    void panel(const juce::String& control, bool high);
    void audition(const juce::String& id, bool high);
    void stopSample(const juce::String& id);
    void resetSamplers();
    void setBuiltinParameter(int index,std::string_view key,int element,double value);
    void setPanelMode(int index,int choice);
    double builtinPanelValue(int index,const juce::String& key,double base) const;
    juce::var panelTrace(const juce::String& source,int port,const juce::CriticalSection& audioLock) const;
    juce::var status() const;
    struct ParameterMeter {
        int node;
        juce::String key;
        double low,high,value;
        std::optional<double> effectiveChoice;
    };
    size_t parameterTargetCount() const { return targets.size(); }
    void readBuiltinMeters(std::vector<ParameterMeter>&) const; // Caller holds the audio lock.
    void editRoute(int index,const juce::var& definition);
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
    enum Kind { adsr, ad, ar, segments, follower, spectrumFollower, lfo, curves, wavetable, sampleHold, randomMod, audioMixer, modMixer, gain, msSplit, lrSplit, bandSplit, utility, filter, phaseDispersionFx, delayFx, reverbFx, eqFx, saturatorFx, scannerFx, altWarperFx, osc, macroOscillator, operatorFm, sampler, tinySampler, triggerClock, invert, textMod, harmonicBand, crystal, loom, cistern, slide, paperTrace, wake, strata, imageScan, midiSource, arpeggiator, clouds, typhoon, mesoTyphoon, ametista, spectralCompressor, ott, fet76, opto2a, gBus, el8, eqp1a, limiter, typhoonUnified, scanner8Fx, chebyshev, distortion, hardClip, quantizer, wavefolder, transfer, curve };
    struct Point { double x,y,bend; bool step=false; };
    struct Gate { juce::String id; int source=-1; bool level=false; int fromPort=0,toPort=0; bool pending=false; };
    struct ShaperHistory {
        double previousInput=0,dcInput=0,dcOutput=0;
        bool started=false;
    };
    struct Run {
        double phase=0, curvePosition=0, level=0, start=0, progress=0, heldValue=0, path=0, releaseLevel=0;
        ShaperHistory shaper;
        double randomFrom=0,randomTarget=0,randomProgress=1;
        double eventAge=0,eventInterval=1;
        int stage=0, holdSamples=0, direction=1;
        juce::int64 textOrigin=0, textCycleStart=0;
        std::optional<double> textEntryValue;
        bool textRunning=false;
        juce::int64 step=0, lastClockStep=0;
        unsigned pending=0;
        bool manual=false, gate=false, threshold=false, clockGate=false, playing=false, clockSeen=false;
    };
    struct PanelTrace {
        static constexpr int buckets=192;
        std::array<std::array<float,2>,buckets> data{};
        int write=0,filled=0;
        juce::int64 sequence=0;
        double phase=0;
        float low=1.f,high=-1.f;
        void feed(const float* samples,int count,double step);
    };
    enum class RoutePolarity { inherit, bipolar, unipolar };
    using PolaritySignals = std::array<std::array<float,quantum>,2>;
    struct Source { int index; double depth; int port=0; RoutePolarity polarity=RoutePolarity::inherit; };
    struct RouteBinding {
        enum Group { target, power, input } group;
        int owner;
        size_t source;
        bool audible=true;
    };
    std::vector<RouteBinding> routeBindings; // In patch order, stable for the lifetime of the route plan.
    struct Power {
        bool mapped=false,baseOff=false,off=false;
        std::vector<Source> sources;
    };
    std::vector<Power> power;
    void applyPower(int i,bool off);
    struct MidiSignals {
        MidiSource input;
        std::vector<int> ports{MidiSource::pitch,MidiSource::velocity,MidiSource::modwheel,MidiSource::pitchwheel};
        std::array<std::array<float,quantum>,MidiSource::portCount> samples{};
        std::array<bool,MidiSource::portCount> active{};
        std::array<std::unique_ptr<PanelTrace>,MidiSource::portCount> panelTraces;
    };
    struct ModuleSignals {
        std::array<std::array<float,12>,quantum> values{};
        std::array<std::unique_ptr<PanelTrace>,12> panelTraces;
        std::array<uint16_t,quantum> gates{},hits{};
        uint16_t observedGates=0,observedValues=0;
    };
    struct Node {
        juce::String id,name;
        Kind kind{};
        int wave=0, sync=0, mode=0, tap=-1, tapPort=0, loopStart=0, loopEnd=1, seed=1;
        int timingSource=-1;
        std::shared_ptr<SpectrumFollower> spectrum;
        std::unique_ptr<SamplePlayer> player;
        std::unique_ptr<AnalogOscillator> audioOsc;
        std::unique_ptr<MacroOscillator> macroOsc;
        std::unique_ptr<OperatorSynth> operatorSynth;
        std::unique_ptr<PatchModule> module;
        std::unique_ptr<ModuleSignals> moduleSignals;
        std::unique_ptr<MidiSignals> midi;
        std::unique_ptr<PanelTrace>& traceFor(int port){
            if(port==0)return panelTrace;
            return midi?midi->panelTraces[port]:moduleSignals->panelTraces[port];
        }
        std::vector<std::tuple<juce::String,juce::String,int>> oscMidiPath;
        std::unique_ptr<MultimodeFilter> audioFilter;
        std::unique_ptr<PhaseDispersion> phaseDispersion;
        std::unique_ptr<StereoDelay> delay;
        std::unique_ptr<StereoReverb> reverb;
        std::unique_ptr<ParametricEQ> eq;
        std::unique_ptr<Saturator> saturator;
        std::unique_ptr<Scanner> scanner;
        std::unique_ptr<ImageScanner> imageScanner;
        std::unique_ptr<AltWarper> altWarper;
        juce::String tapId;
        double lowHz=45,highHz=120,floorDb=-48,ceilingDb=-12,attackPole=0,releasePole=0;
        double correlation=0,randomSlew=0,amount=1;
        bool bars=false;
        double attack=0, decay=0, sustain=1, release=0, smoothing=0, high=0, low=0, hysteresisRatio=1;
        double rate=1, beats=1, clockBeats=1, offset=0, width=.5, period=1, index=0, hold=0;
        bool clock=false, play=false, bipolar=false, inBeats=false;
        bool triggerPulse=false;
        double drive=1,order=1,interval=.001,dcPole=0;
        int polarity=0;
        struct IntegralPoint {double value,area;};
        std::vector<IntegralPoint> integral;
        std::vector<Point> points;
        std::shared_ptr<const TextPattern> text, previousText;
        bool waitingForWrap=false;
        double glide=0, chaos=0;
        // Cached per node, so replacing a text definition cannot reuse its old levels.
        juce::int64 chaosTick=0;
        double cachedChaos=-1, chaosFrom=0, chaosFirst=0, chaosLast=0, chaosSpan=1;
        std::vector<Gate> gates;
        std::vector<Source> mixInputs;
        std::vector<int> parameterTargets;
        juce::SmoothedValue<double> outputDepth;
        std::array<ShaperHistory,2> audioHistory{};
        bool audioConnected=false,antialias=false,shapeEdited=false,bypassed=false;
        Run run;
        ScopeWindow scope;
        std::unique_ptr<PanelTrace> panelTrace;
        std::array<float,quantum> signal{};
        std::unique_ptr<PolaritySignals> polaritySignals;
        std::array<double,quantum> positions{};
        std::array<double,quantum> clockIntervals{};
        std::array<bool,quantum> gateSignal{}, riseSignal{};
    };
    static void resetSample(Node&);
    struct BaseListener final : juce::AudioProcessorParameter::Listener {
        std::atomic<float> value{0};
        std::atomic<bool> editing{false};
        void parameterGestureChanged(int,bool active) override {editing.store(active);}
        void parameterValueChanged(int,float v) override {if(editing.load())value.store(v);}
    };
    struct Target {
        int effect=-1, mod=-1;
        BuiltinBinding binding;
        double physicalBase=0;
        juce::String node,key;
        juce::AudioProcessorParameter* parameter=nullptr;
        double base=0,lastApplied=0,minOffset=0,maxOffset=0;
        bool bypassed=false;
        int steps=0;
        std::vector<Source> sources;
        std::unique_ptr<BaseListener> listener;
        bool hasMeterRange() const { return !bypassed && (minOffset!=0 || maxOffset!=0); }
        double builtinValue(double normalized) const {
            return normalized==base?physicalBase:binding.spec->fromNormalized(normalized);
        }
    };
    struct PanelBinding { juce::Identifier id; size_t target; int mapping; double low,span; };
    juce::Range<double> modulationOffsets(const Source&) const;
    RoutePolarity routePolarity(const juce::var&,int source) const;
    float sourceSample(const Source&,int) const;
    bool sourceGate(const Gate&,int,bool edge) const;
    double targetValue(const Target&, int sample) const;
    static double transferValue(const Node&,double);
    static double shaperPrimitive(const Node&,double);
    static double renderShaper(const Node&,ShaperHistory&,double);
    static double shape(const Node&,double);
    double envelope(Node&,bool gate,bool trigger);
    double randomValue(Node&,bool hit,double interval);
    double renderText(Node&,const ModClock&,int sample);
    void renderTrigger(Node&,const ModClock&,int sample,int offset,bool restart,bool& gate,bool& hit);
    double oscillator(Node&,bool trigger,const ModClock&,int offset,int sample);
    std::vector<Node> nodes;
    std::vector<Target> targets;
    std::vector<PanelBinding> panelBindings;
    std::vector<std::vector<int>> fxTargets;
    void applyBuiltinTargets(int index,int sample);
    void writeBuiltin(Node&,std::string_view key,int element,double value);
    double sampleRate;
};
}
