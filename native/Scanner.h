#pragma once
#include "GraphActivity.h"

namespace vstools {
class Scanner {
public:
    static constexpr int inputCount = 4;
    struct Reading {
        double position = 0.;
        double manualPosition = 0.;
        std::optional<juce::Range<double>> modulationRange;
        std::array<ScopeWindow, inputCount> traces;
    };

    void setBypassed(bool off){wet.setTargetValue(off?0.f:1.f);}
    Scanner(double rate, int block, double scan, bool inverted, bool bypassed);
    void setScan(double value) { manualScan = value; }
    juce::AudioBuffer<float>& input(int port) { return inputs[(size_t) port]; }
    void clearInputs(int count);
    void process(juce::AudioBuffer<float>& output, int count, const float* cv, double depth, bool observe);
    void inherit(const Scanner& previous);
    void read(Reading&, bool fresh, juce::Range<double> offsets);

private:
    std::array<juce::AudioBuffer<float>, inputCount> inputs;
    std::array<ScopeWindow, inputCount> traces;
    juce::SmoothedValue<float> wet;
    double manualScan, position;
    const double polarity, maximumStep;
    const int scopeWidth;
};
}
