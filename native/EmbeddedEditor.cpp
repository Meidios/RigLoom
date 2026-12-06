#include "EmbeddedEditor.h"
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include "Chain.h"

using namespace juce;
using namespace vstools;

struct EmbeddedEditor::Peer {
    Command command;
    HWND window{}, child{};
    HANDLE process{};
    DWORD pid{};
    COLORREF background{};
    std::vector<juce::Rectangle<int>> clip;
    static constexpr ULONG_PTR requestTag=0x524c01, replyTag=0x524c02;

    void syncChildBounds() const {
        if(IsWindow(child))PostMessageW(child,WM_APP+74,0,0);
    }

    static LRESULT CALLBACK proc(HWND window,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data) {
        auto& self=*reinterpret_cast<Peer*>(data);
        if (msg==WM_ERASEBKGND) return 1;
        if (msg==WM_PAINT) {
            PAINTSTRUCT paint{};
            auto dc=BeginPaint(window,&paint);
            SetDCBrushColor(dc,self.background);
            FillRect(dc,&paint.rcPaint,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            EndPaint(window,&paint);
            return 0;
        }
        if(msg==WM_SIZE || (msg==WM_SHOWWINDOW && w!=FALSE))self.syncChildBounds();
        if (msg!=WM_COPYDATA) return DefSubclassProc(window,msg,w,l);
        auto sender=reinterpret_cast<HWND>(w);
        DWORD pid{}; GetWindowThreadProcessId(sender,&pid);
        const auto* packet=reinterpret_cast<const COPYDATASTRUCT*>(l);
        if (!packet || packet->dwData!=requestTag || !packet->lpData || packet->cbData>4u*Chain::maxState ||
            !self.command || pid!=self.pid || !pid || GetParent(sender)!=window) return 0;
        if(self.child!=sender){
            self.child=sender;
            // The shell can attach after the host's last WM_SIZE.
            self.syncChildBounds();
        }
        var response;
        try {
            auto request=JSON::parse(String::fromUTF8(static_cast<const char*>(packet->lpData),(int)packet->cbData));
            response=object({{"ok",true},{"data",self.command(request)}});
        } catch(const std::exception& e) {
            response=object({{"ok",false},{"error",String::fromUTF8(e.what())}});
        }
        auto json=JSON::toString(response,true);
        COPYDATASTRUCT reply{replyTag,(DWORD)json.getNumBytesAsUTF8(),const_cast<char*>(json.toRawUTF8())};
        DWORD_PTR received{};
        return SendMessageTimeoutW(sender,WM_COPYDATA,reinterpret_cast<WPARAM>(window),
            reinterpret_cast<LPARAM>(&reply),SMTO_ABORTIFHUNG,5000,&received) && received;
    }
};
EmbeddedEditor::EmbeddedEditor(Command fn) : impl(std::make_unique<Peer>()) { impl->command=std::move(fn); }
EmbeddedEditor::~EmbeddedEditor() {
    if (IsWindow(impl->window)) RemoveWindowSubclass(impl->window,Peer::proc,1);
    setHWND(nullptr);
    if (impl->process) CloseHandle(impl->process);
}
void EmbeddedEditor::start(const File& application, Colour colour) {
    require(application.existsAsFile(),"RigLoom editor files are missing from this VST3 bundle.");
    auto* peer=getPeer();
    require(peer!=nullptr,"The host editor is unavailable.");
    impl->background=RGB(colour.getRed(),colour.getGreen(),colour.getBlue());
    impl->window=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,
        0,0,1,1,static_cast<HWND>(peer->getNativeHandle()),nullptr,GetModuleHandleW(nullptr),nullptr);
    require(impl->window!=nullptr,"Could not attach Edit Mode to the host.");
    setHWND(impl->window);
    require(SetWindowSubclass(impl->window,Peer::proc,1,reinterpret_cast<DWORD_PTR>(impl.get()))!=FALSE,
        "Could not connect the editor.");
    updateHWNDBounds();
    auto path=application.getFullPathName();
    std::wstring line=path.quoted().toWideCharPointer();
    line+=L" --embedded "+std::to_wstring(reinterpret_cast<intptr_t>(impl->window));
    STARTUPINFOW startup{}; startup.cb=sizeof(startup);
    // Inherit the host window station and desktop, including isolated background hosts.
    wchar_t desktop[256]{}; DWORD needed{};
    if (GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof(desktop),&needed))
        startup.lpDesktop=desktop;
    PROCESS_INFORMATION pi{};
    require(CreateProcessW(path.toWideCharPointer(),line.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
        nullptr,application.getParentDirectory().getFullPathName().toWideCharPointer(),&startup,&pi)!=FALSE,
        "Could not start the embedded RigLoom editor.");
    impl->process=pi.hProcess; impl->pid=pi.dwProcessId; CloseHandle(pi.hThread);
}
void EmbeddedEditor::applyTheme(bool dark, Colour background) {
    impl->background=RGB(background.getRed(),background.getGreen(),background.getBlue());
    if (IsWindow(impl->window)) InvalidateRect(impl->window,nullptr,FALSE);
    if (IsWindow(impl->child)) PostMessageW(impl->child,WM_APP+73,dark,0);
}
void EmbeddedEditor::clipToCards(const std::vector<juce::Rectangle<int>>& cards){
    RECT client{};
    if(!GetClientRect(impl->window,&client) || client.right<=0 || client.bottom<=0 || getWidth()<=0 || getHeight()<=0)return;
    std::vector<juce::Rectangle<int>> pixels;
    for(const auto& r:cards)pixels.push_back(r.toFloat().transformedBy(AffineTransform::scale(
        float(client.right)/getWidth(),float(client.bottom)/getHeight())).getSmallestIntegerContainer());
    if(pixels==impl->clip)return;
    auto region=CreateRectRgn(0,0,0,0);
    for(const auto& r:pixels){
        auto part=CreateRectRgn(r.getX(),r.getY(),r.getRight(),r.getBottom());
        CombineRgn(region,region,part,RGN_OR);DeleteObject(part);
    }
    if(SetWindowRgn(impl->window,region,TRUE))impl->clip=std::move(pixels);
    else DeleteObject(region);
}
bool EmbeddedEditor::running() const { return impl->process && WaitForSingleObject(impl->process,0)==WAIT_TIMEOUT; }
void EmbeddedEditor::activate(Point<int> viewport) {
    // The hidden child otherwise starts at 1x1 until JUCE makes its HWND visible.
    const float scale=Component::getApproximateScaleFactorForComponent(this)*(float)getPeer()->getPlatformScaleFactor();
    SetWindowPos(impl->window,nullptr,0,0,jmax(1,roundToInt(viewport.x*scale)),
        jmax(1,roundToInt(viewport.y*scale)),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    if (IsWindow(impl->child)) PostMessageW(impl->child,WM_APP+72,0,0);
}
bool EmbeddedEditor::requestExit() { return IsWindow(impl->child) && PostMessageW(impl->child,WM_APP+71,0,0); }
void EmbeddedEditor::presetBrowserClosed() {
    if (IsWindow(impl->child)) PostMessageW(impl->child,WM_APP+75,0,0);
}
void EmbeddedEditor::requestHistory(bool redo) {
    if(IsWindow(impl->child))PostMessageW(impl->child,WM_APP+76,redo,0);
}

void EmbeddedEditor::suspendInput() {
    if(IsWindow(impl->window))EnableWindow(impl->window,FALSE);
}

void EmbeddedEditor::disconnect() { impl->command=nullptr; }
