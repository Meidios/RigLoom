#include "Chain.h"
#include <juce_audio_utils/juce_audio_utils.h>

using namespace vstools;
namespace {
var analyzer(const char* id,const char* name,const char* kind,int x){
    return object({{"id",id},{"name",name},{"kind",kind},{"source","IN"},
        {"bounds",object({{"x",x},{"y",8},{"width",272},{"height",160}})}});
}
}
void testAnalysisPlots(){
    Chain chain;
    auto patch=chain.patch();
    patch.getDynamicObject()->setProperty("analyzers",Array<var>{
        analyzer("scope","Oscilloscope","oscilloscope",8),analyzer("fft","Spectrum","spectrum",288)});
    chain.editPatch(patch);
    const auto state=chain.snapshot("Analysis");
    for(const int rate:{32000,44100,48000,96000}){
        Chain recovered;recovered.restore(*state);recovered.prepare(rate,512);
        require(JSON::toString(recovered.patch()["analyzers"])==JSON::toString(patch["analyzers"]),"Analyzer configuration round trip");
        const int n=317;
        AudioBuffer<float> block(2,n);MidiBuffer midi;
        const double tone=rate*96./4096;
        int sample=0;
        for(int i=0;i<40;++i){
            for(int j=0;j<n;++j,++sample){
                const float v=.5f*(float)std::sin(sample*MathConstants<double>::twoPi*tone/rate);
                block.setSample(0,j,v);block.setSample(1,j,-v);
            }
            AudioBuffer<float> original;original.makeCopyOf(block);
            recovered.process(block,nullptr,false,&midi);
            for(int ch=0;ch<2;++ch)require(std::equal(block.getReadPointer(ch),block.getReadPointer(ch)+n,original.getReadPointer(ch)),"Plot taps must preserve dry samples");
        }
        auto plots=recovered.panelMeters();const auto& a=plots["scope"]["left"];const auto& b=plots["scope"]["right"];
        require(a.size()>=100 && a.size()==b.size(),"Stereo waveform samples");
        float peak=0;int rises=0;
        for(int i=0;i<a.size();++i){
            require(std::abs(float(a[i])+float(b[i]))<.012,"Anti-phase stereo traces at "+String(rate)+" Hz, point "+String(i)+": "+a[i].toString()+" / "+b[i].toString());
            peak=jmax(peak,float(a[i]));if(i && float(a[i-1])<=0 && float(a[i])>0)++rises;
        }
        require(std::abs(peak-.5)<.005 && std::abs(rises-.02*tone)<2,"Waveform time and level calibration");
        const auto& bands=plots["fft"]["bands"];require(bands.size()>1,"FFT response");
        int highest=0;
        for(int i=1;i<bands.size();++i)if(double(bands[i])>double(bands[highest]))highest=i;
        const double top=plots["fft"]["maxHz"],frequency=20.*std::pow(top/20.,double(highest)/(bands.size()-1));
        require(top==jmin(20000.,rate*.5) && std::abs(std::log(frequency/tone))<.035,"FFT peak frequency and Nyquist limit");
        require(std::abs(double(bands[highest])+6.0206)<.15,"Stereo anti-phase FFT amplitude");
        for(int i=0;i<36;++i){block.clear();recovered.process(block);}
        plots=recovered.panelMeters();
        for(const auto& v:*plots["fft"]["bands"].getArray())require(double(v)==-90.,"Silent FFT floor");
        block.clear();block.setSample(1,n-11,1.f);recovered.process(block);
        auto impulse=recovered.panelMeters();const auto& right=*impulse["scope"]["right"].getArray();
        require(std::any_of(right.begin(),right.end(),[](const var& v){return double(v)==1.;}),"Right-only single-sample transient");
    }
    // Tap each LR Split output separately, then restore the source ports from the snapshot.
    auto split=patch.clone();
    split.getDynamicObject()->setProperty("mods",JSON::parse(R"([{"id":"split","kind":"lrSplit"}])"));
    split.getDynamicObject()->setProperty("links",JSON::parse(R"([{"from":"IN","to":"OUT"},{"from":"IN","to":"split"}])"));
    for(int i=0;i<2;++i){
        auto* a=split["analyzers"][i].getDynamicObject();a->setProperty("source","split");a->setProperty("sourcePort",i);
    }
    chain.editPatch(split);Chain tapped;tapped.restore(*chain.snapshot("Split taps"));tapped.prepare(48000,512);
    AudioBuffer<float> stereo(2,512);
    for(int i=0;i<12;++i){
        for(int j=0;j<512;++j){stereo.setSample(0,j,.5f);stereo.setSample(1,j,0.f);}
        tapped.process(stereo);
    }
    auto readings=tapped.panelMeters();
    require(double(readings["scope"]["left"][0])==.5 && double(readings["scope"]["right"][0])==0.,"Oscilloscope split port");
    for(const auto& v:*readings["fft"]["bands"].getArray())require(double(v)==-90.,"Spectrum split port");
    std::unique_ptr<AudioProcessor> processor(createPluginFilter());
    auto xml=state->toString();processor->setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());
    processor->prepareToPlay(48000,512);
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    AudioBuffer<float> block(2,480);MidiBuffer midi;int sample=0;
    for(int i=0;i<16;++i){
        for(int j=0;j<480;++j,++sample){
            const auto phase=sample*MathConstants<double>::twoPi/48000.;
            const float left=(float)(.48*std::sin(150*phase)+.16*std::sin(600*phase)+.07*std::sin(2250*phase));
            block.setSample(0,j,left);block.setSample(1,j,(float)(.36*std::sin(150*phase+.8)+.12*std::sin(750*phase)));
        }
        processor->processBlock(block,midi);
    }
    for(int i=0;i<12;++i){Thread::sleep(12);Timer::callPendingTimersSynchronously();}
    const auto file=SystemStats::getEnvironmentVariable("RIGLOOM_ANALYZER_PREVIEW",{});
    if(file.isNotEmpty()){
        MemoryOutputStream png;
        require(PNGImageFormat().writeImageToStream(editor->createComponentSnapshot(editor->getLocalBounds()),png),"Render native analyzers");
        require(File(file).replaceWithData(png.getData(),png.getDataSize()),"Save native analyzer preview");
    }
}
