// Errors nothing caught: written to crash.log in the data folder (%LOCALAPPDATA%\SurroundPlayer), newest last.
// One in a click or timer handler is shown in the player, which goes on; one on any other thread still ends it.
// (A crash inside the engine or a driver doesn't come through here: Windows' Event Viewer has those.)
using System;
using System.IO;

namespace SurroundPlayer;

internal static class CrashLog
{
    private static readonly object Lock = new();
    private static int _written;

    private static string LogPath => Path.Combine(Settings.DataDir, "crash.log");

    public static void Attach(App app, Action<string> show)
    {
        AppDomain.CurrentDomain.UnhandledException += (_, e) => Write("ended the player", e.ExceptionObject as Exception);
        app.UnhandledException += (_, e) =>
        {
            Write("caught", e.Exception);
            e.Handled = true;
            try { show("Something went wrong: " + e.Message); } catch { }
        };
    }

    public static void Write(string what, Exception? e)
    {
        DebugTrace.Log($"crash log: {what}: {e}");
        try
        {
            lock (Lock)
            {
                if (++_written > 50) return;   // something repeating (a timer) shouldn't fill the disk
                Directory.CreateDirectory(Settings.DataDir);
                if (File.Exists(LogPath) && new FileInfo(LogPath).Length > 500_000) File.Delete(LogPath);
                File.AppendAllText(LogPath, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss}  {typeof(App).Assembly.GetName().Version}  {what}\n{e}\n\n");
            }
        }
        catch { }
    }
}
