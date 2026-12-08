#pragma once

#include <juce_core/juce_core.h>
#include "BeatDivision.h"
#include "OscillatorPitch.h"

namespace vstools {
inline bool isBuiltinRootParameter(std::string_view key){
    return key=="rootNote" || key=="stringRoot" || key=="wakeRoot" || key=="strataRoot";
}

inline bool isLegacyWavetablePositionLabel(const juce::String& label){
    return label=="Wavetable Position" || label==juce::String::fromUTF8("波表位置");
}

inline const juce::var* eqBand(const juce::var& node,int slot){
    if(auto* bands=node["bands"].getArray())for(const auto& b:*bands)if((int)b["id"]==slot+1)return &b;
    return nullptr;
}
inline juce::String eqBandKey(int slot,const char* key){return "band"+juce::String(slot+1)+"."+key;}
// Ranges use patch units. Numbered targets address an existing crossover or Curve point.
struct BuiltinControl {
    const char* kinds;
    const char* key;
    const char* name;
    double low=0, high=1;
    enum Scale { linear, logarithmic, toggle, integer, crossover, point, division, arpRateDivision, arpIntervalDivision } scale=linear;
    double initial=0.;
    const char* unit="";
    bool front=false;
    const char* names="";

    bool isDivision() const {return scale==division || scale==arpRateDivision || scale==arpIntervalDivision;}
    bool discreteId() const {return scale==integer || scale==arpRateDivision || scale==arpIntervalDivision;}
    const std::vector<double>& divisions() const {
        static const auto lists=[]{
            std::array<std::vector<double>,3> result;
            for(const auto& row:beatGrid){
                result[0].push_back(row.value);
                result[1].push_back(row.rate);
                result[2].push_back(row.interval);
            }
            return result;
        }();
        return lists[scale==arpRateDivision?1:scale==arpIntervalDivision?2:0];
    }
    double divisionLength(double v) const {
        return beatLength(scale==division?v:arpBeatValue((int)v,scale==arpIntervalDivision));
    }
    bool supports(const juce::String& kind) const {
        const std::string_view list{kinds},name{kind.toRawUTF8()};
        size_t start=1;
        while(start<list.size()){
            const auto end=list.find('|',start);
            if(list.substr(start,end-start)==name)return true;
            start=end+1;
        }
        return false;
    }
    bool bandParameter() const {return std::string_view{kinds}=="|eq|";}
    bool activeForBand(const juce::var& b) const {
        const auto type=b.getProperty("type","bell").toString();
        const std::string_view field{key};
        if(field=="freqHz")return true;
        if(field=="q")return type=="bell";
        if(field=="gainDb")return type=="bell" || type=="lowShelf" || type=="highShelf";
        return type=="passiveLow";
    }
    int count(const juce::var& node) const {
        if(scale==crossover)return node["cuts"].size();
        if(scale==point)return node["points"].size();
        return 1;
    }
    juce::String parameterKey(int i) const {
        return scale==crossover || scale==point ? juce::String(key)+juce::String(i+1) : juce::String(key);
    }
    juce::String label(int i) const {
        if(bandParameter())return "Band "+juce::String(i+1)+" "+name;
        return scale==crossover || scale==point ? juce::String(name)+" "+juce::String(i+1) : juce::String(name);
    }
    double fromNormalized(double normalized) const {
        double v=juce::jlimit(0.,1.,normalized);
        if(scale==logarithmic || scale==crossover){
            const double offset=low==0?1.:0.;
            v=juce::jlimit(low,high,(low+offset)*std::pow((high+offset)/(low+offset),v)-offset);
        }else if(isDivision()){
            const auto& choices=divisions();v=choices[std::lround(v*(choices.size()-1))];
        }else v=low+v*(high-low);
        return scale==integer || scale==toggle?std::round(v):v;
    }
    double toNormalized(double v) const {
        if(scale==logarithmic || scale==crossover){
            const double offset=low==0?1.:0.;
            return std::log((v+offset)/(low+offset))/std::log((high+offset)/(low+offset));
        }
        if(isDivision()){
            const auto& choices=divisions();
            auto nearest=std::find(choices.begin(),choices.end(),v);
            if(nearest==choices.end()){
                const auto duration=divisionLength(v);
                nearest=std::min_element(choices.begin(),choices.end(),[&](double a,double b){
                    return std::abs(divisionLength(a)-duration)<std::abs(divisionLength(b)-duration);
                });
            }
            return double(nearest-choices.begin())/(choices.size()-1);
        }
        return (v-low)/(high-low);
    }
    double write(juce::var& node,int i,double normalized) const {
        double v=fromNormalized(normalized);
        if(bandParameter())eqBand(node,i)->getDynamicObject()->setProperty(key,v);
        else if(scale==point)node["points"][i].getDynamicObject()->setProperty("y",v);
        else if(scale==crossover){
            auto& cuts=*node["cuts"].getArray();
            const double left=i>0?(double)cuts[i-1]:low;
            const double right=i+1<cuts.size()?(double)cuts[i+1]:high;
            const double gap=juce::jmin(.1,(right-left)/3.);
            v=juce::jlimit(i>0?left+gap:low,i+1<cuts.size()?right-gap:high,v);
            cuts.set(i,v);
        }else {
            const std::string_view parameter{key};
            if(parameter=="lowHz")v=std::min(v,double(node.getProperty("highHz",120.))-.1);
            if(parameter=="highHz")v=std::max(v,double(node.getProperty("lowHz",45.))+.1);
            node.getDynamicObject()->setProperty(key,scale==toggle?juce::var(v!=0):juce::var(v));
        }
        return v;
    }
};
inline constexpr BuiltinControl builtinControls[]={
    {"|wavetable|","index","Position"},
    {"|scanner|scanner8|","scan","Scan"},
    {"|imageScanner|","imageRateX","X Rate",0,2000,BuiltinControl::logarithmic,1.,"Hz",true},
    {"|imageScanner|","imageRateY","Y Rate",0,2000,BuiltinControl::logarithmic,.2,"Hz",true},
    {"|imageScanner|","imageColorMix","Color Mix",0,1,BuiltinControl::linear,.5,"%",true},
    {"|imageScanner|","imageOutputDb","Output",-60,0,BuiltinControl::linear,-12.,"dB"},
    {"|altWarper|","warpAmount","Amount"},
    {"|altWarper|","windowMs","Window",2,32,BuiltinControl::logarithmic},
    {"|phaseDispersion|","dispersionHz","Frequency",20,20000,BuiltinControl::logarithmic},
    {"|phaseDispersion|","dispersionAmount","Amount"},
    {"|phaseDispersion|","pinch","Pinch"},
    {"|adsr|ad|ar|spectrumFollower|","attack","Attack",0,60000,BuiltinControl::logarithmic},
    {"|adsr|ad|","decay","Decay",0,60000,BuiltinControl::logarithmic},
    {"|adsr|","sustain","Sustain"},
    {"|adsr|ar|spectrumFollower|","release","Release",0,60000,BuiltinControl::logarithmic},
    {"|segments|","duration","Duration",1,60000,BuiltinControl::logarithmic},
    {"|lfo|curves|wavetable|sh|trigger|","rate","Rate",.01,50,BuiltinControl::logarithmic},
    {"|random|","rate","Rate",.02,50,BuiltinControl::logarithmic},
    {"|lfo|curves|wavetable|sh|random|","beats","Beat Division",0,1,BuiltinControl::division},
    {"|trigger|","beats","Beat Division",0,1,BuiltinControl::division},
    {"|lfo|curves|wavetable|","phase","Phase"},
    {"|lfo|curves|wavetable|sh|random|","bipolar","Bipolar",0,1,BuiltinControl::toggle},
    {"|textModulator|","glide","Glide"},
    {"|textModulator|","chaos","Chaos"},
    {"|random|","slew","Smoothing"},
    {"|random|","correlation","Correlation",-1,1},
    {"|random|","amount","Amount"},
    {"|sh|textModulator|","seed","Seed",0,2147483647,BuiltinControl::integer},
    {"|sh|follower|","smooth","Smoothing",0,2000,BuiltinControl::logarithmic},
    {"|spectrumFollower|","lowHz","Low",20,20000,BuiltinControl::logarithmic},
    {"|spectrumFollower|","highHz","High",20,20000,BuiltinControl::logarithmic},
    {"|follower|","threshold","Threshold",-96,0},
    {"|follower|","hysteresis","Hysteresis",.1,48},
    {"|follower|","hold","Hold",0,2000,BuiltinControl::logarithmic},
    {"|chebyshev|","order","Order",1,32},
    {"|distortion|hardClip|wavefolder|","driveDb","Drive",0,40},
    {"|saturator|","driveDb","Drive",0,24},
    {"|saturator|","focus","Focus",-1,1},
    {"|saturator|","outputDb","Output",-24,12},
    {"|transfer|","driveDb","Drive",-24,24},
    {"|quantizer|","stepDb","Step",-60,0},
    {"|curve|","point","Point Output",0,1,BuiltinControl::point},
    {"|gain|utility|sampler|tinySampler|","gainDb","Gain",-60,24},
    {"|sampler|","tune","Tune",-48,48},
    {"|osc|macroOscillator|operatorFm|strata|loom|slide|","pitchOctave","Octave",-OscillatorPitch::octaveLimit,OscillatorPitch::octaveLimit,BuiltinControl::integer,0,"oct",true},
    {"|osc|macroOscillator|operatorFm|strata|loom|slide|","pitchCents","Fine",-OscillatorPitch::centLimit,OscillatorPitch::centLimit,BuiltinControl::linear,0,"ct",true},
    {"|osc|","tune","Coarse",-48,48},
    {"|osc|","fineTune","Tune",-100,100},
    {"|osc|","detune","Detune",0,20},
    {"|osc|","pulseWidth","Pulse Width",.05,.95},
    {"|osc|","sub","Sub"},
    {"|osc|","warmth","Warmth"},
    {"|osc|","outputDb","Output",-60,0},
    {"|macroOscillator|","macroModel","Model",0,23,BuiltinControl::integer},
    {"|macroOscillator|","macroTune","Frequency",-48,48},
    {"|macroOscillator|","rootNote","Root",0,120,BuiltinControl::integer},
    {"|macroOscillator|","harmonics","Harmonics"},
    {"|macroOscillator|","timbre","Timbre"},
    {"|macroOscillator|","morph","Morph"},
    {"|macroOscillator|","macroLevel","Level"},
    {"|macroOscillator|","macroDecay","Decay"},
    {"|macroOscillator|","lpgColour","LPG Color"},
    {"|macroOscillator|","pitchEnvelope","Pitch Envelope",-1,1},
    {"|macroOscillator|","timbreEnvelope","Timbre Envelope",-1,1},
    {"|macroOscillator|","morphEnvelope","Morph Envelope",-1,1},
    {"|macroOscillator|","outputDb","Output",-60,0},
    {"|operatorFm|","operatorBank","Bank",0,15,BuiltinControl::integer},
    {"|operatorFm|","operatorVoice","Voice",0,31,BuiltinControl::integer},
    {"|operatorFm|","operatorTune","Tune",-12,12},
    {"|operatorFm|","brightness","Brightness",-1,1},
    {"|operatorFm|","feedbackOffset","Feedback",-7,7,BuiltinControl::integer},
    {"|operatorFm|","rootNote","Root",0,127,BuiltinControl::integer},
    {"|operatorFm|","triggerVelocity","Trigger Velocity"},
    {"|operatorFm|","outputDb","Output",-60,0},
    {"|filter|","cutoffHz","Cutoff",20,20000,BuiltinControl::logarithmic},
    {"|filter|","resonance","Resonance"},
    {"|filter|","inputGainDb","Gain",-24,24},
    {"|delay|","timeMs","Time",1,3000,BuiltinControl::logarithmic},
    {"|delay|","feedback","Feedback",0,.9},
    {"|delay|reverb|saturator|","wetMix","Mix"},
    {"|eq|","freqHz","Freq",20,20000,BuiltinControl::logarithmic},
    {"|eq|","gainDb","Gain",-18,18},
    {"|eq|","q","Q",.2,12,BuiltinControl::logarithmic},
    {"|eq|","boostDb","Boost",0,18},
    {"|eq|","attenDb","Atten",0,18},
    {"|reverb|","preDelayMs","Pre-Delay",0,250},
    {"|reverb|","decaySec","Decay",.2,12,BuiltinControl::logarithmic},
    {"|reverb|","bloom","Bloom"},
    {"|reverb|","roomSize","Size"},
    {"|reverb|","damping","Damping"},
    {"|reverb|","modDepth","Mod Depth"},
    {"|delay|","age","Age"},
    {"|delay|","bandwidthHz","Bandwidth",1000,20000,BuiltinControl::logarithmic},
    {"|sampler|","keyTrack","Key Track",0,1},
    {"|sampler|","velocityAmount","Velocity to Gain",0,1},
    {"|sampler|","loopCrossfade","Loop Crossfade",0,.5},
    {"|utility|","volumeDb","Volume",-60,12},
    {"|utility|","pan","Pan",-100,100},
    {"|utility|","stereoWidth","Width",0,200},
    {"|utility|","bassHz","Crossover",20,500,BuiltinControl::logarithmic},
    {"|utility|","mono","Mono",0,1,BuiltinControl::toggle},
    {"|utility|","bassMono","Bass Mono",0,1,BuiltinControl::toggle},
    {"|utility|","invertL","Invert L",0,1,BuiltinControl::toggle},
    {"|utility|","invertR","Invert R",0,1,BuiltinControl::toggle},
    {"|utility|","swapLR","Swap L/R",0,1,BuiltinControl::toggle},
    {"|audioMixer|","outputGainDb","Output",-60,12},
    {"|modMixer|","outputDepth","Output",-1,1},
    {"|msSplit|","midGainDb","Mid",-60,12},
    {"|msSplit|","sideGainDb","Side",-60,12},
    {"|lrSplit|","leftGainDb","Left",-60,12},
    {"|lrSplit|","rightGainDb","Right",-60,12},
    {"|bandSplit|","cut","Crossover",20,20000,BuiltinControl::crossover},
#include "PatchModuleParameters.inc"
};
struct BuiltinBinding {
    const BuiltinControl* spec=nullptr;
    int element=0;
};
inline bool builtinLatencySetting(std::string_view key){
    return key=="specWindow" || key=="limitLookahead";
}
inline BuiltinBinding builtinBinding(const juce::var& node,const juce::String& key){
    // These settings change graph latency and are applied by a node edit.
    if(builtinLatencySetting(key.toRawUTF8()))return {};
    const auto kind=node["kind"].toString();
    for(const auto& spec:builtinControls){
        if(!spec.supports(kind))continue;
        if(spec.bandParameter()){
            for(int slot=0;slot<4;++slot)if(const auto* band=eqBand(node,slot))
                if(key==eqBandKey(slot,spec.key) && spec.activeForBand(*band))return {&spec,slot};
        }else if(spec.scale!=BuiltinControl::crossover && spec.scale!=BuiltinControl::point){
            if(key==spec.key)return {&spec,0};
        }else if(key.startsWith(spec.key)){
            const int i=key.getTrailingIntValue()-1;
            if(juce::isPositiveAndBelow(i,spec.count(node)) && spec.parameterKey(i)==key)return {&spec,i};
        }
    }
    return {};
}
}
