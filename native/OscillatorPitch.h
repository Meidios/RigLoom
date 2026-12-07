#pragma once

#include <juce_core/juce_core.h>

namespace vstools {
struct OscillatorPitch {
    static constexpr int octaveLimit=4, centLimit=600;
    double octave=0., cents=0., reference=0.;

    explicit OscillatorPitch(double legacySemitones=0.) {
        octave=juce::jlimit(-double(octaveLimit),double(octaveLimit),std::round(legacySemitones/12.));
        cents=juce::jlimit(-double(centLimit),double(centLimit),100.*(legacySemitones-12.*octave));
        reference=semitones();
    }
    double semitones() const {return 12.*octave+cents/100.;}
    double offset() const {return semitones()-reference;}
    bool set(std::string_view key,double value) {
        if(key=="pitchOctave")octave=value;
        else if(key=="pitchCents")cents=value;
        else return false;
        return true;
    }
};

inline bool hasOscillatorPitch(const juce::String& kind) {
    return kind=="osc" || kind=="macroOscillator" || kind=="operatorFm" || kind=="strata" || kind=="loom" || kind=="slide";
}

inline bool isLegacyOscillatorPitch(std::string_view key) {
    return key=="tune" || key=="fineTune" || key=="macroTune" || key=="operatorTune" || key=="strataTune";
}

// The reference is fixed at conversion. Legacy panel targets can still write their
// original ranges, while the new controls add the change from that reference.
inline double oscillatorPitchReference(const juce::var& node,const juce::String& kind) {
    if(node.hasProperty("pitchReference"))return (double)node["pitchReference"];
    if(kind=="osc")return (double)node["tune"]+(double)node["fineTune"]/100.;
    if(kind=="macroOscillator")return (double)node["macroTune"];
    if(kind=="operatorFm")return (double)node["operatorTune"];
    if(kind=="strata")return (double)node["strataTune"];
    return 0.;
}
}
