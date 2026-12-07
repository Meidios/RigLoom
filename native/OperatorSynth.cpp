#include "OperatorSynth.h"
#include "Chain.h"
#include "plaits/resources.h"
#include <mutex>
#include "synth.h"
#include "controllers.h"
#include "dx7note.h"
#include "exp2.h"
#include "freqlut.h"
#include "lfo.h"
#include "patch.h"
#include "sin.h"

namespace vstools {
namespace {
constexpr int packedSize = 128;
constexpr int voiceSize = 155;
constexpr int factoryCount = 3;
constexpr int customBankLimit = OperatorSynth::maxBanks - factoryCount;
constexpr int bankSize = packedSize * OperatorSynth::programsPerBank;
constexpr int maxSysexBytes = customBankLimit * (bankSize + 8);
constexpr int blockSize = N;
constexpr int plotSize = 64;
constexpr float q24 = 16777216.f;

struct Program {
    std::array<char, voiceSize + 1> data{};
    String name;
    std::array<float, plotSize> envelope{};
    double releaseSeconds = 0.;
};

Program makeProgram(const char* bytes) {
    Program voice;
    std::copy_n(bytes, voiceSize, voice.data.begin());
    auto& data = voice.data;
    auto limit = [&](int field, int maximum) { data[field] = (char) jlimit(0, maximum, (int) data[field]); };
    for (int op = 0; op < 6; ++op) {
        const int base = 21 * op;
        constexpr int maximum[] {99,99,99,99,99,99,99,99,99,99,99,3,3,7,3,7,99,1,31,99,14};
        for (int field = 0; field < 21; ++field) limit(base + field, maximum[field]);
    }
    for (int field = 126; field < 134; ++field) limit(field, 99);
    constexpr int maximum[] {31,7,1,99,99,99,99,1,5,7,48};
    for (int field = 0; field < 11; ++field) limit(134 + field, maximum[field]);
    for (int i = 145; i < voiceSize; ++i) {
        if (data[i] < 32 || data[i] > 126) data[i] = ' ';
    }
    data[155] = 0x3f;
    voice.name = String::fromUTF8(data.data() + 145, 10).trim();

    const int mask = fmCoreCarrierMask(data[134]);
    for (int op = 0; op < 6; ++op) {
        const auto* fields = data.data() + 21 * op;
        if ((mask & (1 << op)) == 0 || fields[16] == 0) continue;
        const int releaseLevel = Env::scaleoutlevel(fields[7]) / 2;
        int distance = 0;
        for (int i = 4; i < 8; ++i)
            distance = jmax(distance, std::abs(Env::scaleoutlevel(fields[i]) / 2 - releaseLevel));
        const int qRate = (fields[3] * 41) >> 6;
        const auto increment = (4 + (qRate & 3)) << (2 + LG_N + (qRate >> 2));
        // Note scaling only increases the rate. Bound the release at the slowest key.
        const double seconds = blockSize * (1. + (distance * 4194304.) / increment) / 44100.;
        voice.releaseSeconds = jmax(voice.releaseSeconds, seconds);
    }

    Dx7Note preview{};
    preview.setSampleRate(44100.);
    preview.init(data.data(), 60, 100);
    auto envelope = preview.carrierEnv();
    constexpr int steps = (2 * 44100) / blockSize;
    float peak = 0.f;
    for (int step = 0; step < steps; ++step) {
        if (step == steps / 2) envelope.keydown(false);
        const float level = std::exp2(envelope.getsample() / q24 - 14.f);
        auto& point = voice.envelope[step * plotSize / steps];
        point = jmax(point, level);
        peak = jmax(peak, level);
    }
    if (peak > 0.f) for (auto& point : voice.envelope) point /= peak;
    return voice;
}

struct Bank {
    String name;
    std::vector<Program> voices;
};

const std::array<Bank, factoryCount>& factoryBanks() {
    static const auto banks = [] {
        std::array<Bank, factoryCount> result;
        const uint8_t* data[]{plaits::syx_bank_0, plaits::syx_bank_1, plaits::syx_bank_2};
        for (int bank = 0; bank < factoryCount; ++bank) {
            result[bank].name = "Plaits FM " + StringArray{"I", "II", "III"}[bank];
            auto& voices = result[bank].voices;
            voices.reserve(OperatorSynth::programsPerBank);
            for (int i = 0; i < OperatorSynth::programsPerBank; ++i) {
                std::array<char, voiceSize + 1> unpacked;
                UnpackPatch(reinterpret_cast<const char*>(data[bank] + i * packedSize), unpacked.data());
                voices.push_back(makeProgram(unpacked.data()));
            }
        }
        return result;
    }();
    return banks;
}

void validateData(const uint8_t* data, int size) {
    require(std::all_of(data, data + size, [](uint8_t n) { return n < 128; }), "Invalid DX7 data byte.");
}

var sysexBank(const uint8_t* data, int size, const String& name) {
    validateData(data, size);
    MemoryOutputStream bytes;
    if (size == voiceSize) {
        const auto program = makeProgram(reinterpret_cast<const char*>(data));
        bytes.write(program.data.data(), voiceSize);
    } else {
        for (int offset = 0; offset < size; offset += packedSize) {
            std::array<char, voiceSize + 1> unpacked;
            UnpackPatch(reinterpret_cast<const char*>(data + offset), unpacked.data());
            const auto program = makeProgram(unpacked.data());
            bytes.write(program.data.data(), voiceSize);
        }
    }
    return object({{"name", name}, {"data", Base64::toBase64(bytes.getData(), bytes.getDataSize())}});
}
}

struct OperatorSynth::Banks {
    explicit Banks(const var& definitions) {
        if (definitions.isVoid()) return;
        require(definitions.isArray() && definitions.size() <= customBankLimit, "Too many Operator banks.");
        for (const auto& entry : *definitions.getArray()) {
            const auto name = entry["name"].toString();
            const auto data = entry["data"].toString();
            require(entry["name"].isString() && name.isNotEmpty() && name.length() <= 120
                && entry["data"].isString()
                && (data.length() == 4 * ((voiceSize + 2) / 3)
                    || data.length() == 4 * ((voiceSize * programsPerBank + 2) / 3)), "Invalid Operator bank.");
            MemoryOutputStream decoded;
            require(Base64::convertFromBase64(decoded, data), "Invalid Operator bank data.");
            const auto size = (int) decoded.getDataSize();
            require(size == voiceSize || size == voiceSize * programsPerBank, "Invalid Operator bank size.");
            const auto* bytes = static_cast<const uint8_t*>(decoded.getData());
            validateData(bytes, size);
            Bank bank{name};
            for (int i = 0; i < size; i += voiceSize)
                bank.voices.push_back(makeProgram(reinterpret_cast<const char*>(bytes + i)));
            imported.push_back(std::move(bank));
        }
    }

    int size() const { return factoryCount + (int) imported.size(); }
    const Bank& at(int i) const { return i < factoryCount ? factoryBanks()[i] : imported[i - factoryCount]; }
    std::vector<Bank> imported;
};

struct OperatorSynth::Core {
    struct Voice {
        Dx7Note note{}, raw{};
        Lfo lfo{};
        std::array<int32_t, blockSize> audio{}, vco{};
        uint64_t age = 0;
        int channel = -1, key = 60, velocity = 100, cursor = blockSize;
        int program = -1, rawProgram = -1, transpose = 0, rawTranspose = 0;
        float rawGain = 0.f, lastAudio = 0.f, lastRaw = 0.f, fromAudio = 0.f, fromRaw = 0.f;
        bool down = false, keyed = false, sounding = false, finishing = false, fadeIn = false;

        void release() {
            if (keyed) note.keyup();
            keyed = false;
        }
    };

    explicit Core(double rate)
        : attack(1.f - (float)std::exp(-1. / (.004 * rate))),
          release(1.f - (float)std::exp(-1. / (.060 * rate))),
          dcPole((float)std::exp(-MathConstants<double>::twoPi * 8. / rate)),
          peakDecay((float)std::exp(-1. / (.100 * rate))),
          rawStep(1.f / (float) jmax(1., .004 * rate)) {
        static std::once_flag tables;
        std::call_once(tables, [] { Sin::init(); Exp2::init(); });
        frequency.init(rate);
        level.reset(rate, .004);
    }

    void reset(float gain) {
        voices = {};
        pedals.fill(false);
        bends.fill(0.);
        dcInput = {}; dcOutput = {}; peaks = {};
        triggerBlocked |= triggerHigh;
        last = -1; age = 0; playing = 0; envelope = 0.f; triggerHigh = false;
        level.setCurrentAndTargetValue(gain);
    }

    float dcBlock(int channel, float input) {
        auto& y = dcOutput[channel];
        y = input - dcInput[channel] + dcPole * y;
        dcInput[channel] = input;
        return y;
    }

    Freqlut frequency;
    std::array<Voice, voiceCount> voices{};
    std::array<bool, 16> pedals{};
    std::array<double, 16> bends{};
    std::array<float, 2> dcInput{}, dcOutput{};
    uint64_t age = 0;
    int last = -1, playing = 0;
    bool triggerHigh = false, triggerBlocked = false;
    float envelope = 0.f;
    const float attack, release, dcPole, peakDecay, rawStep;
    Frame peaks;
    SmoothedValue<float> level;
};

var OperatorSynth::importSysex(const String& filename, const String& encoded) {
    require(encoded.isNotEmpty() && encoded.length() <= 4 * ((maxSysexBytes + 2) / 3), "Choose a DX7 .syx file.");
    MemoryOutputStream bytes;
    require(Base64::convertFromBase64(bytes, encoded), "Could not read the DX7 bank.");
    const auto size = (int) bytes.getDataSize();
    require(size > 0 && size <= maxSysexBytes, "Invalid DX7 bank size.");
    const auto* data = static_cast<const uint8_t*>(bytes.getData());
    const auto name = (filename.endsWithIgnoreCase(".syx") ? filename.dropLastCharacters(4) : filename).trim().substring(0, 112);
    require(name.isNotEmpty(), "The bank needs a filename.");
    Array<var> result;
    if (size == bankSize && data[0] != 0xf0) {
        result.add(sysexBank(data, bankSize, name));
        return result;
    }
    for (int offset = 0; offset < size;) {
        const auto* frame = data + offset;
        require(result.size() < customBankLimit && size - offset >= 8 && frame[0] == 0xf0
            && frame[1] == 0x43 && frame[2] < 16 && frame[4] < 128 && frame[5] < 128, "Invalid Yamaha DX7 SysEx header.");
        const int length = (frame[4] << 7) | frame[5];
        require(((frame[3] == 0x09 && length == bankSize) || (frame[3] == 0 && length == voiceSize))
            && size - offset >= length + 8 && frame[length + 7] == 0xf7, "Invalid DX7 SysEx message length.");
        int sum = 0;
        for (int i = 0; i < length; ++i) sum += frame[6 + i];
        require(frame[length + 6] == ((-sum) & 127), "DX7 SysEx checksum does not match.");
        const bool singleMessage = offset == 0 && length + 8 == size;
        const auto label = singleMessage ? name : name + " " + String(result.size() + 1);
        result.add(sysexBank(frame + 6, length, label));
        offset += length + 8;
    }
    return result;
}

var OperatorSynth::catalog() {
    static const auto catalog = [] {
        Array<var> factory, algorithms;
        for (const auto& bank : factoryBanks()) {
            Array<var> names;
            for (const auto& voice : bank.voices) names.add(voice.name);
            factory.add(object({{"name", bank.name}, {"voices", names}}));
        }
        for (int algorithm = 0; algorithm < 32; ++algorithm) {
            Array<var> flags;
            for (int op = 0; op < 6; ++op) flags.add(fmCoreOperatorFlags(algorithm, op));
            algorithms.add(flags);
        }
        return object({{"factory", factory}, {"algorithms", algorithms}, {"customBankLimit", customBankLimit}, {"maxSysexBytes", maxSysexBytes}});
    }();
    return catalog;
}

OperatorSynth::OperatorSynth(double rate, const Settings& initial, const var& imported, const OperatorSynth* previous)
    : settings(initial), bankDefinitions(imported),
      banks(previous && JSON::toString(imported) == JSON::toString(previous->bankDefinitions)
                ? previous->banks : std::make_shared<Banks>(imported)),
      sampleRate(rate), core(std::make_unique<Core>(rate)) {
    factoryBanks();
    reset();
}

OperatorSynth::~OperatorSynth() = default;

int OperatorSynth::bankIndex() const { return jlimit(0, banks->size() - 1, settings.bank); }
int OperatorSynth::voiceIndex(int bank) const { return jlimit(0, (int) banks->at(bank).voices.size() - 1, settings.voice); }

void OperatorSynth::reset() { core->reset(Decibels::decibelsToGain((float) settings.outputDb, -60.f)); }

void OperatorSynth::inherit(OperatorSynth& previous) {
    core.swap(previous.core);
    if (banks != previous.banks)
        for (auto& v : core->voices) v.program = v.rawProgram = -1;
    core->level.setTargetValue(Decibels::decibelsToGain((float) settings.outputDb, -60.f));
}

void OperatorSynth::setParameter(std::string_view key, double value) {
    if (key == "operatorBank") settings.bank = (int) value;
    else if (key == "operatorVoice") settings.voice = (int) value;
    else if (key == "operatorTune") settings.tune = value;
    else if (key == "brightness") settings.brightness = value;
    else if (key == "feedbackOffset") settings.feedback = (int) value;
    else if (key == "rootNote") settings.rootNote = (int) value;
    else if (key == "triggerVelocity") settings.triggerVelocity = value;
    else if (key == "outputDb") {
        settings.outputDb = value;
        core->level.setTargetValue(Decibels::decibelsToGain((float)value, -60.f));
    } else settings.pitch.set(key,value);
}

void OperatorSynth::noteOn(int channel, int note, int velocity) {
    auto& state = *core;
    auto same = std::find_if(state.voices.begin(), state.voices.end(), [&](const auto& voice) {
        return voice.age && voice.channel == channel && (channel < 0 || voice.key == note);
    });
    auto chosen = same;
    if (chosen == state.voices.end()) {
        const auto rank = [](const auto& v) { return std::make_tuple(v.keyed, v.sounding, v.age); };
        chosen = std::min_element(state.voices.begin(), state.voices.end(),
            [&](const auto& a, const auto& b) { return rank(a) < rank(b); });
    }
    auto& v = *chosen;
    const int bank = bankIndex(), voice = voiceIndex(bank);
    const auto& patch = banks->at(bank).voices[voice].data;
    v.fromAudio = v.lastAudio; v.fromRaw = v.lastRaw; v.fadeIn = true;
    v.note.setSampleRate(sampleRate);
    v.note.init(patch.data(), note, velocity, v.sounding && chosen == same);
    v.program = bank * programsPerBank + voice;
    v.transpose = patch[144] - 24;
    v.rawProgram = -1;
    v.lfo.init(sampleRate);
    v.lfo.reset(patch.data() + 137);
    v.lfo.keydown();
    v.channel = channel; v.key = note; v.velocity = velocity;
    v.cursor = blockSize; v.age = ++state.age;
    v.down = v.keyed = v.sounding = true;
    v.finishing = false;
    state.last = (int) (chosen - state.voices.begin());
}

void OperatorSynth::releaseChannel(int channel, bool allNotes, bool immediate) {
    for (auto& voice : core->voices) {
        if (voice.channel != channel || voice.age == 0) continue;
        if (immediate) {
            if (core->last >= 0 && &voice == &core->voices[core->last]) core->last = -1;
            voice = {};
        } else {
            if (allNotes) voice.down = false;
            if (!voice.down && !core->pedals[channel]) voice.release();
        }
    }
}

void OperatorSynth::midi(const MidiMessageMetadata& event) {
    if (event.numBytes != 3) return;
    const auto* data = event.data;
    const int type = data[0] & 0xf0, channel = data[0] & 15;
    const int a = data[1] & 127, b = data[2] & 127;
    if (type == 0x90 && b) noteOn(channel, a, b);
    else if (type == 0x80 || type == 0x90) {
        for (auto& voice : core->voices) if (voice.age && voice.channel == channel && voice.key == a) {
            voice.down = false;
            if (!core->pedals[channel]) voice.release();
        }
    } else if (type == 0xe0) {
        const int bend = ((b << 7) | a) - 8192;
        core->bends[channel] = 2. * bend / (bend < 0 ? 8192. : 8191.);
    } else if (type == 0xb0) {
        if (a == 64) {
            core->pedals[channel] = b >= 64;
            if (b < 64) releaseChannel(channel, false, false);
        } else if (a == 120 || a == 123) releaseChannel(channel, true, a == 120);
        else if (a == 121) {
            core->pedals[channel] = false; core->bends[channel] = 0.;
            releaseChannel(channel, false, false);
        }
    }
}

OperatorSynth::Frame OperatorSynth::frame(bool gate, bool hit, bool renderVco) {
    auto& state = *core;
    if (!gate) state.triggerBlocked = false;
    if (!state.triggerBlocked && (hit || (gate && !state.triggerHigh)))
        noteOn(-1, settings.rootNote, jlimit(1, 127, roundToInt(settings.triggerVelocity * 127.)));
    if (!gate && !hit) for (auto& v : state.voices) if (v.channel < 0 && v.keyed) v.release();
    state.triggerHigh = gate;

    const int bank = bankIndex(), program = voiceIndex(bank), selection = bank * programsPerBank + program;
    const auto& patch = banks->at(bank).voices[program].data;
    const bool anyKeyed = std::any_of(state.voices.begin(), state.voices.end(), [](const auto& v) { return v.keyed; });
    Frame result;
    state.playing = 0;
    for (int i = 0; i < voiceCount; ++i) {
        auto& v = state.voices[i];
        if (!v.age) continue;
        const bool rawWanted = renderVco && (v.keyed || (!anyKeyed && i == state.last));
        if (v.cursor == blockSize) {
            if (v.finishing) { v.sounding = false; v.finishing = false; }
            if (!v.sounding && !rawWanted && v.rawGain == 0.f) continue;
            v.audio.fill(0); v.vco.fill(0); v.cursor = 0;
            if (v.keyed && v.program != selection) {
                v.note.init(patch.data(), v.key, v.velocity, true);
                v.program = selection; v.transpose = patch[144] - 24;
                v.lfo.reset(patch.data() + 137); v.lfo.keydown();
            }
            Controllers controls;
            controls.feedbackOffset = settings.feedback;
            controls.brightness = (float) settings.brightness;
            for (int op = 0; op < 6; ++op) controls.opEnabled[op] = (settings.muteMask & (1 << op)) == 0;
            const auto lfo = v.lfo.getsample(), delay = v.lfo.getdelay();
            const auto bend = v.channel < 0 ? settings.rootNote - v.key : state.bends[v.channel];
            const auto pitchOffset = [&](int transpose) {
                return roundToInt((settings.tune + settings.pitch.offset() + bend + transpose) * q24 / 12.);
            };
            if (v.sounding) {
                v.note.setPitchOffset(pitchOffset(v.transpose));
                v.note.compute(v.audio.data(), lfo, delay, &controls, state.frequency);
                v.finishing = !v.keyed && v.note.released();
            }
            if (rawWanted || v.rawGain > 0.f) {
                if (v.rawProgram != selection) {
                    v.raw.setSampleRate(sampleRate);
                    v.raw.init(patch.data(), v.key, 127, v.rawProgram >= 0);
                    v.rawProgram = selection; v.rawTranspose = patch[144] - 24;
                }
                v.raw.setPitchOffset(pitchOffset(v.rawTranspose));
                v.raw.compute(v.vco.data(), lfo, delay, &controls, state.frequency, true);
            }
        }
        const float phase = (v.cursor + 1.f) / blockSize;
        v.rawGain = jlimit(0.f, 1.f, v.rawGain + (rawWanted ? state.rawStep : -state.rawStep));
        float audio = v.audio[v.cursor] / q24;
        float raw = v.vco[v.cursor++] / q24 * v.rawGain;
        if (v.finishing) audio *= 1.f - phase;
        if (v.fadeIn) {
            audio = v.fromAudio + phase * (audio - v.fromAudio);
            raw = v.fromRaw + phase * (raw - v.fromRaw);
            if (v.cursor == blockSize) v.fadeIn = false;
        }
        v.lastAudio = audio; v.lastRaw = raw;
        result.audio += audio; result.vco += raw;
        if (v.sounding) ++state.playing;
    }

    const auto gain = state.level.getNextValue();
    result.audio = std::tanh(state.dcBlock(0, result.audio) * (1.7f / 16.f) * gain);
    result.vco = jlimit(-1.f, 1.f, state.dcBlock(1, result.vco) * gain);
    const float rectified = 2.f * std::abs(result.audio);
    state.envelope += (rectified - state.envelope) * (rectified > state.envelope ? state.attack : state.release);
    result.env = jlimit(0.f, 1.f, state.envelope);
    state.peaks = {jmax(std::abs(result.audio), state.peaks.audio * state.peakDecay),
                   jmax(std::abs(result.vco), state.peaks.vco * state.peakDecay), result.env};
    return result;
}

OperatorSynth::Reading OperatorSynth::reading(bool rendered) const {
    const int bank = bankIndex();
    return {bank, voiceIndex(bank), rendered ? core->playing : 0, rendered ? core->peaks : Frame{}};
}

var OperatorSynth::status(const Reading& r) const {
    const auto& program = banks->at(r.bank).voices[r.voice];
    Array<var> envelope;
    for (float level : program.envelope) envelope.add(level);
    return object({{"bank", r.bank}, {"voice", r.voice}, {"voices", r.voices}, {"program", program.name},
                   {"algorithm", (int) program.data[134]}, {"envelope", envelope},
                   {"audio", r.levels.audio}, {"vco", r.levels.vco}, {"env", r.levels.env}});
}

double OperatorSynth::tail(bool bankMapped, bool voiceMapped) const {
    double seconds = 0.;
    for (int bank = 0; bank < banks->size(); ++bank) {
        if (!bankMapped && bank != bankIndex()) continue;
        const auto& voices = banks->at(bank).voices;
        if (voiceMapped || bankMapped) {
            for (const auto& voice : voices) seconds = jmax(seconds, voice.releaseSeconds);
        } else seconds = voices[voiceIndex(bank)].releaseSeconds;
    }
    return seconds + .1;
}
}
