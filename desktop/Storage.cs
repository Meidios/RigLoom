using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SnapshotStudio;
internal static class Storage {
    internal const int MaxState = 64 * 1024 * 1024;
    public static void Save(string target, string xml, string? original) {
        if (System.Text.Encoding.UTF8.GetByteCount(xml) > MaxState)
            throw new InvalidDataException("效果链状态超过 64 MiB，无法保存此快照。");
        string staging = target + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try {
            using (var zip = ZipFile.Open(staging, ZipArchiveMode.Create)) {
                using (var writer = new StreamWriter(zip.CreateEntry("chain.xml").Open())) writer.Write(xml);
                // Keep optional media from older snapshots when editing or saving a copy.
                if (original != null && File.Exists(original)) {
                    using var prior = ZipFile.OpenRead(original);
                    foreach (var entry in prior.Entries.Where(e => e.FullName == "preview.json" ||
                        (e.FullName == "media/" + e.Name && e.Name.StartsWith("preview.", StringComparison.Ordinal)))) {
                        using var input = entry.Open();
                        using var output = zip.CreateEntry(entry.FullName, CompressionLevel.NoCompression).Open();
                        input.CopyTo(output);
                    }
                }
            }
            File.Move(staging, target, true);
        } finally { File.Delete(staging); }
    }
    static ZipArchiveEntry Required(ZipArchive zip, string name, long limit) {
        var entries = zip.Entries.Where(e => e.FullName == name).ToArray();
        if (entries.Length != 1 || entries[0].Length <= 0 || entries[0].Length > limit)
            throw new InvalidDataException($"快照条目无效或超出大小限制：{name}");
        return entries[0];
    }
    public static string Read(string path) {
        using var zip = ZipFile.OpenRead(path);
        using var reader = new StreamReader(Required(zip, "chain.xml", MaxState).Open());
        return reader.ReadToEnd();
    }
}
internal static class Library {
    public static readonly string[] Standard = {
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonProgramFiles), "VST3"),
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Programs", "Common", "VST3"),
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "VstPlugins"),
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "Steinberg", "VstPlugins")
    };
    public static LibraryModule[] WithBridge(LibraryModule[] catalog, string? path) {
        if (string.IsNullOrEmpty(path)) return catalog;
        var bridge = new LibraryModule(path, "多效果", "Fx", "Meidios");
        return catalog.Where(m => {
            if (string.Equals(m.Path, path, StringComparison.OrdinalIgnoreCase)) return false;
            var name = Path.GetFileName(m.Path);
            return (m.Vendor != bridge.Vendor && m.Vendor != "Snapshot Tools") || !(name.Equals("RigLoom Bridge Instrument.vst3", StringComparison.OrdinalIgnoreCase)
                || name.Equals("RigLoom.vst3", StringComparison.OrdinalIgnoreCase)
                || name.Equals("RigLoom Bridge.vst3", StringComparison.OrdinalIgnoreCase)
                || name.Equals("Snapshot Recall.vst3", StringComparison.OrdinalIgnoreCase));
        }).Prepend(bridge).ToArray();
    }
    public static LibraryModule[] DisplayModules(LibraryModule[] catalog, bool preferVst3) {
        if (!preferVst3) return catalog;
        var ignoreCase = StringComparer.OrdinalIgnoreCase;
        var hidden = new HashSet<LibraryModule>();
        foreach (var group in catalog.GroupBy(m => Path.GetFileNameWithoutExtension(m.Path).Trim(), ignoreCase)) {
            var modern = group.Where(m => m.Path.EndsWith(".vst3", StringComparison.OrdinalIgnoreCase)).ToArray();
            if (modern.Length == 0 || modern.Length == group.Count()) continue;
            var vendors = group.Select(m => m.Vendor?.Trim()).Where(v => !string.IsNullOrEmpty(v)).Distinct(ignoreCase);
            bool unambiguous = vendors.Take(2).Count() < 2;
            foreach (var legacy in group.Where(m => m.Path.EndsWith(".dll", StringComparison.OrdinalIgnoreCase))) {
                if (unambiguous || modern.Any(m => !string.IsNullOrWhiteSpace(legacy.Vendor) && ignoreCase.Equals(legacy.Vendor.Trim(), m.Vendor?.Trim())))
                    hidden.Add(legacy);
            }
        }
        return catalog.Where(m => !hidden.Contains(m)).ToArray();
    }
    public static string[] Discover(IEnumerable<string> roots, bool legacy, CancellationToken token) {
        var files = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
        var pending = new Stack<string>(roots.Where(Directory.Exists));
        var visited = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        while (pending.TryPop(out var dir)) {
            token.ThrowIfCancellationRequested();
            dir = Path.GetFullPath(dir);
            if (!visited.Add(dir)) continue;
            var options = new EnumerationOptions { RecurseSubdirectories = false, IgnoreInaccessible = true, AttributesToSkip = FileAttributes.ReparsePoint };
            foreach (var path in Directory.EnumerateFileSystemEntries(dir, "*", options)) {
                var ext = Path.GetExtension(path).ToLowerInvariant();
                if (ext == ".vst3" || (legacy && ext == ".dll")) {
                    files.Add(path);
                } else if (Directory.Exists(path)) pending.Push(path);
            }
        }
        return files.OrderBy(Path.GetFileNameWithoutExtension, StringComparer.OrdinalIgnoreCase).ToArray();
    }
}
