using System.Net;
using System.Security.Cryptography;
using System.Text.Json;
using SnapshotStudio;

static void Check(bool condition, string message) {
    if (!condition) throw new InvalidOperationException(message);
}
static async Task Reject<T>(Func<Task> action) where T : Exception {
    try { await action(); }
    catch (T) { return; }
    throw new Exception($"Expected {typeof(T).Name}.");
}
static HttpResponseMessage Json(object value) => new(HttpStatusCode.OK) {
    Content = new StringContent(JsonSerializer.Serialize(value))
};
static ReleaseUpdates Service(Func<Uri, HttpResponseMessage> reply) => new(new HttpClient(new Handler(reply)));
static object Record(string tag, object[]? assets = null, bool draft = false, bool prerelease = false) =>
    new { tag_name = tag, draft, prerelease, body = $"Notes for {tag}", assets = assets ?? [] };

var empty = Service(_ => Json(Array.Empty<object>()));
Check((await empty.Refresh(default)).Count == 0 && empty.LastCheck?.Count == 0, "Empty repository");
var bytes = "Test package"u8.ToArray();
var sha = Convert.ToHexString(SHA256.HashData(bytes));
const string name = "RigLoom-1.10.0-win-x64-Setup.exe";
var url = $"{ReleaseUpdates.Releases}/download/v1.10.0/{name}";
var asset = new { name, browser_download_url = url, state = "uploaded", size = bytes.Length, digest = $"sha256:{sha}" };
var invalidAsset = new { name, browser_download_url = url, state = "uploaded", size = bytes.Length, digest = "sha256:" };
var list = Enumerable.Repeat(Record("v0.1.9", draft: true), 97)
    .Concat([Record("v1.9.0"), Record("v9.0.0", prerelease: true), Record("v1.10.0", [asset])]).ToList();
var service = Service(uri => uri.Query.EndsWith("page=1") ? Json(list) : Json(new[] { Record("v0.2.0"), Record("v1.9.0") }));
var records = await service.CheckAsync(default);
Check(records.Count == 3 && records[0].Label == "v1.10.0" && records[^1].Label == "v0.2.0", "Stable versions, numerical order, pagination and deduplication");
Check(records[0].Package?.AbsoluteUri == url && records[0].Digest == sha, "Official installer");
var incomplete = await Service(_ => Json(new[] { Record("v1.10.0", [invalidAsset]) })).CheckAsync(default);
Check(incomplete[0].Package == null && incomplete[0].Notes.Contains("1.10.0"), "Missing digest preserves history");
await Reject<InvalidDataException>(() => Service(_ => Json(new[] { Record("invalid") })).CheckAsync(default));
await Reject<HttpRequestException>(() => Service(_ => new(HttpStatusCode.TooManyRequests)).CheckAsync(default));
await Reject<HttpRequestException>(() => Service(_ => new(HttpStatusCode.NotFound)).CheckAsync(default));

var dir = Directory.CreateTempSubdirectory("rigloom-update-test-");
var target = Path.Combine(dir.FullName, name);
try {
    var download = Service(uri => {
        if (uri.Host == "github.com") {
            var response = new HttpResponseMessage(HttpStatusCode.Found);
            response.Headers.Location = new Uri("https://release-assets.githubusercontent.com/example.bin");
            return response;
        }
        return new(HttpStatusCode.OK) { Content = new ByteArrayContent(bytes) };
    });
    var status = new ProgressRecorder();
    await download.DownloadAsync(records[0], target, status, default);
    Check(status.Last == 100 && File.ReadAllBytes(target).SequenceEqual(bytes), "Verified download and progress");
    await Reject<InvalidDataException>(() => download.DownloadAsync(records[0] with { Digest = new string('0', 64) }, target, status, default));
    await Reject<InvalidDataException>(() => download.DownloadAsync(records[0] with { Size = bytes.Length + 1 }, target, status, default));
    using var cancel = new CancellationTokenSource();
    await Reject<OperationCanceledException>(() => download.DownloadAsync(records[0], target, new ProgressRecorder(cancel.Cancel), cancel.Token));
    Check(Directory.GetFiles(dir.FullName).Length == 1 && File.ReadAllBytes(target).SequenceEqual(bytes), "Failed or cancelled downloads preserve the verified file");
} finally {
    dir.Delete(true);
}
Console.WriteLine("Release queries, selection, downloads, integrity and cancellation passed.");

sealed class Handler(Func<Uri, HttpResponseMessage> reply) : HttpMessageHandler {
    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token) =>
        Task.FromResult(reply(request.RequestUri!));
}
sealed class ProgressRecorder(Action? reported = null) : IProgress<int> {
    public int Last { get; private set; }
    public void Report(int value) { Last = value; reported?.Invoke(); }
}
