#include "CanvasEditors.h"

using namespace vstools;

void dispatchEditorTestFrame(){
    MSG msg;
    while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    Sleep(1);
}

// Optional integration check. Load exactly the cached class supplied by the caller.
void testCanvasEditor(const String& path,const String& name,int uid,const File& work) {
    AudioPluginFormatManager manager;
    const bool legacy=path.endsWithIgnoreCase(".dll");
    if(legacy)manager.addFormat(new VSTPluginFormat);
    else manager.addFormat(new VST3PluginFormat);
    auto slot=std::make_shared<Slot>();
    slot->type.fileOrIdentifier=path;
    slot->type.name=name;
    slot->type.pluginFormatName=legacy?"VST":"VST3";
    slot->type.uniqueId=uid;
    String error;
    slot->fx=manager.createPluginInstance(slot->type,48000,128,error);
    require(slot->fx!=nullptr,error);
    Component root;
    root.setBounds(35,65,1150,750);
    root.addToDesktop(0);
    root.setVisible(true);
    CanvasEditor panel(slot);
    const auto parent=static_cast<HWND>(root.getWindowHandle());
    panel.attach(parent);
    const auto host=FindWindowExW(parent,nullptr,L"STATIC",L"Snapshot node editor");
    require(host!=nullptr,"Missing canvas child");
    const auto initial=panel.size();
    const int baseW=roundToInt((double)initial["baseWidthPx"]),baseH=roundToInt((double)initial["baseHeightPx"]);
    auto exercise=[&](const char* label,int x,int y,float zoom,float nodeScale=1,Point<int> pendingSize={}){
        const float scale=zoom*nodeScale;
        const int w=pendingSize.x>0?pendingSize.x:roundToInt(baseW*scale);
        const int h=pendingSize.y>0?pendingSize.y:roundToInt(baseH*scale);
        Array<var> bounds{x,y,x+w,y+h};
        Array<var> clip{jmax(0,x),jmax(0,y),jmin(1150,x+w),jmin(750,y+h)};
        auto layout=object({{"bounds",bounds},{"clip",clip},{"panelScale",nodeScale}});
        panel.place(layout,scale,false,zoom);
        const auto until=Time::getMillisecondCounterHiRes()+500;
        while(Time::getMillisecondCounterHiRes()<until){
            MSG msg;
            while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
                TranslateMessage(&msg);DispatchMessageW(&msg);
            }
            Sleep(5);
        }
        const auto status=panel.size();
        const int nativeW=status["widthPx"],nativeH=status["heightPx"];
        RECT area{};GetClientRect(host,&area);
        StringArray log{JSON::toString(status,true),"Host "+String(area.right)+"x"+String(area.bottom)};
        const auto surface=GetWindow(host,GW_CHILD);
        const auto embedded=GetWindow(surface,GW_CHILD);
        require(surface && embedded,"Missing VST3 native view");
        struct Windows {HWND host,surface,embedded;StringArray& log; bool aligned=true;} windows{host,surface,embedded,log};
        EnumChildWindows(host,[](HWND child,LPARAM arg)->BOOL {
            auto& data=*reinterpret_cast<Windows*>(arg);
            RECT r{};GetWindowRect(child,&r); MapWindowPoints(HWND_DESKTOP,data.host,reinterpret_cast<POINT*>(&r),2);
            wchar_t type[128]{}; GetClassNameW(child,type,128);
            data.log.add(String(type)+" "+String(r.left)+","+String(r.top)+" "+String(r.right-r.left)+"x"+String(r.bottom-r.top));
            if((child==data.surface || child==data.embedded) && (r.left!=0 || r.top!=0))data.aligned=false;
            return TRUE;
        },reinterpret_cast<LPARAM>(&windows));
        work.getChildFile(String(label)+".txt").replaceWithText(log.joinIntoString("\n"));
        MemoryOutputStream image;
        if(Base64::convertFromBase64(image,panel.dropPreview()))
            work.getChildFile(String(label)+".jpg").replaceWithData(image.getData(),image.getDataSize());
        require(windows.aligned,String(label)+": embedded VST view moved away from the canvas origin");
        require(area.right==jmin(w,nativeW) && area.bottom==jmin(h,nativeH),
                String(label)+": the native canvas extends past the editor");
        require(std::abs((double)status["baseWidthPx"]-baseW)<1 && std::abs((double)status["baseHeightPx"]-baseH)<1,
                String(label)+": zoom changed the reference size");
    };
    exercise("first",160,90,.65f,1,{224,96});
    exercise("first-zoom",160,90,.65f);
    exercise("full",160,90,1);
    exercise("move",32,40,1);
    exercise("zoom-out",40,80,.65f);
    panel.hide();
    exercise("reshow",-120,-60,.65f);
    exercise("node-grow",40,80,1,1.4f);
    exercise("stale-large",40,80,.65f,1,{1500,950});
    exercise("node-shrink",40,80,1,.48f);
    exercise("combined",40,80,.8f,.6f);
    exercise("restore",40,80,1);
}
