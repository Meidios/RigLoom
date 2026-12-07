#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <string_view>
#include "OscillatorPitch.h"

namespace vstools {
class AnalogOscillator {
public:
    enum Wave { triSaw, saw, pulse, triangle, waveCount };
    static constexpr double defaultPulseWidth=.42;
    struct Settings {
        Wave wave=triSaw;
        double coarseSemitones=0., fineCents=0., detune=4., sub=.22, warmth=.65, outputDb=-6.;
        double pulseWidth=defaultPulseWidth;
        OscillatorPitch pitch;
    };
    static constexpr double releaseSeconds=.032;
    static const juce::StringArray& waveIds();
    AnalogOscillator(double sampleRate,const Settings&);
    void inherit(const AnalogOscillator&);
    void setParameter(std::string_view,double);
    void reset();
    void midi(const juce::MidiMessageMetadata&);
    float frame();
    struct Reading { Wave wave; double warmth,sub,pulseWidth,hz; int note; };
    Reading reading(bool rendered) const;
    juce::var plot(const Reading&) const;
private:
    struct Tables;
    struct Key { uint64_t order=0; float velocity=0; bool down=false; };
    struct Runtime {
        std::array<Key,16*128> keys{};
        std::array<bool,16> pedal{};
        std::array<double,16> bend{};
        uint64_t order=0;
        int active=-1, pitchKey=69;
        double phase=0., secondPhase=0., subPhase=0.;
        juce::ADSR envelope;
        juce::SmoothedValue<double> step, secondStep, secondMix, sub, warmth, pulseWidth, gain, velocity;
        std::array<juce::SmoothedValue<double>,waveCount> waves;
    };
    void updatePitch();
    void updateTargets();
    void selectKey(int);
    void resumeHeldKey();
    void releaseChannel(int channel,bool clearAll,bool immediate);
    double rate;
    Settings settings;
    Runtime run;
    const Tables& tables;
    mutable Reading plotted{};
    mutable juce::var cachedPlot;
};
}
