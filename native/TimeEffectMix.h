#pragma once
#include <cmath>
#include <juce_core/juce_core.h>

namespace vstools {
enum class TimeEffectMixCurve { linear, equalPower };

template<class Sample>
struct TimeEffectMixGains {
    Sample dry, wet;
};

template<class Sample>
TimeEffectMixGains<Sample> timeEffectMixGains(Sample mix, TimeEffectMixCurve curve) {
    const auto dry = Sample(1) - mix;
    if (curve == TimeEffectMixCurve::linear)
        return {dry, mix};

    const auto quarterTurn = juce::MathConstants<Sample>::halfPi;
    return {std::sin(quarterTurn * dry), std::sin(quarterTurn * mix)};
}
}
