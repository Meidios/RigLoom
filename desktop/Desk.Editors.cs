using System.IO;
using System.Runtime.InteropServices;
using System.Windows.Input;
using System.Windows.Interop;

namespace SnapshotStudio;

public partial class Desk {
    static readonly int CanvasWheel = RegisterWindowMessage("SnapshotStudio.CanvasEditor.Wheel");
    int editorViewportRevision;
    bool editorViewportParked;

    [StructLayout(LayoutKind.Sequential)] struct PixelPoint { public int X, Y; }
    [DllImport("user32")] static extern bool ScreenToClient(IntPtr hwnd, ref PixelPoint point);

    [DllImport("user32")] static extern bool IsChild(IntPtr parent, IntPtr child);
    [DllImport("user32", CharSet = CharSet.Unicode)] static extern int RegisterWindowMessage(string name);

    internal void BeforeEditorViewportResize() {
        if (!ready || closing || mirrorRuntime) return;
        ++editorViewportRevision;
        if (!editorViewportParked && gate.CurrentCount != 0) {
            try {
                engine.Call(new { cmd = "canvasEditors", enabled = true, park = true });
                editorViewportParked = true;
            } catch (IOException) { /* The host may be closing during the resize. */ }
        }
        Send(new { editorViewportRevision });
    }

    void TrackEditorChanges() {
        if (!openedEditor && !dirty && exportedState == null) {
            exportedName = Label;
            exportedState = (string?)engine.Call(new { cmd = "snapshot", name = exportedName });
        }
        openedEditor = true;
    }

    void InterceptPluginSearch(object sender, KeyEventArgs args) {
        if (args.Key != Key.F || Keyboard.Modifiers != ModifierKeys.Control) return;
        args.Handled = true;
        if (!args.IsRepeat && ready && !closing && !mirrorRuntime && Web.IsEnabled && !ComponentDispatcher.IsThreadModal) {
            // Post the message after the WebView accelerator callback has returned.
            Dispatcher.InvokeAsync(() => Send(new { focusPluginSearch = true }));
        }
    }

    // Native plug-in children receive their own Win32 input, outside the WebView DOM.
    void FilterEditorInput(ref MSG msg, ref bool handled) {
        if (handled || !ready || closing) return;
        const int keyDown = 0x0100, keyUp = 0x0101;
        if ((msg.message is keyDown or keyUp) && msg.wParam == 0x20 && msg.hwnd == host.Handle &&
            !Web.IsKeyboardFocusWithin && Web.IsEnabled && IsEnabled && !ComponentDispatcher.IsThreadModal &&
            Keyboard.Modifiers == ModifierKeys.None) {
            handled = true;
            if (msg.message == keyDown && (msg.lParam.ToInt64() & (1L << 30)) == 0) host.ForwardTransportSpace();
            return;
        }
        if (mirrorRuntime) return;
        const int mouseWheel = 0x020a, control = 0x0008;
        if (msg.message == mouseWheel || (CanvasWheel != 0 && msg.message == CanvasWheel)) {
            long keys = msg.wParam.ToInt64();
            if ((keys & control) == 0 || !IsEnabled || ComponentDispatcher.IsThreadModal || (msg.hwnd != Web.Handle && !IsChild(Web.Handle, msg.hwnd))) return;
            if (msg.message == mouseWheel && (gate.CurrentCount == 0 ||
                string.IsNullOrEmpty((string?)engine.Call(new { cmd = "canvasNodeForWindow", hwnd = msg.hwnd.ToInt64() })))) return;
            long screen = msg.lParam.ToInt64();
            var pt = new PixelPoint { X = unchecked((short)screen), Y = unchecked((short)(screen >> 16)) };
            if (ScreenToClient(Web.Handle, ref pt)) {
                Send(new { canvasWheel = new { x = pt.X, y = pt.Y, delta = unchecked((short)(keys >> 16)) } });
                handled = true;
            }
            return;
        }
        if (msg.message == keyDown && msg.wParam == 0x53 && IsEnabled && !ComponentDispatcher.IsThreadModal) {
            var modifiers = Keyboard.Modifiers;
            if (modifiers == ModifierKeys.Control || modifiers == (ModifierKeys.Control | ModifierKeys.Shift)) {
                bool owned = msg.hwnd == host.Handle ? !Web.IsKeyboardFocusWithin
                    : gate.CurrentCount != 0 && (bool?)engine.Call(new { cmd = "editorTransportKey", hwnd = msg.hwnd.ToInt64() }) == true;
                if (owned) {
                    handled = true;
                    if ((msg.lParam.ToInt64() & (1L << 30)) == 0)
                        Send(new { saveShortcut = modifiers.HasFlag(ModifierKeys.Shift) ? "saveAs" : "save" });
                }
            }
            return;
        }
    }
}
