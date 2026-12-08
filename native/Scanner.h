#pragma once
#include "GraphActivity.h"

namespace vstools {
class Scanner {
public:
    static constexpr int fourInputs = 4, eightInputs = 8;
    static int inputCountFor(const juce::String& kind) {
        return kind=="scanner8" ? eightInputs : kind=="scanner" ? fourInputs : 0;
    }
    struct Reading {
        double position = 0.;
        double manualPosition = 0.;
        bool modulated = false;
        std::optional<juce::Range<double>> modulationRange;
        std::array<ScopeWindow, eightInputs> traces;
    };

    void setBypassed(bool off){wet.setTargetValue(off?0.f:1.f);}
    Scanner(int channels, double rate, int block, double scan, bool inverted, bool bypassed);
    int channelCount() const { return inputCount; }
    void setScan(double value) { manualScan = value; }
    juce::AudioBuffer<float>& input(int port) { return inputs[(size_t) port]; }
    void clearInputs(int count);
    void process(juce::AudioBuffer<float>& output, int count, const float* cv, double depth, bool observe);
    void inherit(const Scanner& previous);
    void read(Reading&, bool fresh, juce::Range<double> offsets);

private:
    const int inputCount;
    std::array<juce::AudioBuffer<float>, eightInputs> inputs;
    std::array<ScopeWindow, eightInputs> traces;
    juce::SmoothedValue<float> wet;
    double manualScan, position;
    const double polarity, maximumStep;
    const int scopeWidth;
};
}
