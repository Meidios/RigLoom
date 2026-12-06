using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SnapshotStudio;
internal static class Storage {
    internal const int MaxState = 64 * 1024 * 1024;
    const string PresetInfoEntry = "preset.json";
    const int MaxPresetInfo = 16 * 1024;
    const string SaveConflict = "This preset's effect chain changed elsewhere, or the original version could not be verified. Save a copy to keep your changes.";

    public static string Save(string target, string xml, string? original, string expectedRevision) {
        if (System.Text.Encoding.UTF8.GetByteCount(xml) > MaxState)
            throw new InvalidDataException("The effect chain exceeds the 64 MiB snapshot limit.");
        string staging = target + "." + Guid.NewGuid().ToString("N") + ".tmp";
        using var writerMutex = new Mutex(false, @"Local\RigLoom.PresetWrite");
        try {
            if (!writerMutex.WaitOne(TimeSpan.FromSeconds(10))) throw new IOException("The preset is being saved. Try again in a moment.");
        } catch (AbandonedMutexException) { /* The previous owner exited, and this writer now holds the mutex. */ }
        bool replacingOriginal = string.Equals(target, original, StringComparison.OrdinalIgnoreCase);
        try {
            var before = replacingOriginal ? GetStamp(target) : null;
            if (replacingOriginal && (before == null || expectedRevision.Length == 0))
                throw new IOException(SaveConflict);
            string revision;
            using (var prior = original != null && File.Exists(original) ? ZipFile.OpenRead(original) : null) {
                if (replacingOriginal) {
                    if (prior == null) throw new IOException(SaveConflict);
                    using var chain = Required(prior, "chain.xml", MaxState).Open();
                    if (!Convert.ToHexString(SHA256.HashData(chain)).Equals(expectedRevision, StringComparison.OrdinalIgnoreCase))
                        throw new IOException(SaveConflict);
                }
                using var zip = ZipFile.Open(staging, ZipArchiveMode.Create);
                using var digest = SHA256.Create();
                using (var writer = new StreamWriter(new CryptoStream(zip.CreateEntry("chain.xml").Open(), digest, CryptoStreamMode.Write)))
                    writer.Write(xml);
                revision = Convert.ToHexString(digest.Hash!);
                // Keep optional preset metadata and media when editing or saving a copy.
                if (prior != null) {
                    foreach (var entry in prior.Entries.Where(e => e.FullName == PresetInfoEntry || e.FullName == "preview.json" ||
                        (e.FullName == "media/" + e.Name && e.Name.StartsWith("preview.", StringComparison.Ordinal)))) {
                        using var output = zip.CreateEntry(entry.FullName, CompressionLevel.NoCompression).Open();
                        if (!replacingOriginal && entry.FullName == PresetInfoEntry && ReadPresetInfo(entry) is { } metadata && metadata.Remove("name")) {
                            using var writer = new Utf8JsonWriter(output);
                            metadata.WriteTo(writer);
                        } else {
                            using var input = entry.Open();
                            input.CopyTo(output);
                        }
                    }
                }
            }
            if (replacingOriginal && GetStamp(target) != before) throw new IOException(SaveConflict);
            File.Move(staging, target, true);
            return revision;
        } catch (InvalidDataException ex) when (replacingOriginal) {
            throw new IOException(SaveConflict, ex);
        } finally {
            writerMutex.ReleaseMutex();
            File.Delete(staging);
        }
    }
    static (long Length, DateTime Written, DateTime Created)? GetStamp(string path) {
        var file = new FileInfo(path);
        return file.Exists ? (file.Length, file.LastWriteTimeUtc, file.CreationTimeUtc) : null;
    }
    static ZipArchiveEntry Required(ZipArchive zip, string name, long limit) {
        var entries = zip.Entries.Where(e => e.FullName == name).ToArray();
        if (entries.Length != 1 || entries[0].Length <= 0 || entries[0].Length > limit)
            throw new InvalidDataException($"Invalid or oversized snapshot entry: {name}");
        return entries[0];
    }
    static JsonObject? ReadPresetInfo(ZipArchiveEntry? entry) {
        if (entry == null || entry.Length <= 0 || entry.Length > MaxPresetInfo) return null;
        try {
            using var stream = entry.Open();
            return JsonNode.Parse(stream) as JsonObject;
        } catch (Exception ex) when (ex is JsonException or InvalidDataException) { return null; }
    }
    public static (string Xml, string Name, string Revision) ReadPreset(string path) {
        using var zip = ZipFile.OpenRead(path);
        var metadata = ReadPresetInfo(zip.GetEntry(PresetInfoEntry));
        var name = metadata?["name"] is JsonValue field && field.TryGetValue<string>(out var text) ? text.Trim() : "";
        using var digest = SHA256.Create();
        using var reader = new StreamReader(new CryptoStream(Required(zip, "chain.xml", MaxState).Open(), digest, CryptoStreamMode.Read));
        var xml = reader.ReadToEnd();
        return (xml, name.Length > 0 ? name : Path.GetFileNameWithoutExtension(path), Convert.ToHexString(digest.Hash!));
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
        var bridge = new LibraryModule(path, "Multi-Effects", "Fx", "Meidios");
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
