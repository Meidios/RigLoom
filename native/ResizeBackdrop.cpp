#include "ResizeBackdrop.h"
#include <windows.h>
#include <commctrl.h>

// DirectComposition keeps presenting the previous frame until the next GPU frame.
// Give newly exposed strips of our own child HWND the current panel background.
struct ResizeBackdrop::Impl {
public:
    ~Impl(){detach();}
    void attach(HWND next) {
        if(next==window)return;
        detach();
        if(next && SetWindowSubclass(next,proc,id(),reinterpret_cast<DWORD_PTR>(this))){
            window=next;GetClientRect(window,&previous);
        }
    }
    void setColour(juce::Colour c){background=RGB(c.getRed(),c.getGreen(),c.getBlue());}
private:
    UINT_PTR id() const {return reinterpret_cast<UINT_PTR>(this);}
    void detach(){if(window)RemoveWindowSubclass(window,proc,id());window=nullptr;}
    static LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR ref){
        auto& self=*reinterpret_cast<Impl*>(ref);
        if(msg==WM_NCDESTROY)self.detach();
        if(msg==WM_WINDOWPOSCHANGED && !(reinterpret_cast<const WINDOWPOS*>(l)->flags&SWP_NOSIZE)){
            RECT size{};GetClientRect(hwnd,&size);
            if(size.right>self.previous.right || size.bottom>self.previous.bottom){
                if(auto dc=GetDCEx(hwnd,nullptr,DCX_CACHE|DCX_CLIPSIBLINGS|DCX_CLIPCHILDREN)){
                    ExcludeClipRect(dc,0,0,self.previous.right,self.previous.bottom);
                    SetDCBrushColor(dc,self.background);
                    FillRect(dc,&size,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                    ReleaseDC(hwnd,dc);
                }
            }
            self.previous=size;
        }
        return DefSubclassProc(hwnd,msg,w,l);
    }
    HWND window{};
    RECT previous{};
    COLORREF background{};
};

ResizeBackdrop::ResizeBackdrop(): impl(std::make_unique<Impl>()) {}
ResizeBackdrop::~ResizeBackdrop()=default;
void ResizeBackdrop::attach(void* handle){impl->attach(static_cast<HWND>(handle));}
void ResizeBackdrop::setColour(juce::Colour colour){impl->setColour(colour);}
