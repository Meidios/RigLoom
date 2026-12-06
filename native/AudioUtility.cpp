#include "Chain.h"

namespace vstools {
bool isAudioUtility(const String& kind) {
    return kind=="utility" || kind=="gain" || kind=="msSplit" || kind=="lrSplit" || kind=="bandSplit";
}
int utilityOutputs(const var& def) {
    const auto kind=def["kind"].toString();
    if(const auto* module=patchModuleType(kind))return (int)module->audio.size();
    if(kind=="msSplit" || kind=="lrSplit" || kind=="macroOscillator" || kind=="operatorFm")return 2;
    if(kind!="bandSplit")return 1;
    const auto& cuts=def["cuts"];
    if(cuts.isVoid())return 3;
    require(cuts.isArray() && cuts.size()>=1 && cuts.size()<=15,"Choose 2 to 16 frequency bands.");
    return cuts.size()+1;
}
int readOutputPort(const var& value,int count) {
    if(value.isVoid())return 0;
    const double port=(double)value;
    require((value.isInt() || value.isInt64() || value.isDouble()) && std::isfinite(port)
        && port==std::floor(port) && port>=0 && port<count,"Unknown audio output port.");
    return (int)port;
}
AudioUtility::StereoProcessor::StereoProcessor(const var& def,int block,double rate){
    auto number=[&](const char* key,float initial,float lo,float hi){
        const auto v=def.getProperty(key,initial);
        require((v.isInt() || v.isInt64() || v.isDouble()) && (double)v>=lo && (double)v<=hi,
                String("Invalid Utility parameter: ")+key);
        return (float)(double)v;
    };
    auto enabled=[&](const char* key){
        const auto v=def.getProperty(key,false);
        require(v.isBool(),String("Invalid Utility switch: ")+key);
        return (bool)v;
    };
    auto init=[rate](auto& ramp,float value){ramp.reset(rate,.005);ramp.setCurrentAndTargetValue(value);};
    init(trim,Decibels::decibelsToGain(number("gainDb",0,-60,24),-60.f));
    init(volume,Decibels::decibelsToGain(number("volumeDb",0,-60,12),-60.f));
    init(leftPolarity,enabled("invertL")?-1.f:1.f);
    init(rightPolarity,enabled("invertR")?-1.f:1.f);
    init(swap,enabled("swapLR")?1.f:0.f);
    const auto stereoWidth=number("stereoWidth",100,0,200);
    init(width,enabled("mono")?0.f:stereoWidth*.01f);
    init(pan,number("pan",0,-100,100)*.01f);
    init(bassMix,enabled("bassMono")?1.f:0.f);
    init(cutoff,jmin(number("bassHz",120,20,500),(float)(rate*.49)));
    highpass.setType(dsp::StateVariableTPTFilterType::highpass);
    highpass.prepare({rate,(uint32)block,1});
    highpass.setCutoffFrequency(cutoff.getCurrentValue());
}
void AudioUtility::StereoProcessor::inherit(StereoProcessor& old){
    auto carry=[](auto& next,const auto& previous){
        const auto target=next.getTargetValue();
        next=previous;next.setTargetValue(target);
    };
    carry(trim,old.trim);carry(volume,old.volume);
    carry(leftPolarity,old.leftPolarity);carry(rightPolarity,old.rightPolarity);
    carry(swap,old.swap);carry(width,old.width);carry(pan,old.pan);carry(bassMix,old.bassMix);
    carry(cutoff,old.cutoff);std::swap(highpass,old.highpass);
}
void AudioUtility::StereoProcessor::process(AudioBuffer<float>& buffer,int count){
    auto* l=buffer.getWritePointer(0);auto* r=buffer.getWritePointer(1);
    for(int i=0;i<count;++i){
        const float input=trim.getNextValue(),exchange=swap.getNextValue();
        float left=l[i]*input*leftPolarity.getNextValue(),right=r[i]*input*rightPolarity.getNextValue();
        if(exchange==1.f)std::swap(left,right);
        else if(exchange!=0.f){
            const float origL=left;
            left=jmap(exchange,left,right);right=jmap(exchange,right,origL);
        }
        const float side=.5f*left-.5f*right;
        if(cutoff.isSmoothing())highpass.setCutoffFrequency(cutoff.getNextValue());
        // Keep the Side filter warm so switching Bass Mono on does not reset its history.
        const float upperSide=highpass.processSample(0,side);
        const float bass=bassMix.getNextValue(),spread=width.getNextValue();
        if(bass!=0.f || spread!=1.f){
            const float mid=.5f*left+.5f*right;
            const float shapedSide=(bass==1.f?upperSide:jmap(bass,side,upperSide))*spread;
            left=mid+shapedSide;right=mid-shapedSide;
        }
        const float balance=pan.getNextValue(),output=volume.getNextValue();
        l[i]=left*output*(1.f-jmax(0.f,balance));
        r[i]=right*output*(1.f+jmin(0.f,balance));
    }
    highpass.snapToZero();
}
AudioUtility::AudioUtility(const var& def,int block,double rate)
    : id(def["id"].toString()),kind(def["kind"].toString()) {
    int outputs=utilityOutputs(def);
    for(int i=1;i<outputs;++i)extra.emplace_back(2,jmin(block,Modulation::quantum));
    if(kind=="utility")stereo.emplace(def,block,rate);
    auto initGain=[&](SmoothedValue<float>& ramp,const char* key,float maximum=12.f){
        const auto db=def.getProperty(key,0.);
        require((db.isInt() || db.isDouble() || db.isInt64()) && (double)db>=-60 && (double)db<=maximum,
                String("Invalid output gain: ")+key);
        ramp.reset(rate,.005);
        ramp.setCurrentAndTargetValue(Decibels::decibelsToGain((float)(double)db,-60.f));
    };
    if(kind=="gain")initGain(gain,"gainDb",24);
    if(kind=="audioMixer")initGain(gain,"outputGainDb");
    if(kind=="msSplit" || kind=="lrSplit"){
        const bool lr=kind=="lrSplit";
        initGain(gain,lr?"leftGainDb":"midGainDb");
        initGain(secondGain,lr?"rightGainDb":"sideGainDb");
    }
    if(kind!="bandSplit")return;
    const auto cuts=def.getProperty("cuts",Array<var>{250,2500});
    dsp::ProcessSpec spec{rate,(uint32)block,2};
    double previous=0;
    for(int i=0;i<cuts.size();++i){
        const auto& v=cuts[i]; double hz=(double)v;
        require((v.isDouble() || v.isInt() || v.isInt64()) && hz>=20 && hz<=20000 && hz>previous,"Crossover frequencies must increase from 20 Hz to 20 kHz.");
        previous=hz;
        auto& bank=crossovers.emplace_back();
        bank.frequency=(float)jmin(hz,.49*rate);
        bank.split.prepare(spec);bank.split.setCutoffFrequency(bank.frequency);
        bank.align.resize(i);
        for(auto& allpass:bank.align){
            allpass.prepare(spec);allpass.setType(Filter::Type::allpass);
            allpass.setCutoffFrequency(bank.frequency);
        }
    }
}
void AudioUtility::setParameter(std::string_view key,int element,double value,const var& definition,double rate){
    const float v=(float)value;
    if(stereo){
        auto& s=*stereo;
        if(key=="gainDb")s.trim.setTargetValue(Decibels::decibelsToGain(v,-60.f));
        else if(key=="volumeDb")s.volume.setTargetValue(Decibels::decibelsToGain(v,-60.f));
        else if(key=="pan")s.pan.setTargetValue(v*.01f);
        else if(key=="stereoWidth" || key=="mono")
            s.width.setTargetValue((bool)definition["mono"]?0.f:.01f*(float)(double)definition.getProperty("stereoWidth",100.));
        else if(key=="bassHz")s.cutoff.setTargetValue(jmin(v,(float)(rate*.49)));
        else if(key=="bassMono")s.bassMix.setTargetValue(v);
        else if(key=="invertL")s.leftPolarity.setTargetValue(v?-1.f:1.f);
        else if(key=="invertR")s.rightPolarity.setTargetValue(v?-1.f:1.f);
        else if(key=="swapLR")s.swap.setTargetValue(v);
    }else if(key=="cut"){
        auto& bank=crossovers[element];
        const float hz=jmin(v,(float)(rate*.49));
        if(bank.frequency==hz)return;
        bank.frequency=hz;bank.split.setCutoffFrequency(hz);
        for(auto& filter:bank.align)filter.setCutoffFrequency(hz);
    }else{
        auto& ramp=key=="rightGainDb" || key=="sideGainDb"?secondGain:gain;
        ramp.setTargetValue(Decibels::decibelsToGain(v,-60.f));
    }
}
void AudioUtility::inherit(AudioUtility& old) {
    if(kind!=old.kind || crossovers.size()!=old.crossovers.size())return;
    if(stereo){stereo->inherit(*old.stereo);return;}
    auto target=gain.getTargetValue();gain=old.gain;gain.setTargetValue(target);
    target=secondGain.getTargetValue();secondGain=old.secondGain;secondGain.setTargetValue(target);
    for(size_t i=0;i<crossovers.size();++i){
        auto& bank=crossovers[i];auto next=bank.frequency;
        std::swap(bank,old.crossovers[i]);
        if(next==bank.frequency)continue;
        bank.frequency=next;bank.split.setCutoffFrequency(next);
        for(auto& filter:bank.align)filter.setCutoffFrequency(next);
    }
}
void AudioUtility::process(AudioBuffer<float>& first,int count,AudioBuffer<float>* dry) {
    if(stereo){stereo->process(first,count);return;}
    if(kind=="gain" || kind=="audioMixer"){
        const auto start=gain.getCurrentValue(),end=gain.skip(count);
        first.applyGainRamp(0,count,start,end);
        if(dry)dry->applyGainRamp(0,count,start,end);
        return;
    }
    if(kind!="bandSplit"){
        auto* l=first.getWritePointer(0);auto* r=first.getWritePointer(1);
        auto* otherL=extra.front().getWritePointer(0);auto* otherR=extra.front().getWritePointer(1);
        const bool leftRight=kind=="lrSplit";
        for(int s=0;s<count;++s){
            float left=l[s],right=r[s];
            const float a=gain.getNextValue(),b=secondGain.getNextValue();
            if(leftRight){l[s]=a*left;r[s]=0;otherL[s]=0;otherR[s]=b*right;}
            else {float mid=.5f*(left+right)*a,side=.5f*(left-right)*b;l[s]=r[s]=mid;otherL[s]=side;otherR[s]=-side;}
        }
        return;
    }
    for(int ch=0;ch<2;++ch){
        std::array<float*,16> bands{first.getWritePointer(ch)};
        for(size_t p=0;p<extra.size();++p)bands[p+1]=extra[p].getWritePointer(ch);
        for(int s=0;s<count;++s){
            float high=bands[0][s];
            for(size_t k=0;k<crossovers.size();++k){
                auto& bank=crossovers[k];float input=high;
                bank.split.processSample(ch,input,bands[k][s],high);
                // Match the phase of the subsequent crossovers on every earlier band.
                for(size_t p=0;p<k;++p)bands[p][s]=bank.align[p].processSample(ch,bands[p][s]);
            }
            bands[crossovers.size()][s]=high;
        }
    }
}
}
