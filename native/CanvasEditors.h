#pragma once

#include "Chain.h"
#include "HostedParameterEdit.h"
#include "EditorTransportKeys.h"
#include <windows.h>
#include <commctrl.h>
#include <functional>
#include <map>
#include <set>

namespace vstools {

// Keep the processor alive until its editor has detached, including during a project replacement.
class EditorState : private AudioProcessorListener {
public:
    explicit EditorState(std::shared_ptr<Slot> s) : slot(std::move(s)), processor(*slot->fx) {processor.addListener(this);}
    ~EditorState() override {processor.removeListener(this);}
    bool takeChange(){return changed.exchange(false);}
    String takeParameterGesture(){
        const auto index=gesture.exchange(-1);
        return isPositiveAndBelow(index,processor.getParameters().size())?Chain::parameterKey(*slot,index):String{};
    }
private:
    // A begin gesture identifies the control even if its value has not moved.
    // Value callbacks alone also arrive from automation and modulation.
    void audioProcessorParameterChangeGestureBegin(AudioProcessor*,int index) override {
        if(!writingHostedParameter)gesture.store(index);
    }
    void audioProcessorParameterChanged(AudioProcessor*,int index,float) override {
        changed=true;
        // Some editors only send values. Accept those only during a local pointer edit.
        if(writingHostedParameter || GetCurrentThreadId()!=editorThread || !inputWindow
           || gesture.load()>=0 || !(GetKeyState(VK_LBUTTON)&0x8000))return;
        auto hwnd=GetCapture();
        if(!hwnd)hwnd=GetFocus();
        if(hwnd && (hwnd==inputWindow || IsChild(inputWindow,hwnd)))gesture.store(index);
    }
    void audioProcessorChanged(AudioProcessor*,const ChangeDetails& d) override {
        if(d.programChanged || d.nonParameterStateChanged || d.parameterInfoChanged)changed=true;
    }
    std::shared_ptr<Slot> slot;
    std::atomic_bool changed{false};
    std::atomic<int> gesture{-1};
    const DWORD editorThread=GetCurrentThreadId();
protected:
    HWND inputWindow=nullptr;
    AudioProcessor& processor;
};

class EffectWindow final : public EditorState, public DocumentWindow {
public:
    EffectWindow(const std::shared_ptr<Slot>& s, std::function<void()> onClose)
        : EditorState(s), DocumentWindow(s->type.name, Colours::darkgrey, closeButton, false), closed(std::move(onClose)) {
        setUsingNativeTitleBar(true);
        auto* editor=processor.hasEditor()?processor.createEditorIfNeeded():nullptr;
        if(!editor)editor=new GenericAudioProcessorEditor(processor);
        setContentOwned(editor,true);
        setResizable(editor->isResizable(),false);
        addToDesktop();
        inputWindow=static_cast<HWND>(getWindowHandle());
    }
    ~EffectWindow() override {
        EditorTransportKeys::unbind(static_cast<HWND>(getWindowHandle()));
        if(auto* ed=dynamic_cast<AudioProcessorEditor*>(getContentComponent()))processor.editorBeingDeleted(ed);
        clearContentComponent();
    }
    void attachToOwner(HWND owner){
        auto hwnd=static_cast<HWND>(getWindowHandle());
        SetWindowLongPtrW(hwnd,GWLP_HWNDPARENT,reinterpret_cast<LONG_PTR>(owner));
        require(hwnd && GetWindow(hwnd,GW_OWNER)==owner,"Cannot attach the floating editor to RigLoom.");
        RECT studio{},window{};
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if(GetWindowRect(owner,&studio) && GetWindowRect(hwnd,&window)
            && GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&monitor)){
            auto centred=[](LONG first,LONG last,LONG size,LONG low,LONG high){
                return jlimit(low,jmax(low,high-size),first+(last-first-size)/2);
            };
            const auto& work=monitor.rcWork;
            const auto x=centred(studio.left,studio.right,window.right-window.left,work.left,work.right);
            const auto y=centred(studio.top,studio.bottom,window.bottom-window.top,work.top,work.bottom);
            SetWindowPos(hwnd,nullptr,x,y,0,0,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOSIZE);
        }
    }
    void present(){closeRequested=false;setVisible(true);toFront(true);}
    void closeButtonPressed() override {
        if (!closeRequested) { closeRequested=true;closed(); }
    }
    void dismiss(){
        const auto hwnd=static_cast<HWND>(getWindowHandle());
        const auto owner=GetWindow(hwnd,GW_OWNER);
        // Finish the native caption gesture before transferring activation or destroying its HWND.
        if(GetForegroundWindow()==hwnd && IsWindowVisible(owner) && !IsIconic(owner))
            SetActiveWindow(owner);
        setVisible(false);
    }
    bool closeRequested=false;
private:
    int getDesktopWindowStyleFlags() const override {
        return DocumentWindow::getDesktopWindowStyleFlags() & ~ComponentPeer::windowAppearsOnTaskbar;
    }
    std::function<void()> closed;
};

// The outer child HWND clips both JUCE drawing and any HWNDs created by the plug-in itself.
class CanvasEditor final : public EditorState, private Timer {
public:
    explicit CanvasEditor(std::shared_ptr<Slot> slot):EditorState(std::move(slot)){
        surface.onResize=[this]{
            if(routingMode!="live")return;
            const auto dpi=(float)surface.getPeer()->getPlatformScaleFactor();
            const auto pixels=(surface.getLocalBounds().toFloat()*dpi).toNearestInt();
            if(routingSizeMatches({pixels.getWidth(),pixels.getHeight()},lastBounds))return;
            // A menu or preset can resize the native editor without a canvas gesture.
            referenceSize=(surface.getLocalBounds().toFloat()/canvasScale).toNearestInt();
            hide();
        };
    }
    ~CanvasEditor() override {
        visible=false;
        surface.onResize={};
        pendingPlacement.reset();
        stopTimer();
        finishWarmup();
        if (editor) {
            processor.editorBeingDeleted(editor.get());
            editor->setVisible(false);
            editor.reset();
        }
        surface.removeFromDesktop();
        if (IsWindow(host)) {
            EditorTransportKeys::unbind(host);
            RemoveWindowSubclass(host, windowProc, 1);
            DestroyWindow(host);
        }
    }
    void attach(HWND parent) {
        host=CreateWindowExW(0,L"STATIC",L"Snapshot node editor",WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS|SS_NOTIFY,
                             0,0,1,1,parent,nullptr,GetModuleHandleW(nullptr),nullptr);
        require(host!=nullptr,"Cannot attach the editor to the canvas.");
        inputWindow=host;
        SetWindowSubclass(host,windowProc,1,reinterpret_cast<DWORD_PTR>(this));
        if (processor.hasEditor()) editor.reset(processor.createEditorIfNeeded());
        if (!editor) {
            require(!processor.getParameters().isEmpty(),String::fromUTF8("This plugin has no editor or adjustable parameters."));
            generic=true;
            editor=std::make_unique<GenericAudioProcessorEditor>(processor);
        }
        editor->setTopLeftPosition(0,0);
        surface.addAndMakeVisible(*editor);
        surface.childBoundsChanged(editor.get());
        surface.addToDesktop(0,host);
        surface.setVisible(true);
        require(surface.getPeer()!=nullptr && surface.getWindowHandle()!=nullptr,"Cannot create the embedded editor view.");
        referenceSize=surface.getLocalBounds();
        const auto bounds=surface.getLocalBounds().toFloat()*float(surface.getPeer()->getPlatformScaleFactor());
        const auto width=jmax(1,roundToInt(bounds.getWidth())),height=jmax(1,roundToInt(bounds.getHeight()));
        // Some GPU plug-ins paint only after their next composition frame. Give a new
        // peer a full, unoccluded client for a few frames without blocking user input.
        stage=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP|WS_CLIPCHILDREN,
            GetSystemMetrics(SM_XVIRTUALSCREEN)-width-32,GetSystemMetrics(SM_YVIRTUALSCREEN),
            width,height,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        const auto window=static_cast<HWND>(surface.getWindowHandle());
        if(stage && SetParent(window,stage)){
            SetWindowPos(window,nullptr,0,0,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
            ShowWindow(stage,SW_SHOWNOACTIVATE);
            startTimer(32);
        }else if(stage){DestroyWindow(stage);stage=nullptr;}
    }
    void hide() {
        pendingPlacement.reset();
        if (visible) {
            ShowWindow(host,SW_HIDE); visible=false;
            RECT old{lastBounds.getX(),lastBounds.getY(),lastBounds.getRight(),lastBounds.getBottom()};
            if(auto parent=GetParent(host))RedrawWindow(parent,&old,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        }
        setPassThrough(false,false);
        lastBounds={};lastClip={};lastCuts.clear();lastHint={};
        if(routingMode=="live")routingMode="preview";
    }
    using Rect=juce::Rectangle<int>;
    static Rect rect(const var& v) {
        return Rect::leftTopRightBottom((int)v[0],(int)v[1],(int)v[2],(int)v[3]);
    }
    const String& cachedFrame() const {return lastFrame;}
    HWND windowHandle() const {return host;}
    // Capture only this editor's HWND, retaining a complete frame for clipped views.
    String dropPreview() {
        if(stage)return lastFrame;
        const auto window=static_cast<HWND>(surface.getWindowHandle());
        RECT client{};
        if(!window || !GetClientRect(window,&client))return lastFrame;
        // A clipped child may print a detailed but incomplete bitmap with black edges.
        // Preserve its most recent complete frame when the host crops the editor.
        const bool covered=std::any_of(lastCuts.begin(),lastCuts.end(),[](Rect r){return r.getWidth()>8 && r.getHeight()>8;});
        if(visible && !covered && lastClip==Rect(0,0,client.right,client.bottom)){
            const auto frame=captureFrame();
            if(frame.isNotEmpty())lastFrame=frame;
        }
        return lastFrame;
    }
private:
    static bool routingSizeMatches(Point<int> actual,Rect desired) {
        return std::abs(actual.x-desired.getWidth())<=2 && std::abs(actual.y-desired.getHeight())<=2;
    }
    Point<int> clientSize() const {
        RECT client{};
        GetClientRect(static_cast<HWND>(surface.getWindowHandle()),&client);
        return {(int)client.right,(int)client.bottom};
    }
    void scaleEditor(float scale) {
        if(scale==canvasScale)return;
        canvasScale=scale;
        editor->setScaleFactor(scale);
    }
    void resizeEditorToScale(float scale,bool requireExactSize) {
        const auto target=(referenceSize.toFloat()*scale).toNearestInt();
        if(!editor->isResizable() || surface.getLocalBounds()==target)return;
        const auto proposed=editor->getLocalArea(&surface,target).withZeroOrigin();
        auto accepted=proposed;
        if(auto* limits=editor->getConstrainer())
            limits->checkBounds(accepted,editor->getLocalBounds(),surface.getLocalBounds(),false,false,true,true);
        // Constraints can also change the origin. Only the dimensions belong to the editor.
        if(!requireExactSize || accepted.withZeroOrigin()==proposed)
            editor->setSize(jmax(1,accepted.getWidth()),jmax(1,accepted.getHeight()));
    }
    void deferRoutingPlacement(const var& item,float scale,bool bypassed,float zoom) {
        pendingPlacement=Placement{item,scale,bypassed,zoom};
        routingAdjusting=true;
        startTimer(40);
    }
    void finishWarmup(){
        stopTimer();
        if(!stage)return;
        if(auto window=static_cast<HWND>(surface.getWindowHandle())){
            SetParent(window,host);
            SetWindowPos(window,nullptr,0,0,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
        }
        DestroyWindow(stage);stage=nullptr;
        if(auto placement=std::exchange(pendingPlacement,std::nullopt))
            place(placement->item,placement->scale,placement->bypassed,placement->zoom);
    }
    void timerCallback() override {
        if(routingAdjusting){
            stopTimer();routingAdjusting=false;
            if(routingProbeSize){
                const auto actual=clientSize();
                const bool changed=std::abs(actual.x-routingProbeSize->x)>2 && std::abs(actual.y-routingProbeSize->y)>2;
                if(!changed && canvasScale<1.f){
                    // Some editors accept a larger client but keep a minimum at their default size.
                    scaleEditor(1.25f);resizeEditorToScale(1.25f,true);
                    routingAdjusting=true;startTimer(40);return;
                }
                routingFixed=!changed;
                routingProbeSize.reset();routingChecked=true;
                if(routingFixed){scaleEditor(1.f);routingMode="fixed";}
            }
            if(auto placement=std::exchange(pendingPlacement,std::nullopt))
                place(placement->item,placement->scale,placement->bypassed,placement->zoom);
            return;
        }
        RECT area{},parked{};
        const auto child=static_cast<HWND>(surface.getWindowHandle());
        if(GetClientRect(child,&area) && GetClientRect(stage,&parked) && (area.right!=parked.right || area.bottom!=parked.bottom))
            SetWindowPos(stage,nullptr,GetSystemMetrics(SM_XVIRTUALSCREEN)-area.right-32,GetSystemMetrics(SM_YVIRTUALSCREEN),
                         area.right,area.bottom,SWP_NOACTIVATE|SWP_NOZORDER);
        lastFrame=captureFrame();
        if(lastFrame.isNotEmpty() || ++warmAttempts>=8)finishWarmup();
    }
    String captureFrame() const {
        auto window=static_cast<HWND>(surface.getWindowHandle());
        RECT area{};
        if(!window || !GetClientRect(window,&area))return {};
        const int w=area.right,h=area.bottom;
        if(w<1 || h<1 || (int64)w*h>16*1024*1024)return {};
        auto dc=CreateCompatibleDC(nullptr);
        if(!dc)return {};
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-h;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
        void* data=nullptr;
        auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
        Image frame;int detailPixels=0;
        if(bitmap && data){
            auto previous=SelectObject(dc,bitmap);
            zeromem(data,(size_t)w*h*4);
            if(PrintWindow(window,dc,PW_CLIENTONLY|PW_RENDERFULLCONTENT)){
                GdiFlush();
                const double scale=jmin(1.,720./jmax(w,h));
                frame=Image(Image::RGB,jmax(1,roundToInt(w*scale)),jmax(1,roundToInt(h*scale)),false,SoftwareImageType{});
                Image::BitmapData dest(frame,Image::BitmapData::writeOnly);
                const auto* pixels=static_cast<const uint32*>(data);
                const auto centre=pixels[(h/2)*w+w/2];
                for(int y=0;y<dest.height;++y){
                    const auto* row=pixels+((int64)y*h/dest.height)*w;
                    for(int x=0;x<dest.width;++x){
                        const auto rgb=row[(int64)x*w/dest.width]&0xffffff;
                        // Some GPU views print only their border around an empty client area.
                        if(x>1 && y>1 && x<dest.width-2 && y<dest.height-2 && ((rgb^centre)&0xf0f0f0))
                            ++detailPixels;
                        dest.setPixelColour(x,y,Colour(0xff000000u|rgb));
                    }
                }
            }
            SelectObject(dc,previous);
        }
        if(bitmap)DeleteObject(bitmap);
        DeleteDC(dc);
        if(detailPixels<jmax(4,frame.getWidth()*frame.getHeight()/2000))return {};
        JPEGImageFormat jpeg; jpeg.setQuality(.82f);
        MemoryOutputStream bytes;
        return jpeg.writeImageToStream(frame,bytes)?Base64::toBase64(bytes.getData(),bytes.getDataSize()):String{};
    }
public:
    void place(const var& item,float scale,bool bypassed,float zoom) {
        // Reparenting the warmed view can renegotiate its size. Apply the
        // canvas scale once the view is attached to its permanent host.
        if(stage || routingAdjusting){
            pendingPlacement=Placement{item,scale,bypassed,zoom};
            return;
        }
        if(canvasScale==1.0f)referenceSize=surface.getLocalBounds();
        const auto requested=rect(item["bounds"]);
        const bool routing=(bool)item["routing"];
        if(routing){
            if(!routingChecked){
                hide();routingMode="preview";
                // Check the actual native client at a different scale while it is hidden.
                scaleEditor(1.f);
                routingProbeSize=clientSize();
                scaleEditor(.75f);
                resizeEditorToScale(.75f,true);
                deferRoutingPlacement(item,scale,bypassed,zoom);
                return;
            }
            if(routingFixed){hide();routingMode="fixed";return;}
            if(scale!=canvasScale){
                hide();routingMode="preview";
                scaleEditor(scale);
                resizeEditorToScale(scale,true);
                deferRoutingPlacement(item,scale,bypassed,zoom);
                return;
            }
            if(!routingSizeMatches(clientSize(),requested)){
                hide();routingMode="preview";return;
            }
        }else if(scale!=canvasScale){
            scaleEditor(scale);
            if(item.hasProperty("panelScale"))resizeEditorToScale(scale,false);
        }
        RECT client{};
        GetClientRect(static_cast<HWND>(surface.getWindowHandle()),&client);
        const auto bounds=requested.withSize(jmin(requested.getWidth(),(int)client.right),
                                             jmin(requested.getHeight(),(int)client.bottom));
        const auto visibleRect=rect(item["clip"]).getIntersection(bounds);
        if (visibleRect.isEmpty()) {hide();return;}
        const auto clip=visibleRect-bounds.getPosition();
        const bool dropping=item["dropHint"].isArray();
        const auto hint=dropping?rect(item["dropHint"])-bounds.getPosition():Rect{};
        const float viewScale=zoom*(float)surface.getPeer()->getPlatformScaleFactor();
        std::vector<Rect> cuts;
        if (const auto* list=item["cuts"].getArray()) for(const auto& v:*list) {
            const auto cut=rect(v).getIntersection(visibleRect);
            if(!cut.isEmpty())cuts.push_back(cut-bounds.getPosition());
        }
        const bool regionChanged=!visible || clip!=lastClip || cuts!=lastCuts || hint!=lastHint || viewScale!=lastViewScale;
        if(regionChanged){
            auto regionFor=[](Rect r){return CreateRectRgn(r.getX(),r.getY(),r.getRight(),r.getBottom());};
            HRGN region=regionFor(clip);
            if(!region){hide();return;}
            for(const auto& cut:cuts) {
                HRGN hole=regionFor(cut);
                if(hole){CombineRgn(region,region,hole,RGN_DIFF);DeleteObject(hole);}
            }
            if(!hint.isEmpty()){
                const int diameter=jmax(1,roundToInt(12.f*viewScale));
                auto hole=CreateRoundRectRgn(hint.getX(),hint.getY(),hint.getRight()+1,hint.getBottom()+1,diameter,diameter);
                if(hole){CombineRgn(region,region,hole,RGN_DIFF);DeleteObject(hole);}
            }
            if(!SetWindowRgn(host,region,TRUE)){DeleteObject(region);hide();return;}
        }
        if(!visible || bounds!=lastBounds){
            SetWindowPos(host,HWND_TOP,bounds.getX(),bounds.getY(),bounds.getWidth(),bounds.getHeight(),
                         SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_NOCOPYBITS|SWP_SHOWWINDOW);
        }
        if(regionChanged || bounds!=lastBounds)
            RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        if(bypassed){
            if(!shade){
                shade=CreateWindowExW(WS_EX_TRANSPARENT|WS_EX_LAYERED|WS_EX_NOACTIVATE,L"STATIC",L"",WS_CHILD|SS_GRAYRECT,
                                      0,0,1,1,host,nullptr,GetModuleHandleW(nullptr),nullptr);
                if(shade)SetLayeredWindowAttributes(shade,0,164,LWA_ALPHA);
            }
            if(shade && (!shaded || bounds!=lastBounds))
                SetWindowPos(shade,HWND_TOP,0,0,bounds.getWidth(),bounds.getHeight(),SWP_NOACTIVATE|SWP_SHOWWINDOW);
        }else if(shade && shaded)ShowWindow(shade,SW_HIDE);
        shaded=bypassed;
        setPassThrough((bool)item["passThrough"],dropping);
        lastHint=hint;lastViewScale=viewScale;
        visible=true;lastBounds=bounds;lastClip=clip;lastCuts=std::move(cuts);
        routingMode=routing?"live":"";
    }
    var size() const {
        RECT client{};
        GetClientRect(static_cast<HWND>(surface.getWindowHandle()),&client);
        const auto base=canvasScale==1.0f?surface.getLocalBounds():referenceSize;
        const auto dpi=surface.getPeer()->getPlatformScaleFactor();
        return object({{"widthPx",jmax(1,(int)client.right)},{"heightPx",jmax(1,(int)client.bottom)},{"hasFrame",lastFrame.isNotEmpty()},
                       {"baseWidthPx",base.getWidth()*dpi},{"baseHeightPx",base.getHeight()*dpi},{"scale",canvasScale},{"generic",generic},
                       {"routingMode",routingMode}});
    }
    bool ownsFocus(HWND focus) const {return focus!=nullptr && (focus==host || IsChild(host,focus));}
    bool contains(HWND hwnd) const {return visible && ownsFocus(hwnd);}
    bool takeActivation(){
        const bool inside=ownsFocus(GetFocus());
        const bool result=clicked || (inside && !focused);
        focused=inside;clicked=false;return result && visible;
    }
private:
    void setPassThrough(bool pass,bool dim) {
        const int alpha=pass?(dim?148:255):-1;
        if(alpha==lastAlpha)return;
        const auto style=GetWindowLongPtrW(host,GWL_EXSTYLE);
        const auto flags=WS_EX_LAYERED|WS_EX_TRANSPARENT;
        SetWindowLongPtrW(host,GWL_EXSTYLE,pass?(style|flags):(style&~flags));
        if(pass)SetLayeredWindowAttributes(host,0,(BYTE)alpha,LWA_ALPHA);
        else RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        lastAlpha=alpha;
    }
    static LRESULT CALLBACK windowProc(HWND h,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data){
        if(msg==WM_MOUSEWHEEL && (LOWORD(w)&MK_CONTROL)){
            // Foreign-thread child views may pass the wheel to this HWND outside WPF's message pump.
            static const UINT wheel=RegisterWindowMessageW(L"SnapshotStudio.CanvasEditor.Wheel");
            if(wheel && PostMessageW(GetParent(h),wheel,w,l))return 0;
        }
        if(msg==WM_PARENTNOTIFY && (LOWORD(w)==WM_LBUTTONDOWN || LOWORD(w)==WM_RBUTTONDOWN)){
            reinterpret_cast<CanvasEditor*>(data)->clicked=true;
        }
        return DefSubclassProc(h,msg,w,l);
    }
    // JUCE applies editor transforms to children of a peer. Native VST views negotiate their own scale.
    struct EditorSurface : public Component {
        std::function<void()> onResize;
        EditorSurface(){setOpaque(true);}
        void paint(Graphics& g) override {g.fillAll(findColour(ResizableWindow::backgroundColourId));}
        void resized() override {if(onResize)onResize();}
        void childBoundsChanged(Component* child) override {
            const auto bounds=child->getBoundsInParent();
            setSize(jmax(1,bounds.getWidth()),jmax(1,bounds.getHeight()));
        }
    } surface;
    struct Placement {
        var item;
        float scale;
        bool bypassed;
        float zoom;
    };
    std::optional<Placement> pendingPlacement;
    std::optional<Point<int>> routingProbeSize;
    std::unique_ptr<AudioProcessorEditor> editor;
    String routingMode;
    bool routingChecked=false,routingAdjusting=false,routingFixed=false;
    float canvasScale=1.0f;
    Rect referenceSize;
    HWND host=nullptr,shade=nullptr,stage=nullptr;
    String lastFrame;
    int warmAttempts=0;
    int lastAlpha=-1;
    Rect lastHint;
    float lastViewScale=0;
    bool shaded=false;
    bool generic=false,visible=false,focused=false,clicked=false;
    Rect lastBounds,lastClip;
    std::vector<Rect> lastCuts;
};

class CanvasEditors : private AsyncUpdater {
    String watchedNode,watchToken;
public:
    ~CanvasEditors() override {cancelPendingUpdate();}
    void watchParameter(const String& id,const String& token){
        watchedNode=id;watchToken=token;
        if(auto it=panels.find(id);it!=panels.end())it->second->takeParameterGesture();
        if(auto it=windows.find(id);it!=windows.end())it->second->takeParameterGesture();
    }
    String nodeForWindow(HWND hwnd) const {
        for(const auto& [id,panel]:panels)if(panel->contains(hwnd))return id;
        return {};
    }
    bool canRouteTransportKey(HWND hwnd) const {
        const bool floating=std::any_of(windows.begin(),windows.end(),[hwnd](const auto& entry){
            const auto window=static_cast<HWND>(entry.second->getWindowHandle());
            return window && (hwnd==window || IsChild(window,hwnd));
        });
        return (floating || nodeForWindow(hwnd).isNotEmpty()) && EditorTransportKeys::canForward(hwnd);
    }
    void open(const std::shared_ptr<Slot>& slot,HWND owner,HWND transportWindow=nullptr){
        require(slot!=nullptr,"The effect is no longer in the graph.");
        require(IsWindow(owner) && GetAncestor(owner,GA_ROOT)==owner,"The RigLoom owner window is unavailable.");
        auto it=windows.find(slot->id);
        if(it==windows.end()){
            // Hosted processors allow one editor per instance. Release the inline view before creating its window.
            panels.erase(slot->id);errors.erase(slot->id);
            auto window=std::make_unique<EffectWindow>(slot,[this]{triggerAsyncUpdate();});
            window->attachToOwner(owner);
            transportKeys.bind(static_cast<HWND>(window->getWindowHandle()), transportWindow);
            it=windows.emplace(slot->id,std::move(window)).first;
        }
        it->second->present();
    }
    void erase(const String& id){windows.erase(id);panels.erase(id);errors.erase(id);}
    void clear(){watchedNode.clear();watchToken.clear();windows.clear();panels.clear();errors.clear();transportKeys.clear();}
    var floatingIds() const {
        Array<var> ids;
        for(const auto& entry:windows)ids.add(entry.first);
        return ids;
    }
    var status() {
        auto sizes=object({});Array<var> changed;String activated;
        var touch;
        const auto collect=[&](const String& id,EditorState& editor){
            if(editor.takeChange())changed.add(id);
            if(id!=watchedNode)return;
            const auto key=editor.takeParameterGesture();
            if(key.isNotEmpty())touch=object({{"node",id},{"key",key},{"token",watchToken}});
        };
        for(auto& [id,panel]:panels){
            sizes.getDynamicObject()->setProperty(id,panel->size());
            collect(id,*panel);
            if(panel->takeActivation())activated=id;
        }
        for(const auto& [id,error]:errors)sizes.getDynamicObject()->setProperty(id,object({{"error",error}}));
        for(auto& [id,window]:windows)collect(id,*window);
        return object({{"sizes",sizes},{"changed",changed},{"activated",activated},{"floating",floatingIds()},{"parameterTouch",touch}});
    }
    var sync(Chain& chain,const var& request,HWND parent,HWND transportWindow=nullptr){
        if(!(bool)request["enabled"]){auto result=status();panels.clear();errors.clear();return result;}
        if((bool)request["park"]){for(auto& [id,panel]:panels)panel->hide();return {};}
        require(IsWindow(parent),"The canvas window is unavailable.");
        const auto* items=request["items"].getArray();
        require(items && items->size()<=Chain::maxSlots,"Invalid canvas editor list.");
        const auto scale=static_cast<float>(request.getProperty("scale",1.0));
        require(std::isfinite(scale) && scale>=0.25f && scale<=4.0f,"Invalid canvas scale.");
        const HWND priorFocus=GetFocus();
        std::set<String> shown;
        auto previews=object({});
        if(const auto* ids=request["cachedFrames"].getArray()){
            for(const auto& key:*ids){
                const auto id=key.toString();
                const auto it=panels.find(id);
                if(it!=panels.end() && it->second->cachedFrame().isNotEmpty())
                    previews.getDynamicObject()->setProperty(id,it->second->cachedFrame());
            }
        }
        for(const auto& item:*items){
            const String id=item["id"].toString();
            auto it=panels.find(id);
            const bool prewarm=(bool)item["prewarm"];
            if((!prewarm && !item["clip"].isArray()) || windows.count(id) || errors.count(id))continue;
            if(it==panels.end()){
                auto slot=chain.findSlot(id);
                if(!slot)continue; // A queued layout can outlive the node it measured.
                try{
                    auto panel=std::make_unique<CanvasEditor>(std::move(slot));
                    panel->attach(parent);
                    transportKeys.bind(panel->windowHandle(), transportWindow);
                    it=panels.emplace(id,std::move(panel)).first;
                }catch(const std::exception& e){errors[id]=String::fromUTF8(e.what());continue;}
            }
            const float panelScale=static_cast<float>(item.getProperty("panelScale",1.0));
            require(std::isfinite(panelScale) && panelScale>=0.25f && panelScale<=4.0f,"Invalid editor scale.");
            if(prewarm){
                it->second->hide();
                previews.getDynamicObject()->setProperty(id,it->second->dropPreview());
            }else{
                if((bool)item["previewReady"])it->second->hide();
                else it->second->place(item,scale*panelScale,(bool)item["bypassed"],scale);
                if((bool)item["capturePreview"])previews.getDynamicObject()->setProperty(id,it->second->dropPreview());
            }
            shown.insert(id);
        }
        for(auto& [id,panel]:panels)if(!shown.count(id))panel->hide();
        // Some plug-ins take keyboard focus from the graph when their child view attaches.
        // Preserve a genuine user focus change that happened before this layout operation.
        const HWND now=GetFocus();
        if(now!=priorFocus && now!=nullptr){
            for(const auto& [id,panel]:panels)if(panel->ownsFocus(now)){
                SetFocus(IsWindow(priorFocus)?priorFocus:nullptr);break;
            }
        }
        auto result=status();result.getDynamicObject()->setProperty("previews",previews);return result;
    }
private:
    void handleAsyncUpdate() override {
        // A DocumentWindow must outlive its own close-button callback.
        for(auto it=windows.begin();it!=windows.end();){
            if(it->second->closeRequested){it->second->dismiss();it=windows.erase(it);}
            else ++it;
        }
    }
    EditorTransportKeys transportKeys;
    std::map<String,std::unique_ptr<EffectWindow>> windows;
    std::map<String,std::unique_ptr<CanvasEditor>> panels;
    std::map<String,String> errors;
};
} // namespace vstools
