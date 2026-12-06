#pragma once
#include <juce_dsp/juce_dsp.h>
#include <optional>

namespace vstools {
bool isAudioUtility(const juce::String& kind);
int utilityOutputs(const juce::var& definition);
int readOutputPort(const juce::var& field, int count);

class AudioUtility {
public:
    AudioUtility(const juce::var& definition, int block, double rate);
    void process(juce::AudioBuffer<float>& first, int count, juce::AudioBuffer<float>* dry=nullptr);
    void inherit(AudioUtility& previous);
    void setParameter(std::string_view key,int element,double value,const juce::var& definition,double rate);
    juce::String id, kind;
    std::vector<juce::AudioBuffer<float>> extra;
private:
    using Filter = juce::dsp::LinkwitzRileyFilter<float>;
    struct Crossover { Filter split; std::vector<Filter> align; float frequency; };
    std::vector<Crossover> crossovers;
    juce::SmoothedValue<float> gain, secondGain;
    struct StereoProcessor {
        StereoProcessor(const juce::var&,int block,double rate);
        void inherit(StereoProcessor&);
        void process(juce::AudioBuffer<float>&,int count);
        juce::SmoothedValue<float> trim,volume,leftPolarity,rightPolarity,swap,width,pan,bassMix;
        juce::SmoothedValue<float,juce::ValueSmoothingTypes::Multiplicative> cutoff;
        juce::dsp::StateVariableTPTFilter<float> highpass;
    };
    std::optional<StereoProcessor> stereo;
};
}
