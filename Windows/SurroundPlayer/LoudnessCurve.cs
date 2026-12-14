// The loudness filter's frequency response, drawn under the sliders in Settings ▸ Loudness. The
// curve comes from the engine itself (pc_loudness_curve: the fitted biquads plus the preamp), so it
// shows exactly what the filter does with the current settings. SettingsDialog calls Update() on every change.
using System;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Windows.Foundation;

namespace SurroundPlayer;

public sealed class LoudnessCurve : Grid
{
    private const int N = 160;
    private static readonly double[] Ticks = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    private readonly double[] _f = new double[N], _g = new double[N];
    private readonly double[] _vf = new double[N], _vg = new double[N];
    private bool _haveVinyl;   // the Vinyl feel's tone, drawn dashed when it's on
    private readonly Canvas _canvas = new();
    private readonly PlayerModel _m;
    private bool _have;
    private string? _error;   // why there's no curve (shown on the graph instead of a silent flat line)

    public LoudnessCurve(PlayerModel model)
    {
        _m = model;
        Height = 150;
        Margin = new Thickness(0, 4, 0, 0);
        Children.Add(_canvas);
        SizeChanged += (_, _) => Draw();
        // The settings dialog calls Update() after every loudness change. (Subscribing to
        // PlayerModel.LoudnessChanged on Loaded/Unloaded didn't work: inside the ContentDialog,
        // Unloaded can arrive after Loaded and the subscription was gone, so the graph never moved.)
        Loaded += (_, _) => Update();
    }

    /// Recompute the curve from the model's current settings and redraw.
    public void Update()
    {
        _have = false;
        _error = null;
        try
        {
            // computed as if switched on, so the sliders' effect shows even while it's off (drawn as a preview)
            var l = _m.LoudnessEngine;
            l.enabled = 1;
            _have = Native.pc_loudness_curve(ref l, 48000, N, _f, _g) == N;
            if (!_have) _error = "Curve unavailable (the engine returned nothing)";
            _haveVinyl = false;
            if (_m.Vinyl)
                try { _haveVinyl = Native.pc_vinyl_curve(ref l, 48000, N, _vf, _vg) == N; }
                catch (EntryPointNotFoundException) { }
        }
        catch (DllNotFoundException) { _error = "Curve unavailable: playercore.dll not found"; }
        catch (EntryPointNotFoundException) { _error = "Curve unavailable: this playercore.dll has no pc_loudness_curve"; }
        Draw();
    }

    private Brush Res(string key) => Application.Current.Resources.TryGetValue(key, out var v) && v is Brush b
        ? b : new SolidColorBrush(Microsoft.UI.Colors.Gray);

    private void Draw()
    {
        _canvas.Children.Clear();
        double w = ActualWidth, h = ActualHeight;
        if (w < 80 || h < 60) return;
        var text = Res("TextFillColorSecondaryBrush");
        var grid = Res("ControlStrokeColorDefaultBrush");
        var accent = Res("AccentFillColorDefaultBrush");

        // range: at least -6..+6 dB, widened to whole 5 dB steps around the curve
        double lo = -6, hi = 6;
        if (_have) foreach (var g in _g) { lo = Math.Min(lo, g); hi = Math.Max(hi, g); }
        if (_haveVinyl) foreach (var g in _vg) { lo = Math.Min(lo, g); hi = Math.Max(hi, g); }
        lo = Math.Floor(lo / 5) * 5; hi = Math.Ceiling(hi / 5) * 5;
        const double left = 36, right = 6, top = 6, bottom = 20;
        double pw = w - left - right, ph = h - top - bottom;
        double X(double f) => left + pw * Math.Log(f / 20.0) / Math.Log(1000.0);
        double Y(double db) => top + ph * (hi - db) / (hi - lo);

        void Rule(double x1, double y1, double x2, double y2, Brush b, double t, bool dashed = false)
        {
            var ln = new Line { X1 = x1, Y1 = y1, X2 = x2, Y2 = y2, Stroke = b, StrokeThickness = t };
            if (dashed) ln.StrokeDashArray = new DoubleCollection { 3, 3 };
            _canvas.Children.Add(ln);
        }
        void Label(string s, double x, double y, TextAlignment align)
        {
            var tb = new TextBlock { Text = s, FontSize = 11, Foreground = text, Width = 40, TextAlignment = align };
            Canvas.SetLeft(tb, align == TextAlignment.Right ? x - 40 : align == TextAlignment.Center ? x - 20 : x);
            Canvas.SetTop(tb, y);
            _canvas.Children.Add(tb);
        }

        double step = hi - lo > 30 ? 10 : 5;
        for (double db = lo; db <= hi + 0.01; db += step)
        {
            Rule(left, Y(db), left + pw, Y(db), grid, 1);
            Label(db > 0 ? $"+{db:0}" : $"{db:0}", left - 4, Y(db) - 8, TextAlignment.Right);
        }
        foreach (var f in Ticks)
        {
            Rule(X(f), top, X(f), top + ph, grid, 1);
            if (f is 20 or 100 or 1000 or 10000 or 20000)
            {
                double x = Math.Min(Math.Max(X(f), left + 20), left + pw - 20);
                Label(f >= 1000 ? $"{f / 1000:0}k" : $"{f:0}", x, top + ph + 3, TextAlignment.Center);
            }
        }
        Rule(left, Y(0), left + pw, Y(0), text, 1, dashed: true);
        if (!_have)
        {
            if (_error != null)
            {
                var err = new TextBlock { Text = _error, FontSize = 11, Foreground = text };
                Canvas.SetLeft(err, left + 8);
                Canvas.SetTop(err, Y(0) - 22);
                _canvas.Children.Add(err);
            }
            return;
        }

        var pts = new PointCollection();
        for (int i = 0; i < N; i++) pts.Add(new Point(X(_f[i]), Y(_g[i])));
        bool on = _m.LoudEnabled;
        var line = new Polyline { Points = pts, Stroke = on ? accent : text, StrokeThickness = 2, StrokeLineJoin = PenLineJoin.Round };
        if (!on) line.StrokeDashArray = new DoubleCollection { 2, 2 };
        _canvas.Children.Add(line);
        var cap = new TextBlock { Text = on ? "dB, as the filter runs now" : "Off: a preview. Tick Loudness compensation to apply it", FontSize = 11, Foreground = text };
        cap.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
        Canvas.SetLeft(cap, left + pw - cap.DesiredSize.Width - 2);
        Canvas.SetTop(cap, top);
        _canvas.Children.Add(cap);
        if (_haveVinyl)
        {
            var orange = new SolidColorBrush(Windows.UI.Color.FromArgb(255, 0xC8, 0x7A, 0x2E));
            var vpts = new PointCollection();
            for (int i = 0; i < N; i++) vpts.Add(new Point(X(_vf[i]), Y(_vg[i])));
            _canvas.Children.Add(new Polyline { Points = vpts, Stroke = orange, StrokeThickness = 1.5, StrokeLineJoin = PenLineJoin.Round,
                                                StrokeDashArray = new DoubleCollection { 4, 2 } });
            var vcap = new TextBlock { Text = "- - Vinyl feel tone", FontSize = 11, Foreground = orange };
            vcap.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
            Canvas.SetLeft(vcap, left + pw - vcap.DesiredSize.Width - 2);
            Canvas.SetTop(vcap, top + cap.DesiredSize.Height);
            _canvas.Children.Add(vcap);
        }
    }
}
