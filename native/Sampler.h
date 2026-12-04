#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <map>

namespace vstools {
inline bool isSamplerKind(const juce::String& kind) { return kind=="sampler" || kind=="tinySampler"; }

struct SampleAudio {
    juce::AudioBuffer<float> pcm;
    double rate;
    juce::Array<juce::var> peaks,extrema;
    juce::var descriptor(const juce::String& id,const juce::String& name) const;
};

// The graph and undo history carry only asset IDs. Inactive source files have
// session-lifetime backing so editing a knob never copies a recording over IPC.
class SampleBank {
public:
    juce::var importFile(const juce::File&);
    std::shared_ptr<const SampleAudio> resolve(const juce::String&);
    double snap(const juce::String&,double value,double low,double high);
    void write(juce::XmlElement&,const juce::var& mods) const;
    void read(const juce::XmlElement*,const juce::var& mods);
    void merge(SampleBank& other);
    void validateSize(const juce::var& mods) const;
private:
    struct Entry {
        juce::TemporaryFile backing;
        size_t bytes=0,pcmBytes=0;
        std::weak_ptr<const SampleAudio> decoded;
    };
    std::map<juce::String,Entry> entries;
    std::shared_ptr<const SampleAudio> pending;
    juce::String store(const juce::MemoryBlock&,const juce::String& expected={});
};

class SamplePlayer {
public:
    SamplePlayer(const juce::var&,double rate,SampleBank*);
    void inherit(const SamplePlayer&);
    void reset();
    void setGain(double db);
    void setTune(double semitones);
    void setKeyTrack(double amount);
    void setVelocityAmount(double amount){velocityAmount=(float)amount;}
    void setCrossfade(double amount);
    void midi(const juce::MidiMessageMetadata&);
    void frame(float& left,float& right,bool gate,bool hit);
    double tail() const;
    double playhead() const;
private:
    struct Voice {
        double position=0,ratio=1;
        float velocity=0;
        int channel=0,note=0,direction=1;
        uint64_t age=0;
        bool active=false,keyDown=false;
        juce::ADSR envelope;
    };
    void start(int channel,int note,float velocity);
    void release(int channel,int note);
    void noteOff(Voice&);
    double noteRatio(int note) const;
    void advance(Voice&,bool repeat) const;
    std::shared_ptr<const SampleAudio> audio;
    std::array<Voice,16> voices;
    std::array<bool,17> pedal{};
    juce::ADSR::Parameters envelope;
    juce::SmoothedValue<float> gain;
    double hostRate,pitch=1,keyTrack=1,crossfade=0;
    float velocityAmount=1;
    int first=0,end=0,loopFirst=0,loopEnd=0,root=60;
    uint64_t counter=0;
    bool tiny,reverse=false,loop=false,pingPong=false,invert=false,oneShot=false,gateHigh=false;
};
}
