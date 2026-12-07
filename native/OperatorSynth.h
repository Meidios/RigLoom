#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <string_view>
#include "OscillatorPitch.h"

namespace vstools {

class OperatorSynth {
public:
    static constexpr int voiceCount = 16;
    static constexpr int maxBanks = 16;
    static constexpr int programsPerBank = 32;

    struct Settings {
        int bank = 0, voice = 0, rootNote = 60, feedback = 0, muteMask = 0;
        double tune = 0., brightness = 0., triggerVelocity = 1., outputDb = 0.;
        OscillatorPitch pitch;
    };
    struct Frame { float audio = 0.f, vco = 0.f, env = 0.f; };
    struct Reading { int bank, voice, voices; Frame levels; };

    OperatorSynth(double rate, const Settings&, const juce::var& importedBanks, const OperatorSynth* previous);
    ~OperatorSynth();

    static juce::var importSysex(const juce::String& filename, const juce::String& encoded);
    static juce::var catalog();
    juce::var status(const Reading&) const;
    Reading reading(bool rendered) const;

    void reset();
    void inherit(OperatorSynth& previous);
    void setParameter(std::string_view key, double value);
    void midi(const juce::MidiMessageMetadata&);
    Frame frame(bool gate, bool hit, bool renderVco);
    double tail(bool bankMapped, bool voiceMapped) const;

private:
    struct Banks;
    struct Core;
    int bankIndex() const;
    int voiceIndex(int bank) const;
    void noteOn(int channel, int note, int velocity);
    void releaseChannel(int channel, bool allNotes, bool immediate);

    Settings settings;
    juce::var bankDefinitions;
    std::shared_ptr<const Banks> banks;
    double sampleRate;
    std::unique_ptr<Core> core;
};
}
