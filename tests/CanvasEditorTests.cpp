#include "CanvasEditors.h"
#include "EmbeddedEditor.h"
#include <iostream>

using namespace vstools;

void testParameterPicking(const std::shared_ptr<Slot>& slot){
    EditorState editor(slot);
    auto* p=slot->fx->getParameters()[0];
    const auto initial=p->getValue();
    p->setValueNotifyingHost(.6f);
    require(editor.takeChange() && editor.takeParameterGesture().isEmpty(),"Automation cannot select a mapping target");
    writeHostedParameter(*p,initial);
    require(editor.takeParameterGesture().isEmpty(),"Controller writes cannot select a parameter");
    p->beginChangeGesture();p->endChangeGesture();
    require(editor.takeParameterGesture()=="id:gain","Gesture without a value change identifies the hosted parameter");
    require(editor.takeParameterGesture().isEmpty(),"Consume the parameter gesture once");
}

void dispatchEditorTestFrame(){
    MSG msg;
    while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    Sleep(1);
}

void runEmbeddedStartupChild(const String& parentHandle){
    const auto parent=reinterpret_cast<HWND>(static_cast<intptr_t>(parentHandle.getLargeIntValue()));
    const auto child=CreateWindowExW(0,L"STATIC",L"",WS_CHILD,0,0,1,1,parent,nullptr,GetModuleHandleW(nullptr),nullptr);
    require(child!=nullptr,"Create the startup test child");
    require(SetWindowSubclass(child,[](HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR)->LRESULT{
        if(message==WM_COPYDATA)return 1;
        if(message==WM_APP+74){
            RECT viewport{};
            if(GetClientRect(GetParent(window),&viewport))
                SetWindowPos(window,nullptr,0,0,viewport.right,viewport.bottom,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
            return 0;
        }
        return DefSubclassProc(window,message,w,l);
    },1,0)!=FALSE,"Listen for native viewport updates");
    const auto send=[&](const var& request){
        auto json=JSON::toString(request,true);
        COPYDATASTRUCT packet{0x524c01,(DWORD)json.getNumBytesAsUTF8(),const_cast<char*>(json.toRawUTF8())};
        DWORD_PTR received{};
        require(SendMessageTimeoutW(parent,WM_COPYDATA,reinterpret_cast<WPARAM>(child),reinterpret_cast<LPARAM>(&packet),
                                    SMTO_ABORTIFHUNG,3000,&received) && received,"Connect the startup test child");
    };
    send(object({{"cmd","editorBoot"}}));
    RECT client{};
    const auto deadline=Time::getMillisecondCounterHiRes()+2000.;
    do{
        dispatchEditorTestFrame();
        GetClientRect(child,&client);
    }while(client.right<=1 && Time::getMillisecondCounterHiRes()<deadline);
    send(object({{"cmd","startupResult"},{"width",client.right},{"height",client.bottom}}));
    DestroyWindow(child);
}

void testEmbeddedStartup(){
    Component root;
    root.setSize(800,500);root.addToDesktop(0);root.setVisible(true);
    var result;
    EmbeddedEditor view([&](const var& request)->var{
        if(request["cmd"].toString()=="startupResult")result=request;
        return object({});
    });
    root.addChildComponent(view);
    view.setBounds(13,19,624,377);
    view.start(File::getSpecialLocation(File::currentExecutableFile),Colours::black);
    // Resize before dispatching the child's first message, as when activating a warm shell.
    view.activate({624,377});
    const auto deadline=Time::getMillisecondCounterHiRes()+8000.;
    while(!result.isObject() && Time::getMillisecondCounterHiRes()<deadline)dispatchEditorTestFrame();
    RECT expected{};
    require(GetClientRect(static_cast<HWND>(view.getHWND()),&expected) && expected.right>1 && result.isObject() &&
            (int)result["width"]==expected.right && (int)result["height"]==expected.bottom,
            "The initial handshake must replay the viewport size for a late child");
    std::cout<<"PASS: late embedded editor receives the current viewport on first contact.\n";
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
        require(!IsWindowVisible(host) || GetWindow(host,GW_CHILD)!=nullptr,
                String(label)+": empty native host exposed during editor warmup");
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
        require(IsWindowVisible(host) && surface && embedded,"Missing visible native editor");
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
        return Point<int>{nativeW,nativeH};
    };
    exercise("first",160,90,.65f,1,{224,96});
    const auto firstZoomSize=exercise("first-zoom",160,90,.65f);
    exercise("wheel-zoom",170,86,.673626f);
    panel.hide();
    const auto restoredZoomSize=exercise("wheel-restore",160,90,.65f);
    require(restoredZoomSize==firstZoomSize,"Returning to the original canvas scale changed the native editor size");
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
    panel.hide();

    // Exercise the same park/restore messages sent by Routing against a real plug-in.
    Chain chain;
    NodeClipboard clipboard;
    clipboard.nodes.push_back({slot->type,"source",{},false,{0,0}});
    const String id=chain.pasteNodes(clipboard,{0,0},{})["ids"][0].toString();
    CanvasEditors editors;
    Array<var> bounds{12,24,12+baseW,24+baseH};
    auto item=object({{"id",id},{"bounds",bounds},{"clip",bounds}});
    auto layout=object({{"enabled",true},{"items",Array<var>{item}}});
    auto warm=object({{"enabled",true},{"items",Array<var>{object({{"id",id},{"prewarm",true}})}}});
    editors.sync(chain,warm,parent);
    editors.sync(chain,layout,parent);
    editors.sync(chain,object({{"enabled",true},{"items",Array<var>{}}}),parent);
    const auto deadline=Time::getMillisecondCounterHiRes()+3000;
    while(!(bool)editors.status()["sizes"][Identifier(id)]["hasFrame"] && Time::getMillisecondCounterHiRes()<deadline)
        dispatchEditorTestFrame();
    const auto preview=editors.sync(chain,warm,parent)["previews"][Identifier(id)].toString();
    require(preview.isNotEmpty(),"No preview before the editor entered the viewport");
    for(auto child=GetWindow(parent,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
        require(!IsWindowVisible(child),"A cancelled placement exposed a child window after prewarming");
    editors.sync(chain,layout,parent);
    HWND live=nullptr;
    for(auto child=GetWindow(parent,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
        if(editors.nodeForWindow(child)==id){live=child;break;}
    require(live && IsWindowVisible(live),"Missing live panel before motion");
    const auto parked=editors.sync(chain,object({{"enabled",true},{"items",Array<var>{}},{"cachedFrames",Array<var>{id}}}),parent);
    require(!IsWindowVisible(live) && parked["previews"][Identifier(id)].toString().isNotEmpty(),
            "Motion acknowledgement must include the available frame and hide the native window");
    Array<var> moved{80,60,80+baseW,60+baseH};
    item.getDynamicObject()->setProperty("bounds",moved);
    item.getDynamicObject()->setProperty("clip",moved);
    editors.sync(chain,layout,parent);
    RECT restored{};GetWindowRect(live,&restored);MapWindowPoints(HWND_DESKTOP,parent,reinterpret_cast<POINT*>(&restored),2);
    require(IsWindowVisible(live) && restored.left==80 && restored.top==60,"Live panel did not return to its final position");
}
