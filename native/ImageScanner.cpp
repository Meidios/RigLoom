#include "Chain.h"
#include <juce_cryptography/juce_cryptography.h>
#include <juce_dsp/juce_dsp.h>
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <set>

namespace vstools {
namespace {
using Microsoft::WRL::ComPtr;
constexpr size_t maxImageBytes=16u*1024*1024;
constexpr size_t maxGridBytes=192u*1024*1024;
constexpr UINT maxEdge=4096;
constexpr int baseStep=4;
const StringArray blendIds{"add","multiply","divide","subtract","difference"};
const StringArray loopIds{"wrap","pingPong"};

struct ComApartment {
    HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~ComApartment(){if(SUCCEEDED(result))CoUninitialize();}
};

void imageCheck(HRESULT result) {
    require(SUCCEEDED(result),"Choose a readable PNG or JPEG image.");
}

using ColorCell=std::array<float,4>;
ColorCell interpolate(const ColorCell& a,const ColorCell& b,float fraction) {
    ColorCell out;
    for(size_t i=0;i<out.size();++i)out[i]=jmap(fraction,a[i],b[i]);
    return out;
}

struct CellSpan { int lo,hi; float fraction; };

CellSpan locate(double position,int pixels,int step,int cells,bool wrap) {
    if(cells==1)return {0,0,0};
    const double x=position*pixels,first=step*.5;
    const double last=(pixels+(cells-1)*step)*.5;
    if(x<first || x>=last){
        if(!wrap)return x<first?CellSpan{0,0,0}:CellSpan{cells-1,cells-1,0};
        const double atSeam=x<first?x+pixels:x;
        return {cells-1,0,(float)((atSeam-last)/(pixels+first-last))};
    }
    const int a=jmin(cells-2,(int)((x-first)/step));
    const double center=(a+.5)*step,next=a+1==cells-1?last:center+step;
    return {a,a+1,(float)((x-center)/(next-center))};
}

struct Grid {
    Grid(int width,int height,int sx,int sy)
        : stepX(sx),stepY(sy),cols((width+sx-1)/sx),rows((height+sy-1)/sy),cells((size_t)cols*rows) {}

    ColorCell& at(int x,int y){return cells[(size_t)y*cols+x];}
    const ColorCell& at(int x,int y) const {return cells[(size_t)y*cols+x];}
    ColorCell read(double x,double y,int width,int height,bool wrap) const {
        const auto a=locate(x,width,stepX,cols,wrap),b=locate(y,height,stepY,rows,wrap);
        return interpolate(interpolate(at(a.lo,b.lo),at(a.hi,b.lo),a.fraction),
                           interpolate(at(a.lo,b.hi),at(a.hi,b.hi),a.fraction),b.fraction);
    }
    int stepX,stepY,cols,rows;
    std::vector<ColorCell> cells;
};

int levelsFor(int pixels){
    int count=1;
    while((baseStep<<(count-1))<pixels)++count;
    return count;
}

const std::array<float,256>& linearSrgb() {
    static const auto table=[]{
        std::array<float,256> data;
        for(size_t i=0;i<data.size();++i){
            const double v=i/255.;
            data[i]=(float)(v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4));
        }
        return data;
    }();
    return table;
}

ColorCell pixelFeatures(const BYTE* rgba) {
    const auto& transfer=linearSrgb();
    const float r=transfer[rgba[0]],g=transfer[rgba[1]],b=transfer[rgba[2]],a=rgba[3]/255.f;
    const float top=jmax(r,g,b),delta=top-jmin(r,g,b);
    double u=0,v=0;
    if(delta>0 && a>0){
        double sector;
        if(top==r)sector=(g-b)/delta;
        else if(top==g)sector=2+(b-r)/delta;
        else sector=4+(r-g)/delta;
        const double angle=sector*MathConstants<double>::twoPi/6;
        const double sat=delta/top;
        u=sat*std::cos(angle);v=sat*std::sin(angle);
    }
    const double y=.2126*r+.7152*g+.0722*b;
    const double light=y<=.0031308?12.92*y:1.055*std::pow(y,1./2.4)-.055;
    return {(float)(a*u),(float)(a*v),(float)(a*light),a};
}

String pngPreview(IWICImagingFactory& factory,IWICBitmapSource& source,int width,int height) {
    const double scale=jmin(1.,320./jmax(width,height));
    const int w=jmax(1,roundToInt(width*scale)),h=jmax(1,roundToInt(height*scale));
    ComPtr<IWICBitmapScaler> scaler;
    imageCheck(factory.CreateBitmapScaler(scaler.GetAddressOf()));
    imageCheck(scaler->Initialize(&source,w,h,WICBitmapInterpolationModeFant));
    ComPtr<IWICFormatConverter> rgba;
    imageCheck(factory.CreateFormatConverter(rgba.GetAddressOf()));
    imageCheck(rgba->Initialize(scaler.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0.,WICBitmapPaletteTypeCustom));
    std::vector<BYTE> pixels((size_t)w*h*4);
    imageCheck(rgba->CopyPixels(nullptr,w*4,(UINT)pixels.size(),pixels.data()));
    Image thumbnail(Image::ARGB,w,h,false);
    {
        Image::BitmapData bitmap(thumbnail,Image::BitmapData::writeOnly);
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
            const auto* p=pixels.data()+4*((size_t)y*w+x);
            bitmap.setPixelColour(x,y,Colour(p[0],p[1],p[2],p[3]));
        }
    }
    MemoryOutputStream png;
    require(PNGImageFormat().writeImageToStream(thumbnail,png),"Could not make the image preview.");
    return "data:image/png;base64,"+Base64::toBase64(png.getData(),png.getDataSize());
}

std::set<String> imageIds(const var& mods) {
    std::set<String> ids;
    if(const auto* list=mods.getArray())for(const auto& m:*list)
        if(m["kind"]==var("imageScanner") && m.hasProperty("image")){
            const auto& id=m["image"]["id"];
            require(id.isString() && id.toString().length()==64,"Invalid image asset reference.");
            ids.insert(id.toString());
        }
    return ids;
}

double numberIn(const var& def,const char* key,double fallback,double lo,double hi) {
    const auto value=def.getProperty(key,fallback);
    const double v=value;
    require((value.isInt() || value.isInt64() || value.isDouble()) && std::isfinite(v) && v>=lo && v<=hi,
            String("Invalid Image Scanner parameter: ")+key);
    return v;
}
}

class ImageAsset {
public:
    ImageAsset(int width,int height,const std::vector<BYTE>& pixels,String thumbnail)
        : w(width),h(height),preview(std::move(thumbnail)),levelsX(levelsFor(w)),levelsY(levelsFor(h)) {
        grids.reserve((size_t)levelsX*levelsY);
        for(int y=0;y<levelsY;++y)for(int x=0;x<levelsX;++x){
            auto& grid=grids.emplace_back(w,h,baseStep<<x,baseStep<<y);
            if(x==0 && y==0){
                for(int row=0;row<grid.rows;++row)for(int col=0;col<grid.cols;++col){
                    const int left=col*baseStep,top=row*baseStep;
                    const int right=jmin(left+baseStep,w),bottom=jmin(top+baseStep,h);
                    ColorCell& cell=grid.at(col,row);
                    for(int py=top;py<bottom;++py)for(int px=left;px<right;++px){
                        const auto p=pixelFeatures(pixels.data()+4*((size_t)py*w+px));
                        for(size_t ch=0;ch<cell.size();++ch)cell[ch]+=p[ch];
                    }
                    for(auto& value:cell)value/=(right-left)*(bottom-top);
                }
            }else{
                const bool reduceX=y==0;
                const auto& fine=reduceX?at(x-1,y):at(x,y-1);
                for(int row=0;row<grid.rows;++row)for(int col=0;col<grid.cols;++col){
                    const int i=reduceX?col:row,step=reduceX?fine.stepX:fine.stepY;
                    const int length=reduceX?w:h;
                    const auto& a=reduceX?fine.at(2*col,row):fine.at(col,2*row);
                    const int remain=length-2*i*step;
                    if(remain<=step)grid.at(col,row)=a;
                    else{
                        const auto& b=reduceX?fine.at(2*col+1,row):fine.at(col,2*row+1);
                        const int second=jmin(step,remain-step);
                        grid.at(col,row)=interpolate(a,b,(float)second/(step+second));
                    }
                }
            }
        }
    }

    size_t decodedSize() const {
        size_t size=preview.getNumBytesAsUTF8();
        for(const auto& grid:grids)size+=grid.cells.size()*sizeof(ColorCell);
        return size;
    }
    var descriptor(const String& id,const String& name) const {
        return object({{"id",id},{"name",name.substring(0,255)},{"width",w},{"height",h}});
    }

    ColorCell read(double x,double y,double rateX,double rateY,double sampleRate,int step,bool wrap) const {
        // Filter each axis independently so fast X motion preserves detail across Y.
        const auto level=[&](int pixels,double rate,int count){
            const double ratio=(wrap?3.:6.)*rate*pixels/(sampleRate*(baseStep<<step));
            return jmin((double)(count-1),step+(ratio>1.?std::log2(ratio):0.));
        };
        const double lx=level(w,rateX,levelsX),ly=level(h,rateY,levelsY);
        const int x0=(int)lx,y0=(int)ly;
        const auto row=[&](int j){
            const auto a=at(x0,j).read(x,y,w,h,wrap);
            return lx==x0?a:interpolate(a,at(x0+1,j).read(x,y,w,h,wrap),(float)(lx-x0));
        };
        const auto a=row(y0);
        return ly==y0?a:interpolate(a,row(y0+1),(float)(ly-y0));
    }

    const int w,h;
    const String preview;
private:
    const Grid& at(int x,int y) const {return grids[(size_t)y*levelsX+x];}
    const int levelsX,levelsY;
    std::vector<Grid> grids;
};

namespace {
std::shared_ptr<const ImageAsset> decode(const MemoryBlock& source) {
    ComApartment apartment;
    if(apartment.result!=RPC_E_CHANGED_MODE)imageCheck(apartment.result);
    ComPtr<IWICImagingFactory> factory;
    imageCheck(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(factory.GetAddressOf())));
    ComPtr<IWICStream> stream;
    imageCheck(factory->CreateStream(stream.GetAddressOf()));
    imageCheck(stream->InitializeFromMemory(const_cast<BYTE*>(static_cast<const BYTE*>(source.getData())),(DWORD)source.getSize()));
    ComPtr<IWICBitmapDecoder> decoder;
    imageCheck(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,decoder.GetAddressOf()));
    GUID format{};
    imageCheck(decoder->GetContainerFormat(&format));
    require(format==GUID_ContainerFormatPng || format==GUID_ContainerFormatJpeg,"Choose a PNG or JPEG image.");
    ComPtr<IWICBitmapFrameDecode> frame;
    imageCheck(decoder->GetFrame(0,frame.GetAddressOf()));
    UINT width=0,height=0;
    imageCheck(frame->GetSize(&width,&height));
    require(width>0 && height>0 && width<=maxEdge && height<=maxEdge,"Image dimensions must be between 1 and 4096 px.");
    ComPtr<IWICFormatConverter> rgba;
    imageCheck(factory->CreateFormatConverter(rgba.GetAddressOf()));
    imageCheck(rgba->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0.,WICBitmapPaletteTypeCustom));
    std::vector<BYTE> pixels((size_t)width*height*4);
    imageCheck(rgba->CopyPixels(nullptr,width*4,(UINT)pixels.size(),pixels.data()));
    return std::make_shared<ImageAsset>((int)width,(int)height,pixels,pngPreview(*factory.Get(),*rgba.Get(),(int)width,(int)height));
}
}

String ImageBank::store(const MemoryBlock& bytes,const String& expected) {
    require(!bytes.isEmpty() && bytes.getSize()<=maxImageBytes,"Choose a PNG or JPEG image of up to 16 MiB.");
    const auto id=SHA256(bytes).toHexString();
    require(expected.isEmpty() || expected==id,"Embedded image checksum mismatch.");
    if(entries.count(id)==0){
        auto image=decode(bytes);
        auto it=entries.try_emplace(id).first;
        if(!it->second.backing.getFile().replaceWithData(bytes.getData(),bytes.getSize())){
            entries.erase(it);
            throw std::runtime_error("Cannot cache image.");
        }
        it->second.bytes=bytes.getSize();
        it->second.decodedBytes=image->decodedSize();
        it->second.decoded=image;
        pending=std::move(image);
    }
    return id;
}

var ImageBank::importImage(const String& name,const String& encoded) {
    require(!encoded.isEmpty() && (size_t)encoded.length()<=((maxImageBytes+2)/3)*4,"Choose a PNG or JPEG image of up to 16 MiB.");
    MemoryOutputStream bytes;
    require(Base64::convertFromBase64(bytes,encoded),"Invalid image data.");
    const auto id=store(bytes.getMemoryBlock());
    pending=resolve(id);
    return pending->descriptor(id,name);
}

String ImageBank::preview(const String& id) {return resolve(id)->preview;}

std::shared_ptr<const ImageAsset> ImageBank::resolve(const String& id) {
    auto it=entries.find(id);
    require(it!=entries.end(),"Image is missing from this snapshot.");
    auto image=it->second.decoded.lock();
    if(!image){
        MemoryBlock bytes;
        require(it->second.backing.getFile().loadFileAsData(bytes),"Cannot read cached image.");
        image=decode(bytes);
        it->second.decoded=image;
    }
    return image;
}

void ImageBank::validateSize(const var& mods) const {
    size_t encoded=0,decoded=0;
    for(const auto& id:imageIds(mods)){
        auto it=entries.find(id);
        require(it!=entries.end(),"Image is missing from this snapshot.");
        encoded+=it->second.bytes;
        decoded+=it->second.decodedBytes;
    }
    require(encoded<=maxImageBytes,"Images in one snapshot may total up to 16 MiB.");
    require(decoded<=maxGridBytes,"The image grids in this snapshot exceed 192 MiB.");
}

void ImageBank::write(XmlElement& doc,const var& mods) const {
    const auto ids=imageIds(mods);
    if(ids.empty())return;
    auto* bank=doc.createNewChildElement("Images");
    for(const auto& id:ids){
        MemoryBlock bytes;
        require(entries.at(id).backing.getFile().loadFileAsData(bytes),"Cannot save image data.");
        auto* item=bank->createNewChildElement("Image");
        item->setAttribute("id",id);
        item->addTextElement(Base64::toBase64(bytes.getData(),bytes.getSize()));
    }
}

void ImageBank::read(const XmlElement* bank,const var& mods) {
    auto required=imageIds(mods);
    size_t total=0,gridBytes=0;
    if(bank)for(const auto* item:bank->getChildIterator()){
        const auto id=item->getStringAttribute("id");
        require(item->hasTagName("Image") && required.erase(id)==1,"Invalid embedded image reference.");
        const auto encoded=item->getAllSubText();
        require((size_t)encoded.length()<=((maxImageBytes+2)/3)*4,"Embedded images exceed 16 MiB.");
        MemoryOutputStream bytes;
        require(Base64::convertFromBase64(bytes,encoded),"Invalid embedded image data.");
        total+=bytes.getDataSize();
        require(total<=maxImageBytes,"Embedded images exceed 16 MiB.");
        store(bytes.getMemoryBlock(),id);
        gridBytes+=entries.at(id).decodedBytes;
        require(gridBytes<=maxGridBytes,"Embedded image grids exceed 192 MiB.");
        const auto image=resolve(id);
        restoring.push_back(image);
        for(auto& m:*mods.getArray())if(m["kind"]==var("imageScanner") && m["image"]["id"]==var(id))
            m.getDynamicObject()->setProperty("image",image->descriptor(id,m["image"]["name"].toString()));
    }
    require(required.empty(),"Missing embedded image.");
}

void ImageBank::merge(ImageBank& other) {
    entries.merge(other.entries);
    for(const auto& [id,entry]:other.entries)entries.at(id).decoded=entry.decoded;
    pending.reset();
}

void ImageScanner::completeDefinition(var& node) {
    const auto defaults=object({{"imageRateX",1.},{"imageRateY",.2},{"imageColorMix",.5},{"imageStep",8},
        {"imageBlend","add"},{"imageLoop","wrap"},{"imageStartX",0.},{"imageStartY",0.},{"imageHue",0.},
        {"imageBipolar",true},{"imageOutputDb",-12.}});
    for(const auto& field:defaults.getDynamicObject()->getProperties())
        if(!node.hasProperty(field.name))node.getDynamicObject()->setProperty(field.name,field.value);
}

double ImageScanner::blend(Blend mode,double color,double light,double mix) {
    if(mix<=0.)return light;
    if(mix>=1.)return color;
    double combined=0.;
    switch(mode){
        case add:return jmap(mix,light,color);
        case multiply:combined=color*light;break;
        case divide:combined=color/(color+jmax(light,.02));break;
        case subtract:combined=.5+.5*(color-light);break;
        case difference:combined=std::abs(color-light);break;
    }
    return mix<=.5?jmap(2.*mix,light,combined):jmap(2.*mix-1.,combined,color);
}

void ImageScanner::Scan::reset() {
    if(!image){x=y=0;return;}
    x=(.5+(image->w-1)*startX)/image->w;
    y=(.5+(image->h-1)*startY)/image->h;
    if(pingPong){x*=.5;y*=.5;}
}

void ImageScanner::Scan::advance(double dx,double dy) {
    x+=dx;y+=dy;
    if(x>=1.)x-=1.;
    if(y>=1.)y-=1.;
}

double ImageScanner::Scan::positionX() const {return pingPong?1.-std::abs(1.-2.*x):x;}
double ImageScanner::Scan::positionY() const {return pingPong?1.-std::abs(1.-2.*y):y;}

const std::array<float,ImageScanner::taps>& ImageScanner::coefficients() {
    static const auto table=[]{
        std::array<float,taps> result;
        auto kernel=dsp::FilterDesign<float>::designFIRLowpassWindowMethod(.43f,oversampling,taps-1,
            dsp::WindowingFunction<float>::blackman);
        const auto* raw=kernel->getRawCoefficients();
        double sum=0;
        for(int i=0;i<taps;++i)sum+=raw[i];
        for(int i=0;i<taps;++i)result[i]=(float)(raw[i]/sum);
        return result;
    }();
    return table;
}

ImageScanner::ImageScanner(double rate,const var& def,ImageBank* bank,bool bypass)
    : bypassed(bypass),fadeLength(jmax(1,roundToInt(rate*oversampling*.01))),
      sampleRate(rate),dcPole(std::exp(-MathConstants<double>::twoPi*5./rate)) {
    if(def.hasProperty("image")){
        require(bank && def["image"]["id"].isString(),"Image asset unavailable.");
        current.image=bank->resolve(def["image"]["id"].toString());
    }
    const double step=numberIn(def,"imageStep",8,4,64);
    const std::array<double,5> steps{4,8,16,32,64};
    const auto index=std::find(steps.begin(),steps.end(),step);
    require(index!=steps.end(),"Invalid Image Scanner pixel step.");
    current.step=(int)std::distance(steps.begin(),index);
    const int mode=blendIds.indexOf(def.getProperty("imageBlend","add").toString());
    const int loop=loopIds.indexOf(def.getProperty("imageLoop","wrap").toString());
    require(mode>=0 && loop>=0,"Invalid Image Scanner blend or loop style.");
    current.mode=(Blend)mode;current.pingPong=loop==1;
    const auto polarity=def.getProperty("imageBipolar",true);
    require(polarity.isBool(),"Invalid Image Scanner modulation polarity.");
    current.bipolar=(bool)polarity;
    current.startX=numberIn(def,"imageStartX",0.,0.,1.);
    current.startY=numberIn(def,"imageStartY",0.,0.,1.);
    current.focus=numberIn(def,"imageHue",0.,0.,360.);
    const double angle=degreesToRadians(current.focus);
    current.hueX=std::cos(angle);current.hueY=std::sin(angle);
    xRate=numberIn(def,"imageRateX",1.,0.,maxRate);yRate=numberIn(def,"imageRateY",.2,0.,maxRate);
    colorMix.reset(rate,.002);
    colorMix.setCurrentAndTargetValue(numberIn(def,"imageColorMix",.5,0.,1.));
    gain.reset(rate,.005);
    gain.setCurrentAndTargetValue(Decibels::decibelsToGain((float)numberIn(def,"imageOutputDb",-12.,-60.,0.)));
    enabled.reset(rate,.005);enabled.setCurrentAndTargetValue(bypass?0.f:1.f);
    current.reset();display.x=current.positionX();display.y=current.positionY();
    coefficients();
}

void ImageScanner::inherit(const ImageScanner& old) {
    const bool restart=current.image!=old.current.image || current.startX!=old.current.startX || current.startY!=old.current.startY;
    if(!restart){
        if(current.pingPong==old.current.pingPong){current.x=old.current.x;current.y=old.current.y;}
        else{
            const double scale=current.pingPong?.5:1.;
            current.x=jmin(std::nextafter(1.,0.),old.current.positionX()*scale);
            current.y=jmin(std::nextafter(1.,0.),old.current.positionY()*scale);
        }
    }
    display.x=current.positionX();display.y=current.positionY();
    history=old.history;head=old.head;primed=old.primed;dc=old.dc;last=old.last;
    const float targetGain=gain.getTargetValue();
    gain=old.gain;gain.setTargetValue(targetGain);
    const double mix=colorMix.getTargetValue();
    colorMix=old.colorMix;colorMix.setTargetValue(mix);
    enabled=old.enabled;enabled.setTargetValue(bypassed?0.f:1.f);
    const bool changed=restart || current.step!=old.current.step || current.mode!=old.current.mode
        || current.pingPong!=old.current.pingPong || current.bipolar!=old.current.bipolar || current.focus!=old.current.focus;
    if(changed){
        if(old.fadeRemaining==0)outgoing=old.current;
        fadeFrom=old.last;
        fadeRemaining=fadeLength;
    }else{
        if(old.fadeRemaining>0)outgoing=old.outgoing;
        fadeFrom=old.fadeFrom;fadeRemaining=old.fadeRemaining;
    }
}

void ImageScanner::setParameter(std::string_view key,double value) {
    if(key=="imageRateX")xRate=value;
    else if(key=="imageRateY")yRate=value;
    else if(key=="imageColorMix")colorMix.setTargetValue(value);
    else if(key=="imageOutputDb")gain.setTargetValue(Decibels::decibelsToGain((float)value));
}

ImageScanner::Signal ImageScanner::read(const Scan& scan,double rateX,double rateY,double mix) const {
    if(!scan.image)return {};
    const auto cell=scan.image->read(scan.positionX(),scan.positionY(),rateX,rateY,sampleRate,scan.step,!scan.pingPong);
    const double alpha=cell[3];
    if(alpha<=0.)return {};
    const double color=jlimit(0.,1.,.5+.5*(cell[0]*scan.hueX+cell[1]*scan.hueY)/alpha);
    const double light=jlimit(0.,1.,cell[2]/alpha);
    const double result=blend(scan.mode,color,light,mix);
    const auto audio=(float)(alpha*(2.*result-1.));
    return {audio,scan.bipolar?audio:(float)(alpha*result)};
}

ImageScanner::Signal ImageScanner::decimate(Signal input,bool output) {
    if(!primed){
        history.fill(input);dc=input.audio;primed=true;
    }
    history[head]=history[head+taps]=input;
    if(++head==taps)head=0;
    if(!output)return {};
    const auto& fir=coefficients();
    const auto* samples=history.data()+head;
    double a=fir[taps/2]*samples[taps/2].audio,m=fir[taps/2]*samples[taps/2].modulation;
    for(int i=0;i<taps/2;++i){
        a+=fir[i]*(samples[i].audio+samples[taps-1-i].audio);
        m+=fir[i]*(samples[i].modulation+samples[taps-1-i].modulation);
    }
    return {(float)a,(float)m};
}

void ImageScanner::collect(bool observe,double x,double y,double rateX,double rateY) {
    display.x=x;display.y=y;
    if(!observe)return;
    if(!observed){
        display.lowX=display.highX=x;display.lowY=display.highY=y;
        display.fastX=display.fastY=false;observed=true;
    }else{
        display.lowX=jmin(display.lowX,x);display.highX=jmax(display.highX,x);
        display.lowY=jmin(display.lowY,y);display.highY=jmax(display.highY,y);
    }
    display.fastX|=rateX>=5.;display.fastY|=rateY>=5.;
}

ImageScanner::Reading ImageScanner::reading() {
    if(!observed){
        display.lowX=display.highX=display.x;display.lowY=display.highY=display.y;
        display.fastX=display.fastY=false;
    }
    observed=false;
    return display;
}

void ImageScanner::frame(float& audio,float& modulation,bool reset,bool observe) {
    if(reset){current.reset();if(outgoing && fadeRemaining>0)outgoing->reset();}
    if(!current.image && fadeRemaining==0 && !primed){audio=modulation=0;return;}
    const double mix=colorMix.getNextValue(),dx=xRate/(sampleRate*oversampling),dy=yRate/(sampleRate*oversampling);
    Signal filtered;
    collect(observe,current.positionX(),current.positionY(),xRate,yRate);
    for(int i=0;i<oversampling;++i){
        auto next=read(current,xRate,yRate,mix);
        if(fadeRemaining>0){
            const auto past=outgoing?read(*outgoing,xRate,yRate,mix):fadeFrom;
            if(outgoing)outgoing->advance(dx,dy);
            const float amount=1.f-(float)fadeRemaining/fadeLength;
            next={jmap(amount,past.audio,next.audio),jmap(amount,past.modulation,next.modulation)};
            --fadeRemaining;
        }
        last=next;
        const auto sample=decimate(next,i==0);
        if(i==0)filtered=sample;
        current.advance(dx,dy);
    }
    const float wet=enabled.getNextValue();
    const auto value=(double)filtered.audio;
    const auto ac=value-dc;
    dc=value+(dc-value)*dcPole;
    if(std::abs(dc)<1.e-20)dc=0.;
    audio=wet*jlimit(-1.f,1.f,gain.getNextValue()*(float)ac);
    modulation=wet*jlimit(current.bipolar?-1.f:0.f,1.f,filtered.modulation);
}
}
