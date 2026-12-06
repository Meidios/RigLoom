#pragma once
#include <juce_dsp/juce_dsp.h>

namespace vstools {
class MultimodeFilter {
public:
    enum Style { ladder, ms20, ripples };
    enum Mode { lp, bp, hp, ap, notch };
    static int legacySlope(Style s,Mode m) { return (s==ladder && m!=notch) || (s==ripples && m==lp) ? 24 : 12; }
    struct Response {
        Style style; Mode mode; int slope;
        double rate, cutoff, resonance, gainDb;
    };
    MultimodeFilter(Style, Mode, double rate, double cutoff, double resonance,int slope=0,double gainDb=0);
    ~MultimodeFilter();
    void inherit(MultimodeFilter&);
    void setCutoff(double);
    void setResonance(double);
    void setGain(double);
    void prepareModeSelection();
    void setMode(Mode);
    Response response() const;
    juce::var plot(const Response&); // UI thread, after taking a parameter snapshot under the audio lock
    void frame(float& left, float& right);
private:
    struct Core;
    Core& destination() { return queued ? *pending : *active; }
    std::unique_ptr<Core> active, previous, pending;
    std::array<std::unique_ptr<Core>,5> modeCores;
    int requestedMode=-1;
    int fadeLength, remaining=0;
    bool queued=false;
    juce::SmoothedValue<double> inputGain;
    double gainDb;
    Response lastPlot{};
    juce::var plotData;
};
}
