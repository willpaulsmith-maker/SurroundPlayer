using System;
using System.Threading;
using System.Threading.Tasks;

namespace SurroundPlayer;

/// DVD and Blu-ray titles in the player (see Disc.cs).
public sealed partial class PlayerModel
{
    private Disc.DiscInfo? _currentDisc;
    /// The disc being played (its titles, for the Title menu), else null.
    public Disc.DiscInfo? CurrentDisc { get => _currentDisc; private set => Set(ref _currentDisc, value); }

    /// The title index of the current disc track, or -1.
    public int CurrentDiscTitle => Current != null && Disc.TryParse(Current.Path, out int i, out _) ? i : -1;

    /// An ISO that isn't mounted yet: mount it off the UI thread (a second or two), then play.
    private async void MountThenPlay(Track track, string source, double start, bool paused, int audioTrack)
    {
        int gen = Interlocked.Increment(ref _generation);
        ErrorMessage = null;
        var (root, err) = await Task.Run(() => { var r = Disc.Root(source, out var e); return (r, e); });
        if (gen != _generation) return;   // something else was chosen meanwhile
        if (root == null)
        {
            Current = track;
            ErrorMessage = $"{track.Name}: {err}";
            return;
        }
        Play(track, start, paused, audioTrack);
    }

    /// Plays another title of the current disc, in place of the current playlist item.
    public void PlayDiscTitle(int index)
    {
        if (Current == null || !Disc.TryParse(Current.Path, out int now, out string source) || index == now) return;
        var t = new Track(Disc.MakePath(index, source));
        int at = Playlist.IndexOf(Current);
        if (at >= 0) Playlist[at] = t; else Playlist.Add(t);
        Play(t);
    }
}
