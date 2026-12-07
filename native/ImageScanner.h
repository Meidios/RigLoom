#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace vstools {
class ImageAsset;

class ImageBank {
public:
    juce::var importImage(const juce::String& name,const juce::String& encoded);
    juce::String preview(const juce::String& id);
    std::shared_ptr<const ImageAsset> resolve(const juce::String& id);
    void validateSize(const juce::var& mods) const;
    void write(juce::XmlElement&,const juce::var& mods) const;
    void read(const juce::XmlElement*,const juce::var& mods);
    void merge(ImageBank& other);

private:
    struct Entry {
        juce::TemporaryFile backing;
        size_t bytes=0, decodedBytes=0;
        std::weak_ptr<const ImageAsset> decoded;
    };
    std::map<juce::String,Entry> entries;
    std::shared_ptr<const ImageAsset> pending;
    std::vector<std::shared_ptr<const ImageAsset>> restoring;
    juce::String store(const juce::MemoryBlock&,const juce::String& expected={});
};

class ImageScanner {
public:
    static constexpr int oversampling=4;
    static constexpr int latencySamples=16;
    static constexpr double maxRate=2000.;

    enum Blend { add, multiply, divide, subtract, difference };
    struct Reading {
        double x=0., y=0., lowX=0., highX=0., lowY=0., highY=0.;
        bool fastX=false, fastY=false;
    };

    static void completeDefinition(juce::var&);
    static double blend(Blend,double color,double light,double mix);

    void setBypassed(bool off){bypassed=off;enabled.setTargetValue(off?0.f:1.f);}
    ImageScanner(double rate,const juce::var&,ImageBank*,bool bypassed);
    void inherit(const ImageScanner&);
    void setParameter(std::string_view,double);
    void frame(float& audio,float& modulation,bool reset,bool observe);
    Reading reading();
    bool hasImage() const {return current.image!=nullptr;}

private:
    struct Signal { float audio=0, modulation=0; };
    struct Scan {
        std::shared_ptr<const ImageAsset> image;
        double x=0., y=0., startX=0., startY=0., focus=0.;
        double hueX=1., hueY=0.;
        int step=1;
        Blend mode=add;
        bool pingPong=false, bipolar=true;
        void reset();
        void advance(double dx,double dy);
        double positionX() const;
        double positionY() const;
    };
    static constexpr int taps=2*oversampling*latencySamples+1;
    static const std::array<float,taps>& coefficients();
    void collect(bool observe,double x,double y,double rateX,double rateY);
    Signal read(const Scan&,double rateX,double rateY,double mix) const;
    Signal decimate(Signal input,bool output);

    Scan current;
    std::optional<Scan> outgoing;
    Signal last{}, fadeFrom{};
    Reading display;
    bool observed=false, primed=false, bypassed=false;
    std::array<Signal,2*taps> history{};
    int head=0, fadeRemaining=0, fadeLength=0;
    double sampleRate, xRate=1., yRate=.2, dc=0., dcPole;
    juce::SmoothedValue<double> colorMix;
    juce::SmoothedValue<float> gain, enabled;
};
}
