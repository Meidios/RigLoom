#include "Scanner.h"

namespace vstools {
using namespace juce;

namespace {
constexpr double transitionSeconds = .005;
}

Scanner::Scanner(int channels, double rate, int block, double scan, bool inverted, bool bypassed)
    : inputCount(channels), manualScan(scan), position(scan), polarity(inverted ? -1. : 1.),
      maximumStep(1. / jmax(1., transitionSeconds * rate)), scopeWidth(jmax(1, roundToInt(.001 * rate))) {
    for (int i=0;i<inputCount;++i) inputs[i].setSize(2,block);
    wet.reset(rate, transitionSeconds);
    wet.setCurrentAndTargetValue(bypassed ? 0.f : 1.f);
}

void Scanner::clearInputs(int count) {
    for (int i=0;i<inputCount;++i) inputs[i].clear(0,count);
}

void Scanner::process(AudioBuffer<float>& output, int count, const float* cv, double depth, bool observe) {
    std::array<const float*, eightInputs> left, right;
    for (int port = 0; port < inputCount; ++port) {
        left[port] = inputs[port].getReadPointer(0);
        right[port] = inputs[port].getReadPointer(1);
        if (observe) traces[port].collect(left[port], count, scopeWidth, right[port]);
    }
    auto* outL = output.getWritePointer(0);
    auto* outR = output.getWritePointer(1);
    const double modulationGain = polarity * depth;
    for (int frame = 0; frame < count; ++frame) {
        const double shift = cv && std::isfinite(cv[frame]) ? modulationGain * cv[frame] : 0.;
        const double target = jlimit(0., 1., manualScan + shift);
        position += jlimit(-maximumStep, maximumStep, target - position);

        // Only neighbouring channels overlap. Complementary smoothstep weights
        // give a flat slope at each channel position and preserve a shared signal.
        const double channel = position * (inputCount - 1);
        const int lower = jmin(inputCount - 2, (int) channel);
        const double t = channel - lower;
        const float upperGain = (float) (t * t * (3. - 2. * t));
        const float blend = wet.getNextValue();
        const float a = (1.f - upperGain) * blend, b = upperGain * blend, dry = 1.f - blend;
        outL[frame] = a * left[lower][frame] + b * left[lower + 1][frame] + dry * left[0][frame];
        outR[frame] = a * right[lower][frame] + b * right[lower + 1][frame] + dry * right[0][frame];
    }
}

void Scanner::inherit(const Scanner& previous) {
    position = previous.position;
    const auto target = wet.getTargetValue();
    wet = previous.wet;
    wet.setTargetValue(target);
    traces = previous.traces;
}

void Scanner::read(Reading& result, bool fresh, Range<double> offsets) {
    result.position = position;
    result.manualPosition = manualScan;
    result.modulationRange.reset();
    if (offsets.getStart() != 0. || offsets.getEnd() != 0.) {
        const auto endpoint = [&](double offset) { return jlimit(0., 1., manualScan + polarity * offset); };
        result.modulationRange = Range<double>::between(endpoint(offsets.getStart()), endpoint(offsets.getEnd()));
    }
    for (int port = 0; port < inputCount; ++port) {
        if (fresh) result.traces[port] = traces[port];
        else traces[port].partial = 0;
        traces[port].consumed();
    }
}
}
