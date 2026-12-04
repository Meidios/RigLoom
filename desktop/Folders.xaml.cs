using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media.Imaging;
using Microsoft.Win32;

namespace SnapshotStudio;

public partial class Folders : Window {
    private readonly LibraryStore store;
    private readonly Action<ScanMode> startScan;
    private readonly string initialTheme;
    private readonly Action<string> saveTheme;
    private readonly string initialLanguage;
    private readonly bool initialPreferVst3;
    private readonly bool initialAutoUpdates;
    private string[] savedFolders;
    internal string SelectedLanguage => ChineseLanguage.IsChecked == true ? "zh" : "en";
    internal bool PreferVst3Selected => PreferVst3.IsChecked == true;

    internal Folders(LibraryStore store, string language, Action<ScanMode> startScan, ReleaseUpdates updates, CancellationToken editorLifetime,
        string themeMode, Action<string> saveTheme) {
        this.store = store;
        this.startScan = startScan;
        initialLanguage = language;
        initialTheme = themeMode;
        this.saveTheme = saveTheme;
        this.updates = updates;
        this.editorLifetime = editorLifetime;
        InitializeComponent();
        if (ProductIcon.Source is BitmapFrame { Decoder: { } icon })
            ProductIcon.Source = icon.Frames.MaxBy(frame => frame.PixelWidth);
        FontFamily = new System.Windows.Media.FontFamily(new Uri(AppContext.BaseDirectory),
            "./ui/fonts/#Inter, ./ui/fonts/#Noto Sans SC, Segoe UI, Microsoft YaHei UI");
        LightTheme.IsChecked = themeMode == "light";
        SystemTheme.IsChecked = themeMode == "system";
        DarkTheme.IsChecked = themeMode == "dark";
        initialAutoUpdates = store.AutoUpdates;
        initialPreferVst3 = store.ReadPreferVst3();
        PreferVst3.IsChecked = initialPreferVst3;
        AutomaticUpdates.IsChecked = initialAutoUpdates;
        AboutVersion.Text = $"版本 {ReleaseUpdates.Running}";
        CurrentVersion.Text = $"当前版本  {ReleaseUpdates.Running}";
        LogPath.Text = store.LogDirectory;
        if (updates.LastCheck is { } records) ShowRecords(records);
        else SetHistory([]);
        Closed += (_, _) => { closed = true; download?.Cancel(); };
        MaxWidth = SystemParameters.WorkArea.Width;
        MaxHeight = SystemParameters.WorkArea.Height;
        EnglishLanguage.IsChecked = language != "zh";
        ChineseLanguage.IsChecked = language == "zh";
        Defaults.Text = string.Join("\n", Library.Standard);
        savedFolders = store.ReadFolders();
        foreach (string dir in savedFolders) Paths.Items.Add(dir);
        Paths.SelectionChanged += (_, _) => RemoveButton.IsEnabled = Paths.SelectedIndex >= 0;
        RemoveButton.IsEnabled = false;
    }

    [DllImport("user32")] private static extern int GetWindowLongW(IntPtr hwnd, int index);
    [DllImport("user32")] private static extern int SetWindowLongW(IntPtr hwnd, int index, int value);
    [DllImport("user32")] private static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int w, int h, uint flags);

    protected override void OnSourceInitialized(EventArgs e) {
        base.OnSourceInitialized(e);
        // Keep the native sizing frame and Close button on this modal tool window.
        const int styleIndex = -16, minimizeBox = 0x20000, maximizeBox = 0x10000;
        const uint noSize = 1, noMove = 2, noZOrder = 4, noActivate = 0x10, frameChanged = 0x20;
        var hwnd = new WindowInteropHelper(this).Handle;
        SetWindowLongW(hwnd, styleIndex, GetWindowLongW(hwnd, styleIndex) & ~(minimizeBox | maximizeBox));
        SetWindowPos(hwnd, IntPtr.Zero, 0, 0, 0, 0, noSize | noMove | noZOrder | noActivate | frameChanged);
    }

    internal void SetScanStatus(string text, bool busy) {
        ScanStatus.Text = text;
        ScanStatus.Visibility = text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        IncrementalButton.IsEnabled = FullButton.IsEnabled = !busy;
    }
    private bool FoldersChanged() => !savedFolders.SequenceEqual(Paths.Items.Cast<string>(), StringComparer.OrdinalIgnoreCase);
    private void UpdateFolderHint() {
        PendingFolders.Visibility = FoldersChanged() ? Visibility.Visible : Visibility.Collapsed;
    }
    private void SaveFolderChanges() {
        if (!FoldersChanged()) return;
        var next = Paths.Items.Cast<string>().ToArray();
        store.SaveFolders(next);
        savedFolders = next;
        UpdateFolderHint();
    }

    private void Add(object sender, RoutedEventArgs e) {
        var dialog = new OpenFolderDialog { Title = "选择插件目录" };
        if (dialog.ShowDialog(this) != true) return;
        if (!Paths.Items.Cast<string>().Contains(dialog.FolderName, StringComparer.OrdinalIgnoreCase))
            Paths.SelectedIndex = Paths.Items.Add(dialog.FolderName);
        UpdateFolderHint();
    }
    private void Remove(object sender, RoutedEventArgs e) {
        if (Paths.SelectedIndex >= 0) Paths.Items.RemoveAt(Paths.SelectedIndex);
        UpdateFolderHint();
    }
    private void ScanIncremental(object sender, RoutedEventArgs e) => RequestScan(ScanMode.Incremental);
    private void ScanFull(object sender, RoutedEventArgs e) => RequestScan(ScanMode.Full);
    private void RequestScan(ScanMode mode) {
        try {
            SettingsError.Text = "";
            SaveFolderChanges();
            startScan(mode);
        } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) {
            SettingsError.Text = "无法保存插件目录：" + ex.Message;
        }
    }
    private void Save(object sender, RoutedEventArgs e) {
        try {
            SaveFolderChanges();
            if (SelectedLanguage != initialLanguage) store.SaveLanguage(SelectedLanguage);
            if (PreferVst3Selected != initialPreferVst3) store.SavePreferVst3(PreferVst3Selected);
            bool automatic = AutomaticUpdates.IsChecked == true;
            if (automatic != initialAutoUpdates) store.SaveAutoUpdates(automatic);
            string theme = LightTheme.IsChecked == true ? "light" : SystemTheme.IsChecked == true ? "system" : "dark";
            if (theme != initialTheme) saveTheme(theme);
            DialogResult = true;
        } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException) {
            SettingsError.Text = "无法保存设置：" + ex.Message;
        }
    }
}
