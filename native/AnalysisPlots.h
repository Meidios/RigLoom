#pragma once
#include "Chain.h"
#include <juce_dsp/juce_dsp.h>

namespace vstools {
// One stereo history per tapped port. Only copying is done by the audio callback.
class AnalysisPlots {
public:
    AnalysisPlots(double rate,bool scope,bool spectrum)
        : sampleRate(rate),scopeSamples(scope?jmax(2,roundToInt(.020*rate)):0),
          ring(2,jmax(scopeSamples*2,spectrum?fftSize:0)),frame(2,ring.getNumSamples()) {
        ring.clear();
        if(spectrum)fft=std::make_unique<dsp::FFT>(fftOrder);
    }
    void push(const AudioBuffer<float>& input,int start,int count){
        while(count>0){
            const int n=jmin(count,ring.getNumSamples()-cursor);
            for(int ch=0;ch<2;++ch)ring.copyFrom(ch,cursor,input,ch,start,n);
            cursor=(cursor+n)%ring.getNumSamples();written+=n;start+=n;count-=n;
        }
    }
    void read(const CriticalSection& audioLock){
        {
            const ScopedLock guard(audioLock);
            if(written==lastRead)return;
            const int tail=ring.getNumSamples()-cursor;
            for(int ch=0;ch<2;++ch){
                frame.copyFrom(ch,0,ring,ch,cursor,tail);
                frame.copyFrom(ch,tail,ring,ch,0,cursor);
            }
            lastRead=written;
        }
        if(scopeSamples)scopeFrame=waveform();
        if(fft)spectrumFrame=spectrum();
    }
    var scopeFrame,spectrumFrame;
private:
    static constexpr int fftOrder=12,fftSize=1<<fftOrder,columns=160;
    var waveform() const {
        const int end=frame.getNumSamples()-scopeSamples;
        const int first=end-scopeSamples;
        const int triggerChannel=frame.getMagnitude(1,first,scopeSamples)>frame.getMagnitude(0,first,scopeSamples)?1:0;
        auto* trigger=frame.getReadPointer(triggerChannel);
        int start=end;
        for(int i=end;i>first;--i)if(trigger[i-1]<=0 && trigger[i]>0){start=i;break;}
        auto trace=[&](int channel){
            Array<var> points;points.ensureStorageAllocated(2*columns);
            const float* samples=frame.getReadPointer(channel,start);
            for(int i=0;i<columns;++i){
                const int lo=i*scopeSamples/columns,hi=jmax(lo+1,(i+1)*scopeSamples/columns);
                // Use the first occurrence of both extremes to keep mirrored channels aligned on ties.
                const auto* minimum=std::min_element(samples+lo,samples+hi);
                const auto* maximum=std::max_element(samples+lo,samples+hi);
                // Emit in time order so a short transient survives display downsampling.
                points.add(*std::min(minimum,maximum));
                points.add(*std::max(minimum,maximum));
            }
            return points;
        };
        return object({{"left",trace(0)},{"right",trace(1)}});
    }
    var spectrum(){
        std::array<float,2*fftSize> work{};
        std::array<float,fftSize/2+1> magnitude{};
        for(int ch=0;ch<2;++ch){
            std::copy_n(frame.getReadPointer(ch,frame.getNumSamples()-fftSize),fftSize,work.begin());
            window().multiplyWithWindowingTable(work.data(),fftSize);
            fft->performFrequencyOnlyForwardTransform(work.data(),true);
            for(int k=0;k<=fftSize/2;++k)magnitude[k]=jmax(magnitude[k],work[k]);
        }
        magnitude.front()*=.5f; // DC and Nyquist are single-sided bins.
        magnitude.back()*=.5f;
        const double top=jmin(20000.,sampleRate*.5),ratio=top/20.;
        auto bin=[&](double x){return jlimit(0.,double(fftSize/2),20.*std::pow(ratio,x)*fftSize/sampleRate);};
        Array<var> bands;bands.ensureStorageAllocated(columns);
        for(int i=0;i<columns;++i){
            const double centre=bin(double(i)/(columns-1));
            const int k=(int)centre;
            float level=magnitude[k]+float(centre-k)*(magnitude[jmin(k+1,fftSize/2)]-magnitude[k]);
            const int first=(int)std::ceil(bin(jmax(0.,(i-.5)/(columns-1))));
            const int last=(int)std::floor(bin(jmin(1.,(i+.5)/(columns-1))));
            for(int j=first;j<=last;++j)level=jmax(level,magnitude[j]);
            bands.add(Decibels::gainToDecibels(level*(2.f/fftSize),-90.f));
        }
        return object({{"bands",bands},{"maxHz",top}});
    }
    static const dsp::WindowingFunction<float>& window(){
        static const dsp::WindowingFunction<float> hann(fftSize,dsp::WindowingFunction<float>::hann,true);
        return hann;
    }
    double sampleRate;
    int scopeSamples,cursor=0;
    int64 written=0,lastRead=0;
    AudioBuffer<float> ring,frame;
    std::unique_ptr<dsp::FFT> fft;
};
}
