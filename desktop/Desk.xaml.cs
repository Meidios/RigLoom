using Microsoft.Web.WebView2.Core;
using Microsoft.Win32;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Effects;

namespace SnapshotStudio;
public partial class Desk : Window {
    const string Origin = "https://studio.local";
    readonly string tempDir = Directory.CreateTempSubdirectory("vspst-").FullName;
    readonly string ui = Path.Combine(AppContext.BaseDirectory, "ui");
    readonly ReleaseUpdates updates = new();
    readonly CancellationTokenSource editorLifetime = new();
    readonly Engine engine;
    readonly EditorChild host;
    readonly LibraryStore libraryStore = LibraryStore.ForCurrentUser();
    string suggestedName = "未命名快照";
    readonly SemaphoreSlim gate = new(1, 1);
    readonly JsonNode themes;
    string? project;
    string? exportedState;
    bool openedEditor;
    LibraryModule[] modules = [];
    bool preferVst3 = true;
    LibraryModule[] DisplayedModules => Library.DisplayModules(modules, preferVst3);
    string? bridgePath;
    CancellationTokenSource? categoryScan;
    Folders? settingsWindow;
    string categoryLanguage = "en", scanMessage = "";
    bool dirty, dark, ready, closing;
    bool gpuEnabled;
    TaskCompletionSource? presetBrowserClosed;
    internal void PresetBrowserClosed() => presetBrowserClosed?.TrySetResult();
    string Label => project == null ? suggestedName : Path.GetFileNameWithoutExtension(project);

    internal Desk(EditorChild host) {
        this.host = host;
        engine = new Engine(host);
        themes = JsonNode.Parse(File.ReadAllText(Path.Combine(ui, "theme.json")))!;
        InitializeComponent();
        // WPF file pickers require an initialized owner. Keep this dialog owner hidden.
        ShowInTaskbar = false; ShowActivated = false;
        var owner = new WindowInteropHelper(this) { Owner = host.Owner };
        owner.EnsureHandle();
        ComponentDispatcher.ThreadFilterMessage += FilterEditorInput;
    }
    internal System.Windows.Controls.Grid DetachLayout() {
        Content = null;
        Layout.Resources.MergedDictionaries.Add(Resources);
        Layout.Loaded += InitWeb;
        var appearance = engine.Call(new { cmd = "appearance" })!;
        gpuEnabled=(bool?)appearance["gpu"]??true;
        if(!gpuEnabled)System.Windows.Media.RenderOptions.ProcessRenderMode=System.Windows.Interop.RenderMode.SoftwareOnly;
        ApplyTheme((bool)appearance["dark"]!);
        // WebView2 reads this before its first compositor surface exists.
        Environment.SetEnvironmentVariable("WEBVIEW2_DEFAULT_BACKGROUND_COLOR", Web.DefaultBackgroundColor.ToArgb().ToString("X8"));
        return Layout;
    }
    internal void RequestExit() {
        if (ready) Send(new { exitEdit = true });
        else engine.Call(new { cmd = "exitEdit" });
    }
    internal void RequestHistory(bool redo) {
        if (ready) Send(new { historyShortcut = redo ? "redo" : "undo" });
    }
    internal void DisposeEditor() {
        closing = true;
        editorLifetime.Cancel(); editorLifetime.Dispose(); settingsWindow?.Close();
        ComponentDispatcher.ThreadFilterMessage -= FilterEditorInput;
        categoryScan?.Cancel();
        Web.Dispose(); engine.Dispose(); Close();
        try { Directory.Delete(tempDir, true); } catch (IOException) { }
    }
    [DllImport("dwmapi")] static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int value, int size);
    internal void ApplyTheme(bool useDark) {
        if (closing) return;
        dark = useDark;
        var colors = themes[dark ? "dark" : "light"]!.AsObject();
        foreach (var (key, val) in colors) {
            var hex = (string)val!;
            if (hex.Length == 9) hex = "#" + hex[7..] + hex[1..7]; // CSS RGBA to WPF ARGB.
            Resources[key] = new SolidColorBrush((Color)ColorConverter.ConvertFromString(hex));
        }
        // Settings and its popups resolve these brushes again on each theme change.
        Brush Material(string flat, string top, string bottom, string? middle = null) {
            Color Tone(string key) => ((SolidColorBrush)Resources[key]).Color;
            if (!dark || SystemParameters.HighContrast) return (Brush)Resources[flat];
            var fill = new LinearGradientBrush(Tone(top), Tone(bottom), new Point(0, 0), new Point(1, 1));
            if (middle != null) fill.GradientStops.Add(new GradientStop(Tone(middle), .46));
            fill.Freeze();
            return fill;
        }
        Resources["raisedFace"] = Material("card", "surfaceTop", "surfaceBottom", "surfaceBase");
        Resources["cardFace"] = Material("panel", "surfaceTop", "surfaceBottom", "surfaceBase");
        Resources["surfaceRim"] = Material("edge", "surfaceHighlight", "surfaceShadow");
        Resources["buttonRim"] = Material("border", "surfaceHighlight", "surfaceShadow");
        Resources["wellFace"] = Material("canvas", "surfaceShadow", "surfaceWell");
        Resources["wellRim"] = Material("edge", "surfaceShadow", "border");
        Resources["hoverFace"] = Material("hover", "hover", "surfaceBase");
        Resources["pressedFace"] = Material("pressed", "surfaceShadow", "surfaceWell");
        Resources["selectedFace"] = Material("edge", "surfaceWell", "panel");
        if (dark && !SystemParameters.HighContrast) {
            var lift = new DropShadowEffect { Color = ((SolidColorBrush)Resources["surfaceShadow"]).Color,
                Opacity = .85, BlurRadius = 5, ShadowDepth = 3, Direction = 315 };
            lift.Freeze();
            Resources["surfaceLift"] = lift;
        } else Resources.Remove("surfaceLift");
        var background = ((SolidColorBrush)Resources["bg"]).Color;
        Web.DefaultBackgroundColor = System.Drawing.Color.FromArgb(255, background.R, background.G, background.B);
        host.SetBackground(background);
        Layout.Background = (SolidColorBrush)Resources["bg"];
        int value = dark ? 1 : 0;
        ApplyCaption(this, value);
        if (settingsWindow != null) ApplyCaption(settingsWindow, value);
        if (ready) Send(new { theme = colors, dark });
    }
    internal void ApplyCaption(Window window) => ApplyCaption(window, dark ? 1 : 0);
    void ApplyCaption(Window window, int value) {
        var hwnd = new WindowInteropHelper(window).Handle;
        if (hwnd == IntPtr.Zero) return;
        if (DwmSetWindowAttribute(hwnd, 20, ref value, 4) != 0)
            DwmSetWindowAttribute(hwnd, 19, ref value, 4);
        var color = ((SolidColorBrush)Resources["chrome"]).Color;
        int caption = color.R | (color.G << 8) | (color.B << 16);
        DwmSetWindowAttribute(hwnd, 35, ref caption, 4);
    }
    Task? loadingLibrary;
    bool navigated, mirrorRuntime;
    string WorkspaceUrl => Origin + (mirrorRuntime?"/index.html?sharingan":"/index.html");
    internal void ActivateWorkspace() {
        if (closing || navigated || Web.CoreWebView2 == null) return;
        navigated = true;
        if(!mirrorRuntime)loadingLibrary = LoadLibrary();
        Web.CoreWebView2.Navigate(WorkspaceUrl);
    }
    async void InitWeb(object sender, RoutedEventArgs e) {
        Layout.Loaded -= InitWeb;
        try {
            var cache = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Snapshot Tool", "WebView2");
            var options = new CoreWebView2EnvironmentOptions(gpuEnabled ? "" : "--disable-gpu");
            // WebView instances sharing a profile must use the same graphics flags.
            await Web.EnsureCoreWebView2Async(await CoreWebView2Environment.CreateAsync(null, gpuEnabled?cache:cache+"-software", options));
            var core = Web.CoreWebView2;
            core.SetVirtualHostNameToFolderMapping("studio.local", ui, CoreWebView2HostResourceAccessKind.DenyCors);
            core.Settings.AreDefaultContextMenusEnabled = false;
            core.Settings.IsStatusBarEnabled = false;
            core.Settings.IsZoomControlEnabled = false;
            Web.ZoomFactor = 1;
            core.NewWindowRequested += (_, args) => args.Handled = true;
            core.NavigationStarting += (_, args) => {
                args.Cancel = args.Uri != WorkspaceUrl;
                if (!args.Cancel && ready) engine.Call(new { cmd = "canvasEditors", enabled = false });
            };
            core.ProcessFailed += (_, args) => {
                if (!closing && args.ProcessFailedKind is CoreWebView2ProcessFailedKind.BrowserProcessExited
                    or CoreWebView2ProcessFailedKind.RenderProcessExited) EndFailedView("编辑视图已关闭。可再次进入 Edit Mode。");
            };
            core.WebMessageReceived += Receive;
            var boot = engine.Call(new { cmd = "editorBoot" })!;
            mirrorRuntime=(bool?)boot["sharingan"]==true;
            ApplyTheme((bool)boot["dark"]!);
            if ((bool)boot["active"]!) ActivateWorkspace();
        } catch (Exception ex) { if (!closing) EndFailedView(ex.Message); }
    }
    void EndFailedView(string message) {
        ready = false;
        try { engine.Call(new { cmd = "editorError", message }); }
        catch (IOException) { /* The host already closed the child HWND. */ }
        finally { Application.Current.Shutdown(1); }
    }
    void Send(object payload) { if (!closing) Web.CoreWebView2?.PostWebMessageAsJson(JsonSerializer.Serialize(payload)); }
    async void Receive(object? sender, CoreWebView2WebMessageReceivedEventArgs args) {
        if (args.Source != WorkspaceUrl) return;
        var req = JsonNode.Parse(args.WebMessageAsJson)!.AsObject();
        int id = (int)req["request"]!; string cmd = (string)req["cmd"]!;
        // Let WebView2 finish its callback before a native file picker enters a modal loop.
        await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.Normal);
        if ((cmd is "clock" or "modStatus" or "graphStatus" or "panelMeters" or "canvasEditorStatus") && gate.CurrentCount == 0) { Send(new { id, data = (object?)null }); return; }
        await gate.WaitAsync();
        try {
            if (closing) return;
            var data = await Execute(cmd, req);
            Send(new { id, data });
        } catch (Exception ex) {
            if (cmd is "inspect" or "add" or "open" or "editor") {
                var module = req["path"]?.ToString();
                libraryStore.LogError(module == null ? cmd : $"{cmd} {Path.GetFileName(module)}", ex.Message);
            }
            Send(new { id, error = ex.Message });
        }
        finally { gate.Release(); }
    }
    object State() => new { name = Label, dirty, chain = engine.Call(new { cmd = "chain" }), patch = engine.Call(new { cmd = "patch" }),
        floatingEditors = engine.Call(new { cmd = "floatingEditors" }), modules = DisplayedModules, categoryLanguage, libraryScan = new { text = scanMessage, busy = categoryScan != null } };

    async Task LoadLibrary() {
        bridgePath = (string?)engine.Call(new { cmd = "bridgeModule" });
        try { categoryLanguage = libraryStore.ReadLanguage(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { scanMessage = "读取分类语言失败：" + ex.Message; }
        try { preferVst3 = libraryStore.ReadPreferVst3(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { scanMessage = "读取插件显示设置失败：" + ex.Message; }
        try { modules = await Task.Run(libraryStore.ReadCatalog); }
        catch (Exception ex) when (ex is IOException or InvalidDataException or JsonException or UnauthorizedAccessException) {
            scanMessage = "插件库索引无法读取。点击刷新可重新建库。";
        }
        modules = Library.WithBridge(modules, bridgePath);
    }
    void SetScanStatus(string text, bool busy, bool publishCatalog = false) {
        if (closing) return;
        scanMessage = text;
        settingsWindow?.SetScanStatus(text, busy);
        Send(new { libraryScan = new { text, busy }, modules = publishCatalog ? DisplayedModules : null });
    }
    internal void StartScan(ScanMode mode) {
        if (categoryScan != null || closing) return;
        categoryScan = new CancellationTokenSource();
        _ = ScanLibrary(mode, categoryScan);
    }
    async Task ScanLibrary(ScanMode mode, CancellationTokenSource run) {
        string label = mode == ScanMode.Full ? "全局扫描" : "增量扫描";
        var token = run.Token;
        var progress = new Progress<ProbeProgress>(value => {
            if (categoryScan == run && !token.IsCancellationRequested)
                SetScanStatus($"{label} · {value.Done} / {value.Total} · 已复用 {value.Cached}", true);
        });
        try {
            SetScanStatus(label + " · 正在检查插件目录…", true);
            bool legacy = engine.Call(new { cmd = "formats" })!.ToString().Contains("VST2");
            var roots = Library.Standard.Concat(libraryStore.ReadFolders()).ToArray();
            var updated = await Task.Run(async () => {
                using var lease = libraryStore.AcquireScanLock();
                // Another Studio window may have completed a scan since this window opened.
                LibraryModule[] previous = [];
                if (mode == ScanMode.Incremental) {
                    try { previous = libraryStore.ReadCatalog(); }
                    catch (Exception ex) when (ex is JsonException or InvalidDataException) { /* Rebuild the index from the configured roots. */ }
                }
                var paths = Library.Discover(roots, legacy, token);
                var tags = new Lazy<(Dictionary<string,string>, Dictionary<string,string>)>(PluginCategories.ReadReaperTags);
                var scanner = new CategoryScanner(libraryStore.MetadataCache,
                    (path, ct) => PluginWorker.Read("--categories", path, tempDir, ct));
                var result = await scanner.Scan(paths, previous, mode, path => PluginCategories.ForModule(path, tags.Value), progress, token);
                token.ThrowIfCancellationRequested();
                libraryStore.SaveCatalog(result.Modules, token);
                return result;
            }, token);
            if (token.IsCancellationRequested) return;
            modules = Library.WithBridge(updated.Modules, bridgePath);
            var p = updated.Progress;
            string failed = p.Failed == 0 ? "" : $" · {p.Failed} 个缺少声明";
            SetScanStatus($"{label}完成 · {modules.Length} 个插件 · 已复用 {p.Cached}{failed}", false, true);
        } catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception ex) { libraryStore.LogError("scan", ex.Message); SetScanStatus(label + "未完成：" + ex.Message, false); }
        finally { if (categoryScan == run) categoryScan = null; run.Dispose(); }
    }
    async Task CheckStartupUpdate() {
        try {
            if (!libraryStore.BeginDailyUpdateCheck()) return;
            var records = await updates.Refresh(editorLifetime.Token);
            if (closing) return;
            settingsWindow?.ReceiveStartupCheck(records);
            if (records.FirstOrDefault() is { } newest && newest.Version > ReleaseUpdates.Running)
                Send(new { editorNotice = $"RigLoom {newest.Version} 已发布，可在「设置 → 更新」中下载。" });
        } catch (OperationCanceledException) when (closing) { }
        catch (Exception ex) { if (!closing) libraryStore.LogError("update", ex.Message); }
    }

    async Task<object?> Execute(string cmd, JsonObject req) {
        switch (cmd) {
            case "ready":
                if (!ready) {
                    if(!mirrorRuntime)await (loadingLibrary ??= LoadLibrary());
                    ready = true;
                    if(!mirrorRuntime)_ = CheckStartupUpdate();
                    var context = engine.Call(new { cmd = "editContext" })!;
                    dirty = (bool?)context["dirty"] == true;
                    suggestedName = (string?)context["name"] is { Length: > 0 } title ? title : "未命名快照";
                    project = (string?)context["source"] is { Length: > 0 } source ? source : null;
                }
                Send(new { theme = themes[dark ? "dark" : "light"], dark });
                return State();
            case "editorPresented": case "editorError": case "exitEdit": return engine.Call(req);
            case "settings": SettingsClick(this, new RoutedEventArgs()); return null;
            case "chooseSample": {
                var dialog = new OpenFileDialog { Title = "加载采样", Filter = "Audio (*.wav, *.aif, *.aiff, *.flac, *.ogg)|*.wav;*.aif;*.aiff;*.flac;*.ogg" };
                return dialog.ShowDialog(this) == true ? engine.Call(new { cmd = "importSample", path = dialog.FileName }) : null;
            }
            case "scan": StartScan(ScanMode.Incremental); return null;
            case "inspect": {
                string path = (string)req["path"]!;
                if (!modules.Any(m => string.Equals(m.Path, path, StringComparison.OrdinalIgnoreCase))) throw new InvalidDataException("请先扫描此插件目录。");
                if (string.Equals(path, bridgePath, StringComparison.OrdinalIgnoreCase)) return engine.Call(req);
                return await PluginWorker.Read("--inspect", path, tempDir, CancellationToken.None);
            }
            case "new": case "open": {
                string? path = null;
                if (cmd == "open") {
                    presetBrowserClosed = new(TaskCreationOptions.RunContinuationsAsynchronously);
                    try {
                        engine.Call(new { cmd = "browsePresets" });
                        await presetBrowserClosed.Task.WaitAsync(editorLifetime.Token);
                        var result = engine.Call(new { cmd = "presetChoice" })!;
                        if ((string?)result["created"] is { Length: > 0 } created) {
                            project = created;
                            exportedState = openedEditor ? await Task.Run(() => Storage.Read(created)) : null;
                            dirty = false;
                            Send(new { presetSaved = Label });
                        }
                        path = (string?)result["selected"];
                        if (string.IsNullOrEmpty(path)) return null;
                    } finally { presetBrowserClosed = null; }
                }
                if (!Discard()) return null;
                await Open(path); return State();
            }
            case "save": case "saveAs":
                return await ExportSnapshot(req["acceptedWarnings"], () =>
                    cmd == "save" && project != null ? project : ChooseSavePath());
            case "canvasEditors":
            case "canvasEditorStatus": {
                if (cmd == "canvasEditors" && (bool?)req["enabled"] == true) {
                    // Only the host chooses the HWND that may receive native child windows.
                    req["parent"] = Web.Handle.ToInt64();
                    if (!mirrorRuntime && req["items"] is JsonArray items && items.Any(item => item?["clip"] != null)) TrackEditorChanges();
                }
                var result = engine.Call(req);
                if (result?["changed"] is JsonArray changes && changes.Count > 0) {
                    // Some controllers notify the host when their view attaches, even when the saved audio state is identical.
                    if(!mirrorRuntime)CheckEditorChanges();
                }
                if (result != null) result["dirty"] = dirty;
                return result;
            }
            case "editor": {
                TrackEditorChanges();
                req["owner"] = host.Owner.ToInt64();
                engine.Call(req);
                return engine.Call(new { cmd = "floatingEditors" });
            }
            case "undo": case "redo": {
                var result = engine.Call(req)!;
                dirty = (bool)result["dirty"]!;
                if (!dirty && CheckEditorChanges()) result["dirty"] = true;
                return result;
            }
            case "editPatch": case "controlValue": case "add": case "pasteNodes": case "duplicateNodes": case "remove": case "move": case "bypass": case "parameter": {
                var result = engine.Call(req);
                dirty = true; return result;
            }
            case "snapSample": case "stopSample": case "modGate": case "modStatus": case "graphStatus": case "panelMeters": case "copyNodes": case "patch": case "parameters": return engine.Call(req);
            default: throw new InvalidOperationException("未知操作。");
        }
    }
    string? ChooseSavePath() {
        var dlg = new SaveFileDialog { Title = "快照另存为", Filter = "Effect Chain (*.vspst)|*.vspst", DefaultExt = ".vspst", FileName = Label + ".vspst" };
        if (project != null) dlg.InitialDirectory = Path.GetDirectoryName(project) ?? "";
        return dlg.ShowDialog(this) == true ? dlg.FileName : null;
    }
    async Task<object?> ExportSnapshot(JsonNode? acceptedWarnings, Func<string?> choosePath) {
        var check = engine.Call(new { cmd = "exportConnections" })!;
        var issues = check["issues"]!.AsArray();
        if ((bool)check["blocked"]! || (issues.Count > 0 && !JsonNode.DeepEquals(issues, acceptedWarnings)))
            return new { exportCheck = check };

        var path = choosePath();
        if (path == null) return null;
        if (openedEditor) engine.Call(new { cmd = "canvasEditorStatus" });
        var xml = (string)engine.Call(new { cmd = "snapshot", name = Path.GetFileNameWithoutExtension(path) })!;
        await Task.Run(() => Storage.Save(path, xml, project));
        project = path; engine.Call(new { cmd = "savedFile", source = path }); exportedState = xml; dirty = false;
        return State();
    }
    async Task Open(string? path) {
        if (path != null) path = Path.GetFullPath(path);
        var xml = path == null ? "<VSPST version=\"1\"/>" : await Task.Run(() => Storage.Read(path));
        engine.Call(new { cmd = "restore", source = path ?? "", xml, path = "" });
        project = path; dirty = false; openedEditor = false; exportedState = null;
        suggestedName = "未命名快照";
    }
    bool CheckEditorChanges() {
        if (!openedEditor || dirty || exportedState == null) return false;
        try { dirty = exportedState != (string?)engine.Call(new { cmd = "snapshot", name = Label }); }
        catch (InvalidDataException) { dirty = true; }
        return dirty;
    }
    bool Discard() => !(dirty || CheckEditorChanges()) || MessageBox.Show(this, "放弃当前快照的未保存修改？", "RigLoom",
        MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No) == MessageBoxResult.Yes;
    void SettingsClick(object sender, RoutedEventArgs args) {
        if (!ready || settingsWindow != null) return;
        try {
            var preferences=engine.Call(new {cmd="appearance"})!;
            string themeMode = (string)preferences["mode"]!;
            var dialog = new Folders(libraryStore, categoryLanguage, StartScan, updates, editorLifetime.Token,
                themeMode, mode => ApplyTheme((bool)engine.Call(new { cmd = "setAppearance", mode })!));
            bool previousGpu=(bool?)preferences["gpu"]??true;
            dialog.GpuAcceleration.IsChecked=previousGpu;
            new WindowInteropHelper(dialog).Owner = host.Owner;
            settingsWindow = dialog;
            dialog.Resources.MergedDictionaries.Add(Resources);
            dialog.SourceInitialized += (_, _) => ApplyCaption(dialog, dark ? 1 : 0);
            settingsWindow.SetScanStatus(scanMessage, categoryScan != null);
            if (dialog.ShowDialog() != true)return;
            if ((dialog.GpuAcceleration.IsChecked==true)!=previousGpu)
                engine.Call(new {cmd="setGpu",enabled=dialog.GpuAcceleration.IsChecked==true});
            if (categoryLanguage != dialog.SelectedLanguage || preferVst3 != dialog.PreferVst3Selected) {
                categoryLanguage = dialog.SelectedLanguage;
                preferVst3 = dialog.PreferVst3Selected;
                Send(new { categoryLanguage, modules = DisplayedModules });
            }
        } catch (Exception ex) { MessageBox.Show(this, ex.Message, "设置"); }
        finally { settingsWindow = null; }
    }
}
