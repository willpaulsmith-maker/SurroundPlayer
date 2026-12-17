// --settings-snapshot <dir>: the Settings dialog's sections rendered to PNG (dark, like the app's
// dialog), with loudness switched on so its graph shows. Used by scripts/make_manual.ps1 for the
// manual's screenshots, and to look at the dialog without clicking through it. Only runs with
// SURROUND_DATA_DIR set (a scratch folder), so the user's own settings are never touched.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices.WindowsRuntime;
using System.Threading.Tasks;
using Microsoft.UI;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using SurroundPlayer.Visualizer;

namespace SurroundPlayer;

internal static class SettingsSnapshot
{
    public static async Task RunAsync(string dir)
    {
        if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("SURROUND_DATA_DIR")))
            throw new InvalidOperationException("--settings-snapshot needs SURROUND_DATA_DIR (a scratch folder), so real settings stay untouched");
        Directory.CreateDirectory(dir);

        var bg = new SolidColorBrush(ColorHelper.FromArgb(255, 0x2B, 0x2B, 0x2B));   // the dark dialog's surface
        var host = new Grid { RequestedTheme = ElementTheme.Dark, Background = bg };
        var window = new Window { Content = host, Title = "Surround Player settings snapshot" };
        window.AppWindow.Resize(new Windows.Graphics.SizeInt32(700, 1800));
        var shown = new TaskCompletionSource();
        host.Loaded += (_, _) => shown.TrySetResult();
        window.Activate();
        await shown.Task;

        var model = new PlayerModel(DispatcherQueue.GetForCurrentThread());
        model.LoudEnabled = true;    // scratch settings: show the graph as it runs
        model.LoudListenDb = 50;
        model.LoudFollowVolume = true;
        model.Vocal = true;
        model.Vinyl = true;          // its tone and caption on the graph too
        var dlg = new SettingsDialog(model, host.XamlRoot);
        var scroll = (ScrollViewer)dlg.Content;
        var panel = (StackPanel)scroll.Content;
        scroll.Content = null;

        // split the dialog's one long panel into its sections, at the bold headers
        var strong = Application.Current.Resources["BodyStrongTextBlockStyle"];
        var groups = new List<(string Name, List<UIElement> Items)>();
        foreach (var child in panel.Children.ToList())
        {
            if (child is TextBlock tb && tb.Style == strong) groups.Add((tb.Text, new List<UIElement>()));
            if (groups.Count > 0) groups[^1].Items.Add(child);
        }
        panel.Children.Clear();

        // the files the manual uses; Visualiser, Album Art and Sync go into one picture
        var shots = new (string File, string[] Sections)[]
        {
            ("settings-device", new[] { "Audio Device" }),
            ("settings-surround", new[] { "Surround" }),
            ("settings-upmix", new[] { "Stereo Upmix" }),
            ("settings-vocals", new[] { "Vocals" }),
            ("settings-loudness", new[] { "Loudness" }),
            ("settings-sync", new[] { "Visualiser", "Album Art", "Sync" }),
        };
        foreach (var (file, sections) in shots)
        {
            var stack = new StackPanel { Spacing = 10, Width = 480 };
            foreach (var g in groups.Where(g => sections.Contains(g.Name)))
                foreach (var e in g.Items) stack.Children.Add(e);
            if (stack.Children.Count == 0) continue;
            var card = new Border { Background = bg, Padding = new Thickness(24), Child = stack,
                                    HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Top };
            if (file == "settings-loudness")   // the controls and the graph, without the long explanations under them
                foreach (var sp in stack.Children.OfType<StackPanel>().ToList())
                    foreach (var note in sp.Children.OfType<TextBlock>().ToList()) sp.Children.Remove(note);
            host.Children.Clear();
            var free = new Canvas();   // gives the card its full height: a Grid cuts it off at the window's
            free.Children.Add(card);
            host.Children.Add(free);
            await Task.Delay(400);   // layout, templates and the graph's first draw
            var rtb = new RenderTargetBitmap();
            await rtb.RenderAsync(card, (int)(card.ActualWidth * 2), (int)(card.ActualHeight * 2));
            var px = (await rtb.GetPixelsAsync()).ToArray();
            await SnapshotPng.WriteAsync(Path.Combine(dir, file + ".png"), px, rtb.PixelWidth, rtb.PixelHeight);
            free.Children.Clear();
            stack.Children.Clear();   // the next section reuses nothing, but free the parents
        }
        // the main window with a (made-up) film that has chapters
        var main = new MainWindow(Array.Empty<string>());
        main.AppWindow.Resize(new Windows.Graphics.SizeInt32(1280, 760));
        main.Activate();
        await Task.Delay(1500);
        main.Model.ErrorMessage = null;   // no sound or graphics device on a build machine
        main.Model.ShowSampleChapters();
        await Task.Delay(500);
        main.ShowChapterTip(main.SnapshotSliderWidth * 0.62);
        await Task.Delay(500);
        var shot = new RenderTargetBitmap();
        await shot.RenderAsync(main.SnapshotRoot);
        await SnapshotPng.WriteAsync(Path.Combine(dir, "chapters.png"), (await shot.GetPixelsAsync()).ToArray(), shot.PixelWidth, shot.PixelHeight);
        window.Close();   // last: closing the only window would end the app
    }
}
