#include "Chain.h"
#include <iostream>

std::unique_ptr<juce::AudioPluginInstance> loadBouncePlugin(const juce::File&,const juce::String&,bool instrument);
void testClassicEffects(const juce::File& bundle);

namespace {
using namespace vstools;
constexpr double rate=48000.;
constexpr double tau=MathConstants<double>::twoPi;

std::unique_ptr<PatchModule> module(const char* name,const var& settings=object({}),double sampleRate=rate) {
    return makePatchModule(*patchModuleType(name),sampleRate,settings);
}

void verifyBand() {
    auto band=module("harmonicBand");
    double clean=0,other=0;
    for(int i=0;i<48000;++i){
        const auto sine=.75f*(float)std::sin(tau*223.*i/rate);
        const auto out=band->frame({sine,sine});
        if(i>32000){
            clean+=std::abs(out.audio[1].left);
            other+=std::abs(out.audio[2].left);
            require(std::isfinite(out.audio[0].left),"Band output must be finite.");
        }
    }
    const auto plot=band->reading();
    require(plot.mode==1 && std::abs(plot.level-223.)<1.2 && clean>2300. && other<clean*.09,
        "Band tracks input pitch and isolates the fundamental's output.");
    band->set("bandAuto",0.);
    band->set("bandHz",165.38427);
    band->set("bandEnable1",0.);
    for(int i=0;i<720;++i)band->frame({.1f,.1f});
    require(band->reading().mode==0 && std::abs(band->reading().level-165.38427)<.001
        && band->frame({.1f,.1f}).audio[1].left==0.f,"Manual tune and band bypass.");
    std::cout<<"Band: followed "<<plot.level<<" Hz; Band B/A leakage "<<(other/clean)<<".\n";
}

void verifySpace() {
    double length[2]{};
    for(int mode=0;mode<2;++mode){
        auto crystal=module("crystal",object({{"crystalMode",mode},{"crystalFeedback",.27},{"crystalMix",1.}}));
        double difference=0,total=0,weighted=0;
        for(int i=0;i<(int)rate*2;++i){
            const auto result=crystal->frame({i==0?1.f:0.f,0.f});
            const auto a=result.audio[1].left,b=result.audio[2].left,c=result.audio[3].left,d=result.audio[4].left;
            const auto energy=std::abs(a)+std::abs(b)+std::abs(c)+std::abs(d);
            weighted+=energy*i;total+=energy;difference+=std::abs(a-b)+std::abs(c-d);
        }
        require(total>.3 && difference>.13*total,"Crystal listeners have distinct impulse responses.");
        length[mode]=weighted/(rate*total);
        crystal->strike(0,.7f);
        float ping=0.f;
        for(int i=0;i<24000;++i)ping=jmax(ping,std::abs(crystal->frame({}).audio[0].left));
        require(ping>.012f,"Crystal Ping produces a resonant output with no audio input.");
    }
    require(length[1]>length[0]*4.,"Crystal Delay stretches the geometry in time.");
    double minTail=100.;
    for(int room=0;room<12;++room){
        auto cistern=module("cistern",object({{"cisternSpace",room},{"roomMix",1.}}),24000.);
        const auto plan=cistern->reading();
        require(plan.count==264 && std::count_if(plan.data.begin()+8,plan.data.begin()+264,[](float v){return v>0;})>=6,
            "Each Cistern room has a usable geometry plan.");
        double tail=0,late=0,stereo=0;
        for(int i=0;i<36000;++i){
            ModuleInput input;
            if(i==0)input.left=.8f;
            if(i==12000)cistern->set("roomFreeze",1.);
            if(i==22000 && room==3){cistern->set("roomFreeze",0.);cistern->set("cisternSpace",8.);}
            const auto out=cistern->frame(input).audio[0];
            require(std::isfinite(out.left)&&std::isfinite(out.right),"Cistern feedback must remain finite.");
            if(i>8000 && i<12000){
                tail+=std::abs(out.left);stereo+=std::abs(out.left-out.right);
            }
            if(i>28000)late+=std::abs(out.left);
        }
        require(tail>.0005 && late>.0003 && stereo>.0002,"Cistern preserves stereo reflection and a late tail.");
        require(cistern->reading().mode==(room==3?8:room),"Cistern can switch spaces while processing.");
        require(cistern->reading().position==(room==3?0.f:1.f),"Cistern Freeze is reflected in runtime state.");
        minTail=jmin(minTail,late);
    }
    std::cout<<"Spatial: Crystal measured "<<length[0]<<" / "<<length[1]<<" s energy centroids; all 12 rooms rendered, minimum frozen tail L1 "<<minTail<<".\n";
}

void verifyStrings() {
    for(const auto* name:{"loom","slide"}){
        auto strings=module(name);
        std::array<double,9> energy{};
        const auto& type=strings->type;
        for(int i=0;i<24000;++i){
            ModuleInput in;
            if(i==0){in.hits=8;in.gates=8;}
            if(i==3500){in.hits=16;in.gates=16;}
            if(i==7000){in.hits=1;in.gates=1;}
            if(i==12500 && type.kind==PatchModuleKind::slide)strings->set("slidePosition",12.);
            const auto frame=strings->frame(in);
            for(size_t p=0;p<type.audio.size();++p)energy[p]+=std::abs(frame.audio[p].left);
        }
        for(size_t p=0;p<type.audio.size();++p)require(energy[p]>.08,"The string voice exposes all of its audio outputs.");
        if(type.kind==PatchModuleKind::slide){
            const auto reading=strings->reading();
            require(reading.position==12.f && std::abs(reading.data[1]-261.626f)<1.6f,"Slide moves C3 near C4 with a +12 st bar.");
        }else {
            for(int i=0;i<4;++i){
                auto exciter=module(name,object({{"loomExcite",i}}));
                exciter->strike(3,.8f);
                double level=0.;
                for(int s=0;s<14000;++s)level+=std::abs(exciter->frame({}).audio[1].left);
                require(level>.05,"All four Loom exciters are audible.");
            }
        }
        std::cout<<type.name<<": all "<<type.audio.size()<<" outputs active; mix L1 "<<energy[0]<<".\n";
    }
}

void verifySpatialResponse() {
    auto room=module("cistern",object({{"roomMix",0.}}));
    const auto dry=room->frame({.5f,-.25f}).audio[0];
    require(dry.left==.5f && dry.right==-.25f,"The dry path of a new Cistern stays time aligned.");
    auto direct=module("cistern",object({{"roomMix",0.},{"roomDirect",true}}));
    float delayed=0.f;
    for(int i=0;i<10000;++i){
        const auto x=direct->frame({i==0?.5f:0.f,0.f}).audio[0];
        if(i==0)require(x.left==0.f,"Room Direct Sound preserves propagation time.");
        delayed=jmax(delayed,std::abs(x.left));
    }
    require(delayed>.01f,"The traced room direct sound remains available.");

    auto held=module("cistern",object({{"roomMix",1.}}));
    auto control=module("cistern",object({{"roomMix",1.}}));
    double first=0.,last=0.,side=0.,mid=0.;
    for(int i=0;i<144000;++i){
        const bool freeze=i>=24000 && i<120000;
        ModuleInput in;
        in.gates=freeze?1:0;
        if(i==0)in.left=in.right=.6f;
        const auto reference=control->frame(in).audio[0];
        if(freeze)in.left=.2f*(float)std::sin(tau*613.*i/rate);
        const auto out=held->frame(in).audio[0];
        require(out.left==reference.left && out.right==reference.right,"Freeze rejects new input, including after thaw.");
        const double power=out.left*out.left+out.right*out.right;
        if(i>=36000 && i<60000)first+=power;
        if(i>=96000 && i<120000)last+=power;
        if(i>=9000 && i<24000){
            side+=square(out.left-out.right);mid+=square(out.left+out.right);
        }
    }
    require(first>1.e-5 && last>.7*first && last<1.3*first,"Freeze holds energy without runaway or treble interpolation losses.");
    require(side>.2*mid && mid>.2*side,"The late field is wide and still folds down to mono.");

    for(double sr:{44100.,48000.,96000.}) {
        auto delay=module("crystal",object({{"crystalMix",1.},{"crystalMode",1},{"crystalTimeMs",315.},
            {"crystalFeedback",.64},{"crystalEchoes",14}}),sr);
        int onset=-1;
        for(int i=0;i<(int)(sr*.33);++i){
            const auto x=delay->frame({i==0?1.f:0.f,0.f}).audio[0];
            if(std::abs(x.left)+std::abs(x.right)>1.e-6f){onset=i;break;}
        }
        require(std::abs(onset-sr*.315)<1.1,"Delay Time sets the first wet arrival, including the tail and unpitched feedback.");
    }
    for(const int pitch:{0,1,5,7,8}){
        auto chamber=module("crystal",object({{"crystalMix",1.},{"crystalSize",.06},{"crystalEchoes",96},
            {"crystalDamp",.01},{"crystalTail",1.},{"crystalFeedback",.92},{"crystalRepeatPitch",pitch}}));
        float peak=0.f,late=0.f;
        for(int i=0;i<144000;++i){
            const auto ph=tau*110.*i/rate;
            const float x=i<48000?(float)(.2*std::sin(ph)+.1*std::sin(3.*ph)+.09*std::sin(6.*ph)):0.f;
            const auto y=chamber->frame({x,x}).audio[0];
            require(std::isfinite(y.left) && std::isfinite(y.right),"Maximum Crystal feedback must stay finite.");
            peak=jmax(peak,std::abs(y.left),std::abs(y.right));
            if(i>134400)late=jmax(late,std::abs(y.left),std::abs(y.right));
        }
        require(peak<1.f && late<.025f,"Short paths with high feedback must decay after input stops.");
    }
    auto hot=module("crystal",object({{"crystalMix",1.},{"crystalEchoes",96},{"crystalFeedback",.92},{"crystalDamp",.01}}));
    for(int i=0;i<96000;++i){
        const auto y=hot->frame({i==0?1.f:0.f,i==0?1.f:0.f}).audio[0];
        if(i>72000)require(std::abs(y.left)+std::abs(y.right)<.001f,"No DC build-up in the unpitched feedback return.");
    }
    std::cout<<"Spatial response: dry / direct timing, stereo, Freeze isolation, Delay onset and maximum feedback passed.\n";
}

void verifySequencers() {
    auto trace=module("paperTrace",object({{"traceLength",1},{"traceSlew",0.}}),8000.);
    require(trace->draw(1,{0,-.75f},{.5f,.7f},1.f),"Trace draws into a lane.");
    trace->draw(1,{.5f,.7f},{1,-.75f},1.f);
    auto node=object({{"traceLength",1},{"traceSlew",0.}});
    trace->save(node);
    auto copy=module("paperTrace",node,8000.);
    int loops=0,turns=0;float min=1,max=-1;
    for(int i=0;i<10000;++i){
        const auto a=trace->frame({}),b=copy->frame({});
        require(std::abs(a.values[1]-b.values[1])<.00005f && a.values[0]==0.f
            && a.values[1]==a.values[5],"Trace reloads the drawn lane and preserves independent Offset output.");
        min=jmin(min,a.values[1]);max=jmax(max,a.values[1]);
        if(a.hits&1)++loops;
        if(a.hits&4)++turns;
    }
    require(min<-.55f && max>.55f && loops==2 && turns>=2,"Trace emits CV, loop and slope events.");
    const auto before=trace->reading().position;
    trace->set("traceReverse",1.);
    for(int i=0;i<500;++i)trace->frame({});
    require(trace->reading().position<before,"Trace reverses continuous playback.");
    std::cout<<"Trace: four independent value/offset/ink groups, "<<loops<<" loops and "<<turns<<" slope events.\n";
    for(int shape=0;shape<3;++shape){
        const auto settings=object({{"wakeShape",shape},{"wakeGridSize",0},{"wakeNotes",1},{"wakeRate",32.}});
        auto a=module("wake",settings,8000.),b=module("wake",settings,8000.);
        int gates=0,crashes=0;
        for(int i=0;i<32000;++i){
            const auto left=a->frame({}),right=b->frame({});
            require(left.values==right.values && left.gates==right.gates && left.hits==right.hits,"Wake uses a deterministic seed and clock.");
            if(left.hits&15)++gates;
            if(left.hits&240)++crashes;
        }
        require(gates>=65 && crashes>=1 && a->reading().mode==shape,"Wake steps and crashes on all three grids.");
        std::cout<<"Wake grid "<<shape<<": "<<gates<<" note steps, "<<crashes<<" crash steps.\n";
    }
}

var sampleTable() {
    constexpr int frameSize=256;
    MemoryOutputStream wav;
    wav.write("RIFF",4);wav.writeInt(0);wav.write("WAVE",4);
    wav.write("fmt ",4);wav.writeInt(16);wav.writeShort(1);wav.writeShort(1);
    wav.writeInt(48000);wav.writeInt(96000);wav.writeShort(2);wav.writeShort(16);
    wav.write("wt3d",4);wav.writeInt(28);wav.writeInt(1);wav.writeInt(frameSize);
    wav.writeInt(2);wav.writeInt(2);wav.writeInt(2);wav.writeInt(0);wav.writeInt(0);
    wav.write("data",4);wav.writeInt(8*frameSize*2);
    for(int n=0;n<8;++n)for(int i=0;i<frameSize;++i){
        const auto phase=tau*i/frameSize;
        const auto sample=.64*std::sin(phase)+.19*std::sin(phase*(n+2));
        wav.writeShort((short)std::lround(sample*32767.));
    }
    const auto length=(int)wav.getDataSize()-8;
    wav.setPosition(4);wav.writeInt(length);
    auto data=Base64::toBase64(wav.getData(),wav.getDataSize());
    const auto asset=importStrataWave("Regression Volume.wav",data,0,false);
    require((int)asset["columns"]==2 && (int)asset["rows"]==2 && (int)asset["layers"]==2
        && (int)asset["frameSize"]==frameSize,"Strata reads WAV wt3d metadata.");
    bool rejected=false;
    try{importStrataWave("Bad.wav","ZmFrZQ==",256,false);}catch(const std::runtime_error&){rejected=true;}
    require(rejected,"Reject invalid WAV before a project edit.");
    return asset;
}

template<class Process>
AudioBuffer<float> render(int count,int block,const MidiBuffer& notes,Process&& process) {
    AudioBuffer<float> result(2,count);
    result.clear();
    for(int i=0;i<count;i+=block){
        const int samples=jmin(count-i,block);
        AudioBuffer<float> audio(result.getArrayOfWritePointers(),2,i,samples);
        MidiBuffer events;events.addEvents(notes,i,samples,-i);
        process(audio,events);
    }
    return result;
}

double error(const AudioBuffer<float>& a,const AudioBuffer<float>& b) {
    double difference=0.;
    for(int ch=0;ch<a.getNumChannels();++ch)for(int i=0;i<a.getNumSamples();++i)
        difference=jmax(difference,(double)std::abs(a.getSample(ch,i)-b.getSample(ch,i)));
    return difference;
}

void verifyTextureEffects() {
    const std::pair<const char*,int> processors[]{{"clouds",4},{"typhoon",8},{"mesoTyphoon",9},{"typhoonUnified",11}};
    for(const auto& [kind,modes]:processors){
        for(const auto sampleRate:{44100.,48000.,96000.}){
            auto stimulus=[&](int i){return i<0?ModuleInput{}:ModuleInput{
                .64f*(float)std::sin(tau*19733.*i/sampleRate),.31f*(float)std::cos(tau*1093.*i/sampleRate)};};
            for(int mode=0;mode<modes;++mode){
                auto dry=module(kind,object({{"textureMode",mode},{"textureMix",0.},{"textureWetGain",24.},
                                             {"textureQuality",mode%4},{"textureFreeze",true}}),sampleRate);
                for(int i=0;i<2048;++i){
                    auto input=stimulus(i);input.hits=i==12;input.gates=i>12;
                    const auto out=dry->frame(input).audio[0];
                    const auto expected=stimulus(i-dry->latency());
                    require(out.left==expected.left && out.right==expected.right,
                            String(kind)+" at Mix 0% must match the latency-aligned unfiltered stereo input.");
                }
                require(dry->reading().level>.55f,"The output meter follows the dry signal even with wet trim and Freeze.");
            }
            auto texture=module(kind,object({}),sampleRate);
            texture->set("textureMix",1.);
            texture->set("texturePosition",0.);
            texture->set("textureDensity",.8);
            for(int mode=0;mode<modes;++mode){
                texture->set("textureMode",mode);
                texture->set("textureQuality",mode%4);
                texture->set("textureFreeze",0.);
                double energy=0.;
                // Stretch and spectral modes need time to fill the native-rate buffer.
                for(int i=0;i<(int)(2.5*sampleRate);++i){
                    const int period=(int)(sampleRate/8);
                    const auto sine=.3f*(float)std::sin(tau*223.*i/sampleRate);
                    ModuleInput input{sine,.75f*sine};
                    input.hits=i>sampleRate && i%period==0;input.gates=i%period<period/2;
                    if(i==(int)(1.1*sampleRate))texture->strike(0,1.f);
                    const auto out=texture->frame(input).audio[0];
                    require(std::isfinite(out.left)&&std::isfinite(out.right),"Texture modes must emit finite stereo audio.");
                    energy+=std::abs(out.left)+std::abs(out.right);
                }
                require(energy>1. && texture->reading().mode==mode,
                        String(kind)+" did not render mode "+String(mode)+" at "+String(sampleRate)+" Hz. Energy: "+String(energy));
            }
            texture->set("textureMode",0.);
            texture->set("textureFreeze",1.);
            for(int i=0;i<1000;++i)texture->frame({});
            require(texture->reading().position==1.f,"Freeze updates the firmware state and monitor.");
            texture->reset();
            ModuleInput bypass; bypass.bypassed=true;
            for(int i=0;i<=texture->latency();++i){
                bypass.left=i==0?1.f:0.f;
                require(texture->frame(bypass).audio[0].left==(i==texture->latency()?1.f:0.f),
                    "Texture bypass remains aligned with the graph latency.");
            }
        }
    }
    auto measure=[](double mix,double gain){
        auto texture=module("typhoonUnified",object({{"textureMix",mix},{"textureWetGain",gain}}));
        double inputPower=0.,wetPower=0.;
        for(int i=0;i<144000;++i){
            const auto left=.2f*(float)std::sin(tau*223.*i/rate);
            const auto right=.12f*(float)std::sin(tau*619.*i/rate);
            const auto out=texture->frame({left,right}).audio[0];
            if(i>=96000){inputPower+=left*left+right*right;wetPower+=out.left*out.left+out.right*out.right;}
        }
        require(wetPower>.01,"Default Typhoon Density produces wet grains without an external trigger.");
        return 10.*std::log10(wetPower/inputPower);
    };
    const auto defaultMix=measure(.5,0.),defaultWet=measure(1.,0.),boostedWet=measure(1.,6.);
    require(std::abs(boostedWet-defaultWet-6.)<.005,"Wet Gain compensates the wet path by the requested dB.");
    std::cout<<"Textures: 0 dB dry, Typhoon Mix 50% "<<defaultMix<<" dB, wet "<<defaultWet<<" dB, Wet Gain +6 dB gives "<<boostedWet
             <<" dB. Legacy modes, all 11 Typhoon modes, Freeze, stereo and bypass at 44.1, 48 and 96 kHz.\n";
}

void verifyAmetista() {
    auto reverb=module("ametista",object({{"amMix",1.},{"amPreDelay",60.},{"amDecay",2.},{"amChimes",0.},{"amShimmer",.6}}));
    double early=0,late=0,side=0;
    for(int i=0;i<96000;++i){
        if(i==18000)reverb->set("amFreeze",1.);
        const auto out=reverb->frame({i==0?.85f:0.f,0.f}).audio[0];
        require(std::isfinite(out.left)&&std::isfinite(out.right),"Ametista must emit finite stereo audio.");
        if(i<2880)early+=std::abs(out.left)+std::abs(out.right);
        if(i>48000)late+=std::abs(out.left)+std::abs(out.right);
        side+=std::abs(out.left-out.right);
    }
    require(early<1.e-6 && late>.001 && side>.05 && reverb->reading().position>.99f,
            "Ametista predelay, stereo tail and Crystallize.");
    auto bells=module("ametista",object({{"amMix",1.},{"amChimes",1.},{"amChimeLevel",.8}}));
    MidiBuffer notes;notes.addEvent(MidiMessage::noteOn(1,69,.9f),0);
    bells->midi(*notes.cbegin());
    float peak=0;
    for(int i=0;i<4000;++i)peak=jmax(peak,std::abs(bells->frame({}).audio[0].left));
    require(peak>.05f,"MIDI can excite tuned Ametista chimes without program audio.");
    auto tuned=module("ametista",object({{"amMix",1.},{"amPreDelay",500.},{"amChimes",1.},{"amChimeLevel",1.}}));
    peak=0;
    for(int i=0;i<4000;++i){
        const auto mono=.25f*(float)std::sin(tau*330.*i/rate);
        peak=jmax(peak,std::abs(tuned->frame({mono,mono}).audio[0].left));
    }
    require(peak>.025f,"Audio pitch can excite tuned chimes before the reverb's predelay.");
    std::cout<<"Ametista: stereo predelay, Crystallize, MIDI and audio-tuned chimes.\n";
}

void verifySpectralDynamics() {
    for(int window:{0,5,9}){
        auto flat=module("spectralCompressor",object({{"specWindow",window},{"specDown",1.},{"specUp",1.},{"specMix",.43}}));
        const int delay=flat->latency();
        float maximumError=0;
        auto signal=[](int i){return i<0?0.f:.31f*(float)std::sin(tau*481.*i/rate);};
        for(int i=0;i<delay+10000;++i){
            ModuleInput input{signal(i),0};
            input.bypassed=(i/3000)%2!=0;
            const auto result=flat->frame(input).audio[0];
            maximumError=std::max(maximumError,std::abs(result.left-signal(i-delay)));
            require(std::abs(result.right)<1.e-7,"Spectral processing preserves channel isolation.");
        }
        require(maximumError<.00005f,"FFT reconstruction, dry/wet and bypass have the same sample delay.");
    }
    const auto model=object({{"specMode",0},{"specWindow",5},{"specOverlap",2},{"specSlope",0.},{"specCurve",0.},{"specThreshold",-25.},
        {"specDown",8.},{"specUp",4.},{"specUpLimit",18.},{"specAttack",10.},{"specRelease",100.},
        {"specDownKnee",6.},{"specUpKnee",6.},{"specMix",1.},{"specGain",0.}});
    auto spectral=module("spectralCompressor",model);
    constexpr int settlingSamples=(int)rate*3/4, measureSamples=(int)rate/4;
    constexpr std::array inputPeak{.8,.015};
    const auto measureGains=[&](float sideLeft,float sideRight,bool connected=true){
        std::array<double,2> energy{};
        for(int i=0;i<settlingSamples+measureSamples;++i){
            const auto sine=(float)std::sin(tau*750.*i/rate);
            ModuleInput input{(float)inputPeak[0]*sine,(float)inputPeak[1]*sine};
            input.hasSidechain=connected;input.sideLeft=sideLeft*sine;input.sideRight=sideRight*sine;
            const auto result=spectral->frame(input).audio[0];
            if(i>=settlingSamples){
                energy[0]+=result.left*result.left;
                energy[1]+=result.right*result.right;
            }
        }
        return std::array{Decibels::gainToDecibels(std::sqrt(2.*energy[0]/measureSamples)/inputPeak[0]),
            Decibels::gainToDecibels(std::sqrt(2.*energy[1]/measureSamples)/inputPeak[1])};
    };
    const auto requireGains=[](const String& label,const std::array<double,2>& measured,
                               const std::array<double,2>& expected,double tolerance=.5){
        for(size_t channel=0;channel<measured.size();++channel){
            require(std::abs(measured[channel]-expected[channel])<=tolerance,
                label+" "+(channel==0?"left":"right")+" gain: expected "+String(expected[channel],3)
                +" dB, measured "+String(measured[channel],3)+" dB.");
        }
    };
    // The Hann-windowed tone lands on bin 32. Its reconstructed gain is the linear
    // average of the center and adjacent bin gains, weighted 2/3 and 1/3 respectively.
    constexpr float quietSide=.004f,loudSide=.45f;
    const auto internal=measureGains(quietSide,loudSide);
    requireGains("Internal",internal,{-18.0,10.4});
    spectral->set("specMode",1.);
    requireGains("Sidechain Match",measureGains(quietSide,loudSide),{-30.6,18.0});
    const auto plot=spectral->reading();
    require(plot.mode==1 && plot.position==1.f && plot.count==288,"The plot reports a connected Sidechain Match detector.");

    spectral->set("specMode",2.);
    const auto bothCompressed=measureGains(loudSide,loudSide);
    requireGains("Sidechain Compress, both sides above threshold",bothCompressed,{-13.7,-13.7});
    requireGains("Sidechain Compress, only left above threshold",measureGains(loudSide,quietSide),{bothCompressed[0],0.},.01);
    requireGains("Sidechain Compress, only right above threshold",measureGains(quietSide,loudSide),{0.,bothCompressed[1]},.01);
    require(spectral->reading().position==1.f,"The Sidechain Compress detector reports the connected sidechain.");
    requireGains("Sidechain Compress, sidechain disconnected",measureGains(0.f,0.f,false),internal,.01);
    const auto disconnected=spectral->reading();
    require(disconnected.mode==2 && disconnected.position==0.f,"Disconnecting the sidechain preserves the selected detector mode.");
    std::cout<<"Spectral Compressor: 64–32768 FFT reconstruction, bypass latency, stereo sidechain match, independent compression and Internal fallback.\n";
}

void verifyTextureSnapshot(const File& bundle) {
    auto model=JSON::parse(R"({
        "controls":[],"positions":{},"mods":[
            {"id":"a","kind":"clouds","textureMode":2,"textureFreeze":true},
            {"id":"b","kind":"typhoon","textureMode":7,"textureQuality":2},
            {"id":"c","kind":"mesoTyphoon","textureMode":6,"mesoFuzz":0.67123},
            {"id":"d","kind":"ametista","amInterval":3,"amFreeze":true,"amChimes":1.0},
            {"id":"e","kind":"spectralCompressor","specWindow":6,"specMode":1}
        ],
        "links":[{"from":"IN","to":"a"},{"from":"a","to":"b"},{"from":"b","to":"c"},{"from":"c","to":"d"},
                 {"from":"d","to":"e"},{"from":"IN","to":"e","toPort":1},{"from":"e","to":"OUT"}],
        "midiLinks":[{"from":"IN","to":"d"}]
    })");
    Chain chain;chain.prepare(rate,127);chain.editPatch(model);
    const auto snapshot=chain.snapshot("Built-in effects");
    require(snapshot->getIntAttribute("version")==49,"New effects use the v49 snapshot version.");
    Chain copy;copy.prepare(rate,257);copy.restore(*snapshot);
    for(const char* key:{"mods","links","midiLinks"})
        require(JSON::toString(chain.patch()[key])==JSON::toString(copy.patch()[key]),"Snapshot restores effect parameters and routes.");
    require(chain.latency()==4096+3*50 && copy.latency()==chain.latency(),"Graph reports restored FFT and firmware buffering latency.");
    auto run=[](Chain& graph,int block){
        MidiBuffer notes;notes.addEvent(MidiMessage::noteOn(1,53,.8f),0);
        int position=0;
        return render(24000,block,notes,[&](auto& audio,auto& events){
            for(int i=0;i<audio.getNumSamples();++i,++position){
                audio.setSample(0,i,.26f*(float)std::sin(tau*381.*position/rate));
                audio.setSample(1,i,.13f*(float)std::sin(tau*622.*position/rate));
            }
            graph.process(audio,nullptr,false,&events);
        });
    };
    const auto original=run(chain,127);
    require(original.getMagnitude(0,24000)>.001f && error(original,run(copy,257))<1.e-6,
        "Restored effects are audible and deterministic across host block sizes.");
    auto edited=copy.patch().clone();
    edited["mods"][4].getDynamicObject()->setProperty("specWindow",5);
    copy.editPatch(edited);
    require(copy.latency()==2048+3*50,"Changing FFT window refreshes graph latency.");

    const auto legacy=copy.patch();
    require(builtinBinding(legacy["mods"][1],"textureMode").spec->high==7
            && builtinBinding(legacy["mods"][2],"textureMode").spec->high==8,"Old mode mapping ranges remain intact.");
    auto merged=copy.patch();
    merged["mods"].getArray()->set(1,object({{"id","b"},{"kind","typhoonUnified"},{"textureMode",8},
        {"mesoFuzz",.67123},{"textureWetGain",4.125}}));
    chain.editPatch(merged);
    const auto updated=chain.snapshot("Typhoon");
    require(updated->getIntAttribute("version")==53,"Merged Typhoon snapshots use v53.");
    copy.restore(*updated);
    for(const char* key:{"mods","links","midiLinks"})
        require(JSON::toString(chain.patch()[key])==JSON::toString(copy.patch()[key]),"v53 preserves Typhoon mode, exact wet trim and wiring.");
    if(bundle!=File{}){
        auto fx=loadBouncePlugin(bundle,updated->toString(),false);
        fx->prepareToPlay(rate,257);
        MidiBuffer notes;notes.addEvent(MidiMessage::noteOn(1,53,.8f),0);
        int position=0;
        const auto hosted=render(24000,257,notes,[&](auto& audio,auto& events){
            for(int i=0;i<audio.getNumSamples();++i,++position){
                audio.setSample(0,i,.26f*(float)std::sin(tau*381.*position/rate));
                audio.setSample(1,i,.13f*(float)std::sin(tau*622.*position/rate));
            }
            fx->processBlock(audio,events);
        });
        require(error(run(copy,127),hosted)<1.e-5,"The packaged VST3 restores the unified Typhoon and its gain.");
    }
    std::cout<<"Effects: parameters and stereo sidechain/MIDI routing restored through the snapshot.\n";
}

void verifyStringResponse(const File& bundle) {
    for(const auto* kind:{"loom","slide"}) {
        auto def=JSON::parse(R"({
            "controls":[],"positions":{},"mods":[{"id":"s","kind":"loom"}],
            "links":[{"from":"s","to":"OUT"}],"midiLinks":[{"from":"IN","to":"s"}]
        })");
        def["mods"][0].getDynamicObject()->setProperty("kind",kind);
        Chain chain;chain.prepare(rate,127);chain.editPatch(def);
        auto run=[](Chain& graph,int block) {
            return render(24000,block,{},[&](auto& audio,auto& notes){graph.process(audio,nullptr,false,&notes);});
        };
        chain.strikePatchModule("s",0,1.f);
        const auto first=run(chain,127);
        require(first.getMagnitude(0,480)>.01f && first.getMagnitude(0,24000)<1.f,
            "A strum requested before the first audio block survives MIDI setup.");
        Chain copy;copy.prepare(rate,257);copy.restore(*chain.snapshot("Strings"));
        copy.strikePatchModule("s",0,1.f);
        require(error(first,run(copy,257))<1.e-6,"Snapshot recall preserves the first manual strike at another block size.");

        auto clock=module(kind,object({{"stringAuto",true}}));
        ModuleInput external;external.connected=2;
        for(int i=0;i<16000;++i)require(clock->frame(external).audio[0].left==0.f,"A patched Clock replaces Auto.");
        external.hits=2;clock->frame(external);external.hits=0;
        float peak=0.f;
        for(int i=0;i<480;++i)peak=jmax(peak,std::abs(clock->frame(external).audio[0].left));
        require(peak>.01f,"The first external clock pulse is audible.");
        clock->reset();peak=0.f;
        for(int i=0;i<480;++i)peak=jmax(peak,std::abs(clock->frame({}).audio[0].left));
        require(peak>.01f,"Auto plays immediately with no cable.");
        clock->reset();clock->set("stringDensity",0.);
        for(int i=0;i<16000;++i)require(clock->frame({}).audio[0].left==0.f,"Zero density stays silent.");

        double quietest=1.e9,loudest=0.;
        for(int phase=0;phase<8;++phase) {
            auto roll=module(kind,object({{"slideVibrato",0.}}));
            const int retrigger=(int)std::round((13.+phase/8.)*rate/130.8128);
            double power=0.;
            for(int i=0;i<9600;++i) {
                if(i==0 || i==retrigger)roll->strike(3,.9f);
                const auto y=roll->frame({}).audio[0];
                if(i>=6000)power+=square(y.left)+square(y.right);
            }
            quietest=jmin(quietest,power);loudest=jmax(loudest,power);
        }
        require(quietest>.1 && loudest<1.45*quietest,"A repeated pick remains audible at any phase of the previous vibration.");

        for(double sr:{44100.,48000.,96000.}) {
            const auto note=[&](uint8_t velocity,int key,double decay) {
                auto strings=module(kind,object({{"stringDecay",decay},{"slideVibrato",0.}}),sr);
                const uint8_t on[]={0x90,(uint8_t)key,velocity};
                strings->midi({on,3,0});
                double power=0.,re=0.,im=0.;
                const double freq=440.*std::exp2((key-69.)/12.);
                for(int i=0;i<(int)(sr*.35);++i){
                    const auto out=strings->frame({}).audio[0];
                    const auto x=.5*(out.left+out.right);
                    if(i>=sr*.1){
                        power+=x*x;re+=x*std::cos(tau*freq*i/sr);im+=x*std::sin(tau*freq*i/sr);
                    }
                }
                const double rms=std::sqrt(power/(sr*.25));
                if(decay>1.)require(std::hypot(re,im)/(sr*.25)>.22*rms,"The requested fundamental survives damping.");
                return rms;
            };
            const auto loud=note(110,60,3.5);
            require(loud>.015 && loud>2.*note(36,60,3.5) && loud>4.*note(110,60,.18)
                && note(110,72,3.5)>.012,"MIDI velocity, decay and the upper register remain playable.");
        }
    }
    auto loom=module("loom",object({{"loomOn1",false},{"stringAuto",true}}));
    float peak=0.f;
    for(int i=0;i<500;++i)peak=jmax(peak,std::abs(loom->frame({}).audio[0].left));
    require(peak>.01f,"Auto finds a playable string when the first lane is muted.");

    auto patch=JSON::parse(R"({
        "controls":[],"positions":{},
        "mods":[{"id":"a","kind":"loom"},{"id":"b","kind":"slide"},
                {"id":"c","kind":"crystal","crystalFeedback":0.61},{"id":"r","kind":"cistern","roomDirect":true}],
        "midiLinks":[{"from":"IN","to":"a"},{"from":"IN","to":"b"}],
        "links":[{"from":"a","to":"c","toPort":1},{"from":"b","to":"c","toPort":2},
                 {"from":"c","to":"r"},{"from":"r","to":"OUT"}]
    })");
    Chain chain;chain.prepare(rate,127);chain.editPatch(patch);
    const auto state=chain.snapshot("String and space");
    auto plugin=loadBouncePlugin(bundle,state->toString(),true);
    plugin->setNonRealtime(true);plugin->prepareToPlay(rate,257);
    MidiBuffer midi;
    midi.addEvent(MidiMessage::noteOn(1,60,(uint8_t)96),51);
    midi.addEvent(MidiMessage::noteOff(1,60),12001);
    const auto expected=render(48000,127,midi,[&](auto& audio,auto& notes){chain.process(audio,nullptr,false,&notes);});
    const auto actual=render(48000,257,midi,[&](auto& audio,auto& notes){plugin->processBlock(audio,notes);});
    require(expected.getMagnitude(0,48000)>.01f && error(actual,expected)<1.e-5,
        "Both strings routed through Crystal and Cistern recall identically in the VST3 instrument.");
    std::cout<<"String and space: first strike, retriggers, velocity, clock and VST3 recall delta "<<error(actual,expected)<<".\n";
}

void verifyModuleAudioInputs() {
    for(const auto* kind:{"crystal","cistern"}){
        const auto run=[&](int port,int channel,int block) {
            const auto def=object({{"id","space"},{"kind",kind},{"crystalMix",1.},{"roomMix",1.}});
            Chain source;
            source.prepare(rate,block);
            source.editPatch(object({{"controls",Array<var>{}},{"positions",object({})},{"mods",Array<var>{def}},
                {"links",Array<var>{object({{"from","IN"},{"to","space"},{"toPort",port}}),object({{"from","space"},{"to","OUT"}})}}}));
            const auto snapshot=source.snapshot(kind);
            require(snapshot->getIntAttribute("version")== (port?42:39),"Only numbered spatial inputs require v42.");
            Chain copy;
            copy.prepare(rate,block);
            copy.restore(*snapshot);
            require((int)copy.patch()["links"][0]["toPort"]==port,"The spatial source index survives recall.");
            bool first=true;
            return render(24000,block,{},[&](auto& audio,auto& notes) {
                if(first)for(int c=0;c<2;++c)if(port || c==channel)audio.setSample(c,0,.7f);
                first=false;
                copy.process(audio,nullptr,false,&notes);
            });
        };
        const auto a=run(1,0,127),b=run(2,1,127);
        require(error(a,b)>.002,"The independent spatial sources reach different positions.");
        require(error(a,run(0,0,257))<1.e-7 && error(b,run(0,1,257))<1.e-7,
            "Dedicated mono jacks and the matching stereo channels give the same spatial response.");
    }
    std::cout<<"Crystal and Cistern: both source ports match the legacy stereo channels and recall with v42.\n";
}

void verifyBandGateRouting() {
    auto definition=JSON::parse(R"({
        "controls":[],"positions":{},
        "mods":[{"id":"clock","kind":"trigger","mode":"free","unit":"hz","rate":4},
                {"id":"band","kind":"harmonicBand","bandAuto":false,"bandHz":128,"bandEnable2":false,
                 "gates":[{"from":"clock","toPort":1}]}],
        "links":[{"from":"IN","to":"band"},{"from":"band","fromPort":2,"to":"OUT"}]
    })");
    Chain chain;
    chain.prepare(rate,127);
    chain.editPatch(definition);
    const auto snapshot=chain.snapshot("Band B Enable");
    require(snapshot->getIntAttribute("version")==42,"A Band Enable Gate requires v42.");
    chain.restore(*snapshot);
    auto renderBand=[&] {
        int frame=0;
        return render(12000,127,{},[&](auto& audio,auto& notes){
            for(int i=0;i<audio.getNumSamples();++i,++frame) {
                const auto sample=(float)(.5*std::sin(tau*256.*frame/rate));
                audio.setSample(0,i,sample);audio.setSample(1,i,sample);
            }
            chain.process(audio,nullptr,false,&notes);
        });
    };
    const auto gated=renderBand();
    require(gated.getMagnitude(1500,3000)>.03f && gated.getMagnitude(10800,1000)<1.e-6f,
        "A patched Enable Gate opens Band B even with the manual switch off, and closes on low.");
    definition["mods"][1].getDynamicObject()->setProperty("gates",Array<var>{});
    chain.editPatch(definition);
    chain.restore(*chain.snapshot("Band B Manual"));
    require(renderBand().getMagnitude(0,12000)==0.f,"Disconnect returns Band B to its saved Enable switch.");
    std::cout<<"Band: numbered Enable Gate overrides its switch while patched and releases when disconnected.\n";
}

void verifyArpeggiator(const File& bundle) {
    using Note=std::array<int,4>; // sample, channel, pitch, attack velocity or zero
    using Notes=std::vector<Note>;
    auto settings=object({{"id","arp"},{"kind","arpeggiator"},{"arpStyle",0},{"arpSync",false},{"arpTime",10.}});
    auto link=[](String from,String to){return object({{"from",from},{"to",to}});};
    auto definition=object({{"mods",Array<var>{object({{"id","keys"},{"kind","midi"}}),settings}},
        {"positions",object({})},{"controls",Array<var>{}},{"links",Array<var>{}},
        {"midiLinks",Array<var>{link("keys","arp"),link("arp","OUT")}}});
    const auto chord=[](std::initializer_list<int> notes,int offset=0){
        MidiBuffer events;
        for(int n:notes)events.addEvent(MidiMessage::noteOn(3,n,(uint8)96),offset);
        return events;
    };
    using Process=std::function<void(AudioBuffer<float>&,MidiBuffer&)>;
    const auto capture=[&](int length,int block,const MidiBuffer& input,const Process& process){
        int time=0;
        Notes notes;
        render(length,block,input,[&](auto& audio,auto& midi){
            process(audio,midi);
            for(const auto e:midi){
                auto m=e.getMessage();
                if(m.isNoteOnOrOff())notes.push_back({time+e.samplePosition,m.getChannel(),m.getNoteNumber(),m.getVelocity()});
            }
            time+=audio.getNumSamples();
        });
        return notes;
    };
    Chain arp(true,true);arp.prepare(rate,127);
    auto run=[&](auto& audio,auto& midi){arp.process(audio,nullptr,false,&midi);};
    const auto configure=[&](const var& properties){
        auto model=definition.clone();
        auto& device=model["mods"][1];
        for(const auto& p:properties.getDynamicObject()->getProperties())
            device.getDynamicObject()->setProperty(p.name,p.value);
        arp.editPatch(model);
        arp.restore(*arp.snapshot("Arpeggiator"));
    };
    const auto pitches=[](const Notes& notes){
        std::vector<int> result;
        for(auto n:notes)if(n[3])result.push_back(n[2]);
        return result;
    };
    const std::vector<int> expected[]{
        {60,64,67,72},{72,67,64,60},{60,64,67,72,67,64},{72,67,64,60,64,67},
        {60,64,67,72,72,67,64,60},{72,67,64,60,60,64,67,72},
        {60,72,64,67},{67,64,72,60},{60,72,64,67,64,72},
        {60,72,64,72,67,72},{60,72,64,72,67,72,64,72},
        {60,64,60,67,60,72},{60,64,60,67,60,72,60,67},{67,60,72,64}
    };
    const auto notes=chord({67,60,72,64});
    for(int style=0;style<18;++style){
        configure(object({{"arpStyle",style}}));
        if(style<14){
            const auto pattern=expected[style];
            require(pitches(capture(480*(int)pattern.size(),79,notes,run))==pattern,"Arpeggiator order "+String(style));
        }else if(style==14){
            auto events=capture(243,127,notes,run);
            require(events.size()==8 && events[3][0]==0 && events[4][0]==240,"Chord Trigger releases all four voices.");
        }else{
            auto p=pitches(capture(480*16,71,notes,run));
            require(p.size()==16,"Random arpeggio length.");
            for(int i=0;i<16;i+=4){
                std::vector<int> group(p.begin()+i,p.begin()+i+4);
                if(style==17)require(std::equal(group.begin(),group.end(),p.begin()),"Random Once repeats the same order.");
                std::sort(group.begin(),group.end());
                if(style>=16)require(group==expected[0],"Shuffle must use all notes before repeating.");
                for(int n:group)require(std::count(expected[0].begin(),expected[0].end(),n)==1,"Random uses held keys only.");
            }
        }
    }
    configure(object({{"arpGate",1.5},{"arpOffset",1},{"arpSteps",1},{"arpDistance",-12},{"arpRepeats",1}}));
    auto snapshot=arp.snapshot("Legato");
    require(snapshot->getIntAttribute("version")==45 && !(bool)arp.exportConnections()["blocked"],"MIDI effect snapshot and export.");
    auto pair=chord({60,67},13);
    const auto reference=capture(3150,127,pair,run);
    require(reference==Notes{{13,3,67,96},{493,3,60,96},{733,3,67,0},{973,3,55,96},
        {1213,3,60,0},{1453,3,48,96},{1693,3,55,0},{2173,3,48,0}},"Sample offsets, overlapping Gate and finite repeats.");
    auto host=loadBouncePlugin(bundle,snapshot->toString(),false);
    host->prepareToPlay(rate,257);
    const auto bounced=capture(3150,257,pair,[&](auto& audio,auto& midi){host->processBlock(audio,midi);});
    require(reference==bounced,"VST3 restores and renders the same arpeggio at another block size.");
    host->releaseResources();
    configure(object({{"arpScale",0},{"arpRoot",2},{"arpSteps",3},{"arpDegrees",1}}));
    require(pitches(capture(1920,107,chord({62}),run))==std::vector<int>{62,64,66,67},"D major diatonic steps.");
    configure(object({{"arpVelocity",true},{"arpTarget",0},{"arpDecay",20.},{"arpRetrigger",1},{"arpVelRetrig",true}}));
    auto attack=chord({64});attack.addEvent(MidiMessage::noteOn(3,60,(uint8)96),710);
    auto fade=capture(2200,31,attack,run);
    require(fade.size()==8 && fade[2][3]==48 && fade[3][0]==710 && fade[3][3]==96 && fade[6][3]==48,
        "Velocity restarts at Note retrigger and reaches silence.");
    for(const auto& row:beatGrid){
        configure(object({{"arpSync",true},{"arpRate",row.rate},{"arpInterval",row.interval},{"arpGate",.25}}));
        const int samples=roundToInt(24000.*beatLength(row.value));
        auto events=capture(samples+2,127,chord({64}),run);
        require(events.size()==3 && std::abs(events[2][0]-samples)<=1,"ARP timing: "+String(row.label)+row.modifier);
    }
    configure(object({{"arpSync",true},{"arpRate",7},{"arpGroove",2},{"arpGate",.03}}));
    auto legacy=arp.snapshot("Fixed Swing");
    auto* body=legacy->getChildByName("Patch");
    auto oldPatch=JSON::parse(body->getAllSubText());
    oldPatch["mods"][1].getDynamicObject()->removeProperty("arpSwing");
    body->deleteAllChildElements();body->addTextElement(JSON::toString(oldPatch,true));
    arp.restore(*legacy);
    require((double)arp.patch()["mods"][1]["arpSwing"]==.6,"Older snapshots retain the original Swing amount.");
    auto groove=capture(12100,37,notes,run);
    require(groove.size()==5 && groove[1][0]==180 && groove[2][0]==7200 && groove[4][0]==12000,
        "Swing 16 preserves quarter-note time and three percent gate.");
    for(int mode=1;mode<=3;++mode){
        const int grid=24000>>mode;
        for(double amount:{0.,.3,.6,1.}){
            configure(object({{"arpSync",true},{"arpRate",13-3*mode},{"arpGroove",mode},{"arpSwing",amount}}));
            const auto events=capture(2*grid+1,113,notes,run);
            require(events.size()==5 && events[0][0]==0 && events[2][0]==grid+roundToInt(grid*amount/3.)
                && events[4][0]==2*grid,"Swing moves the offbeat and preserves the pair length.");
        }
    }
    configure(object({{"arpTime",125.},{"arpGroove",0},{"arpSwing",1.}}));
    auto straight=capture(6001,71,notes,run);
    require(straight.size()==3 && straight[2][0]==6000,"Straight ignores the stored Swing amount.");
    configure(object({{"arpTime",125.},{"arpGroove",2},{"arpSwing",.75}}));
    auto freeSwing=capture(7501,71,notes,run);
    require(freeSwing.size()==3 && freeSwing[2][0]==7500,"Free timing uses the same Swing amount.");
    configure(object({{"arpSync",true},{"arpRate",7},{"arpGroove",2},{"arpSwing",0.}}));
    auto mapped=arp.patch().clone();
    mapped.getDynamicObject()->setProperty("modRoutes",Array<var>{
        object({{"from","keys"},{"fromPort",2},{"to","arp"},{"key","arpSwing"},{"depth",1.}})});
    arp.editPatch(mapped);
    MidiBuffer motion=notes;
    motion.addEvent(MidiMessage::controllerEvent(3,1,127),0);
    motion.addEvent(MidiMessage::controllerEvent(3,1,0),4000);
    auto live=capture(24001,97,motion,run);
    require(live.size()==9 && live[2][0]==8000 && live[4][0]==12000 && live[6][0]==18000 && live[8][0]==24000,
        "Modwheel can change Swing mid-pair without shifting subsequent downbeats.");
    configure(object({{"arpRetrigger",2},{"arpInterval",0},{"arpRepeats",1}}));
    BlockPlayHead head;head.position.setIsPlaying(true);head.position.setBpm(100.);
    head.position.setPpqPosition(0.);
    auto transport=[&](auto& audio,auto& midi){
        arp.process(audio,&head,false,&midi);
        head.position.setPpqPosition(*head.position.getPpqPosition()+audio.getNumSamples()/28800.);
    };
    auto timed=capture(7300,127,chord({64}),transport);
    require(timed.size()==3 && timed.back()[0]==7200,"Beat retrigger follows host PPQ and tempo.");
    head.position.setIsPlaying(false);
    require(capture(600,100,{},transport)==Notes{{0,3,64,0}},"Transport stop releases the last arpeggiated note.");
    configure(object({{"arpHold",true}}));
    MidiBuffer hold=chord({60,67});
    hold.addEvent(MidiMessage::noteOff(3,60),57);hold.addEvent(MidiMessage::noteOff(3,67),58);
    hold.addEvent(MidiMessage::noteOn(3,70,(uint8)96),871);
    hold.addEvent(MidiMessage::noteOff(3,70),912);
    require(pitches(capture(1560,91,hold,run))==std::vector<int>{60,67,70,70},"Hold and replacement chord.");
    auto changed=arp.patch().clone();
    changed["mods"][1].getDynamicObject()->setProperty("arpGate",.75);
    arp.editPatch(changed);
    require(pitches(capture(480,91,{},run))==std::vector<int>{70},"Changing Gate keeps the held chord.");
    changed=arp.patch().clone();changed["mods"][1].getDynamicObject()->setProperty("bypass",true);arp.editPatch(changed);
    auto bypass=chord({60,62},11);bypass.addEvent(MidiMessage::noteOff(3,60),33);
    auto direct=capture(650,101,bypass,run);
    require(pitches(direct)==std::vector<int>{60,62} && direct.back()==Note{33,3,60,0},"Bypass passes notes without arpeggiation.");
    configure(object({}));
    AudioBuffer<float> audio(2,97);audio.clear();
    MidiBuffer controls;
    controls.addEvent(MidiMessage::controllerEvent(6,74,63),31);
    controls.addEvent(MidiMessage::pitchWheel(11,14720),36);
    controls.addEvent(MidiMessage::channelPressureChange(15,98),71);
    const auto original=controls;
    run(audio,controls);
    auto ref=original.cbegin();
    for(const auto event:controls)if(event.samplePosition>0){
        require(ref!=original.cend(),"No extra MIDI controls.");
        const auto before=*ref++;
        require(event.samplePosition==before.samplePosition && event.numBytes==before.numBytes &&
            std::memcmp(event.data,before.data,event.numBytes)==0,"CC, pitch bend and pressure preserve channel and sample.");
    }
    require(ref==original.cend(),"All controllers reach the instrument.");
    auto held=chord({67});run(audio,held);
    MidiBuffer pedal;pedal.addEvent(MidiMessage::controllerEvent(3,64,127),0);run(audio,pedal);
    arp.resetTimeEffects();pedal.clear();run(audio,pedal);
    require(std::any_of(pedal.begin(),pedal.end(),[](auto e){
        return e.getMessage().isSustainPedalOff() && e.getMessage().getChannel()==3;
    }),"Host reset releases the sustain pedal on its original channel.");
    held=chord({67});run(audio,held);
    auto disconnected=arp.patch().clone();disconnected["midiLinks"].getArray()->remove(0);arp.editPatch(disconnected);
    held.clear();run(audio,held);
    require(std::any_of(held.begin(),held.end(),[](auto e){return e.getMessage().isAllNotesOff();})
        && capture(1200,97,{},run).empty(),"Removing MIDI input releases all voices and stops the pattern.");

    auto song=definition.clone();
    song["mods"].getArray()->set(1,object({{"id","arp"},{"kind","arpeggiator"},{"arpStyle",2},{"arpSteps",1},
        {"arpGroove",2},{"arpGate",.42},{"arpVelocity",true},{"arpTarget",55},{"arpDecay",1750.}}));
    song["mods"].getArray()->add(object({{"id","osc"},{"kind","osc"}}));
    song["midiLinks"].getArray()->set(1,link("arp","osc"));
    song["links"].getArray()->add(link("osc","OUT"));
    arp.editPatch(song);
    require(!(bool)arp.exportConnections()["blocked"],"The instrument has a host MIDI path through the Arpeggiator.");
    auto synth=loadBouncePlugin(bundle,arp.snapshot("Arpeggiated OSC")->toString(),true);
    synth->prepareToPlay(rate,257);
    MidiBuffer phrase;
    const int chords[][4]={{50,57,60,65},{46,53,57,62},{53,57,60,67},{48,55,62,64}};
    for(int bar=0;bar<4;++bar)for(int note:chords[bar]){
        phrase.addEvent(MidiMessage::noteOn(1,note,(uint8)100),96000*bar+19);
        phrase.addEvent(MidiMessage::noteOff(1,note),96000*bar+93500);
    }
    const auto audioOut=render(384000,257,phrase,[&](auto& output,auto& events){synth->processBlock(output,events);});
    for(int bar=0;bar<4;++bar){
        const int start=96000*bar;
        require(audioOut.getMagnitude(start,19)==0 && audioOut.getMagnitude(start+19,2400)>.001f
            && audioOut.getMagnitude(start+4600,2600)<1.e-6f && audioOut.getMagnitude(start+7300,1800)>.001f,
            "Instrument VST3 renders the OSC attacks, swing and Gate gaps after recall.");
    }
    synth->releaseResources();
    std::cout<<"Arpeggiator: 18 styles, VST3 recall, host timing, Gate, Hold, scale, velocity, bypass and MIDI routing.\n";
}

void verifyWakeMidiRouting(const File& bundle) {
    using Note=std::array<int,4>;
    const auto wake=object({{"id","wake"},{"kind","wake"},{"wakeRate",24.},{"wakeNotes",1}});
    auto definition=object({{"mods",Array<var>{wake}},{"positions",object({})},{"controls",Array<var>{}},
        {"links",Array<var>{}},{"midiLinks",Array<var>{object({{"from","wake"},{"to","OUT"}})}}});
    Chain chain;
    chain.prepare(rate,127);
    chain.editPatch(definition);
    const auto snapshot=chain.snapshot("Wake to MIDI OUT");
    const auto connectionCheck=chain.exportConnections();
    require(snapshot->getIntAttribute("version")==42 && !(bool)connectionCheck["blocked"] && connectionCheck["issues"].size()==0,
        "Wake can be saved as a MIDI-only patch.");
    const auto renderNotes=[&](auto&& process,int block) {
        std::vector<Note> result;
        int offset=0;
        render(48000,block,{},[&](auto& audio,auto& midi) {
            process(audio,midi);
            for(const auto event:midi) {
                const auto note=event.getMessage();
                if(note.isNoteOnOrOff())result.push_back({offset+event.samplePosition,note.getChannel(),note.getNoteNumber(),note.isNoteOn()?1:0});
            }
            offset+=audio.getNumSamples();
        });
        return result;
    };
    const auto run=[&](auto& audio,auto& midi){chain.process(audio,nullptr,false,&midi);};
    const auto sound=renderNotes(run,127);
    auto probe=module("wake",wake);
    std::vector<Note> expected;
    std::array<int,4> active{-1,-1,-1,-1};
    for(int i=0;i<(int)rate;++i){
        const auto signals=probe->frame({});
        for(int lane=0;lane<4;++lane){
            const auto bit=1u<<lane;
            const bool gate=(signals.gates&bit)!=0;
            if(active[lane]>=0 && (!gate || (signals.hits&bit))) {
                expected.push_back({i,lane+1,active[lane],0});active[lane]=-1;
            }
            if(gate && active[lane]<0) {
                active[lane]=roundToInt(signals.values[lane]*127.f);
                expected.push_back({i,lane+1,active[lane],1});
            }
        }
    }
    require(sound==expected && sound.size()>100,"MIDI All follows the four Wake Pitch/Gate pairs sample by sample.");
    auto host=loadBouncePlugin(bundle,snapshot->toString(),false);
    host->setNonRealtime(true);host->prepareToPlay(rate,257);
    require(renderNotes([&](auto& audio,auto& midi){host->processBlock(audio,midi);},257)==sound,
        "The VST3 emits the same Wake notes at a different host block size.");

    definition.getDynamicObject()->setProperty("midiLinks",Array<var>{
        object({{"from","wake"},{"to","OUT"},{"fromPort",1}}),object({{"from","wake"},{"to","OUT"},{"fromPort",3}})});
    chain.editPatch(definition);
    chain.restore(*chain.snapshot("Two Wake MIDI lanes"));
    std::vector<Note> lanes;
    for(const auto& note:sound)if(note[1]==1 || note[1]==3)lanes.push_back(note);
    require(renderNotes(run,73)==lanes && !lanes.empty(),"Two numbered MIDI cables preserve only their selected channels.");
    auto overlap=definition.clone();
    overlap["midiLinks"].getArray()->add(object({{"from","wake"},{"to","OUT"}}));
    bool rejected=false;
    try{chain.editPatch(overlap);}catch(const std::runtime_error&){rejected=true;}
    require(rejected && chain.patch()["midiLinks"].size()==2,"MIDI All cannot duplicate existing numbered routes to the same destination.");

    chain.restore(*snapshot);
    MidiBuffer actions;
    AudioBuffer<float> audio(2,1);
    audio.clear();run(audio,actions);
    const auto held=std::count_if(actions.cbegin(),actions.cend(),[](const MidiMessageMetadata& event){
        return event.getMessage().isNoteOn();
    });
    require(held>0,"Wake has held notes for bypass and disconnect tests.");
    auto bypassed=chain.patch().clone();
    bypassed["mods"][0].getDynamicObject()->setProperty("bypass",true);
    chain.editPatch(bypassed);
    actions.clear();audio.clear();run(audio,actions);
    require(actions.getNumEvents()==held
        && std::all_of(actions.cbegin(),actions.cend(),[](const MidiMessageMetadata& e){return e.getMessage().isNoteOff();}),
        "Bypassing Wake releases all currently sounding notes.");
    chain.restore(*snapshot);
    actions.clear();audio.clear();run(audio,actions);
    auto disconnected=chain.patch().clone();
    disconnected.getDynamicObject()->setProperty("midiLinks",Array<var>{});
    chain.editPatch(disconnected);
    actions.clear();audio.clear();run(audio,actions);
    require(std::any_of(actions.cbegin(),actions.cend(),[](const MidiMessageMetadata& e){return e.getMessage().isAllNotesOff();}),
        "Disconnecting Wake from the host flushes held MIDI notes.");

    auto instrument=JSON::parse(R"({
        "controls":[],"positions":{},
        "mods":[{"id":"wake","kind":"wake","wakeRate":24,"wakeNotes":1},{"id":"op","kind":"operatorFm"}],
        "midiLinks":[{"from":"wake","fromPort":2,"to":"op"}],
        "links":[{"from":"op","to":"OUT"}]
    })");
    chain.editPatch(instrument);
    const auto connected=chain.snapshot("Wake MIDI 2 to Operator");
    chain.restore(*connected);
    require(!(bool)chain.exportConnections()["blocked"],"Wake counts as a MIDI input for Operator.");
    const auto play=render(24000,127,{},run);
    require(play.getMagnitude(0,24000)>.003f,"Operator plays from a numbered Wake MIDI output without host notes.");
    const auto copy=chain.copyNodes(object({{"wake",object({{"x",0},{"y",0}})},{"op",object({{"x",400},{"y",0}})}}));
    chain.pasteNodes(copy,{0,500},var{});
    require(chain.patch()["midiLinks"].size()==2 && (int)chain.patch()["midiLinks"][1]["fromPort"]==2,
        "Duplicating a Wake patch keeps the selected MIDI lane.");
    std::cout<<"Wake: " <<sound.size()<<" verified MIDI events, numbered routing, VST3 host output, Operator, bypass and disconnect.\n";
}

constexpr int crystalProbeFrames=96000;

float crystalProbe(int frame) {
    constexpr int duration=3072;
    if(frame>=duration)return 0.f;
    const auto envelope=std::sin(MathConstants<double>::pi*frame/duration);
    return (float)(.16*envelope*envelope*std::sin(tau*512.*frame/rate));
}

AudioBuffer<float> renderCrystalProbe(int pitch,double feedback,double tail) {
    auto crystal=module("crystal",object({{"crystalMode",1},{"crystalTimeMs",420.},{"crystalEchoes",24},
        {"crystalMix",1.},{"crystalRepeatPitch",pitch},{"crystalFeedback",feedback},
        {"crystalDamp",.08},{"crystalTail",tail}}));
    AudioBuffer<float> audio(4,crystalProbeFrames);
    for(int i=0;i<crystalProbeFrames;++i) {
        const auto frame=crystal->frame({crystalProbe(i),0.f});
        for(int q=0;q<4;++q)audio.setSample(q,i,frame.audio[q+1].left);
    }
    return audio;
}

double repeatBandPeak(const AudioBuffer<float>& wet,const AudioBuffer<float>& early,double hz,int fromMs,int toMs) {
    const int frames=hz<400?1536:768;
    std::vector<std::array<double,2>> sinusoid((size_t)frames);
    double sum=0.;
    for(int i=0;i<frames;++i) {
        const auto window=.5-.5*std::cos(tau*i/(frames-1));
        const auto phase=tau*hz*i/rate;
        sinusoid[(size_t)i]={window*std::cos(phase),window*std::sin(phase)};
        sum+=window;
    }
    double peak=0.;
    for(int offset=48*fromMs;offset+frames<=48*toMs;offset+=192)for(int q=0;q<4;++q) {
        const auto* returns=wet.getReadPointer(q,offset);
        const auto* reflection=early.getReadPointer(q,offset);
        double x=0.,y=0.;
        for(int i=0;i<frames;++i) {
            const auto sample=returns[i]-reflection[i];
            x+=sample*sinusoid[(size_t)i][0];
            y+=sample*sinusoid[(size_t)i][1];
        }
        peak=jmax(peak,2.*std::hypot(x,y)/sum);
    }
    return peak;
}

void verifyCrystalRepeatPitch(const File& bundle) {
    const auto clean=renderCrystalProbe(0,0.,0.);
    const auto noFeedback=renderCrystalProbe(5,0.,0.);
    require(error(clean,noFeedback)==0.,"Repeat Pitch leaves early reflections alone when Feedback is zero.");
    const auto repeats=renderCrystalProbe(5,.82,0.);
    require(error(repeats,clean)>.01,"Repeat Pitch produces an independent feedback return.");
    const auto down=renderCrystalProbe(7,.82,0.);
    const auto verifyPasses=[&](const auto& audio,double firstHz,double secondHz) {
        const auto first=repeatBandPeak(audio,clean,firstHz,230,415);
        const auto premature=repeatBandPeak(audio,clean,secondHz,230,415);
        const auto second=repeatBandPeak(audio,clean,secondHz,510,730);
        require(first>.01 && second>.006 && second>4.*premature && second<first,
            "Each trip through the feedback line applies the selected interval again.");
    };
    verifyPasses(repeats,1024.,2048.);
    verifyPasses(down,256.,128.);
    const auto full=renderCrystalProbe(5,.82,.48);
    const auto tail=renderCrystalProbe(7,0.,.48);
    double tailError=0.;
    for(int q=0;q<4;++q)for(int i=0;i<crystalProbeFrames;++i) {
        const auto fullTail=full.getSample(q,i)-repeats.getSample(q,i);
        const auto cleanTail=tail.getSample(q,i)-clean.getSample(q,i);
        tailError=jmax(tailError,(double)std::abs(fullTail-cleanTail));
    }
    require(error(tail,clean)>.0001 && tailError<1.e-7,
        "Feedback and Repeat Pitch do not change the independent tail on the pitched path.");

    auto live=module("crystal",object({{"crystalMix",1.},{"crystalTail",0.},
        {"crystalFeedback",.82},{"crystalRepeatPitch",5}}));
    for(int i=0;i<8000;++i)live->frame({crystalProbe(i),0.f});
    live->set("crystalRepeatPitch",0.);
    live->set("crystalFeedback",0.);
    for(int i=0;i<12000;++i)live->frame({});
    live->set("crystalRepeatPitch",5.);
    live->set("crystalFeedback",.82);
    for(int i=0;i<12000;++i) {
        const auto frame=live->frame({});
        for(int q=1;q<=4;++q)require(std::abs(frame.audio[q].left)<1.e-7f,"Re-enabling does not replay the old feedback buffer.");
    }

    auto definition=JSON::parse(R"({
        "controls":[],"positions":{},
        "mods":[{"id":"repeat","kind":"crystal","crystalMode":1,"crystalTimeMs":420,
                 "crystalEchoes":24,"crystalFeedback":0.82,"crystalMix":1,"crystalTail":0}],
        "links":[{"from":"IN","to":"repeat"},{"from":"repeat","to":"OUT"}]
    })");
    Chain chain;
    chain.prepare(rate,127);
    chain.editPatch(definition);
    const auto legacy=chain.snapshot("Crystal without Repeat Pitch");
    require(legacy->getIntAttribute("version")==39,"A Crystal patch with the legacy feedback mode uses v39.");
    Chain recalled;
    recalled.prepare(rate,257);
    recalled.restore(*legacy);
    const auto probe=[](auto&& run,int block) {
        int offset=0;
        return render(crystalProbeFrames,block,{},[&](auto& audio,auto& notes) {
            for(int i=0;i<audio.getNumSamples();++i)audio.setSample(0,i,crystalProbe(offset+i));
            offset+=audio.getNumSamples();
            run(audio,notes);
        });
    };
    const auto play=[&](Chain& target,int block) {
        return probe([&](auto& audio,auto& notes) { target.process(audio,nullptr,false,&notes); },block);
    };
    require(error(play(chain,127),play(recalled,257))<1.e-7,"v39 recalls the unpitched Crystal response.");

    auto* crystal=definition["mods"][0].getDynamicObject();
    crystal->setProperty("crystalRepeatPitch",8);
    crystal->setProperty("crystalRepeatSeed",493137);
    chain.editPatch(definition);
    const auto snapshot=chain.snapshot("Crystal Random Repeat Pitch");
    require(snapshot->getIntAttribute("version")==41,"A Crystal patch with Repeat Pitch uses v41.");
    chain.restore(*snapshot);
    recalled.restore(*snapshot);
    const auto restoredSettings=recalled.patch()["mods"][0];
    require((int)restoredSettings["crystalRepeatPitch"]==8 && (int)restoredSettings["crystalRepeatSeed"]==493137,
        "Crystal restores the saved Repeat Pitch selection and Random seed.");
    const auto first=play(chain,127),restored=play(recalled,257);
    require(error(first,restored)<1.e-7,"Crystal Random is deterministic after restore across audio block sizes.");
    crystal->setProperty("crystalRepeatSeed",793172);
    recalled.editPatch(definition);
    const auto rerolled=recalled.snapshot("Crystal Re-roll");
    recalled.restore(*rerolled);
    require(error(first,play(recalled,257))>.003,"Re-rolling changes the held intervals in the audio.");

    auto plugin=loadBouncePlugin(bundle,snapshot->toString(),false);
    MemoryBlock state;
    plugin->getStateInformation(state);
    auto host=loadBouncePlugin(bundle,legacy->toString(),false);
    host->setStateInformation(state.getData(),(int)state.getSize());
    host->setNonRealtime(true);
    host->prepareToPlay(rate,257);
    const auto hosted=probe([&](auto& audio,auto& notes) { host->processBlock(audio,notes); },257);
    require(error(first,hosted)<1.e-6,"The effect VST3 restores the same Crystal Random sound from host state.");
    std::cout<<"Crystal Repeat Pitch: up/down feedback transposition, isolated early and tail, Random re-roll and v39/v41 VST3 recall; tail delta "<<tailError<<".\n";
}

void verifyGraph(const File& bundle) {
    auto definition=JSON::parse(R"({
        "controls":[],"positions":{},
        "mods":[
            {"id":"paper","kind":"paperTrace","traceSlew":0,"traceLength":1,"traceHead4":0.27},
            {"id":"race","kind":"wake","wakeNotes":1,"wakeRate":16},
            {"id":"strings","kind":"loom","gates":[{"from":"race","fromPort":2,"toPort":4}]},
            {"id":"table","kind":"strata","strataGlide":25,"strataPath":[{"x":0.2,"y":0.8,"z":0.4},{"x":0.9,"y":0.4,"z":0.8}],
             "gates":[{"from":"race","fromPort":1,"toPort":0}]}
        ],
        "links":[{"from":"table","to":"OUT","fromPort":1},{"from":"strings","to":"OUT","fromPort":2}],
        "midiLinks":[{"from":"IN","to":"table"}],
        "modRoutes":[
            {"from":"paper","to":"table","key":"strataFold","fromPort":3,"depth":0.13},
            {"from":"paper","to":"table","key":"strataFold","fromPort":7,"depth":0.21},
            {"from":"race","to":"table","key":"strataWarp","fromPort":1,"depth":0.16}
        ]
    })");
    const auto asset=sampleTable();
    definition["mods"][3].getDynamicObject()->setProperty("strataWave",asset);
    Chain chain;
    chain.prepare(rate,127);
    chain.editPatch(definition);
    chain.drawPatchModule("paper",3,Array<var>{object({{"x",0.},{"y",-.3}}),object({{"x",1.},{"y",.8}})},.83f);
    const auto exportStatus=chain.exportConnections();
    require(!(bool)exportStatus["blocked"] && exportStatus["issues"].size()==0,
        "Instruments driven by MIDI or Gate can save a patch without audio input warnings.");
    const auto xml=chain.snapshot("Eight modules");
    require(xml->getIntAttribute("version")==39,"Eight-module definitions use snapshot version 39.");
    Chain recalled;recalled.prepare(rate,17);recalled.restore(*xml);
    const auto saved=recalled.patch();
    require(saved["mods"][0]["tracePaper"].toString().isNotEmpty()
        && saved["mods"][3]["strataWave"]["pcm"]==asset["pcm"] && saved["mods"][3]["strataPath"].size()==2
        && (int)saved["mods"][2]["gates"][0]["toPort"]==4 && (int)saved["modRoutes"][1]["fromPort"]==7
        && (int)saved["links"][1]["fromPort"]==2,"A v39 snapshot restores the assets, paths and distinct ports.");
    MidiBuffer midi;
    midi.addEvent(MidiMessage::noteOn(1,60,(uint8_t)110),117);
    midi.addEvent(MidiMessage::noteOff(1,60),19231);
    auto blockRender=[&](Chain& c,int block){
        return render(48000,block,midi,[&](auto& audio,auto& notes){c.process(audio,nullptr,false,&notes);});
    };
    Chain baseline;baseline.prepare(rate,127);baseline.restore(*xml);
    const auto first=blockRender(baseline,127),second=blockRender(recalled,17);
    require(first.getMagnitude(3500,12000)>.01f && error(first,second)<1.e-6,
        "The restored patch renders identically with non-aligned audio block sizes.");
    const auto status=recalled.graphStatus(true)["levels"];
    require((int)status["table"]["patchModule"]["mode"]>=0 && (int)status["table"]["patchModule"]["data"][5]==2,
        "A non-default Wake Gate clocks Strata waypoints in the restored table.");
    auto plugin=loadBouncePlugin(bundle,xml->toString(),true);
    plugin->setNonRealtime(true);
    plugin->prepareToPlay(rate,127);
    MemoryBlock hostState;plugin->getStateInformation(hostState);
    auto restored=loadBouncePlugin(bundle,Chain{}.snapshot("Empty")->toString(),true);
    restored->setStateInformation(hostState.getData(),(int)hostState.getSize());
    restored->setNonRealtime(true);
    restored->prepareToPlay(rate,257);
    const auto hosted=render(48000,257,midi,[&](auto& audio,auto& notes){restored->processBlock(audio,notes);});
    std::cout<<"Strata DAW render delta "<<error(first,hosted)<<", peak "<<hosted.getMagnitude(0,48000)<<".\n";
    require(error(first,hosted)<1.e-5 && restored->getTotalNumInputChannels()==0,
        "The Instrument VST3 reopens WAV, drawing, waypoint and port state from the DAW project.");
    recalled.removeNodes(Array<var>{"race"});
    require(recalled.patch()["mods"][1]["gates"].size()==0,"Deleting a multi-output Gate source removes its structured connection.");
    std::cout<<"Strata: imported a 2 x 2 x 2 wt3d table; v39 and DAW state render delta "<<error(first,hosted)<<".\n";
}
}

void testArpTiming(const juce::File& bundle){verifyArpeggiator(bundle);}

void testPatchModules(const juce::File& bundle) {
    testClassicEffects(bundle);
    verifyTextureEffects();
    verifyAmetista();
    verifySpectralDynamics();
    verifyTextureSnapshot(bundle);
    verifyArpeggiator(bundle);
    verifyBand();
    verifyBandGateRouting();
    verifySpace();
    verifySpatialResponse();
    verifyModuleAudioInputs();
    verifyCrystalRepeatPitch(bundle);
    verifyStrings();
    verifyStringResponse(bundle);
    verifySequencers();
    verifyWakeMidiRouting(bundle);
    verifyGraph(bundle);
}

void renderCrystalComparison(const juce::File& settings,const juce::File& input,const juce::File& output) {
    const auto definition=juce::JSON::parse(settings);
    require(definition.isObject(),"Missing Crystal comparison settings.");
    auto crystal=module("crystal",definition,(double)definition.getProperty("sampleRate",rate));
    juce::FileInputStream source(input);
    juce::FileOutputStream sink(output);
    require(source.openedOk() && source.getTotalLength()>0 && source.getTotalLength()%8==0,
        "Expected interleaved stereo float32 for the Crystal input.");
    require(sink.openedOk() && sink.setPosition(0) && sink.truncate().wasOk(),"Cannot open Crystal comparison output.");
    std::array<float,2> stereo{};
    while(source.read(stereo.data(),sizeof(stereo))==sizeof(stereo)) {
        const auto frame=crystal->frame({stereo[0],stereo[1]});
        const std::array<float,4> quad{frame.audio[1].left,frame.audio[2].left,frame.audio[3].left,frame.audio[4].left};
        require(sink.write(quad.data(),sizeof(quad)),"Cannot write Crystal comparison output.");
    }
    sink.flush();
    require(source.isExhausted() && sink.getStatus().wasOk(),"Incomplete Crystal comparison render.");
}
