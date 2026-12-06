#include "PatchModules.h"
#include "RoomGeometry.h"
#include <random>
#include <tuple>

namespace vstools {
namespace {
using namespace juce;

constexpr double soundSpeed=343.;
constexpr double tau=MathConstants<double>::twoPi;

struct Shape {
    struct Plane {RoomPoint normal;double extent;};
    std::array<Plane,48> planes{};
    int count=0;
    int members=1;
    void add(RoomPoint n,double d) {planes[(size_t)count++]={n.unit(),d};}
    RoomHit ray(RoomPoint p,RoomPoint dir,int cluster) const {
        RoomHit result;
        const auto angle=cluster*.64;
        const double c=std::cos(angle),s=std::sin(angle);
        for(int i=0;i<count;++i) {
            const auto& plane=planes[(size_t)i];
            const auto base=plane.normal;
            const RoomPoint normal{c*base.x-s*base.y,s*base.x+c*base.y,base.z};
            const auto rate=normal.dot(dir);
            if(rate<=1.e-7)continue;
            const auto extent=plane.extent*(1.+.085*cluster*normal.x-.072*cluster*normal.z);
            const auto distance=(extent-normal.dot(p))/rate;
            if(distance>.001 && distance<result.distance) result={distance,normal,i%3};
        }
        return result;
    }
};

const std::array<Shape,16>& habits() {
    static const auto shapes=[] {
        std::array<Shape,16> result;
        auto pair=[](Shape& shape,RoomPoint n,double extent) {
            shape.add(n,extent);shape.add(n*-1.,extent);
        };
        auto ring=[](Shape& shape,int sides,double vertical,double rotation,double radius) {
            for(int i=0;i<sides;++i) {
                const auto angle=tau*i/sides+rotation;
                shape.add({std::cos(angle),vertical,std::sin(angle)},radius);
            }
        };
        for(const auto x:{-1.,1.})for(const auto y:{-1.,1.})for(const auto z:{-1.,1.}) {
            if(x*y*z>0.)result[0].add({x,y,z},.62);
            result[3].add({x,y,z},.71);
        }
        pair(result[1],{1,0,0},.77);pair(result[1],{0,1,0},.77);pair(result[1],{0,0,1},.77);
        for(int i=0;i<3;++i) {
            const auto a=tau*i/3.;
            pair(result[2],{std::cos(a),.84,std::sin(a)},.68);
        }
        ring(result[4],6,0,0,.66);pair(result[4],{0,1,0},.99);
        ring(result[5],4,0,0,.67);ring(result[5],4,1.3,.58,.83);ring(result[5],4,-1.3,.58,.83);
        for(const auto a:{-1.,1.})for(const auto b:{-1.,1.}) {
            result[6].add({a,b,0},.75);result[6].add({0,a,b},.75);result[6].add({b,0,a},.75);
            result[7].add({a,0,b*1.87},.74);result[7].add({b*1.87,a,0},.74);result[7].add({0,b*1.87,a},.74);
        }
        pair(result[8],{1,0,0},.59);pair(result[8],{0,1,0},1.07);pair(result[8],{0,0,1},.86);
        ring(result[8],4,1.4,.71,.96);ring(result[8],4,-1.4,.71,.96);
        pair(result[9],{1,.34,0},.64);pair(result[9],{-.33,1,0},.79);pair(result[9],{0,0,1},.85);
        ring(result[9],4,1.1,.57,.88);ring(result[9],4,-1.05,1.1,.87);
        result[10].add({1,.25,-.09},.72);result[10].add({-1,-.25,.09},.64);
        result[10].add({.20,1,.1},1.04);result[10].add({-.20,-1,-.1},.88);
        result[10].add({-.16,.21,1},.65);result[10].add({.16,-.21,-1},.91);
        ring(result[11],6,0,0,.43);ring(result[11],3,1.85,.1,.97);ring(result[11],3,-1.85,1.07,1.02);
        result[12]=result[11];result[12].members=5;
        result[13]=result[1];result[13].members=4;
        result[14]=result[2];result[14].members=4;
        result[15]=result[11];result[15].members=6;ring(result[15],6,-.85,.2,.49);
        return result;
    }();
    return shapes;
}

class DelayLine {
public:
    void reserve(int samples) {data.resize((size_t)samples);}
    void reset() {write=used=0;}
    void push(float value) {
        data[(size_t)write]=value;
        if(++write==(int)data.size())write=0;
        used=jmin((int)data.size(),used+1);
    }
    float read(double delay) const {
        delay=jlimit(0.,(double)data.size()-2.,delay);
        const int frames=(int)delay;
        if(used<=frames)return 0.f;
        const int size=(int)data.size();
        const int at=write-1-frames;
        const int index=at<0?at+size:at;
        const auto before=used>frames+1?data[(size_t)(index==0?size-1:index-1)]:0.f;
        return jmap((float)(delay-frames),data[(size_t)index],before);
    }
private:
    std::vector<float> data;
    int write=0,used=0;
};

// Schroeder allpasses raise echo density before the long feedback paths.
// The four paths use different lengths so mono sources retain stereo width.
struct Diffuser {
    void prepare(double rate,int channel) {
        constexpr double times[][3]={{.0031,.0079,.0137},{.0043,.0097,.0163},
                                     {.0023,.0067,.0121},{.0037,.0089,.0179}};
        for(int i=0;i<3;++i){
            length[i]=jmax(3,(int)std::round(rate*times[channel][i])|1);
            line[i].reserve(length[i]+2);
        }
    }
    void reset() {for(auto& stage:line)stage.reset();}
    float process(float x,float gain) {
        for(int i=0;i<3;++i) {
            const float y=line[i].read(length[i]-1)-gain*x;
            line[i].push(x+gain*y);
            x=y;
        }
        return x;
    }
    std::array<DelayLine,3> line;
    std::array<int,3> length{};
};

struct EchoTap {
    std::array<float,4> frames{};
    float gain=0,insideFrames=0;
    int emitter=0;
    std::array<float,4> pan{};
};

struct EchoLayout {
    std::array<EchoTap,96> taps{};
    std::array<EchoTap,2> direct{};
    std::array<RoomPoint,3> positions{};
    int count=0;
    float meanPath=.04f;
    std::array<float,2> onset{};
    std::array<float,2> distanceGain{1.f,1.f};
};

constexpr int randomPitch=8;
constexpr int pocketsPerEmitter=6;
using RepeatPicks=std::array<std::array<double,pocketsPerEmitter>,2>;
constexpr std::array<double,randomPitch> repeatRatios{
    1.,1.25,1.2599210498948732,1.189207115002721,1.4983070768766815,2.,.7937005259840998,.5
};

RepeatPicks repeatPicks(const var& definition) {
    const auto stored=definition.getProperty("crystalRepeatSeed",1612946327);
    std::minstd_rand generator((uint32_t)jlimit<int64>(1,2147483647,(int64)stored));
    RepeatPicks result;
    for(auto& emitter:result)for(auto& ratio:emitter)ratio=repeatRatios[1+generator()%(randomPitch-1)];
    return result;
}

class CrystalRepeats {
public:
    explicit CrystalRepeats(double rate)
        : capacity((int)std::ceil(rate*2.4)+8), coherenceFrames((float)(rate*.003)), transitionStep((float)(1./(rate*.018))),
          dcPole((float)std::exp(-tau*18./rate)) {
        for(auto& emitter:pockets)for(auto& pocket:emitter) {
            pocket.line.reserve(capacity);
            pocket.span=rate*.05;
        }
    }

    void route(const EchoLayout& layout,double delayModeFrames,bool immediate) {
        struct Arrival {float period,strength;int listener;};
        std::array<Arrival,96> arrivals;
        for(int e=0;e<2;++e) {
            int count=0;
            float nearest=std::numeric_limits<float>::max(),strongest=0.f;
            for(int i=0;i<layout.count;++i) {
                const auto& tap=layout.taps[(size_t)i];
                if(tap.emitter!=e)continue;
                const auto listener=std::max_element(tap.pan.begin(),tap.pan.end());
                const float gain=tap.gain * *listener;
                nearest=jmin(nearest,*std::min_element(tap.frames.begin(),tap.frames.end()));
                strongest=jmax(strongest,gain);
                arrivals[(size_t)count++]={tap.insideFrames,gain,(int)(listener-tap.pan.begin())};
            }
            const double stretch=delayModeFrames>0. && count?delayModeFrames/jmax(1.f,nearest):1.;
            std::sort(arrivals.begin(),arrivals.begin()+count,[](const Arrival& a,const Arrival& b) {
                return std::tie(a.period,a.listener,a.strength)<std::tie(b.period,b.listener,b.strength);
            });
            std::array<int,4> perListener{};
            for(int k=0;k<pocketsPerEmitter;++k) {
                const auto event=count?arrivals[(size_t)((2*k+1)*count/(2*pocketsPerEmitter))]
                    :Arrival{1000.f+k*137.f,.5f,k%4};
                auto& loop=pockets[e][k];
                loop.destination=event.listener;
                loop.target=jlimit(32.,capacity-2.*loop.span-4.,event.period*stretch);
                loop.plainTarget=jlimit(32.,capacity-2.*loop.span-4.,
                    delayModeFrames>0.?delayModeFrames*(1.+.075*k):event.period);
                loop.gain=count?jmap(jlimit(0.f,1.f,event.strength/jmax(1.e-7f,strongest)),.45f,1.f):.5f;
                ++perListener[event.listener];
                if(immediate || !loop.started)loop.delay=loop.target;
            }
            // In a centimetre-scale chamber multiple paths collapse onto the
            // minimum delay and their summed amplitude approaches a coherent sum.
            const auto spread=delayModeFrames>0.?1.f:jmin(1.f,nearest/coherenceFrames);
            for(auto& loop:pockets[e]) {
                loop.outGain=jmap(spread,.46f,1.f)/std::sqrt((float)perListener[loop.destination]);
                if(immediate || !loop.started) {
                    loop.pan.fill(0.f);
                    loop.pan[loop.destination]=loop.outGain;
                }
            }
        }
    }

    void reset() {
        clearHistory();
        active=false;
    }

    void add(float left,float right,const RepeatPicks& picks,int mode,float feedback,float damping,std::array<float,4>& wet) {
        if(feedback==0.f) {
            if(active)reset();
            return;
        }
        active=true;
        const std::array<float,2> inputs{left,right};
        const float damp=jlimit(.06f,.95f,1.f-1.5f*damping);
        for(int e=0;e<2;++e) {
            const auto input=inputs[e];
            const auto drive=input-inputBefore[e]+dcPole*inputDC[e];
            inputBefore[e]=input;inputDC[e]=drive;
            for(int k=0;k<pocketsPerEmitter;++k) {
                auto& p=pockets[e][k];
                const double ratio=mode==randomPitch?picks[e][k]:repeatRatios[(size_t)mode];
                auto returned=p.read(ratio,transitionStep);
                p.cut+=(returned-p.cut)*damp;
                returned=p.cut-p.last+dcPole*p.dc;
                p.last=p.cut;p.dc=returned;
                const auto regeneration=returned*feedback*p.gain;
                const auto write=.7f*drive+.87f*std::tanh(regeneration/.87f);
                p.line.push(std::abs(write)<1.e-18f?0.f:jlimit(-8.f,8.f,write));
                const auto audible=.5f*feedback*returned;
                for(int q=0;q<4;++q) {
                    const float target=q==p.destination?p.outGain:0.f;
                    p.pan[q]+=.0006f*(target-p.pan[q]);
                    wet[q]+=audible*p.pan[q];
                }
            }
        }
    }

private:
    void clearHistory() {
        for(auto& emitter:pockets)for(auto& p:emitter) {
            p.line.reset();
            p.phase=p.previousPhase=p.ratio=0.;
            p.cut=p.last=p.dc=0.f;
            p.ratioFade=1.f;
            p.started=false;
            p.delay=p.target;
        }
        inputBefore.fill(0.f);inputDC.fill(0.f);
    }

    struct Pocket {
        DelayLine line;
        std::array<float,4> pan{};
        double span=2400.,target=32.,plainTarget=32.,delay=32.,oldDelay=32.;
        double ratio=0.,phase=0.,previousRatio=1.,previousPhase=0.;
        float ratioFade=1.f,cut=0.f,last=0.f,dc=0.f,gain=.5f,outGain=.5f;
        int destination=0;
        bool started=false;

        float shifted(double speed,double& cycle,double period) const {
            if(speed==1.)return line.read(period-1.);
            constexpr double overlap=.15;
            const double slope=speed-1.;
            cycle+=std::abs(slope)/span;
            cycle-=std::floor(cycle);
            const bool up=slope>0.;
            const double moving=period+span*(up?1.-cycle:1.+cycle);
            const auto value=line.read(moving-1.);
            if(cycle<=1.-overlap)return value;
            const auto amount=(float)(.5-.5*std::cos(MathConstants<double>::pi*(cycle-(1.-overlap))/overlap));
            return jmap(amount,value,line.read(moving+(up?span:-span)-1.));
        }

        float read(double speed,float ramp) {
            started=true;
            const auto length=speed==1.?plainTarget:target;
            if(ratio!=speed || (ratioFade==1.f && std::abs(length-delay)>.5)) {
                previousRatio=ratio;
                previousPhase=phase;
                oldDelay=delay;
                delay=length;
                ratioFade=ratio>0.?0.f:1.f;
                ratio=speed;
            }
            const auto value=shifted(ratio,phase,delay);
            if(ratioFade==1.f)return value;
            const auto result=jmap(ratioFade,shifted(previousRatio,previousPhase,oldDelay),value);
            ratioFade=jmin(1.f,ratioFade+ramp);
            return result;
        }
    };
    std::array<std::array<Pocket,pocketsPerEmitter>,2> pockets;
    std::array<float,2> inputBefore{},inputDC{};
    const int capacity;
    const float coherenceFrames,transitionStep,dcPole;
    bool active=false;
};

class Spatial final : public PatchModule {
public:
    Spatial(PatchModuleKind kind,double rate,const var& node)
        : PatchModule(kind,rate,node), room(kind==PatchModuleKind::cistern),
          spaces(room?&RoomGeometry::spaces():nullptr), picks(repeatPicks(node)),
          banks(std::make_unique<Banks>(rate,!room)) {
        for(int i=0;room && i<9;++i)positions[i]=&parameter(positionParameters[i]);
        (void)habits();
        rebuild(banks->bank[0],true);
    }

    ModuleFrame frame(const ModuleInput& frame) override {
        auto& s=*banks;
        if(frame.hit(0) && !room) strike(0,1.f);
        const bool frozen=room && (freeze!=0 || frame.high(0));
        auto& live=s.bank[s.current];
        const int shape=(int)material;
        if((s.sample++&127)==0) {
            const bool changed=shape!=live.material || (!room && live.mode!=(int)mode);
            if(changed) {
                s.current=1-s.current;
                resetBank(s.bank[s.current]);
                rebuild(s.bank[s.current],true);
                s.oldWet=1.f;
            }
            auto& current=s.bank[s.current];
            if(!changed && (s.sample&4095u)==1u && geometryChanged(current))rebuild(current,false);
            tune(current);
            if(s.oldWet>0.f)tune(s.bank[1-s.current]);
            const float pitch=(float)jmin(.45*sampleRate,pingPitch);
            s.pingStep=pitch/sampleRate;
            s.pingRelease=(float)std::exp(-6.908/(pingDecay*sampleRate));
            if(s.sample==1)s.blend.setCurrentAndTargetValue((float)mix);
            else s.blend.setTargetValue((float)mix);
        }
        float ping=0.f;
        if(!room && s.ping>1.e-6f) {
            ping=s.ping*(.7f*std::sin((float)tau*s.pingPhase)+.22f*std::sin((float)(2*tau)*s.pingPhase));
            s.ping*=s.pingRelease;
            s.pingPhase+=s.pingStep;
            s.pingPhase-=std::floor(s.pingPhase);
        }
        const auto left=frame.left+ping,right=frame.right+ping*.34f;
        auto& current=s.bank[s.current];
        std::array<float,4> wet{},dry{};
        run(current,left,right,frozen,wet,dry);
        if(s.oldWet>0) {
            std::array<float,4> oldWet{},oldDry{};
            run(s.bank[1-s.current],0.f,0.f,false,oldWet,oldDry);
            for(int i=0;i<4;++i)wet[i]+=oldWet[i]*s.oldWet;
            s.oldWet=jmax(0.f,s.oldWet-(float)(1./(sampleRate*2.4)));
        }
        const float amount=s.blend.getNextValue();
        const auto fade=std::sqrt(amount),clean=std::sqrt(1.f-amount);
        ModuleFrame result;
        if(room) {
            result.audio[0]={clean*(directSound!=0?dry[0]:frame.left)+fade*wet[0],
                             clean*(directSound!=0?dry[1]:frame.right)+fade*wet[1]};
        } else {
            for(int i=0;i<4;++i)result.audio[i+1]={wet[i],wet[i]};
            result.audio[0]={clean*frame.left+fade*(wet[0]+wet[2])*.7071f,
                             clean*frame.right+fade*(wet[1]+wet[3])*.7071f};
        }
        s.meter=jmax(s.meter*.9998f,std::abs(result.audio[0].left),std::abs(result.audio[0].right));
        s.frozen=frozen;
        return result;
    }

    void strike(int port,float velocity) override {
        if(room || port!=0)return;
        banks->ping=jlimit(0.f,1.5f,velocity);
        banks->pingPhase=.05f;
    }

    void reset() override {
        auto& s=*banks;
        for(auto& bank:s.bank)resetBank(bank);
        s.ping=s.meter=s.oldWet=0;s.sample=0;s.frozen=false;
    }

    void inherit(PatchModule& previous) override {banks.swap(static_cast<Spatial&>(previous).banks);}

    double tail() const override {return room?144.:19.;}
    bool autonomous() const override {return !room;}

    ModuleReading reading() const override {
        const auto& s=*banks;
        const auto& b=s.bank[s.current];
        ModuleReading view;
        view.mode=room?b.material:b.mode;
        view.level=s.meter;
        view.position=s.frozen?1.f:0.f;
        if(room) {
            const auto& space=(*spaces)[(size_t)b.material];
            const auto dimension=space.high-space.low;
            for(const auto p:b.layout.positions) {
                view.data[view.count++]=(float)((p.x-space.low.x)/dimension.x);
                view.data[view.count++]=(float)((p.z-space.low.z)/dimension.z);
            }
            view.data[view.count++]=(float)dimension.x;
            view.data[view.count++]=(float)dimension.z;
            for(const auto air:space.plan)view.data[view.count++]=air;
        } else {
            view.data[view.count++]=(float)b.material;
            for(const auto p:b.layout.positions) {
                view.data[view.count++]=(float)p.x;
                view.data[view.count++]=(float)p.z;
            }
            const auto& habit=habits()[(size_t)b.material];
            for(int i=0;i<24;++i){
                const auto angle=tau*i/24.;
                const RoomPoint direction{std::cos(angle),0,std::sin(angle)};
                const auto point=direction*habit.ray({},direction,0).distance;
                view.data[view.count++]=(float)point.x;
                view.data[view.count++]=(float)point.z;
            }
            for(int i=0;i<b.layout.count && i<48;++i) {
                view.data[view.count++]=b.layout.taps[i].frames[0]/(float)sampleRate;
                view.data[view.count++]=b.layout.taps[i].gain;
            }
        }
        return view;
    }

private:
    struct Bank {
        explicit Bank(double rate,bool crystal) : repeats(crystal?std::make_unique<CrystalRepeats>(rate):nullptr) {
            for(auto& line:emitter)line.reserve((int)(rate*3.7)+4);
            if(!crystal)for(auto& line:direct)line.reserve((int)(rate*3.7)+4);
            for(auto& line:late)line.reserve((int)(rate*.34)+4);
            for(int i=0;i<4;++i)diffuser[i].prepare(rate,i);
            dcPole=(float)std::exp(-tau*21./rate);
            freezeStep=(float)(1./(.012*rate));
        }
        std::array<DelayLine,2> emitter,direct;
        std::array<DelayLine,16> late;
        std::array<Diffuser,4> diffuser;
        std::unique_ptr<CrystalRepeats> repeats;
        std::array<float,16> high{},lateGain{},lateFrames{},previousFrames{},airLoss{},phase{};
        EchoLayout layout,previous;
        std::array<double,12> settings{};
        std::array<float,2> last{},dc{},filtered{};
        float crossfade=1.f,bright=.4f,airFilter=.1f,motion=0.f,tailAmount=1.f;
        float diffusion=.6f,drive=.2f,dcPole=0.f,hold=0.f,freezeStep=0.f;
        int material=0,mode=0;
    };
    struct Banks {
        Banks(double rate,bool crystal) : bank{Bank(rate,crystal),Bank(rate,crystal)} {blend.reset(rate,.008);}
        std::array<Bank,2> bank;
        uint32_t sample=0;
        int current=0;
        SmoothedValue<float> blend;
        float oldWet=0,ping=0,pingPhase=0,pingStep=.01f,pingRelease=.99f,meter=0;
        bool frozen=false;
    };

    void resetBank(Bank& b) {
        for(auto& line:b.emitter)line.reset();
        for(auto& line:b.direct)line.reset();
        for(auto& line:b.late)line.reset();
        for(auto& stage:b.diffuser)stage.reset();
        if(b.repeats)b.repeats->reset();
        b.high.fill(0);b.last.fill(0);b.dc.fill(0);b.filtered.fill(0);b.phase.fill(0);
        b.crossfade=1;b.hold=0;
    }

    std::array<double,12> geometry() const {
        std::array<double,12> result{};
        result[0]=size;
        result[1]=room?scatter:delayTime;
        result[2]=room?trueDistance:echoes;
        for(int i=0;i<(room?9:3);++i)result[i+3]=*positions[i];
        if(!room)result[6]=damping;
        return result;
    }

    bool geometryChanged(const Bank& bank) const {
        const auto values=geometry();
        for(int i=0;i<(int)values.size();++i) {
            const auto threshold=i==0?.002:i==1 && !room?.5:.002;
            if(std::abs(values[i]-bank.settings[i])>=threshold)return true;
        }
        return false;
    }

    void rebuild(Bank& bank,bool immediate) {
        bank.settings=geometry();
        bank.material=(int)material;
        bank.mode=room?0:(int)mode;
        const auto& h=habits()[(size_t)bank.material%16];
        const RoomGeometry* space=room?&(*spaces)[(size_t)bank.material]:nullptr;
        auto& g=bank.layout;
        bank.previous=g;
        g={};
        if(room) {
            for(int i=0;i<3;++i)g.positions[i]=space->place(*positions[3*i],*positions[3*i+1],*positions[3*i+2],i==2);
        } else {
            const RoomPoint emitter{*positions[0]*.37,*positions[2]*.43,*positions[1]*.37};
            auto interior=[&](RoomPoint p){
                const auto d=p.length();
                if(d<.0001)return p;
                return p*jmin(1.,h.ray({},p.unit(),0).distance*.69/d);
            };
            g.positions={interior(emitter),interior({-emitter.x,emitter.y,-emitter.z}),RoomPoint{0,.03,-.01}};
        }
        const auto dest=g.positions[2];
        const double delayScale=room || bank.mode==0?size/soundSpeed:delayTime*.001*.58;
        auto tap=[&](int source,double path,double amp,RoomPoint reflection) {
            EchoTap t;
            t.emitter=source;
            t.insideFrames=(float)(path*delayScale*sampleRate);
            t.gain=(float)amp;
            if(room) {
                const auto direction=(reflection-dest).unit();
                const auto time=(path+(reflection-dest).length())*delayScale;
                const float pan=(float)jlimit(-.95,.95,direction.x);
                // A small path difference across the ears complements level panning.
                t.frames[0]=(float)(jlimit(.00003,3.69,time+.00029*pan)*sampleRate);
                t.frames[1]=(float)(jlimit(.00003,3.69,time-.00029*pan)*sampleRate);
                t.pan[0]=std::sqrt((1.f-pan)*.5f);t.pan[1]=std::sqrt((1.f+pan)*.5f);
            } else {
                for(int j=0;j<4;++j) {
                    const auto angle=tau*(j+.5)/4.;
                    const RoomPoint outward{std::cos(angle),0,std::sin(angle)};
                    const auto listener=dest+outward*.255;
                    const auto distance=(reflection-listener).length();
                    const auto direction=(reflection-listener).unit();
                    t.frames[j]=(float)(jmax(.00003,(path+distance)*delayScale)*sampleRate);
                    t.pan[j]=(float)((.59+.32*outward.dot(direction))/(.92+.28*distance));
                }
            }
            return t;
        };
        for(int source=0;source<2;++source) {
            const auto origin=g.positions[source];
            const auto d=origin-dest;
            const auto distance=jmax(.08,d.length());
            auto gain=room?(trueDistance!=0?1./jmax(1.,distance*size):.72/(1.+distance*.009)):.34;
            if(room && trueDistance!=0)g.distanceGain[source]=(float)std::sqrt(gain);
            if(room && space->ray(dest,d.unit(),distance).distance<distance-.025)gain*=.22;
            g.direct[source]=tap(source,0.,gain,origin);
        }
        const auto rays=room?24:jlimit(2,96,(int)echoes);
        double totalPath=0.;
        for(int i=0;i<rays && g.count<(int)g.taps.size();++i) {
            const int source=i%2;
            const int member=(i/2)%h.members;
            auto position=g.positions[source];
            const double y=1.-2.*(i+.5)/rays;
            const double azimuth=2.39996322972865*i+.63*source;
            const auto r=std::sqrt(jmax(0.,1.-y*y));
            RoomPoint direction{std::cos(azimuth)*r,y,std::sin(azimuth)*r};
            double path=0.,amp=1.;
            const int bounces=room?4:1+(i/2)%4;
            for(int bounce=0;bounce<bounces && g.count<(int)g.taps.size();++bounce) {
                const auto hit=room?space->ray(position,direction):h.ray(position,direction,member);
                if(hit.distance>10000.)break;
                path+=hit.distance;
                position=position+direction*hit.distance;
                direction=(direction-hit.normal*(2.*direction.dot(hit.normal))).unit();
                const auto toDestination=dest-position;
                const auto length=jmax(.02,toDestination.length());
                if(room) {
                    constexpr double reflect[]={.95,.85,.73,.32};
                    amp*=reflect[(size_t)hit.surface];
                    const auto scattering=RoomPoint{std::sin(azimuth+bounce),std::cos(azimuth*1.7),std::cos(azimuth+bounce)};
                    direction=(direction+scattering*(scatter*.28)).unit();
                    if(hit.normal.dot(direction)*hit.normal.dot(toDestination)<0.)
                        direction=(direction-hit.normal*(2.*hit.normal.dot(direction))).unit();
                } else {
                    amp*=1.-damping*.86;
                }
                if(room || bounce==bounces-1) {
                    const auto arrival=(position-dest).unit();
                    double energy=room?amp*.24/(1.+.052*(path+length)*size)
                                      :amp*1.7/(std::sqrt((double)rays)*(1.+.23*(path+length)));
                    if(room && space->ray(dest,arrival,length).distance<length-.028)energy*=.2;
                    g.taps[g.count++]=tap(source,path,energy,position);
                    totalPath+=path+length;
                }
                position=position+direction*.004;
            }
        }
        g.meanPath=(float)(totalPath*delayScale/jmax(1,g.count));
        // Route feedback from the geometric paths before stretching the audible
        // reflections. A pitched loop uses the travel time inside the crystal.
        if(bank.repeats)bank.repeats->route(g,bank.mode?delayTime*.001*sampleRate:0.,immediate);
        g.onset.fill(std::numeric_limits<float>::max());
        for(int i=0;i<g.count;++i) {
            const auto& t=g.taps[i];
            const auto last=t.frames.begin()+(room?2:4);
            g.onset[t.emitter]=jmin(g.onset[t.emitter],*std::min_element(t.frames.begin(),last));
        }
        for(int e=0;e<2;++e) {
            if(room || g.onset[e]==std::numeric_limits<float>::max())
                g.onset[e]=jmin(g.direct[e].frames[0],g.direct[e].frames[1]);
            const float first=(float)(delayTime*.001*sampleRate);
            const float stretch=first/jmax(1.f,g.onset[e]);
            float power=0.f;
            for(int i=0;i<g.count;++i) {
                auto& t=g.taps[i];
                if(t.emitter!=e)continue;
                if(bank.mode)for(auto& frames:t.frames) {
                    const auto delta=jmax(0.f,(frames-g.onset[e])*stretch);
                    const auto spaceLeft=(float)(3.69*sampleRate)-first;
                    frames=first+spaceLeft*std::tanh(delta/spaceLeft);
                }
                // Closely spaced reflections add coherently at low frequencies.
                // Count their overlap when normalising very small chambers.
                power+=t.gain*t.gain;
                for(int j=0;j<i;++j) {
                    const auto& other=g.taps[j];
                    if(other.emitter!=e)continue;
                    const auto delta=std::abs(t.frames[0]-other.frames[0]);
                    power+=2.f*t.gain*other.gain*jmax(0.f,1.f-delta/(float)(.0015*sampleRate));
                }
            }
            const float target=room?.43f-.16f*(float)scatter:.65f;
            const float trim=g.distanceGain[e]*jmin(room?1.6f:1.25f,target/std::sqrt(jmax(1.e-9f,power)));
            for(int i=0;i<g.count;++i)if(g.taps[i].emitter==e)g.taps[i].gain*=trim;
            if(bank.mode)g.onset[e]=first;
        }
        bank.previousFrames=bank.lateFrames;
        bank.crossfade=immediate?1.f:0.f;
        tune(bank);
    }

    void tune(Bank& bank) {
        constexpr float delays[]={.569f,.631f,.713f,.787f,.839f,.967f,1.031f,1.087f,1.129f,1.213f,1.367f,1.421f,1.513f,1.607f,1.769f,1.891f};
        const auto mean=bank.layout.meanPath;
        const auto base=room?jlimit(.012f,.082f,.008f+mean*.31f):jlimit(.005f,.061f,.004f+mean*.36f);
        const auto& habit=habits()[(size_t)bank.material];
        const auto complexity=jmin(1.,(habit.count-4)*.04+(habit.members-1)*.13);
        const auto seconds=room?(*spaces)[(size_t)bank.material].rt60*decay
                               :jlimit(.1,12.,(.18+mean*3.8+ringTail*2.65)*(1.14-.98*damping)*(1.+complexity*.24));
        const auto cutoff=room?4800.+humidity*8400.:15300.*std::exp2(-3.4*damping)*(1.-.24*complexity);
        bank.bright=(float)(1.-std::exp(-tau*jmin(cutoff,.43*sampleRate)/sampleRate));
        bank.airFilter=(float)(1.-std::exp(-tau*(room?1400.+humidity*3200.:1100.+(1.-damping)*3100.)/sampleRate));
        bank.motion=(room?(float)movement*.00054f:.000061f)*(float)sampleRate;
        bank.tailAmount=room?1.f:1.25f*std::sqrt((float)ringTail);
        bank.diffusion=room?.36f+.39f*(float)scatter:.53f+.19f*(float)complexity;
        const auto compensation=jlimit(.42f,1.f,(float)std::sqrt(740.*base/seconds));
        bank.drive=room?(.135f+.12f*(float)scatter)*compensation:.26f;
        const auto treble=room?.16+.39*humidity:.73-.93*damping;
        for(int i=0;i<16;++i) {
            const auto length=delays[i]*base;
            bank.lateFrames[i]=(float)std::round(length*sampleRate);
            bank.lateGain[i]=(float)std::pow(.001,length/seconds);
            bank.airLoss[i]=(float)(1.-std::pow(.001,length*(1./treble-1.)/seconds));
        }
    }

    std::array<float,4> reflect(const Bank& bank,const EchoLayout& layout,bool direct) const {
        std::array<float,4> result{};
        const auto* start=direct?layout.direct.data():layout.taps.data();
        const int count=direct?2:layout.count;
        for(int i=0;i<count;++i) {
            const auto& t=start[i];
            if(room){
                const auto& line=direct?bank.direct[t.emitter]:bank.emitter[t.emitter];
                for(int j=0;j<2;++j)result[j]+=line.read(t.frames[j])*t.gain*t.pan[j];
            }else for(int j=0;j<4;++j)
                result[j]+=bank.emitter[t.emitter].read(t.frames[j])*t.gain*t.pan[j];
        }
        return result;
    }

    void run(Bank& bank,float left,float right,bool frozen,std::array<float,4>& wet,std::array<float,4>& dry) {
        const std::array<float,2> input{left,right};
        const auto crossfade=bank.crossfade;
        std::array<float,2> arrivals{};
        for(int e=0;e<2;++e) {
            if(room)bank.direct[e].push(input[e]);
            // Freeze isolates the entire wet input, including its filter state.
            const auto x=frozen?0.f:input[e];
            bank.dc[e]=x-bank.last[e]+bank.dcPole*bank.dc[e];
            bank.last[e]=x;
            bank.filtered[e]+=bank.bright*(bank.dc[e]-bank.filtered[e]);
            bank.emitter[e].push(frozen?0.f:bank.filtered[e]);
            arrivals[e]=bank.emitter[e].read(bank.layout.onset[e])*bank.layout.distanceGain[e];
            if(crossfade<1.f)arrivals[e]=jmap(crossfade,
                bank.emitter[e].read(bank.previous.onset[e])*bank.previous.distanceGain[e],arrivals[e]);
        }
        wet=reflect(bank,bank.layout,false);
        if(room)dry=reflect(bank,bank.layout,true);
        if(bank.crossfade<1.f) {
            const auto older=reflect(bank,bank.previous,false);
            const auto oldDry=room?reflect(bank,bank.previous,true):std::array<float,4>{};
            for(int i=0;i<4;++i) {
                wet[i]=jmap(bank.crossfade,older[i],wet[i]);
                dry[i]=jmap(bank.crossfade,oldDry[i],dry[i]);
            }
            bank.crossfade=jmin(1.f,bank.crossfade+(float)(1./(.019*sampleRate)));
        }
        // The late field starts after propagation to the listener. Each source
        // feeds two independent diffusers before the orthogonal feedback matrix.
        std::array<float,4> seed{};
        for(int i=0;i<4;++i) {
            const auto source=i%2;
            const auto early=wet[room?source:i];
            const auto drive=bank.drive*(arrivals[source]+(i<2?.65f:-.65f)*early);
            seed[i]=bank.diffuser[i].process(frozen?0.f:drive,bank.diffusion);
        }
        bank.hold=jlimit(0.f,1.f,bank.hold+(frozen?bank.freezeStep:-bank.freezeStep));
        std::array<float,16> matrix;
        std::array<float,4> diffuse{};
        for(int i=0;i<16;++i) {
            auto& phase=bank.phase[i];
            if(!frozen) {
                phase+=(float)((.19+.023*i)/sampleRate);
                if(phase>=1.f)phase-=1.f;
            }
            const auto triangle=1.f-4.f*std::abs(phase-.5f);
            const auto motion=bank.motion*(i%2?triangle:-triangle);
            // With Freeze fully engaged, integer reads and a unitary matrix
            // preserve the stored energy without interpolation or filter loss.
            const auto offset=jmap(bank.hold,motion,std::round(motion))-1.f;
            auto v=bank.late[i].read(bank.lateFrames[i]+offset);
            if(crossfade<1.f)v=jmap(crossfade,bank.late[i].read(bank.previousFrames[i]+offset),v);
            bank.high[i]+=bank.airFilter*(v-bank.high[i]);
            const auto damped=jmap(bank.airLoss[i],v,bank.high[i])*bank.lateGain[i];
            matrix[i]=jmap(bank.hold,damped,v);
            diffuse[i%4]+=v*(i%8<4?.25f:-.25f);
        }
        for(int span=1;span<16;span*=2)for(int i=0;i<16;i+=2*span)for(int j=0;j<span;++j) {
            const auto sum=matrix[i+j]+matrix[i+j+span];
            matrix[i+j+span]=matrix[i+j]-matrix[i+j+span];matrix[i+j]=sum;
        }
        for(int i=0;i<16;++i) {
            const auto injection=seed[(i+i/4)%4]*((i&2)?-1.f:1.f);
            const auto value=matrix[i]*.25f+(frozen?0.f:injection);
            bank.late[i].push(std::abs(value)<1.e-15f?0.f:jlimit(-5.f,5.f,value));
        }
        if(room) {
            wet[0]+=diffuse[0]+diffuse[3];wet[1]+=diffuse[1]+diffuse[2];
        } else {
            for(int i=0;i<4;++i)wet[i]+=bank.tailAmount*diffuse[i];
            // Every repeat has its own bounded loop, including Repeat Pitch Off.
            // Summing the ray gains inside a common feedback loop could exceed unity.
            bank.repeats->add(left,right,picks,(int)repeatPitch,(float)feedback,(float)damping,wet);
        }
    }

    const bool room;
    const std::array<RoomGeometry,12>* spaces;
    const RepeatPicks picks;
    static constexpr const char* positionParameters[]={"roomSourceLeftX","roomSourceLeftY","roomSourceLeftZ",
        "roomSourceRightX","roomSourceRightY","roomSourceRightZ","roomListenerX","roomListenerY","roomListenerZ"};
    std::array<const double*,9> positions=room?std::array<const double*,9>{}:
        std::array<const double*,9>{&parameter("crystalX"),&parameter("crystalY"),&parameter("crystalZ")};
    const double zero=0.,one=1.;
    const double& material=parameter(room?"cisternSpace":"crystalMaterial");
    const double& mode=room?zero:parameter("crystalMode");
    const double& size=parameter(room?"roomScale":"crystalSize");
    const double& mix=parameter(room?"roomMix":"crystalMix");
    const double& delayTime=room?zero:parameter("crystalTimeMs");
    const double& damping=room?zero:parameter("crystalDamp");
    const double& ringTail=room?one:parameter("crystalTail");
    const double& echoes=room?zero:parameter("crystalEchoes");
    const double& feedback=room?zero:parameter("crystalFeedback");
    const double& repeatPitch=room?zero:parameter("crystalRepeatPitch");
    const double& pingPitch=room?zero:parameter("crystalPingHz");
    const double& pingDecay=room?one:parameter("crystalRing");
    const double& scatter=room?parameter("roomScatter"):zero;
    const double& humidity=room?parameter("roomHumidity"):zero;
    const double& movement=room?parameter("roomMove"):zero;
    const double& decay=room?parameter("roomDecay"):one;
    const double& freeze=room?parameter("roomFreeze"):zero;
    const double& trueDistance=room?parameter("roomTrueDistance"):zero;
    const double& directSound=room?parameter("roomDirect"):one;
    std::unique_ptr<Banks> banks;
};
}

std::unique_ptr<PatchModule> makeSpatialEcho(PatchModuleKind kind,double rate,const var& node) {
    return std::make_unique<Spatial>(kind,rate,node);
}
}
