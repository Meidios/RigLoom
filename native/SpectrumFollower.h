#pragma once
#include <juce_dsp/juce_dsp.h>

namespace vstools {
class SpectrumFollower {
public:
    static constexpr int columns=80;
    using Display=std::array<float,columns>;

    explicit SpectrumFollower(double sampleRate):rate(sampleRate),binHz(rate/size) {
        const double upper=juce::jlimit(21.,20000.,rate*.5);
        for(int x=0;x<=columns;++x)
            edges[x]=20.*std::pow(upper/20.,double(x)/columns)/binHz;
        for(int i=0;i<size;++i){
            window[i]=float(.5-.5*std::cos(juce::MathConstants<double>::twoPi*i/size));
            windowPower+=double(window[i])*window[i];
        }
    }
    double push(float left,float right,double low,double high,bool share,double floor,double ceiling){
        ring[0][head]=left;ring[1][head]=right;
        head=(head+1)%size;
        if(++elapsed<hop)return target;
        elapsed=0;
        for(int ch=0;ch<2;++ch){
            for(int i=0;i<size;++i)scratch[i]=ring[ch][(head+i)%size]*window[i];
            fft.performRealOnlyForwardTransform(scratch.data(),true);
            for(int k=0;k<=size/2;++k){
                const double real=scratch[k*2],imag=scratch[k*2+1];
                const double p=(real*real+imag*imag)*(k==0 || k==size/2?.5:1.);
                powers[k]=ch==0?p:powers[k]+p;
            }
        }
        // Parseval normalization includes stereo averaging and Hann window energy.
        double total=0,band=0;const double first=low/binHz,last=high/binHz;
        for(int k=0;k<=size/2;++k){
            const double power=powers[k]/(size*windowPower);
            total+=power;
            band+=power*juce::jlimit(0.,1.,std::min(last,k+.5)-std::max(first,k-.5));
        }
        target=share?(total>1.e-7?band/total:0.):
            (10.*std::log10(std::max(1.e-12,band))-floor)/std::max(.1,ceiling-floor);
        target=juce::jlimit(0.,1.,target);
        return target;
    }
    Display displayPower() const {
        Display plot{};
        for(int x=0;x<columns;++x){
            const int a=juce::jlimit(0,size/2,juce::roundToInt(edges[x]));
            const int b=juce::jlimit(a,size/2,juce::roundToInt(edges[x+1]));
            const double peak=*std::max_element(powers.begin()+a,powers.begin()+b+1)/(size*windowPower);
            plot[x]=float(peak);
        }
        return plot;
    }
private:
    static constexpr int order=12,size=1<<order,hop=512;
    double rate,binHz,windowPower=0,target=0;
    juce::dsp::FFT fft{order};
    int head=0,elapsed=0;
    std::array<std::array<float,size>,2> ring{};
    std::array<float,size> window{};
    std::array<float,size*2> scratch{};
    std::array<double,size/2+1> powers{};
    std::array<double,columns+1> edges{};
};
}
