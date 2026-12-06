#include "Chain.h"
#include "AnalysisPlots.h"
#include <ebur128.h>

namespace vstools {
namespace {
struct Levels {
    std::array<float,2> amplitude{};
    float monoPeak=0;
    double momentary=-INFINITY,shortTerm=-INFINITY,integrated=-INFINITY;
    double correlation=std::numeric_limits<double>::quiet_NaN();
};
var finiteReading(double db) {return std::isfinite(db)?var(db):var();}
class LoudnessMeasurement {
public:
    explicit LoudnessMeasurement(double rate):step(jmax(1,roundToInt(rate/10))){
        static CriticalSection initLock;
        const ScopedLock init(initLock);
        // Histogram mode keeps gated programme history bounded during long sessions.
        meter=ebur128_init(2,(unsigned long)std::llround(rate),EBUR128_MODE_I|EBUR128_MODE_HISTOGRAM);
        require(meter!=nullptr,"Cannot initialise the loudness meter.");
    }
    ~LoudnessMeasurement(){ebur128_destroy(&meter);}
    void feed(const AudioBuffer<float>& buffer,int start,int count,Levels& levels){
        // Read one disjoint 100 ms K-weighted window once. Reuse its energy for both rolling readings.
        std::array<float,512> stereo;
        while(count>0){
            const int n=jmin(count,step-elapsed,(int)stereo.size()/2);
            for(int i=0;i<n;++i){stereo[2*i]=buffer.getSample(0,start+i);stereo[2*i+1]=buffer.getSample(1,start+i);}
            ebur128_add_frames_float(meter,stereo.data(),(size_t)n);
            start+=n;count-=n;elapsed+=n;
            if(elapsed!=step)continue;
            elapsed=0;double db=-INFINITY;
            ebur128_loudness_window(meter,100,&db);
            history[cursor]=std::isfinite(db)?std::pow(10.,db/10.):0.;
            cursor=(cursor+1)%30;filled=jmin(30,filled+1);
            levels.momentary=average(4);levels.shortTerm=average(30);
            ebur128_loudness_global(meter,&levels.integrated);
        }
    }
private:
    double average(int windows) const {
        if(filled<windows)return -INFINITY;
        double sum=0;
        for(int i=1;i<=windows;++i)sum+=history[(cursor+30-i)%30];
        return sum>0?10.*std::log10(sum/windows):-INFINITY;
    }
    ebur128_state* meter=nullptr;
    std::array<double,30> history{};
    int step,elapsed=0,cursor=0,filled=0;
};
class StereoCorrelation {
public:
    explicit StereoCorrelation(double rate):samples((size_t)jmax(1,roundToInt(rate*.3))){}
    double feed(const AudioBuffer<float>& buffer,int start,int count){
        const auto* left=buffer.getReadPointer(0,start);
        const auto* right=buffer.getReadPointer(1,start);
        for(int i=0;i<count;++i){
            const auto old=samples[cursor];
            const float l=std::isfinite(left[i])?left[i]:0.f,r=std::isfinite(right[i])?right[i]:0.f;
            ll+=double(l)*l-double(old[0])*old[0];rr+=double(r)*r-double(old[1])*old[1];
            lr+=double(l)*r-double(old[0])*old[1];samples[cursor]={l,r};
            if(++cursor==samples.size())cursor=0;
        }
        const auto floor=1.e-12*double(samples.size());
        return ll>floor && rr>floor?jlimit(-1.,1.,lr/std::sqrt(ll*rr)):std::numeric_limits<double>::quiet_NaN();
    }
private:
    std::vector<std::array<float,2>> samples;
    size_t cursor=0;
    double ll=0,rr=0,lr=0;
};
}
class AnalysisSignal {
public:
    AnalysisSignal(double rate,bool loudness,bool scope,bool spectrum,bool mono,bool measureCorrelation)
        :peakRelease(std::pow(10.,-20./(20.*rate))),measureMono(mono){
        if(loudness)meter=std::make_unique<LoudnessMeasurement>(rate);
        if(scope || spectrum)plots=std::make_unique<AnalysisPlots>(rate,scope,spectrum);
        if(measureCorrelation)correlation=std::make_unique<StereoCorrelation>(rate);
    }
    void feed(const AudioBuffer<float>& buffer,int start,int count){
        if(plots)plots->push(buffer,start,count);
        const double release=std::pow(peakRelease,count);
        for(int ch=0;ch<2;++ch)levels.amplitude[ch]=jmax((float)(levels.amplitude[ch]*release),buffer.getMagnitude(ch,start,count));
        if(measureMono){
            const auto* left=buffer.getReadPointer(0,start);
            const auto* right=buffer.getReadPointer(1,start);
            float peak=(float)(levels.monoPeak*release);
            for(int i=0;i<count;++i)peak=jmax(peak,std::abs(.5f*left[i]+.5f*right[i]));
            levels.monoPeak=peak;
        }
        if(meter)meter->feed(buffer,start,count,levels);
        if(correlation)levels.correlation=correlation->feed(buffer,start,count);
    }
    Levels levels;
    std::unique_ptr<AnalysisPlots> plots;
    std::unique_ptr<LoudnessMeasurement> meter;
    std::unique_ptr<StereoCorrelation> correlation;
private:
    double peakRelease;
    bool measureMono;
};
Analysis::Analysis(const Slots& slots,const var& model,double rate):sampleRate(rate){
    auto add=[&](const String& id,int count){
        starts.push_back((int)sources.size());
        for(int p=0;p<count;++p)sources.push_back({id,p});
    };
    add("IN",1);
    for(const auto& slot:slots)add(slot->id,1);
    add({},0);
    if(auto* mods=model["mods"].getArray())for(const auto& m:*mods){
        const auto kind=m["kind"].toString();
        add(m["id"].toString(),hasBuiltinAudioPorts(kind)?utilityOutputs(m):0);
    }
    starts.push_back((int)sources.size());
    if(const auto* list=model["analyzers"].getArray()){
        for(const auto& meter:*list){
            const String id=meter["source"].toString();
            if(id.isEmpty())continue;
            auto index=id=="IN"?-1:audioNodeIndex(slots,model,id);
            require(id=="IN" || index>=0,"Unknown analyzer input.");
            int base=starts[index+1],port=readOutputPort(meter["sourcePort"],starts[index+2]-base);
            auto it=sources.begin()+base+port;
            const auto kind=meter["kind"].toString();
            it->loudness|=kind=="loudness";it->scope|=kind=="oscilloscope";it->spectrum|=kind=="spectrum";
            it->monoPeak|=kind=="monoPeak";
            it->correlation|=kind=="correlation";
            meters.push_back({meter["id"].toString(),(int)(it-sources.begin()),kind});
        }
        for(const auto& m:meters){
            auto& s=sources[m.source];
            if(!s.signal)s.signal=std::make_shared<AnalysisSignal>(rate,s.loudness,s.scope,s.spectrum,s.monoPeak,s.correlation);
        }
    }
}
void Analysis::inherit(Analysis& previous){
    if(sampleRate!=previous.sampleRate)return;
    for(auto& s:sources)if(s.signal){
        for(auto& old:previous.sources)if(old.signal && s.id==old.id && s.port==old.port){
            s.signal->levels.amplitude=old.signal->levels.amplitude;
            if(s.monoPeak && old.monoPeak)s.signal->levels.monoPeak=old.signal->levels.monoPeak;
            if(s.correlation && old.correlation){
                s.signal->correlation.swap(old.signal->correlation);
                s.signal->levels.correlation=old.signal->levels.correlation;
            }
            if(s.loudness && old.loudness){
                s.signal->meter.swap(old.signal->meter);
                s.signal->levels.momentary=old.signal->levels.momentary;
                s.signal->levels.shortTerm=old.signal->levels.shortTerm;
                s.signal->levels.integrated=old.signal->levels.integrated;
            }
            if(s.scope==old.scope && s.spectrum==old.spectrum)s.signal->plots.swap(old.signal->plots);
            break;
        }
    }
}
void Analysis::process(int source,const AudioBuffer<float>& buffer,int start,int count,int port){
    if(auto* s=sources[starts[source+1]+port].signal.get())s->feed(buffer,start,count);
}
void Analysis::appendReadings(var& result,const CriticalSection& lock) const {
    if(meters.empty())return;
    std::vector<Levels> values(sources.size());
    {const ScopedLock guard(lock);for(size_t i=0;i<sources.size();++i)if(sources[i].signal)values[i]=sources[i].signal->levels;}
    for(const auto& s:sources)if(s.signal && s.signal->plots)s.signal->plots->read(lock);
    for(const auto& m:meters){
        if(m.kind=="oscilloscope" || m.kind=="spectrum"){
            const auto& plots=*sources[m.source].signal->plots;
            result.getDynamicObject()->setProperty(m.id,m.kind=="oscilloscope"?plots.scopeFrame:plots.spectrumFrame);
            continue;
        }
        const auto& v=values[m.source];
        const auto peak=[](float amp){return amp>0?finiteReading(20.*std::log10(amp)):var();};
        var reading;
        if(m.kind=="loudness")
            reading=object({{"m",finiteReading(v.momentary)},{"s",finiteReading(v.shortTerm)},{"i",finiteReading(v.integrated)}});
        else if(m.kind=="monoPeak")reading=object({{"mono",peak(v.monoPeak)}});
        else if(m.kind=="correlation")reading=object({{"correlation",finiteReading(v.correlation)}});
        else reading=object({{"l",peak(v.amplitude[0])},{"r",peak(v.amplitude[1])}});
        result.getDynamicObject()->setProperty(m.id,reading);
    }
}
bool Analysis::routingChanged(const var& before,const var& after){
    const auto& a=before["analyzers"];const auto& b=after["analyzers"];
    if(a.size()!=b.size())return true;
    for(int i=0;i<a.size();++i)
        for(const auto key:{"id","kind","source","sourcePort"})if(a[i][key]!=b[i][key])return true;
    return false;
}
}
