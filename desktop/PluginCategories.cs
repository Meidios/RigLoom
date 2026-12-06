using System.IO;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace SnapshotStudio;

internal sealed record LibraryModule(string Path, string Category, string? Declaration = null, string? Vendor = null,
    string? Stamp = null, bool ReadFailed = false);

internal static class PluginCategories {
    internal const string Uncategorized = "Uncategorized";
    private const string MultipleCategories = "Multiple Categories";

    // Version 1 indexes stored built-in category labels in Chinese. Normalize them on read.
    private static readonly Dictionary<string, string> legacyLabels = new(StringComparer.Ordinal) {
        ["混响"] = "Reverb", ["延迟"] = "Delay", ["均衡"] = "EQ", ["动态"] = "Dynamics",
        ["滤波"] = "Filter", ["调制"] = "Modulation", ["失真与饱和"] = "Distortion & Saturation",
        ["音高"] = "Pitch", ["立体声与空间"] = "Stereo & Spatial", ["分析与测量"] = "Analysis & Metering",
        ["修复与降噪"] = "Restoration & Noise Reduction", ["多效果"] = "Multi-Effects", ["母带"] = "Mastering",
        ["乐器"] = "Instrument", ["工具"] = "Utility", ["信号发生器"] = "Signal Generator",
        ["离线处理"] = "Offline Processing", ["人声"] = "Vocals", ["多类别模块"] = MultipleCategories,
        ["通用效果器"] = "General Effects", ["未分类"] = Uncategorized, ["鼓"] = "Drum", ["贝斯"] = "Bass",
        ["外部设备"] = "External", ["网络"] = "Network", ["声道转换"] = "Up-Downmix"
    };

    internal static string EnglishLabel(string label) => legacyLabels.GetValueOrDefault(label, label);

    private static readonly (string Label, Regex Keywords)[] categories = {
        Rule("Reverb", @"reverb(?:eration)?|convolution|pro r"),
        Rule("Delay", @"delays?|echo(?:es)?|tape echo|timeless"),
        Rule("EQ", @"eq|equaliz(?:er|ation)|equaliser|pro q"),
        Rule("Dynamics", @"dynamics?|compress(?:or|ion)?|comp|limit(?:er)?|gate|expander|de esser|deesser|transient|pro [clg]"),
        Rule("Filter", @"filters?|lowpass|highpass|bandpass|wah|volcano"),
        Rule("Modulation", @"modulation|chorus|flange[r]?|phase[r]?|tremolo|vibrato|ensemble|ring mod"),
        Rule("Distortion & Saturation", @"distort(?:ion)?|saturat(?:ion|or)|overdrive|fuzz|bitcrush(?:er)?|clipper|waveshaper|saturn"),
        Rule("Pitch", @"pitch(?:shift(?:er)?)?|harmoni[sz]er|octaver|auto tune|formant"),
        Rule("Stereo & Spatial", @"spatial|surround|panner|imager|widener|stereo width"),
        Rule("Analysis & Metering", @"analy[sz](?:er|is)|meters?|metering|loudness|spectrogram|oscilloscope|tuner"),
        Rule("Restoration & Noise Reduction", @"restoration|denois(?:e|er)|de noise|de click|de hum|de crackle"),
        Rule("Multi-Effects", @"multi effects?|multi ?fx|channel strip"),
        Rule("Mastering", @"mastering"),
        Rule("Instrument", @"instrument|synth(?:esizer)?|sampler|drum machine|piano"),
        Rule("Utility", @"tools?|utility|signal generator|gain|trim")
    };
    private static (string, Regex) Rule(string label, string words) =>
        (label, new Regex(@"\b(?:" + words + @")\b", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant));
    private static string? Classify(string text) {
        foreach (var (label, words) in categories)
            if (words.IsMatch(text)) return label;
        return null;
    }
    public static LibraryModule ApplyDeclarations(LibraryModule module, string[] declarations) {
        var labels = new HashSet<string>();
        bool genericEffect = false;
        foreach (string kind in declarations.Distinct()) {
            var tags = kind.Split('|', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries);
            genericEffect |= tags.Any(t => t.ToLowerInvariant() is "effect" or "effects" or "fx");
            if (tags.Contains("Instrument", StringComparer.OrdinalIgnoreCase)) { labels.Add("Instrument"); continue; }
            foreach (var tag in tags) {
                string? label = tag.ToLowerInvariant() switch {
                    "fx" or "effect" or "effects" or "unknown" or "audio module class" or "mono" or "stereo" or "onlyrt" or "onlyoffline" => null,
                    "spacial" => "Stereo & Spatial", "tone generation" or "generator" => "Signal Generator",
                    "pitch shift" => "Pitch", "offline process" => "Offline Processing", "vocals" => "Vocals",
                    _ => Classify(tag) ?? EnglishLabel(tag)
                };
                if (label != null) { labels.Add(label); break; }
            }
        }
        string category = labels.Count switch { > 1 => MultipleCategories, 1 => labels.First(),
            _ => genericEffect && module.Category == Uncategorized ? "General Effects" : module.Category };
        return module with { Category = category, Declaration = string.Join(" / ", declarations.Where(d => d.Length > 0).Distinct()) };
    }
    // An existing REAPER install may already have catalogued older single-file VSTs.
    public static (Dictionary<string,string> Categories, Dictionary<string,string> Vendors) ReadReaperTags() {
        var categories = new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
        var vendors = new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
        var file = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "REAPER", "reaper-fxtags.ini");
        try {
            if (!File.Exists(file)) return (categories, vendors);
            string section = "";
            foreach (var line in File.ReadLines(file)) {
                if (line.StartsWith('[')) { section = line.Trim().ToLowerInvariant(); continue; }
                if (section is not ("[category]" or "[developer]")) continue;
                int split = line.IndexOf('=');
                if (split < 1) continue;
                string key = line[..split];
                string value = line[(split+1)..].Trim();
                if (section == "[developer]") { if (value.Length > 0) vendors[key] = value; }
                else if (value.Split('|').Select(Classify).FirstOrDefault(x => x != null) is string label) categories[key] = label;
            }
        } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        return (categories, vendors);
    }
    public static LibraryModule ForModule(string path, (Dictionary<string,string> Categories, Dictionary<string,string> Vendors) known) {
        var key = Regex.Replace(Path.GetFileName(path), @"[^a-zA-Z0-9.]", "_");
        known.Vendors.TryGetValue(key, out var vendor);
        if (path.EndsWith(".vst3", StringComparison.OrdinalIgnoreCase) && Directory.Exists(path)) {
            foreach (string relative in new[] { "Contents/Resources/moduleinfo.json", "Contents/moduleinfo.json" }) {
                try {
                    var file = new FileInfo(Path.Combine(path, relative));
                    if (!file.Exists || file.Length > 4 * 1024 * 1024) continue;
                    using var stream = file.OpenRead();
                    using var doc = JsonDocument.Parse(stream, new JsonDocumentOptions { AllowTrailingCommas = true, CommentHandling = JsonCommentHandling.Skip });
                    if (doc.RootElement.TryGetProperty("Factory Info", out var factory) && factory.ValueKind == JsonValueKind.Object
                        && factory.TryGetProperty("Vendor", out var company) && company.ValueKind == JsonValueKind.String
                        && company.GetString()?.Trim() is { Length: > 0 } factoryVendor) vendor = factoryVendor;
                    if (!doc.RootElement.TryGetProperty("Classes", out var classes)) continue;
                    var types = new HashSet<string>();
                    foreach (var entry in classes.EnumerateArray()) {
                        if (!entry.TryGetProperty("Category", out var category) || category.GetString() != "Audio Module Class"
                            || !entry.TryGetProperty("Sub Categories", out var tags) || tags.ValueKind != JsonValueKind.Array) continue;
                        foreach (var tag in tags.EnumerateArray()) {
                            if (tag.ValueKind != JsonValueKind.String || Classify(tag.GetString()!) is not string label) continue;
                            types.Add(label);
                            break;
                        }
                    }
                    if (types.Count > 0) return new(path, types.Count == 1 ? types.First() : MultipleCategories, Vendor: vendor);
                } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException) {
                    // Optional manufacturer metadata must not prevent discovery of the module.
                }
            }
        }
        if (known.Categories.TryGetValue(key, out var knownCategory)) return new(path, knownCategory, Vendor: vendor);
        var name = Path.GetFileNameWithoutExtension(path);
        name = Regex.Replace(name, @"(?<=[a-z])(?=[A-Z])|(?<=[A-Za-z])(?=[0-9])|[_\-]+", " ");
        return new(path, Classify(name) ?? Uncategorized, Vendor: vendor);
    }
}
