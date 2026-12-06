#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <windows.h>
#include <utility>

namespace vstools {
class EditorTransportKeys {
public:
    ~EditorTransportKeys() { clear(); }

    void bind(HWND editor, HWND host) {
        DWORD process{};
        GetWindowThreadProcessId(host, &process);
        if (!IsWindow(editor) || process != GetCurrentProcessId() || host == editor || IsChild(editor, host)) return;
        if (!hook) hook = SetWindowsHookExW(WH_GETMESSAGE, filter, nullptr, GetCurrentThreadId());
        if (hook) SetPropW(editor, targetProperty, host);
    }

    void clear() {
        if (hook) UnhookWindowsHookEx(std::exchange(hook, nullptr));
    }

    static void unbind(HWND editor) {
        if (IsWindow(editor)) RemovePropW(editor, targetProperty);
    }

    static bool canForward(HWND window, bool allowClosedCombo = false) {
        GUITHREADINFO info{sizeof(GUITHREADINFO)};
        if (!GetGUIThreadInfo(GetWindowThreadProcessId(window, nullptr), &info) || info.hwndCaret
            || (info.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE))
            || juce::Component::getCurrentlyModalComponent() != nullptr) return false;
        if (auto* focused = juce::Component::getCurrentlyFocusedComponent()) {
            if (auto* text = dynamic_cast<juce::TextInputTarget*>(focused); text && text->isTextInputActive()) {
                const auto peer = focused->getPeer();
                const auto focusWindow = peer ? static_cast<HWND>(peer->getNativeHandle()) : nullptr;
                if (focusWindow && (window == focusWindow || IsChild(focusWindow, window))) return false;
            }
        }
        wchar_t name[128]{};
        if (!GetClassNameW(window, name, 128)) return false;
        const juce::String type(name);
        if (type.equalsIgnoreCase("Edit") || type.startsWithIgnoreCase("RichEdit") || type.equalsIgnoreCase("ComboLBox"))
            return false;
        return !type.startsWithIgnoreCase("ComboBox") ||
               (allowClosedCombo && !SendMessageW(window, CB_GETDROPPEDSTATE, 0, 0));
    }

private:
    inline static constexpr wchar_t targetProperty[] = L"RigLoom.EditorTransportWindow";
    HHOOK hook{};

    static HWND targetFor(HWND window) {
        for (auto ancestor = window; ancestor; ancestor = GetAncestor(ancestor, GA_PARENT))
            if (const auto target = static_cast<HWND>(GetPropW(ancestor, targetProperty))) return target;
        return nullptr;
    }

    static bool route(MSG& message) {
        if ((message.message != WM_KEYDOWN && message.message != WM_KEYUP) || message.wParam != VK_SPACE) return false;
        const auto host = targetFor(message.hwnd);
        if (!host || !IsWindow(host) || !canForward(message.hwnd, true)) return false;
        for (const int key : {VK_CONTROL, VK_MENU, VK_SHIFT, VK_LWIN, VK_RWIN})
            if (GetKeyState(key) < 0) return false;
        constexpr LPARAM repeat = 1L << 30;
        if (message.message == WM_KEYUP || (message.lParam & repeat)) return true;
        const LPARAM down = (message.lParam & 0x01ff0000) | 1;
        if (!PostMessageW(host, WM_KEYDOWN, VK_SPACE, down)) return false;
        PostMessageW(host, WM_KEYUP, VK_SPACE, down | repeat | (1LL << 31));
        return true;
    }

    // Plug-in HWNDs receive keys on the DAW's UI thread, outside the WebView dispatcher.
    static LRESULT CALLBACK filter(int code, WPARAM w, LPARAM l) {
        if (code == HC_ACTION && w == PM_REMOVE) {
            auto& message = *reinterpret_cast<MSG*>(l);
            if (route(message)) {
                message.message = WM_NULL;
                message.wParam = 0;
                message.lParam = 0;
            }
        }
        return CallNextHookEx(nullptr, code, w, l);
    }
};
} // namespace vstools
