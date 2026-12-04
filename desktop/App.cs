using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;

namespace SnapshotStudio;
internal static class App {
    [DllImport("kernel32.dll")] private static extern uint SetErrorMode(uint mode);
    [STAThread] static int Main(string[] args) {
        try {
            if (args is ["--inspect" or "--categories", var path, var output]) {
                // Keep loader and crash dialogs out of unattended scanner processes.
                SetErrorMode(0x0001 | 0x0002 | 0x8000);
                using var e = new Engine();
                File.WriteAllText(output, e.Call(new { cmd = args[0] == "--categories" ? "declaredTypes" : "inspect", path })!.ToJsonString());
                return 0;
            }
            if (args is not ["--embedded", var raw] || !long.TryParse(raw, out var parent) || parent == 0) return 2;
            var app = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
            using var view = new EditorChild((nint)parent);
            view.Attach();
            return app.Run();
        } catch (Exception) {
            return 1;
        }
    }
}
internal sealed class Engine : IDisposable {
    [DllImport("SnapshotEngine")] static extern IntPtr studio_open();
    [DllImport("SnapshotEngine")] static extern void studio_close(IntPtr session);
    [DllImport("SnapshotEngine")] static extern IntPtr studio_command(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string json);
    readonly EditorChild? host;
    IntPtr session;
    public Engine(EditorChild? host = null) {
        this.host = host;
        if (host == null) session = studio_open();
    }
    public JsonNode? Call(object request) {
        if (host == null && session == IntPtr.Zero) throw new InvalidOperationException("The audio engine is not running.");
        var command = JsonSerializer.Serialize(request);
        var json = host != null ? host.Call(command) : Marshal.PtrToStringUTF8(studio_command(session, command))!;
        var result = JsonNode.Parse(json)!;
        if (!(bool)result["ok"]!) throw new InvalidDataException((string?)result["error"]);
        return result["data"]?.DeepClone();
    }
    public void Dispose() { if (session != IntPtr.Zero) studio_close(session); session = IntPtr.Zero; }
}
