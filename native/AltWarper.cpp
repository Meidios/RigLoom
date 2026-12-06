#include "AltWarper.h"

namespace vstools {
using namespace juce;

namespace {
constexpr double fadeTime = .005;
constexpr double pi = MathConstants<double>::pi;
struct Read {
    double phase, gain;
};
using Reads = std::array<Read, 2>;

const StringArray modeTitles{"Bend +", "Bend -", "Bend +/-", "PWM", "Asym +", "Asym -",
                             "Asym +/-", "Flip", "Mirror", "Remap 1", "Remap 2", "Remap 3",
                             "Remap 4", "Quantize", "Odd/Even"};

bool isRemap(AltWarper::Mode mode) {
    return mode >= AltWarper::remap1 && mode <= AltWarper::remap4;
}

double smoothstep(double p) {
    const double x = jlimit(0., 1., p);
    return x * x * (3. - 2. * x);
}

double curveAt(const AltWarper::Curve& curve, double phase) {
    const auto last = (int) curve.size() - 1;
    const double x = phase * last;
    const int lo = jmin(last - 1, (int) x);
    return jmap(x - lo, (double) curve[lo], (double) curve[lo + 1]);
}

double mirroredRemap(const AltWarper::Curve& curve, double phase, int sections) {
    const double x = phase * sections;
    const int section = jmin(sections - 1, (int) x);
    const double local = x - section;
    const double y = section % 2 == 0 ? curveAt(curve, local) : 1. - curveAt(curve, 1. - local);
    return (section + y) / sections;
}

Reads reads(const AltWarper::Algorithm& algorithm, double p, double a, double window) {
    using M = AltWarper;
    const double bipolar = 2. * a - 1.;
    const auto one = [](double phase, double gain = 1.) -> Reads { return {{{phase, gain}, {0., 0.}}}; };
    switch (algorithm.mode) {
        case M::bendPlus:  return one(p - .95 * a * std::sin(2. * pi * p) / (2. * pi));
        case M::bendMinus: return one(p + .95 * a * std::sin(2. * pi * p) / (2. * pi));
        case M::bendBoth:  return one(p - .95 * bipolar * std::sin(2. * pi * p) / (2. * pi));
        case M::pwm: {
            const double split = .5 - .45 * a;
            return one(p < split ? .5 * p / split : .5 + .5 * (p - split) / (1. - split));
        }
        case M::asymPlus:  return one(p - .95 * a * p * (1. - p));
        case M::asymMinus: return one(p + .95 * a * p * (1. - p));
        case M::asymBoth:  return one(p - .95 * bipolar * p * (1. - p));
        case M::flip: {
            const double edge = jmax(.015, 2. / window);
            const double split = jmap(a, 1. + edge, -edge);
            return one(p, 1. - 2. * smoothstep(.5 + (p - split) / edge));
        }
        case M::mirror:    return one(jmap(a, p, jmin(p, 1. - p)));
        case M::remap1:    return one(jmap(a, p, curveAt(algorithm.curve, p)));
        case M::remap2:    return one(jmap(a, p, mirroredRemap(algorithm.curve, p, 2)));
        case M::remap3:    return one(jmap(a, p, curveAt(algorithm.curve, .5 - .5 * std::cos(pi * p))));
        case M::remap4:    return one(jmap(a, p, mirroredRemap(algorithm.curve, p, 4)));
        case M::quantize: {
            // Crossfade neighbouring sample-and-hold resolutions at fractional settings.
            const double bits = 10. - 9. * a;
            const int integral = (int) bits, bins = 1 << integral;
            const auto held = [p](int n) { return (double) jmin(n - 1, (int) (p * n)) / n; };
            return {{{held(bins), 1. - (bits - integral)}, {held(2 * bins), bits - integral}}};
        }
        case M::oddEven:
            // Half-cycle sum/difference isolates even/odd harmonics of a periodic input.
            return {{{p, 1. - .5 * std::abs(bipolar)}, {p - .5, .5 * bipolar}}};
    }
    return one(p);
}

bool neutral(AltWarper::Mode mode, double amount) {
    const bool centered = mode == AltWarper::bendBoth || mode == AltWarper::asymBoth || mode == AltWarper::oddEven;
    return amount == (centered ? .5 : 0.);
}

std::array<float, 2> blend(const std::array<float, 2>& a, const std::array<float, 2>& b, double x) {
    const float t = (float) x;
    return {jmap(t, a[0], b[0]), jmap(t, a[1], b[1])};
}
}

const StringArray& AltWarper::modeIds() {
    static const StringArray ids{"bendPlus", "bendMinus", "bendBoth", "pwm", "asymPlus", "asymMinus",
                                 "asymBoth", "flip", "mirror", "remap1", "remap2", "remap3",
                                 "remap4", "quantize", "oddEven"};
    return ids;
}

bool AltWarper::Algorithm::operator==(const Algorithm& other) const {
    return mode == other.mode && (!isRemap(mode) || curve == other.curve);
}

AltWarper::AltWarper(double sampleRate, const Algorithm& algorithm, double initialAmount,
                     double windowMs, bool bypass)
    : rate(sampleRate), delaySamples((int) std::ceil(rate * maxWindowMs * .001) + 2),
      requested(algorithm), bypassed(bypass), current(algorithm), outgoing(algorithm),
      history((size_t) nextPowerOfTwo(2 * delaySamples + 4)) {
    amount.reset(rate, .002);
    window.reset(rate, .025);
    wet.reset(rate, fadeTime);
    transition.reset(rate, fadeTime);
    amount.setCurrentAndTargetValue(initialAmount);
    window.setCurrentAndTargetValue(.001 * rate * windowMs);
    reset();
}

void AltWarper::reset() {
    std::fill(history.begin(), history.end(), Stereo{});
    cursor = 0;
    phase = 0.;
    current = outgoing = requested;
    pending = false;
    amount.setCurrentAndTargetValue(amount.getTargetValue());
    window.setCurrentAndTargetValue(window.getTargetValue());
    wet.setCurrentAndTargetValue(bypassed ? 0. : 1.);
    transition.setCurrentAndTargetValue(1.);
}

void AltWarper::inherit(AltWarper& old) {
    history.swap(old.history);
    cursor = old.cursor;
    phase = old.phase;
    outgoing = old.outgoing;
    current = old.current;
    pending = !(current == requested);
    transition = old.transition;
    const auto newAmount = amount.getTargetValue(), newWindow = window.getTargetValue();
    amount = old.amount;
    window = old.window;
    wet = old.wet;
    amount.setTargetValue(newAmount);
    window.setTargetValue(newWindow);
    wet.setTargetValue(bypassed ? 0. : 1.);
}

void AltWarper::setParameter(std::string_view key, double value) {
    if (key == "warpAmount") amount.setTargetValue(value);
    if (key == "windowMs") window.setTargetValue(.001 * rate * value);
}

AltWarper::Stereo AltWarper::tap(double offset) const {
    const int whole = (int) std::floor(offset);
    const int mask = (int) history.size() - 1;
    const int at = (cursor - delaySamples + whole) & mask;
    return blend(history[at], history[(at + 1) & mask], offset - whole);
}

AltWarper::Stereo AltWarper::render(const Algorithm& algorithm, double a, double period) const {
    const auto read = [&](double p) {
        Stereo result{};
        for (const auto& [position, gain] : reads(algorithm, p, a, period)) {
            if (gain == 0.) continue;
            const auto value = tap((position - p) * period);
            result[0] += (float) gain * value[0];
            result[1] += (float) gain * value[1];
        }
        return result;
    };
    // Crossfade the two neighbouring windows through the phase wrap.
    if (algorithm.mode != oddEven) {
        constexpr double overlap = .06;
        if (phase < overlap) {
            return blend(read(1.), read(phase), smoothstep(.5 + .5 * phase / overlap));
        }
        if (phase > 1. - overlap) {
            return blend(read(0.), read(phase), smoothstep(.5 + .5 * (1. - phase) / overlap));
        }
    }
    return read(phase);
}

void AltWarper::frame(float& left, float& right) {
    history[cursor] = {left, right};
    const auto dry = history[(cursor - delaySamples) & ((int) history.size() - 1)];
    if (pending && !transition.isSmoothing()) {
        pending = false;
        outgoing = current;
        current = requested;
        transition.setCurrentAndTargetValue(0.);
        transition.setTargetValue(1.);
    }
    const double a = amount.getNextValue(), period = window.getNextValue();
    const double mix = wet.getNextValue(), change = transition.getNextValue();
    Stereo result = dry;
    if (mix > 0.) {
        const auto process = [&](const Algorithm& algorithm) { return neutral(algorithm.mode, a) ? dry : render(algorithm, a, period); };
        auto effected = process(current);
        if (change < 1.) effected = blend(process(outgoing), effected, smoothstep(change));
        result = mix == 1. ? effected : blend(dry, effected, smoothstep(mix));
    }
    left = result[0];
    right = result[1];
    cursor = (cursor + 1) & ((int) history.size() - 1);
    phase += 1. / period;
    if (phase >= 1.) phase -= 1.;
}

AltWarper::Reading AltWarper::reading(bool live) const {
    const double period = live ? window.getCurrentValue() : window.getTargetValue();
    const double strength = live ? amount.getCurrentValue() : amount.getTargetValue();
    return {requested, strength, period * 1000. / rate, period, bypassed};
}

var AltWarper::plot(const Reading& status) {
    constexpr int segments = 96;
    const auto sample = [](double p) {
        return .65 * std::sin(2. * pi * p) + .22 * std::sin(4. * pi * p + .6) + .10 * std::sin(6. * pi * p);
    };
    Array<var> input, output;
    input.ensureStorageAllocated(segments + 1);
    output.ensureStorageAllocated(segments + 1);
    for (int i = 0; i <= segments; ++i) {
        const double p = (double) i / segments, source = sample(p);
        double value = source;
        if (!status.bypassed && !neutral(status.algorithm.mode, status.amount)) {
            value = 0.;
            for (const auto& [position, gain] : reads(status.algorithm, p, status.amount, status.windowSamples))
                value += gain * sample(position);
        }
        input.add(source);
        output.add(value);
    }
    DynamicObject::Ptr result = new DynamicObject();
    result->setProperty("input", input);
    result->setProperty("output", output);
    result->setProperty("mode", modeTitles[status.algorithm.mode]);
    result->setProperty("amount", status.amount);
    result->setProperty("windowMs", status.windowMs);
    return var(result.get());
}
}
