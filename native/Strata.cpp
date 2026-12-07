#include "PatchModules.h"
#include "Chain.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>
#include <cstring>

namespace vstools {
namespace {
using namespace juce;

constexpr int tableSize=512,maxFrames=1024;
constexpr int maxWaveBytes=16*1024*1024;
constexpr double tau=MathConstants<double>::twoPi;
constexpr std::array<int,8> mipSizes{512,256,128,64,32,16,8,4};
constexpr int entriesPerFrame=1020;

double wrapPhase(double phase) {return phase-std::floor(phase);}

struct Grid {
    int columns=1,rows=1,layers=1;
    int frames() const {return columns*rows*layers;}
};

struct Table {
    explicit Table(Grid dimensions) : grid(dimensions),samples((size_t)dimensions.frames()*entriesPerFrame) {}
    Grid grid;
    std::vector<float> samples;
};

void prepareFrame(const float* pcm,float* dest,dsp::FFT& fft) {
    std::array<float,tableSize*2> full{},cut{};
    std::copy_n(pcm,tableSize,full.begin());
    fft.performRealOnlyForwardTransform(full.data(),true);
    int offset=0;
    for(const auto n:mipSizes) {
        cut.fill(0);
        const auto bins=n/2;
        for(int bin=1;bin<bins;++bin) {
            const float rolloff=jlimit(0.f,1.f,(bins-(float)bin)/jmax(1.f,bins*.12f));
            cut[2*bin]=full[2*bin]*rolloff;
            cut[2*bin+1]=full[2*bin+1]*rolloff;
        }
        fft.performRealOnlyInverseTransform(cut.data());
        for(int i=0;i<n;++i)dest[offset+i]=cut[i*tableSize/n];
        offset+=n;
    }
}

const std::array<std::shared_ptr<const Table>,3>& factoryTables() {
    static const auto factory=[] {
        std::array<std::shared_ptr<const Table>,3> result;
        dsp::FFT fft(9);
        for(int preset=0;preset<(int)result.size();++preset) {
            const Grid grid=preset==0?Grid{4,3,1}:preset==1?Grid{5,3,2}:Grid{5,5,4};
            auto table=std::make_shared<Table>(grid);
            for(int k=0;k<grid.frames();++k) {
                const double a=(double)(k%grid.columns)/(grid.columns-1);
                const double b=(double)(k/grid.columns%grid.rows)/(grid.rows-1);
                const double z=(double)(k/(grid.columns*grid.rows))/jmax(1,grid.layers-1);
                std::array<float,tableSize> frame{};
                for(int partial=1;partial<=56;++partial) {
                    double gain=1.,phase=0.;
                    if(preset==0) {
                        const double duty=.5-.38*b;
                        gain=partial==1?1.:a*(.25+.75*b)/partial*std::cos(partial*(.5-duty)*tau*.5);
                        if(partial%2==0)gain*=b;
                    } else if(preset==1) {
                        gain=partial==1?.7:std::exp(-std::pow((partial-(1.+a*19.))/(1.4+b*12.),2.))*.43/std::sqrt(partial);
                        phase=(partial%3)*z;
                    } else {
                        const auto formant=1.7+a*19.;
                        gain=(partial==1?.63:0.)+.33*std::exp(-std::pow((partial-formant)/(1.7+z*7.),2.))/std::sqrt(partial);
                        gain+=.4*b*std::exp(-std::pow((partial-2.1*formant)/(2.+z*13.),2.))/std::sqrt(partial);
                        phase=std::sin(partial*1.83)*z*2.6;
                        if(partial%2==0)gain*=.25+.75*b;
                    }
                    for(int i=0;i<tableSize;++i)frame[i]+=(float)(gain*std::sin(tau*partial*i/tableSize+phase));
                }
                const auto extreme=std::max_element(frame.begin(),frame.end(),[](float x,float y) {return std::abs(x)<std::abs(y);});
                const auto amplitude=jmax(.001f,std::abs(*extreme));
                for(auto& v:frame)v*=.9f/amplitude;
                prepareFrame(frame.data(),table->samples.data()+(size_t)k*entriesPerFrame,fft);
            }
            result[(size_t)preset]=std::move(table);
        }
        return result;
    }();
    return factory;
}

std::shared_ptr<const Table> readTable(const var& asset) {
    if(!asset.isObject())return {};
    const Grid grid{(int)asset["columns"],(int)asset["rows"],(int)asset["layers"]};
    if(jmin(grid.columns,grid.rows,grid.layers)<1 || jmax(grid.columns,grid.rows,grid.layers)>16
       || grid.frames()>maxFrames)return {};
    const auto encoded=asset["pcm"].toString();
    if(encoded.length()>maxFrames*tableSize*3)return {};
    MemoryOutputStream pcm;
    if(!Base64::convertFromBase64(pcm,encoded) || pcm.getDataSize()!=(size_t)grid.frames()*tableSize*2)
        return {};
    auto table=std::make_shared<Table>(grid);
    const auto* samples=static_cast<const char*>(pcm.getData());
    dsp::FFT fft(9);
    std::array<float,tableSize> frame{};
    for(int i=0;i<grid.frames();++i) {
        for(auto& v:frame) {v=(int16_t)ByteOrder::littleEndianShort(samples)/32768.f;samples+=2;}
        prepareFrame(frame.data(),table->samples.data()+(size_t)i*entriesPerFrame,fft);
    }
    return table;
}

struct WaveInfo {
    Grid grid;
    int frameSize=0, hint=0;
    StringArray names;
};

WaveInfo waveInfo(const MemoryBlock& bytes,int64 samples) {
    WaveInfo info;
    const auto size=bytes.getSize();
    const auto* raw=bytes.begin();
    for(size_t i=12;i+8<=size;) {
        const auto chunk=ByteOrder::littleEndianInt(raw+i+4);
        const auto offset=i+8;
        if(chunk>size-offset)break;
        const auto* body=raw+offset;
        if(std::memcmp(raw+i,"wt3d",4)==0 && chunk>=28 && info.frameSize==0) {
            const auto version=ByteOrder::littleEndianInt(body);
            const auto n=ByteOrder::littleEndianInt(body+4);
            const auto columns=ByteOrder::littleEndianInt(body+8);
            const auto rows=ByteOrder::littleEndianInt(body+12);
            const auto layers=ByteOrder::littleEndianInt(body+16);
            if(version>=1 && n>=32 && n<=8192 && jmin(columns,rows,layers)>=1 && jmax(columns,rows,layers)<=16
                && 1LL*columns*rows*layers<=maxFrames && (int64)n*columns*rows*layers==samples) {
                info.frameSize=(int)n;info.grid={(int)columns,(int)rows,(int)layers};
                const auto textBytes=jmin(ByteOrder::littleEndianInt(body+24),chunk-28);
                size_t start=0;
                const auto* names=body+28;
                for(size_t p=0;p<=textBytes && info.names.size()<(int)layers;++p) {
                    if(p<textBytes && names[p]!=0)continue;
                    if(p>start)info.names.add(String::fromUTF8((const char*)names+start,(int)jmin(p-start,(size_t)96)));
                    start=p+1;
                }
            }
        } else if(!info.hint && std::memcmp(raw+i,"srge",4)==0 && chunk>=8) {
            const auto n=ByteOrder::littleEndianInt(body+4);
            if(n>=32 && n<=8192)info.hint=(int)n;
        } else if(!info.hint && std::memcmp(raw+i,"clm ",4)==0 && chunk>=8) {
            const auto hint=String::fromUTF8((const char*)body,(int)jmin(chunk,512u)).fromFirstOccurrenceOf("<!>",false,false).getIntValue();
            if(hint>=32 && hint<=8192)info.hint=hint;
        }
        i=offset+(size_t)chunk+(chunk&1u);
    }
    return info;
}

struct Coordinate {
    double x=0,y=0,z=0;
    Coordinate mix(Coordinate to,double amount) const {
        return {jmap(amount,x,to.x),jmap(amount,y,to.y),jmap(amount,z,to.z)};
    }
    bool operator==(const Coordinate& other) const {
        return x==other.x && y==other.y && z==other.z;
    }
};

struct SamplerPosition {
    std::array<int,8> offsets{};
    std::array<float,8> weights{};

    SamplerPosition(const Grid& grid,Coordinate coordinate,const std::array<bool,3>& wraps) {
        struct Span {int first,second;float fraction;};
        auto span=[](double v,int size,bool wrap) {
            const auto at=wrap?wrapPhase(v)*size:jlimit(0.,1.,v)*(size-1);
            const auto start=jmin(size-1,(int)at);
            return Span{start,wrap?(start+1)%size:jmin(size-1,start+1),(float)(at-start)};
        };
        const auto x=span(coordinate.x,grid.columns,wraps[0]);
        const auto y=span(coordinate.y,grid.rows,wraps[1]);
        const auto z=span(coordinate.z,grid.layers,wraps[2]);
        for(int i=0;i<8;++i) {
            const int column=i&1?x.second:x.first,row=i&2?y.second:y.first,layer=i&4?z.second:z.first;
            offsets[i]=(column+grid.columns*(row+grid.rows*layer))*entriesPerFrame;
            weights[i]=(i&1?x.fraction:1.f-x.fraction)*(i&2?y.fraction:1.f-y.fraction)*(i&4?z.fraction:1.f-z.fraction);
        }
    }

    float read(const Table& table,double phase,int mip) const {
        const int size=mipSizes[(size_t)mip];
        const auto index=wrapPhase(phase)*size;
        const int a=jmin(size-1,(int)index),b=(a+1)%size;
        const auto fraction=(float)(index-a);
        const auto offset=entriesPerFrame-2*size+4;
        float out=0;
        for(int i=0;i<8;++i) {
            const auto* frame=table.samples.data()+offsets[i]+offset;
            out+=weights[i]*jmap(fraction,frame[a],frame[b]);
        }
        return out;
    }
};

class Strata final : public PatchModule {
public:
    Strata(double rate,const var& node,const PatchModule* previous)
        : PatchModule(PatchModuleKind::strata,rate,node),
          wave(node["strataWave"]), factory(factoryTables()), pitchReference(OscillatorPitch(oscillatorPitchReference(node,"strata")).reference) {
        const OscillatorPitch pitch(oscillatorPitchReference(node,"strata"));
        if(!node.hasProperty("pitchOctave"))set("pitchOctave",pitch.octave);
        if(!node.hasProperty("pitchCents"))set("pitchCents",pitch.cents);
        const auto* old=static_cast<const Strata*>(previous);
        const bool tableUnchanged=old && old->wave["pcm"]==wave["pcm"] && old->wave["columns"]==wave["columns"]
            && old->wave["rows"]==wave["rows"] && old->wave["layers"]==wave["layers"];
        custom=tableUnchanged?old->custom:readTable(wave);
        require(wave.isVoid() || custom!=nullptr,"Invalid embedded Strata wavetable.");
        if(const auto* path=node["strataPath"].getArray()) {
            for(const auto& point:*path) {
                if(pathSize==(int)waypoints.size())break;
                if(point.isObject())waypoints[pathSize++]={
                    coordinateValue(point["x"]),coordinateValue(point["y"]),coordinateValue(point["z"])};
            }
        }
        current=from=target={x,y,z};
    }

    ModuleFrame frame(const ModuleInput& input) override {
        ModuleFrame result;
        if(input.hit(1)) {waypoint=-1;progress=1.;}
        if(input.hit(0) || (input.hit(1) && pathSize)) {
            if(clockAge>sampleRate*.002 && clockAge<sampleRate*30.)stepInterval=clockAge;
            clockAge=0;
            if(pathSize) {
                waypoint=(waypoint+1)%pathSize;
                from=current;target=waypoints[waypoint];progress=0.;
                result.hits=1;stepPulse=(int)(sampleRate*.008);
            }
        }
        ++clockAge;
        if(input.hit(2))for(auto& voice:voices) voice.phase=0.;
        const auto& table=selected();
        if((sample++&7)==0) {
            smooth=glide==0?1.:1.-std::exp(-8.*1000./(glide*sampleRate));
            gain=(float)(Decibels::decibelsToGain(volume)*.64);
            semitones=std::exp2((tune+(12.*pitchOctave+pitchCents/100.-pitchReference))/12.);
            levelSteps=std::exp2((int)crush-1);
        }
        if(waypoint>=0 && pathSize) {
            const double period=fixedGlide!=0?jmax(1.,glide*sampleRate*.001):jmax(1.,stepInterval);
            progress=jmin(1.,progress+1./period);
            target=waypoints[waypoint];
            if(gridPath!=0) {
                const auto a=from.mix({target.x,from.y,from.z},jmin(1.,progress*3.));
                const auto b=a.mix({a.x,target.y,a.z},jlimit(0.,1.,progress*3.-1.));
                current=b.mix({b.x,b.y,target.z},jlimit(0.,1.,progress*3.-2.));
            } else {
                current=from.mix(target,progress);
            }
        } else if((sample&7)==1) {
            current=current.mix({x,y,z},smooth);
        }
        Coordinate coord=current;
        switch((int)shuffle) {
            case 1: coord={current.y,current.x,current.z};break;
            case 2: coord={current.z,current.y,current.x};break;
            case 3: coord={current.x,current.z,current.y};break;
            case 4: coord={current.y,current.z,current.x};break;
            case 5: coord={current.z,current.x,current.y};break;
            case 6: coord={1.-current.x,1.-current.y,1.-current.z};break;
        }
        const std::array<bool,3> wraps{wrapX!=0,wrapY!=0,wrapZ!=0};
        const auto sideways=width*.085;
        const SamplerPosition center(table.grid,coord,wraps);
        const SamplerPosition left(table.grid,{coord.x-sideways,coord.y,coord.z},wraps);
        const SamplerPosition right(table.grid,{coord.x+sideways,coord.y,coord.z},wraps);
        float sumLeft=0,sumRight=0,sumCenter=0,weight=0;
        for(size_t i=0;i<voices.size();++i) {
            auto& voice=voices[i];
            const bool droneVoice=i==voices.size()-1;
            const bool high=droneVoice?drone!=0:voice.held || voice.sustained;
            voice.envelope+=((high?1.f:0.f)-voice.envelope)*(high?attack:release);
            if(voice.envelope<.00001f && !high)continue;
            const double freq=(droneVoice?MidiMessage::getMidiNoteInHertz((int)root):
                voice.frequency*channelPitch[voice.channel])*semitones*(1.+fm);
            voice.phase=wrapPhase(voice.phase+jlimit(0.,.43,std::abs(freq)/sampleRate));
            const auto phase=shapePhase(voice.phase);
            const auto harmonicPressure=jmax(1.,std::abs(freq)*readRate*sync*(1.+std::abs(warp)+fold*2.)/(sampleRate*.0017));
            const auto mip=jlimit(0,7,(int)std::ceil(std::log2(harmonicPressure)));
            const float amp=voice.envelope*(droneVoice?1.f:voice.velocity);
            const float core=finish(center.read(table,phase,mip),center.read(table,phase+.25,mip));
            sumCenter+=core*amp;
            if(sideways==0.) {sumLeft+=core*amp;sumRight+=core*amp;}
            else {
                sumLeft+=finish(left.read(table,phase,mip),left.read(table,phase+.25,mip))*amp;
                sumRight+=finish(right.read(table,phase,mip),right.read(table,phase+.25,mip))*amp;
            }
            weight+=amp;
        }
        const auto value=gain/std::sqrt(jmax(1.f,weight));
        result.audio[0]={sumLeft*value,sumRight*value};
        result.audio[1]={sumCenter*value,sumCenter*value};
        result.values[0]=(float)current.x;result.values[1]=(float)current.y;result.values[2]=(float)current.z;
        if(stepPulse>0) {result.gates=1;--stepPulse;}
        currentMip=weight>0.f?1:0;
        return result;
    }

    void midi(const MidiMessageMetadata& event) override {
        if(event.numBytes<3)return;
        const auto status=event.data[0]&0xf0;
        const auto channel=(size_t)(event.data[0]&0xf);
        const auto end=voices.end()-1;
        if(status==0x90 || status==0x80) {
            auto voice=std::find_if(voices.begin(),end,[&](const Voice& v){return v.note==event.data[1] && v.channel==channel;});
            if(status==0x80 || event.data[2]==0) {
                if(voice!=end) {voice->held=false;voice->sustained=pedal[channel];}
                return;
            }
            if(voice==end)voice=std::min_element(voices.begin(),end,[](const Voice& a,const Voice& b) {
                const auto weight=[](const Voice& v) {return v.envelope+(v.held || v.sustained?2.f:0.f);};
                return weight(a)<weight(b);
            });
            *voice={0.,MidiMessage::getMidiNoteInHertz(event.data[1]),0.f,event.data[2]/127.f,event.data[1],channel,true,false};
        } else if(status==0xe0) {
            const auto bend=(event.data[1]+(event.data[2]<<7))-8192;
            channelPitch[channel]=std::exp2(bend/49152.);
        } else if(status==0xb0) {
            const auto control=event.data[1];
            if(control==64) {
                pedal[channel]=event.data[2]>=64;
                if(!pedal[channel])for(auto& voice:voices)if(voice.channel==channel)voice.sustained=false;
            } else if(control==120 || control==123) {
                for(auto& voice:voices)if(voice.channel==channel) {
                    voice.held=voice.sustained=false;
                    if(control==120)voice.envelope=0.f;
                }
            }
        }
    }

    void reset() override {
        voices={};pedal.fill(false);channelPitch.fill(1.);
        waypoint=-1;progress=1.;stepPulse=0;clockAge=0;stepInterval=sampleRate*.5;
    }

    void inherit(PatchModule& previous) override {
        const auto& old=static_cast<Strata&>(previous);
        voices=old.voices;channelPitch=old.channelPitch;pedal=old.pedal;current=old.current;
        if(pathSize==old.pathSize && std::equal(waypoints.begin(),waypoints.begin()+pathSize,old.waypoints.begin())) {
            waypoint=old.waypoint;progress=old.progress;clockAge=old.clockAge;
            stepInterval=old.stepInterval;stepPulse=old.stepPulse;from=old.from;target=old.target;
        }
    }

    double tail() const override {return .35;}
    bool autonomous() const override {return drone!=0;}

    ModuleReading reading() const override {
        ModuleReading result;
        const auto& table=selected();
        result.mode=waypoint;
        result.position=(float)progress;
        result.level=(float)currentMip;
        result.data[result.count++]=(float)current.x;result.data[result.count++]=(float)current.y;result.data[result.count++]=(float)current.z;
        result.data[result.count++]=(float)table.grid.columns;result.data[result.count++]=(float)table.grid.rows;result.data[result.count++]=(float)table.grid.layers;
        const SamplerPosition position(table.grid,current,{wrapX!=0,wrapY!=0,wrapZ!=0});
        for(int i=0;i<96;++i) {
            const auto phase=shapePhase(i/96.);
            result.data[result.count++]=finish(position.read(table,phase,0),position.read(table,phase+.25,0));
        }
        return result;
    }

private:
    struct Voice {
        double phase=0.,frequency=0.;
        float envelope=0,velocity=0;
        int note=-1;
        size_t channel=0;
        bool held=false,sustained=false;
    };

    static double coordinateValue(const var& v) {
        const auto n=(double)v;
        return std::isfinite(n)?jlimit(0.,1.,n):0.;
    }

    const Table& selected() const {return custom?*custom:*factory[(size_t)tableChoice];}

    double shapePhase(double phase) const {
        phase=wrapPhase(phase*sync);
        const double pivot=jlimit(.05,.95,.5+warp*.43);
        phase=phase<pivot?phase*.5/pivot:.5+(phase-pivot)*.5/(1.-pivot);
        return wrapPhase(phase*readRate+start);
    }

    float finish(float v,float quarter) const {
        float out=v+(float)tilt*quarter*.6f;
        if(fold>0.)out=(float)(1.-std::abs(2.-4.*wrapPhase((out*(1.+fold*3.)+1.)*.25)));
        if(crush<16.)out=(float)(std::round(out*levelSteps)/levelSteps);
        return out;
    }

    const var wave;
    const std::array<std::shared_ptr<const Table>,3>& factory;
    std::shared_ptr<const Table> custom;
    const double& x=parameter("strataX");const double& y=parameter("strataY");const double& z=parameter("strataZ");
    const double& warp=parameter("strataWarp");const double& fold=parameter("strataFold");const double& tilt=parameter("strataTilt");
    const double& sync=parameter("strataSync");const double& readRate=parameter("strataReadRate");const double& start=parameter("strataStart");
    const double& crush=parameter("strataCrush");const double& shuffle=parameter("strataShuffle");const double& fm=parameter("strataFM");
    const double& tune=parameter("strataTune");const double& root=parameter("strataRoot");const double& glide=parameter("strataGlide");
    const double pitchReference;
    const double& pitchOctave=parameter("pitchOctave");
    const double& pitchCents=parameter("pitchCents");
    const double& volume=parameter("strataOutputDb");const double& width=parameter("strataWidth");
    const double& tableChoice=parameter("strataTable");const double& drone=parameter("strataDrone");
    const double& fixedGlide=parameter("strataTimedGlide");const double& gridPath=parameter("strataGridPath");
    const double& wrapX=parameter("strataWrapX");const double& wrapY=parameter("strataWrapY");const double& wrapZ=parameter("strataWrapZ");
    const float attack=(float)(1.-std::exp(-1./(.006*sampleRate)));
    const float release=(float)(1.-std::exp(-1./(.055*sampleRate)));
    std::array<Voice,17> voices{};
    std::array<bool,16> pedal{};
    std::array<double,16> channelPitch=[] {std::array<double,16> a;a.fill(1.);return a;}();
    std::array<Coordinate,16> waypoints{};
    Coordinate current,from,target;
    int pathSize=0,waypoint=-1,stepPulse=0,currentMip=0;
    uint32_t sample=0;
    double stepInterval=sampleRate*.5,clockAge=0,progress=1,smooth=1.,semitones=1.,levelSteps=32768.;
    float gain=.4f;
};
}

var importStrataWave(const String& filename,const String& encoded,int frameHint,bool square) {
    require(encoded.isNotEmpty() && encoded.length()<=4*((maxWaveBytes+2)/3),"Choose a WAV file up to 16 MB.");
    MemoryOutputStream bytes;
    require(Base64::convertFromBase64(bytes,encoded) && bytes.getDataSize()<=maxWaveBytes,"Invalid WAV data.");
    const auto raw=bytes.getMemoryBlock();
    require(raw.getSize()>=12 && std::memcmp(raw.getData(),"RIFF",4)==0
        && std::memcmp(raw.begin()+8,"WAVE",4)==0,"Choose a RIFF WAV wavetable.");
    WavAudioFormat format;
    std::unique_ptr<AudioFormatReader> reader(format.createReaderFor(new MemoryInputStream(raw,false),true));
    require(reader!=nullptr && reader->numChannels>0 && reader->numChannels<=2,"Choose a mono or stereo PCM or float WAV wavetable.");
    auto info=waveInfo(raw,reader->lengthInSamples);
    int frames;
    if(info.frameSize) {
        frames=info.grid.frames();
    } else {
        const int size=frameHint>0?frameHint:info.hint>0?info.hint:2048;
        require(size>=32 && size<=8192,"Wave frame size must be between 32 and 8192 samples.");
        require(reader->lengthInSamples>0 && reader->lengthInSamples%size==0,"WAV length does not match a whole number of frames.");
        const auto count=reader->lengthInSamples/size;
        require(count<=256,"Wavetables with more than 256 frames require a wt3d grid.");
        frames=(int)count;
        const int side=(int)std::sqrt(frames);
        const int columns=square && side*side==frames?side:jmin(16,frames);
        info.frameSize=size;
        info.grid={columns,(frames+columns-1)/columns,1};
    }
    AudioBuffer<float> buffer((int)reader->numChannels,info.frameSize);
    MemoryOutputStream pcm;
    for(int i=0;i<frames;++i) {
        require(reader->read(&buffer,0,info.frameSize,(int64)i*info.frameSize,true,true),"WAV samples could not be read.");
        for(int at=0;at<tableSize;++at) {
            // A wrapped windowed-sinc kernel preserves the period at frame boundaries.
            const double index=(double)at*info.frameSize/tableSize;
            const double cutoff=jmin(1.,(double)tableSize/info.frameSize)*.96;
            const auto base=(int)std::floor(index);
            double sum=0.,weight=0.;
            for(int tap=-24;tap<=24;++tap) {
                const auto error=base+tap-index;
                const auto angle=MathConstants<double>::pi*error*cutoff;
                const auto response=(std::abs(angle)<1.e-8?1.:std::sin(angle)/angle)*(.5+.5*std::cos(error*MathConstants<double>::pi/25.));
                const int source=(base+info.frameSize+tap)%info.frameSize;
                auto v=buffer.getSample(0,source);
                if(reader->numChannels==2)v=.5f*(v+buffer.getSample(1,source));
                sum+=(std::isfinite(v)?v:0.f)*response;weight+=response;
            }
            pcm.writeShort((short)std::lround(jlimit(-1.,1.,sum/jmax(1.e-5,weight))*32767.));
        }
    }
    for(int i=frames;i<info.grid.frames();++i) {
        const auto* prior=static_cast<const char*>(pcm.getData())+(size_t)(i-1)*tableSize*2;
        std::array<char,tableSize*2> copy{};
        std::copy_n(prior,copy.size(),copy.data());pcm.write(copy.data(),copy.size());
    }
    const auto name=File::createFileWithoutCheckingPath(filename).getFileNameWithoutExtension().substring(0,112);
    Array<var> names;
    for(const auto& label:info.names)names.add(label);
    return object({{"name",name},{"columns",info.grid.columns},{"rows",info.grid.rows},{"layers",info.grid.layers},
        {"frameSize",info.frameSize},{"names",names},{"pcm",Base64::toBase64(pcm.getData(),pcm.getDataSize())}});
}

std::unique_ptr<PatchModule> makeStrata(double rate,const var& node,const PatchModule* previous) {
    return std::make_unique<Strata>(rate,node,previous);
}
}
