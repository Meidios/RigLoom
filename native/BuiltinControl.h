#pragma once

#include <juce_core/juce_core.h>

namespace vstools {
inline bool isLegacyWavetablePositionLabel(const juce::String& label){
    return label=="Wavetable Position" || label==juce::String::fromUTF8("波表位置");
}

// Ranges use patch units. Numbered targets address an existing crossover or Curve point.
struct BuiltinControl {
    const char* kinds;
    const char* key;
    const char* name;
    double low=0, high=1;
    enum Scale { linear, logarithmic, toggle, integer, crossover, point, division, triggerDivision } scale=linear;

    const std::vector<double>& divisions() const {
        static const std::vector<double> beats{.0625,.125,.25,1./3,.5,.75,1,1.5,2,4,8,16};
        static const auto trigger=[]{
            std::vector<double> values{8,16};
            for(int n=256;n>=1;n/=2)for(double factor:{1.,2./3,1.5})values.push_back(4./n*factor);
            std::sort(values.begin(),values.end());return values;
        }();
        return scale==triggerDivision?trigger:beats;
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
    int count(const juce::var& node) const {
        if(scale==crossover)return node["cuts"].size();
        if(scale==point)return node["points"].size();
        return 1;
    }
    juce::String parameterKey(int i) const {
        return scale==crossover || scale==point ? juce::String(key)+juce::String(i+1) : juce::String(key);
    }
    juce::String label(int i) const {
        return scale==crossover || scale==point ? juce::String(name)+" "+juce::String(i+1) : juce::String(name);
    }
    double fromNormalized(double normalized) const {
        double v=juce::jlimit(0.,1.,normalized);
        if(scale==logarithmic || scale==crossover){
            const double offset=low==0?1.:0.;
            v=juce::jlimit(low,high,(low+offset)*std::pow((high+offset)/(low+offset),v)-offset);
        }else if(scale==division || scale==triggerDivision){
            const auto& choices=divisions();v=choices[std::lround(v*(choices.size()-1))];
        }else v=low+v*(high-low);
        return scale==integer || scale==toggle?std::round(v):v;
    }
    double toNormalized(double v) const {
        if(scale==logarithmic || scale==crossover){
            const double offset=low==0?1.:0.;
            return std::log((v+offset)/(low+offset))/std::log((high+offset)/(low+offset));
        }
        if(scale==division || scale==triggerDivision){
            const auto& choices=divisions();
            auto nearest=std::min_element(choices.begin(),choices.end(),[v](double a,double b){return std::abs(a-v)<std::abs(b-v);});
            return double(nearest-choices.begin())/(choices.size()-1);
        }
        return (v-low)/(high-low);
    }
    double write(juce::var& node,int i,double normalized) const {
        double v=fromNormalized(normalized);
        if(scale==point)node["points"][i].getDynamicObject()->setProperty("y",v);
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
    {"|adsr|ad|ar|spectrumFollower|","attack","Attack",0,60000,BuiltinControl::logarithmic},
    {"|adsr|ad|","decay","Decay",0,60000,BuiltinControl::logarithmic},
    {"|adsr|","sustain","Sustain"},
    {"|adsr|ar|spectrumFollower|","release","Release",0,60000,BuiltinControl::logarithmic},
    {"|segments|","duration","Duration",1,60000,BuiltinControl::logarithmic},
    {"|lfo|curves|wavetable|sh|trigger|","rate","Rate",.01,50,BuiltinControl::logarithmic},
    {"|random|","rate","Rate",.02,50,BuiltinControl::logarithmic},
    {"|lfo|curves|wavetable|sh|random|","beats","Beat Division",0,1,BuiltinControl::division},
    {"|trigger|","beats","Beat Division",0,1,BuiltinControl::triggerDivision},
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
    {"|transfer|","driveDb","Drive",-24,24},
    {"|quantizer|","stepDb","Step",-60,0},
    {"|curve|","point","Point Output",0,1,BuiltinControl::point},
    {"|gain|utility|sampler|tinySampler|","gainDb","Gain",-60,24},
    {"|sampler|","tune","Tune",-48,48},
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
    {"|bandSplit|","cut","Crossover",20,20000,BuiltinControl::crossover}
};
struct BuiltinBinding {
    const BuiltinControl* spec=nullptr;
    int element=0;
};
inline BuiltinBinding builtinBinding(const juce::var& node,const juce::String& key){
    const auto kind=node["kind"].toString();
    for(const auto& spec:builtinControls){
        if(!spec.supports(kind))continue;
        if(spec.scale!=BuiltinControl::crossover && spec.scale!=BuiltinControl::point){
            if(key==spec.key)return {&spec,0};
        }else if(key.startsWith(spec.key)){
            const int i=key.getTrailingIntValue()-1;
            if(juce::isPositiveAndBelow(i,spec.count(node)) && spec.parameterKey(i)==key)return {&spec,i};
        }
    }
    return {};
}
}
