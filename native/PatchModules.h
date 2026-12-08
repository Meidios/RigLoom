#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_graphics/juce_graphics.h>
#include <array>
#include <map>
#include <string_view>

namespace vstools {

struct ModClock;
enum class PatchModuleKind {
    band, crystal, loom, cistern, slide, trace, wake, strata, arpeggiator,
    clouds, typhoon, mesoTyphoon, ametista, spectralCompressor,
    ott, fet76, opto2a, gBus, el8, eqp1a, limiter, typhoonUnified
};

inline bool isTexturePendulum(PatchModuleKind kind,int mode) {
    return (kind==PatchModuleKind::mesoTyphoon && mode==7) || (kind==PatchModuleKind::typhoonUnified && mode==9);
}

struct PatchModuleType {
    PatchModuleKind kind;
    const char* id;
    const char* name;
    std::initializer_list<const char*> audio, values, gates, triggers;
    bool instrument = false;
    // Additional audio inputs feed individual source channels. Port zero is the stereo bus.
    std::initializer_list<const char*> monoInputs;
    // Port zero carries all MIDI channels. A numbered port selects that channel.
    std::initializer_list<const char*> midiOutputs;
    bool midiEffect = false;
    bool stereoSidechain = false;
    bool midiInput = false;
    int audioInputCount() const { return 1 + (int)monoInputs.size() + (stereoSidechain ? 1 : 0); }
};

const PatchModuleType* patchModuleType(const juce::String& id);
juce::var patchModuleCatalog();

struct ModuleInput {
    float left = 0, right = 0;
    uint16_t gates = 0, hits = 0, connected = 0;
    double bpm = 120;
    bool playing = true;
    float sideLeft = 0, sideRight = 0;
    bool hasSidechain = false, bypassed = false;
    bool high(int port) const { return (gates & (1u << port)) != 0; }
    bool hit(int port) const { return (hits & (1u << port)) != 0; }
    bool patched(int port) const { return (connected & (1u << port)) != 0; }
};

struct ModuleFrame {
    struct Stereo { float left = 0, right = 0; };
    std::array<Stereo, 9> audio{};
    std::array<float, 12> values{};
    uint16_t gates = 0, hits = 0;
};

struct ModuleReading {
    std::array<float, 784> data{};
    int count = 0, mode = 0;
    float position = 0, level = 0;
    juce::var asVar() const;
};

class PatchModule {
public:
    virtual ~PatchModule() = default;
    virtual ModuleFrame frame(const ModuleInput&) = 0;
    virtual ModuleReading reading() const = 0;
    virtual void inherit(PatchModule&) {}
    virtual void reset() = 0;
    virtual void midi(const juce::MidiMessageMetadata&) {}
    virtual void writeMidi(const ModuleFrame&, juce::MidiBuffer&, int, bool) {}
    virtual void processMidiSample(juce::MidiBufferIterator&, juce::MidiBufferIterator, juce::MidiBuffer&,
                                   int, const ModClock&, bool, bool) {}
    virtual void strike(int, float) {}
    virtual bool draw(int, juce::Point<float>, juce::Point<float>, float) { return false; }
    virtual void connectParameter(std::string_view) {}
    virtual bool bipolar(int) const { return false; }
    virtual double tail() const { return 0.; }
    virtual int latency() const { return 0; }
    virtual bool autonomous() const { return false; }
    virtual void save(juce::var&) const {}
    virtual void commitContent(juce::var&) {}
    void set(std::string_view key, double value);
    const PatchModuleType& type;
protected:
    PatchModule(PatchModuleKind, double rate, const juce::var&);
    const double sampleRate;
    const double& parameter(std::string_view) const;
private:
    std::map<std::string_view, double, std::less<>> parameters;
};

std::unique_ptr<PatchModule> makePatchModule(const PatchModuleType&, double, const juce::var&,
                                            const PatchModule* previous = nullptr);
juce::var importStrataWave(const juce::String& name, const juce::String& data, int frameSize, bool square);
inline juce::String gateSourceId(const juce::var& edge) {
    return (edge.isObject()?edge["from"]:edge).toString();
}
}
