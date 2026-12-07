#pragma once
#include <juce_audio_basics/juce_audio_basics.h>

namespace vstools {
class AltWarper {
public:
    enum Mode { bendPlus, bendMinus, bendBoth, pwm, asymPlus, asymMinus, asymBoth,
                flip, mirror, remap1, remap2, remap3, remap4, quantize, oddEven };
    static constexpr double minWindowMs = 2., maxWindowMs = 32., defaultWindowMs = 10.;
    static constexpr double defaultAmount = .5;
    using Curve = std::array<float, 513>;

    struct Algorithm {
        Mode mode;
        Curve curve;
        bool operator==(const Algorithm&) const;
    };
    struct Reading {
        Algorithm algorithm;
        double amount, windowMs, windowSamples;
        bool bypassed;
    };

    static const juce::StringArray& modeIds();
    static juce::var plot(const Reading&);
    void setBypassed(bool off){bypassed=off;wet.setTargetValue(off?0.:1.);}
    AltWarper(double rate, const Algorithm&, double amount, double windowMs, bool bypassed);
    int latency() const { return delaySamples; }
    double tail() const { return maxWindowMs * .001; }
    void setParameter(std::string_view key, double value);
    void frame(float& left, float& right);
    void reset();
    void inherit(AltWarper& previous);
    Reading reading(bool live) const;

private:
    using Stereo = std::array<float, 2>;
    Stereo tap(double offset) const;
    Stereo render(const Algorithm&, double amount, double window) const;

    const double rate;
    const int delaySamples;
    const Algorithm requested;
    bool bypassed;
    Algorithm current, outgoing;
    bool pending = false;
    juce::SmoothedValue<double> amount, window, wet, transition;
    std::vector<Stereo> history;
    int cursor = 0;
    double phase = 0;
};
}
