// Chapters of the playing file (MP4/M4B, MKV...; read by the engine): the controls bar's menu, the marks on
// the seek bar, Page Up / Page Down, and the rows under the file in the playlist. They're only known once a
// file is open, so a playlist item shows them from its first play; they aren't saved with the playlist.
// Cue sheet tracks keep to their sheet: the file's own chapters are ignored there.
using System;
using System.Collections.Generic;
using System.Linq;

namespace SurroundPlayer;

public sealed class Chapter : Observable
{
    public Track Track { get; }
    public double Start { get; }      // seconds into the file
    public string Title { get; }
    public string Time => MainWindow.TimeString(Start);

    public Chapter(Track track, double start, string title) { Track = track; Start = start; Title = title; }

    private bool _isCurrent;
    /// Being heard now: bold, with a play mark, in the playlist.
    public bool IsCurrent
    {
        get => _isCurrent;
        set { if (Set(ref _isCurrent, value)) { Raise(nameof(Mark)); Raise(nameof(Weight)); } }
    }
    public string Mark => _isCurrent ? "\uE768" : "";   // Play
    public Windows.UI.Text.FontWeight Weight => _isCurrent ? Microsoft.UI.Text.FontWeights.SemiBold : Microsoft.UI.Text.FontWeights.Normal;
}

public sealed partial class PlayerModel
{
    private Track? _chaptersFor;      // the current track, once its chapters have been loaded
    private IReadOnlyList<Chapter> _chapters = Array.Empty<Chapter>();
    /// The open file's chapters; empty when it has fewer than two.
    public IReadOnlyList<Chapter> Chapters { get => _chapters; private set => Set(ref _chapters, value); }

    private Chapter? _currentChapter;
    public Chapter? CurrentChapter
    {
        get => _currentChapter;
        private set
        {
            if (_currentChapter == value) return;
            if (_currentChapter != null) _currentChapter.IsCurrent = false;
            _currentChapter = value;
            if (value != null) value.IsCurrent = true;
            Raise();
        }
    }

    private unsafe void LoadChapters(Track track)
    {
        var list = new List<Chapter>();
        int n = track.Cue != null ? 0 : Native.pc_player_chapter_count(_player);
        var buf = new byte[256];
        for (int i = 0; i < n; i++)
            fixed (byte* b = buf)
            {
                if (Native.pc_player_chapter(_player, i, out double start, b, buf.Length) != 0) continue;
                string title = Native.Str(b, buf.Length);
                list.Add(new Chapter(track, start, title.Length > 0 ? title : $"Chapter {list.Count + 1}"));
            }
        if (list.Count < 2) list.Clear();
        SetChapters(track, list);
    }

    private void SetChapters(Track track, List<Chapter> list)
    {
        // a reopen (a setting changed, another audio track) finds the same ones: keep the rows as they are
        bool same = list.Count == track.Chapters.Count &&
                    list.Zip(track.Chapters).All(p => p.First.Start == p.Second.Start && p.First.Title == p.Second.Title);
        if (!same) track.Chapters = list;
        Chapters = track.Chapters;
        if (_chaptersFor != track)
        {
            _chaptersFor = track;
            track.ChaptersOpen = track.HasChapters && _settings.chaptersInPlaylist;
        }
        UpdateChapter();
    }

    private void ClearChapters()
    {
        CurrentChapter = null;
        Chapters = Array.Empty<Chapter>();
    }

    private void UpdateChapter()
    {
        Chapter? now = null;
        // a little early: after a jump to a chapter the clock can read just short of its start
        foreach (var c in _chapters)
        {
            if (c.Start > Position + 0.25) break;
            now = c;
        }
        CurrentChapter = now;
    }

    /// Jumps within the playing file, or plays the chapter's file from there.
    public void GoToChapter(Chapter c)
    {
        if (_isOpen && Current == c.Track) Seek(c.Start);
        else Play(c.Track, c.Start);
    }

    /// Page Down. Nothing after the last chapter.
    public void NextChapter()
    {
        int i = IndexOfCurrentChapter() + 1;
        if (i < _chapters.Count) GoToChapter(_chapters[i]);
    }

    /// Page Up: back to the start of this chapter, or to the previous one within its first 3 seconds.
    public void PreviousChapter()
    {
        if (_chapters.Count == 0) return;
        int i = IndexOfCurrentChapter();
        if (i > 0 && Position - _chapters[i].Start <= 3) i--;
        GoToChapter(_chapters[Math.Max(i, 0)]);
    }

    private int IndexOfCurrentChapter()
    {
        for (int i = 0; i < _chapters.Count; i++) if (_chapters[i] == _currentChapter) return i;
        return -1;
    }

    /// The arrow on a playlist row. For the playing file the choice is remembered for the next ones.
    public void ToggleChapterRows(Track track)
    {
        track.ChaptersOpen = !track.ChaptersOpen;
        if (track != Current) return;
        _settings.chaptersInPlaylist = track.ChaptersOpen;
        _settings.Save();
    }

    /// For --settings-snapshot: shows a made-up film with chapters, with nothing open.
    internal void ShowSampleChapters()
    {
        var film = new Track(@"C:\Films\The Lighthouse Run.mp4");
        Playlist.Add(film);
        Playlist.Add(new Track(@"C:\Films\Winter Harbour.mkv"));
        Current = film;
        Title = film.Name;
        Duration = 5520;
        Position = 1754;
        var names = new[] { "Opening titles", "Leaving the harbour", "The storm warning", "Night crossing", "A light on the rocks", "Chapter 6", "Home" };
        var starts = new double[] { 0, 412, 1180, 2035, 3120, 4260, 5010 };
        SetChapters(film, names.Select((n, i) => new Chapter(film, starts[i], n)).ToList());
    }

    private Microsoft.UI.Dispatching.DispatcherQueueTimer? _monkey;
    internal void StartMonkey()
    {
        if (Environment.GetEnvironmentVariable("SP_MONKEY") is not { Length: > 0 } what) return;
        if (what == "vocalon")   // off at the start, switched on while playing
        {
            _monkey = _ui.CreateTimer(); _monkey.Interval = TimeSpan.FromSeconds(4); _monkey.IsRepeating = false;
            _monkey.Tick += (_, _) => { Vocal = true; VocalAmountPct = 100; }; _monkey.Start(); return;
        }
        var r = new Random(5); int n = 0;
        _monkey = _ui.CreateTimer(); _monkey.Interval = TimeSpan.FromMilliseconds(what == "fast" ? 120 : 700);
        _monkey.Tick += (_, _) =>
        {
            int k = what == "upmix" ? 0 : r.Next(13); n++;
            DebugTrace.Log($"monkey {n}: {k} pos={Position:0.0} mode={OutputMode} {ErrorMessage}");
            switch (k)
            {
                case 0: case 1: ToggleUpmix(); break;
                case 2: case 3: Vocal = !Vocal; break;
                case 4: VocalAmountPct = r.Next(101); break;
                case 5: Ac3Passthrough = !Ac3Passthrough; break;
                case 6: MultichannelPcm = !MultichannelPcm; break;
                case 7: BitstreamCodec = 1 - BitstreamCodec; break;
                case 8: Seek(r.NextDouble() * 60); break;
                case 9: UpmixIncludeVideo = !UpmixIncludeVideo; break;
                case 10: LoudEnabled = !LoudEnabled; break;
                case 11: Vinyl = !Vinyl; break;
                case 12: TogglePlay(); if (!IsPlaying) TogglePlay(); break;
            }
            DebugTrace.Log($"monkey {n}: done");
        };
        _monkey.Start();
    }
}
