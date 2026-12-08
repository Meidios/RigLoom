using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Threading;

namespace SnapshotStudio;

internal sealed class EditorChild(nint parent) : IDisposable {
    const int CopyData = 0x004a;
    [StructLayout(LayoutKind.Sequential)] struct Packet { public nuint Tag; public int Size; public nint Bytes; }
    [StructLayout(LayoutKind.Sequential)] struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32")] static extern bool GetClientRect(nint window, out Rect rect);
    [DllImport("user32")] static extern bool IsWindow(nint window);
    [DllImport("user32")] static extern bool SetWindowPos(nint hwnd,nint after,int x,int y,int width,int height,uint flags);
    [DllImport("user32")] static extern nint GetAncestor(nint window, uint mode);
    [DllImport("user32", EntryPoint = "MapVirtualKeyW")] static extern uint MapVirtualKey(uint code, uint mode);
    [DllImport("user32", EntryPoint = "PostMessageW")] static extern bool PostMessage(nint window, uint message, nint key, nint data);
    [DllImport("user32", EntryPoint = "SendMessageW")] static extern nint Send(nint window, int msg, nint sender, ref Packet packet);
    HwndSource? source;
    Desk? desk;
    string? reply;
    DispatcherTimer? lifetime;
    public nint Handle => source?.Handle ?? 0;
    public nint Owner => GetAncestor(parent, 2);
    public nint TransportWindow {
        get {
            const uint parentWindow = 1;
            var pluginView = GetAncestor(parent, parentWindow);
            // The VST3 view is a child of the host's attachment window.
            return pluginView == 0 || pluginView == Owner ? 0 : GetAncestor(pluginView, parentWindow);
        }
    }
    public void ForwardTransportSpace() {
        const uint space = 0x20;
        var hostView = TransportWindow;
        if (hostView == 0) return;
        uint key = 1 | (MapVirtualKey(space, 0) << 16);
        if (PostMessage(hostView, 0x0100, (nint)space, unchecked((nint)key)))
            PostMessage(hostView, 0x0101, (nint)space, unchecked((nint)(key | 0xc0000000)));
    }
    public void SetBackground(System.Windows.Media.Color color) {
        if (source?.CompositionTarget is { } target) target.BackgroundColor = color;
    }

    public void Attach() {
        if (!GetClientRect(parent, out var rect)) throw new IOException("The host editor has closed.");
        source = new HwndSource(new HwndSourceParameters("RigLoom workspace") {
            ParentWindow = parent, WindowStyle = 0x56000000, PositionX = 0, PositionY = 0,
            Width = Math.Max(1, rect.Right), Height = Math.Max(1, rect.Bottom), HwndSourceHook = Hook
        });
        source.SizeToContent = SizeToContent.Manual;
        desk = new Desk(this);
        source.RootVisual = desk.DetachLayout();
        FitToParent(source.Handle);
        lifetime = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1) };
        lifetime.Tick += (_, _) => { if (!IsWindow(parent)) Application.Current.Shutdown(); };
        lifetime.Start();
    }
    void FitToParent(nint hwnd) {
        if (!GetClientRect(parent, out var parentRect) || !GetClientRect(hwnd, out var current)) return;
        int width = Math.Max(1, parentRect.Right), height = Math.Max(1, parentRect.Bottom);
        if (current.Right != width || current.Bottom != height) {
            desk?.BeforeEditorViewportResize();
            SetWindowPos(hwnd, 0, 0, 0, width, height, 0x0016); // no move, z-order or activation
        }
    }
    nint Hook(nint hwnd, int msg, nint sender, nint data, ref bool handled) {
        if (msg == 0x8000 + 76) { desk?.RequestHistory(sender != 0); handled = true; }
        if (msg == 0x8000 + 75) { desk?.PresetBrowserClosed(); handled = true; }
        if (msg == 0x8000 + 74) {
            FitToParent(hwnd);
            handled=true;
        }
        if (msg == CopyData && sender == parent && data != 0) {
            var packet = Marshal.PtrToStructure<Packet>(data);
            if (packet.Tag != 0x524c02 || packet.Size < 0 || packet.Size > 4 * Storage.MaxState) return 0;
            reply = Marshal.PtrToStringUTF8(packet.Bytes, packet.Size);
            handled = true; return 1;
        }
        if (msg == 0x8000 + 73) { desk?.RefreshTheme(); handled = true; }
        if (msg == 0x8000 + 72) { FitToParent(hwnd); desk?.ActivateWorkspace(); handled = true; }
        if (msg == 0x8000 + 71) { desk?.RequestExit(); handled = true; }
        if (msg == 2) Application.Current?.Dispatcher.BeginInvoke(() => Application.Current?.Shutdown());
        return 0;
    }
    public string Call(string command) {
        if (!IsWindow(parent) || Handle == 0) throw new IOException("The host editor has closed.");
        var bytes = Encoding.UTF8.GetBytes(command);
        var memory = GCHandle.Alloc(bytes, GCHandleType.Pinned);
        try {
            var packet = new Packet { Tag = 0x524c01, Size = bytes.Length, Bytes = memory.AddrOfPinnedObject() };
            reply = null;
            if (Send(parent, CopyData, Handle, ref packet) == 0 || reply == null) throw new IOException("The host editor disconnected.");
            return reply;
        } finally { memory.Free(); }
    }
    public void Dispose() { lifetime?.Stop(); desk?.DisposeEditor(); source?.Dispose(); }
}
