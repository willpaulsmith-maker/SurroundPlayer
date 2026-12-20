using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;

namespace SurroundPlayer;

/// DVD-Video and Blu-ray discs (the engine's pc_disc.c reads them). A playlist item for a disc title has the path
/// "pcdisc:&lt;title index&gt;:&lt;source&gt;", where the source is what the user opened: a drive ("D:\"), a folder holding
/// VIDEO_TS or BDMV (or that folder itself), or an .iso file. ISOs are mounted with Windows' own Mount-DiskImage
/// when needed and dismounted when the app closes (only those it mounted). The engine is given the mounted drive.
public static class Disc
{
    public const string Prefix = "pcdisc:";

    public static bool IsDiscPath(string? path) => path != null && path.StartsWith(Prefix, StringComparison.Ordinal);

    public static string MakePath(int index, string source) => $"{Prefix}{index}:{source}";

    public static bool TryParse(string path, out int index, out string source)
    {
        index = 0;
        source = "";
        if (!IsDiscPath(path)) return false;
        int colon = path.IndexOf(':', Prefix.Length);
        if (colon < 0 || !int.TryParse(path.AsSpan(Prefix.Length, colon - Prefix.Length), out index)) return false;
        source = path[(colon + 1)..];
        return source.Length > 0;
    }

    public static bool IsIso(string path) => Path.GetExtension(path).Equals(".iso", StringComparison.OrdinalIgnoreCase);

    /// A folder (or drive) that is a disc: it holds VIDEO_TS or BDMV, or is one of them.
    public static bool IsDiscFolder(string dir)
    {
        try
        {
            if (File.Exists(Path.Combine(dir, "VIDEO_TS", "VIDEO_TS.IFO")) || File.Exists(Path.Combine(dir, "BDMV", "index.bdmv")))
                return true;
            return File.Exists(Path.Combine(dir, "VIDEO_TS.IFO")) || File.Exists(Path.Combine(dir, "index.bdmv"));
        }
        catch { return false; }
    }

    /// Whether a disc title's source is still there (session restore, Open Recent).
    public static bool SourceExists(string path) =>
        TryParse(path, out _, out var src) && (IsIso(src) ? File.Exists(src) : Directory.Exists(src));

    /// What to call it: the drive's volume label, the ISO's name, or the folder's (the parent of VIDEO_TS / BDMV).
    public static string Label(string source)
    {
        try
        {
            if (IsIso(source)) return Path.GetFileNameWithoutExtension(source);
            string trimmed = source.TrimEnd('\\', '/');
            string name = Path.GetFileName(trimmed);
            if (name.Equals("VIDEO_TS", StringComparison.OrdinalIgnoreCase) || name.Equals("BDMV", StringComparison.OrdinalIgnoreCase))
                name = Path.GetFileName(Path.GetDirectoryName(trimmed) ?? "");
            if (name.Length == 0)   // a drive
            {
                var d = new DriveInfo(source);
                string label = d.IsReady ? d.VolumeLabel : "";
                return label.Length > 0 ? label.Replace('_', ' ') : $"Disc in {d.Name.TrimEnd('\\')}";
            }
            return name;
        }
        catch { return "Disc"; }
    }

    // ------------------------------------------------------------------ ISO mounting

    private static readonly ConcurrentDictionary<string, string> Mounted = new(StringComparer.OrdinalIgnoreCase);
    private static readonly HashSet<string> MountedByUs = new(StringComparer.OrdinalIgnoreCase);

    /// The folder the engine reads: the source itself, or the drive an ISO is mounted on (mounting it if needed:
    /// a second or two, so not on the UI thread). Null with `error` set if that fails.
    public static string? Root(string source, out string? error)
    {
        error = null;
        if (!IsIso(source)) return source;
        if (Mounted.TryGetValue(source, out var root) && Directory.Exists(root)) return root;
        if (!File.Exists(source)) { error = "The ISO file is missing"; return null; }
        // Windows' own mounting (as double-clicking the ISO in Explorer does); read-only; waits for the drive letter
        string p = source.Replace("'", "''");
        string script =
            $"$ErrorActionPreference='Stop'; $p='{p}'; $i=Get-DiskImage -ImagePath $p; $new=$false; " +
            "if (-not $i.Attached) { $i=Mount-DiskImage -ImagePath $p -Access ReadOnly -PassThru; $new=$true }; " +
            "for ($k=0; $k -lt 40; $k++) { $l=($i | Get-Volume).DriveLetter; if ($l) { break }; Start-Sleep -Milliseconds 250 }; " +
            "if (-not $l) { throw 'no drive letter' }; Write-Output ($l + '|' + $new)";
        try
        {
            var psi = new ProcessStartInfo("powershell.exe", $"-NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"{script.Replace("\"", "\\\"")}\"")
            {
                UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true,
            };
            using var proc = Process.Start(psi)!;
            string output = proc.StandardOutput.ReadToEnd().Trim();
            string err = proc.StandardError.ReadToEnd().Trim();
            if (!proc.WaitForExit(30000)) { try { proc.Kill(); } catch { } error = "Mounting the ISO took too long"; return null; }
            var parts = output.Split('|');
            if (proc.ExitCode != 0 || parts[0].Length != 1)
            {
                error = "Windows couldn't mount the ISO" + (err.Length > 0 ? ": " + err.Split('\n')[0].Trim() : "");
                return null;
            }
            root = parts[0] + @":\";
            Mounted[source] = root;
            if (parts.Length > 1 && parts[1].Trim().Equals("True", StringComparison.OrdinalIgnoreCase))
                lock (MountedByUs) MountedByUs.Add(source);
            return root;
        }
        catch (Exception ex)
        {
            error = "Couldn't mount the ISO: " + ex.Message;
            return null;
        }
    }

    public static bool IsMounted(string source) => !IsIso(source) || (Mounted.TryGetValue(source, out var r) && Directory.Exists(r));

    /// On exit: dismount the ISOs this app mounted (not ones that were already mounted).
    public static void DismountAll()
    {
        string[] list;
        lock (MountedByUs) { list = MountedByUs.ToArray(); MountedByUs.Clear(); }
        foreach (var iso in list)
        {
            try
            {
                var psi = new ProcessStartInfo("powershell.exe",
                    $"-NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"Dismount-DiskImage -ImagePath '{iso.Replace("'", "''")}'\"")
                { UseShellExecute = false, CreateNoWindow = true };
                Process.Start(psi)?.WaitForExit(5000);
            }
            catch { }
        }
    }

    // ------------------------------------------------------------------ titles

    public sealed record TitleInfo(int Index, int Number, double Duration, int Chapters, int AudioTracks, int SubtitleTracks, bool Main);

    public sealed record DiscInfo(int Type, int Protection, int MainTitle, IReadOnlyList<TitleInfo> Titles)
    {
        public string Kind => Type == Native.PC_DISC_BLURAY ? "Blu-ray" : "DVD";
        public string? ProtectionMessage => Protection switch
        {
            Native.PC_DISC_CSS => $"This DVD is copy-protected (CSS), so Surround Player can't play it. Copy it to an MKV file with MakeMKV, then open that.",
            Native.PC_DISC_AACS => $"This Blu-ray is copy-protected (AACS), so Surround Player can't play it. Copy it to an MKV file with MakeMKV, then open that.",
            Native.PC_DISC_BDPLUS => $"This Blu-ray is copy-protected (AACS and BD+), so Surround Player can't play it. Copy it to an MKV file with MakeMKV, then open that.",
            _ => null,
        };
    }

    /// The disc's titles (the engine reads them; a few milliseconds, a moment longer on an optical drive). Null if
    /// it isn't a disc. `root` is the readable folder (Root()).
    public static DiscInfo? Probe(string root)
    {
        if (Native.pc_disc_probe(root, out var info) != 0) return null;
        var titles = new List<TitleInfo>();
        for (int i = 0; i < info.titles; i++)
            if (Native.pc_disc_title(root, i, out var t) == 0)
                titles.Add(new TitleInfo(i, t.number, t.duration, t.chapters, t.audio_tracks, t.subtitle_tracks, i == info.main_title));
        return new DiscInfo(info.type, info.protection, info.main_title, titles);
    }

    public static string Describe(TitleInfo t, int type)
    {
        string what = type == Native.PC_DISC_BLURAY ? $"Playlist {t.Number:00000}" : $"Title {t.Number}";
        string chapters = t.Chapters > 1 ? $", {t.Chapters} chapters" : "";
        return $"{what} · {Duration(t.Duration)}{chapters}{(t.Main ? " (main)" : "")}";
    }

    public static string Duration(double s)
    {
        var ts = TimeSpan.FromSeconds(Math.Max(0, Math.Round(s)));
        return ts.TotalHours >= 1 ? $"{(int)ts.TotalHours}:{ts.Minutes:00}:{ts.Seconds:00}" : $"{ts.Minutes}:{ts.Seconds:00}";
    }

    /// Optical drives, for the Disc menu: (root, label, has a disc).
    public static List<(string Root, string Label, bool Ready)> OpticalDrives()
    {
        var list = new List<(string, string, bool)>();
        foreach (var d in DriveInfo.GetDrives())
        {
            if (d.DriveType != DriveType.CDRom) continue;
            bool ready = false;
            string label = "";
            try { ready = d.IsReady; if (ready) label = d.VolumeLabel; } catch { }
            list.Add((d.Name, label, ready));
        }
        return list;
    }
}
