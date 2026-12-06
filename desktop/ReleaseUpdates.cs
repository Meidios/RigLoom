using System.IO;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace SnapshotStudio;

internal sealed record PublishedRelease(Version Version, string Notes, Uri Page, Uri? Package = null, long Size = 0, string? Digest = null) {
    public string Label => $"v{Version}";
    public string FileName => $"RigLoom-{Version}-win-x64-Setup.exe";
}

internal sealed class ReleaseUpdates(HttpClient? transport = null) {
    internal const string Home = "https://github.com/Meidios/RigLoom";
    internal const string Issues = Home + "/issues";
    internal const string Releases = Home + "/releases";
    private const string Api = "https://api.github.com/repos/Meidios/RigLoom/releases";
    internal static readonly Version Running = new(typeof(ReleaseUpdates).Assembly.GetName().Version!.ToString(3));
    internal static readonly PublishedRelease Installed = new(Running,
        Running == new Version(0, 1, 0)
            ? "In Edit Mode, connect audio and MIDI nodes, adjust modulation mappings, and design the Panel. Click Back to perform or process audio on your DAW track.\n\nSettings includes an offline user guide, update checks, and links for feedback."
            : "Click Check for Updates to get the release notes for this version.",
        new Uri(Releases));
    private static readonly HttpClient Network = new(new HttpClientHandler { AllowAutoRedirect = false });
    private readonly HttpClient client = transport ?? Network;

    internal static PublishedRelease? Parse(JsonElement release) {
        if (release.GetProperty("draft").GetBoolean() || release.GetProperty("prerelease").GetBoolean()) return null;
        var tag = release.GetProperty("tag_name").GetString() ?? "";
        if (!Regex.IsMatch(tag, @"^v?\d+\.\d+\.\d+$") || !Version.TryParse(tag.TrimStart('v'), out var version)) return null;
        string? notes = release.TryGetProperty("body", out var body) ? body.GetString() : null;
        var item = new PublishedRelease(version, string.IsNullOrWhiteSpace(notes) ? "This version has no release notes." : notes.Trim(),
            new Uri($"{Releases}/tag/{tag}"));
        var package = new Uri($"{Releases}/download/{tag}/{item.FileName}");
        foreach (var asset in release.GetProperty("assets").EnumerateArray()) {
            if (asset.GetProperty("name").GetString() != item.FileName || asset.GetProperty("state").GetString() != "uploaded" ||
                asset.GetProperty("browser_download_url").GetString() != package.AbsoluteUri) continue;
            var digest = asset.TryGetProperty("digest", out var hash) ? hash.GetString() : null;
            if (asset.GetProperty("size").TryGetInt64(out long size) && size is > 0 and <= 2147483648L &&
                digest != null && Regex.IsMatch(digest, "^sha256:[a-fA-F0-9]{64}$"))
                return item with { Package = package, Size = size, Digest = digest[7..] };
        }
        return item;
    }
    private Task<IReadOnlyList<PublishedRelease>>? pending;
    internal IReadOnlyList<PublishedRelease>? LastCheck => pending?.IsCompletedSuccessfully == true ? pending.Result : null;
    // Called on the editor dispatcher. A manual check may join the startup check.
    internal Task<IReadOnlyList<PublishedRelease>> Refresh(CancellationToken token) =>
        pending is { IsCompleted: false } ? pending : pending = CheckAsync(token);

    private async Task<HttpResponseMessage> GetAsync(Uri url, CancellationToken token) {
        using var req = new HttpRequestMessage(HttpMethod.Get, url);
        req.Headers.UserAgent.ParseAdd($"RigLoom/{Running}");
        return await client.SendAsync(req, HttpCompletionOption.ResponseHeadersRead, token).ConfigureAwait(false);
    }
    internal async Task<IReadOnlyList<PublishedRelease>> CheckAsync(CancellationToken token) {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(TimeSpan.FromSeconds(25));
        var records = new List<PublishedRelease>();
        int stable = 0;
        for (int page = 1; ; page++) {
            using var response = await GetAsync(new Uri($"{Api}?per_page=100&page={page}"), timeout.Token).ConfigureAwait(false);
            if (response.StatusCode is HttpStatusCode.Forbidden or HttpStatusCode.TooManyRequests)
                throw new HttpRequestException("GitHub is rate-limiting update checks. Try again later.");
            response.EnsureSuccessStatusCode();
            await response.Content.LoadIntoBufferAsync(8 * 1024 * 1024).WaitAsync(timeout.Token).ConfigureAwait(false);
            using var json = JsonDocument.Parse(await response.Content.ReadAsByteArrayAsync(timeout.Token).ConfigureAwait(false));
            foreach (var release in json.RootElement.EnumerateArray()) {
                if (!release.GetProperty("draft").GetBoolean() && !release.GetProperty("prerelease").GetBoolean()) stable++;
                if (Parse(release) is { } item) records.Add(item);
            }
            if (json.RootElement.GetArrayLength() < 100) break;
        }
        if (stable > 0 && records.Count == 0) throw new InvalidDataException("The stable releases on GitHub had no recognizable version numbers.");
        return records.OrderByDescending(r => r.Version).DistinctBy(r => r.Version).ToArray();
    }

    internal async Task DownloadAsync(PublishedRelease item, string target, IProgress<int> progress, CancellationToken token) {
        var url = item.Package ?? throw new InvalidDataException("This release has no verifiable Windows x64 installer.");
        string part = target + "." + Guid.NewGuid().ToString("N") + ".part";
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(TimeSpan.FromMinutes(30));
        try {
            for (int redirects = 0; redirects < 6; redirects++) {
                if (url.Scheme != "https" || !url.IsDefaultPort || url.UserInfo.Length != 0 ||
                    url.Host is not ("github.com" or "release-assets.githubusercontent.com" or "objects.githubusercontent.com"))
                    throw new InvalidDataException("The installer download URL is invalid.");
                using var response = await GetAsync(url, timeout.Token).ConfigureAwait(false);
                if ((int)response.StatusCode is >= 300 and <= 399 && response.Headers.Location is { } next) {
                    url = new Uri(url, next); continue;
                }
                response.EnsureSuccessStatusCode();
                if (response.Content.Headers.ContentLength is long size && size != item.Size) throw new InvalidDataException("The installer size does not match the release record.");
                using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
                await using (var output = new FileStream(part, FileMode.CreateNew, FileAccess.Write, FileShare.None, 131072, true)) {
                    using var input = await response.Content.ReadAsStreamAsync(timeout.Token).ConfigureAwait(false);
                    var buffer = new byte[131072]; long received = 0; int reported = -1;
                    int count;
                    while ((count = await input.ReadAsync(buffer, timeout.Token).ConfigureAwait(false)) != 0) {
                        received += count;
                        if (received > item.Size) throw new InvalidDataException("The download exceeds the size listed in the release record.");
                        hash.AppendData(buffer, 0, count);
                        await output.WriteAsync(buffer.AsMemory(0, count), timeout.Token).ConfigureAwait(false);
                        int percent = (int)(100 * received / item.Size);
                        if (percent != reported) { progress.Report(percent); reported = percent; }
                    }
                    if (received != item.Size || !Convert.ToHexString(hash.GetHashAndReset()).Equals(item.Digest, StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException("The installer failed SHA-256 verification. Download it again.");
                }
                timeout.Token.ThrowIfCancellationRequested();
                File.Move(part, target, true);
                return;
            }
            throw new InvalidDataException("The installer download redirected too many times.");
        } finally { File.Delete(part); }
    }
}
