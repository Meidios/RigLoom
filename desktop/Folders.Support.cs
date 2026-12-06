using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SnapshotStudio;

public partial class Folders {
    private readonly ReleaseUpdates updates;
    private readonly CancellationToken editorLifetime;
    private CancellationTokenSource? download;
    private PublishedRelease? newest;
    private string? downloadedFile;
    private bool checking, closed;

    private void SetHistory(IReadOnlyList<PublishedRelease> records) {
        var history = records.Count == 0 ? new[] { ReleaseUpdates.Installed } : records;
        Versions.ItemsSource = history;
        Versions.SelectedItem = history.FirstOrDefault(r => r.Version == ReleaseUpdates.Running) ?? history[0];
    }
    private void SelectVersion(object sender, SelectionChangedEventArgs e) {
        if (Versions.SelectedItem is PublishedRelease release && NotesScroll != null) {
            ReleaseNotes.Text = release.Notes;
            NotesScroll.ScrollToTop();
        }
    }
    private void SizeUpdatePage(object sender, SizeChangedEventArgs e) => ArrangeUpdatePage();
    private void ArrangeUpdatePage() {
        if (HistoryCard == null || UpdatePage.ActualHeight <= 0) return;
        double available = UpdatePage.ActualHeight;
        double above = UpdateContent.Children.OfType<FrameworkElement>().Where(c => c != HistoryCard).Sum(c => c.DesiredSize.Height);
        bool fit = available >= 380 && available - above >= 160;
        UpdateContent.Height = fit ? available : double.NaN;
        NotesScroll.VerticalScrollBarVisibility = fit ? ScrollBarVisibility.Auto : ScrollBarVisibility.Disabled;
    }
    private void Status(string message) {
        UpdateStatus.Visibility = Visibility.Visible;
        UpdateStatus.Text = message;
        Dispatcher.BeginInvoke(ArrangeUpdatePage, DispatcherPriority.Loaded);
    }
    private void ShowRecords(IReadOnlyList<PublishedRelease> records) {
        SetHistory(records);
        newest = records.FirstOrDefault();
        bool available = newest != null && newest.Version > ReleaseUpdates.Running;
        DownloadButton.Visibility = available && newest!.Package != null ? Visibility.Visible : Visibility.Collapsed;
        ReleaseButton.Visibility = Visibility.Visible;
        string message = newest == null ? "No stable releases are available yet." :
            available ? $"Update available  {ReleaseUpdates.Running} → {newest.Version}" :
            newest.Version == ReleaseUpdates.Running ? "You have the latest stable release." : $"Your version is newer than the latest stable release on GitHub ({newest.Version}).";
        if (available && newest!.Package == null) message += "  Open the release page to see available files.";
        Status(message);
    }
    internal void ReceiveStartupCheck(IReadOnlyList<PublishedRelease> records) {
        if (!closed && !checking && download == null) ShowRecords(records);
    }
    private async void CheckForUpdates(object sender, RoutedEventArgs e) {
        if (checking || download != null) return;
        checking = true;
        CheckButton.IsEnabled = false;
        OpenPackage.Visibility = DownloadButton.Visibility = ReleaseButton.Visibility = Visibility.Collapsed;
        CheckButton.Content = "Checking…";
        Status("Checking GitHub Releases…");
        try {
            var records = await updates.Refresh(editorLifetime);
            if (!closed) ShowRecords(records);
        } catch (Exception ex) {
            if (!closed) {
                newest = null;
                store.LogError("update", ex.Message);
                Status(ex is OperationCanceledException ? "The update check timed out. Try again later." : "Could not check for updates. Try again or open the release page.\n" + ex.Message);
                ReleaseButton.Visibility = Visibility.Visible;
            }
        } finally {
            checking = false;
            CheckButton.Content = "Check for Updates"; CheckButton.IsEnabled = true;
        }
    }
    private async void DownloadUpdate(object sender, RoutedEventArgs e) {
        if (newest?.Package == null || download != null) return;
        var release = newest;
        using var cancel = CancellationTokenSource.CreateLinkedTokenSource(editorLifetime);
        download = cancel;
        DownloadButton.Visibility = OpenPackage.Visibility = Visibility.Collapsed;
        DownloadProgress.Value = 0;
        DownloadProgress.Visibility = CancelDownload.Visibility = Visibility.Visible;
        CheckButton.IsEnabled = false;
        Status($"Downloading {release.Label} · 0%");
        var progress = new Progress<int>(p => {
            if (closed || download != cancel) return;
            DownloadProgress.Value = p;
            UpdateStatus.Text = $"Downloading {release.Label} · {p}%";
        });
        try {
            Directory.CreateDirectory(store.UpdatesDirectory);
            string target = Path.Combine(store.UpdatesDirectory, release.FileName);
            await updates.DownloadAsync(release, target, progress, cancel.Token);
            if (closed) return;
            downloadedFile = target;
            Status($"The installer passed SHA-256 verification. Save your project and close your DAW, then run {release.FileName} and select your existing VST3 folder.");
            OpenPackage.Visibility = Visibility.Visible;
        } catch (Exception ex) {
            if (!closed) {
                if (cancel.IsCancellationRequested) Status("Download canceled.");
                else {
                    store.LogError("download", ex.Message);
                    Status(ex is OperationCanceledException ? "The download timed out. Try again." : "Download failed. Try again or open the release page.\n" + ex.Message);
                }
                DownloadButton.Visibility = Visibility.Visible;
            }
        } finally {
            download = null;
            DownloadProgress.Visibility = CancelDownload.Visibility = Visibility.Collapsed;
            CheckButton.IsEnabled = true;
        }
    }
    private void StopDownload(object sender, RoutedEventArgs e) => download?.Cancel();
    private void OpenHome(object sender, RoutedEventArgs e) => OpenTarget(ReleaseUpdates.Home);
    private void OpenIssues(object sender, RoutedEventArgs e) => OpenTarget(ReleaseUpdates.Issues);
    private void OpenRelease(object sender, RoutedEventArgs e) => OpenTarget(newest?.Page.AbsoluteUri ?? ReleaseUpdates.Releases);
    private void ShowPackage(object sender, RoutedEventArgs e) {
        if (downloadedFile != null) OpenTarget(Path.GetDirectoryName(downloadedFile)!);
    }
    private void OpenLogs(object sender, RoutedEventArgs e) => OpenTarget(store.LogDirectory, true);
    private void OpenTarget(string target, bool createDirectory = false) {
        try {
            if (createDirectory) Directory.CreateDirectory(target);
            Process.Start(new ProcessStartInfo(target) { UseShellExecute = true });
            SettingsError.Text = "";
        } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or Win32Exception or InvalidOperationException) {
            SettingsError.Text = "Could not open the target: " + ex.Message;
        }
    }
}
