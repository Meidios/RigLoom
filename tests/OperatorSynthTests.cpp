#include "Chain.h"
#include <iostream>

std::unique_ptr<juce::AudioPluginInstance> loadBouncePlugin(const juce::File&, const juce::String&, bool instrument);

namespace {
using namespace vstools;
using Voice = std::array<uint8_t, 155>;

Voice makeVoice(int algorithm, bool multipleOperators) {
    Voice voice{};
    for (int op = 0; op < 6; ++op) {
        auto* p = voice.data() + 21 * op;
        const uint8_t envelope[]{99,75,60,65,99,99,99,0};
        std::copy(std::begin(envelope), std::end(envelope), p);
        p[15] = 5;
        p[16] = op == 5 ? 99 : multipleOperators ? 76 : 0;
        p[18] = op == 5 ? 1 : 2 + op % 2;
        p[20] = 7;
    }
    std::fill_n(voice.begin() + 130, 4, 50);
    voice[134] = (uint8_t) algorithm;
    voice[135] = multipleOperators ? 4 : 0;
    voice[136] = 1;
    voice[144] = 24;
    std::memcpy(voice.data() + 145, "QA Operator", 10);
    return voice;
}

std::array<uint8_t, 128> pack(const Voice& voice) {
    std::array<uint8_t, 128> packed{};
    for (int op = 0; op < 6; ++op) {
        const auto* p = voice.data() + 21 * op;
        auto* out = packed.data() + 17 * op;
        std::copy_n(p, 11, out);
        out[11] = (uint8_t) (p[11] | p[12] << 2);
        out[12] = (uint8_t) (p[13] | p[20] << 3);
        out[13] = (uint8_t) (p[14] | p[15] << 2);
        out[14] = p[16];
        out[15] = (uint8_t) (p[17] | p[18] << 1);
        out[16] = p[19];
    }
    std::copy_n(voice.begin() + 126, 9, packed.begin() + 102);
    packed[111] = (uint8_t)(voice[135] | voice[136] << 3);
    std::copy_n(voice.begin() + 137, 4, packed.begin() + 112);
    packed[116] = (uint8_t)(voice[141] | voice[142] << 1 | voice[143] << 4);
    std::copy_n(voice.begin() + 144, 11, packed.begin() + 117);
    return packed;
}

void writeSysex(MemoryOutputStream& out, const void* bytes, int length) {
    const uint8_t header[]{0xf0, 0x43, 0, (uint8_t)(length==4096?9:0), (uint8_t)(length>>7), (uint8_t)(length&127)};
    out.write(header, sizeof header);
    out.write(bytes, length);
    const auto* data = static_cast<const uint8_t*>(bytes);
    int sum = 0;
    for (int i = 0; i < length; ++i) sum += data[i];
    out.writeByte((char)((-sum)&127));out.writeByte((char)0xf7);
}

var importTestBanks() {
    MemoryOutputStream bulk, sysex;
    for (int algo = 0; algo < 32; ++algo) {
        const auto voice = pack(makeVoice(algo, true));
        bulk.write(voice.data(), voice.size());
    }
    writeSysex(sysex, bulk.getData(), (int) bulk.getDataSize());
    const auto sine = makeVoice(31, false);
    writeSysex(sysex, sine.data(), (int) sine.size());
    const auto import = [](const MemoryBlock& data) {
        return OperatorSynth::importSysex("Test Voices.syx", Base64::toBase64(data.getData(), data.getSize()));
    };
    auto banks = import(sysex.getMemoryBlock());
    require(banks.size()==2 && banks[0]["name"]==var("Test Voices 1") && banks[1]["name"]==var("Test Voices 2"),
            "Import a 32-voice cartridge and a single voice from the same SysEx file.");
    auto checksum = sysex.getMemoryBlock();
    static_cast<uint8_t*>(checksum.getData())[4102] ^= 1;
    bool rejected = false;
    try { import(checksum); } catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "Reject bad DX7 checksums before applying a patch.");
    require(import(bulk.getMemoryBlock())[0]["data"]==banks[0]["data"], "Raw VMEM and framed bulk decode identically.");
    return banks;
}

var patch(const var& banks, int bank=4, int port=0) {
    const auto node = object({{"id","fm"},{"kind","operatorFm"},{"operatorBank",bank},{"operatorBanks",banks}});
    return object({{"mods",Array<var>{node}},{"links",Array<var>{object({{"from","fm"},{"to","OUT"},{"fromPort",port}})}},
                   {"midiLinks",Array<var>{object({{"from","IN"},{"to","fm"}})}},{"controls",Array<var>{}},
                   {"positions",object({})}});
}

void send(OperatorSynth& synth, const MidiMessage& message) {
    synth.midi({message.getRawData(), message.getRawDataSize(), 0});
}

template<class Process>
AudioBuffer<float> render(int count, int block, const MidiBuffer& track, Process process) {
    AudioBuffer<float> result(2,count);
    result.clear();
    for (int start = 0; start < count; start += block) {
        const int size = jmin(block, count-start);
        AudioBuffer<float> audio(result.getArrayOfWritePointers(),2,start,size);
        MidiBuffer midi;
        midi.addEvents(track,start,size,-start);
        process(audio,midi);
    }
    return result;
}

AudioBuffer<float> render(Chain& chain, int count, int block, const MidiBuffer& track) {
    return render(count,block,track,[&](auto& audio,auto& midi){chain.process(audio,nullptr,false,&midi);});
}

double difference(const AudioBuffer<float>& a, const AudioBuffer<float>& b) {
    double peak = 0.;
    for (int ch=0; ch<2; ++ch)
        for (int i=0; i<a.getNumSamples(); ++i)
            peak=jmax(peak,std::abs((double)a.getSample(ch,i)-b.getSample(ch,i)));
    return peak;
}

double pitch(const AudioBuffer<float>& audio, int rate, int firstSample, int lastSample) {
    int crossings=0;double first=0.,last=0.;
    for (int i=firstSample;i<lastSample;++i) {
        const double a=audio.getSample(0,i-1),b=audio.getSample(0,i);
        if (a<=0. && b>0.) {
            last=i-1-a/(b-a);
            if (crossings++==0)first=last;
        }
    }
    return crossings>1?(crossings-1)*rate/(last-first):0.;
}

void verifyPrograms(const var& banks) {
    int count = 0;
    for (int bank = 0; bank < 4; ++bank) {
        OperatorSynth::Settings settings;settings.bank=bank;
        OperatorSynth synth(48000.,settings,banks,nullptr);
        for (int voice=0;voice<32;++voice) {
            synth.setParameter("operatorVoice",voice);
            synth.reset();
            send(synth,MidiMessage::noteOn(1,60,(uint8_t)120));
            float peak=0.f;
            for(int i=0;i<16000;++i) {
                const auto frame=synth.frame(false,false,true);
                require(std::isfinite(frame.audio) && std::isfinite(frame.vco), "FM program must produce finite output.");
                peak=jmax(peak,std::abs(frame.audio));
            }
            const auto reading=synth.status(synth.reading(true));
            require(peak>0.0001f && (bank!=3 || (int)reading["algorithm"]==voice),
                    "Render factory voice or DX7 algorithm "+String(bank)+" / "+String(voice));
            ++count;
        }
    }
    std::cout<<"Rendered "<<count<<" programs including all 32 DX7 algorithms.\n";
}

void verifyPitchAndRelease(const var& banks) {
    // Prepare a second instance at a different rate before playing the first.
    // A global sample-rate table would make this render go out of tune.
    double error=0.,earliest=1.,latest=0.;
    for(int rate:{32000,44100,48000,96000}) {
        Chain audio, otherBlock, raw, concurrent;
        audio.prepare(rate,127); audio.editPatch(patch(banks));
        otherBlock.prepare(rate,17); otherBlock.editPatch(patch(banks));
        raw.prepare(rate,257); raw.editPatch(patch(banks,4,1));
        concurrent.prepare(rate==96000?44100:96000,64); concurrent.editPatch(patch(banks));
        MidiBuffer track; track.addEvent(MidiMessage::noteOn(1,69,(uint8_t)120),37);
        track.addEvent(MidiMessage::noteOff(1,69),rate/4);
        const auto pcm=render(audio,rate,127,track),vco=render(raw,rate,257,track);
        require(pcm.getMagnitude(0,37)==0.f && pcm.getMagnitude(37,rate/8)>.05f && vco.getMagnitude(rate*3/4,rate/8)>.1f,
                "AUDIO begins at Note On. VCO stays available for an external release.");
        require(pcm.getMagnitude(rate*3/4,rate/8)<1.e-5f,"AUDIO releases to silence.");
        require(difference(pcm,render(otherBlock,rate,17,track))==0.,"Arbitrary host block boundaries preserve sample timing.");
        error=jmax(error,std::abs(pitch(pcm,rate,rate/8,rate/4)-440.),std::abs(pitch(vco,rate,rate/2,rate)-440.));
        const float steady=pcm.getRMSLevel(0,rate/8,rate/16);
        int crossing=rate/4;
        while(crossing+rate/100<rate && pcm.getRMSLevel(0,crossing,rate/100)>steady*.1f)crossing+=rate/1000;
        const double time=(double)(crossing-rate/4)/rate;
        earliest=jmin(earliest,time);latest=jmax(latest,time);
    }
    require(error<.02 && latest-earliest<.005, "A4 pitch and release timing are independent of host sample rate.");
    std::cout<<"A4 maximum error "<<error<<" Hz, release to -20 dB "<<earliest<<"–"<<latest<<" s.\n";
}

void verifyMidiAndMacros(const var& banks) {
    OperatorSynth::Settings settings;settings.bank=3;settings.voice=4;
    OperatorSynth synth(48000.,settings,banks,nullptr);
    auto play=[&](int samples) {
        float peak=0.f;
        for(int i=0;i<samples;++i)peak=jmax(peak,std::abs(synth.frame(false,false,true).audio));
        return peak;
    };
    for(int i=0;i<16;++i)send(synth,MidiMessage::noteOn(1,48+i,(uint8_t)100));
    require(play(2048)>.02f && synth.reading(true).voices==16,"Sixteen independently held voices render.");
    send(synth,MidiMessage::noteOn(2,69,(uint8_t)100));
    play(256);
    require(synth.reading(true).voices==16,"Voice stealing stays within sixteen voices.");
    send(synth,MidiMessage::allSoundOff(1));play(2000);
    require(synth.reading(true).voices==1,"All Sound Off is restricted to its MIDI channel.");
    send(synth,MidiMessage::controllerEvent(2,64,127));
    send(synth,MidiMessage::noteOff(2,69));
    require(play(48000)>.001f && synth.reading(true).voices==1,"Sustain keeps the released key active.");
    send(synth,MidiMessage::controllerEvent(2,64,0));play(48000);
    require(synth.reading(true).voices==0,"Releasing Sustain clears the voice after its envelope.");

    auto renderSelective=[&](double brightness,int feedback,int mute,int velocity) {
        auto s=settings;s.brightness=brightness;s.feedback=feedback;s.muteMask=mute;
        OperatorSynth voice(48000.,s,banks,nullptr);
        send(voice,MidiMessage::noteOn(1,60,(uint8_t)velocity));
        AudioBuffer<float> audio(2,6000);
        for(int i=0;i<audio.getNumSamples();++i){
            const auto sample=voice.frame(false,false,false).audio;
            audio.setSample(0,i,sample);audio.setSample(1,i,sample);
        }
        return audio;
    };
    const auto normal=renderSelective(0,0,0,120);
    require(difference(normal,renderSelective(1,0,0,120))>.003, "Brightness changes modulator output.");
    require(difference(normal,renderSelective(0,3,0,120))>.003, "Feedback changes the selected algorithm.");
    require(difference(normal,renderSelective(0,0,0,45))>.01, "The patch responds to MIDI velocity sensitivity.");
    require(renderSelective(0,0,63,120).getMagnitude(0,6000)==0.f, "Muting all six operators silences AUDIO.");
}

void verifyRoutingAndRestore(const File& bundle, const var& banks) {
    auto model=patch(banks,3,1);
    auto* synth=model["mods"][0].getDynamicObject();
    synth->setProperty("operatorVoice",4);synth->setProperty("operatorTune",.371924);
    synth->setProperty("brightness",.137285);synth->setProperty("muteMask",2);
    model["mods"].getArray()->add(object({{"id","gain"},{"kind","gain"}}));
    model["links"].getArray()->clear();
    model["links"].getArray()->add(object({{"from","fm"},{"to","gain"},{"fromPort",1}}));
    model["links"].getArray()->add(object({{"from","gain"},{"to","OUT"}}));
    model["mods"].getArray()->add(object({{"id","lfo"},{"kind","lfo"},{"rate",2.5},{"bipolar",true}}));
    model.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([
        {"from":"fm","to":"gain","key":"amplitude","depth":1},{"from":"lfo","to":"fm","key":"brightness","depth":0.36}
    ])"));
    Chain chain;chain.prepare(48000,127);chain.editPatch(model);
    auto doc=chain.snapshot("Operator test");
    require(doc->getIntAttribute("version")==38,"Operator snapshots use v38.");
    Chain reopened;reopened.prepare(48000,17);reopened.restore(*doc);
    const auto saved=reopened.patch();
    require(saved["mods"][0]["operatorBanks"][1]["data"]==banks[1]["data"] && (int)saved["mods"][0]["muteMask"]==2
            && std::abs((double)saved["mods"][0]["operatorTune"]-.371924)<1.e-10 && saved["modRoutes"].size()==2
            && (int)saved["links"][0]["fromPort"]==1,"Restore the imported DX7 bank, selection, full precision, mute and routing.");

    MidiBuffer track;track.addEvent(MidiMessage::noteOn(1,66,(uint8_t)115),39);
    track.addEvent(MidiMessage::pitchWheel(1,16383),6001);
    track.addEvent(MidiMessage::noteOff(1,66),10000);
    const auto expected=render(reopened,48000,17,track);
    require(difference(expected,render(chain,48000,127,track))==0. && expected.getMagnitude(1000,6000)>.015f
            && expected.getMagnitude(42000,6000)<.001f,"ENV opens the external VCA and closes it after the DX7 release.");
    auto plugin=loadBouncePlugin(bundle,doc->toString(),true);
    plugin->setNonRealtime(true);plugin->prepareToPlay(48000,127);
    MemoryBlock state;plugin->getStateInformation(state);
    auto restored=loadBouncePlugin(bundle,Chain{}.snapshot("Empty")->toString(),true);
    restored->setStateInformation(state.getData(),(int)state.getSize());
    restored->setNonRealtime(true);restored->prepareToPlay(48000,257);
    const auto hosted=render(48000,257,track,[&](auto& audio,auto& midi){restored->processBlock(audio,midi);});
    require(restored->getTotalNumInputChannels()==0 && difference(expected,hosted)<1.e-6,"Instrument VST3 state can recall and render the embedded bank.");

    auto triggered=patch(banks);
    triggered["midiLinks"].getArray()->clear();
    triggered["mods"][0].getDynamicObject()->setProperty("gates",Array<var>{"clock"});
    triggered["mods"].getArray()->add(object({{"id","clock"},{"kind","trigger"},{"unit","hz"},{"rate",8.},{"width",.1}}));
    Chain trigger;trigger.prepare(48000,127);trigger.editPatch(triggered.clone());
    require(!(bool)trigger.exportConnections()["blocked"],"A Trigger provides a valid source without MIDI.");
    require(render(trigger,12000,127,{}).getMagnitude(0,12000)>.01f,"A Trigger plays the configured root note.");
    triggered["mods"][0].getDynamicObject()->setProperty("bypass",true);
    trigger.editPatch(triggered);
    require(render(trigger,1000,127,{}).getMagnitude(0,1000)==0.f,"Bypass silences the instrument and clears its ENV.");
}
}

void testOperatorSynth(const File& bundle) {
    const auto banks=importTestBanks();
    verifyPrograms(banks);
    verifyPitchAndRelease(banks);
    verifyMidiAndMacros(banks);
    verifyRoutingAndRestore(bundle,banks);
}
