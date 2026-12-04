#include "Chain.h"
#include "TextPattern.h"
#include <map>
#include <set>

namespace vstools {
namespace {
const StringArray kindIds{"adsr","ad","ar","segments","follower","spectrumFollower","lfo","curves","wavetable","sh","random","audioMixer","modMixer","gain","msSplit","lrSplit","bandSplit","utility","sampler","tinySampler","trigger","invert","textModulator","chebyshev","distortion","hardClip","quantizer","wavefolder","transfer","curve"};
const StringArray kindTitles{"ADSR","AD","AR","Segments","Follower","Spectrum Follower","LFO","Curves","Wavetable LFO","Sample & Hold LFO","Random","Audio Mixer","Modulation Mixer","VCA","MS Split","LR Split","Freq Band Split","Utility","Sampler","Tiny Sampler","Trigger","Invert","Text Modulator","Chebyshev","Distortion","Hard Clip","Quantizer","Wavefolder","Transfer","Curve"};
double numberOr(const var& item,const char* key,double initial,double lo,double hi) {
    if (!item.hasProperty(key)) return initial;
    const auto& v=item[key];
    require((v.isInt() || v.isInt64() || v.isDouble()) && std::isfinite((double)v)
            && (double)v>=lo && (double)v<=hi, String("Invalid module parameter: ")+key);
    return (double)v;
}
int choice(const var& item,const char* key,const StringArray& options,int fallback=0) {
    if (!item.hasProperty(key)) return fallback;
    int i=options.indexOf(item[key].toString());
    require(i>=0,String("Invalid module option: ")+key); return i;
}
const Array<var>& list(const var& v) {
    static const Array<var> empty;
    if (v.isVoid()) return empty;
    require(v.isArray(),"组件列表无效。"); return *v.getArray();
}
int effectIndex(const Slots& slots,const String& id) {
    for (int i=0;i<(int)slots.size();++i) if (slots[i]->id==id) return i;
    return -1;
}
double unit(double p) { return p-std::floor(p); }
double limitTarget(double value,int steps) {
    value=jlimit(0.,1.,value);
    return steps>=2 && steps<0x7fffffff?std::round(value*(steps-1))/(steps-1):value;
}
double shaped(double t,double bend) {
    if (bend==0) return t;
    return bend>0 ? std::pow(t,1+4*bend) : 1-std::pow(1-t,1-4*bend);
}
double wave(int shape,double p) {
    switch(shape) {
        case 1: return 1-std::abs(2*p-1);
        case 2: return p;
        case 3: return p<.5?1:0;
        default: return .5+.5*std::sin(MathConstants<double>::twoPi*p);
    }
}
const auto& waveBank() {
    static const auto bank=[]{
        std::array<std::array<double,257>,4> b{};
        for(int i=0;i<256;++i){
            double p=i/256.;
            b[0][i]=wave(0,p); b[1][i]=wave(1,p);
            b[2][i]=.65*wave(0,p)+.35*wave(0,unit(3*p));
            b[3][i]=.55*wave(2,p)+.45*wave(3,unit(2*p));
        }
        for(auto& frame:b)frame.back()=frame.front();
        return b;
    }(); return bank;
}
double tableSample(double index,double phase) {
    const auto& bank=waveBank();
    double f=jlimit(0.,1.,index)*3, pos=phase*256;
    int i=jmin(2,(int)f), k=jmin(255,(int)pos);
    auto at=[&](int row){return jmap(pos-k,bank[row][k],bank[row][k+1]);};
    return jmap(f-i,at(i),at(i+1));
}
double randomStep(int seed,int64 step) {
    uint64_t z=(uint64_t)step+(uint64_t)(unsigned)seed*0x9e3779b97f4a7c15ULL;
    z=(z^(z>>30))*0xbf58476d1ce4e5b9ULL; z=(z^(z>>27))*0x94d049bb133111ebULL;
    return (double)((z^(z>>31))>>11)*(1./9007199254740992.);
}
}
bool hasBuiltinAudioPorts(const String& kind){
    return kind=="audioMixer" || isAudioUtility(kind) || isSamplerKind(kind) || Modulation::isShaperKind(kind);
}
int audioNodeIndex(const Slots& slots,const var& model,const String& id){
    const int effect=effectIndex(slots,id);if(effect>=0)return effect;
    const auto& mods=model["mods"];
    for(int i=0;i<mods.size();++i)
        if(mods[i]["id"].toString()==id && hasBuiltinAudioPorts(mods[i]["kind"].toString()))return (int)slots.size()+1+i;
    return -1;
}
bool Modulation::isShaperKind(const String& kind){return kindIds.indexOf(kind)>=chebyshev;}
void Modulation::completeDefinitions(var& model) {
    auto* mods=model["mods"].getArray();
    if(!mods)return;
    for(auto& m:*mods){
        auto* definition=m.getDynamicObject();
        int kind=kindIds.indexOf(m["kind"].toString());
        if(!definition || kind<0)continue;
        if(m["name"].toString().trim().isEmpty())definition->setProperty("name",kindTitles[kind]);
        if(!m.hasProperty("gates"))definition->setProperty("gates",Array<var>{});
        if(kind==textMod){
            if(!m.hasProperty("text"))definition->setProperty("text","");
            if(!m.hasProperty("algorithmVersion"))definition->setProperty("algorithmVersion",1);
            if(!m.hasProperty("glide"))definition->setProperty("glide",0.);
            if(!m.hasProperty("chaos"))definition->setProperty("chaos",0.);
            if(!m.hasProperty("seed"))definition->setProperty("seed",1);
        }
        if(kind==randomMod && !m.hasProperty("bipolar"))definition->setProperty("bipolar",false);
        if(kind==bandSplit && !m.hasProperty("cuts"))definition->setProperty("cuts",Array<var>{250,2500});
        if((kind==transfer || kind==curve) && !m.hasProperty("points"))
            definition->setProperty("points",Array<var>{object({{"x",0.},{"y",0.}}),object({{"x",1.},{"y",1.}})});
        if(kind!=segments && kind!=curves)continue;
        int points=m["points"].size();
        if(!m.hasProperty("loopStart"))definition->setProperty("loopStart",0);
        if(!m.hasProperty("loopEnd"))definition->setProperty("loopEnd",jmax(1,points-2));
    }
    if(auto* routes=model["modRoutes"].getArray())for(auto& route:*routes){
        const auto key=route["key"].toString();
        if(key!="mix" && key!="index")continue;
        const bool mixer=key=="mix";
        const auto label=route["label"].toString();
        if(label.isNotEmpty() && !(mixer?label==String::fromUTF8("混合输入"):isLegacyWavetablePositionLabel(label)))continue;
        for(const auto& target:*mods)if(target["id"]==route["to"] && target["kind"].toString()==(mixer?"modMixer":"wavetable")){
            route.getDynamicObject()->setProperty("label",mixer?"Mixer Input":"Position");
            break;
        }
    }
}
int Modulation::find(const String& id) const {
    for(int i=0;i<size();++i) if(nodes[i].id==id)return i;
    return -1;
}
Modulation::Modulation(const Slots& slots,const var& model,double rate,SampleBank* samples)
    : fxTargets(slots.size()),sampleRate(rate) {
    lastTempo=tempo=numberOr(model,"bpm",120,20,400);
    const auto& definitions=list(model["mods"]);
    require(definitions.size()<=maxNodes,"最多支持 128 个内置组件。");
    if(samples)samples->validateSize(model["mods"]);
    const auto& routes=list(model["modRoutes"]);
    require(routes.size()<=4096,"Too many modulation mappings.");
    // Capture resolved patch-unit values while reading sparse definitions, including kind-specific defaults.
    std::map<String,NamedValueSet> parameterBases;
    for(const auto& route:routes)parameterBases.try_emplace(route["to"].toString());
    for(const auto& m:definitions){
        Node n; n.id=m["id"].toString();
        require(n.id.isNotEmpty() && !n.id.startsWithChar('@') && n.id!="IN" && n.id!="OUT"
            && effectIndex(slots,n.id)<0 && find(n.id)<0 && m["kind"].isString(),"组件标识无效。");
        for(const auto& c:list(model["controls"]))require(c["id"].toString()!=n.id,"控件与节点标识重复。");
        auto base=parameterBases.find(n.id);
        auto readNumber=[&](const char* key,double initial,double lo,double hi){
            const double value=numberOr(m,key,initial,lo,hi);
            if(base!=parameterBases.end())base->second.set(key,value);
            return value;
        };
        n.kind=(Kind)choice(m,"kind",kindIds);
        require(!m.hasProperty("bypass") || m["bypass"].isBool(),"Invalid module bypass state.");
        n.bypassed=(bool)m["bypass"];
        if(n.kind==sampler || n.kind==tinySampler){
            n.player=std::make_unique<SamplePlayer>(m,rate,samples);
            readNumber("gainDb",0,-60,24);
            if(n.kind==sampler){
                readNumber("tune",0,-48,48);readNumber("keyTrack",1,0,1);
                readNumber("velocityAmount",1,0,1);readNumber("loopCrossfade",0,0,.5);
            }
        }
        if(n.kind==modMixer){
            n.outputDepth.reset(sampleRate,.005);
            n.outputDepth.setCurrentAndTargetValue(readNumber("outputDepth",1,-1,1));
        }
        n.name=m.getProperty("name",kindTitles[n.kind]).toString();
        n.attack=readNumber("attack",10,0,60000)*.001;
        n.decay=readNumber("decay",160,0,60000)*.001;
        n.sustain=readNumber("sustain",.65,0,1);
        n.release=readNumber("release",n.kind==spectrumFollower?160:200,0,60000)*.001;
        n.wave=choice(m,"wave",{"sine","triangle","saw","square"});
        n.sync=choice(m,"phaseMode",{"free","timeline","reset"});
        if(n.kind==triggerClock){
            hasTrigger=true;n.mode=choice(m,"mode",{"free","retrig","envelope"});
        }else if(n.kind==spectrumFollower){
            n.mode=choice(m,"mode",{"level","share"});
            n.lowHz=readNumber("lowHz",45,20,20000);n.highHz=readNumber("highHz",120,20,20000);
            n.floorDb=readNumber("floorDb",-48,-96,0);n.ceilingDb=readNumber("ceilingDb",-12,-96,0);
            require(n.lowHz<n.highHz && n.floorDb<n.ceilingDb,"Invalid Spectrum Follower range.");
            n.attackPole=n.attack>0?std::exp(-1./(sampleRate*n.attack)):0.;
            n.releasePole=n.release>0?std::exp(-1./(sampleRate*n.release)):0.;
            n.spectrum=std::make_shared<SpectrumFollower>(sampleRate);
            n.tapId=m.getProperty("listen","IN").toString();
            require(list(m["gates"]).isEmpty(),"Spectrum Follower accepts an audio tap.");
        }else n.mode=choice(m,"mode",{"once","hold","loop","pingpong"});
        n.bars=n.kind==randomMod && m["unit"].toString()=="bar";
        n.inBeats=!n.bars && choice(m,"unit",{"hz","beat"},n.kind==triggerClock?1:0)==1;
        n.rate=readNumber("rate",1,n.kind==randomMod?.02:.01,50);
        n.beats=readNumber("beats",1,n.kind==triggerClock?1./96:1./64,64);
        n.clockBeats=readNumber("clockBeats",1,1./64,64);
        n.offset=readNumber("phase",0,0,1);
        n.width=readNumber("width",.5,.01,.99);
        n.period=readNumber("duration",1000,1,60000)*.001;
        n.bipolar=(bool)m.getProperty("bipolar",n.kind!=randomMod);
        if(n.kind==textMod){
            readNumber("algorithmVersion",1,1,1);
            require(!m.hasProperty("text") || m["text"].isString(),"Invalid Text Modulator input.");
            n.text=std::make_shared<TextPattern>(m["text"].toString());
            n.glide=readNumber("glide",0,0,1);
            n.chaos=readNumber("chaos",0,0,1);
            n.bipolar=false;
        }
        if(n.kind==randomMod){
            n.correlation=readNumber("correlation",0,-1,1);
            n.randomSlew=readNumber("slew",0,0,1);
            n.amount=readNumber("amount",1,0,1);
        }
        n.index=readNumber("index",0,0,1);
        const double seed=readNumber("seed",1,0,2147483647);
        n.seed=(int)seed;
        require(n.kind!=textMod || seed==n.seed,"Text Modulator Seed must be an integer.");
        if(n.kind==randomMod)n.seed=n.id.hashCode();
        n.hold=readNumber("hold",35,0,2000)*.001;
        double ms=readNumber("smooth",n.kind==follower?12:0,0,2000);
        n.smoothing=ms==0?0:std::exp(-1./(sampleRate*.001*ms));
        n.high=Decibels::decibelsToGain(readNumber("threshold",-24,-96,0));
        n.hysteresisRatio=Decibels::decibelsToGain(-readNumber("hysteresis",6,.1,48));
        n.low=n.high*n.hysteresisRatio;
        const bool audioFollower=n.kind==follower || n.kind==spectrumFollower;
        if(audioFollower && m.hasProperty("listen") && m["listen"].toString()!="IN"){
            auto listen=m["listen"].toString();n.tap=listen.isEmpty()?-2:audioNodeIndex(slots,model,listen);
            require(n.tap!=-1,"The Follower audio source does not exist.");
        }
        if(audioFollower)n.tapPort=readOutputPort(m["listenPort"],n.tap>(int)slots.size()?utilityOutputs(definitions[n.tap-(int)slots.size()-1]):1);
        if(n.kind==segments || n.kind==curves || n.kind==transfer || n.kind==curve){
            const auto& points=list(m["points"]);
            require(points.size()>=2 && points.size()<=64,"A curve requires 2 to 64 breakpoints.");
            for(const auto& pt:points){
                require(pt.hasProperty("x") && pt.hasProperty("y"),"Missing breakpoint coordinates.");
                Point p{numberOr(pt,"x",0,0,1),numberOr(pt,"y",0,0,1),numberOr(pt,"bend",0,-1,1)};
                p.step=n.kind==transfer && (bool)pt["step"];
                require(n.points.empty() || p.x>n.points.back().x,"Breakpoints must be in chronological order.");n.points.push_back(p);
            }
            if(n.kind!=curve)require(n.points.front().x==0 && n.points.back().x==1,"The curve must span the entire input range.");
            n.loopStart=(int)readNumber("loopStart",0,0,points.size()-1);
            n.loopEnd=(int)readNumber("loopEnd",jmax(1,points.size()-2),0,points.size()-1);
            if(n.kind==segments && n.mode!=0)
                require(n.loopStart<n.loopEnd && n.loopEnd<points.size()-1,"Hold and loop modes require a release segment.");
        }
        if(n.kind>=chebyshev){
            n.order=readNumber("order",1,1,32);
            n.drive=std::pow(10.,readNumber("driveDb",0,n.kind==transfer?-24.:0.,n.kind==transfer?24.:40.)/20.);
            n.interval=std::pow(10.,readNumber("stepDb",-60,-60,0)/20.);
            n.polarity=choice(m,"inputRange",{"bipolar","clip","reflect"});
            if(n.kind==chebyshev && (bool)m["dcBlock"])n.dcPole=std::exp(-MathConstants<double>::twoPi*2./sampleRate);
            n.antialias=n.kind!=chebyshev && n.kind!=curve && (bool)m.getProperty("aa",true);
            if(n.antialias){
                // A Transfer curve at unity drive can serve the whole Drive range.
                const double drive=n.drive;if(n.kind==transfer)n.drive=1.;
                constexpr int cells=8192;n.integral.resize(cells+1);
                double area=0,previous=0;
                for(int i=0;i<=cells;++i){
                    const double v=transferValue(n,2.*i/cells-1.);
                    if(i)area+=(previous+v)/cells;
                    n.integral[i]={v,area};previous=v;
                }
                n.drive=drive;
            }
        }
        nodes.push_back(std::move(n));
    }
    for(int i=0;i<size();++i){
        auto& n=nodes[i]; std::set<String> seen;
        if(n.kind==invert)require(list(definitions[i]["gates"]).isEmpty(),"Invert accepts only a modulation input.");
        for(const auto& gate:list(definitions[i]["gates"])){
            auto id=gate.toString(); require(seen.insert(id).second,"Duplicate gate source.");
            const int source=find(id);
            if(n.kind==textMod)require(source>=0 && nodes[source].kind==triggerClock,"Text Modulator requires a Trigger clock.");
            if(n.kind==triggerClock)require(!id.startsWithChar('@') && find(id)<0,"A Trigger note source must be a panel button.");
            if(id=="@beat"){n.clock=true;continue;} if(id=="@play"){n.play=true;continue;}
            if(source>=0){
                if(nodes[source].kind==triggerClock){
                    require(n.player || n.kind==textMod || n.kind<=segments || (n.kind>=lfo && n.kind<=randomMod),"This module does not accept Trigger.");
                    require(n.timingSource<0,"A module can follow one Trigger clock.");n.timingSource=source;
                }else require(nodes[source].kind==follower,"Select a Gate output.");
                n.gates.push_back({id,source});continue;
            }
            bool found=false;
            for(const auto& c:list(model["controls"]))if(c["id"].toString()==id && c["type"].toString()=="button"){
                n.gates.push_back({id,-1,(double)c["value"]==(double)c["max"]});found=true;break;
            }
            require(found,"Gate source unavailable.");
        }
    }
    for(const auto& r:routes){
        int src=find(r["from"].toString());auto dest=r["to"].toString(),key=r["key"].toString();
        require(src>=0 && !isAudioOnly(src) && nodes[src].kind!=triggerClock && r.hasProperty("depth"),"Invalid modulation source or depth.");
        const int destMod=find(dest);
        if(destMod>=0 && key=="input" && (nodes[destMod].kind==invert || nodes[destMod].kind>=chebyshev)){
            auto& inputs=nodes[destMod].mixInputs;
            require(key=="input" && inputs.empty(),"This module accepts one modulation input.");
            inputs.push_back({src,numberOr(r,"depth",1,-1,1)});continue;
        }
        if(destMod>=0 && ((nodes[destMod].kind==modMixer && key=="mix") || (nodes[destMod].kind==gain && key=="amplitude"))){
            auto& inputs=nodes[destMod].mixInputs;
            require(std::none_of(inputs.begin(),inputs.end(),[src](const Source& s){return s.index==src;}),"Duplicate modulation input.");
            inputs.push_back({src,numberOr(r,"depth",1,-1,1)});continue;
        }
        int ti=0;while(ti<(int)targets.size() && (targets[ti].node!=dest || targets[ti].key!=key))++ti;
        if(ti==(int)targets.size()){
            Target t;t.node=dest;t.key=key;t.effect=effectIndex(slots,dest);
            if(t.effect>=0){
                const auto& slot=*slots[t.effect];auto& params=slot.fx->getParameters();
                t.bypassed=slot.bypass;
                for(int p=0;p<params.size();++p)if(Chain::parameterKey(slot,p)==key){t.parameter=params[p];break;}
                require(t.parameter!=nullptr && t.parameter->isAutomatable(),"The target parameter does not support modulation.");
                t.steps=t.parameter->isDiscrete()?t.parameter->getNumSteps():0;
                fxTargets[t.effect].push_back(ti);
            }else{
                require(destMod>=0 && (!isAudioOnly(destMod) || player(destMod)),"Modulation target unavailable.");
                t.mod=destMod;
                auto& node=nodes[t.mod];
                t.binding=builtinBinding(definitions[t.mod],key);
                const auto* spec=t.binding.spec;
                require(spec,"Modulation parameter unavailable.");
                if(spec->scale==BuiltinControl::point)t.physicalBase=node.points[t.binding.element].y;
                else if(key=="bipolar")t.physicalBase=node.bipolar?1.:0.;
                else {
                    const auto& values=parameterBases.at(dest);
                    require(values.contains(key),"Missing modulation parameter base.");
                    t.physicalBase=values[key];
                }
                t.base=spec->toNormalized(t.physicalBase);
                t.lastApplied=t.base;
                t.bypassed=node.bypassed;
                node.parameterTargets.push_back(ti);
            }
            targets.push_back(std::move(t));
        }
        auto& sources=targets[ti].sources;
        require(std::none_of(sources.begin(),sources.end(),[&](const Source& s){return s.index==src;}),"Duplicate modulation mapping.");
        const double depth=numberOr(r,"depth",0,-1,1);
        sources.push_back({src,depth});
        const auto& source=nodes[src];
        double lo=0,hi=1;
        if(source.kind==curves || source.kind==segments){
            lo=source.kind==segments?0:1;hi=0;
            for(const auto& pt:source.points){lo=jmin(lo,pt.y);hi=jmax(hi,pt.y);}
        }
        if(source.kind==invert || source.kind==modMixer || source.kind>=chebyshev || (source.kind>=lfo && source.bipolar)){lo=2*lo-1;hi=2*hi-1;}
        if(source.kind==modMixer){hi=source.bypassed?1.:std::abs(source.outputDepth.getTargetValue());lo=-hi;}
        if(source.bypassed && source.kind<chebyshev && source.kind!=modMixer && source.kind!=invert)lo=hi=0;
        targets[ti].minOffset+=jmin(lo*depth,hi*depth);
        targets[ti].maxOffset+=jmax(lo*depth,hi*depth);
    }
    bindPanel(model);
    waveBank();
}
void Modulation::dependencies(std::vector<std::vector<int>>& deps,const std::vector<int>& stages) const {
    for(int i=0;i<size();++i){
        if(nodes[i].tap>=0)deps[stages[i]].push_back(nodes[i].tap);
        for(const auto& g:nodes[i].gates)if(g.source>=0)deps[stages[i]].push_back(stages[g.source]);
        for(const auto& s:nodes[i].mixInputs)deps[stages[i]].push_back(stages[s.index]);
    }
    for(const auto& t:targets)for(const auto& s:t.sources){
        deps[t.effect>=0?t.effect:stages[t.mod]].push_back(stages[s.index]);
        if(t.mod>=0 && isShaper(t.mod)){
            const int audioStage=(int)fxTargets.size()+1+t.mod;
            if(audioStage!=stages[t.mod])deps[audioStage].push_back(stages[s.index]);
        }
    }
}
Modulation::~Modulation(){
    for(auto& t:targets)if(t.listener)t.parameter->removeListener(t.listener.get());
}
double Modulation::shape(const Node& n,double x) {
    auto end=std::lower_bound(n.points.begin()+1,n.points.end(),x,[](const Point& p,double v){return p.x<v;});
    if(end==n.points.end())return n.points.back().y;
    const auto& a=*(end-1);
    if(a.step && x<end->x)return a.y;
    return jmap(shaped(jlimit(0.,1.,(x-a.x)/(end->x-a.x)),a.bend),a.y,end->y);
}
double Modulation::transferValue(const Node& n,double x){
    switch(n.kind){
        case chebyshev:{
            const int harmonic=(int)n.order;
            const double angle=std::acos(x),fraction=n.order-harmonic;
            return jmap(fraction,std::cos(harmonic*angle),std::cos((harmonic+1)*angle));
        }
        case distortion:return n.drive*x/(1.+(n.drive-1.)*std::abs(x));
        case hardClip:return jlimit(-1.,1.,n.drive*x);
        case quantizer:return jlimit(-1.,1.,std::round(x/n.interval)*n.interval);
        case wavefolder:return 1.-std::abs(4.*unit((n.drive*x+1.)*.25)-2.);
        case transfer:
            if(n.polarity==1)return shape(n,jlimit(0.,1.,x*n.drive));
            if(n.polarity==2)return (x<0?-1.:1.)*shape(n,jmin(1.,std::abs(x)*n.drive));
            return 2.*shape(n,.5+.5*jlimit(-1.,1.,x*n.drive))-1.;
        case curve:return 2.*shape(n,.5+.5*x)-1.;
        default:return x;
    }
}
double Modulation::shaperPrimitive(const Node& n,double x){
    // First-order ADAA uses an antiderivative evaluated at both input samples
    // with the current parameters, including during a panel Snapshot transition.
    if(!n.shapeEdited || n.kind==transfer){
        const double scale=n.kind==transfer?n.drive:1.,v=x*scale;
        if(v<=-1.)return (v+1.)*n.integral.front().value/scale;
        if(v>=1.)return (n.integral.back().area+(v-1.)*n.integral.back().value)/scale;
        const int cells=(int)n.integral.size()-1;
        const double pos=(v+1.)*.5*cells;
        const int i=jmin(cells-1,(int)pos);
        const double t=pos-i;
        const auto& a=n.integral[i];
        return (a.area+t*(2.*a.value+t*(n.integral[i+1].value-a.value))/cells)/scale;
    }
    const double a=std::abs(x);
    switch(n.kind){
        case distortion:{
            const double u=(n.drive-1.)*a;
            if(u<.0001)return .5*n.drive*a*a*(1.-2.*u/3.+.5*u*u);
            return n.drive*(u-std::log1p(u))/((n.drive-1.)*(n.drive-1.));
        }
        case hardClip:return a*n.drive<=1.?.5*n.drive*a*a:a-.5/n.drive;
        case quantizer:{
            const double step=n.interval,k=std::floor(a/step+.5);
            return .5*step*step*k*(k-1.)+jmin(1.,k*step)*(a-(k-.5)*step);
        }
        case wavefolder:{
            const double t=std::fmod(a*n.drive,4.);
            if(t<=1.)return .5*t*t/n.drive;
            if(t<=3.)return (1.-.5*(t-2.)*(t-2.))/n.drive;
            return .5*(t-4.)*(t-4.)/n.drive;
        }
        default:return 0.;
    }
}
double Modulation::renderShaper(const Node& n,ShaperHistory& r,double x){
    double value=n.antialias && r.started && std::abs(x-r.previousInput)>1.e-5
        ?(shaperPrimitive(n,x)-shaperPrimitive(n,r.previousInput))/(x-r.previousInput):transferValue(n,x);
    if(n.dcPole>0){
        const double filtered=r.started?value-r.dcInput+n.dcPole*r.dcOutput:0.;
        r.dcInput=value;r.dcOutput=filtered;value=filtered;
    }
    r.previousInput=x;r.started=true;
    return jlimit(-1.,1.,value);
}
void Modulation::renderShaperAudio(int index,AudioBuffer<float>& audio,int count){
    auto& n=nodes[index];
    for(int i=0;i<count;++i){
        applyBuiltinTargets(index,i);
        for(int ch=0;ch<2;++ch){
            auto* data=audio.getWritePointer(ch);
            data[i]=(float)renderShaper(n,n.audioHistory[ch],jlimit(-1.,1.,(double)data[i]));
        }
    }
}
void Modulation::applyVca(int index,AudioBuffer<float>& audio,int count) const {
    const auto& n=nodes[index];
    if(n.kind!=gain || n.mixInputs.empty())return;
    auto* left=audio.getWritePointer(0);auto* right=audio.getWritePointer(1);
    for(int i=0;i<count;++i){
        double cv=0;
        for(const auto& input:n.mixInputs)cv+=input.depth*nodes[input.index].signal[i];
        const float amplitude=(float)jlimit(0.,1.,cv);
        left[i]*=amplitude;right[i]*=amplitude;
    }
}
double Modulation::envelope(Node& n,bool gate,bool trigger) {
    auto& r=n.run;
    bool hit=n.timingSource>=0 || n.kind==ad || (n.kind==segments && n.mode==0)?trigger:gate&&!r.gate;
    if(n.kind==segments){
        if(hit){r.stage=1;r.path=0;r.direction=1;}
        double end=n.points[(size_t)n.loopEnd].x;
        if(n.mode!=0 && r.gate && !gate && r.stage==1){r.stage=2;r.releaseLevel=r.level;r.path=end;r.direction=1;}
        if(r.stage==0)return 0;
        r.curvePosition=r.path;
        double y=shape(n,r.path);
        if(r.stage==2 && r.path<=n.points[n.loopEnd+1].x){
            const auto& next=n.points[n.loopEnd+1];double t=(r.path-end)/(next.x-end);
            y=jmap(shaped(jlimit(0.,1.,t),n.points[n.loopEnd].bend),r.releaseLevel,next.y);
        }
        double stride=1./(sampleRate*n.period);
        if(r.path>=1 && r.direction>0){r.stage=0;return y;}
        r.path+=r.direction*stride;
        if(r.stage==1 && gate && n.mode!=0){
            double begin=n.points[n.loopStart].x, span=end-begin;
            if(n.mode==1)r.path=jmin(r.path,end);
            else if(r.path>=end || (r.direction<0 && r.path<=begin)){
                if(n.mode==2)r.path=begin+unit((r.path-begin)/span)*span;
                else{
                    double u=unit(((r.direction>0?r.path-begin:2*span-(r.path-begin))/(2*span)))*2;
                    r.direction=u<1?1:-1;r.path=begin+(u<1?u:2-u)*span;
                }
            }
        }
        r.path=jlimit(0.,1.,r.path);return y;
    }
    if(hit){r.stage=1;r.start=r.level;r.progress=0;}
    if(n.kind!=ad && r.gate && !gate){r.stage=4;r.start=r.level;r.progress=0;}
    if(r.stage==0)return 0;
    if(r.stage==3)return n.kind==ar?1:n.sustain;
    double seconds=r.stage==1?n.attack:r.stage==4?n.release:n.decay;
    double dest=r.stage==1?1:r.stage==2 && n.kind==adsr?n.sustain:0;
    r.progress=jmin(1.,r.progress+(seconds>0?1./(seconds*sampleRate):1.));
    double y=jmap(r.progress,r.start,dest);
    if(r.progress>=1-1.e-12){
        r.stage=r.stage==1?(n.kind==ar?3:2):r.stage==2 && n.kind==adsr?3:0;
        r.progress=0;r.start=dest;
    }
    return y;
}
void Modulation::renderTrigger(Node& n,const ModClock& c,int sample,int offset,bool note,bool& gate,bool& hit){
    auto& r=n.run;
    const double hz=n.inBeats?c.bpm/(60*n.beats):n.rate;
    n.clockIntervals[sample]=1./hz;
    double position;
    if(n.mode==0){
        const double elapsed=c.playing?offset/sampleRate:0.;
        position=n.inBeats?(c.beat+elapsed*c.bpm/60)/n.beats:(c.seconds+elapsed)*hz;
    }else{
        if(note){r.phase=0;r.stage=1;}
        if(!r.stage){
            n.positions[sample]=std::numeric_limits<double>::quiet_NaN();gate=hit=false;return;
        }
        position=r.phase;
        r.phase+=hz/sampleRate;
    }
    n.positions[sample]=position;
    if(n.mode==2)position=jmin(1.,position);
    const auto cycle=(int64)std::floor(position+1.e-10);
    const bool running=n.mode!=0 || c.playing;
    gate=running && (n.mode==2?position<1.:position-cycle<.5);
    hit=gate && (!r.gate || cycle!=r.lastClockStep || (n.mode!=0 && note));
    r.lastClockStep=cycle;
}
double Modulation::renderText(Node& n,const ModClock& c,int sample) {
    auto& r=n.run;
    r.curvePosition=-1;
    if(n.timingSource<0)return 0.;
    const auto& clock=nodes[n.timingSource];
    const double position=clock.positions[sample];
    if(!std::isfinite(position)){r.textRunning=false;return 0.;}
    const auto tick=(int64)std::floor(position+1.e-10);
    const bool restart=clock.mode!=0 && tick==0 && clock.riseSignal[sample];
    const bool seek=r.clockSeen && tick<r.lastClockStep;
    if(restart || seek || tick!=r.lastClockStep)r.textEntryValue.reset();
    if(restart || seek)r.textOrigin=0;
    if(n.waitingForWrap){
        const auto length=(int64)n.previousText->values.size();
        const bool wrap=length>0 && std::floor(double(tick-r.textOrigin)/length)!=std::floor(double(r.lastClockStep-r.textOrigin)/length);
        if(restart || seek || !r.textRunning || length==0 || (wrap && clock.mode!=2)){
            n.waitingForWrap=false;
            n.cachedChaos=-1;
            r.textEntryValue=r.level;
            r.textOrigin=seek?0:tick;
        }
    }
    r.clockSeen=true;r.lastClockStep=tick;
    const auto& pattern=*(n.waitingForWrap?n.previousText:n.text);
    const auto& steps=pattern.values;
    const auto count=(int64)steps.size();
    r.textRunning=count>0 && (clock.mode!=0 || c.playing);
    if(count==0)return 0.;
    const auto local=tick-r.textOrigin;
    const bool endpoint=clock.mode==2 && local>=count;
    const auto index=endpoint?count-1:((local%count)+count)%count;
    const double phase=endpoint?1.:jlimit(0.,1.,position-double(tick));
    // A queued edit already has its own preview. Show the cursor once it is audible.
    if(!n.waitingForWrap)r.curvePosition=(index+phase)/double(count);
    const auto ordinal=endpoint?count-1:local;
    r.textCycleStart=ordinal-index;
    if(n.chaos>0){
        if(n.cachedChaos!=n.chaos || n.chaosTick!=ordinal){
            const auto shape=pattern.stepAt((size_t)index,ordinal,n.chaos,n.seed);
            const auto previous=(size_t)((index+count-1)%count);
            n.chaosFrom=pattern.stepAt(previous,ordinal-1,n.chaos,n.seed).last;
            n.chaosFirst=shape.first;n.chaosLast=shape.last;n.chaosSpan=shape.firstSpan;
            n.chaosTick=ordinal;n.cachedChaos=n.chaos;
        }
        const bool second=n.chaosSpan<1. && phase>=n.chaosSpan;
        const double target=second?n.chaosLast:n.chaosFirst;
        if(n.glide==0)return target;
        const double progress=second?(phase-n.chaosSpan)/(1.-n.chaosSpan):phase/n.chaosSpan;
        const double from=second?n.chaosFirst:r.textEntryValue.value_or(n.chaosFrom);
        return jmap(jmin(1.,progress/n.glide),from,target);
    }
    if(n.glide==0)return steps[(size_t)index];
    const auto previous=(index+count-1)%count;
    return jmap(jmin(1.,phase/n.glide),r.textEntryValue.value_or(steps[(size_t)previous]),steps[(size_t)index]);
}
double Modulation::randomValue(Node& n,bool hit,double interval){
    auto& r=n.run;
    if(hit){
        const auto draw=randomStep(n.seed,r.step++);
        const auto previous=r.randomTarget;
        const auto feedback=n.correlation<0?1.-previous:previous;
        r.randomTarget=r.step==1?draw:jmap(std::abs(n.correlation),draw,feedback);
        r.randomFrom=r.step==1?r.randomTarget:r.heldValue;
        r.randomProgress=0;
    }
    if(r.step==0)return 0;
    r.randomProgress=n.randomSlew==0?1.:jmin(1.,r.randomProgress+1./(sampleRate*interval*n.randomSlew));
    const auto t=r.randomProgress;
    r.heldValue=jmap(t*t*(3.-2.*t),r.randomFrom,r.randomTarget);
    return n.amount*(n.bipolar?2.*r.heldValue-1.:r.heldValue);
}
double Modulation::oscillator(Node& n,bool trigger,const ModClock& c,int offset,int sample) {
    auto& r=n.run; double dt=1./sampleRate,position=r.phase;
    bool endpoint=false,triggeredRandom=n.sync==2;
    if(n.timingSource>=0){
        const auto& source=nodes[n.timingSource];position=source.positions[sample];
        if(!std::isfinite(position))return 0.;
        if(source.mode==2)position=jmin(1.,position);
        endpoint=source.mode==2 && position>=1.;
        triggeredRandom=source.mode!=0;
        if(triggeredRandom && trigger && n.kind==sampleHold)++r.step;
    }else if(n.sync==1){
        double t=c.playing?offset*dt:0;
        position=n.inBeats?(c.beat+t*c.bpm/60)/n.beats:(c.seconds+t)*n.rate;
    }else if(n.sync==2 && trigger){r.phase=position=0;if(n.kind==sampleHold)++r.step;}
    double p=endpoint && (n.offset==0 || n.offset==1)?1.:unit(position+n.offset), value=0;
    if(n.kind==sampleHold){
        int64 step=triggeredRandom?r.step:(int64)std::floor(position+n.offset);
        value=randomStep(n.seed,step);
        r.heldValue=value+n.smoothing*(r.heldValue-value);value=r.heldValue;
    }else if(n.kind==curves){r.curvePosition=p;value=shape(n,p);}
    else if(n.kind==wavetable)value=tableSample(n.index,p);
    else value=wave(n.wave,p);
    if(n.timingSource<0 && n.sync!=1)r.phase+=(n.inBeats?c.bpm/(60*n.beats):n.rate)*dt;
    return n.bipolar?2*value-1:value;
}
void Modulation::renderNode(int index,int count,const float* left,const float* right,const ModClock& c,int offset) {
    auto& n=nodes[index];auto& r=n.run;
    if(n.bypassed && n.kind<chebyshev && n.kind!=modMixer && n.kind!=invert){
        r.level=0;r.gate=false;r.pending=0;
        std::fill_n(n.signal.begin(),count,0.f);
        std::fill_n(n.gateSignal.begin(),count,false);
        std::fill_n(n.riseSignal.begin(),count,false);
        if(n.kind==triggerClock){
            std::fill_n(n.positions.begin(),count,std::numeric_limits<double>::quiet_NaN());
            std::fill_n(n.clockIntervals.begin(),count,n.inBeats?60.*n.beats/c.bpm:1./n.rate);
        }
        return;
    }
    for(int i=0;i<count;++i){
        if(!n.player)applyBuiltinTargets(index,i);
        bool gate=false,hit=false;
        if(n.kind>=chebyshev){
            if(n.mixInputs.empty())r.level=0;
            else{
                const auto& input=n.mixInputs.front();
                const double x=jlimit(-1.,1.,input.depth*nodes[input.index].signal[i]);
                r.curvePosition=n.kind==transfer && n.polarity!=0?jlimit(0.,1.,n.drive*(n.polarity==2?std::abs(x):x)):.5+.5*jlimit(-1.,1.,x*(n.kind==transfer?n.drive:1.));
                r.level=n.bypassed?x:renderShaper(n,r.shaper,x);
            }
        }else if(n.kind==textMod){
            r.level=renderText(n,c,i);
        }else if(n.kind==invert){
            const auto& inputs=n.mixInputs;
            const double x=inputs.empty()?0.:inputs.front().depth*nodes[inputs.front().index].signal[i];
            r.level=n.bypassed?x:-x;
        }else if(n.kind==modMixer){
            double value=0;for(const auto& s:n.mixInputs)value+=(n.bypassed?1.:s.depth)*nodes[s.index].signal[i];
            r.level=jlimit(-1.,1.,value)*(n.bypassed?1.:n.outputDepth.getNextValue());
        }else if(n.kind==spectrumFollower){
            const double target=n.spectrum->push(left?left[i]:0.f,right?right[i]:0.f,jmin(n.lowHz,n.highHz-.1),n.highHz,n.mode==1,n.floorDb,n.ceilingDb);
            const double pole=target>r.level?n.attackPole:n.releasePole;
            r.level=target+pole*(r.level-target);
        }else if(n.kind==follower){
            double level=left?jlimit(0.,1.,(double)jmax(std::abs(left[i]),std::abs(right[i]))):0;
            r.level=level+n.smoothing*(r.level-level);
            if(r.level>=n.high)r.threshold=true;
            if(r.threshold && r.level>=n.low)r.holdSamples=(int)(sampleRate*n.hold);
            else if(r.holdSamples>0)--r.holdSamples;
            else r.threshold=false;
            gate=r.threshold;hit=gate&&!r.gate;
        }else if(n.kind==triggerClock){
            const bool note=(c.noteOns & (juce::uint32(1)<<i))!=0 || r.pending>0;
            if(r.pending)--r.pending;
            renderTrigger(n,c,i,offset+i,note,gate,hit);
            r.level=gate?1.:0.;
        }else{
            if(n.timingSource>=0){
                // A connected clock owns timing. Stored legacy gates resume on disconnect.
                const auto& source=nodes[n.timingSource];
                gate=source.gateSignal[i];hit=source.riseSignal[i];
                if(n.player){hit|=r.pending>0;gate|=r.manual||hit;}
                r.pending=0;
            }else{
                if(r.pending){hit=true;--r.pending;}
                gate=r.manual;
                for(const auto& g:n.gates){
                    if(g.source<0)gate|=g.level;
                    else{gate|=nodes[g.source].gateSignal[i];hit|=nodes[g.source].riseSignal[i];}
                }
                if(n.play){gate|=c.playing;hit|=c.playing&&!r.playing;}
                if(n.clock){
                    double beat=c.beat+(c.playing?(offset+i)*c.bpm/(60*sampleRate):0);
                    double cycle=beat/n.clockBeats;
                    bool high=c.playing && unit(cycle)<n.width;
                    auto step=(int64)std::floor(cycle);
                    hit|=high && (!r.clockGate || !r.clockSeen || step!=r.lastClockStep);
                    gate|=high;r.clockSeen=true;r.lastClockStep=step;r.clockGate=high;
                }
                hit|=gate&&!r.gate;gate|=hit;
            }
            if(n.player)r.level=0;
            else if(n.kind==randomMod){
                double interval;
                if(n.timingSource>=0){
                    const auto& clock=nodes[n.timingSource];
                    interval=clock.clockIntervals[i];
                }else if(!n.gates.empty() || n.play || n.clock){
                    if(hit){if(r.step>0)r.eventInterval=jmax(1./sampleRate,r.eventAge);r.eventAge=0;}
                    r.eventAge+=1./sampleRate;interval=r.eventInterval;
                }else{
                    interval=n.bars?60.*c.beatsPerBar*n.rate/c.bpm:n.inBeats?60.*n.beats/c.bpm:1./n.rate;
                    if(r.phase>=1. || r.step==0){hit=true;r.phase=unit(r.phase);}
                    r.phase+=1./(sampleRate*interval);
                }
                r.level=randomValue(n,hit,interval);
            }else r.level=n.kind<=segments?envelope(n,gate,hit):oscillator(n,hit,c,offset+i,i);
        }
        n.signal[i]=(float)r.level;n.gateSignal[i]=gate;n.riseSignal[i]=hit;
        r.gate=gate;r.playing=c.playing;
    }
}
void Modulation::renderSampler(int index,AudioBuffer<float>& buffer,int count,const MidiBuffer& events,const ModClock& clock){
    auto& n=nodes[index];
    renderNode(index,count,nullptr,nullptr,clock,0);
    auto event=events.cbegin();
    auto* left=buffer.getWritePointer(0);auto* right=buffer.getWritePointer(1);
    for(int i=0;i<count;++i){
        applyBuiltinTargets(index,i);
        while(event!=events.cend() && (*event).samplePosition<=i)n.player->midi(*event++);
        n.player->frame(left[i],right[i],n.gateSignal[i],n.riseSignal[i]);
    }
}
double Modulation::targetValue(const Target& t,int sample) const {
    double v=t.listener?(double)t.listener->value.load():t.base;
    for(const auto& s:t.sources)v+=s.depth*nodes[s.index].signal[sample];
    return limitTarget(v,t.steps);
}
void Modulation::collectScope(int index,int count,int width) {
    auto& node=nodes[index];auto& window=node.scope;
    window.collect(node.signal.data(),count,width);
    if(node.bypassed)return;
    window.gate|=std::any_of(node.gateSignal.begin(),node.gateSignal.begin()+count,[](bool high){return high;});
    if(node.kind==textMod){
        window.position=node.run.curvePosition;
        if(node.chaos>0)window.textCycleStart=node.run.textCycleStart;
    }
    if(((node.kind==curve || node.kind==transfer) && !node.mixInputs.empty()) || node.kind==curves || (node.kind==segments && (node.run.stage!=0 || node.run.level!=0 ||
            std::any_of(node.riseSignal.begin(),node.riseSignal.begin()+count,[](bool hit){return hit;})))){
        window.position=node.run.curvePosition;window.positionValue=node.run.level;
    }
}
void Modulation::applyTargets(int effect) {
    for(auto i:fxTargets[effect]){
        auto& t=targets[i];if(t.listener && t.listener->editing.load())continue;
        float v=(float)targetValue(t,0);
        if(t.parameter->getValue()!=v)t.parameter->setValue(v);
        t.lastApplied=v;
    }
}
void Modulation::install(const Modulation* old,const var& model,bool restoring) {
    if(old){
        subOffset=old->subOffset;localBeat=old->localBeat;localSeconds=old->localSeconds;
        for(auto& n:nodes){
            int i=old->find(n.id);
            if(i>=0 && old->nodes[i].kind==n.kind && old->nodes[i].bypassed==n.bypassed){
                const auto& before=old->nodes[i];n.run=before.run;
                if(n.player)n.player->inherit(*before.player);
                if(n.spectrum){
                    if(!restoring && n.tapId==before.tapId && n.tapPort==before.tapPort && sampleRate==old->sampleRate)
                        n.spectrum=before.spectrum;
                    else n.run=Run{};
                }
                if(n.kind==textMod){
                    const bool sameClock=n.timingSource>=0 && before.timingSource>=0
                        && nodes[n.timingSource].id==old->nodes[before.timingSource].id
                        && nodes[n.timingSource].mode==old->nodes[before.timingSource].mode;
                    if(restoring || !sameClock)n.run=Run{};
                    else if(before.run.textRunning){
                        const auto& sounding=before.waitingForWrap?before.previousText:before.text;
                        if(sounding->text!=n.text->text){
                            n.previousText=sounding;
                            n.waitingForWrap=true;
                        }
                    }
                }
                if(n.kind==randomMod && restoring)n.run=Run{};
                if(n.kind==triggerClock && (restoring || n.mode!=before.mode))n.run=Run{};
                if(n.kind==modMixer && sampleRate==old->sampleRate){
                    const auto target=n.outputDepth.getTargetValue();
                    n.outputDepth=before.outputDepth;n.outputDepth.setTargetValue(target);
                }
                if(n.kind>=chebyshev && (n.dcPole!=before.dcPole || n.mixInputs.empty() || before.mixInputs.empty()
                   || nodes[n.mixInputs.front().index].id!=old->nodes[before.mixInputs.front().index].id))
                    n.run.shaper.started=false;
                if(n.audioConnected && before.audioConnected && n.dcPole==before.dcPole && sampleRate==old->sampleRate)
                    n.audioHistory=before.audioHistory;
                if(sampleRate==old->sampleRate)n.scope=before.scope;
                if(n.kind==segments && (n.mode!=before.mode || n.loopEnd!=before.loopEnd || n.points.size()!=before.points.size())){
                    n.run.stage=0;n.run.path=0;n.run.gate=false;
                }
            }
        }
    }
    for(auto& t:targets){
        if(t.parameter)t.base=old?old->baseOf(t.parameter):t.parameter->getValue();
        if(restoring && t.parameter){
            for(const auto& b:list(model["modBases"]))if(b["node"].toString()==t.node && b["key"].toString()==t.key){
                t.base=numberOr(b,"value",t.base,0,1);break;
            }
        }
    }
    for(auto& t:targets)if(t.parameter){
        if(restoring)t.parameter->setValueNotifyingHost((float)t.base);
        t.listener=std::make_unique<BaseListener>();t.listener->value=(float)t.base;
        t.lastApplied=t.parameter->getValue();
        t.parameter->addListener(t.listener.get());
    }
}
void Modulation::restoreRemoved(const Modulation& next) const {
    for(const auto& t:targets)if(t.parameter){
        bool retained=std::any_of(next.targets.begin(),next.targets.end(),[&](const Target& n){return n.parameter==t.parameter;});
        if(!retained)t.parameter->setValueNotifyingHost((float)baseOf(t.parameter));
    }
}
bool Modulation::setBase(AudioProcessorParameter* p,double value) {
    for(auto& t:targets)if(t.parameter==p){t.base=value;if(t.listener)t.listener->value=(float)value;return true;}
    return false;
}
double Modulation::baseOf(AudioProcessorParameter* p) const {
    for(const auto& t:targets)if(t.parameter==p)return t.listener?(double)t.listener->value.load():t.base;
    return p->getValue();
}
void Modulation::writeBases(var& model) const {
    Array<var> values;
    for(const auto& t:targets)if(t.parameter)values.add(object({{"node",t.node},{"key",t.key},{"value",t.listener?(double)t.listener->value.load():t.base}}));
    if(!values.isEmpty())model.getDynamicObject()->setProperty("modBases",values);
    else model.getDynamicObject()->removeProperty("modBases");
}
void Modulation::panel(const String& id,bool high) {
    for(auto& n:nodes)for(auto& g:n.gates)if(g.source<0 && g.id==id){
        if(high && !g.level)n.run.pending=jmin(n.run.pending+1,1024u);
        g.level=high;
    }
}
void Modulation::audition(const String& id,bool high) {
    int i=find(id);
    if (i<0 && !high) return; // A release may arrive after the editor removed its node.
    require(i>=0,"组件已移除。");auto& r=nodes[i].run;
    if(high && !r.manual)r.pending=jmin(r.pending+1,1024u);
    r.manual=high;
}
void Modulation::stopSample(const String& id){
    const int i=find(id);
    if(i<0 || !player(i))return;
    nodes[i].run.manual=false;nodes[i].run.pending=0;player(i)->reset();
}
void Modulation::setBuiltinParameter(int i,std::string_view key,int element,double value) {
    auto& n=nodes[i];
    for(int target:n.parameterTargets){
        auto& t=targets[target];
        if(key==t.binding.spec->key && element==t.binding.element){
            t.physicalBase=value;t.base=t.binding.spec->toNormalized(value);
            t.lastApplied=std::numeric_limits<double>::quiet_NaN();return;
        }
    }
    writeBuiltin(n,key,element,value);
}
void Modulation::applyBuiltinTargets(int index,int sample){
    auto& n=nodes[index];
    for(int target:n.parameterTargets){
        auto& t=targets[target];
        const auto v=targetValue(t,sample);
        if(v==t.lastApplied)continue;
        const auto* spec=t.binding.spec;
        writeBuiltin(n,spec->key,t.binding.element,v==t.base?t.physicalBase:spec->fromNormalized(v));
        t.lastApplied=v;
    }
}
void Modulation::writeBuiltin(Node& n,std::string_view key,int element,double value){
    if(n.player && key=="gainDb")n.player->setGain(value);
    else if(n.player && key=="tune")n.player->setTune(value);
    else if(n.player && key=="keyTrack")n.player->setKeyTrack(value);
    else if(n.player && key=="velocityAmount")n.player->setVelocityAmount(value);
    else if(n.player && key=="loopCrossfade")n.player->setCrossfade(value);
    else if(key=="index")n.index=value;
    else if(n.spectrum && (key=="attack" || key=="release")){
        const double pole=value>0?std::exp(-1000./(sampleRate*value)):0.;
        if(key=="attack")n.attackPole=pole;else n.releasePole=pole;
    }else if(key=="lowHz")n.lowHz=value;
    else if(key=="highHz")n.highHz=value;
    else if(key=="attack")n.attack=value*.001;
    else if(key=="decay")n.decay=value*.001;
    else if(key=="release")n.release=value*.001;
    else if(key=="sustain")n.sustain=value;
    else if(key=="duration")n.period=value*.001;
    else if(key=="rate")n.rate=value;
    else if(key=="beats")n.beats=value;
    else if(key=="phase")n.offset=value;
    else if(key=="bipolar")n.bipolar=value!=0;
    else if(key=="correlation")n.correlation=value;
    else if(key=="glide")n.glide=value;
    else if(key=="chaos")n.chaos=value;
    else if(key=="slew")n.randomSlew=value;
    else if(key=="amount")n.amount=value;
    else if(key=="seed" && n.seed!=(int)value){n.seed=(int)value;n.cachedChaos=-1;}
    else if(key=="smooth")n.smoothing=value==0?0:std::exp(-1./(sampleRate*.001*value));
    else if(key=="threshold" || key=="hysteresis"){
        if(key=="threshold")n.high=Decibels::decibelsToGain(value);
        else n.hysteresisRatio=Decibels::decibelsToGain(-value);
        n.low=n.high*n.hysteresisRatio;
    }else if(key=="hold")n.hold=value*.001;
    else if(key=="order")n.order=value;
    else if(key=="driveDb"){n.drive=std::pow(10.,value/20.);n.shapeEdited=true;}
    else if(key=="stepDb"){n.interval=std::pow(10.,value/20.);n.shapeEdited=true;}
    else if(key=="point")n.points[element].y=value;
    else if(key=="outputDepth")n.outputDepth.setTargetValue(value);
}
var Modulation::status() const {
    auto levels=object({});
    for(const auto& n:nodes)levels.getDynamicObject()->setProperty(n.id,object({{"value",n.run.level},{"gate",n.run.gate}}));
    return object({{"levels",levels},{"bpm",lastTempo},{"host",lastHostClock},{"hostTempo",lastHostTempo}});
}
void Modulation::bindPanel(const var& model) {
    std::map<std::pair<String,String>,size_t> lookup;
    for(size_t i=0;i<targets.size();++i){
        const auto& t=targets[i];
        if(!t.bypassed && (t.minOffset!=0 || t.maxOffset!=0))lookup.emplace(std::make_pair(t.node,t.key),i);
    }
    std::vector<PanelBinding> next;
    if(!lookup.empty())for(const auto& c:list(model["controls"])){
        if(c["type"].toString()=="button" || c["type"].toString()=="vector")continue;
        const auto& maps=list(c["maps"]);
        for(int i=0;i<maps.size();++i){
            const auto& m=maps[i];double low=m["low"],span=(double)m["high"]-low;
            const auto target=lookup.find({m["node"].toString(),m["key"].toString()});
            if(span!=0 && target!=lookup.end()){
                next.push_back({Identifier(c["id"].toString()),target->second,i,low,span});break;
            }
        }
    }
    panelBindings.swap(next);
}
var Modulation::panelMeters(const CriticalSection& audioLock) const {
    struct Reading { double base,value; };
    std::vector<Reading> readings(panelBindings.size());
    {
        const ScopedLock guard(audioLock);
        for(size_t i=0;i<panelBindings.size();++i){
            const auto& t=targets[panelBindings[i].target];
            const double base=t.listener?(double)t.listener->value.load():t.base;
            readings[i]={base,t.listener && t.listener->editing.load()?base:(std::isfinite(t.lastApplied)?t.lastApplied:base)};
        }
    }
    auto result=object({});
    for(size_t i=0;i<readings.size();++i){
        const auto& m=panelBindings[i];const auto& t=targets[m.target];const auto sample=readings[i];
        auto project=[&](double v){return jlimit(0.,1.,(v-m.low)/m.span);};
        const double a=project(limitTarget(sample.base+t.minOffset,t.steps)),b=project(limitTarget(sample.base+t.maxOffset,t.steps));
        result.getDynamicObject()->setProperty(m.id,object({{"low",jmin(a,b)},{"high",jmax(a,b)},{"value",project(sample.value)},{"mapping",m.mapping}}));
    }
    return result;
}
}
