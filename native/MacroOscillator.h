#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <string_view>
#include "OscillatorPitch.h"

namespace vstools {
class MacroOscillator {
public:
    enum class PlayMode { gate, strike, drone };
    static constexpr int modelCount=24;
    struct Settings {
        int model=8, rootNote=60;
        PlayMode mode=PlayMode::gate;
        double tune=0., harmonics=.5, timbre=.5, morph=.5, level=1., decay=.5, colour=.5;
        double pitchEnvelope=0., timbreEnvelope=0., morphEnvelope=0., outputDb=-6.;
        OscillatorPitch pitch;
    };
    struct Frame {float out=0.f, aux=0.f;};
    struct Reading {
        int model, note;
        double hz;
        Frame peaks;
        bool active;
    };

    MacroOscillator(double sampleRate,const Settings&);
    ~MacroOscillator();
    static const juce::StringArray& modelNames();
    static const juce::StringArray& modeIds();
    static juce::var status(const Reading&);
    void inherit(MacroOscillator& previous);
    void reset();
    void midi(const juce::MidiMessageMetadata&);
    void setParameter(std::string_view,double);
    void setBaseModel(int);
    Frame frame(bool gate,bool hit,bool triggerPatched,bool levelPatched);
    Reading reading(bool rendered) const;
    int latency() const;
    double tail(double maxDecay,double minColour) const;
    const Settings& parameters() const {return settings;}

private:
    struct Core;
    void resumeNote();
    void releaseChannel(int channel,bool allNotes,bool immediate);
    void renderBlock(bool gate,bool triggerPatched,bool levelPatched);

    Settings settings;
    int baseModel;
    double rate;
    std::unique_ptr<Core> core;
};
}
