using System;
using System.Linq;
using Microsoft.UI.Xaml;

namespace SurroundPlayer;

public partial class App : Application
{
    private MainWindow? _window;

    public App()
    {
        // with the app's debug log on, the engine writes its own beside it (steps, and memory faults with their
        // place), e.g. sp-debug.txt -> sp-debug-engine.txt; set before the engine DLL is first used
        if (Environment.GetEnvironmentVariable("SURROUND_DEBUG") is { Length: > 1 } dbg &&
            string.IsNullOrEmpty(Environment.GetEnvironmentVariable("SURROUND_ENGINE_TRACE")))
        {
            try
            {
                string full = System.IO.Path.GetFullPath(dbg);
                Environment.SetEnvironmentVariable("SURROUND_ENGINE_TRACE",
                    System.IO.Path.Combine(System.IO.Path.GetDirectoryName(full) ?? ".",
                                           System.IO.Path.GetFileNameWithoutExtension(full) + "-engine.txt"));
            }
            catch { }
        }
        DebugTrace.Log($"app: start (pid {Environment.ProcessId})");
        InitializeComponent();
        DebugTrace.Log("app: xaml resources loaded");
        Native.timeBeginPeriod(1);   // 1 ms sleep granularity for the engine's threads
    }

    protected override async void OnLaunched(LaunchActivatedEventArgs args)
    {
        DebugTrace.Log("app: launched");
        var argv = Environment.GetCommandLineArgs().Skip(1).ToArray();
        // --vis-snapshot <dir>: render every visualiser preset to PNG with synthetic music, then quit
        int snap = Array.IndexOf(argv, "--vis-snapshot");
        if (snap >= 0 && snap + 1 < argv.Length)
        {
            int rc = 0;
            try
            {
                await Visualizer.VisualizerRenderer.WriteSnapshotsAsync(argv[snap + 1]);
            }
            catch (Exception e)
            {
                System.IO.File.WriteAllText(System.IO.Path.Combine(argv[snap + 1], "error.txt"), e.ToString());
                rc = 1;
            }
            Environment.Exit(rc);
            return;
        }
        // --settings-snapshot <dir>: the Settings dialog's sections to PNG (needs SURROUND_DATA_DIR), then quit
        int ss = Array.IndexOf(argv, "--settings-snapshot");
        if (ss >= 0 && ss + 1 < argv.Length)
        {
            int rc = 0;
            try
            {
                await SettingsSnapshot.RunAsync(argv[ss + 1]);
            }
            catch (Exception e)
            {
                System.IO.Directory.CreateDirectory(argv[ss + 1]);
                System.IO.File.WriteAllText(System.IO.Path.Combine(argv[ss + 1], "error.txt"), e.ToString());
                rc = 1;
            }
            Environment.Exit(rc);
            return;
        }
        // files passed on the command line / "Open with" are added and played
        var files = argv.Where(a => !a.StartsWith("--")).ToArray();
        if (!SingleInstance.Claim(files))
        {
            DebugTrace.Log("app: already running, files handed over");
            Environment.Exit(0);
            return;
        }
        CrashLog.Attach(this, msg => { if (_window != null) _window.Model.ErrorMessage = msg; });
        _window = new MainWindow(files);
        _window.Activate();
        var window = _window;
        var ui = window.DispatcherQueue;
        SingleInstance.Listen(more => ui.TryEnqueue(() => window.OpenFromOtherStart(more)));
    }
}
