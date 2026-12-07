#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace vstools {
class PhaseDispersion {
public:
    static constexpr double minHz=20., maxHz=20000.;
    static constexpr int maxStages=32;
    static constexpr double delayFloorMs=.05, delayCeilingMs=10000.;
    struct Settings {
        double frequency=3000., amount=.5, pinch=.05;
    };
    struct Response {
        double rate, frequency, pinch;
        int stages;
    };
    struct Offsets {
        double frequency=0., amount=0., pinch=0.; // Frequency uses the normalized log range.
    };

    void setBypassed(bool off){wet.setTargetValue(off?0.:1.);}
    PhaseDispersion(double sampleRate, const Settings&, bool bypassed);
    void setParameter(std::string_view key, double value);
    void inherit(const PhaseDispersion&);
    void reset();
    void frame(float& left, float& right);
    void frame(float& left, float& right, const Offsets&);
    Settings targetSettings() const;
    Response response() const;
    static Response response(double sampleRate, const Settings&);
    static double groupDelayMs(const Response&, double hz);
    static double delayHeight(double ms);
    double tail(const Settings& low, const Settings& high) const;
    juce::var plot(const Response&);

private:
    struct Rotation {double reflection=0., transmission=1.;};
    struct Section {std::array<double,2> inner{}, outer{};};
    struct FrequencyGlide {
        enum class Shape { standard, spread };
        double startHz=0., targetHz=0.;
        int frame=0, frontFrames=0, endFrames=0;
        Shape shape=Shape::standard;
        bool running() const {return endFrames>0 && frame<=endFrames;}
        double next();
    };
    struct Cascade {
        Settings base;
        juce::SmoothedValue<double,juce::ValueSmoothingTypes::Multiplicative> frequency;
        juce::SmoothedValue<double> pinch, stages;
        std::array<Section,maxStages> memory{};
        int usedStages=0;
        double coefficientHz=0., coefficientPinch=-1.;
        Rotation inner, outer;
        FrequencyGlide glide;
        void glideFrequency(double rate,double hz,double frontSeconds,double endSeconds,
                            FrequencyGlide::Shape shape=FrequencyGlide::Shape::standard);
        void target(const Response&,bool immediate=false);
        void frame(double& left,double& right,double rate);
    };
    struct FrequencyFade {
        std::array<double,2> outgoingLow{}, incomingLow{};
        std::array<double,3> power{}, averaged{};
        double angle=0., levelRatio=1.;
        void measure(double left, double right, double nextLeft, double nextRight,
                     double lowPassStep, double powerStep, bool warming);
        void mix(double progress, double& left, double& right, double nextLeft, double nextRight) const;
    };
    Response response(const Settings& base,const Offsets&) const;
    void startTransition(const Offsets&);
    void mergeFrequencyRequest(const Offsets&);
    void rememberInput(float left,float right);
    bool feedIncoming(Cascade&,double& left,double& right);

    double rate;
    double fadeLowPassStep, fadePowerStep;
    Settings requested;
    Offsets offsets;
    juce::SmoothedValue<double> wet;
    std::array<Cascade,2> cascades;
    FrequencyFade frequencyFade;
    juce::AudioBuffer<float> inputHistory;
    int historyWrite=0, historyAvailable=0, replayRemaining=0, replayBudget=1;
    int active=0, warmFrames=0, fadeFrames=1, transitionFrame=-1;
    int recentFrequencyFrames, quietFrequencyFrames, frequencyAge;
    bool started=false, changingFrequency=false;
    Response lastPlot{};
    juce::var plotData;
};
}
