#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

namespace vstools {
// A host write can synchronously notify the same listener as a plug-in editor gesture.
inline thread_local bool writingHostedParameter=false;
inline void writeHostedParameter(juce::AudioProcessorParameter& parameter,float value){
    const juce::ScopedValueSetter<bool> scope(writingHostedParameter,true);
    parameter.beginChangeGesture();
    parameter.setValueNotifyingHost(value);
    parameter.endChangeGesture();
}
}
