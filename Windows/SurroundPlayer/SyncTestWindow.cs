// AV sync test window (1.14.0), like the Fire TV's AV Sync Tuning. A dot sweeps across once a second and the circle flashes
// as it reaches the middle line; at that moment, by the picture's clock, a beep plays through the real output (see
// PlayerModel.SyncTest.cs). The slider is the Audio latency setting itself, live: raise it while the beep comes after the
// flash, lower it while the beep comes first. The flash is drawn on CompositionTarget.Rendering from the engine's clock.
using System;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;

namespace SurroundPlayer;

internal static class SyncTestWindow
{
    private static Window? _open;

    public static void Open(PlayerModel model, Action? closed = null)
    {
        if (_open != null) { _open.Activate(); return; }

        // the picture: a track with a middle mark, the sweeping dot, and the flash circle
        const double W = 520, H = 220;
        var canvas = new Canvas { Width = W, Height = H, Background = new SolidColorBrush(Colors.Black) };
        var line = new Rectangle { Width = W - 60, Height = 2, Fill = new SolidColorBrush(Color(0x60, 0x60, 0x60)) };
        Canvas.SetLeft(line, 30); Canvas.SetTop(line, H - 40);
        var mark = new Rectangle { Width = 2, Height = 24, Fill = new SolidColorBrush(Color(0xA0, 0xA0, 0xA0)) };
        Canvas.SetLeft(mark, W / 2 - 1); Canvas.SetTop(mark, H - 52);
        var dot = new Ellipse { Width = 14, Height = 14, Fill = new SolidColorBrush(Colors.White) };
        Canvas.SetTop(dot, H - 46);
        var flash = new Ellipse { Width = 120, Height = 120, Fill = new SolidColorBrush(Colors.White), Opacity = 0 };
        Canvas.SetLeft(flash, W / 2 - 60); Canvas.SetTop(flash, 24);
        var ring = new Ellipse { Width = 120, Height = 120, Stroke = new SolidColorBrush(Color(0x50, 0x50, 0x50)), StrokeThickness = 2 };
        Canvas.SetLeft(ring, W / 2 - 60); Canvas.SetTop(ring, 24);
        var wait = new TextBlock { Text = "Starting…", Foreground = new SolidColorBrush(Colors.Gray) };
        Canvas.SetLeft(wait, 30); Canvas.SetTop(wait, 10);
        foreach (var e in new UIElement[] { line, mark, ring, flash, dot, wait }) canvas.Children.Add(e);

        var slider = new Slider { Minimum = -500, Maximum = 1000, StepFrequency = 5, Value = model.AvOffsetMs, IsThumbToolTipEnabled = false,
                                  Header = "Audio latency" };
        var value = new TextBlock { Width = 72, TextAlignment = TextAlignment.Right, VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 8) };
        var minus = new Button { Content = "−10 ms", VerticalAlignment = VerticalAlignment.Bottom };
        var plus = new Button { Content = "+10 ms", VerticalAlignment = VerticalAlignment.Bottom };
        void Show() => value.Text = $"{model.AvOffsetMs:0} ms";
        slider.ValueChanged += (_, e) => { model.AvOffsetMs = Math.Round(e.NewValue); Show(); };
        minus.Click += (_, _) => slider.Value = Math.Max(slider.Minimum, model.AvOffsetMs - 10);
        plus.Click += (_, _) => slider.Value = Math.Min(slider.Maximum, model.AvOffsetMs + 10);
        Show();
        var row = new Grid { ColumnSpacing = 8 };
        foreach (var c in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto, GridLength.Auto })
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = c });
        row.Children.Add(minus);
        Grid.SetColumn(slider, 1); row.Children.Add(slider);
        Grid.SetColumn(plus, 2); row.Children.Add(plus);
        Grid.SetColumn(value, 3); row.Children.Add(value);

        var help = new TextBlock
        {
            TextWrapping = TextWrapping.Wrap,
            Style = (Style)Application.Current.Resources["CaptionTextBlockStyle"],
            Text = "Watch the circle and listen. If the beep comes after the flash, move the slider right (more latency); if it " +
                   "comes before, move it left. Stop when they happen together: that's the Audio latency used for films. It plays " +
                   "through your current Audio Device and Surround output, so set those first and keep the volume low. What was " +
                   "playing carries on when you close this.",
        };
        var done = new Button { Content = "Done", HorizontalAlignment = HorizontalAlignment.Right, MinWidth = 96,
                                Style = (Style)Application.Current.Resources["AccentButtonStyle"] };
        var stack = new StackPanel { Spacing = 12, Padding = new Thickness(24, 20, 24, 20) };
        stack.Children.Add(new Border { Child = canvas, HorizontalAlignment = HorizontalAlignment.Center, CornerRadius = new CornerRadius(6) });
        stack.Children.Add(row);
        stack.Children.Add(help);
        stack.Children.Add(done);

        var w = ToolWindow.Create("AV sync test · Surround Player", stack, 600, 520, resizable: false);
        done.Click += (_, _) => w.Close();

        void Frame(object? s, object e)
        {
            double t = model.SyncVisualTime;
            if (double.IsNaN(t) || t < 0)
            {
                wait.Visibility = model.SyncTestActive ? Visibility.Visible : Visibility.Collapsed;
                if (!model.SyncTestActive) wait.Text = model.ErrorMessage ?? "Stopped";
                flash.Opacity = 0; dot.Opacity = 0;
                return;
            }
            wait.Visibility = Visibility.Collapsed;
            double ph = (t / PlayerModel.SyncBeepPeriod) % 1.0;                 // 0..1 through each second
            double x = 30 + (W - 60) * ((ph - PlayerModel.SyncBeepAt + 0.5 + 1.0) % 1.0);   // reaches the middle at the beep
            Canvas.SetLeft(dot, x - 7);
            dot.Opacity = 1;
            double since = ph - PlayerModel.SyncBeepAt;                          // seconds after the beep's start (period 1 s)
            flash.Opacity = since >= 0 && since < 0.07 ? 1 : 0;
        }
        CompositionTarget.Rendering += Frame;
        w.Closed += (_, _) =>
        {
            CompositionTarget.Rendering -= Frame;
            _open = null;
            model.StopSyncTest();
            closed?.Invoke();
        };
        _open = w;
        w.Activate();
        model.StartSyncTest();
    }

    public static void CloseIfOpen() => _open?.Close();

    private static Windows.UI.Color Color(byte r, byte g, byte b) => Windows.UI.Color.FromArgb(255, r, g, b);
}
