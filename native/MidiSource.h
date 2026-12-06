#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>

namespace vstools {
// The MIDI bus stays polyphonic. Only the control outputs use last-note priority.
struct MidiSource {
    // CC port numbers are stable even when an earlier row is removed.
    enum { pitch, velocity, modwheel, pitchwheel, firstCC, portCount=firstCC+128 };
    struct Reading {
        std::array<int,portCount> values{};
        std::array<bool,portCount> active{};
    };
    struct Key { int channel, note, velocity; };
    std::array<Key,16*128> held{};
    int heldCount=0;
    std::array<int,portCount> values{};

    void reset(){
        heldCount=0;
        values.fill(0);
    }
    bool apply(const juce::MidiMessageMetadata& event){
        if(event.numBytes==1 && event.data[0]==0xff){reset();return false;}
        if(event.numBytes!=3 || event.data[1]>=128 || event.data[2]>=128)return false;
        const auto message=event.getMessage();
        const int channel=message.getChannel();
        if(message.isPitchWheel()){
            values[pitchwheel]=message.getPitchWheelValue()-8192;
        }else if(message.isController()){
            const int cc=message.getControllerNumber();
            if(message.isResetAllControllers())std::fill(values.begin()+modwheel,values.end(),0);
            values[cc==1?modwheel:firstCC+cc]=message.getControllerValue();
        }
        const bool hit=message.isNoteOn();
        const bool allOff=message.isAllNotesOff() || message.isAllSoundOff();
        if(!hit && !message.isNoteOff() && !allOff)return false;
        const int note=allOff?0:message.getNoteNumber();
        auto end=std::remove_if(held.begin(),held.begin()+heldCount,[&](const Key& key){
            return key.channel==channel && (allOff || key.note==note);
        });
        heldCount=int(end-held.begin());
        if(hit)held[heldCount++]={channel,note,message.getVelocity()};
        // Hold the last pitch and velocity through the release of an envelope.
        if(heldCount){
            values[pitch]=held[heldCount-1].note;
            values[velocity]=held[heldCount-1].velocity;
        }
        return hit;
    }
    float normalized(int port) const {
        const int value=values[port];
        if(port==pitchwheel)return value/(value<0?8192.f:8191.f);
        return value/127.f;
    }
};
}
