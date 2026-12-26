# Changelog

## [1.14.0] — 2026-12-26

### Added
- **AV sync test** (Windows): Settings ▸ Sync ▸ *Test sync with a flash and a beep…*, like the Fire TV's AV Sync Tuning.
  A dot sweeps across and a circle flashes once a second while a beep plays through the real output (same device and
  Surround output as everything else); slide Audio latency (or ±10 ms) until the flash and the beep coincide. What was
  playing resumes where it was afterwards.

### Changed
- **Settings is a window of its own** (Windows) and can be moved aside while something plays; Done or Esc closes it.

## [1.13.1] — 2026-12-24

### Fixed
- Headphones and Virtual surround speakers on a one-channel device now get a mono mix instead of garbled sound.
- Shared-mode output with a requested sample rate gave Windows an inconsistent format (the same fix as Surround Bridge
  1.7.3; the player itself doesn't ask for a rate, so it wasn't affected).

## [1.13.0] — 2026-12-24

### Added
- **Virtual surround speakers** (Windows): a sixth Surround output choice, for two ordinary stereo speakers. The
  headphone engine's binaural sound (modelled room) is played with crosstalk cancellation, so each ear hears mainly its
  own speaker and the surrounds seem to come from beside and partly behind you. Settings ▸ Virtual Surround Speakers: the
  angle between the speakers from your seat (with a helper that works it out from their spacing and your distance),
  strength, room level, and an on/off switch to compare. Bass and the centre are left as they are. Works best for one
  listener sitting centred between the speakers.

## [1.12.1] — 2026-12-24

### Added
- **Headphones: a Virtual surround switch** (Settings ▸ Headphones). Untick it for a plain stereo mix of the same sound
  (centre and surrounds at -3 dB, no head or room), to compare; it switches while it plays.

## [1.12.0] — 2026-12-22

### Added
- **Headphones (virtual surround)** (Windows): a fifth Surround output choice. The Headphone Virtualiser app's engine
  places every speaker of a 5.1 / 7.1 soundtrack around you in headphones (binaural). Stereo is upmixed to 5.1 first when
  Stereo Upmix is on. Settings ▸ Headphones: the built-in modelled room (size, level) or a BRIR file (HeSuVi 14-channel,
  Impulcifer, a 4-channel stereo pair; with or without equalisation), and a bass shelf. The player allows for the
  virtualiser's delay itself (about 21 ms with a BRIR), so lip sync needs no change. Dolby Digital and DTS tracks are
  decoded for headphones.

### Changed
- **Mono recordings: Room or Small room.** The Hall was too much; a smaller, drier room takes its place.

## [1.11.0] — 2026-12-22

### Added
- **Mono to surround** (Windows; Settings ▸ Stereo Upmix ▸ Mono recordings). A mono recording gave the upmix nothing to
  put in the surround speakers. Now it gets a quiet room (early reflections and a short tail, different left and right)
  that the upmix places behind you, while the voice and the bass stay as they were. *Automatic* (the default) switches it
  on for mono (one channel, or left and right the same, judged from the sound) and leaves stereo exactly as it was;
  *Always* adds it to stereo too. Room amount (default 50%) and Room or Hall. Works while the upmix is on.

## [1.10.8] — 2026-12-22

### Fixed
- **Crashes with hardware video decoding (Windows).** The video decoder and the picture renderer share the graphics
  card's device, but Direct3D's protection for using it from two threads at once was never switched on (FFmpeg only does
  that for a device it creates itself). On an AMD card this crashed inside the graphics driver: on starting an HEVC film,
  and when changing the Surround output, the audio track or the upmix during a film (each reopens the film). The
  protection is now on.
- Changing the Surround output in Settings reopens the film once, not two or three times.

## [1.10.7] — 2026-12-21

### Changed
- **English soundtrack first.** When a file, DVD or Blu-ray has several audio tracks, playback starts on the English one
  (the main English track: commentaries and audio description come last), even when the file marks another language as
  its default. Files with no track marked English play their default track as before. A track picked from the menu or with
  A is kept. Files with several audio tracks are no longer joined gaplessly, so each one is opened and picks its track.

## [1.10.6] — 2026-12-21

### Added
- **Windows: vocal enhancement without the ducking.** Settings ▸ Vocals has a new tick box, "Turn other sounds down
  while someone speaks or sings" (on by default, as before). Untick it to keep only the lift on voices, with the music
  and effects around them left as they are. It changes smoothly while playing.

## [1.10.5] — 2026-12-21

### Changed
- **Windows: vocal enhancement sounds less bright.** The lift is spread over a wider, lower range: about +7 to +10 dB
  from 500 Hz to 3 kHz at 100%, instead of a peak of +11.5 dB around 3 kHz. Voices gain body rather than edge; above
  3 kHz the lift is about 4 dB smaller. The ducking of everything else is centred lower to match (1.2 kHz).

## [1.10.4] — 2026-12-21

### Changed
- **Windows: vocal enhancement goes up to 200%**, twice as strong as the old maximum: voices are lifted by up to about
  24 dB and everything else ducked by up to 28 dB. 0 to 100% sound exactly as before. The limiter still keeps the
  peaks at -1 dBFS.

## [1.10.3] — 2026-12-21

### Fixed
- **Windows: playing a DVD from a disc drive crashed the player** when the drive had spun down. The drive answers
  "not ready" for a moment, and the player then carried on without knowing where the disc's files were. It now waits
  up to 8 seconds for the drive, and if the disc still can't be read it says so instead. Found with the engine log
  added in 1.10.2.

## [1.10.2] — 2026-12-21

### Added
- **Windows: H hides the play bar in full screen** and keeps it hidden while the mouse moves (only the pointer comes
  back); H again, or leaving full screen, brings it back. The bar also now fades after 3 seconds when the pointer is
  resting on it, as it was right after clicking its own full-screen button; it stays up while one of its menus is
  open or the position slider is being dragged, and a faded bar no longer catches clicks.
- **Windows: an engine log for crash reports.** With the debug log switched on (`SURROUND_DEBUG=<file>`), the
  playback engine writes its own steps beside it (`<name>-engine.txt`), and if a memory fault happens, where in the
  engine it happened. Each published build keeps the engine's debug symbols to read those places.

### Fixed
- The DVD reader could spin forever at the end of a title whose last cells span more VOB files than it allowed for.

## [1.10.1] — 2026-12-21

### Fixed
- **Windows: some DVDs crashed the player.** Damaged entries in a disc's title tables (which many shop-bought DVDs carry
  on purpose, as copy protection against rippers) made the disc reader read past the end of the table, which ended the
  player without a crash log. Every table entry is now checked before it is used, on DVDs and Blu-rays alike (tested
  against thousands of deliberately corrupted copies).
- **Windows: DVDs called copy-protected when they weren't read in time.** A drive that has just been given a disc, or
  has spun down, can answer "not ready"; the player took any failed read for copy protection. It now retries for up to
  4 seconds, and a title it still can't read gets its own message (the disc may be dirty or scratched) instead of the
  copy-protection one. Only sound and picture data that is actually scrambled counts as copy protection.

## [1.10.0] — 2026-12-20

### Added
- **Windows: DVD and Blu-ray playback** for discs that aren't copy-protected: discs in a drive, ISO files (mounted
  by Windows while they play) and `VIDEO_TS` / `BDMV` folders. A disc button beside Open lists the disc drives and opens
  ISOs and disc folders; a disc starts with its main film, and a title menu in the controls bar lists the other titles.
  Chapters, audio tracks and subtitles (with the disc's languages) work as for files. No disc menus; multi-angle scenes
  play their first angle. Copy-protected discs (CSS, AACS, BD+) are recognised and not played: copy them to MKV with
  MakeMKV first.
- **Windows: interlaced video is deinterlaced** (the two fields blended) when the picture says it is interlaced, as much
  DVD video and 1080i Blu-ray is.

The engine part (reading the discs) is portable; the Mac app doesn't use it yet.

## [1.9.3] — 2026-12-17

### Changed
- **Windows: Settings shows Stereo Upmix as Off while a 5.1 or 7.1 track plays**, instead of the last mode you chose. That mode
  is kept and comes back with the next stereo track.

The Mac app has no changes in this version.

## [1.9.2] — 2026-12-17

### Fixed
- **Windows: Vocal enhancement did nothing on many 5.1 and 7.1 tracks.** It only looked for a voice in the centre channel,
  but a lot of surround music has the singer between the front left and right speakers. It now finds the voice in either.

### Changed
- **Windows: Vocal enhancement is stronger**: at 100%, voices up by as much as 12 dB (was 9) and the rest down by as much as 14 (was 8).
- **Windows: you can see it working.** The output badge adds "VOCALS", and Settings ▸ Vocals says where it has found a voice.
- **Windows: Stereo Upmix is greyed out while a 5.1 or 7.1 track plays**, and U does nothing then, as there is nothing to upmix.

The Mac app has no changes in this version.

## [1.9.1] — 2026-12-17

### Fixed
- **Windows: Vocal enhancement could hardly be heard.** It only lifted voices, and on loud recordings the limiter took
  nearly all of that back. Now it also turns everything else down in the same range while someone speaks or sings.
- **Windows: Vocal enhancement now works on Dolby Digital and DTS films.** Those used to pass through untouched. While
  it's on they are decoded and encoded again; switch it off and they pass through as before.
- **Windows: switching the upmix on or off during a 5.1 or 7.1 track** no longer reopens the sound output. It never
  changed anything there (only stereo is upmixed), and a crash was reported around it.

### Changed
- **Windows: only one copy runs at a time.** Opening a file while the player is running plays it in the window you
  already have. Two copies used to compete for the sound output and for the saved settings and playlist.

### Crash protection
- **Windows:** changing a setting during a film reopens it, and each time the old film's graphics memory stayed in use
  for a while. It's now freed at once, and a video frame the graphics driver refuses is skipped instead of ending
  the player. Errors are written to `crash.log` in `%LOCALAPPDATA%\SurroundPlayer`.

The Mac app has no changes in this version.

## [1.9.0] — 2026-12-17

### Added
- **Windows: Vocal enhancement** (Settings ▸ Vocals, off by default) with an amount slider, 0 to 100%. It brings
  voices forward by up to about 9 dB: the centre channel in 5.1 and 7.1, and what is in the middle of the mix in
  stereo, also when it's upmixed. Sounds at the sides and the other channels aren't changed, and a limiter keeps the
  boost from clipping. It works live, adds no delay, and leaves passthrough untouched.

The Mac app has no changes in this version.

## [1.8.1] — 2026-12-17

### Added
- **Windows:** the < and > keys (comma and full stop, no Shift needed) go to the previous / next chapter, for
  compact keyboards without Page Up and Page Down, which still work too.

The Mac app has no changes in this version.

## [1.8.0] — 2026-12-17

### Added
- **Windows: chapters** in MP4, M4A, MKV and other files that have two or more. A chapter menu in the controls
  bar lists their names and times, the seek bar has a mark at each one (point at the bar to see the time and
  chapter there), and Page Up / Page Down go to the previous / next chapter.
- **Windows: chapters in the playlist.** The playing file lists its chapters underneath, with the current one
  in bold; click one to jump to it. The arrow on the row hides or shows them, and the choice is remembered.
  A file's chapters are known once it has been played. `.cue` tracks keep to their sheet.

The Mac app has no changes in this version.

## [1.7.0] — 2026-12-16

### Added
- **Windows: Follow Windows volume** (Settings ▸ Loudness, off by default): the loudness correction follows
  the output's Windows volume slider. The listening slider becomes **Level at full volume**, where the
  curve starts at 100%. Dolby Digital, DTS and multichannel PCM, which Windows can't turn down, are turned
  down (and muted) by the player to match, also with loudness off. Passthrough stays untouched.

### Fixed
- **Windows:** with Vinyl feel on, the loudness graph's orange caption was drawn on top of the white one.
  Both now sit side by side above the graph, clear of the curve.

The Mac app has no changes in this version.

## [1.6.1] — 2026-12-15

### Added
- **Pre-gain** (Settings ▸ Loudness, 0 to −12 dB, default 0 = off): turns everything the player decodes
  down before all the processing (the stereo upmix, loudness, Vinyl feel and the Dolby Digital / DTS
  encoder), so their boosts have headroom and the limiters rarely have to squeeze loud passages. Make up
  the level on your amplifier. It works with loudness off too; passthrough stays untouched, and at 0 dB
  the sound is bit-for-bit unchanged.

## [1.6.0] — 2026-12-14

### Added
- **Treble above 12.5 kHz** (Settings ▸ Loudness): ISO 226 has no data there, so choose: fade the
  boost to flat (as before), hold the 12.5 kHz boost to 20 kHz, or continue the slope, never past the
  bass boost.
- **Vinyl feel**: the stage from the ISO 226 Loudness program, before the loudness filter on every
  channel but the LFE. Vinyl amount (0-300%: warmth around 200 Hz, softer mids and top, narrower
  stereo), mono bass below a frequency, warmth (phono-stage harmonics), surface noise (only while
  something plays) and wow & flutter (about 2 ms of delay while on). Its tone is drawn on the
  loudness graph as a dashed line.
- **About: Open the user manual.**

## [1.5.5] — 2026-11-30

### Added
- **Windows installer:** `SurroundPlayer-Setup-1.5.5-windows-x64.exe` installs the player for the
  current user (no administrator rights), with Start menu and desktop shortcuts, *Open with* for
  music, video, cue sheets and playlists (no default changed), and an uninstaller in Settings ▸
  Apps that leaves your settings and playlist alone. The portable exe is still published beside it.

### Fixed
- **Loudness "Keep overall level" distorted loud passages.** Peaks that the boost pushed past full
  scale went through a per-sample soft clip (tanh above 0.95), in effect a clipper on loud music
  with a big bass boost (a 40 Hz tone came out with its 3rd harmonic at -10 dB). It's now a
  limiter linked across all channels, with no added delay: the gain comes down at once on a new
  peak, holds 30 ms and recovers over 250 ms, and nothing leaves above -1 dBFS (3rd harmonic at -57 dB).
- **Windows: exclusive mode switched off for the output** is now named as the reason when Dolby
  Digital/DTS or multichannel PCM fall back to PCM, instead of "the TV doesn't advertise ...".
  Shared-mode multichannel PCM now follows the speaker order of Windows' setup for the device.

## [1.5.4] — 2026-11-30 (Windows)

### Fixed
- **Album art size, again:** a new size still only looked right after restarting the app. The
  cover's box was sized straight away, from stale stage sizes and a guessed allowance for the
  title lines; it's now sized after the next layout pass from the real sizes, again when the
  Settings dialog closes, and the cover is decoded again whenever it grows. With
  `SURROUND_DEBUG=<file>` each resize is logged (`art: ...`).

## [1.5.3] — 2026-11-30 (Windows and Mac)

### Fixed
- **Album art size now applies straight away** on Windows. The cover was decoded at the size it
  first appeared at, so making it bigger only stretched a small picture until the app was
  restarted; it's now decoded again whenever its box grows.

### Changed
- The album art size goes from 1× to **4×** (was up to 10×).

## [1.5.2] — 2026-11-30 (Windows and Mac)

### Changed
- **Album art size now goes up to 10×** (was 3×). It still never grows past what fits in the
  window, so towards the top of the range the cover simply fills the stage.

## [1.5.1] — 2026-11-30 (Windows and Mac)

### Added
- **Album art size** (Settings ▸ Album Art): show the album cover from 1× (the usual 320 px) up
  to 3×, in quarter steps. It never grows past what fits in the window, and it's remembered
  (`artworkScale` in settings.json on Windows, in the app's preferences on the Mac).

## [1.5.0] — 2026-11-29 (Windows and Mac; neither app built where this was written)

### Changed
- **Tone (bass and treble boost) is replaced by ISO 226 loudness compensation**
  (Settings ▸ Loudness). Listening level and reference level (10–120 dB SPL), strength,
  max boost/cut, "keep overall level" (soft-limit peaks instead of lowering the volume) and
  "extend beyond 20–90 phon". A cascade of 29 third-octave peaking filters fitted to the
  ISO 226:2003 contours runs on the finished output of every decoded path (stereo, upmixed
  stereo, native 5.1/7.1; PCM, Dolby Digital, DTS), live and ramped, so there's no click. Off,
  or listening = reference, is bit-for-bit untouched. Passed-through tracks can't be changed.
  Same maths as the Windows APO in iso226-loudness-eq and Surround Bridge 1.4.0.
- The loudness filter follows the ISO 226 curve smoothly: its 29 bands are wider (Q 2.15) and fitted by
  least squares between the standard's frequencies too, so the response is within 0.3 dB of the curve
  everywhere from 20 Hz to 12.5 kHz (the first version dipped up to 2.8 dB between bands in the bass).
  `regress.sh` "between the bands" checks it.
- **A graph of the filter** under the loudness sliders in Settings: the response in dB from 20 Hz
  to 20 kHz, computed by the engine (`pc_loudness_curve`) from the very filters it runs, redrawn as
  you move a slider. While loudness is off it shows a dashed preview (it used to draw a flat line,
  which looked broken), and it says so if the engine can't supply the curve.
  On Windows the graph now redraws on every change (it was drawn once and then stayed put).
- Old `upmixBassDb` / `upmixTrebleDb` settings are ignored; the engine struct fields stay (always 0).
- Engine: `pc_loudness.c/.h`, `pc_player_set_loudness`; `pcdump --loudness k=v,... --loud-toggle-ms N`.
  `regress.sh` "Tone" tests became "Loudness" tests.
- Not verified: the WinUI and SwiftUI changes were written without a Windows or Mac build.

## [1.4.0] — 2026-11-23 (Windows; the Mac code is updated but not yet built)

### Added
- **Tone: bass and treble boost** (Settings ▸ Tone), for everything the player decodes:
  stereo, upmixed stereo and native 5.1/7.1, over any output (Dolby Digital, DTS,
  multichannel PCM or stereo PCM). Bass is a 100 Hz shelf, treble a 6 kHz shelf, 0 to
  +12 dB each. Turning both up gives a loudness curve for listening at low volume. Changes
  apply while playing and fade in over a fraction of a second, so there's no click. Tracks
  passed through untouched as Dolby Digital or DTS can't be changed; turn pass-through off
  to apply tone to them too. With both at Off the sound is bit-for-bit as before.

### Changed
- The bass boost moved out of Stereo Upmix ▸ Advanced into Tone, and it's no longer part of
  the upmix presets: changing the mode keeps your tone settings, and moving them no longer turns
  the mode into Custom. (Wide used to set the bass boost to +3 dB; it stays wherever you put it.)

## [1.3.4] — 2026-11-22 (Windows)

### Fixed
- **A track could stop part-way and jump to the next one.** A momentary error reading the
  file (a USB drive or network share dropping out) was treated as the end of the file. With
  gapless playback, the next track then started at that point. Now a read error is retried
  for a few seconds, which the 10 s read-ahead covers, so a short dropout isn't heard. If the
  file still can't be read, the track reopens at the same position. If that keeps failing,
  playback stops with the error shown instead of silently skipping.

## [1.3.3] — 2026-11-21 (Windows)

### Fixed
- **Stereo upmix: switching from Custom to a preset (to compare) and back lost the custom
  settings** (Windows). Custom is now a saved profile: leaving it (for a preset, Off or the U key)
  keeps its values, and choosing Custom again brings them back. It's kept in settings.json
  (`upmixCustom`), so it also survives a restart.
- **Gapless playback didn't engage when Dolby Digital/DTS fell back to PCM** (e.g. on an output
  that isn't digital). The check compared the next file's planned route with the current file's
  actual one; it now compares plans, so both fall back the same way and join.

### Includes 1.3.2
- The Windows build also has 1.3.2's shared engine fix (stereo upmix with DTS output); there
  was no separate Windows 1.3.2 build.

## [1.3.2] — 2026-11-21 (macOS and Windows)

### Fixed
- **Stereo upmix with DTS output didn't play at all** ("Could not open the DTS encoder"). FFmpeg's
  DTS encoder has no 5.1 layout with *back* surrounds, which the upmix asked for. Upmixed audio
  is now encoded as 5.1 with side surrounds for both Dolby Digital and DTS; the upmix filter's
  back channels are mapped onto them with levels unchanged. Found while building Surround Bridge.
  `regress.sh` now checks upmix with DTS too.

### macOS
- Also picks up Windows 1.3.1's shared engine fix: stereo upmix over multichannel PCM goes out as
  5.1(side) at 48 kHz (it could show as stereo on HDMI receivers). The Mac app doesn't do gapless
  playback yet (the engine supports it).

## [1.3.1] — 2026-11-20 (Windows)

### Fixed
- **Stereo upmix over multichannel PCM played only L/R on an HDMI receiver** (reported on Windows).
  The upmix asked for 5.1 with *back* surrounds at the source's rate (44.1 kHz for most music);
  drivers accepted it, but receivers could end up with stereo. It now goes out exactly like a
  native 5.1 track: **5.1(side) at 48 kHz**, the layout the output details name.

### Added
- **Gapless playback** between files (Windows): consecutive tracks of an album play with no gap
  or click. The engine opens the next file while the current one finishes (it reads ahead) and
  continues into it in the same output stream; the resampler, the upmix filter and the Dolby
  Digital/DTS encoder keep running across the join. It applies when the next file would play the
  same way (audio only, same output mode, codec, upmix and multichannel layout; not native
  Dolby Digital/DTS passthrough); otherwise the next track opens as before.

### Engine
- `pc_player_set_next` / `pc_player_next_pending` and `PC_EVENT_NEXT`; `pcdump --then <file>`.
  `regress.sh`: gapless PCM is bit-identical to the unsplit file, no dropout across an upmixed
  AC3 join, a different output mode isn't joined; upmixed multichannel PCM is 5.1(side) 48 kHz.
  The Mac app doesn't use gapless yet (without `pc_player_set_next` nothing changes).

## [1.3.0] — 2026-11-20 (Windows)

### Windows
- **Stereo upmix to 5.1**, as on the Mac (1.3.0): **Settings ▸ Stereo Upmix** (Off / Music / Movies & TV /
  Wide / Custom, surround level, centre focus, front width, subwoofer level; Advanced: crossover,
  copy/move bass, bass boost, rear delay, rear high-cut; also for videos), **U** toggles it, and
  the badge shows "· UPMIX". The Windows FFmpeg is now built with libavfilter (the upmix filters).
- Test runs can keep their own settings and playlist with `SURROUND_DATA_DIR`.

## [1.3.0] — 2026-11-20 (macOS)

### Added
- **Stereo upmix to 5.1:** stereo (and mono) sources become real 5.1 before they're sent as
  Dolby Digital, DTS or multichannel PCM. It uses FFmpeg's `surround` filter: centred sound goes
  to the front and centre, ambience to the rears.
  - **Settings ▸ Stereo Upmix:** Off / Music / Movies & TV / Wide / Custom.
  - **Main controls:** surround level, centre (dialogue) focus, front width and subwoofer level.
  - **Advanced:** bass crossover, copy or move bass to the subwoofer, bass boost, rear delay and
    rear high-cut.
  - Optionally also for videos with stereo sound.
  - Changes apply while playing (except the crossover, which causes a short dropout). **U**
    toggles it, and the badge shows "· UPMIX".
  - Lip sync is kept: the filter's 43 ms latency is compensated.
  - Verified with silent media on the Samsung TV over HDMI, as Dolby Digital 5.1 and as 6-channel
    PCM.

### Engine
- `pc_player_set_upmix` / `pc_player_upmix_active`. FFmpeg is now built with libavfilter, with
  only the filters the upmix needs. `pcdump --upmix`, and `regress.sh` checks the upmix.
- Windows: the build files are updated (FFmpeg rebuild, `pc_upmix.c`, linking libavfilter) but
  not yet built there, and there's no UI yet.

## [1.2.9] — 2026-11-19 (Windows)

### Windows
- **Adding folders works again.** The folder button used WinUI's FolderPicker, which in this
  unpackaged app fails (E_FAIL) after a folder is chosen, silently adding nothing. Both Open
  (files) and the folder button now use Windows' own open dialog, which can also pick several
  folders at once. **Ctrl+Shift+O** adds folders; Open's file list is filtered to music, video,
  cue sheets and playlists (All files is still available).
- **Bitrate for lossy audio:** the source format next to the output badge reads e.g.
  "320 kb/s / 44.1 kHz" for MP3/AAC/AC3/DTS/Opus…; lossless stays "24-bit / 96 kHz".

### Engine
- `PCInfo.source_bitrate`: the audio track's bitrate (the stream's, else the file average for
  audio-only files).

## [1.2.8] — 2026-11-19 (Windows)

### Windows
- **Drag and drop of folders and several files** reads the dropped list itself (`FileDrop`)
  instead of WinUI's storage-item API, which in an unpackaged app can return only one item or
  fail, and it holds the drop open while reading. A failed drop now says why instead of
  silently adding nothing.
- **Space always plays/pauses.** The search box is the only control that keeps keyboard focus,
  and once it had it (a click, or WinUI handing it focus after a file dialog) Space and the
  other single keys stopped working. Clicking anywhere else, Enter, Esc and closing a dialog now
  hand focus back to the player, and Space in an empty search box plays/pauses.

### Engine
- **Read-ahead raised from about 2 to 10 seconds** of compressed audio/video, so a slow drive
  (a USB stick waking up or seeking) no longer stalls playback (the 256 MB cap still applies).

## [1.2.7] — 2026-11-19 (macOS)

The Mac app catches up with Windows 1.2.3–1.2.7.

### macOS
- **Subtitles** (embedded text and PGS/DVD/DVB bitmaps, and subtitle files), drawn over the video.
  - **CC menu** in the controls bar (Off, tracks, Load Subtitle File…). **S** cycles tracks.
  - `.srt`/`.ass`/`.ssa`/`.vtt` files named like the video are added automatically, and
    non-UTF-8 files are converted.
  - A track the file marks as default is shown until you choose otherwise. The language you
    pick is used for the next videos, and forced tracks are shown when nothing else is.
  - Bitmap subtitles are placed by the picture's displayed size, so they also land correctly
    on anamorphic video.
- **The playlist is restored at launch** (exact cue tracks, the current track and its position).
  Play resumes where it was.
- **Playlist files:**
  - File ▸ Save Playlist… (**⌘S**) writes an `.m3u8` with relative paths.
  - File ▸ Load Playlist… (**⌘L**) replaces the playlist.
  - Load…/Save… are also under the playlist.
  - Opening or dropping `.m3u`/`.m3u8` adds their entries, including lists written on Windows.
- The controls bar shows the **source format** ("24-bit / 96 kHz") next to the output badge. When
  space is short it drops labels rather than buttons.

## [1.2.7] — 2026-11-19 (Windows)

### Windows
- **Load…** next to Save… under the playlist (or **Ctrl+L**) replaces the playlist with an
  `.m3u`/`.m3u8` file and plays its first item.

## [1.2.6] — 2026-11-19 (Windows)

### Fixed
- **Embedded subtitles never came on by themselves**, and with a long audio track name the CC
  button was pushed off the controls bar, so they couldn't be chosen either (only "Load
  Subtitle File…" worked). Now:
  - A subtitle track the file marks as default is shown, like mpv and VLC, until you choose
    otherwise; choosing Off is remembered.
  - The controls bar drops labels (audio track name, subtitle language, source format) instead
    of clipping buttons when space is short. The CC button shows a short code ("EN", "Off");
    full names are in the tooltips and menus.

### Engine
- `pc_player_subtitle_track_flags` (default / forced / external). Embedded PGS verified with a
  generated Blu-ray subtitle stream (timing and placement), in `pctest` and in the app.

## [1.2.5] — 2026-11-19 (Windows)

### Engine
- **Subtitles** (`pc_subtitle.c`, portable): every embedded subtitle stream is decoded as the file
  is read, so switching tracks is instant. Text formats (SubRip, ASS/SSA, WebVTT, mov_text...)
  come out as plain text (styling removed); bitmap formats (PGS, DVD, DVB) as BGRA images with
  their placement. Subtitle files can be added as tracks. Timed like the video (audio latency
  setting included). New API: `pc_player_subtitle_*`, `pc_player_add_subtitle_file`.
- `pcdump`/`pctest`: `--sub N` / `--sub-file F` print subtitle changes during playback.

### Windows
- Subtitles drawn over the video. **CC** button in the controls bar (Off, tracks, Load Subtitle
  File…) and the **S** key cycles tracks. `.srt`, `.ass`, `.ssa` and `.vtt` files named like the
  video (`Movie.srt`, `Movie.en.srt`) are added automatically; non-UTF-8 files are converted.
- Subtitles stay off until you pick a track; the language picked is then used for the next
  videos. Forced tracks are shown even when subtitles are off.

## [1.2.4] — 2026-11-19 (Windows)

### Windows
- **The playlist is restored at launch:** saved to `%LOCALAPPDATA%\SurroundPlayer\playlist.json`
  (shortly after each change and at exit), including exact cue sheet tracks, the current track
  and its position. The current track is selected but not playing; Play resumes where it was.
  Entries whose files are gone are dropped.
- **Playlist files:** **Save…** under the playlist (or **Ctrl+S**) writes an `.m3u8` with paths
  relative to its folder; cue sheet tracks are written as their sheet. Opening or dropping an
  `.m3u`/`.m3u8` adds its entries, and it shows in Open Recent.

## [1.2.3] — 2026-11-19 (Windows)

### Engine
- `PCInfo.source_rate` / `source_bits`: the playing track's sample rate and bit depth (0 bits for
  lossy formats). The source description and track names end in ", 24-bit" etc.

### Windows
- The controls bar shows the source format next to the output badge, e.g. "24-bit / 96 kHz", or
  just "48 kHz" for lossy formats.

## [1.2.2] — 2026-11-19 (Windows)

### Windows
- **Open Recent:** a history button next to Open/Add folder (or **Ctrl+R**) lists the last 10
  opened files, folders or cue sheets, with Clear Menu. Same rules as the Mac menu.

## [1.2.1] — 2026-11-19

### macOS
The Mac app catches up with the Windows app's features [1460afd].
- **Multichannel PCM output** in the CoreAudio back-end. Surround goes out as decoded PCM in the
  source's own channel layout and sample rate, with exclusive access and nothing re-encoded.
  It's for HDMI straight into an AV receiver.
  - Speaker routing follows the device's reported channel layout.
  - Falls back to stereo PCM, giving the reason, when the device can't take it.
  - `pctest --mc-pcm` for headless testing.
  - Not yet tried on a real HDMI device.
- **"Surround output" setting:** Dolby Digital / DTS / Multichannel PCM / Off, the same as the
  Windows app.
- **.cue sheets:** a sheet becomes separate playlist tracks, and the audio file it covers is
  hidden. Tracks of the same file play gaplessly (no reopen). Sheets written on Windows
  (backslash paths, Windows-1252 text) work.
- **Folder artwork** (cover.jpg, folder.jpg, …) when a file has no embedded art.
- **Audio tracks:** the track menu shows the current track's name, **A** cycles tracks, and the
  badge shows "PCM 5.1" for untranscoded multichannel.
- **File ▸ Open Recent:** the last 10 opened files, folders or cue sheets.
- Version shown in Settings. `.cue` files can be opened from Finder.
- **Full screen:** the top bar (title bar and toolbar) fades out with the controls after 3 s
  without mouse movement, and the picture now runs under it [cb9773a].

### Windows
- Folder artwork when a file has no embedded art. `pcdump` prints a `cover art:` line [bdbe110].

### Docs
- README covers both macOS and Windows: builds, testing and features [fa53ef0].

## [1.2.0] — 2026-11-18 (Windows)

### Added
- .cue sheet support. Sheets can be UTF-8, UTF-16 or the ANSI code page. A missing `FILE` falls
  back to the same name with another media extension. Consecutive tracks of one file switch
  without reopening (gapless) [efa13d6].

## [1.1.0] — 2026-11-17 (Windows)

### Added
- **Multichannel PCM output** (engine + WASAPI) [797be84].
  - Multichannel sources go out untranscoded in their own layout and rate. Native AC3/DTS
    still pass through.
  - WASAPI tries the source rate and 48 kHz, side/back channel variants, and
    s24-in-32 / s32 / s16 / float.
  - Verified: the Samsung TV accepts 6 ch 24-bit/96 kHz over HDMI.
  - `pcdump --mc-pcm` and `--track N`. `regress.sh` checks multichannel channel mapping and
    track selection.
- "Surround output" setting: Dolby Digital / DTS / Multichannel PCM / Off [797be84].
- Audio track menu labelled with the current track, **A** cycles tracks, "PCM 5.1" badge
  [797be84].
- The app is shared as a single self-contained `.exe`, and the version is shown in Settings
  [be8591f].
- `SURROUND_DEBUG` logs start-up breadcrumbs [be8591f].

## [1.0.0] — 2026-11-17 (Windows)

First Windows 11 build: the same engine, with new back-ends and a WinUI 3 app.
- **Step 1:** FFmpeg 9.0.2 (with the local patches) built with MSVC, plus a CMake + clang-cl
  build of the engine and `pcdump`. `regress.sh` passes on Windows [ccfe799].
- **Step 2:** WASAPI audio back-end [d11c144].
  - Exclusive, event-driven IEC 61937 bitstream with the Dolby Digital / DTS subtypes.
  - Shared float PCM.
  - Bitstreaming only to digital outputs.
  - `pctest devices` / `play`.
  - Verified on the Samsung: the amp shows Dolby Digital. Over HDMI the TV refuses DTS, so DTS
    mode falls back to PCM.
- **Device hot-plug:** device change callback and lost-output detection. Playback reopens at
  the same position when the output goes away (e.g. the TV changes input) [32d4a46].
- **Step 3:** D3D11VA hardware video decoding (NV12/P010 textures shared with the renderer),
  with software frames as BGRA [b91c4b4].
- **Step 4:** WinUI 3 (C#, .NET 8) app on `playercore.dll` [7a17ceb].
  - Playlist with search and drag/drop, device menu, output badge, single-key shortcuts.
  - Full screen with auto-hiding controls.
  - D3D11 video renderer.
  - Settings stored as JSON with the macOS keys.
- DPI-aware window size, remembered between runs (it was tiny at 300% scaling on a 4K TV)
  [17afad4].
- MilkDrop-style visualiser ported: HLSL shaders, the 13 presets, the audio analyser and a D3D11
  renderer [9cae81a].
- `build_win.ps1 -Package`: self-contained app folder + zip [453895a].

## [1.0] — 2026-11-17 (macOS)

First release: a native macOS player (SwiftUI + C engine on FFmpeg) built to get surround
sound to an optical-only amp. The chain is Mac → HDMI → TV → optical → amp. The approach
is modelled on Kodi's WASAPI-exclusive passthrough.

### Added
- **Surround as a bitstream** [037877f].
  - Multichannel audio is decoded, downmixed to 5.1 when needed, encoded to Dolby Digital
    (AC3), and sent as IEC 61937 through CoreAudio.
  - CoreAudio setup: hog mode, mixing off, physical format switched to the TV's digital
    format.
  - Native AC3 passes through untouched.
  - Encoded-silence keep-alive while paused or seeking, so the amp stays locked.
  - The output is kept open between files.
  - Never bitstreams to speakers or headphones.
- **Playback** [037877f].
  - Music and video (mp4, mkv, …), with VideoToolbox hardware video decoding.
  - A/V sync to the audio clock, with an adjustable audio latency.
  - Playlist, audio track selection, device picker with hot-plug handling, output badge.
- **Playlist and builds** [b9a823d].
  - App icon.
  - Folder drag and drop (scanned recursively).
  - Playlist search.
  - Apple Silicon, Intel and universal builds.
- **Visualiser and full screen** [6a002cb].
  - MilkDrop 2-style visualiser (Metal, 13 original presets with blending), off by default.
    When on it also replaces a file's video.
  - Full-screen player with auto-hiding controls.
- **DTS output:** transcode to DTS 5.1 as an alternative to Dolby Digital; in DTS mode native
  DTS passes through too [fb50c99]. Includes a fix for an out-of-bounds read in FFmpeg's DTS
  encoder (`patches/ffmpeg/`).

### Changed
- Engine restructured for porting: a portable core plus per-OS audio/video back-ends, stub
  back-ends, the `pcdump` dump tool and the `regress.sh` behaviour tests. Output was verified
  byte-identical before and after [47b22ca].
- Project context for continuing development in CLAUDE.md and `docs/PORTING_WINDOWS.md`
  [16a5b12, 2ed39d4].
