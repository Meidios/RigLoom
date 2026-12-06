#include "PatchModules.h"
#include "PatchScales.h"

namespace vstools {
namespace {
using namespace juce;

double wrap(double phase) { return phase-std::floor(phase); }
constexpr int traceCells=768;
constexpr int traceDisplay=96;

class Trace final : public PatchModule {
public:
    Trace(double rate,const var& node)
        : PatchModule(PatchModuleKind::trace,rate,node), original(node.getProperty("tracePaper",{}).toString()) {
        MemoryBlock bytes;
        if(original.length()<=traceCells*4*8 && original.startsWith(String(4*traceCells*4)+".")
            && bytes.fromBase64Encoding(original)
            && bytes.getSize()==4*traceCells*4) {
            auto* data=static_cast<const char*>(bytes.getData());
            for(auto& lane:lanes)for(int cell=0;cell<traceCells;++cell) {
                lane.ink[cell]=ByteOrder::littleEndianShort(data)/65535.f;
                lane.value[cell]=jlimit(-1.f,1.f,(int16_t)ByteOrder::littleEndianShort(data+2)/32767.f);
                data+=4;
            }
            painted=true;
        }
        for(int i=0;i<4;++i) {
            const auto suffix=std::to_string(i+1);
            offsets[i]=&parameter("traceHead"+suffix);
            brushes[i]=&parameter("traceDraw"+suffix);
            thickness[i]=&parameter("traceThick"+suffix);
            stepped[i]=&parameter("traceStepped"+suffix);
            unipolar[i]=&parameter("traceUnipolar"+suffix);
            quantize[i]=&parameter("traceQuantize"+suffix);
        }
    }

    ModuleFrame frame(const ModuleInput& input) override {
        ModuleFrame result;
        if(input.hit(1)) reset();
        if(input.hit(0)) {
            if(clockAge>0.02*sampleRate && clockAge<30.*sampleRate) clockPeriod=clockAge;
            clockAge=0.;
        }
        ++clockAge;
        const bool running=input.patched(2)?input.high(2):run!=0;
        const bool backwards=(reverse!=0)!=input.high(3);
        const double beat= input.patched(0) && clockPeriod>0.?clockPeriod:60.*sampleRate/jlimit(10.,960.,input.bpm);
        const auto prev=phase;
        if(input.hit(5) && running && !backwards && speed>0.) {
            // Keep a looping drawing in phase with the bar whenever it is close
            // to a measure boundary. Longer drawings can cover several bars.
            const auto beats=jmax(1.,std::round(length));
            const auto bars=jmax(1.,std::round(beats/4.));
            const auto grid=std::round(phase*bars)/bars;
            if(std::abs(grid-phase)<.1/bars)phase=wrap(grid);
        }
        const double delta=running?speed*(backwards?-1.:1.)/(length*beat):0.;
        const auto unwrapped=phase+delta;
        phase=wrap(unwrapped);
        if(unwrapped>=1. || unwrapped<0.) result.hits|=1;
        const int at=(int)(phase*traceCells);
        const int before=(int)(prev*traceCells);
        if((sample++&15)==0) smooth=slew==0?1.f:(float)(1.-std::exp(-1000./(slew*sampleRate)));
        for(int i=0;i<4;++i) {
            auto& lane=lanes[(size_t)i];
            const double offset=wrap(phase+*offsets[i]+(i-1.5)*spread*.24);
            if(delta>0. && (at!=before || input.hit(4)) && !input.hit(5)) {
                int cell=at==before?at:(before+1)%traceCells;
                for(int j=0;j<traceCells;++j) {
                    lane.ink[cell]*=(float)(1.-leak);
                    if(input.high(4) || input.hit(4) || (!input.patched(4) && recordModulation[i])) {
                        put(lane,cell,(float)*brushes[i],(float)*thickness[i]);
                    }
                    if(cell==at)break;
                    cell=(cell+1)%traceCells;
                }
            }
            const auto base=read(lane,phase,i);
            const auto shifted=read(lane,offset,i);
            lane.smoothBase+=smooth*(base-lane.smoothBase);
            lane.smoothShift+=smooth*(shifted-lane.smoothShift);
            const auto next=read(lane,wrap(offset+(delta<0.?-1.:1.)/traceCells),i);
            const int direction=next>shifted+.00035f?1:next<shifted-.00035f?-1:0;
            if(lane.direction!=direction && delta!=0. && lane.initialized) result.hits|=uint16_t(2u<<i);
            lane.direction=direction;lane.initialized=true;
            result.values[i]=lane.smoothBase;
            result.values[i+4]=lane.smoothShift;
            result.values[i+8]=readInk(lane,offset);
        }
        for(int i=0;i<5;++i) {
            if(result.hits&(1u<<i)) pulse[i]=jmax(1,(int)(.006*sampleRate));
            if(pulse[i]>0) {result.gates|=uint16_t(1u<<i);--pulse[i];}
        }
        return result;
    }

    bool draw(int laneIndex,Point<float> from,Point<float> to,float pressure) override {
        if(laneIndex<0 || laneIndex>=4) return false;
        auto& lane=lanes[(size_t)laneIndex];
        if(pressure<-1) {lane.ink.fill(0);lane.value.fill(0);painted=true;return true;}
        const int a=jlimit(0,traceCells-1,(int)(from.x*traceCells));
        const int b=jlimit(0,traceCells-1,(int)(to.x*traceCells));
        const int count=std::abs(b-a);
        const int direction=b>=a?1:-1;
        for(int i=0;i<=count;++i) {
            const auto value=jmap(count?i/(float)count:1.f,from.y,to.y);
            const int cell=a+i*direction;
            if(pressure<0) lane.ink[cell]=0.f;
            else put(lane,cell,jlimit(-1.f,1.f,value),pressure);
        }
        painted=true;
        return true;
    }

    ModuleReading reading() const override {
        ModuleReading view;
        view.position=(float)phase;
        view.mode=(run!=0?1:0)|(reverse!=0?2:0);
        for(int laneIndex=0;laneIndex<4;++laneIndex) {
            const auto& lane=lanes[(size_t)laneIndex];
            for(int i=0;i<traceDisplay;++i) {
                const int cell=i*(traceCells/traceDisplay);
                view.data[view.count++]=lane.value[cell];
                view.data[view.count++]=lane.ink[cell];
            }
        }
        for(int i=0;i<4;++i) view.data[view.count++]=(float)wrap(phase+*offsets[i]+(i-1.5)*spread*.24);
        return view;
    }

    bool bipolar(int port) const override { return port>=0 && port<8 && *unipolar[(size_t)(port%4)]==0; }

    void strike(int port,float) override {if(port==1)reset();}

    void connectParameter(std::string_view key) override {
        constexpr std::string_view prefix="traceDraw";
        if(key.size()==prefix.size()+1 && key.substr(0,prefix.size())==prefix && key.back()>='1' && key.back()<='4')
            recordModulation[(size_t)(key.back()-'1')]=true;
    }

    void save(var& node) const override {
        if(!painted) return;
        MemoryBlock bytes(4*traceCells*4);
        auto* data=static_cast<char*>(bytes.getData());
        for(const auto& lane:lanes) for(int i=0;i<traceCells;++i) {
            const auto inkData=(uint16_t)std::lround(jlimit(0.f,1.f,lane.ink[i])*65535.f);
            const auto valueData=(uint16_t)(int16_t)std::lround(jlimit(-1.f,1.f,lane.value[i])*32767.f);
            data[0]=(char)inkData;data[1]=(char)(inkData>>8);
            data[2]=(char)valueData;data[3]=(char)(valueData>>8);
            data+=4;
        }
        node.getDynamicObject()->setProperty("tracePaper",bytes.toBase64Encoding());
    }

    void commitContent(var& node) override {
        save(node);
        original=node["tracePaper"].toString();
    }

    void inherit(PatchModule& previous) override {
        const auto& old=static_cast<Trace&>(previous);
        if(original==old.original) {lanes=old.lanes;painted=old.painted;}
        phase=old.phase;clockAge=old.clockAge;clockPeriod=old.clockPeriod;pulse=old.pulse;
    }

    void reset() override {
        phase=clockAge=clockPeriod=0.;pulse.fill(0);
        for(auto& lane:lanes) {lane.initialized=false;lane.smoothBase=lane.smoothShift=0;}
    }

private:
    struct Lane {
        std::array<float,traceCells> value{},ink{};
        float smoothBase=0,smoothShift=0;
        int direction=0;
        bool initialized=false;
    };
    float read(const Lane& lane,double position,int index) const {
        const double cell=position*traceCells;
        const int i=jmin((int)cell,traceCells-1),next=(i+1)%traceCells;
        const float blend=*stepped[index]?0.f:(float)(cell-i);
        auto value=jmap(blend,lane.value[i]*jmin(1.f,lane.ink[i]*4.f),
                             lane.value[next]*jmin(1.f,lane.ink[next]*4.f));
        if(*unipolar[index])value=.5f+.5f*value;
        if(const auto steps=(float)*quantize[index];steps>0.f) value=std::round(value*steps)/steps;
        return value;
    }

    static float readInk(const Lane& lane,double position) {
        const double cell=position*traceCells;
        const int i=jmin((int)cell,traceCells-1);
        return jmap((float)(cell-i),lane.ink[i],lane.ink[(i+1)%traceCells]);
    }

    void put(Lane& lane,int cell,float value,float pressure) {
        const float weight=(float)ink*jlimit(0.f,1.f,pressure);
        if(weight==0.f) return;
        lane.value[cell]=lane.ink[cell]<.001f?value:jmap(weight,lane.value[cell],value);
        lane.ink[cell]=jmin(1.f,lane.ink[cell]+weight*(1.f-lane.ink[cell]*.72f));
        painted=true;
    }

    const double& speed=parameter("traceSpeed");
    const double& length=parameter("traceLength");
    const double& slew=parameter("traceSlew");
    const double& ink=parameter("traceInk");
    const double& leak=parameter("traceLeak");
    const double& spread=parameter("traceSpread");
    const double& run=parameter("traceRun");
    const double& reverse=parameter("traceReverse");
    std::array<const double*,4> offsets{},brushes{},thickness{},stepped{},unipolar{},quantize{};
    std::array<Lane,4> lanes{};
    std::array<bool,4> recordModulation{};
    std::array<int,5> pulse{};
    String original;
    double phase=0,clockAge=0,clockPeriod=0;
    float smooth=1;
    uint32_t sample=0;
    bool painted=false;
};

class Wake final : public PatchModule {
public:
    Wake(double sampleRate,const var& node) : PatchModule(PatchModuleKind::wake,sampleRate,node) {
        for(int i=0;i<4;++i) {
            const auto suffix=std::to_string(i+1);
            styles[i]=&parameter("wakeStyle"+suffix);
            enabled[i]=&parameter("wakeEnable"+suffix);
            division[i]=&parameter("wakeDivision"+suffix);
        }
        reset();
    }

    ModuleFrame frame(const ModuleInput& input) override {
        const int sizes[]={32,48,64,96};
        if(input.hit(1) || size!=sizes[(int)gridSize] || topology!=(int)shape || initialSeed!=(uint32_t)seed) reset();
        for(int i=0;i<4;++i) if(input.hit(i+2)) cycles[i].turn=true;
        auto framesPerStep=sampleRate/rate;
        if(input.patched(0)) {
            ++clockAge;
            if(input.hit(0)) {
                if(clockAge>sampleRate*.001 && clockAge<sampleRate*20.) clockPeriod=clockAge;
                clockAge=0;
            }
            if(clockPeriod>0.) framesPerStep=clockPeriod;
        } else {
            clock+=1./framesPerStep;
        }
        ModuleFrame result;
        if(input.hit(0) || (!input.patched(0) && clock>=1.)) {
            clock=wrap(clock);
            result.hits=move(framesPerStep);
        }
        for(int i=0;i<4;++i) {
            auto& cycle=cycles[i];
            result.values[i]=cycle.note/127.f;
            result.values[i+4]=jmin(1.f,cycle.score/100.f);
            if(cycle.gate>0) {--cycle.gate;result.gates|=uint16_t(1u<<i);}
            if(cycle.crash>0) {--cycle.crash;result.gates|=uint16_t(16u<<i);}
        }
        return result;
    }

    void strike(int port,float) override {
        if(port==1) reset();
        else if(port>=2 && port<6) cycles[(size_t)(port-2)].turn=true;
    }

    void reset() override {
        const int sizes[]={32,48,64,96};
        size=sizes[(int)gridSize];topology=(int)shape;
        initialSeed=random=(uint32_t)seed;
        grid.fill(0);cycles={};steps=0;clock=1.;clockAge=clockPeriod=0.;
        for(int i=0;i<4;++i) if(*enabled[i]!=0) spawn(i);
    }

    void inherit(PatchModule& previous) override {
        const auto& old=static_cast<Wake&>(previous);
        midiNotes=old.midiNotes;
        if(size==old.size && topology==old.topology && initialSeed==old.initialSeed) {
            grid=old.grid;cycles=old.cycles;steps=old.steps;random=old.random;
            clock=old.clock;clockAge=old.clockAge;clockPeriod=old.clockPeriod;
        }
    }

    void writeMidi(const ModuleFrame& frame,MidiBuffer& events,int sample,bool restart) override {
        for(int i=0;i<4;++i) {
            auto& note=midiNotes[i];
            const auto bit=1u<<i;
            const bool gate=(frame.gates&bit)!=0;
            if(note>=0 && (restart || !gate || (frame.hits&bit))) {
                events.addEvent(MidiMessage::noteOff(i+1,note),sample);
                note=-1;
            }
            if(gate && note<0) {
                note=cycles[i].note;
                events.addEvent(MidiMessage::noteOn(i+1,note,(uint8_t)100),sample);
            }
        }
    }

    ModuleReading reading() const override {
        constexpr int dimension=24;
        ModuleReading view;
        view.mode=topology;
        view.level=(float)size;
        view.count=dimension*dimension;
        for(int y=0;y<size;++y)for(int x=0;x<size;++x) {
            auto& cell=view.data[(size_t)((y*dimension/size)*dimension+x*dimension/size)];
            const int owner=grid[(size_t)(y*size+x)];
            if(owner!=0)cell=(float)owner;
        }
        for(const auto& cycle:cycles) {
            view.data[view.count++]=cycle.alive?(cycle.cell%size+.5f)/size:-1.f;
            view.data[view.count++]=cycle.alive?(cycle.cell/size+.5f)/size:-1.f;
            view.data[view.count++]=(float)cycle.score;
        }
        return view;
    }

private:
    struct Cycle {
        std::array<int,512> trail{};
        int head=0,count=0,cell=0,direction=0,score=0,sinceTurn=0,wait=0,gate=0,crash=0,note=48;
        bool alive=false,turn=false;
    };
    struct Candidate {int cell=-1,direction=0;};

    unsigned roll() {
        random^=random<<13;random^=random>>17;random^=random<<5;
        return random;
    }

    int neighbor(int cell,int dir) const {
        int x=cell%size,y=cell/size;
        constexpr int square[][2]={{1,0},{0,1},{-1,0},{0,-1}};
        constexpr int hex[][2]={{1,0},{0,1},{-1,1},{-1,0},{0,-1},{1,-1}};
        if(topology==2) {
            if(dir==2)y+=((x+y)&1)?1:-1;
            else x+=dir==0?1:-1;
        } else {
            const auto* direction=topology==0?square[dir]:hex[dir];
            x+=direction[0];y+=direction[1];
        }
        if(edges!=0) {x=(x+size)%size;y=(y+size)%size;}
        return x>=0 && x<size && y>=0 && y<size?y*size+x:-1;
    }

    int choices() const {return topology==0?4:topology==1?6:3;}
    bool empty(int cell) const {return cell>=0 && grid[(size_t)cell]==0;}

    int room(int start) const {
        constexpr int budget=40;
        if(!empty(start)) return 0;
        std::array<int,budget> queue{};
        queue[0]=start;
        int count=1;
        for(int head=0;head<count && count<budget;++head) {
            for(int dir=0;dir<choices() && count<budget;++dir) {
                const auto next=neighbor(queue[head],dir);
                if(empty(next) && std::find(queue.begin(),queue.begin()+count,next)==queue.begin()+count)
                    queue[count++]=next;
            }
        }
        return count;
    }

    int distance(int a,int b) const {
        auto dx=std::abs(a%size-b%size),dy=std::abs(a/size-b/size);
        if(edges!=0) {dx=jmin(dx,size-dx);dy=jmin(dy,size-dy);}
        return dx+dy;
    }

    int proximity(int i,int cell) const {
        int best=size*2;
        for(int j=0;j<4;++j) if(j!=i && cycles[j].alive) best=jmin(best,distance(cell,cycles[j].cell));
        return best;
    }

    void mark(int i,int cell) {
        auto& cycle=cycles[i];
        while(cycle.count>=jlimit(1,512,(int)trailLength)) {
            const auto old=cycle.trail[(size_t)((cycle.head-cycle.count+512)%512)];
            if(grid[(size_t)old]==i+1) grid[(size_t)old]=0;
            --cycle.count;
        }
        cycle.trail[cycle.head]=cell;
        cycle.head=(cycle.head+1)%512;
        ++cycle.count;
        grid[(size_t)cell]=(uint8_t)(i+1);
        cycle.cell=cell;
    }

    void spawn(int i) {
        const int x=(i%2==0?1:3)*size/4;
        const int y=(i<2?1:3)*size/4;
        const int fallback=(int)(roll()%(unsigned)(size*size));
        const int home=y*size+x;
        int cell=home;
        for(int j=0;!empty(cell) && j<size*size;++j) cell=(fallback+j)%(size*size);
        if(!empty(cell)) return;
        auto& cycle=cycles[i];
        cycle.alive=true;cycle.turn=false;cycle.sinceTurn=0;
        cycle.direction=(i%2==0?0:choices()/2);
        cycle.note=(int)root;
        mark(i,cell);
    }

    void clear(int i) {
        auto& cycle=cycles[i];
        while(cycle.count>0) {
            const auto cell=cycle.trail[(size_t)((cycle.head-cycle.count+512)%512)];
            if(grid[(size_t)cell]==i+1) grid[(size_t)cell]=0;
            --cycle.count;
        }
        cycle.alive=false;cycle.gate=0;
    }

    Candidate choose(int i) {
        auto& cycle=cycles[i];
        const auto style=(int)*styles[i];
        const int directions=choices();
        const auto straight=neighbor(cycle.cell,cycle.direction);
        const bool requested=std::exchange(cycle.turn,false);
        if(!requested && (style==0 || style==7) && (topology!=2 || empty(straight)))
            return {straight,cycle.direction};
        Candidate best{straight,cycle.direction};
        float bestRank=-1.e6f;
        for(int dir=0;dir<directions;++dir) {
            const int cell=neighbor(cycle.cell,dir);
            if(!empty(cell))continue;
            const bool turn=dir!=cycle.direction;
            const int air=room(cell);
            float rank=(!turn?.6f:0.f)+(float)(roll()%256)*.001f;
            switch(style) {
                case 0: case 1: case 7: rank+=air;break;
                case 2: rank-=proximity(i,cell)*.75f;rank+=air*.14f;break;
                case 3: rank+=(float)(roll()%128);break;
                case 4: rank+=air*.065f;
                        for(int d=0;d<directions;++d) if(!empty(neighbor(cell,d)))rank+=2.f;
                        break;
                case 5: rank+=(turn==(cycle.sinceTurn>=2)?5.f:0.f)+air*.2f;break;
                case 6: rank+=(dir==(cycle.direction+1)%directions && cycle.sinceTurn>=3?8.f:0.f)+air*.12f;break;
            }
            if(requested && turn)rank+=150.f;
            if(rank>bestRank){bestRank=rank;best={cell,dir};}
        }
        return best;
    }

    int noteFor(int i,bool turn) const {
        const auto& cycle=cycles[i];
        const int octaves=(int)range;
        int degree=0;
        switch((int)notes) {
            case 0: degree=cycle.direction*2+i;break;
            case 1: degree=cycle.score;break;
            case 2: degree=(int)(steps%512);break;
            case 3: degree=cycle.cell%size;break;
            case 4: degree=cycle.cell/size;break;
            case 5: degree=room(neighbor(cycle.cell,cycle.direction));break;
            case 6: degree=size*2-proximity(i,cycle.cell);break;
        }
        int degrees=1;
        while(scaleSemitones((int)scale,degrees)<octaves*12)++degrees;
        return jlimit(0,127,(int)root+scaleSemitones((int)scale,(degree+(turn && notes==1?1:0))%degrees));
    }

    uint16_t move(double framesPerStep) {
        ++steps;
        std::array<Candidate,4> destinations;
        std::array<bool,4> moving{},crashed{};
        for(int i=0;i<4;++i) {
            auto& cycle=cycles[i];
            if(*enabled[i]==0) {if(cycle.alive)clear(i);continue;}
            if(!cycle.alive) {
                if(cycle.wait>0) --cycle.wait;
                else spawn(i);
                continue;
            }
            if(steps%(unsigned)*division[i]!=0)continue;
            moving[i]=true;destinations[i]=choose(i);
            crashed[i]=!empty(destinations[i].cell);
        }
        for(int i=0;i<4;++i)
            for(int j=i+1;j<4;++j)
                if(moving[i] && moving[j] && destinations[i].cell==destinations[j].cell)
                    crashed[i]=crashed[j]=true;
        uint16_t hits=0;
        for(int i=0;i<4;++i) {
            if(!moving[i])continue;
            auto& cycle=cycles[i];
            const auto destination=destinations[i];
            if(crashed[i]) {
                clear(i);
                cycle.crash=jmax(1,(int)(sampleRate*.012));cycle.wait=(int)respawn;
                if(lifetime==0)cycle.score=0;
                hits|=uint16_t(16u<<i);
                continue;
            }
            const bool turned=cycle.direction!=destination.direction;
            cycle.direction=destination.direction;
            cycle.sinceTurn=turned?0:cycle.sinceTurn+1;
            mark(i,destination.cell);
            cycle.score=jmin(1000000,cycle.score+1);
            if(notes!=0 || turned || cycle.score==1) {
                cycle.note=noteFor(i,turned);
                cycle.gate=jmax(1,(int)(framesPerStep*gateLength**division[i]));
                hits|=uint16_t(1u<<i);
            }
        }
        return hits;
    }

    const double& rate=parameter("wakeRate");
    const double& trailLength=parameter("wakeTrail");
    const double& range=parameter("wakeRange");
    const double& root=parameter("wakeRoot");
    const double& scale=parameter("wakeScale");
    const double& notes=parameter("wakeNotes");
    const double& shape=parameter("wakeShape");
    const double& gridSize=parameter("wakeGridSize");
    const double& edges=parameter("wakeWrap");
    const double& gateLength=parameter("wakeGateLength");
    const double& respawn=parameter("wakeRespawn");
    const double& seed=parameter("wakeSeed");
    const double& lifetime=parameter("wakeLifetime");
    std::array<const double*,4> styles{},enabled{},division{};
    std::array<uint8_t,96*96> grid{};
    std::array<Cycle,4> cycles{};
    std::array<int,4> midiNotes{-1,-1,-1,-1};
    int size=64,topology=0;
    uint32_t initialSeed=7,random=7,steps=0;
    double clock=1,clockAge=0,clockPeriod=0;
};
}

std::unique_ptr<PatchModule> makeControlSequencer(PatchModuleKind kind,double rate,const var& node) {
    if(kind==PatchModuleKind::trace) return std::make_unique<Trace>(rate,node);
    return std::make_unique<Wake>(rate,node);
}
}
