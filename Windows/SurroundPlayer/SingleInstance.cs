// One copy of the player at a time. Two would fight over the exclusive Dolby Digital / DTS output and over the saved
// settings and playlist. The first copy holds a mutex and listens on a pipe; a later start hands over its files,
// brings the first copy's window to the front and ends before it creates a window or touches the sound.
// Snapshot runs (--settings-snapshot, --vis-snapshot) don't take part; with SURROUND_DATA_DIR (tests) each folder is
// its own "copy", so a test never reaches the user's running player.
using System;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;

namespace SurroundPlayer;

internal static class SingleInstance
{
    private static Mutex? _mutex;   // held for the life of the process

    private static string Name => "SurroundPlayer-" +
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Settings.DataDir.ToLowerInvariant())))[..16];

    [DllImport("user32.dll")] private static extern bool AllowSetForegroundWindow(int pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int MessageBoxW(IntPtr hwnd, string text, string caption, uint type);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GetNamedPipeServerProcessId(IntPtr pipe, out int pid);

    /// True if this is the only copy. Otherwise the files went to the running one, and this one should end.
    public static bool Claim(string[] files)
    {
        for (int attempt = 0; attempt < 2; attempt++)
        {
            try
            {
                _mutex = new Mutex(false, @"Local\" + Name);
                bool mine;
                // a copy that is just closing lets go within a moment
                try { mine = _mutex.WaitOne(attempt == 0 ? 0 : 3000); } catch (AbandonedMutexException) { mine = true; }
                if (mine) return true;
                if (HandOver(files)) return false;
            }
            catch (Exception e) { DebugTrace.Log("single instance: " + e.Message); return true; }   // never keep the player from starting
        }
        DebugTrace.Log("single instance: the running copy doesn't answer");
        MessageBoxW(IntPtr.Zero, "Surround Player is already running but isn't responding.\n\nEnd it in Task Manager (Ctrl+Shift+Esc), then start it again.",
                    "Surround Player", 0x30);
        return false;
    }

    private static bool HandOver(string[] files)
    {
        try
        {
            using var pipe = new NamedPipeClientStream(".", Name, PipeDirection.Out, PipeOptions.CurrentUserOnly);
            pipe.Connect(4000);
            // only the program the user just started may pass on the right to come to the front
            if (GetNamedPipeServerProcessId(pipe.SafePipeHandle.DangerousGetHandle(), out int pid)) AllowSetForegroundWindow(pid);
            for (int i = 0; i < files.Length; i++) files[i] = Path.GetFullPath(files[i]);   // our folder may not be its folder
            pipe.Write(JsonSerializer.SerializeToUtf8Bytes(files));
            pipe.Flush();
            return true;
        }
        catch (Exception e) { DebugTrace.Log("single instance: " + e.Message); return false; }
    }

    /// Calls `opened` (on a background thread) with the files of every later start, possibly none.
    public static void Listen(Action<string[]> opened)
    {
        new Thread(() =>
        {
            while (true)
            {
                try
                {
                    using var pipe = new NamedPipeServerStream(Name, PipeDirection.In, 1, PipeTransmissionMode.Byte,
                                                               PipeOptions.CurrentUserOnly);
                    pipe.WaitForConnection();
                    using var ms = new MemoryStream();
                    pipe.CopyTo(ms);
                    opened(JsonSerializer.Deserialize<string[]>(ms.ToArray()) ?? Array.Empty<string>());
                }
                catch (Exception e) { DebugTrace.Log("single instance: " + e.Message); Thread.Sleep(200); }
            }
        }) { IsBackground = true, Name = "single instance" }.Start();
    }
}
