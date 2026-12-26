// Small helper windows of the player (1.14.0): Settings and the AV sync test are ordinary windows that can be moved
// (a ContentDialog sits fixed in the middle of the main window). They are owned by the main window (kept above it,
// minimised with it), use its theme and icon, and close with Esc.
using System;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;

namespace SurroundPlayer;

internal static class ToolWindow
{
    [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")] private static extern IntPtr SetWindowLongPtr(IntPtr hwnd, int index, IntPtr value);
    [DllImport("user32.dll")] private static extern uint GetDpiForWindow(IntPtr hwnd);
    private const int GWLP_HWNDPARENT = -8;

    /// The main window (set by MainWindow at start), for the owner, the theme and the position.
    public static Window? Main;

    public static IntPtr Hwnd(Window w) => WinRT.Interop.WindowNative.GetWindowHandle(w);

    /// A new window holding `content`, sized in DIPs and placed beside (or over) the main window.
    public static Window Create(string title, UIElement content, double widthDip, double heightDip, bool resizable = true)
    {
        var theme = (Main?.Content as FrameworkElement)?.ActualTheme ?? ElementTheme.Default;
        var host = new Grid
        {
            RequestedTheme = theme,
            Background = (Brush)Application.Current.Resources["ApplicationPageBackgroundThemeBrush"],
        };
        host.Children.Add(content);
        var w = new Window { Content = host, Title = title };
        var esc = new KeyboardAccelerator { Key = Windows.System.VirtualKey.Escape };
        esc.Invoked += (_, e) => { e.Handled = true; w.Close(); };
        host.KeyboardAccelerators.Add(esc);
        var icon = Path.Combine(AppContext.BaseDirectory, "Assets", "AppIcon.ico");
        if (File.Exists(icon)) w.AppWindow.SetIcon(icon);
        if (w.AppWindow.Presenter is OverlappedPresenter op) { op.IsMinimizable = false; op.IsResizable = resizable; op.IsMaximizable = false; }

        IntPtr hwnd = Hwnd(w);
        if (Main != null) SetWindowLongPtr(hwnd, GWLP_HWNDPARENT, Hwnd(Main));   // owned: stays above the player
        double s = GetDpiForWindow(hwnd) / 96.0;
        if (s <= 0) s = 1;
        var area = DisplayArea.GetFromWindowId(Main?.AppWindow.Id ?? w.AppWindow.Id, DisplayAreaFallback.Primary).WorkArea;
        int pw = Math.Min((int)(widthDip * s), area.Width), ph = Math.Min((int)(heightDip * s), area.Height);
        int x = area.X + (area.Width - pw) / 2, y = area.Y + (area.Height - ph) / 2;
        if (Main != null)
        {
            // beside the player's right edge if it fits there, else centred over it
            var m = Main.AppWindow.Position; var ms = Main.AppWindow.Size;
            x = m.X + ms.Width - pw - (int)(24 * s);
            y = m.Y + (int)(48 * s);
        }
        x = Math.Clamp(x, area.X, area.X + area.Width - pw);
        y = Math.Clamp(y, area.Y, area.Y + area.Height - ph);
        w.AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(x, y, pw, ph));
        return w;
    }
}

/// Settings in a window of its own (one at a time; a second Ctrl+, brings it to the front).
internal static class SettingsWindow
{
    private static Window? _open;
    private static SettingsDialog? _dlg;   // kept alive: its controls and handlers live on in the window

    public static void Open(PlayerModel model, Action? closed = null)
    {
        if (_open != null) { _open.Activate(); return; }
        var dlg = new SettingsDialog(model, null);
        var scroll = (ScrollViewer)dlg.Content;
        dlg.Content = null;
        scroll.MaxHeight = double.PositiveInfinity;
        scroll.Padding = new Thickness(24, 16, 24, 0);
        var done = new Button { Content = "Done", HorizontalAlignment = HorizontalAlignment.Right, MinWidth = 96,
                                Style = (Style)Application.Current.Resources["AccentButtonStyle"] };
        var layout = new Grid();
        layout.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        layout.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        layout.Children.Add(scroll);
        var bar = new Border { Padding = new Thickness(24, 12, 24, 16), Child = done };
        Grid.SetRow(bar, 1);
        layout.Children.Add(bar);

        var w = ToolWindow.Create("Settings · Surround Player", layout, 560, 860);
        dlg.OwnerWindow = ToolWindow.Hwnd(w);
        done.Click += (_, _) => w.Close();
        w.Closed += (_, _) =>
        {
            dlg.NotifyHidden();
            _open = null;
            _dlg = null;
            closed?.Invoke();
        };
        _open = w;
        _dlg = dlg;
        w.Activate();
        dlg.NotifyShown();
    }

    public static void CloseIfOpen() => _open?.Close();
}
