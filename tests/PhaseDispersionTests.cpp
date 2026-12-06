#include "Chain.h"
#include <complex>
#include <iostream>

std::unique_ptr<juce::AudioPluginInstance> loadBouncePlugin(const juce::File&,const juce::String&);
void verifyNativeEffectCard(juce::AudioProcessor&,const juce::String&);

using namespace vstools;

namespace {
constexpr double pi=MathConstants<double>::pi;

var patch(const PhaseDispersion::Settings& s,bool bypass=false) {
    auto node=object({{"id","dispersion"},{"kind","phaseDispersion"},{"dispersionHz",s.frequency},
                      {"dispersionAmount",s.amount},{"pinch",s.pinch},{"bypass",bypass}});
    return object({{"mods",Array<var>{node}},{"links",JSON::parse(R"([{"from":"IN","to":"dispersion"},{"from":"dispersion","to":"OUT"}])")},
                   {"controls",Array<var>{}},{"positions",object({})}});
}

AudioBuffer<float> impulse(int count,float right=0.) {
    AudioBuffer<float> buffer(2,count);buffer.clear();
    buffer.setSample(0,0,1.f);buffer.setSample(1,0,right);
    return buffer;
}

template<class Process>
AudioBuffer<float> render(AudioBuffer<float> audio,int block,Process process) {
    for(int start=0;start<audio.getNumSamples();start+=block){
        AudioBuffer<float> chunk(audio.getArrayOfWritePointers(),2,start,jmin(block,audio.getNumSamples()-start));
        process(chunk);
    }
    return audio;
}

AudioBuffer<float> render(Chain& engine,AudioBuffer<float> audio,int block) {
    return render(std::move(audio),block,[&](auto& buffer){engine.process(buffer);});
}

double difference(const AudioBuffer<float>& a,const AudioBuffer<float>& b) {
    double peak=0.;
    for(int ch=0;ch<2;++ch)for(int i=0;i<a.getNumSamples();++i)
        peak=jmax(peak,std::abs((double)a.getSample(ch,i)-b.getSample(ch,i)));
    return peak;
}

std::complex<double> transfer(const AudioBuffer<float>& response,double rate,double hz) {
    const auto step=std::polar(1.,-2.*pi*hz/rate);
    std::complex<double> phase=1.,sum=0.;
    for(int i=0;i<response.getNumSamples();++i){
        sum+=(double)response.getSample(0,i)*phase;
        phase*=step;
    }
    return sum;
}

void verifyResponse() {
    double maxDb=0.,maxDelayError=0.;
    for(int rate:{32000,44100,48000,96000})for(double pinch:{.05,.82}){
        const PhaseDispersion::Settings s{724.35,.61,pinch};
        Chain engine;engine.prepare(rate,127);engine.editPatch(patch(s));
        const auto response=render(engine,impulse(rate/2),127);
        const auto curve=engine.phaseDispersionPlot("dispersion");
        require(engine.latency()==0 && engine.tail(true)>0.,"Phase Dispersion exposes a tail with zero PDC");
        require(response.getMagnitude(1,0,response.getNumSamples())==0.f,"Phase Dispersion isolates stereo channels");
        require(std::abs(response.getSample(0,0))<.99f,"Phase Dispersion reshapes an impulse");
        for(double hz:{20.,120.,s.frequency,3500.,14000.}){
            const auto h=transfer(response,rate,hz);
            maxDb=jmax(maxDb,std::abs(20.*std::log10(std::abs(h))));
        }
        constexpr double step=.1;
        const auto a=transfer(response,rate,s.frequency-step),b=transfer(response,rate,s.frequency+step);
        const double measured=-1000.*std::arg(b*std::conj(a))/(4.*pi*step);
        const double plotted=curve["values"][(int)curve["centerIndex"]];
        maxDelayError=jmax(maxDelayError,std::abs(plotted-measured));
    }
    require(maxDb<1.e-3 && maxDelayError<.001,"Rendered unity magnitude and center group delay agree with the all-pass response");
    const auto low=PhaseDispersion::response(48000.,{700.,.25,.05});
    const auto more=PhaseDispersion::response(48000.,{700.,.75,.05});
    const auto pinched=PhaseDispersion::response(48000.,{700.,.25,.9});
    const auto moved=PhaseDispersion::response(48000.,{1400.,.25,.9});
    const auto delay=[](auto response,double hz){return PhaseDispersion::groupDelayMs(response,hz);};
    require(std::abs(delay(more,700.)/delay(low,700.)-3.)<1.e-9,"Amount changes the all-pass order");
    require(delay(pinched,700.)>5.*delay(low,700.) && delay(pinched,200.)<delay(low,200.),"Pinch concentrates delay around Frequency");
    require(delay(moved,1400.)>5.*delay(moved,700.),"Frequency positions the group delay");
    std::cout<<"Maximum magnitude error: "<<maxDb<<" dB. Maximum center delay error: "<<maxDelayError<<" ms.\n";
}

void verifyTransitions() {
    for(int rate:{44100,96000}){
        Chain edited,reference;
        auto model=patch({85.,1.,.7});
        for(auto* engine:{&edited,&reference}){
            engine->prepare(rate,127);engine->editPatch(model.clone());
            render(*engine,impulse(127,-.4f),127);
        }
        model["mods"].getArray()->add(object({{"id","spare"},{"kind","filter"}}));
        edited.editPatch(model);
        auto silent=impulse(4096,0.);silent.clear();
        const auto continued=render(edited,silent,17),expected=render(reference,silent,257);
        require(difference(continued,expected)==0. && expected.getMagnitude(0,4096)>0.f,"Unrelated graph edits preserve the stereo all-pass tail");
        edited.resetTimeEffects();
        require(render(edited,silent,127).getMagnitude(0,4096)==0.f,"Reset clears all-pass memory");

        auto bypass=edited.patch();bypass["mods"][0].getDynamicObject()->setProperty("bypass",true);
        edited.editPatch(bypass);
        render(edited,silent,127);
        const auto dry=impulse(1024,-.37f);
        require(difference(render(edited,dry,17),dry)==0. && edited.tail(true)==0.,"Bypass settles to exact stereo passthrough");
        reference.editPatch(patch({85.,0.,.9}));
        auto settling=impulse(rate/10);settling.clear();
        render(reference,std::move(settling),127);
        require(difference(render(reference,dry,127),dry)==0. && reference.tail(true)==0.,"Zero Amount settles to exact stereo passthrough");
    }
    PhaseDispersion modulated(48000.,{20.,1.,1.},false);
    PhaseDispersion::Offsets offsets;
    float peak=0.f;
    for(int i=0;i<48000;++i){
        if(i%43==0){
            offsets.frequency=i%2==0?0.:1.;
            offsets.pinch=i%3==0?0.:-1.;
            offsets.amount=i%5==0?-.8:0.;
        }
        float l=(float)(.2*std::sin(.031*i)),r=(float)(.2*std::cos(.07*i));
        modulated.frame(l,r,offsets);
        require(std::isfinite(l) && std::isfinite(r),"Fast modulation keeps the stereo filter finite");
        peak=jmax(peak,std::abs(l),std::abs(r));
    }
    require(peak<1.f,"Fast modulation does not accumulate unstable gain");
}

AudioBuffer<float> sustainedTone(int rate,int first,int count){
    AudioBuffer<float> audio(2,count);
    for(int i=0;i<count;++i){
        const double t=2.*pi*(first+i)/rate;
        audio.setSample(0,i,(float)(.4*std::sin(130.81*t)));
        audio.setSample(1,i,(float)(.4*std::cos(261.63*t)));
    }
    return audio;
}

void verifyManualEdits(){
    constexpr int rate=48000, prefix=12000, block=96;
    const PhaseDispersion::Settings base{430.,.56,.23};
    double maxStep=0.;
    for(const auto& changed:{PhaseDispersion::Settings{2350.,base.amount,base.pinch},
                            PhaseDispersion::Settings{base.frequency,.94,base.pinch},
                            PhaseDispersion::Settings{base.frequency,base.amount,.8}}){
        Chain edited,oldResponse,newResponse;
        for(auto* engine:{&edited,&oldResponse,&newResponse}){
            engine->prepare(rate,block);
            engine->editPatch(patch(engine==&newResponse?changed:base));
        }
        edited.graphStatus(true);
        render(edited,sustainedTone(rate,0,prefix),block);
        edited.editPatch(patch(changed));
        require((bool)edited.graphStatus(true)["rendered"],"A manual adjustment keeps the running route plan and graph observation");
        render(oldResponse,sustainedTone(rate,0,prefix),block);
        render(newResponse,sustainedTone(rate,0,prefix),block);
        const auto input=sustainedTone(rate,prefix,12000);
        const auto output=render(edited,input,block),old=render(oldResponse,input,block),final=render(newResponse,input,block);
        for(int ch=0;ch<2;++ch){
            for(int i=0;i<400;++i)require(output.getSample(ch,i)==old.getSample(ch,i),"While the new response settles, the original audio follows its original phase");
            for(int i=1;i<output.getNumSamples();++i)
                maxStep=jmax(maxStep,std::abs((double)output.getSample(ch,i)-output.getSample(ch,i-1)));
            for(int i=10000;i<output.getNumSamples();++i)
                require(std::abs(output.getSample(ch,i)-final.getSample(ch,i))<.001,"A completed adjustment reaches the steady all-pass response");
        }
    }
    require(maxStep<.04,"Parameter transitions do not introduce abrupt changes on sustained tones");

    Chain edited,reference;
    const PhaseDispersion::Settings final{1700.,.71,.47};
    edited.prepare(rate,127);edited.editPatch(patch(base));
    reference.prepare(rate,127);reference.editPatch(patch(final));
    int position=0;
    for(int update=0;update<30;++update){
        const double t=(update%10)/9.;
        edited.editPatch(patch({170.+4300.*t,.1+.85*t,1.-t}));
        const auto output=render(edited,sustainedTone(rate,position,331),127);
        require(output.getMagnitude(0,331)<1.f,"Repeated edits remain bounded");
        position+=331;
    }
    edited.editPatch(patch(final));
    const auto settled=render(edited,sustainedTone(rate,position,24000),127);
    const auto expected=render(reference,sustainedTone(rate,0,position+24000),127);
    for(int ch=0;ch<2;++ch)for(int i=20000;i<24000;++i)
        require(std::abs(settled.getSample(ch,i)-expected.getSample(ch,position+i))<.001,"Coalesced edits settle on the final requested settings");
    std::cout<<"Manual Frequency, Amount and Pinch changes preserve phase through the pre-roll. Max sample step: "<<maxStep<<".\n";
}

void verifyFrequencyFadeInheritance(){
    constexpr int rate=48000, prefix=rate/2, inFade=rate/20, block=127;
    Chain edited,reference;
    for(auto* engine:{&edited,&reference}){
        engine->prepare(rate,block);
        engine->editPatch(patch({282.8,.56,.23}));
        render(*engine,sustainedTone(rate,0,prefix),block);
        engine->editPatch(patch({206.4,.56,.23}));
        render(*engine,sustainedTone(rate,prefix,inFade),block);
    }
    auto withSpare=edited.patch();
    withSpare["mods"].getArray()->add(object({{"id","spare"},{"kind","filter"}}));
    edited.editPatch(withSpare);
    const auto input=sustainedTone(rate,prefix+inFade,rate/5);
    require(difference(render(edited,input,17),render(reference,input,block))==0.,
            "An unrelated graph edit preserves the active Frequency fade length and phase");
}

void verifyLowBassTransitions(){
    constexpr int rate=48000, prefix=rate/2, length=prefix+rate/4;
    constexpr int window=1536, phaseInterval=384, hop=96;
    constexpr double amplitude=.25;
    const double noteHz=440.*std::exp2(-33./12.);
    const auto step=std::polar(1.,2.*pi*noteHz/rate);
    struct Edit {PhaseDispersion::Settings settings; const char* parameter; double target, peakLimit;};
    const Edit edits[]={{{273.1,.56,.23},"dispersionHz",445.8,600.},
                        {{348.9,.56,.23},"dispersionHz",678.5,500.},
                        {{173.3,.56,.23},"dispersionHz",122.1,350.},
                        {{461.5,.93,.52},"pinch",.35,600.}};
    for(const auto& edit:edits){
        PhaseDispersion processor(rate,edit.settings,false);
        std::vector<std::complex<double>> integral((size_t)length+1);
        std::complex<double> carrier{1.,0.};
        // Stereo quadrature tracks the bass phase without leakage from higher harmonics.
        for(int i=0;i<length;++i){
            if(i==prefix)processor.setParameter(edit.parameter,edit.target);
            float l=(float)(amplitude*carrier.real()), r=(float)(amplitude*carrier.imag());
            processor.frame(l,r);
            integral[(size_t)i+1]=integral[(size_t)i]+std::complex<double>(l,r)*std::conj(carrier);
            carrier*=step;
        }
        const auto mean=[&](int sample){
            return (integral[(size_t)(sample+window/2)]-integral[(size_t)(sample-window/2)])/double(window);
        };
        double peak=0.;
        for(int i=prefix;i<=length-(window+phaseInterval)/2;i+=hop){
            const auto before=mean(i-phaseInterval/2), after=mean(i+phaseInterval/2);
            require(jmin(std::abs(before),std::abs(after))>=amplitude*.25,"The bass transition keeps measurable fundamental energy");
            const double ratio=1.+std::arg(after*std::conj(before))*rate/(2.*pi*phaseInterval*noteHz);
            require(ratio>0.,"The bass transition keeps advancing in phase");
            peak=jmax(peak,std::abs(1200.*std::log2(ratio)));
        }
        require(peak<edit.peakLimit,String(edit.parameter)+" low-bass transition exceeds the phase drift regression limit");
        std::cout<<edit.parameter<<" low-bass transition peak: "<<peak<<" cents.\n";
    }
}

void verifyQueuedFrequencyRelease(){
    struct Sweep {
        double initial, first, queued, queuedAt, releaseAt, releaseLimit, tailLimit;
    };
    const Sweep sweeps[]={
        {237.4,808.2,1745.6,.0715,.088,92.,25.},
        {206.4,1366.3,1745.6,.0257,.039,85.,15.},
        {348.9,1069.4,1745.6,.0693,.0893,58.,12.}
    };
    const double noteHz=440.*std::exp2(-33./12.);
    for(const int rate:{48000,96000}){
        for(const auto& sweep:sweeps){
            const int prefix=rate/2, release=prefix+roundToInt(sweep.releaseAt*rate);
            const int queued=prefix+roundToInt(sweep.queuedAt*rate), end=release+roundToInt(.43*rate);
            const int copyAt=release+roundToInt(.032*rate);
            const PhaseDispersion::Settings final{2200.,.56,.23};
            PhaseDispersion processor(rate,{sweep.initial,.56,.23},false);
            PhaseDispersion copied(rate,final,false), steady(rate,final,false);
            std::vector<std::complex<double>> integral((size_t)end+1);
            const auto rotation=std::polar(1.,2.*pi*noteHz/rate);
            std::complex<double> carrier{1.,0.};
            for(int i=0;i<end;++i){
                if(i==prefix)processor.setParameter("dispersionHz",sweep.first);
                if(i==queued && queued!=prefix)processor.setParameter("dispersionHz",sweep.queued);
                if(i==release)processor.setParameter("dispersionHz",final.frequency);
                if(i==copyAt)copied.inherit(processor);
                float l=(float)(.25*carrier.real()),r=(float)(.25*carrier.imag());
                float copyL=l,copyR=r,steadyL=l,steadyR=r;
                processor.frame(l,r);
                steady.frame(steadyL,steadyR);
                if(i>=copyAt){
                    copied.frame(copyL,copyR);
                    require(l==copyL && r==copyR,"Frequency glide survives a graph state transfer");
                }
                if(i>=end-rate/20)
                    require(std::abs(l-steadyL)<1.e-6f && std::abs(r-steadyR)<1.e-6f,
                            "Frequency glide settles on the final requested response");
                integral[(size_t)i+1]=integral[(size_t)i]+std::complex<double>(l,r)*std::conj(carrier);
                carrier*=rotation;
            }
            const int halfWindow=roundToInt(.016*rate), halfStep=roundToInt(.004*rate);
            const auto mean=[&](int i){return integral[(size_t)(i+halfWindow)]-integral[(size_t)(i-halfWindow)];};
            const int tailStart=release+roundToInt(.080*rate);
            double releasePeak=0.,tailPeak=0.;
            for(int i=release;i<end-halfWindow-halfStep;i+=rate/500){
                const double ratio=1.+std::arg(mean(i+halfStep)*std::conj(mean(i-halfStep)))*rate/(4.*pi*halfStep*noteHz);
                require(ratio>0.,"The released Frequency sweep keeps advancing in phase");
                auto& peak=i<tailStart?releasePeak:tailPeak;
                peak=jmax(peak,std::abs(1200.*std::log2(ratio)));
            }
            require(releasePeak<sweep.releaseLimit,"A queued Frequency change drifts in the first 80 ms after release");
            require(tailPeak<sweep.tailLimit,"A queued Frequency change drifts in the tail after release");
            std::cout<<"Queued Frequency release at "<<rate<<" Hz: "<<releasePeak
                     <<" cents in the first 80 ms, "<<tailPeak<<" cents in the tail.\n";
        }
    }
}

void verifyMappingsAndRestore(const File& bundle) {
    constexpr int rate=48000;
    const PhaseDispersion::Settings s{1390.76543,.62345678,.17854321};
    auto model=patch(s);
    model["mods"].getArray()->add(object({{"id","lfo"},{"kind","lfo"},{"rate",5.},{"bipolar",true}}));
    model.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([
        {"from":"lfo","to":"dispersion","key":"dispersionHz","depth":0.19},
        {"from":"lfo","to":"dispersion","key":"dispersionAmount","depth":0.12},
        {"from":"lfo","to":"dispersion","key":"pinch","depth":0.25}
    ])"));
    model.getDynamicObject()->setProperty("controls",JSON::parse(R"([
        {"id":"frequency","name":"Frequency","type":"knob","min":0,"max":1,"value":0.4,
         "maps":[{"node":"dispersion","key":"dispersionHz","low":0,"high":1}]}
    ])"));
    Chain engine;engine.prepare(rate,127);engine.editPatch(model);
    const auto doc=engine.snapshot("Phase Dispersion");
    require(doc->getIntAttribute("version")==36,"Phase Dispersion snapshots use format v36");
    Chain restored;restored.prepare(rate,257);restored.restore(*doc);
    const auto saved=restored.patch();const auto& node=saved["mods"][0];
    require(std::abs((double)node["dispersionHz"]-s.frequency)<1.e-8 &&
            std::abs((double)node["dispersionAmount"]-s.amount)<1.e-10 && std::abs((double)node["pinch"]-s.pinch)<1.e-10 &&
            saved["modRoutes"].size()==3 && saved["controls"][0]["maps"][0]["key"]==var("dispersionHz"),
            "Snapshot retains all three full-precision values and the modulation and Panel mappings");
    restored.graphStatus(true);
    const auto dry=impulse(2500,-.31f);
    const auto reference=render(restored,dry,257);
    const auto status=restored.graphStatus(true)["levels"]["dispersion"];
    const auto& live=status["phaseDispersionPlot"];
    const auto* meters=status["parameterMeters"].getDynamicObject();
    require(std::abs((double)live["frequency"]-s.frequency)>10. && std::abs((double)live["pinch"]-s.pinch)>.01 &&
            (int)live["stages"]!=PhaseDispersion::response(rate,s).stages && meters && meters->getProperties().size()==3,
            "The live group delay and meters follow all three modulation targets");
    require(difference(reference,render(engine,dry,17))==0.,"Modulated snapshot rendering is independent of host block size");
    restored.setControl("frequency",.7);
    require(std::abs((double)restored.patch()["mods"][0]["dispersionHz"]-20.*std::pow(1000.,.7))<1.e-8,
            "The Panel maps Frequency logarithmically");

    const auto xml=doc->toString();
    std::unique_ptr<AudioProcessor> native(createPluginFilter());
    native->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    native->prepareToPlay(rate,127);
    verifyNativeEffectCard(*native,"Phase Dispersion");

    auto plugin=loadBouncePlugin(bundle,xml);
    plugin->setNonRealtime(true);plugin->prepareToPlay(rate,127);
    MemoryBlock state;plugin->getStateInformation(state);
    auto reopened=loadBouncePlugin(bundle,xml);
    reopened->setStateInformation(state.getData(),(int)state.getSize());
    reopened->setNonRealtime(true);reopened->prepareToPlay(rate,127);
    const auto hosted=render(dry,127,[&](auto& audio){MidiBuffer midi;reopened->processBlock(audio,midi);});
    require(reopened->getLatencySamples()==0 && reopened->getTailLengthSeconds()>0. && difference(reference,hosted)<2.e-6,
            "The packaged VST3 state restores the same modulated stereo result");
}
}

void testPhaseDispersion(const File& bundle) {
    verifyResponse();
    verifyTransitions();
    verifyManualEdits();
    verifyFrequencyFadeInheritance();
    verifyLowBassTransitions();
    verifyQueuedFrequencyRelease();
    verifyMappingsAndRestore(bundle);
}
