#include "Chain.h"
#include <iostream>

std::unique_ptr<juce::AudioPluginInstance> loadBouncePlugin(const juce::File&,const juce::String&);

namespace {
using namespace vstools;
constexpr double rate=48000.;
constexpr double tau=juce::MathConstants<double>::twoPi;

std::unique_ptr<PatchModule> build(const char* kind,const var& settings=object({}),double sr=rate){
    return makePatchModule(*patchModuleType(kind),sr,settings);
}

float wave(double sample,double hz,double sr=rate){ return (float)std::sin(tau*hz*sample/sr); }
double magnitude(PatchModule& module,double hz,float level=.3f,int harmonic=1){
    std::complex<double> sum{};
    constexpr int count=9600;
    for(int i=0;i<2*count;++i){
        const float input=level*wave(i,hz);
        const auto sample=module.frame({input,input}).audio[0];
        require(std::isfinite(sample.left)&&std::isfinite(sample.right),"Effect output has to be finite.");
        if(i>=count)sum+=(double)sample.left*std::polar(1.,-tau*hz*harmonic*i/rate);
    }
    return std::abs(sum)*2./count;
}

void checkOtt(){
    auto effect=build("ott");
    for(int i=0;i<48000;++i)effect->frame({.45f*wave(i,750.),.002f*wave(i,10000.)});
    const auto meter=effect->reading();
    require(meter.count==9 && meter.data[1]<-8 && meter.data[2]>5,
        "OTT applies independent upward and downward processing to different bands.");
    double maxDifference=0;
    for(const double hz:{40.,120.,750.,2500.,9000.}){
        auto flat=build("ott",object({{"ottDepth",0.}}));
        maxDifference=jmax(maxDifference,std::abs(magnitude(*flat,hz)-.3));
    }
    require(maxDifference<.00015,"OTT crossovers reconstruct flat gain, including both cutoff frequencies.");
    auto quiet=build("ott");
    for(int i=0;i<48000;++i)require(quiet->frame({}).audio[0].left==0.f,"OTT stays quiet on silence.");
    std::cout<<"OTT mid reduction "<<meter.data[1]<<" dB; high lift "<<meter.data[2]<<" dB.\n";
}

void checkFet(){
    float minimum=100,maximum=0;
    for(double sr:{44100.,96000.}){
        auto effect=build("fet76",object({{"fetAttack",20.},{"fetInput",9.}}),sr);
        for(int ratio=0;ratio<5;++ratio){
            effect->reset();effect->set("fetRatio",ratio);
            for(int i=0;i<(int)(sr*.25);++i){
                const auto output=effect->frame({.65f*wave(i,311.,sr),.20f*wave(i,721.,sr)}).audio[0];
                require(std::isfinite(output.left)&&std::isfinite(output.right),"FET feedback remains stable at minimum attack.");
            }
            const float gainReduction=effect->reading().data[0];
            minimum=jmin(minimum,gainReduction);maximum=jmax(maximum,gainReduction);
        }
    }
    require(minimum>6.f && maximum-minimum>3.f,"FET input drive and the five ratio modes engage distinct responses.");
    auto fast=build("fet76",object({{"fetAttack",20.}}));
    auto slow=build("fet76",object({{"fetAttack",800.}}));
    for(int i=0;i<28;++i){fast->frame({.65f,.65f});slow->frame({.65f,.65f});}
    require(fast->reading().data[0]>slow->reading().data[0]+2.f,"FET attack changes the gain reduction at a transient.");
    std::cout<<"FET 76 gain reduction across ratios "<<minimum<<" to "<<maximum<<" dB.\n";
}

void checkOpto(){
    auto color=build("opto2a",object({{"optoPeak",0.}}));
    magnitude(*color,1000.);
    require(color->reading().data[0]<.001f,"Opto Peak Reduction at zero disengages gain reduction.");
    auto compress=build("opto2a",object({{"optoPeak",.85}}));
    auto limit=build("opto2a",object({{"optoPeak",.85},{"optoMode",1}}));
    require(magnitude(*limit,500.,.8f)<magnitude(*compress,500.,.8f)*.93,"Limit reduces more than Compress.");
    const auto release=[&](double seconds){
        auto effect=build("opto2a",object({{"optoPeak",1.}}));
        ModuleInput input;
        input.hasSidechain=true;
        for(int i=0;i<(int)(rate*seconds);++i){
            input.sideLeft=input.sideRight=.9f*wave(i,631.);
            effect->frame(input);
        }
        input.sideLeft=input.sideRight=0;
        double total=0;
        for(int i=0;i<18000;++i){
            input.left=input.right=.09f*wave(i,800.);
            const auto sample=effect->frame(input).audio[0];
            if(i>=15000)total+=std::abs(sample.left);
        }
        return total;
    };
    require(release(1.)<release(.018)*.8,"Optical memory retains more gain reduction after a sustained note.");
    std::cout<<"Opto 2A Compress, Limit and program-dependent optical release passed.\n";
}

void checkBus(){
    auto external=build("gBus",object({{"busThreshold",-20.},{"busAttack",0},{"busRatio",2}}));
    auto internal=build("gBus",object({{"busThreshold",-20.},{"busAttack",0},{"busRatio",2}}));
    float maximum=0;
    for(int i=0;i<30000;++i){
        ModuleInput input{.035f*wave(i,1000.),.0175f*wave(i,1000.)};
        internal->frame(input);
        input.hasSidechain=true;input.sideRight=.75f*wave(i,280.);
        const auto out=external->frame(input).audio[0];
        require(std::abs(out.left-out.right*2.f)<.00001f,"Stereo-linked gain preserves channel balance.");
        if(i>20000)maximum=jmax(maximum,std::abs(out.left));
    }
    require(internal->reading().data[0]<.01f && external->reading().data[0]>8.f && maximum<.02f,
        "A right-only external key drives both G Bus channels and does not leak into program audio.");
    const auto recover=[](int release,int sideHp){
        auto effect=build("gBus",object({{"busThreshold",-24.},{"busAttack",0},{"busRatio",2},
            {"busRelease",release},{"busSideHp",sideHp}}));
        ModuleInput input; input.hasSidechain=true;
        for(int i=0;i<32000;++i){
            input.sideLeft=.73f*wave(i,47.);
            effect->frame(input);
        }
        const auto reduction=effect->reading().data[0];
        input.sideLeft=0;
        double probe=0;
        for(int i=0;i<20000;++i){
            input.left=.12f*wave(i,800.);
            const auto out=effect->frame(input).audio[0];
            if(i>17000)probe+=std::abs(out.left);
        }
        return std::pair{reduction,probe};
    };
    require(recover(0,250).first+4.f<recover(0,0).first,"Sidechain HP reduces low-frequency triggering.");
    require(recover(4,0).second<recover(0,0).second*.93,"G Bus Auto keeps a slower recovery after long peaks.");
    std::cout<<"G Bus ratio, stereo external sidechain, HP and Auto release passed.\n";
}

void checkEl8(){
    auto clean=build("el8",object({{"el8Ratio",0}}));
    auto even=build("el8",object({{"el8Ratio",0},{"el8Dist",1}}));
    auto odd=build("el8",object({{"el8Ratio",0},{"el8Dist",2}}));
    const auto clean2=magnitude(*clean,1000.,.72f,2);
    const auto second=magnitude(*even,1000.,.72f,2),odd2=magnitude(*odd,1000.,.72f,2);
    const auto third=magnitude(*odd,1000.,.72f,3);
    require(clean2<.00001 && second>.012 && odd2<.00001 && third>.01,
        "EL8 Dist 2 introduces even harmonics and Dist 3 preserves odd symmetry.");
    auto neutral=build("el8",object({{"el8Ratio",0}})),nuke=build("el8",object({{"el8Ratio",7}}));
    require(magnitude(*nuke,1000.,.8f)<magnitude(*neutral,1000.,.8f)*.28,"EL8 Nuke gives strong gain reduction.");
    auto cleanBass=build("el8",object({{"el8Ratio",0}}));
    auto filteredBass=build("el8",object({{"el8Ratio",0},{"el8AudioHp",true}}));
    require(magnitude(*filteredBass,20.)<magnitude(*cleanBass,20.)*.7,"EL8 Audio HP filters the program even at 1:1.");
    std::cout<<"EL8 Dist 2 H2 "<<second<<", Dist 3 H3 "<<third<<"; Nuke and audio HP passed.\n";
}

void checkPassiveEq(){
    const auto settings=object({{"eqpTube",false},{"eqpLowBoost",10.},{"eqpLowAtten",10.}});
    auto contour=build("eqp1a",settings),flat=build("eqp1a",object({{"eqpTube",false}}));
    require(std::abs(magnitude(*flat,1000.)-.3)<.00001,"Passive EQ controls at zero are flat with color bypassed.");
    const auto bump=magnitude(*contour,30.),dip=magnitude(*contour,105.);
    require(bump>.39 && dip<.215,"The two low controls create an independent bump and dip.");
    auto narrow=build("eqp1a",object({{"eqpTube",false},{"eqpHighBoost",10.},{"eqpWidth",0.}}));
    auto broad=build("eqp1a",object({{"eqpTube",false},{"eqpHighBoost",10.},{"eqpWidth",1.}}));
    require(magnitude(*broad,4800.)>magnitude(*narrow,4800.)*1.3,"Bandwidth controls the shape of high-frequency boost.");
    auto highCut=build("eqp1a",object({{"eqpTube",false},{"eqpHighCut",0},{"eqpHighAtten",12.}}));
    require(magnitude(*highCut,11000.)<.155 && highCut->reading().count==128,
        "High-frequency attenuation lowers the measured shelf and supplies a response plot.");
    std::cout<<"Passive EQ LF boost "<<20.*std::log10(bump/.3)<<" dB, dip "<<20.*std::log10(dip/.3)<<" dB.\n";
}

void checkSnapshotAndHost(const File& bundle){
    const auto patch=JSON::parse(R"({
        "controls":[],"positions":{},"mods":[
            {"id":"ott","kind":"ott","ottDepth":0.73123},
            {"id":"fet","kind":"fet76","fetRatio":4},
            {"id":"opto","kind":"opto2a","optoMode":1},
            {"id":"bus","kind":"gBus","busSideHp":131.0},
            {"id":"el","kind":"el8","el8Ratio":5,"el8Dist":2,"el8DetectorHp":true},
            {"id":"eq","kind":"eqp1a","eqpLowBoost":1.99712,"eqpHighCut":0}
        ],
        "links":[{"from":"IN","to":"ott"},{"from":"ott","to":"fet"},{"from":"fet","to":"opto"},
                 {"from":"opto","to":"bus"},{"from":"IN","to":"bus","toPort":1},{"from":"bus","to":"el"},
                 {"from":"el","to":"eq"},{"from":"eq","to":"OUT"}],
        "midiLinks":[]
    })");
    Chain chain;chain.prepare(rate,127);chain.editPatch(patch);
    const auto saved=chain.snapshot("Classic Effects");
    require(saved->getIntAttribute("version")==50,"Six classic effects require v50.");
    Chain copy;copy.prepare(rate,193);copy.restore(*saved);
    for(const char* key:{"mods","links"})
        require(JSON::toString(chain.patch()[key])==JSON::toString(copy.patch()[key]),"v50 restores switches, fine values and sidechain routing.");
    auto plugin=loadBouncePlugin(bundle,saved->toString());
    plugin->setNonRealtime(true);plugin->prepareToPlay(rate,193);
    double difference=0,energy=0;
    int i=0;
    for(int block=0;block<95;++block){
        AudioBuffer<float> program(2,127);
        for(int frame=0;frame<127;++frame,++i){
            program.setSample(0,frame,.61f*wave(i,713.));
            program.setSample(1,frame,.23f*wave(i,1191.));
        }
        AudioBuffer<float> hosted;hosted.makeCopyOf(program);
        MidiBuffer midi;
        chain.process(program,nullptr,false,&midi);
        plugin->processBlock(hosted,midi);
        const auto* a=program.getReadPointer(0);const auto* b=hosted.getReadPointer(0);
        for(int frame=0;frame<127;++frame){difference=jmax(difference,(double)std::abs(a[frame]-b[frame]));energy+=std::abs(a[frame]);}
    }
    require(energy>1. && difference<5.e-5,"A hosted VST3 restores classic DSP and returns matching non-silent audio.");
    std::cout<<"Classic effects v50 and VST3 recall delta "<<difference<<".\n";
}
}

namespace {
void checkLimiterPeaks(){
    constexpr std::array<double,3> milliseconds{1.5,3.,6.};
    constexpr float ceilingDb=-2.3f;
    const float ceiling=Decibels::decibelsToGain(ceilingDb);
    for(const double sampleRate:{44100.,48000.,96000.,192000.}){
        for(int window=0;window<3;++window){
            auto module=build("limiter",object({{"limitLookahead",window},{"limitCeiling",ceilingDb},{"limitGain",6.}}),sampleRate);
            const int delay=roundToInt(sampleRate*.001*milliseconds[window]);
            require(module->latency()==delay,"Limiter reports its lookahead in samples.");
            const int spike=3*delay;
            double maxPeak=0,attenuationBeforeSpike=0;
            for(int i=0;i<spike+delay+4000;++i){
                const float x=i==spike?3.25f:.19f;
                const auto out=module->frame({x,-.25f*x}).audio[0];
                require(std::abs(out.left)<=ceiling+.000001f && std::abs(out.right)<=ceiling+.000001f,
                    "Limiter contains every sample peak at all supported lookahead settings.");
                require(std::abs(out.left+4.f*out.right)<.000002f,"The two channels share the same gain reduction.");
                if(i<delay)require(out.left==0.f,"Lookahead delays the first nonzero sample.");
                if(i>=spike && i<spike+delay)
                    attenuationBeforeSpike=jmax(attenuationBeforeSpike,.19*Decibels::decibelsToGain(6.)-out.left);
                maxPeak=jmax(maxPeak,(double)std::abs(out.left));
            }
            require(std::abs(maxPeak-ceiling)<.000005 && attenuationBeforeSpike>.16
                && module->reading().data[0]>3.f,"Limiter catches a sample-wide peak with an attack that starts before it.");
        }
    }
    auto limiter=build("limiter");
    for(int i=0;i<4000;++i){
        if(i==1200)limiter->set("limitCeiling",-22.);
        const float sample=limiter->frame({.8f,-.8f}).audio[0].left;
        if(i>=1200)require(std::abs(sample)<Decibels::decibelsToGain(-22.)+.000001,
            "A lower live ceiling also contains samples already inside the lookahead buffer.");
    }
    std::cout<<"Limiter sample ceiling, linked channels and anticipatory attack passed at 44.1–192 kHz.\n";
}

void checkLimiterRelease(){
    const auto recover=[](int loudSamples,bool automatic,double releaseMs){
        auto module=build("limiter",object({{"limitCeiling",-12.},{"limitAuto",automatic},{"limitRelease",releaseMs}}));
        for(int i=0;i<loudSamples;++i)module->frame({.95f,.95f});
        float level=0;
        for(int i=0;i<7200;++i)level=module->frame({.1f,.1f}).audio[0].left;
        return level;
    };
    require(recover(48000,false,25.)>recover(48000,false,350.)+.025f,
        "A faster manual release recovers before a slow one.");
    require(recover(1200,true,100.)>recover(48000,true,100.)+.015f,
        "Auto Release holds gain reduction longer after sustained limiting.");
    std::cout<<"Limiter manual timing and program-dependent Auto Release passed.\n";
}

void checkLimiterGraph(const File& bundle){
    const auto model=JSON::parse(R"({
        "controls":[],"positions":{},"mods":[{"id":"p","kind":"limiter","limitCeiling":-0.317,
            "limitRelease":33.273,"limitLookahead":2,"limitAuto":true}],
        "links":[{"from":"IN","to":"p"},{"from":"p","to":"OUT"},{"from":"IN","to":"OUT"}]
    })");
    Chain chain;chain.prepare(rate,127);chain.editPatch(model);
    const auto saved=chain.snapshot("Limiter");
    require(saved->getIntAttribute("version")==51,"Limiter snapshots use v51.");
    Chain recalled;recalled.prepare(rate,127);recalled.restore(*saved);
    require(JSON::toString(recalled.patch()["mods"])==JSON::toString(chain.patch()["mods"]),
        "Limiter snapshot preserves precise controls and Auto Release.");
    auto hosted=loadBouncePlugin(bundle,saved->toString());
    hosted->setNonRealtime(true);hosted->prepareToPlay(rate,127);
    require(chain.latency()==288 && recalled.latency()==288 && hosted->getLatencySamples()==288,
        "The graph and VST3 host report latency after snapshot restore.");
    for(int block=0;block<4;++block){
        AudioBuffer<float> branch(2,127),plugin(2,127);
        branch.clear();plugin.clear();
        if(block==0){branch.setSample(0,0,.24f);plugin.setSample(0,0,.24f);}
        // Toggle node bypass while the pulse is still inside the lookahead buffer.
        if(block==1)chain.bypassNodes({object({{"id","p"},{"value",true}})});
        MidiBuffer midi;
        chain.process(branch,nullptr,false,&midi);
        hosted->processBlock(plugin,midi);
        for(int i=0;i<127;++i){
            const float expected=block*127+i==288?.48f:0.f;
            require(std::abs(branch.getSample(0,i)-expected)<.000001f
                && std::abs(plugin.getSample(0,i)-expected)<.000001f,
                "Parallel paths stay aligned and bypass preserves already buffered audio.");
        }
    }
    auto next=chain.patch().clone();
    next["mods"][0].getDynamicObject()->setProperty("limitLookahead",0);
    chain.editPatch(next);
    require(chain.latency()==72,"Changing Limiter Lookahead updates parallel graph compensation.");
    std::cout<<"Limiter v51, live bypass, parallel latency compensation and VST3 restore passed.\n";
}
}

void testClassicEffects(const juce::File& bundle){
    checkOtt();checkFet();checkOpto();checkBus();checkEl8();checkPassiveEq();checkSnapshotAndHost(bundle);
    checkLimiterPeaks();checkLimiterRelease();checkLimiterGraph(bundle);
}
