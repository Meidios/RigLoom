#include "ParametricEQ.h"

namespace vstools {
using namespace juce;
namespace {
constexpr int period=16;
constexpr std::array<double,6> identity{1.,0.,0.,1.,0.,0.};
}
ParametricEQ::ParametricEQ(double sampleRate,const Bands& bands)
    :rate(sampleRate),slew(1.-std::exp(-period/(rate*.005))),target(bands),current(bands){
    for(size_t i=0;i<filters.size();++i)filters[i].coefficients=design(current[i]);
}
ParametricEQ::Pair ParametricEQ::design(const Band& b) const {
    using IIR=dsp::IIR::ArrayCoefficients<double>;
    Pair sections{identity,identity};
    const auto limit=[this](double freq){return jmin(freq,rate*.49);};
    const double f=limit(b.freqHz),g=Decibels::decibelsToGain(b.gainDb);
    constexpr double butterworth=.7071067811865476;
    switch(b.type){
        case bell: if(b.gainDb!=0)sections[0]=IIR::makePeakFilter(rate,f,b.q,g);break;
        case lowShelf: if(b.gainDb!=0)sections[0]=IIR::makeLowShelf(rate,f,butterworth,g);break;
        case highShelf: if(b.gainDb!=0)sections[0]=IIR::makeHighShelf(rate,f,butterworth,g);break;
        case passiveLow:
            // The low shelf and broad, higher-frequency loss have independent gains.
            if(b.boostDb!=0)sections[0]=IIR::makeLowShelf(rate,limit(f*1.6),butterworth,Decibels::decibelsToGain(b.boostDb));
            if(b.attenDb!=0)sections[1]=IIR::makePeakFilter(rate,limit(f*3.5),.62,Decibels::decibelsToGain(-b.attenDb));
            break;
        case hp: case lp:{
            const auto pass=[&](double q){return b.type==hp?IIR::makeHighPass(rate,f,q):IIR::makeLowPass(rate,f,q);};
            sections[0]=pass(b.slope==24?.541196100146197:butterworth);
            if(b.slope==24)sections[1]=pass(1.306562964876377);
            break;
        }
        case off:break;
    }
    for(auto& c:sections){const double a0=c[3];for(double& value:c)value/=a0;}
    return sections;
}
void ParametricEQ::inherit(const ParametricEQ& old){
    if(rate!=old.rate)return;
    for(size_t i=0;i<target.size();++i){
        if(target[i].type!=old.target[i].type || target[i].slope!=old.target[i].slope)continue;
        filters[i]=old.filters[i];current[i]=old.current[i];
    }
    clock=old.clock;
}
void ParametricEQ::setParameter(int slot,std::string_view key,double v){
    auto& b=target[(size_t)slot];
    if(key=="freqHz")b.freqHz=v;
    else if(key=="gainDb")b.gainDb=v;
    else if(key=="q")b.q=v;
    else if(key=="boostDb")b.boostDb=v;
    else if(key=="attenDb")b.attenDb=v;
}
void ParametricEQ::frame(float& left,float& right){
    double signal[2]{left,right};
    for(size_t i=0;i<target.size();++i){
        auto& b=current[i];const auto& dest=target[i];auto& filter=filters[i];
        if(b.type==off)continue;
        if(clock==0 && !(b==dest)){
            const auto approach=[this](double v,double end){return std::abs(v-end)<1.e-7*jmax(1.,std::abs(end))?end:v+(end-v)*slew;};
            b.freqHz=approach(b.freqHz,dest.freqHz);b.q=approach(b.q,dest.q);
            b.gainDb=approach(b.gainDb,dest.gainDb);b.boostDb=approach(b.boostDb,dest.boostDb);
            b.attenDb=approach(b.attenDb,dest.attenDb);filter.coefficients=design(b);
        }
        for(size_t stage=0;stage<filter.coefficients.size();++stage){
            const auto& c=filter.coefficients[stage];
            for(int ch=0;ch<2;++ch){
                auto& z=filter.state[stage][ch];const double x=signal[ch],y=c[0]*x+z[0];
                z[0]=c[1]*x-c[4]*y+z[1];z[1]=c[2]*x-c[5]*y;signal[ch]=y;
            }
        }
    }
    clock=(clock+1)%period;left=(float)signal[0];right=(float)signal[1];
}
void ParametricEQ::response(const Bands& bands,float* db,int count) const {
    std::array<Pair,4> sections;
    for(size_t i=0;i<bands.size();++i)sections[i]=design(bands[i]);
    const double span=std::log(jmin(20000.,rate*.49)/20.);
    for(int i=0;i<count;++i){
        const double hz=20.*std::exp(span*i/jmax(1,count-1));
        const auto z=std::polar(1.,-MathConstants<double>::twoPi*hz/rate),z2=z*z;
        double magnitude=1.;
        for(size_t band=0;band<bands.size();++band){
            if(bands[band].type==off)continue;
            for(const auto& c:sections[band])
                magnitude*=std::abs((c[0]+c[1]*z+c[2]*z2)/(1.+c[4]*z+c[5]*z2));
        }
        db[i]=(float)Decibels::gainToDecibels(magnitude,-96.);
    }
}
var ParametricEQ::plot(const Bands& bands){
    if(cached.isObject() && plotted==bands)return cached;
    plotted=bands;const double maxHz=jmin(20000.,rate*.49);
    std::vector<double> frequencies;
    for(int i=0;i<=288;++i)frequencies.push_back(20.*std::pow(maxHz/20.,i/288.));
    // Include the centre and flanks of narrow peaks in the drawing.
    for(const auto& b:bands)if(b.type!=off)
        for(int j=-12;j<=12;++j)frequencies.push_back(jlimit(20.,maxHz,b.freqHz*std::exp2(j/(12.*b.q))));
    std::sort(frequencies.begin(),frequencies.end());
    frequencies.erase(std::unique(frequencies.begin(),frequencies.end()),frequencies.end());
    std::vector<double> total(frequencies.size());
    Array<var> parts,hz,levels,shape;
    for(double f:frequencies)hz.add(f);
    for(const auto& b:bands){
        shape.add(Array<var>{(int)b.type,b.freqHz,b.gainDb,b.q,b.boostDb,b.attenDb,b.slope});
        Array<var> part;
        if(b.type!=off){
            const auto c=design(b);
            dsp::IIR::Coefficients<double> first(c[0]),second(c[1]);
            for(size_t j=0;j<frequencies.size();++j){
                const double f=frequencies[j];
                const double db=Decibels::gainToDecibels(first.getMagnitudeForFrequency(f,rate)*second.getMagnitudeForFrequency(f,rate),-240.);
                part.add(db);total[j]+=db;
            }
        }
        parts.add(part);
    }
    for(double v:total)levels.add(v);
    auto data=std::make_unique<DynamicObject>();
    data->setProperty("shape",shape);data->setProperty("hz",hz);data->setProperty("maxHz",maxHz);data->setProperty("bands",parts);data->setProperty("total",levels);
    cached=var(data.release());return cached;
}
}
