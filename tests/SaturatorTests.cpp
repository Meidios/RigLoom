#include "Chain.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <ebur128.h>
#include <complex>
#include <iostream>

using namespace vstools;
std::unique_ptr<AudioPluginInstance> loadBouncePlugin(const File&,const String&);
void verifyNativeEffectCard(AudioProcessor&,const String&);
namespace {
using Audio=AudioBuffer<float>;
constexpr int fs=48000;
constexpr double tau=MathConstants<double>::twoPi;
var patch(double drive,double focus,double mix=1,double output=0,bool parallel=false){
    auto sat=object({{"id","sat"},{"kind","saturator"},{"driveDb",drive},{"focus",focus},{"wetMix",mix},{"outputDb",output}});
    auto links=JSON::parse(R"([{"from":"IN","to":"sat"},{"from":"sat","to":"OUT"}])");
    if(parallel)links.getArray()->add(object({{"from","IN"},{"to","OUT"}}));
    return object({{"mods",Array<var>{sat}},{"controls",Array<var>{}},{"positions",object({})},{"links",links}});
}
std::unique_ptr<AudioProcessor> processor(const File& package,const var& model,int rate,int block){
    Chain source;source.editPatch(model.clone());auto xml=source.snapshot("Saturator");
    require(xml->getIntAttribute("version")==28,"Saturator snapshot version");
    const auto text=xml->toString();
    std::unique_ptr<AudioProcessor> fx;
    if(package!=File{})fx=loadBouncePlugin(package,text);
    else{
        fx.reset(createPluginFilter());fx->setStateInformation(text.toRawUTF8(),(int)text.getNumBytesAsUTF8());
        MemoryBlock state;fx->getStateInformation(state);fx.reset(createPluginFilter());fx->setStateInformation(state.getData(),(int)state.getSize());
    }
    fx->setNonRealtime(true);fx->prepareToPlay(rate,block);return fx;
}
void process(AudioProcessor& fx,Audio& audio,int block){
    MidiBuffer midi;
    for(int i=0;i<audio.getNumSamples();i+=block){
        float* channels[]{audio.getWritePointer(0,i),audio.getWritePointer(1,i)};
        Audio slice(channels,2,jmin(block,audio.getNumSamples()-i));fx.processBlock(slice,midi);
    }
}
// Emulate DAW delay compensation: render the complete input and then trim exactly the reported latency.
Audio render(const File& package,const var& model,const Audio& source,int rate=fs,int block=127,int* reported=nullptr){
    auto fx=processor(package,model,rate,block);const int latency=fx->getLatencySamples();
    require(latency>=0 && latency<rate/100,"Unexpected Saturator latency");if(reported)*reported=latency;
    const int frames=source.getNumSamples();
    Audio full(2,frames+latency);full.clear();
    for(int ch=0;ch<2;++ch)full.copyFrom(ch,0,source,ch,0,frames);
    process(*fx,full,block);
    Audio out(2,frames);for(int ch=0;ch<2;++ch)out.copyFrom(ch,0,full,ch,latency,frames);
    return out;
}
double peakDifference(const Audio& a,const Audio& b){
    double diff=0;
    for(int ch=0;ch<2;++ch)for(int i=0;i<a.getNumSamples();++i)
        diff=jmax(diff,std::abs((double)a.getSample(ch,i)-b.getSample(ch,i)));
    return diff;
}
void nullAndMix(const File& package){
    Audio noise(2,4096);Random rng(776);
    for(int ch=0;ch<2;++ch)for(int i=0;i<noise.getNumSamples();++i)noise.setSample(ch,i,rng.nextFloat()*.8f-.4f);
    for(int rate:{32000,44100,48000,96000}){
        int latency=0;
        for(double focus:{-1.,0.,1.})for(double mix:{0.,.5,1.})
            require(peakDifference(render(package,patch(0,focus,mix),noise,rate,17,&latency),noise)==0,"Zero Drive stereo null after host compensation");
        require(latency>0,"Host must report the FIR delay");
        const auto wet=render(package,patch(18,.45),noise,rate,127);
        const auto mixed=render(package,patch(18,.45,.5),noise,rate,17);
        const auto parallel=render(package,patch(18,.45,1,0,true),noise,rate,257);
        double mixError=0,parallelError=0;
        for(int ch=0;ch<2;++ch)for(int i=0;i<noise.getNumSamples();++i){
            const double sum=(double)wet.getSample(ch,i)+noise.getSample(ch,i);
            mixError=jmax(mixError,std::abs(sum*.5-mixed.getSample(ch,i)));
            parallelError=jmax(parallelError,std::abs(sum-parallel.getSample(ch,i)));
        }
        require(mixError<1.e-6 && parallelError<1.e-6,"Wet/dry or parallel graph compensation");
        require(peakDifference(render(package,patch(24,1,0),noise,rate),noise)==0,"Mix zero is dry at maximum Drive");
        std::cout<<rate<<" Hz: "<<latency<<" samples, null 0, mix and parallel peak errors "<<mixError<<", "<<parallelError<<"\n";
    }
    Audio impulse(2,2048);impulse.clear();impulse.setSample(0,1024,.00001f);
    for(double focus:{-1.,0.,1.}){
        auto response=render(package,patch(18,focus),impulse);const auto* p=response.getReadPointer(0);
        double symmetry=0;for(int j=1;j<=400;++j)symmetry=jmax(symmetry,std::abs((double)p[1024-j]-p[1024+j]));
        require(symmetry<2.e-8 && std::max_element(p,p+2048)-p==1024 && response.getMagnitude(1,0,2048)==0,"Linear-phase wet path and stereo isolation");
    }
    auto bypass=patch(18,-1);bypass["mods"][0].getDynamicObject()->setProperty("bypass",true);int samples=-1;
    require(peakDifference(render(package,bypass,noise,fs,127,&samples),noise)==0 && samples==0,"Node bypass timing");
    auto host=processor(package,patch(18,-1),fs,127);
    auto* bypassParameter=host->getBypassParameter();require(bypassParameter!=nullptr,"Host Bypass parameter");
    bypassParameter->setValueNotifyingHost(1.f);
    Audio hostImpulse(2,2048);hostImpulse.clear();hostImpulse.setSample(1,100,.625f);process(*host,hostImpulse,127);
    const int arrival=100+host->getLatencySamples();
    require(hostImpulse.getSample(1,arrival)==.625f && hostImpulse.getMagnitude(0,0,2048)==0
        && hostImpulse.getMagnitude(1,0,arrival)==0,"DAW bypass must deliver latency-compensated dry input");
    {
        Chain chain(true);chain.prepare(fs,17);chain.editPatch(patch(18,1,.5,0,true));
        for(bool hostBypass:{false,true}){
            Audio end(2,17);end.clear();end.setSample(0,16,.75f);chain.process(end,nullptr,hostBypass);
            chain.resetTimeEffects();Audio silence(2,512);silence.clear();chain.process(silence,nullptr,hostBypass);
            require(silence.getMagnitude(0,512)==0,"Transport reset clears the wet, parallel and DAW bypass delay lines");
        }
        Chain reference;reference.prepare(fs,17);reference.editPatch(patch(18,1,.5,0,true));
        auto original=chain.patch().clone();Audio head(2,17);head.clear();head.setSample(0,16,.75f);Audio ref;ref.makeCopyOf(head);
        chain.process(head);reference.process(ref);
        original["mods"][0].getDynamicObject()->setProperty("name","Bass Colour");chain.editPatch(original);
        Audio next(2,512);next.clear();ref.makeCopyOf(next);chain.process(next);reference.process(ref);
        require(peakDifference(next,ref)==0,"A live edit preserves pending Saturator and parallel audio");
    }
    auto mapped=patch(18,0);
    mapped["mods"].getArray()->add(object({{"id","lfo"},{"kind","lfo"},{"wave","square"},{"phase",.25},{"rate",.01},{"bipolar",false}}));
    mapped.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([{"from":"lfo","to":"sat","key":"focus","depth":0.5}])"));
    Audio data(2,18000);data.clear();for(int ch=0;ch<2;++ch)data.copyFrom(ch,10000,noise,ch,0,4096);
    require(peakDifference(render(package,mapped,data),render(package,patch(18,1),data))<1.e-6,"Snapshot preserves audible Focus modulation");
}
double db(double x){return 20.*std::log10(jmax(x,1.e-10));}
std::complex<double> component(const Audio& audio,int start,int size,int bin){
    std::complex<double> result{};
    for(int i=0;i<size;++i)result+=(double)audio.getSample(0,start+i)*std::polar(1.,-tau*bin*i/size);
    return result*(2./size);
}
void twoTone(const File& package){
    constexpr int n=8192,lo=17,hi=617;Audio dual(2,3*n);dual.clear();
    for(int i=0;i<3*n;++i)dual.setSample(0,i,(float)(.34*std::sin(tau*lo*i/n)+.34*std::sin(tau*hi*i/n)));
    for(double focus:{-1.,0.,1.}){
        const auto out=render(package,patch(18,focus),dual);
        auto magnitude=[&](int bin){return std::abs(component(out,n,n,bin));};
        const double lowH3=db(magnitude(3*lo)/magnitude(lo)),highH3=db(magnitude(3*hi)/magnitude(hi));
        const double lowH5=db(magnitude(5*lo)/magnitude(lo)),highH5=db(magnitude(5*hi)/magnitude(hi));
        const double im=db(magnitude(hi+2*lo)/magnitude(hi));
        if(focus<0)require(lowH5<lowH3 && lowH5>-45 && highH5<-65,"Low Focus fifth harmonic");
        if(focus>0)require(highH5<highH3 && highH5>-45 && lowH5<-65,"High Focus fifth harmonic");
        std::cout<<"Focus "<<focus<<" dual tone: low H3 "<<lowH3<<" dBc, high H3 "<<highH3<<" dBc, low/high H5 "<<lowH5<<"/"<<highH5<<" dBc, upper IM3 "<<im<<" dBc\n";
        if(focus<0)require(lowH3>-28 && highH3<-65,"Low Focus harmonics");
        if(focus>0)require(highH3>-28 && lowH3<-65,"High Focus harmonics");
        if(focus==0)require(im>-32,"Wide Focus two-tone intermodulation");
        else require(im<-50,"Band focus must reduce cross-band intermodulation");
    }
}
void aliasSweep(const File& package,double drive){
    // All true odd harmonics of 9–19 kHz exceed Nyquist at 48 kHz.
    // Fit local in-phase and quadrature fundamentals; measure the remaining in-band energy.
    const double g=Decibels::decibelsToGain(drive),k=std::sqrt(g*g-1),amplitude=.5,seconds=2.;
    const int frames=(int)(seconds*fs);Audio sweep(2,frames);sweep.clear();
    std::vector<double> phases((size_t)frames),plain((size_t)frames),adaa((size_t)frames);
    const double ratio=std::log(19000./9000.);double previous=0;
    const auto curve=[&](double x){return g*std::tanh(k*x)/k;};
    const auto integral=[&](double x){return g*std::log(std::cosh(k*x))/(k*k);};
    for(int i=0;i<frames;++i){
        const double t=i/double(fs),p=tau*9000*seconds/ratio*std::expm1(t*ratio/seconds);
        const float x=(float)(amplitude*std::sin(p));phases[(size_t)i]=p;plain[(size_t)i]=curve(x);
        adaa[(size_t)i]=std::abs(x-previous)>1.e-6?(integral(x)-integral(previous))/(x-previous):curve((x+previous)*.5);
        previous=x;sweep.setSample(0,i,x);
    }
    auto out=render(package,patch(drive,0),sweep);
    auto residual=[&](auto sample){
        double error=0,signal=0;
        for(int start=1024;start+512<frames-1024;start+=512){
            double ss=0,cc=0,sc=0,sy=0,cy=0;
            for(int i=start;i<start+512;++i){
                const double s=std::sin(phases[i]),c=std::cos(phases[i]),y=sample(i);
                ss+=s*s;cc+=c*c;sc+=s*c;sy+=s*y;cy+=c*y;
            }
            const double det=ss*cc-sc*sc,a=(sy*cc-cy*sc)/det,b=(cy*ss-sy*sc)/det;
            for(int i=start;i<start+512;++i){
                const double fundamental=a*std::sin(phases[i])+b*std::cos(phases[i]);
                error+=square(sample(i)-fundamental);signal+=square(fundamental);
            }
        }
        return db(std::sqrt(error/signal));
    };
    const auto raw=residual([&](int i){return plain[i];}),firstOrder=residual([&](int i){return adaa[i];});
    const auto actual=residual([&](int i){return (double)out.getSample(0,i);});
    std::cout<<"9-19 kHz sweep, "<<drive<<" dB: base rate "<<raw<<", ADAA1 "<<firstOrder<<", FIR output "<<actual<<" dBc\n";
    require(actual<-78 && actual<firstOrder-20 && actual<raw-30,"Oversampled sweep alias suppression");
}
struct Phrase {Audio bass,metal,mix;};
Phrase makePhrase(){
    constexpr int beat=fs*2/5,frames=beat*16+fs/2;
    Phrase p{Audio(2,frames),Audio(2,frames),Audio(2,frames)};p.bass.clear();p.metal.clear();
    const int notes[]{36,36,43,39,36,46,43,39,34,41,38,34,36,39,43,36};
    const double modes[]{1717,2631,3893,5819,7411,10073};
    for(int beatIndex=0;beatIndex<16;++beatIndex){
        const double hz=440*std::exp2((notes[beatIndex]-69)/12.);
        for(int i=0;i<beat;++i){
            const double t=i/double(fs),phase=tau*hz*t;
            const double envelope=(1-std::exp(-190*t))*std::exp(-5*t)*jmin(1.,(beat-i)/420.);
            const float bass=(float)(.38*envelope*(std::sin(phase)+.16*std::sin(phase*2)+.075*std::sin(phase*3)));
            for(int ch=0;ch<2;++ch)p.bass.setSample(ch,beatIndex*beat+i,bass);
        }
        const int onset=beatIndex*beat+(beatIndex%4==0?0:beat/2);
        for(int i=0;i<fs/3;++i){
            const double t=i/double(fs);for(int ch=0;ch<2;++ch){
                double sum=0;for(int j=0;j<6;++j)sum+=std::sin(tau*modes[j]*(1+.0008*ch)*t+.41*j)
                    *std::exp(-(14.+j*7.)*t)/(1+.38*j);
                const float hit=(float)(.24*(beatIndex%4==0?1.:.76)*(1-std::exp(-2800*t))*sum*jmin(1.,(fs/3-i)/160.));
                p.metal.addSample(ch,onset+i,hit);
            }
        }
    }
    p.mix.makeCopyOf(p.bass);for(int ch=0;ch<2;++ch)p.mix.addFrom(ch,0,p.metal,ch,0,frames);
    return p;
}
double loudness(const Audio& a){
    auto* meter=ebur128_init(2,fs,EBUR128_MODE_I);
    require(meter!=nullptr,"Initialise BS.1770 loudness meter");
    std::vector<float> stereo((size_t)a.getNumSamples()*2);
    for(int i=0;i<a.getNumSamples();++i){stereo[2*i]=a.getSample(0,i);stereo[2*i+1]=a.getSample(1,i);}
    double integrated=0;const int fed=ebur128_add_frames_float(meter,stereo.data(),(size_t)a.getNumSamples());
    const int measured=ebur128_loudness_global(meter,&integrated);ebur128_destroy(&meter);
    require(fed==0 && measured==0 && std::isfinite(integrated),"Measure integrated programme loudness");return integrated;
}
void wav(const Audio& a,const File& file){
    TemporaryFile tmp(".wav");WavAudioFormat format;auto stream=tmp.getFile().createOutputStream();
    std::unique_ptr<AudioFormatWriter> writer(format.createWriterFor(stream.get(),fs,2,24,{},0));
    require(writer!=nullptr,"Create stereo A/B WAV");stream.release();
    require(a.getMagnitude(0,a.getNumSamples())<1 && writer->writeFromAudioSampleBuffer(a,0,a.getNumSamples()),"Unclipped A/B export");
    writer.reset();std::unique_ptr<AudioFormatReader> reader(format.createReaderFor(tmp.getFile().createInputStream().release(),true));
    require(reader && reader->lengthInSamples==a.getNumSamples(),"Reopen Saturator WAV");Audio decoded(2,a.getNumSamples());
    require(reader->read(&decoded,0,a.getNumSamples(),0,true,true) && peakDifference(decoded,a)<2.e-7,"Compare stored A/B audio");
    require(std::abs(loudness(decoded)-loudness(a))<.01 && tmp.getFile().copyFileTo(file),"Verify delivered A/B loudness");
}
void comparison(const File& package,const File& evidence){
    const auto p=makePhrase();double measured[2]{},contrast[2][2]{};
    if(evidence!=File{})wav(p.mix,evidence.getChildFile("Bass-and-Metal-Dry.wav"));
    for(int side=0;side<2;++side){
        const double focus=side==0?-1.:1.;const auto model=patch(18,focus);
        const auto full=render(package,model,p.mix);const double trim=-20.-loudness(full);
        const auto matched=render(package,patch(18,focus,1.,trim),p.mix);
        measured[side]=loudness(matched);
        for(int stem=0;stem<2;++stem){
            const auto& source=stem==0?p.bass:p.metal;
            auto hot=render(package,model,source);Audio quiet;quiet.makeCopyOf(source);quiet.applyGain(1.f/256);
            auto linear=render(package,model,quiet);double energy=0,difference=0;
            for(int ch=0;ch<2;++ch)for(int i=0;i<hot.getNumSamples();++i){
                const double y=hot.getSample(ch,i);
                difference+=square(y-256.*linear.getSample(ch,i));energy+=y*y;
            }
            contrast[side][stem]=db(std::sqrt(difference/energy));
        }
        std::cout<<"Focus "<<focus<<": Output "<<trim<<" dB, "<<measured[side]<<" LUFS-I, bass/metal nonlinear residual "
            <<contrast[side][0]<<", "<<contrast[side][1]<<" dB rel output\n";
        if(evidence!=File{})wav(matched,evidence.getChildFile(side==0?"A.wav":"B.wav"));
    }
    require(std::abs(measured[0]+20)<.1 && std::abs(measured[1]+20)<.1 && std::abs(measured[0]-measured[1])<.1,"Level-matched A/B programme");
    require(contrast[0][0]>contrast[1][0]+20 && contrast[1][1]>contrast[0][1]+20,"Focus must change which stem receives nonlinear colour");
}
}
void benchmarkSaturator(const File& package){
    // Same broadband stereo stream, block size and gain for both builds. Excludes disk, instantiation and prepare.
    auto fx=processor(package,patch(18,0),fs,128);const auto phrase=makePhrase();
    std::vector<double> loads;
    for(int i=0;i<5;++i){
        Audio copy;copy.makeCopyOf(phrase.mix);const auto start=Time::getMillisecondCounterHiRes();
        process(*fx,copy,128);const double elapsed=Time::getMillisecondCounterHiRes()-start;
        if(i>0)loads.push_back(elapsed*fs/(1000.*copy.getNumSamples()));
    }
    std::sort(loads.begin(),loads.end());std::cout<<"48 kHz stereo x128: "<<50*(loads[1]+loads[2])<<"% of realtime (median), latency "<<fx->getLatencySamples()<<" samples\n";
}
void testSaturator(const File& package,const File& evidence){
    nullAndMix(package);twoTone(package);aliasSweep(package,18);aliasSweep(package,24);comparison(package,evidence);
    if(package==File{}){auto fx=processor(package,patch(18,-.5),fs,127);verifyNativeEffectCard(*fx,"Saturator");}
}
