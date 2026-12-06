using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SnapshotStudio;

internal static class PluginWorker {
    public static async Task<JsonNode?> Read(string mode, string path, string workDir, CancellationToken token) {
        string output = Path.Combine(workDir, Guid.NewGuid() + ".json");
        token.ThrowIfCancellationRequested();
        using var p = Process.Start(new ProcessStartInfo(Environment.ProcessPath!) {
            UseShellExecute = false, CreateNoWindow = true, ArgumentList = { mode, path, output }
        })!;
        using var job = WorkerJob.Attach(p);
        void StopWorker() {
            if (job != null) job.Dispose();
            else try { p.Kill(); } catch (InvalidOperationException) { }
        }
        using var shutdown = token.Register(StopWorker);
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(TimeSpan.FromSeconds(35));
        try {
            await p.WaitForExitAsync(timeout.Token).ConfigureAwait(false);
            if (p.ExitCode != 0 || !File.Exists(output)) throw new IOException("The plugin did not return category information.");
            return JsonNode.Parse(await File.ReadAllTextAsync(output, token).ConfigureAwait(false));
        } catch (OperationCanceledException) {
            StopWorker();
            token.ThrowIfCancellationRequested();
            throw new IOException("The plugin scan timed out.");
        } finally { File.Delete(output); }
    }
}

internal sealed record ProbeProgress(int Done, int Total, int Cached, int Failed);
internal sealed record ProbeResult(LibraryModule[] Modules, ProbeProgress Progress);
internal sealed class CategoryScanner(string cacheDirectory, Func<string, CancellationToken, Task<JsonNode?>> probe) {
    private sealed record ModuleMetadata(string[] Declarations, string? Vendor);
    private sealed record Entry(string Stamp, ModuleMetadata? Metadata, string? CatalogStamp = null);

    private static string FileStamp(FileInfo file) => file.Length + "-" + file.LastWriteTimeUtc.Ticks;
    private static (string Binary, string Catalog) Fingerprint(string path) {
        if (!Directory.Exists(path)) {
            string stamp = FileStamp(new FileInfo(path));
            return (stamp, stamp);
        }
        var bin = new FileInfo(Path.Combine(path, "Contents", "x86_64-win", Path.GetFileName(path)));
        string binary = bin.Exists ? FileStamp(bin) : Directory.GetLastWriteTimeUtc(path).Ticks.ToString();
        string catalog = binary;
        foreach (string location in new[] { "Contents/Resources/moduleinfo.json", "Contents/moduleinfo.json" }) {
            var manifest = new FileInfo(Path.Combine(path, location));
            catalog += "|" + (manifest.Exists ? FileStamp(manifest) : "");
        }
        return (binary, catalog);
    }
    private static async Task<Entry?> ReadCache(string file, string stamp, CancellationToken token) {
        try {
            if (File.Exists(file)) {
                var entry = JsonSerializer.Deserialize<Entry>(await File.ReadAllTextAsync(file, token));
                if (entry?.Stamp == stamp) return entry;
            }
        } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException) { }
        return null;
    }
    private async Task WriteCache(string file, Entry entry, CancellationToken token) {
        string temp = file + "." + Guid.NewGuid() + ".tmp";
        try {
            Directory.CreateDirectory(cacheDirectory);
            await File.WriteAllTextAsync(temp, JsonSerializer.Serialize(entry), token);
            File.Move(temp, file, true);
        } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) {
            // The in-memory result is still usable when the cache cannot be written.
        } finally { if (File.Exists(temp)) File.Delete(temp); }
    }

    private async Task<(LibraryModule Module, bool Reused)> ReadModule(string path, LibraryModule? previous,
        ScanMode mode, Func<string, LibraryModule> describe, CancellationToken token) {
        var stamp = Fingerprint(path);
        if (mode == ScanMode.Incremental && previous?.Stamp == stamp.Catalog) return (previous, true);

        var module = describe(path);
        string key = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(path.ToUpperInvariant())));
        string cacheFile = Path.Combine(cacheDirectory, key + ".json");
        var cached = mode == ScanMode.Incremental ? await ReadCache(cacheFile, stamp.Binary, token) : null;
        // Legacy caches have no manifest stamp. They can seed the first catalog.
        bool reuse = cached != null && (cached.CatalogStamp == stamp.Catalog || (cached.CatalogStamp == null && previous == null));
        var metadata = reuse ? cached!.Metadata : null;
        if (!reuse) {
            try { metadata = (await probe(path, token))?.Deserialize<ModuleMetadata>(); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException) { }
            await WriteCache(cacheFile, new(stamp.Binary, metadata, stamp.Catalog), token);
        }
        if (metadata?.Declarations is {} tags) {
            string? vendor = metadata.Vendor?.Trim();
            module = PluginCategories.ApplyDeclarations(module, tags) with { Vendor = string.IsNullOrEmpty(vendor) ? module.Vendor : vendor };
        }
        return (module with { Stamp = stamp.Catalog, ReadFailed = metadata?.Declarations == null }, reuse);
    }

    public async Task<ProbeResult> Scan(string[] paths, LibraryModule[] previous, ScanMode mode,
        Func<string, LibraryModule> describe, IProgress<ProbeProgress> progress, CancellationToken token) {
        var known = previous.ToDictionary(m => m.Path, StringComparer.OrdinalIgnoreCase);
        var result = new LibraryModule?[paths.Length];
        int done = 0, cached = 0, failed = 0;
        var options = new ParallelOptions { MaxDegreeOfParallelism = 3, CancellationToken = token };
        await Parallel.ForEachAsync(Enumerable.Range(0, paths.Length), options, async (i, ct) => {
            string path = paths[i];
            known.TryGetValue(path, out var old);
            try {
                var (module, reused) = await ReadModule(path, old, mode, describe, ct);
                result[i] = module;
                if (reused) Interlocked.Increment(ref cached);
            } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) {
                if (File.Exists(path) || Directory.Exists(path)) result[i] = (old ?? new(path, PluginCategories.Uncategorized)) with { Stamp = null, ReadFailed = true };
            }
            if (result[i]?.ReadFailed == true) Interlocked.Increment(ref failed);
            int n = Interlocked.Increment(ref done);
            if (n % 8 == 0 && n < paths.Length) progress.Report(new(n, paths.Length, Volatile.Read(ref cached), Volatile.Read(ref failed)));
        });
        return new(result.OfType<LibraryModule>().ToArray(), new(done, paths.Length, cached, failed));
    }
}
