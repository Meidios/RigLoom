using System.IO;
using System.Text.Json;

namespace SnapshotStudio;

internal enum ScanMode { Incremental, Full }

internal sealed class LibraryStore(string settingsDirectory, string libraryDirectory) {
    // Keep the original profile paths so renaming the application reuses the library and its settings.
    public static LibraryStore ForCurrentUser() => new(
        ProfileDirectory("APPDATA", Environment.SpecialFolder.ApplicationData),
        ProfileDirectory("LOCALAPPDATA", Environment.SpecialFolder.LocalApplicationData));

    private static string ProfileDirectory(string variable, Environment.SpecialFolder fallback) {
        var root = Environment.GetEnvironmentVariable(variable);
        return Path.Combine(root != null && Path.IsPathFullyQualified(root) ? root : Environment.GetFolderPath(fallback), "Snapshot Tool");
    }

    // The native host also reads roots.txt when loading an effect.
    private readonly string rootsFile = Path.Combine(settingsDirectory, "roots.txt");
    private readonly string languageFile = Path.Combine(settingsDirectory, "category-language.txt");
    private readonly string preferVst3File = Path.Combine(settingsDirectory, "prefer-vst3.txt");
    private readonly string catalogFile = Path.Combine(libraryDirectory, "library-index-v1.json");
    internal string MetadataCache => Path.Combine(libraryDirectory, "CategoryCache-v2");

    internal string LogDirectory => Path.Combine(libraryDirectory, "Logs");
    internal string UpdatesDirectory => Path.Combine(libraryDirectory, "Updates");
    private string UpdatePreference => Path.Combine(settingsDirectory, "check-updates.txt");
    internal bool AutoUpdates => File.Exists(UpdatePreference) && File.ReadAllText(UpdatePreference).Trim() == "1";
    internal void SaveAutoUpdates(bool value) => WriteAtomic(UpdatePreference, temp => File.WriteAllText(temp, value ? "1" : "0"));
    internal bool BeginDailyUpdateCheck() {
        if (!AutoUpdates) return false;
        Directory.CreateDirectory(libraryDirectory);
        string marker = Path.Combine(libraryDirectory, "update-last-check.txt");
        try {
            // Multiple DAW tracks can enter Edit Mode at the same time.
            using var file = new FileStream(marker, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            if (file.Length != 0 && File.GetLastWriteTimeUtc(marker) > DateTime.UtcNow.AddDays(-1)) return false;
            file.Position = 0;
            file.WriteByte(1);
            return true;
        } catch (IOException ex) when ((ex.HResult & 0xffff) is 32 or 33) { return false; }
    }
    internal void LogError(string operation, string message) {
        try {
            Directory.CreateDirectory(LogDirectory);
            var now = DateTimeOffset.Now;
            var path = Path.Combine(LogDirectory, $"RigLoom-{now:yyyy-MM-dd}.log");
            File.AppendAllText(path, $"{now:HH:mm:ss zzz}  {operation}  {message.ReplaceLineEndings(" ")}{Environment.NewLine}");
        } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) {
            // Diagnostics must never replace the original error.
        }
    }

    public string[] ReadFolders() => File.Exists(rootsFile) ? File.ReadAllLines(rootsFile) : [];
    public void SaveFolders(string[] folders) => WriteAtomic(rootsFile, temp => File.WriteAllLines(temp, folders));

    public string ReadLanguage() => File.Exists(languageFile) && File.ReadAllText(languageFile).Trim() == "zh" ? "zh" : "en";
    public bool ReadPreferVst3() => !File.Exists(preferVst3File) || File.ReadAllText(preferVst3File).Trim() != "0";
    public void SavePreferVst3(bool enabled) => WriteAtomic(preferVst3File, temp => File.WriteAllText(temp, enabled ? "1" : "0"));
    public void SaveLanguage(string language) {
        if (language is not ("en" or "zh")) throw new ArgumentOutOfRangeException(nameof(language));
        WriteAtomic(languageFile, temp => File.WriteAllText(temp, language));
    }

    public LibraryModule[] ReadCatalog() {
        if (!File.Exists(catalogFile)) return [];
        using var file = new FileStream(catalogFile, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
        var modules = JsonSerializer.Deserialize<LibraryModule[]>(file);
        var paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (modules == null || modules.Any(m => m == null || string.IsNullOrWhiteSpace(m.Path)
            || !Path.IsPathFullyQualified(m.Path) || string.IsNullOrWhiteSpace(m.Category) || !paths.Add(m.Path)))
            throw new InvalidDataException("插件库索引无效。");
        return modules;
    }

    public void SaveCatalog(LibraryModule[] modules, CancellationToken token) =>
        WriteAtomic(catalogFile, temp => {
            using var file = File.Create(temp);
            JsonSerializer.Serialize(file, modules);
            token.ThrowIfCancellationRequested();
        });

    public IDisposable AcquireScanLock() {
        Directory.CreateDirectory(libraryDirectory);
        try {
            return new FileStream(Path.Combine(libraryDirectory, "library-scan.lock"), FileMode.OpenOrCreate,
                FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
        } catch (IOException ex) when ((ex.HResult & 0xffff) is 32 or 33) {
            throw new IOException("另一个 RigLoom 窗口正在扫描插件。", ex);
        }
    }

    private static void WriteAtomic(string path, Action<string> write) {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try { write(temp); File.Move(temp, path, true); }
        finally { File.Delete(temp); }
    }
}
