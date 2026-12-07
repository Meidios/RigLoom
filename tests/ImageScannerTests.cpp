#include "Chain.h"

#include <iostream>

std::unique_ptr<juce::AudioPluginInstance> loadBouncePlugin(const juce::File&,const juce::String&,bool instrument);

namespace {
using namespace vstools;

String encode(const Image& image,bool jpeg=false) {
    MemoryOutputStream bytes;
    const bool written=jpeg?JPEGImageFormat().writeImageToStream(image,bytes):PNGImageFormat().writeImageToStream(image,bytes);
    require(written,"Write the synthetic image.");
    return Base64::toBase64(bytes.getData(),bytes.getDataSize());
}

Image stripes() {
    Image image(Image::RGB,256,16,true);
    Image::BitmapData pixels(image,Image::BitmapData::writeOnly);
    for(int y=0;y<image.getHeight();++y)for(int x=0;x<image.getWidth();++x){
        const double phase=(x+.5)/image.getWidth();
        const float level=(float)(.5+.48*std::sin(MathConstants<double>::twoPi*phase));
        pixels.setPixelColour(x,y,Colour::fromFloatRGBA(level,level,level,1.f));
    }
    return image;
}

var definition(const var& image) {
    return object({{"id","image"},{"kind","imageScanner"},{"image",image},{"imageStep",4},
        {"imageRateX",110.},{"imageRateY",0.},{"imageColorMix",0.}});
}

var graph(const var& image,bool routed) {
    auto result=object({{"positions",object({})},{"controls",Array<var>{}},
        {"mods",Array<var>{definition(image)}},{"links",Array<var>{object({{"from","image"},{"to","OUT"}})}}});
    if(routed){
        result["mods"].getArray()->add(object({{"id","filter"},{"kind","filter"},{"cutoffHz",135.}}));
        *result["links"].getArray()=Array<var>{
            object({{"from","image"},{"to","filter"}}),object({{"from","filter"},{"to","OUT"}})};
        result.getDynamicObject()->setProperty("modRoutes",Array<var>{object({{"from","image"},{"to","filter"},{"key","cutoffHz"},{"depth",.37}})});
    }
    return result;
}

AudioBuffer<float> render(int total,int block,const std::function<void(AudioBuffer<float>&)>& process) {
    AudioBuffer<float> output(2,total);
    for(int i=0;i<total;i+=block){
        const int n=jmin(block,total-i);
        AudioBuffer<float> part(2,n);
        part.clear();process(part);
        for(int ch=0;ch<2;++ch)output.copyFrom(ch,i,part,ch,0,n);
    }
    return output;
}

double difference(const AudioBuffer<float>& a,const AudioBuffer<float>& b) {
    double error=0;
    for(int ch=0;ch<2;++ch)for(int i=0;i<a.getNumSamples();++i)
        error=jmax(error,std::abs((double)a.getSample(ch,i)-b.getSample(ch,i)));
    return error;
}

void verifyImageSignals() {
    using S=ImageScanner;
    const std::array<double,5> midpoint{.6,.32,2./3.,.7,.4};
    for(int mode=S::add;mode<=S::difference;++mode){
        const auto algorithm=(S::Blend)mode;
        require(S::blend(algorithm,.8,.4,0.)==.4 && S::blend(algorithm,.8,.4,1.)==.8,"Mix endpoints pass exactly one source.");
        require(std::abs(S::blend(algorithm,.8,.4,.5)-midpoint[mode])<1.e-12,"The midpoint applies the full blend algorithm.");
        for(int c=0;c<=20;++c)for(int l=0;l<=20;++l)for(int p=0;p<=20;++p){
            const auto m=S::blend(algorithm,c/20.,l/20.,p/20.);
            require(std::isfinite(m) && m>=0. && m<=1.,"Mix output stays in range.");
        }
    }

    ImageBank bank;
    Image checker(Image::RGB,11,7,true);
    checker.setPixelAt(10,6,Colours::white);
    const auto partial=bank.importImage("Partial.png",encode(checker));
    auto settings=definition(partial);
    auto* properties=settings.getDynamicObject();
    properties->setProperty("imageStartX",.9);
    properties->setProperty("imageStartY",5./6.);
    properties->setProperty("imageRateX",0.);
    properties->setProperty("imageLoop","pingPong");
    properties->setProperty("imageBipolar",false);
    S edge(48000.,settings,&bank,false);
    float audio=0,cv=0;
    edge.frame(audio,cv,false,true);
    require(std::abs(cv-1./9.)<1.e-6 && std::abs(audio)<1.e-7,"Partial edge cells use their actual pixel count.");

    Image transparent(Image::ARGB,4,4,true);
    {
        Image::BitmapData pixels(transparent,Image::BitmapData::writeOnly);
        for(int y=0;y<4;++y)for(int x=0;x<4;++x)
            pixels.setPixelColour(x,y,x==0?Colours::red:Colours::transparentBlack);
    }
    properties->setProperty("image",bank.importImage("Alpha.png",encode(transparent)));
    properties->setProperty("imageColorMix",1.);
    S alpha(48000.,settings,&bank,false);
    alpha.frame(audio,cv,false,true);
    require(std::abs(cv-.25)<1.e-6,"Only visible pixels contribute to Color and Alpha scales the output.");
    const auto jpeg=bank.importImage("Sine.jpg",encode(stripes(),true));
    require((int)jpeg["width"]==256 && (int)jpeg["height"]==16
        && bank.preview(jpeg["id"].toString()).startsWith("data:image/png;base64,"),"JPEG decodes at its original dimensions.");
}

void verifyClock(double rate,const var& model,Chain& chain,const String& encoded) {
    const auto audio=render((int)rate,127,[&](auto& part){chain.process(part);});
    int crossings=0;
    double first=0,last=0;
    for(int i=(int)(rate/8.);i<audio.getNumSamples();++i){
        const double a=audio.getSample(0,i-1),b=audio.getSample(0,i);
        require(std::isfinite(b) && std::abs(b)<=1. && b==audio.getSample(1,i),"Audio is a bounded mono signal on the stereo port.");
        if(a<=0 && b>0){
            last=i-1-a/(b-a);
            if(crossings++==0)first=last;
        }
    }
    require(crossings>90 && std::abs((crossings-1)*rate/(last-first)-110.)<.02,"X Rate gives the correct period.");
    require(chain.latency()==ImageScanner::latencySamples,"The graph reports the decimation delay.");
    auto saved=chain.snapshot("Image test");
    Chain other;other.prepare(rate,113);other.restore(*saved);
    Chain one;one.prepare(rate,257);one.restore(*saved);
    const auto a=render(4007,113,[&](auto& part){other.process(part);});
    const auto b=render(4007,257,[&](auto& part){one.process(part);});
    require(difference(a,b)==0.,"Image scanning is independent of host block size.");

    auto resetModel=model.clone();
    auto* setting=resetModel["mods"][0].getDynamicObject();
    setting->setProperty("imageRateX",2.);setting->setProperty("imageRateY",.37);
    setting->setProperty("imageStartX",.3);setting->setProperty("imageStartY",.4);
    setting->setProperty("imageLoop","pingPong");setting->setProperty("gates",Array<var>{"trigger"});
    resetModel["mods"].getArray()->add(object({{"id","trigger"},{"kind","trigger"},{"mode","retrig"},{"rate",.1},{"unit","hz"}}));
    Chain timed;timed.prepare(rate,64);timed.importImage("Stripes.png",encoded);timed.editPatch(resetModel);
    AudioBuffer<float> block(2,64);block.clear();timed.process(block);
    const auto before=timed.graphStatus(false)["levels"]["image"]["imageScanner"];
    BlockPlayHead start;start.position.setIsPlaying(true);
    AudioBuffer<float> onset(2,1);onset.clear();timed.process(onset,&start);
    const auto after=timed.graphStatus(false)["levels"]["image"]["imageScanner"];
    require((double)before["x"]>(double)after["x"] && (double)before["y"]>(double)after["y"]
        && std::abs((double)after["x"]-(.5+255*.3)/256)<1.e-9
        && std::abs((double)after["y"]-(.5+15*.4)/16)<1.e-9,"Trigger resets both scan axes on the first playing sample.");
}

void verifySpatialFiltering() {
    Image stripes(Image::RGB,1024,32,true);
    {
        Image::BitmapData pixels(stripes,Image::BitmapData::writeOnly);
        for(int y=0;y<32;++y)for(int x=0;x<1024;++x){
            const float mean=y<16?.65f:.35f;
            const float light=mean+(x%16<8?.28f:-.28f);
            pixels.setPixelColour(x,y,Colour::fromFloatRGBA(light,light,light,1.));
        }
    }
    ImageBank bank;
    auto settings=definition(bank.importImage("Fine stripes.png",encode(stripes)));
    auto* properties=settings.getDynamicObject();
    properties->setProperty("imageBipolar",false);
    properties->setProperty("imageLoop","pingPong");
    const auto renderAt=[&](double rate,double y){
        properties->setProperty("imageRateX",rate);
        properties->setProperty("imageStartY",y);
        ImageScanner scan(48000.,settings,&bank,false);
        float peak=0.,audio=0.,cv=0.;
        for(int i=0;i<4800;++i){
            scan.frame(audio,cv,false,false);
            if(i>=480)peak=jmax(peak,std::abs(audio));
        }
        return std::pair{peak,cv};
    };
    const auto audible=renderAt(50.,0.);
    const auto top=renderAt(1200.,0.),bottom=renderAt(1200.,1.);
    require(audible.first>.04f && top.first<1.e-4f && bottom.first<1.e-4f,
        "Fast scanning suppresses stripes above Nyquist while lower-speed detail remains audible.");
    require(std::abs(top.second-.65f)<.01f && std::abs(bottom.second-.35f)<.01f,
        "Filtering a fast X axis preserves brightness differences on a stationary Y axis.");
}

void verifyRestore(const File& bundle,const String& encoded) {
    Chain test;test.prepare(48000,127);
    const auto image=test.importImage("Stripes.png",encoded);
    auto patch=graph(image,true);
    auto* properties=patch["mods"][0].getDynamicObject();
    properties->setProperty("imageColorMix",.173456789);
    properties->setProperty("imageStartY",.543217);
    test.editPatch(patch.clone());
    require(!(bool)test.exportConnections()["blocked"],"An Image Scanner drives Audio OUT without an input.");
    const auto saved=test.snapshot("Image Scanner test");
    const auto* images=saved->getChildByName("Images");
    require(saved->getIntAttribute("version")==40 && images && images->getNumChildElements()==1
        && images->getFirstChildElement()->getAllSubText()==encoded,"The snapshot embeds one verified copy of the source file.");

    Chain opened;opened.prepare(48000,113);opened.restore(*saved);
    const auto expected=render(16000,113,[&](auto& part){opened.process(part);});
    require(difference(expected,render(16000,127,[&](auto& part){test.process(part);}))==0.,"A new engine recalls the exact stereo render.");
    const auto m=opened.patch();
    require(std::abs((double)m["mods"][0]["imageColorMix"]-.173456789)<1.e-10
        && std::abs((double)m["mods"][0]["imageStartY"]-.543217)<1.e-10
        && m["modRoutes"].size()==1 && m["links"].size()==2
        && opened.imagePreview(image["id"].toString()).startsWith("data:image/png;base64,"),"Image preview, parameter precision and both route types survive recall.");

    patch.getDynamicObject()->setProperty("modRoutes",Array<var>{});
    Chain plain;plain.prepare(48000,127);plain.importImage("Stripes.png",encoded);plain.editPatch(patch);
    require(difference(expected,render(16000,127,[&](auto& part){plain.process(part);}))>.01,"The live Image Scanner modulation changes the audio filter.");

    for(bool instrument:{false,true}){
        auto plug=loadBouncePlugin(bundle,saved->toString(),instrument);
        plug->setNonRealtime(true);plug->prepareToPlay(48000,127);
        MemoryBlock state;plug->getStateInformation(state);
        auto restored=loadBouncePlugin(bundle,Chain{}.snapshot("Empty")->toString(),instrument);
        restored->setStateInformation(state.getData(),(int)state.getSize());
        restored->setNonRealtime(true);restored->prepareToPlay(48000,257);
        const auto audio=render(16000,257,[&](auto& part){MidiBuffer midi;restored->processBlock(part,midi);});
        require(restored->getLatencySamples()==ImageScanner::latencySamples && difference(audio,expected)<1.e-6,
                "Both VST3 classes recall embedded images, Audio, Modulation and latency in host state.");
    }

    XmlElement corrupt(*saved);
    corrupt.getChildByName("Images")->getFirstChildElement()->setAttribute("id",String::repeatedString("0",64));
    bool rejected=false;
    try{opened.restore(corrupt);}catch(const std::runtime_error&){rejected=true;}
    require(rejected && opened.patch()["mods"][0]["image"]["id"]==image["id"],"A failed restore preserves the active image.");
}
}

void testImageScanner(const File& bundle) {
    verifyImageSignals();
    verifySpatialFiltering();
    const auto png=encode(stripes());
    for(int rate:{32000,44100,48000,96000}){
        Chain chain;chain.prepare(rate,127);
        const auto model=graph(chain.importImage("Stripes.png",png),false);
        chain.editPatch(model.clone());
        verifyClock(rate,model,chain,png);
    }
    verifyRestore(bundle,png);
    std::cout<<"Image Scanner verified at 32, 44.1, 48 and 96 kHz with dual routing and both VST3 states.\n";
}
