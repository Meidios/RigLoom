#include "PatchModules.h"
#include <juce_dsp/juce_dsp.h>
#include "clouds/dsp/granular_processor.h"
#include "supercell/dsp/granular_processor.h"

namespace vstools {
namespace {
using Stereo = ModuleFrame::Stereo;
constexpr int firmwareRate = 32000, blockSize = 32, nativeDelay = blockSize + 1;

template <typename Processor>
struct TextureState {
    // Firmware constructors expect the same initial zeros as the original static objects.
    struct ZeroedProcessor : Processor { ZeroedProcessor() = default; };
    alignas(16) std::array<std::byte,118784> large{};
    alignas(16) std::array<std::byte,65536-128> small{};
    ZeroedProcessor processor{};
    std::array<Stereo,64> output{};
    std::array<Stereo,blockSize> input{};
    std::array<float,blockSize> trace{};
    std::array<std::array<juce::dsp::IIR::Filter<float>,2>,2> antialias;
    juce::SmoothedValue<float> mix,trim;
    uint64_t nativeIndex = 0;
    double phase = 0;
    Stereo previous{};
    uint32_t randomState = 0x21;
    int inputCount = 0, manualSamples = 0, traceIndex = 0;
    bool capture = false, holdPulse = false;
    float level = 0, freeze = 0;

    explicit TextureState(double rate) {
        processor.Init(large.data(),large.size(),small.data(),small.size());
        mix.reset(rate,.005);
        trim.reset(rate,.005);
        if(rate>firmwareRate){
            constexpr float qs[] {.5411961f,1.306563f};
            for(size_t channel=0;channel<antialias.size();++channel)
                for(size_t pole=0;pole<antialias[channel].size();++pole){
                    auto& filter=antialias[channel][pole];
                    filter.coefficients=juce::dsp::IIR::Coefficients<float>::makeLowPass(rate,14000.f,qs[pole]);
                    filter.reset();
                }
        }
    }
};

template <typename Processor, typename ShortFrame>
class TextureEffect final : public PatchModule {
    static constexpr bool stock = std::is_same_v<Processor,clouds::GranularProcessor>;
    using State = TextureState<Processor>;
public:
    TextureEffect(PatchModuleKind kind,double rate,const juce::var& node)
        : PatchModule(kind,rate,node), state(std::make_unique<State>(rate)), ratio(firmwareRate/rate),
          meterDecay((float)std::pow(.97,ratio/blockSize)) { resetMix(); }

    void reset() override {
        // Keep the allocated filter coefficients. Reinitialise the firmware's static workspace in place.
        auto& s=*state;
        using Engine=typename State::ZeroedProcessor;
        s.processor.~Engine();
        new (&s.processor) Engine{};
        s.large.fill({});s.small.fill({});
        s.processor.Init(s.large.data(),s.large.size(),s.small.data(),s.small.size());
        for(auto& channel:s.antialias)for(auto& stage:channel)stage.reset();
        s.output.fill({});s.input.fill({});s.previous={};s.nativeIndex=0;s.phase=0;
        s.trace.fill(0.f);s.traceIndex=0;
        std::fill(dryHistory.begin(),dryHistory.end(),Stereo{});dryIndex=0;
        s.randomState=0x21;s.inputCount=0;s.manualSamples=0;s.capture=false;s.holdPulse=false;s.level=0;s.freeze=0;
        resetMix();
    }

    void inherit(PatchModule& previous) override {
        auto& old=static_cast<TextureEffect&>(previous);
        state.swap(old.state);dryHistory.swap(old.dryHistory);dryIndex=old.dryIndex;
    }
    void strike(int port,float strength) override {
        if(port==0 && strength>0){
            state->capture=true;
            state->manualSamples=std::max(blockSize,juce::roundToInt(sampleRate*.18));
        }
    }
    double tail() const override { return state->freeze>0 ? 60. : 12.; }
    int latency() const override { return juce::roundToInt(nativeDelay/ratio); }
    bool autonomous() const override { return isTexturePendulum(type.kind,(int)parameter("textureMode")); }
    ModuleReading reading() const override {
        ModuleReading reading;
        reading.count=32;
        reading.mode=(int)parameter("textureMode");
        reading.level=state->level;reading.position=state->freeze;
        for(int i=0;i<reading.count;++i)reading.data[(size_t)i]=state->trace[(state->traceIndex+i)%blockSize];
        return reading;
    }

    ModuleFrame frame(const ModuleInput& input) override {
        auto& s=*state;
        const auto previousIndex=s.nativeIndex;
        s.capture|=input.hit(0);s.holdPulse|=input.hit(1);
        const float gain=stock?(float)parameter("textureInput"):1.f;
        Stereo next{input.left*gain,input.right*gain};
        if(sampleRate>firmwareRate){
            for(auto& pole:s.antialias[0])next.left=pole.processSample(next.left);
            for(auto& pole:s.antialias[1])next.right=pole.processSample(next.right);
        }
        for(double crossing=1.-s.phase;crossing<=ratio+1.e-12;crossing+=1.){
            const auto fraction=(float)juce::jlimit(0.,1.,crossing/ratio);
            s.input[(size_t)s.inputCount++]={juce::jmap(fraction,s.previous.left,next.left),juce::jmap(fraction,s.previous.right,next.right)};
            ++s.nativeIndex;
            if(s.inputCount==blockSize)renderBlock(input);
        }
        s.phase+=ratio;
        s.phase-=std::floor(s.phase+1.e-12);
        s.previous=next;
        if(s.manualSamples>0)--s.manualSamples;
        Stereo wet{};
        if(s.nativeIndex>=nativeDelay){
            const auto index=(s.nativeIndex-nativeDelay)%s.output.size();
            const auto a=s.output[index],b=s.output[(index+1)%s.output.size()];
            wet={juce::jmap((float)s.phase,a.left,b.left),juce::jmap((float)s.phase,a.right,b.right)};
        }
        // The original stereo dry path stays outside the firmware's resampling and saturation.
        const auto bypassSignal=dry(input);
        s.mix.setTargetValue((float)mix);
        const auto amount=s.mix.getNextValue(),trim=s.trim.getNextValue();
        const Stereo output=input.bypassed?bypassSignal:Stereo{
            juce::jmap(amount,bypassSignal.left,wet.left*trim),juce::jmap(amount,bypassSignal.right,wet.right*trim)};
        s.level=std::max({s.level*meterDecay,std::abs(output.left),std::abs(output.right)});
        if(s.nativeIndex!=previousIndex){
            s.trace[s.traceIndex]=.5f*(output.left+output.right);
            s.traceIndex=(s.traceIndex+1)%blockSize;
        }
        ModuleFrame result;
        result.audio[0]=output;
        return result;
    }

private:
    void resetMix() {
        state->mix.setCurrentAndTargetValue((float)mix);
        state->trim.setCurrentAndTargetValue(juce::Decibels::decibelsToGain((float)wetGain));
    }

    Stereo dry(const ModuleInput& input) {
        // Keep bypass on the same graph latency as the firmware path, with full-band dry audio.
        const auto output=dryHistory[dryIndex];
        dryHistory[dryIndex]={input.left,input.right};
        dryIndex=(dryIndex+1)%dryHistory.size();
        return output;
    }

    void renderBlock(const ModuleInput& input) {
        auto& s=*state;
        const int slot=(int)parameter("textureMode");
        const auto get=[this](std::string_view key){return (float)parameter(key);};
        if constexpr(stock)s.processor.set_playback_mode((clouds::PlaybackMode)slot);
        else {
            using namespace meso_firmware;
            static constexpr PlaybackMode typhoonModes[]{PLAYBACK_MODE_GRANULAR,PLAYBACK_MODE_STRETCH,PLAYBACK_MODE_LOOPING_DELAY,
                PLAYBACK_MODE_SPECTRAL,PLAYBACK_MODE_OLIVERB,PLAYBACK_MODE_RESONESTOR,PLAYBACK_MODE_KAMMERL,PLAYBACK_MODE_SPECTRAL_CLOUD,
                PLAYBACK_MODE_SHOEGAZE,PLAYBACK_MODE_PENDULUM,PLAYBACK_MODE_ADSR};
            static constexpr PlaybackMode mesoModes[]{PLAYBACK_MODE_GRANULAR,PLAYBACK_MODE_STRETCH,PLAYBACK_MODE_LOOPING_DELAY,
                PLAYBACK_MODE_SPECTRAL,PLAYBACK_MODE_OLIVERB,PLAYBACK_MODE_RESONESTOR,PLAYBACK_MODE_SHOEGAZE,PLAYBACK_MODE_PENDULUM,PLAYBACK_MODE_ADSR};
            s.processor.set_playback_mode(type.kind==PatchModuleKind::mesoTyphoon?mesoModes[slot]:typhoonModes[slot]);
        }
        s.processor.set_quality((int)parameter("textureQuality"));
        const auto threadState=stmlib::Random::state();
        stmlib::Random::Seed(s.randomState);
        s.processor.Prepare();
        auto& p=*s.processor.mutable_parameters();
        p.position=get("texturePosition");p.density=get("textureDensity");
        p.size=get("textureSize");p.texture=get("textureShape");p.pitch=get("texturePitch");
        p.dry_wet=1.f;p.stereo_spread=get("textureSpread");
        p.feedback=get("textureFeedback");p.reverb=get("textureReverb");
        p.freeze=parameter("textureFreeze")>.5 || input.high(1) || s.holdPulse;
        p.gate=input.high(0) || s.manualSamples>0;
        s.freeze=p.freeze?1.f:0.f;
        // Undo the fixed hardware gains. At full wet the crossfade contributes
        // 1/sqrt(2), and SoftConvert uses 0.5 before its soft limiter.
        float conversionGain=2.f*juce::MathConstants<float>::sqrt2;
        if constexpr(stock){
            p.trigger=s.capture;p.gate|=s.capture;
        }else {
            const auto mode=s.processor.playback_mode();
            using namespace meso_firmware;
            p.capture=s.capture;
            p.gate|=s.capture;
            if(!Processor::uses_sample_buffer(mode)){
                p.freeze=false;
                s.freeze=0.f;
                conversionGain=1.f;
            }
            if(mode==PLAYBACK_MODE_OLIVERB){
                p.density=get("textureOliverbDecay");p.size=get("textureOliverbSize");
                p.stereo_spread=get("textureOliverbDiffusion");p.texture=get("textureOliverbDamping");
            }else if(mode==PLAYBACK_MODE_RESONESTOR){
                conversionGain=2.f; // Resonestor skips the firmware crossfade.
                p.dry_wet=type.kind==PatchModuleKind::typhoonUnified?get("textureResonestorDrive")
                    :juce::jlimit(0.f,1.f,1.05f*(float)mix-.025f);
            }else if(mode==PLAYBACK_MODE_KAMMERL){
                p.position=get("textureRepeat");p.reverb=get("textureRepeatDistortion");
                p.kammerl.slice_selection=get("textureRepeatSlice")/(kNumMaxSlices-1);
                p.kammerl.slice_modulation=get("textureRepeatMove")/(NUM_SLICE_STEP_MODES-1);
                p.kammerl.size_modulation=get("textureRepeatSize");
                p.kammerl.probability=get("textureRepeatPattern");
                p.kammerl.clock_divider=get("textureRepeatClock")/kMaxClockDividerLog2;
                p.kammerl.pitch_mode=get("textureRepeatPitchMode")/(kNumPitchModes-1);
                p.kammerl.distortion=p.reverb;
                p.kammerl.pitch=juce::jlimit(0.f,1.f,.5f+p.pitch/72.f);
            }else if(mode==PLAYBACK_MODE_SHOEGAZE){
                p.position=get("mesoPreDecay");p.density=get("mesoPostDecay");p.size=get("mesoFuzz");p.texture=get("mesoTone");
                p.dry_wet=get("mesoPreMix");p.stereo_spread=get("mesoPostMix");p.feedback=get("mesoFeedback");p.reverb=get("mesoModDepth");
            }else if(Processor::uses_envelope_gate(mode)){
                p.position=get("mesoAttack");p.density=get("mesoDecay");p.size=get("mesoSustain");p.texture=get("mesoRelease");
                if(mode==PLAYBACK_MODE_PENDULUM){
                    p.dry_wet=get("mesoAmount");p.stereo_spread=get("mesoShape");p.feedback=get("mesoFold");
                    p.reverb=.5f+.5f*get("mesoAnimate");
                }
            }
        }
        s.capture=false;s.holdPulse=false;
        std::array<ShortFrame,blockSize> in{},out{};
        auto toShort=[](float value) {
            return (int16_t)(juce::jlimit(-1.f,1.f,std::isfinite(value)?value:0.f)*32767.f);
        };
        for(int i=0;i<blockSize;++i)in[i]={toShort(s.input[i].left),toShort(s.input[i].right)};
        s.processor.Process(in.data(),out.data(),blockSize);
        s.randomState=stmlib::Random::state();
        stmlib::Random::Seed(threadState);
        s.inputCount=0;
        s.trim.setTargetValue(juce::Decibels::decibelsToGain((float)wetGain));
        for(int i=0;i<blockSize;++i){
            s.output[(s.nativeIndex-blockSize+1+i)%s.output.size()]={
                out[i].l*(conversionGain/32768.f),out[i].r*(conversionGain/32768.f)};
        }
    }
    std::unique_ptr<State> state;
    const double ratio;
    const float meterDecay;
    const double& mix=parameter("textureMix");
    const double& wetGain=parameter("textureWetGain");
    std::vector<Stereo> dryHistory=std::vector<Stereo>((size_t)std::max(1,latency()));
    size_t dryIndex=0;
};
}

std::unique_ptr<PatchModule> makeTextureEffect(PatchModuleKind kind,double rate,const juce::var& node){
    if(kind==PatchModuleKind::clouds)
        return std::make_unique<TextureEffect<clouds::GranularProcessor,clouds::ShortFrame>>(kind,rate,node);
    return std::make_unique<TextureEffect<meso_firmware::GranularProcessor,meso_firmware::ShortFrame>>(kind,rate,node);
}
}
