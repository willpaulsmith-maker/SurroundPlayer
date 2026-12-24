#!/bin/bash
# Behavioural regression test of the engine's output stream, runnable on any OS with
# bash, ffmpeg/ffprobe and python3 (macOS, or MSYS2/Git Bash on Windows). Generates
# its own test media, runs every output mode through a dump tool, and checks:
#   - codec / layout / rate of the IEC 61937 stream (ffprobe -f spdif)
#   - burst spacing (AC3 6144 bytes, DTS 2048 bytes)
#   - every channel carries the same tone as the source's channel (channel mapping)
#   - passthrough payloads are bit-identical to the source
# Nothing is played on any device.
#   scripts/regress.sh [dump-tool]   (default: .build/portable/pcdump from check_portable.sh)
set -uo pipefail
cd "$(dirname "$0")/.."
DUMP="${1:-.build/portable/pcdump}"
[ -x "$DUMP" ] || { echo "dump tool $DUMP not found (run scripts/check_portable.sh first)"; exit 2; }
PY=$(command -v python3 || command -v python) || { echo "python3 not found"; exit 2; }   # Windows: often just "python"
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
FAIL=0
pass() { echo "  ok    $1"; }
fail() { echo "  FAIL  $1"; FAIL=1; }
ff() { ffmpeg -hide_banner -loglevel error -y "$@"; }

echo "generating test media in $W"
# one distinct tone per channel, explicitly mapped (FL 300, FR 500, FC 700, LFE 60, SL 1100, SR 1300)
ff -f lavfi -i sine=f=300:sample_rate=48000 -f lavfi -i sine=f=500:sample_rate=48000 -f lavfi -i sine=f=700:sample_rate=48000 \
   -f lavfi -i sine=f=60:sample_rate=48000 -f lavfi -i sine=f=1100:sample_rate=48000 -f lavfi -i sine=f=1300:sample_rate=48000 \
   -filter_complex "join=inputs=6:channel_layout=5.1(side):map=0.0-FL|1.0-FR|2.0-FC|3.0-LFE|4.0-SL|5.0-SR[a]" \
   -map "[a]" -t 6 -c:a flac "$W/src.flac"
ff -i "$W/src.flac" -c:a eac3 -b:a 640k "$W/eac3.mkv"
ff -i "$W/src.flac" -c:a ac3 -b:a 448k "$W/ac3.mkv"
# DTS source made with the engine's own (patched) encoder: stock FFmpeg's dca encoder
# can crash (patches/ffmpeg/0001-dcaenc-fix-lfe-history-read.patch)
"$DUMP" "$W/src.flac" "$W/dts.spdif" --dts > /dev/null && ff -f spdif -i "$W/dts.spdif" -c copy "$W/dts.mkv"
ff -f lavfi -i sine=f=440:sample_rate=44100 -t 4 -ac 2 -c:a libmp3lame "$W/stereo.mp3" 2>/dev/null ||
  ff -f lavfi -i sine=f=440:sample_rate=44100 -t 4 -ac 2 -c:a flac "$W/stereo.flac"
STEREO=$(ls "$W"/stereo.* | head -1)

# per-channel dominant frequency (zero crossings), seconds 1..4
cat > "$W/freqs.py" <<'EOF'
import sys, wave, struct
w = wave.open(sys.argv[1]); ch = w.getnchannels(); sr = w.getframerate()
w.readframes(sr); data = w.readframes(sr * 3)
n = len(data) // (2 * ch); s = struct.unpack('<%dh' % (n * ch), data)
print(' '.join(str(round(sum(1 for i in range(1, n) if (x[i-1] < 0) != (x[i] < 0)) / 2 / (n / sr), -1))
               for x in (s[c::ch] for c in range(ch))))
EOF
cat > "$W/bursts.py" <<'EOF'
import sys
d = open(sys.argv[1], 'rb').read()
offs = [i for i in range(0, len(d) - 4, 2) if d[i:i+4] == b'\x72\xf8\x1f\x4e']
print(sorted(set(offs[i+1] - offs[i] for i in range(len(offs) - 1))) if len(offs) > 1 else [])
EOF
ff -i "$W/src.flac" -c:a pcm_s16le "$W/src.wav"
SRC_FREQS=$("$PY" -I "$W/freqs.py" "$W/src.wav")
echo "source channel tones: $SRC_FREQS"

check_stream() { # name file expect-codec expect-layout expect-spacing
    local info; info=$(ffprobe -hide_banner -f spdif -i "$2" 2>&1 | grep "Stream #0")
    echo "$info" | grep -q "$3" && echo "$info" | grep -q "48000 Hz" && echo "$info" | grep -q "$4" \
        && pass "$1: $3 $4 48 kHz" || fail "$1: got '$info'"
    local sp; sp=$("$PY" -I "$W/bursts.py" "$2")
    [ "$sp" = "[$5]" ] && pass "$1: bursts every $5 bytes" || fail "$1: burst spacing $sp, want [$5]"
}
check_channels() { # name file
    ff -f spdif -i "$2" -c:a pcm_s16le "$W/out.wav"
    local f; f=$("$PY" -I "$W/freqs.py" "$W/out.wav")
    [ "$f" = "$SRC_FREQS" ] && pass "$1: channel mapping ($f)" || fail "$1: channels '$f' != source '$SRC_FREQS'"
}
check_passthrough() { # name dump source fmt
    ff -i "$3" -map 0:a -c copy -f "$4" "$W/es.src"
    ff -f spdif -i "$2" -c copy -f "$4" "$W/es.out"
    cmp -s "$W/es.src" "$W/es.out" && pass "$1: payload bit-identical to source" || fail "$1: payload differs from source"
}
run() { "$DUMP" "$@" > "$W/log.txt" 2>&1 || { fail "dump $*: $(cat "$W/log.txt")"; return 1; }; }

echo "AC3 transcode (E-AC3 5.1 source)"
run "$W/eac3.mkv" "$W/o1.spdif" && { check_stream "ac3" "$W/o1.spdif" "ac3" "5.1(side)" 6144; check_channels "ac3" "$W/o1.spdif"; }
echo "DTS transcode (E-AC3 5.1 source)"
run "$W/eac3.mkv" "$W/o2.spdif" --dts && { check_stream "dts" "$W/o2.spdif" "dts" "5.1(side)" 2048; check_channels "dts" "$W/o2.spdif"; }
echo "AC3 passthrough"
run "$W/ac3.mkv" "$W/o3.spdif" && { check_stream "ac3 pass" "$W/o3.spdif" "ac3" "5.1(side)" 6144; check_passthrough "ac3 pass" "$W/o3.spdif" "$W/ac3.mkv" ac3; }
echo "DTS passthrough (DTS mode)"
run "$W/dts.mkv" "$W/o4.spdif" --dts && { check_stream "dts pass" "$W/o4.spdif" "dts" "5.1(side)" 2048; check_passthrough "dts pass" "$W/o4.spdif" "$W/dts.mkv" dts; }
echo "DTS source in AC3 mode -> AC3"
run "$W/dts.mkv" "$W/o5.spdif" && { check_stream "dts->ac3" "$W/o5.spdif" "ac3" "5.1(side)" 6144; check_channels "dts->ac3" "$W/o5.spdif"; }
echo "AC3 source in DTS mode -> passthrough"
run "$W/ac3.mkv" "$W/o6.spdif" --dts && check_passthrough "ac3 in dts mode" "$W/o6.spdif" "$W/ac3.mkv" ac3
echo "Stereo encoded as DTS"
run "$STEREO" "$W/o7.spdif" --dts --stereo && check_stream "stereo dts" "$W/o7.spdif" "dts" "stereo" 2048
echo "PCM (FLAC 5.1 -> f32le stereo 48 kHz)"
run "$W/src.flac" "$W/o8.raw" --pcm && {
    sz=$(wc -c < "$W/o8.raw"); want=$((6 * 48000 * 2 * 4))
    [ $(( sz > want - 48000 && sz < want + 48000 )) = 1 ] && pass "pcm: $sz bytes (~6 s stereo float)" || fail "pcm: $sz bytes, want ~$want"
}

echo "Multichannel PCM, untranscoded (FLAC 5.1 -> f32le 6 ch at the source rate)"
run "$W/src.flac" "$W/o9.raw" --mc-pcm && {
    sz=$(wc -c < "$W/o9.raw"); want=$((6 * 48000 * 6 * 4))
    [ $(( sz > want - 96000 && sz < want + 96000 )) = 1 ] && pass "mc pcm: $sz bytes (~6 s, 6 ch float)" || fail "mc pcm: $sz bytes, want ~$want"
    ff -f f32le -ar 48000 -ch_layout "5.1(side)" -i "$W/o9.raw" -c:a pcm_s16le "$W/o9.wav"
    f=$("$PY" -I "$W/freqs.py" "$W/o9.wav")
    [ "$f" = "$SRC_FREQS" ] && pass "mc pcm: channel mapping ($f)" || fail "mc pcm: channels '$f' != source '$SRC_FREQS'"
}
echo "Audio track selection (AC3 + FLAC tracks, --track 1)"
ff -i "$W/ac3.mkv" -i "$W/src.flac" -map 0:a -map 1:a -c copy "$W/tracks.mkv"
run "$W/tracks.mkv" "$W/o10.raw" --track 1 --mc-pcm && {
    grep -q "^source: flac" "$W/log.txt" && grep -q "(playing)" "$W/log.txt" \
        && pass "track 1 selected: $(grep '^source:' "$W/log.txt")" || fail "track selection: $(head -3 "$W/log.txt")"
}
echo "English soundtrack first (French default, an English commentary, English, German)"
ff -f lavfi -i "sine=440:d=1" -f lavfi -i "sine=550:d=1" -f lavfi -i "sine=660:d=1" -f lavfi -i "sine=770:d=1" \
   -map 0 -map 1 -map 2 -map 3 -c:a flac -metadata:s:a:0 language=fre -metadata:s:a:1 language=eng \
   -metadata:s:a:1 title="Director's commentary" -metadata:s:a:2 language=eng -metadata:s:a:3 language=ger \
   -disposition:a:0 default -t 1 "$W/langs.mkv"
run "$W/langs.mkv" "$W/o10e.raw" --pcm && {
    grep -q "^track 3: eng.*(playing)" "$W/log.txt" && pass "the English track plays, not the commentary or the default French" \
        || fail "english first: $(grep '^track' "$W/log.txt" | tr '\n' ' ')"
}
run "$W/langs.mkv" "$W/o10f.raw" --pcm --track 0 && {
    grep -q "^track 1: fre.*(playing)" "$W/log.txt" && pass "a chosen track still wins (--track 0: French)" \
        || fail "chosen track: $(grep '^track' "$W/log.txt" | tr '\n' ' ')"
}
ff -i "$W/langs.mkv" -map 0:a:0 -map 0:a:3 -c copy "$W/nolang.mkv"
run "$W/nolang.mkv" "$W/o10g.raw" --pcm && {
    grep -q "^track 1: fre.*(playing)" "$W/log.txt" && pass "no English track: the file's default as before" \
        || fail "no english: $(grep '^track' "$W/log.txt" | tr '\n' ' ')"
}

echo "Stereo upmix (stereo -> 5.1, FFmpeg surround filter)"
# per-channel levels of a 6-channel f32le dump (FL FR FC LFE BL BR), seconds 2..4; then a check
cat > "$W/upmix.py" <<'EOF2'
import sys, math
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); ch = 6; rate = 48000
seg = a[2 * rate * ch: 4 * rate * ch]
db = []
for c in range(ch):
    x = seg[c::ch]; e = math.fsum(v * v for v in x) / max(1, len(x))
    db.append(10 * math.log10(e) if e > 1e-15 else -150.0)
FL, FR, FC, LFE, BL, BR = db
rule = sys.argv[2]
ok = {
    'left':      FL > max(FR, FC, BL, BR) + 20,                  # hard left stays front left
    'centre':    FC > FL - 6 and max(BL, BR) < FL - 30,          # centred -> centre (+ fronts), not rears
    'antiphase': min(BL, BR) > max(FL, FR, FC) + 6,              # out-of-phase ambience -> rears
    'norears':   max(BL, BR) < FL - 40,                          # surround=-40
    'nocentre':  FC < FL - 40,                                   # center=0: phantom centre
    'lfe':       LFE > FL - 20,                                  # bass reaches the sub
    'nolfe':     LFE < FL - 60,                                  # lfe=-40
    'mono':      FC > FL - 6,                                    # mono -> centre
}[rule]
print(('ok ' if ok else 'BAD ') + ' '.join('%s %.1f' % (n, v) for n, v in zip(['FL', 'FR', 'FC', 'LFE', 'BL', 'BR'], db)))
EOF2
up_check() { # name dump rule
    local r; r=$("$PY" -I "$W/upmix.py" "$2" "$3")
    case "$r" in ok*) pass "$1: ${r#ok }";; *) fail "$1: ${r#BAD }";; esac
}
ff -f lavfi -i "aevalsrc=0.25*sin(2*PI*1000*t)|0:s=48000:d=6" -t 6 -c:a flac "$W/up_left.flac"
ff -f lavfi -i "aevalsrc=0.25*sin(2*PI*1000*t)|0.25*sin(2*PI*1000*t):s=48000:d=6" -t 6 -c:a flac "$W/up_centre.flac"
ff -f lavfi -i "aevalsrc=0.25*sin(2*PI*1000*t)|-0.25*sin(2*PI*1000*t):s=48000:d=6" -t 6 -c:a flac "$W/up_anti.flac"
ff -f lavfi -i "aevalsrc=0.25*sin(2*PI*50*t)|0.25*sin(2*PI*50*t):s=48000:d=6" -t 6 -c:a flac "$W/up_bass.flac"
ff -f lavfi -i "aevalsrc=0.25*sin(2*PI*1000*t):s=48000:d=6" -t 6 -c:a flac "$W/up_mono.flac"
ff -f lavfi -i "aevalsrc='if(eq(n,48000),0.5,0)|if(eq(n,48000),0.5,0)':s=48000:d=3" -t 3 -c:a flac "$W/up_imp.flac"
run "$W/up_left.flac" "$W/u1.raw" --mc-pcm --upmix && up_check "upmix hard left" "$W/u1.raw" left
# multichannel PCM upmix goes out like native 5.1: 5.1(side) at 48 kHz, whatever the source rate
ff -f lavfi -i "aevalsrc=0.25*sin(2*PI*1000*t)|-0.25*sin(2*PI*1000*t):s=44100:d=6" -t 6 -c:a flac "$W/up_44k.flac"
run "$W/up_44k.flac" "$W/u0.raw" --mc-pcm --upmix && {
    grep -q "^output: PCM 5.1(side) 48000 Hz (upmixed from stereo)" "$W/log.txt" \
        && pass "upmix pcm: 5.1(side) 48 kHz from a 44.1 kHz source" || fail "upmix pcm: $(grep '^output' "$W/log.txt")"
    up_check "upmix pcm 44.1k ambience in the side surrounds" "$W/u0.raw" antiphase
}
run "$W/up_centre.flac" "$W/u2.raw" --mc-pcm --upmix && {
    up_check "upmix centred" "$W/u2.raw" centre
    grep -q "upmixed from stereo" "$W/log.txt" && pass "upmix: output says 'upmixed from stereo'" || fail "upmix: $(grep '^output' "$W/log.txt")"
}
run "$W/up_anti.flac" "$W/u3.raw" --mc-pcm --upmix && up_check "upmix ambience" "$W/u3.raw" antiphase
run "$W/up_anti.flac" "$W/u4.raw" --mc-pcm --upmix-set surround=-40 && up_check "upmix surround=-40" "$W/u4.raw" norears
run "$W/up_centre.flac" "$W/u5.raw" --mc-pcm --upmix-set center=0 && up_check "upmix center=0" "$W/u5.raw" nocentre
run "$W/up_bass.flac" "$W/u6.raw" --mc-pcm --upmix-set lfe=0 && up_check "upmix lfe=0 dB" "$W/u6.raw" lfe
run "$W/up_bass.flac" "$W/u7.raw" --mc-pcm --upmix-set lfe=-40 && up_check "upmix lfe=-40" "$W/u7.raw" nolfe
run "$W/up_mono.flac" "$W/u8.raw" --mc-pcm --upmix && {
    up_check "upmix mono" "$W/u8.raw" mono
    grep -q "upmixed from mono" "$W/log.txt" && pass "upmix: mono source described" || fail "upmix mono: $(grep '^output' "$W/log.txt")"
}
echo "Mono to surround (a room for mono recordings, placed in the surrounds by the upmix)"
ff -f lavfi -i "anoisesrc=c=pink:a=0.3:d=8,volume='0.3+0.7*gt(sin(2*PI*1.3*t),0)':eval=frame" -ac 1 -t 8 -c:a flac "$W/ms_mono.flac"
ff -i "$W/ms_mono.flac" -ac 2 -c:a flac "$W/ms_dual.flac"
ff -f lavfi -i "anoisesrc=c=pink:a=0.3:d=8:seed=1" -f lavfi -i "anoisesrc=c=pink:a=0.3:d=8:seed=2" \
   -filter_complex "[0][1]amerge=inputs=2" -t 8 -c:a flac "$W/ms_stereo.flac"
cat > "$W/mslev.py" <<'EOF2'
import sys, math
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); ch = 6; r = 48000
seg = a[3 * r * ch: 7 * r * ch]
db = []
for c in range(ch):
    x = seg[c::ch]; e = math.fsum(v * v for v in x) / max(1, len(x)); db.append(10 * math.log10(e) if e > 1e-15 else -150.0)
FL, FR, FC, LFE, SL, SR = db
lo, hi = (float(v) for v in sys.argv[2].split(','))   # the surrounds' level under the front left, dB
ok = lo <= FL - max(SL, SR) <= hi and abs(SL - SR) < 1.5
print(('ok ' if ok else 'BAD ') + 'surrounds %.1f dB under the fronts (FL %.1f FC %.1f SL %.1f SR %.1f)' % (FL - max(SL, SR), FL, FC, SL, SR))
EOF2
ms_check() { local r; r=$("$PY" -I "$W/mslev.py" "$2" "$3"); case "$r" in ok*) pass "$1: ${r#ok }";; *) fail "$1: ${r#BAD }";; esac; }
run "$W/ms_mono.flac" "$W/ms0.raw" --mc-pcm --upmix && ms_check "mono, off: nothing in the surrounds" "$W/ms0.raw" 60,200
run "$W/ms_mono.flac" "$W/ms1.raw" --mc-pcm --upmix --mono 1,50,0 && ms_check "mono, auto 50%: a room in the surrounds" "$W/ms1.raw" 9,16
run "$W/ms_dual.flac" "$W/ms2.raw" --mc-pcm --upmix --mono 1,50,0 && ms_check "dual mono (left = right), auto 50%: found and given the room" "$W/ms2.raw" 9,16
run "$W/ms_mono.flac" "$W/ms3.raw" --mc-pcm --upmix --mono 1,100,0 && ms_check "mono, auto 100%: louder room" "$W/ms3.raw" 5,11
run "$W/ms_mono.flac" "$W/ms3s.raw" --mc-pcm --upmix --mono 1,50,1 && ms_check "mono, auto 50% small room" "$W/ms3s.raw" 9,18
run "$W/ms_stereo.flac" "$W/ms4.raw" --mc-pcm --upmix && run "$W/ms_stereo.flac" "$W/ms5.raw" --mc-pcm --upmix --mono 1,100,1 && {
    cmp -s "$W/ms4.raw" "$W/ms5.raw" && pass "stereo, auto: left exactly as it was" || fail "stereo, auto: the output changed"
}
run "$W/ms_stereo.flac" "$W/ms6.raw" --mc-pcm --upmix --mono 2,50,0 && {
    cmp -s "$W/ms4.raw" "$W/ms6.raw" && fail "stereo, always: no room added" || pass "stereo, always: the room is added"
}
run "$W/ms_mono.flac" "$W/ms7.raw" --mc-pcm --mono 2,100,0 && run "$W/ms_mono.flac" "$W/ms8.raw" --mc-pcm && {
    cmp -s "$W/ms7.raw" "$W/ms8.raw" && pass "upmix off: untouched (the stage only runs on the upmix)" || fail "upmix off: the output changed"
}

echo "Headphones (binaural from the speaker channels, the Headphone Virtualiser's engine)"
cat > "$W/hpclick.py" <<'EOF2'
import sys
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read())
def first(c):
    x = a[c::2]; pk = max(abs(v) for v in x)
    for i, v in enumerate(x):
        if abs(v) > 0.3 * pk: return i, pk
(il, pl), (ir, pr) = first(0), first(1)
rule, base = sys.argv[2], int(sys.argv[3])
ok = {'left': il < ir and pl > pr * 1.3, 'right': ir < il and pr > pl * 1.3,
      'centre': abs(il - ir) <= 1 and abs(pl - pr) < 0.05 * pl}[rule] and min(il, ir) - base in range(0, 40)
print(('ok ' if ok else 'BAD ') + 'left ear at +%d (peak %.3f), right ear at +%d (peak %.3f)' % (il - base, pl, ir - base, pr))
EOF2
hp_click() { local r; r=$("$PY" -I "$W/hpclick.py" "$2" "$3" "$4"); case "$r" in ok*) pass "$1: ${r#ok }";; *) fail "$1: ${r#BAD }";; esac; }
for c in FL SR FC; do
    e=""; for k in FL FR FC LFE SL SR; do if [ "$k" = "$c" ]; then e="$e|if(eq(n,48000),0.8,0)"; else e="$e|0"; fi; done
    ff -f lavfi -i "aevalsrc='${e#|}':c=5.1(side):s=48000:d=3" -t 3 -c:a flac "$W/hp_$c.flac"
done
# a test BRIR set, 14 channels in HeSuVi order (the speaker's own side's ear earlier and louder)
"$PY" -I - "$W/brir14.wav" <<'EOF2'
import sys, struct, random, math
fs = 48000; n = int(0.3 * fs); ch = 14; random.seed(3)
ipsi = {0, 2, 4, 6, 7, 9, 11, 13}
data = [[0.0] * n for _ in range(ch)]
for c in range(ch):
    dl, g = (int(0.0002 * fs), 0.9) if c in ipsi else (int(0.0006 * fs), 0.45)
    if c in (6, 13): dl, g = int(0.0003 * fs), 0.7
    data[c][dl] = g
    for i in range(int(0.002 * fs), n): data[c][i] += random.gauss(0, 1) * 0.02 * math.exp(-i / (0.06 * fs))
with open(sys.argv[1], 'wb') as f:
    nb = n * ch * 4
    f.write(b'RIFF' + struct.pack('<I', 36 + nb) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 3, ch, fs, fs * ch * 4, ch * 4, 32) + b'data' + struct.pack('<I', nb))
    f.write(b''.join(struct.pack('<' + 'f' * ch, *[data[c][i] for c in range(ch)]) for i in range(n)))
EOF2
run "$W/hp_FL.flac" "$W/hp1.raw" --pcm --headphones 0 && {
    hp_click "headphones, modelled: front left at the left ear first" "$W/hp1.raw" left 48000
    grep -q "^output: Headphones: binaural from 5.1(side) 48000 Hz" "$W/log.txt" && pass "headphones: output described" || fail "headphones: $(grep '^output' "$W/log.txt")"
}
run "$W/hp_SR.flac" "$W/hp2.raw" --pcm --headphones 0 && hp_click "headphones, modelled: surround right at the right ear" "$W/hp2.raw" right 48000
run "$W/hp_FC.flac" "$W/hp3.raw" --pcm --headphones 0 && hp_click "headphones, modelled: centre at both ears alike" "$W/hp3.raw" centre 48000
run "$W/hp_FL.flac" "$W/hp4.raw" --pcm --headphones 1 --brir "$W/brir14.wav" && {
    grep -q "^brir: loaded" "$W/log.txt" && pass "BRIR set loaded" || fail "BRIR: $(grep '^brir' "$W/log.txt")"
    hp_click "headphones, BRIR: front left, after one 1024-sample block" "$W/hp4.raw" left 49024
}
run "$W/hp_SR.flac" "$W/hp5.raw" --pcm --headphones 1 --brir "$W/brir14.wav" && hp_click "headphones, BRIR: surround right" "$W/hp5.raw" right 49024
run "$W/hp_FC.flac" "$W/hp6.raw" --pcm --headphones 1 --brir "$W/brir14.wav" && hp_click "headphones, BRIR: centre" "$W/hp6.raw" centre 49024
run "$W/hp_FC.flac" "$W/hp6b.raw" --pcm --headphones 1 --brir "$W/brir14.wav" --hp-bypass && {
    "$PY" -I - "$W/hp6b.raw" <<'EOF2' && pass "virtual surround off: the centre at -3 dB in both channels, no delay" || fail "virtual surround off: not a plain downmix"
import sys
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read())
L, R = a[0::2], a[1::2]
pl = max(range(len(L)), key=lambda i: abs(L[i])); pr = max(range(len(R)), key=lambda i: abs(R[i]))
ok = pl == pr == 48000 and abs(abs(L[pl]) - 0.8 * 0.7071) < 0.02 and abs(abs(R[pr]) - 0.8 * 0.7071) < 0.02
print(pl, pr, L[pl], R[pr]); sys.exit(0 if ok else 1)
EOF2
}
ff -f lavfi -i "aevalsrc=0|0|0:s=48000:d=1" -t 1 -c:a pcm_f32le "$W/brir3.wav"
run "$W/hp_FL.flac" "$W/hp7.raw" --pcm --headphones 1 --brir "$W/brir3.wav" && {
    grep -q "^brir: .*3 channels" "$W/log.txt" && pass "a 3-channel file is refused as a BRIR set" || fail "bad BRIR: $(grep '^brir' "$W/log.txt")"
    hp_click "refused BRIR: the modelled room instead" "$W/hp7.raw" left 48000
}
ff -i "$W/hp_FL.flac" -c:a ac3 -b:a 448k "$W/hp_ac3.ac3"
run "$W/hp_ac3.ac3" "$W/hp8.raw" --headphones 0 && {
    grep -q "^output: Headphones: binaural" "$W/log.txt" && pass "headphones: a Dolby Digital track is decoded, not passed through" || fail "headphones ac3: $(grep '^output' "$W/log.txt")"
}
run "$W/up_anti.flac" "$W/hp9.raw" --pcm --upmix --headphones 0 && {
    grep -q "^output: Headphones: binaural from 5.1(side) (upmixed from stereo)" "$W/log.txt" && pass "headphones: stereo upmixed to 5.1 first" || fail "headphones upmix: $(grep '^output' "$W/log.txt")"
}
run "$W/up_centre.flac" "$W/hp10.raw" --pcm --headphones 0 && {
    grep -q "^output: Headphones: binaural from stereo 48000 Hz" "$W/log.txt" && pass "headphones: stereo without the upmix, as two speakers" || fail "headphones stereo: $(grep '^output' "$W/log.txt")"
}

# latency: the dump starts with the graph's priming, stamped 2048 samples early, so the impulse
# at 1.000 s must sit at index 48000 + 2048 (any other offset would put video out of sync)
run "$W/up_imp.flac" "$W/u9.raw" --mc-pcm --upmix && {
    k=$("$PY" -I -c "
import sys
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); n = len(a) // 6
print(max(range(n), key=lambda i: abs(a[i * 6 + 2])))" "$W/u9.raw")
    [ "$k" = 50048 ] && pass "upmix latency: impulse at 48000+2048 (compensated in the timestamps)" || fail "upmix latency: impulse at $k, want 50048"
}
run "$W/up_centre.flac" "$W/u10.spdif" --upmix && {
    check_stream "upmix ac3" "$W/u10.spdif" "ac3" "5.1" 6144
    grep -q "upmixed from stereo, transcoded" "$W/log.txt" && pass "upmix ac3: transcoded from stereo" || fail "upmix ac3: $(grep '^output' "$W/log.txt")"
}
# DTS too (1.3.0 couldn't open the DTS encoder for upmixed audio: it has no 5.1 with back surrounds)
run "$W/up_anti.flac" "$W/u12.spdif" --upmix --dts && {
    check_stream "upmix dts" "$W/u12.spdif" "dts" "5.1" 2048
    ff -f spdif -i "$W/u12.spdif" -f f32le -ac 6 "$W/u12.raw"
    up_check "upmix dts ambience" "$W/u12.raw" antiphase
}
run "$W/up_centre.flac" "$W/u11.raw" && {
    grep -q "^output: PCM 2 ch" "$W/log.txt" && pass "upmix off: stereo stays stereo PCM" || fail "upmix off: $(grep '^output' "$W/log.txt")"
}

echo "Virtual surround speakers (the binaural mix with crosstalk cancellation, pc_xtc.c)"
# tones on one channel of a 5.1 file; the dumps are checked in a simulated listener with the head model the canceller assumes
spk_tone() {  # name channel
    local e=""; for k in FL FR FC LFE SL SR; do if [ "$k" = "$2" ]; then e="$e|0.2*sin(2*PI*700*t)+0.2*sin(2*PI*1500*t)+0.2*sin(2*PI*3000*t)"; else e="$e|0"; fi; done
    ff -f lavfi -i "aevalsrc='${e#|}':c=5.1(side):s=48000:d=4" -t 4 -c:a flac "$W/$1.flac"
}
spk_tone spk_sl SL; spk_tone spk_fc FC
cat > "$W/ears.py" <<'EOF2'
# The level difference between the ears for each tone: of the binaural mix itself (as headphones would play it, the
# first dump) and at the ears of a listener between two speakers at +-30 degrees (the other dumps), Brown & Duda head.
import sys, math, cmath
from array import array
fs, r, c = 48000, 0.0875, 343.0
def load(p):
    a = array('f'); a.frombytes(open(p, 'rb').read()); return a[0::2], a[1::2]
def ph(x, f):   # the tone's complex amplitude over seconds 1..3
    seg = x[fs:3 * fs]; w = 2 * math.pi * f / fs
    return sum(v * cmath.exp(-1j * w * i) for i, v in enumerate(seg)) * 2 / len(seg)
def shadow(theta, f):
    a = 1.05 + 0.95 * math.cos(theta / (150 * math.pi / 180) * math.pi); s = 2j * math.pi * f; w0 = c / r
    return (2 * w0 + a * s) / (2 * w0 + s)
def ears(Lp, Rp, f, half=math.radians(30)):
    I, C = shadow(math.pi / 2 - half, f), shadow(math.pi / 2 + half, f)
    d = cmath.exp(-2j * math.pi * f * (r / c) * (half + math.sin(half)))
    return I * Lp + C * d * Rp, I * Rp + C * d * Lp
fr = (700.0, 1500.0, 3000.0)
ild = lambda a, b: 20 * math.log10(abs(a) / abs(b))
L0, R0 = load(sys.argv[1]); out = []
want = [ild(ph(L0, f), ph(R0, f)) for f in fr]
for p in sys.argv[2:]:
    L, R = load(p); got = []
    for f in fr:
        el, er = ears(ph(L, f), ph(R, f), f); got.append(ild(el, er))
    out.append(got)
print(' '.join('%.1f' % v for v in want), '|', ' | '.join(' '.join('%.1f' % v for v in g) for g in out))
EOF2
run "$W/spk_sl.flac" "$W/spk0.raw" --pcm --speakers 60,0,0 && run "$W/spk_sl.flac" "$W/spk1.raw" --pcm --speakers 60,100,0 && \
run "$W/spk_sl.flac" "$W/spk2.raw" --pcm --speakers 60,60,0 && {
    grep -q "^output: Virtual surround speakers: binaural with crosstalk cancellation from 5.1(side) 48000 Hz" "$W/log.txt" \
        && pass "speakers: output described" || fail "speakers: $(grep '^output' "$W/log.txt")"
    r=$("$PY" -I "$W/ears.py" "$W/spk0.raw" "$W/spk0.raw" "$W/spk1.raw" "$W/spk2.raw")
    "$PY" -I -c '
import sys
p = sys.argv[1].split("|"); want, off, full, mid = [[float(v) for v in s.split()] for s in p]
# at 100% the ears get the level difference the mix meant (within 2.5 dB) and much nearer than without cancellation
ok = all(abs(f - w) < 2.5 for f, w in zip(full, want)) and sum(abs(f - w) for f, w in zip(full, want)) < 0.5 * sum(abs(o - w) for o, w in zip(off, want))
sys.exit(0 if ok else 1)' "$r" && pass "speakers: a surround left tone reaches the ears as the binaural mix meant (dB at 700/1500/3000 Hz, meant | no cancellation | 100% | 60%: $r)" \
        || fail "speakers: ear level differences wrong ($r)"
    run "$W/spk_sl.flac" "$W/spk5.raw" --pcm --headphones 0,1,0 && cmp -s "$W/spk0.raw" "$W/spk5.raw" \
        && pass "speakers at 0%: bit-identical to the binaural mix" || fail "speakers at 0% differ from headphones"
    "$PY" -I - "$W/spk1.raw" <<'EOF3' && pass "speakers: stable, peaks held under -1 dBFS" || fail "speakers: unstable or clipping"
import sys
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read())
sys.exit(0 if a and max(abs(v) for v in a) <= 0.892 and all(v == v for v in a) else 1)
EOF3
}
run "$W/spk_fc.flac" "$W/spk3.raw" --pcm --speakers 60,0,0 && run "$W/spk_fc.flac" "$W/spk4.raw" --pcm --speakers 60,100,0 && \
    "$PY" -I - "$W/spk3.raw" "$W/spk4.raw" <<'EOF3' && pass "speakers: a centre sound is left alone (same in both speakers, same level)" || fail "speakers: the centre was changed"
import sys, math
from array import array
def load(p):
    a = array('f'); a.frombytes(open(p, 'rb').read()); return a[0::2][48000:144000], a[1::2][48000:144000]
(l0, r0), (l1, r1) = load(sys.argv[1]), load(sys.argv[2])
rms = lambda x: math.sqrt(sum(v * v for v in x) / len(x))
sys.exit(0 if max(abs(a - b) for a, b in zip(l1, r1)) < 1e-6 and abs(20 * math.log10(rms(l1) / rms(l0))) < 0.3 else 1)
EOF3
echo "Gapless (--then: one continuous sine split into two files at an odd sample)"
ff -f lavfi -i "aevalsrc=0.4*sin(2*PI*441*t)|0.3*sin(2*PI*660*t+1):s=48000:d=6" -c:a pcm_s16le "$W/gl_whole.wav"
ff -i "$W/gl_whole.wav" -af "atrim=end_sample=144077" -c:a flac "$W/gl_a.flac"
ff -i "$W/gl_whole.wav" -af "atrim=start_sample=144077,asetpts=PTS-STARTPTS" -c:a flac "$W/gl_b.flac"
ff -i "$W/gl_whole.wav" -f f32le -c:a pcm_f32le "$W/gl_ref.raw"
run "$W/gl_a.flac" "$W/g1.raw" --then "$W/gl_b.flac" && {
    grep -q "^next started: flac" "$W/log.txt" && pass "gapless: next file started" || fail "gapless: no 'next started' in $(cat "$W/log.txt")"
    # the dump must be the unsplit original, sample for sample (allowing a leading offset)
    r=$("$PY" -I -c "
import sys
from array import array
d = array('f'); d.frombytes(open(sys.argv[1], 'rb').read())
r = array('f'); r.frombytes(open(sys.argv[2], 'rb').read())
k = next((i for i in range(0, min(len(d), 20000), 2) if abs(d[i] - r[0]) < 1e-6 and abs(d[i + 1] - r[1]) < 1e-6
          and all(abs(d[i + j] - r[j]) < 1e-6 for j in range(2, 200))), None)
if k is None: print('BAD no alignment'); sys.exit()
n = min(len(r), len(d) - k)
bad = max(abs(d[k + j] - r[j]) for j in range(n))
print(('ok' if bad < 1e-6 and n == len(r) else 'BAD') + ' %d of %d samples, max diff %.2g' % (n // 2, len(r) // 2, bad))
" "$W/g1.raw" "$W/gl_ref.raw")
    case "$r" in ok*) pass "gapless pcm: bit-identical to the unsplit file (${r#ok })";; *) fail "gapless pcm: ${r#BAD }";; esac
}
# upmixed to Dolby Digital 5.1: the encoder and the upmix graph run on across the join, no dropout
run "$W/gl_a.flac" "$W/g2.spdif" --then "$W/gl_b.flac" --upmix && {
    ff -f spdif -i "$W/g2.spdif" -ac 2 -f f32le -c:a pcm_f32le "$W/g2.raw"
    r=$("$PY" -I -c "
import sys, math
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); rate = 48000; w = 480
rms = [math.sqrt(math.fsum(v * v for v in a[i * 2 * w:(i + 1) * 2 * w]) / (2 * w)) for i in range(len(a) // (2 * w))]
mid = sorted(rms)[len(rms) // 2]; core = rms[50:-50]
print(('ok' if len(rms) > 5.5 * rate / w and min(core) > 0.5 * mid else 'BAD') + ' %.2f s, quietest 10 ms window %.0f%% of median' % (len(a) / 2 / rate, 100 * min(core) / mid))
" "$W/g2.raw")
    case "$r" in ok*) pass "gapless ac3 upmix: no dropout at the join (${r#ok })";; *) fail "gapless ac3 upmix: ${r#BAD }";; esac
}
# a next file that would play differently (5.1 after stereo PCM) is not joined: playback just ends
run "$W/gl_a.flac" "$W/g3.raw" --then "$W/src.flac" && {
    grep -q "^next started" "$W/log.txt" && fail "gapless: joined a 5.1 file after stereo PCM" || pass "gapless: different output mode not joined"
}

echo "Loudness (ISO 226): upmixed, native 5.1 and plain stereo (PCM), encoded, live"
# level (dB) at given frequencies, summed over some channels of an f32le dump, seconds 2..4
cat > "$W/tone.py" <<'EOF'
import sys, math
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); ch = int(sys.argv[2]); rate = 48000
chans = [int(c) for c in sys.argv[3].split(',')]
seg = a[2 * rate * ch: 4 * rate * ch]; m = len(seg) // ch
out = []
for f in map(float, sys.argv[4:]):
    w = 2 * math.pi * f / rate; e = 0.0
    for c in chans:
        x = seg[c::ch]
        re = math.fsum(x[i] * math.cos(w * i) for i in range(m)); im = math.fsum(x[i] * math.sin(w * i) for i in range(m))
        e += (re * re + im * im) / (m * m)
    out.append('%.2f' % (10 * math.log10(e) if e > 0 else -150))
print(' '.join(out))
EOF
# listening 50 dB, reference 83 (+15.0 at 31.5 Hz, +8.9 at 125 Hz, 0 at 1 kHz, -1.3 at 4 kHz, +2.3 at 10 kHz)
LF="31.5 125 1000 4000 10000"
LT="0.05*sin(2*PI*31.5*t)+0.05*sin(2*PI*125*t)+0.05*sin(2*PI*1000*t)+0.05*sin(2*PI*4000*t)+0.05*sin(2*PI*10000*t)"
ff -f lavfi -i "aevalsrc=$LT|$LT:s=48000:d=6" -t 6 -c:a flac "$W/tn2.flac"
ff -f lavfi -i "aevalsrc=$LT|$LT|$LT|$LT|$LT|$LT:s=48000:d=6:c=5.1(side)" -t 6 -c:a flac "$W/tn6.flac"
loudcheck() { # name base-levels levels lo,hi per frequency (dB change from no loudness)
    local r; r=$("$PY" -c '
import sys
b = [float(v) for v in sys.argv[1].split()]; x = [float(v) for v in sys.argv[2].split()]
d = [xi - bi for xi, bi in zip(x, b)]
ok = all(lo <= di <= hi for di, (lo, hi) in zip(d, [tuple(map(float, r.split(","))) for r in sys.argv[3:]]))
print(("ok " if ok else "BAD ") + "31.5 Hz %+.1f, 125 Hz %+.1f, 1 kHz %+.1f, 4 kHz %+.1f, 10 kHz %+.1f dB" % tuple(d))' "$2" "$3" $4)
    case "$r" in ok*) pass "$1: ${r#ok }";; *) fail "$1: ${r#BAD }";; esac
}
loud_set() { # label source dump-args channel-count channels extra-args
    local base l
    run "$2" "$W/q0.raw" $3 ${6:-} && base=$("$PY" -I "$W/tone.py" "$W/q0.raw" $4 $5 $LF) || return
    run "$2" "$W/ql.raw" $3 ${6:-} --loudness listen=50,ref=83 && l=$("$PY" -I "$W/tone.py" "$W/ql.raw" $4 $5 $LF)
    [ -n "${l:-}" ] && loudcheck "$1 listening 50 dB" "$base" "$l" "14.2,15.8 8.2,9.6 -0.5,0.5 -1.9,-0.7 1.6,3.0"
}
# upmixed stereo (fronts FL FR FC; LFE off so the bass stays in the fronts)
loud_set "upmix" "$W/tn2.flac" "--mc-pcm --upmix" 6 0,1,2 "--upmix-set lfe=-40"
# native 5.1, multichannel PCM (every main channel)
loud_set "native 5.1" "$W/tn6.flac" "--mc-pcm" 6 0,1,2,4,5
# stereo PCM with the upmix off
loud_set "stereo" "$W/tn2.flac" "--pcm --no-upmix" 2 0,1
grep -q "^output: PCM 2 ch" "$W/log.txt" && pass "loudness stereo: still stereo PCM" || fail "loudness stereo: $(grep '^output' "$W/log.txt")"
# the other sliders (stereo PCM)
run "$W/tn2.flac" "$W/s0.raw" --pcm --no-upmix && s0=$("$PY" -I "$W/tone.py" "$W/s0.raw" 2 0,1 $LF)
run "$W/tn2.flac" "$W/sh.raw" --pcm --no-upmix --loudness listen=50,ref=83,keep=0 && sh=$("$PY" -I "$W/tone.py" "$W/sh.raw" 2 0,1 $LF)
run "$W/tn2.flac" "$W/ss.raw" --pcm --no-upmix --loudness listen=50,ref=83,strength=50 && ss=$("$PY" -I "$W/tone.py" "$W/ss.raw" 2 0,1 $LF)
run "$W/tn2.flac" "$W/sl.raw" --pcm --no-upmix --loudness listen=50,ref=83,limit=6 && sl=$("$PY" -I "$W/tone.py" "$W/sl.raw" 2 0,1 $LF)
[ -n "${s0:-}" ] && {
    [ -n "${sh:-}" ] && loudcheck "keep level off (headroom: everything down by the largest boost)" "$s0" "$sh" "-1.0,0.5 -7.0,-5.4 -15.8,-14.2 -17.2,-15.9 -13.6,-12.2"
    [ -n "${ss:-}" ] && loudcheck "strength 50%: half the correction" "$s0" "$ss" "6.7,8.3 3.7,5.1 -0.5,0.5 -1.2,-0.1 0.6,1.7"
    [ -n "${sl:-}" ] && loudcheck "max boost/cut 6 dB" "$s0" "$sl" "5.2,6.8 5.2,6.8 -0.5,0.5 -1.9,-0.7 1.6,3.0"
}
# between the 29 table frequencies too: the fit follows the standard's curve there (a cascade fitted
# at the band centres only, Q 4.32, dipped up to 2.8 dB between them; this caught that)
BF="35.5 56 89 141 2250 4470"
BT="0.04*sin(2*PI*35.5*t)+0.04*sin(2*PI*56*t)+0.04*sin(2*PI*89*t)+0.04*sin(2*PI*141*t)+0.04*sin(2*PI*2250*t)+0.04*sin(2*PI*4470*t)"
ff -f lavfi -i "aevalsrc=$BT|$BT:s=48000:d=6" -t 6 -c:a flac "$W/between.flac"
run "$W/between.flac" "$W/b0.raw" --pcm --no-upmix && b0=$("$PY" -I "$W/tone.py" "$W/b0.raw" 2 0,1 $BF)
run "$W/between.flac" "$W/bl.raw" --pcm --no-upmix --loudness listen=50,ref=83 && bl=$("$PY" -I "$W/tone.py" "$W/bl.raw" 2 0,1 $BF)
[ -n "${b0:-}" ] && [ -n "${bl:-}" ] && {
    r=$("$PY" -c '
import sys
b = [float(v) for v in sys.argv[1].split()]; x = [float(v) for v in sys.argv[2].split()]
want = [14.74, 12.96, 10.68, 8.26, -1.06, -1.18]   # the standard, interpolated (dB over log f)
d = [xi - bi for xi, bi in zip(x, b)]
worst = max(abs(di - w) for di, w in zip(d, want))
print(("ok " if worst <= 0.6 else "BAD ") + ", ".join("%s Hz %+.1f" % (f, di) for f, di in zip(sys.argv[3].split(), d)) + " (worst %.2f dB off the curve)" % worst)' "$b0" "$bl" "$BF")
    case "$r" in ok*) pass "between the bands, listening 50 dB: ${r#ok }";; *) fail "between the bands: ${r#BAD }";; esac
}
# off, or listening = reference (nothing to correct): bit-identical; on: no samples lost or added, channels in place
run "$W/src.flac" "$W/tf0.raw" --mc-pcm && run "$W/src.flac" "$W/tf1.raw" --mc-pcm --loudness on=0,listen=40 && {
    cmp -s "$W/tf0.raw" "$W/tf1.raw" && pass "loudness off: bit-identical" || fail "loudness off: output differs"
}
run "$W/src.flac" "$W/tf3.raw" --mc-pcm --loudness listen=83,ref=83 && {
    cmp -s "$W/tf0.raw" "$W/tf3.raw" && pass "listening = reference: bit-identical (nothing to correct)" || fail "listening = reference: output differs"
}
run "$W/src.flac" "$W/tf2.raw" --mc-pcm --loudness listen=45 && {
    [ "$(wc -c < "$W/tf2.raw")" = "$(wc -c < "$W/tf0.raw")" ] && pass "loudness: no samples lost or added ($(wc -c < "$W/tf2.raw") bytes)" \
        || fail "loudness: $(wc -c < "$W/tf2.raw") bytes, want $(wc -c < "$W/tf0.raw")"
    ff -f f32le -ar 48000 -ch_layout "5.1(side)" -i "$W/tf2.raw" -c:a pcm_s16le "$W/tf2.wav"
    f=$("$PY" -I "$W/freqs.py" "$W/tf2.wav")
    [ "$f" = "$SRC_FREQS" ] && pass "loudness native 5.1: channel mapping ($f)" || fail "loudness native 5.1: channels '$f' != source '$SRC_FREQS'"
}
# the filter adds no latency of its own: an impulse stays within a few samples of where it was
run "$W/up_imp.flac" "$W/ti.raw" --pcm --no-upmix --loudness listen=40 && {
    k=$("$PY" -I -c "
import sys
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); x = a[0::2]
print(max(range(len(x)), key=lambda i: abs(x[i])))" "$W/ti.raw")
    [ "$k" -ge 47990 ] && [ "$k" -le 48010 ] && pass "loudness latency: impulse at $k (no delay)" || fail "loudness latency: impulse at $k, want ~48000"
}
# keep level: a loud bass tone that the boost would push past full scale goes through the limiter:
# never above -1 dBFS (0.891), and a level change rather than clipping (the old tanh soft clip put
# the 3rd harmonic at -10 dB here). Tone bursts: the onset is caught too, and the gain comes back.
ff -f lavfi -i "aevalsrc=0.9*sin(2*PI*40*t)|0.9*sin(2*PI*40*t):s=48000:d=6" -t 6 -c:a flac "$W/lb.flac"
ff -f lavfi -i "aevalsrc=if(lt(mod(t\,2)\,1)\,0.9\,0.02)*sin(2*PI*40*t)|if(lt(mod(t\,2)\,1)\,0.9\,0.02)*sin(2*PI*40*t):s=48000:d=6" -t 6 -c:a flac "$W/lc.flac"
run "$W/lb.flac" "$W/lb.raw" --pcm --no-upmix --loudness listen=30,ref=83 && run "$W/lc.flac" "$W/lc.raw" --pcm --no-upmix --loudness listen=30,ref=83 && {
    r=$("$PY" -I -c "
import sys, math
from array import array
def ld(p):
    a = array('f'); a.frombytes(open(p, 'rb').read()); return a[0::2]
x = ld(sys.argv[1]); y = ld(sys.argv[2])
pk = max(abs(v) for v in x); pk2 = max(abs(v) for v in y)
seg = x[96000:144000]; m = len(seg)
def lev(f):
    w = 2 * math.pi * f / 48000
    re = math.fsum(seg[i] * math.cos(w * i) for i in range(m)); im = math.fsum(seg[i] * math.sin(w * i) for i in range(m))
    return 10 * math.log10((re * re + im * im) / (m * m) + 1e-30)
h = max(lev(80), lev(120), lev(200)) - lev(40)
# quiet part of the bursts, one second after a loud one ended: back to the full +15 dB boost
q = max(abs(v) for v in y[int(1.6 * 48000):int(1.9 * 48000)])
ok = pk <= 0.892 and pk > 0.85 and pk2 <= 0.892 and h < -45 and q > 0.02 * 4.5
print(('ok ' if ok else 'BAD ') + 'peak %.4f, bursts %.4f, harmonics %.1f dB, quiet part after a burst %.3f (0.02 in)' % (pk, pk2, h, q))" "$W/lb.raw" "$W/lc.raw")
    case "$r" in ok*) pass "keep level: limited, ${r#ok }";; *) fail "keep level: ${r#BAD }";; esac
}
SIX="$W/src.flac"; SIXARGS="--mc-pcm"; STARGS="--pcm --no-upmix"
echo "From the ISO 226 Loudness APO: treble above 12.5 kHz, follow volume, Vinyl feel"
# level (dB) at the given frequencies, one channel of an n-channel f32 dump, seconds 2..4
cat > "$W/lev.py" <<'PYX'
import sys, math
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); ch = int(sys.argv[2]); c = int(sys.argv[3]); rate = 48000
x = a[c::ch][2 * rate:4 * rate]; m = len(x)
out = []
for f in map(float, sys.argv[4:]):
    w = 2 * math.pi * f / rate
    re = math.fsum(x[i] * math.cos(w * i) for i in range(m)); im = math.fsum(x[i] * math.sin(w * i) for i in range(m))
    out.append('%.2f' % (10 * math.log10((re * re + im * im) / (m * m) + 1e-30)))
print(' '.join(out))
PYX
# dB change per frequency against a base, each within lo,hi
within() { # name base levels lo,hi ...
    local r; r=$("$PY" -I -c '
import sys
b = [float(v) for v in sys.argv[1].split()]; x = [float(v) for v in sys.argv[2].split()]
d = [xi - bi for xi, bi in zip(x, b)]
rng = [tuple(map(float, r.split(","))) for r in sys.argv[3:]]
ok = all(lo <= di <= hi for di, (lo, hi) in zip(d, rng))
print(("ok " if ok else "BAD ") + ", ".join("%+.2f" % v for v in d))' "$2" "$3" "${@:4}")
    case "$r" in ok*) pass "$1: ${r#ok } dB";; *) fail "$1: ${r#BAD } dB";; esac
}
TF="10000 12500 16000 19000"
ff -f lavfi -i "aevalsrc=0.05*sin(2*PI*10000*t)+0.05*sin(2*PI*12500*t)+0.05*sin(2*PI*16000*t)+0.05*sin(2*PI*19000*t):s=48000:d=6:c=stereo" -t 6 -c:a flac "$W/tt.flac"
run "$W/tt.flac" "$W/tt0.raw" $STARGS && t0=$("$PY" -I "$W/lev.py" "$W/tt0.raw" 2 0 $TF)
for m in 0 1 2; do
    run "$W/tt.flac" "$W/tt$m.raw" $STARGS --loudness listen=50,ref=83,keep=1,treble=$m && eval "t$((m + 1))=\$(\"\$PY\" -I \"\$W/lev.py\" \"\$W/tt$m.raw\" 2 0 \$TF)"
done
# listening 50 / reference 83: 10 kHz +2.4, 12.5 kHz +5.3; above: fade ~+0.9 at 16 kHz, hold ~+5.2 flat, slope +8.5 at 16 kHz, ~+10.7 at 19 kHz
[ -n "${t0:-}" ] && {
    within "treble above 12.5 kHz, fade to flat" "$t0" "$t1" 1.9,2.9 4.8,5.8 0.2,1.6 -0.3,0.6
    within "treble above 12.5 kHz, hold (no dip)" "$t0" "$t2" 1.9,2.9 4.8,5.8 4.7,5.7 4.7,5.8
    within "treble above 12.5 kHz, continue the slope (capped)" "$t0" "$t3" 1.9,2.9 4.8,5.8 7.9,9.1 9.9,11.5
}
# follow volume: listening 70 at full volume, the volume at -20 dB = listening 50, exactly; and it's ignored when off
run "$W/tt.flac" "$W/fv1.raw" $STARGS --loudness listen=50,ref=83 && run "$W/tt.flac" "$W/fv2.raw" $STARGS --loudness listen=70,ref=83,follow=1,vol=-20 \
  && run "$W/tt.flac" "$W/fv3.raw" $STARGS --loudness listen=50,ref=83,follow=0,vol=-20 && {
    cmp -s "$W/fv1.raw" "$W/fv2.raw" && pass "follow volume: listening 70 at -20 dB is listening 50 (bit-identical)" || fail "follow volume: output differs from listening 50"
    cmp -s "$W/fv1.raw" "$W/fv3.raw" && pass "follow volume off: the volume is ignored" || fail "follow volume off: the volume changed the output"
}
# vinyl tone: +1 dB at 200 Hz per 100 %, the top-end cut -2.5 dB only at 300 % (-0.8 at 100 %), mids untouched at 1 kHz
VF="200 1000 15000"
ff -f lavfi -i "aevalsrc=0.1*sin(2*PI*200*t)+0.1*sin(2*PI*1000*t)+0.1*sin(2*PI*15000*t):s=48000:d=6:c=stereo" -t 6 -c:a flac "$W/vt.flac"
run "$W/vt.flac" "$W/vt0.raw" $STARGS && v0=$("$PY" -I "$W/lev.py" "$W/vt0.raw" 2 0 $VF)
run "$W/vt.flac" "$W/vt1.raw" $STARGS --loudness on=0,vinyl=1,vamount=100,vmono=0,vwarmth=0 && v1=$("$PY" -I "$W/lev.py" "$W/vt1.raw" 2 0 $VF)
run "$W/vt.flac" "$W/vt3.raw" $STARGS --loudness on=0,vinyl=1,vamount=300,vmono=0,vwarmth=0 && v3=$("$PY" -I "$W/lev.py" "$W/vt3.raw" 2 0 $VF)
[ -n "${v0:-}" ] && {
    [ -n "${v1:-}" ] && within "vinyl amount 100 %: 200 Hz, 1 kHz, 15 kHz" "$v0" "$v1" 0.75,1.25 -0.25,0.15 -1.0,-0.55
    [ -n "${v3:-}" ] && within "vinyl amount 300 %: 200 Hz, 1 kHz, 15 kHz" "$v0" "$v3" 2.7,3.3 -0.6,0.3 -2.6,-2.0
}
# mono bass: a pure side signal at 60 Hz (L = -R) goes, a mono one (L = R) stays
ff -f lavfi -i "aevalsrc=0.3*sin(2*PI*60*t)|-0.3*sin(2*PI*60*t):s=48000:d=6" -t 6 -c:a flac "$W/vs.flac"
ff -f lavfi -i "aevalsrc=0.3*sin(2*PI*60*t)|0.3*sin(2*PI*60*t):s=48000:d=6" -t 6 -c:a flac "$W/vm.flac"
run "$W/vs.flac" "$W/vs0.raw" $STARGS && run "$W/vs.flac" "$W/vs1.raw" $STARGS --loudness on=0,vinyl=1,vmono=150,vwarmth=0 \
  && run "$W/vm.flac" "$W/vm0.raw" $STARGS && run "$W/vm.flac" "$W/vm1.raw" $STARGS --loudness on=0,vinyl=1,vmono=150,vwarmth=0 && {
    within "vinyl mono bass below 150 Hz: side at 60 Hz (removed), mono at 60 Hz (kept)" \
        "$("$PY" -I "$W/lev.py" "$W/vs0.raw" 2 0 60) $("$PY" -I "$W/lev.py" "$W/vm0.raw" 2 0 60)" \
        "$("$PY" -I "$W/lev.py" "$W/vs1.raw" 2 0 60) $("$PY" -I "$W/lev.py" "$W/vm1.raw" 2 0 60)" -99,-20 -0.6,0.7
}
# warmth 100 %: 2nd harmonic of a loud tone at about -27 dB
ff -f lavfi -i "aevalsrc=0.9*sin(2*PI*1000*t):s=48000:d=6:c=stereo" -t 6 -c:a flac "$W/vw.flac"
run "$W/vw.flac" "$W/vw.raw" $STARGS --loudness on=0,vinyl=1,vamount=0,vmono=0,vwarmth=100 && {
    r=$("$PY" -I "$W/lev.py" "$W/vw.raw" 2 0 1000 2000)
    within "vinyl warmth 100 %: 2nd harmonic against the tone" "${r% *}" "${r#* }" -29,-25
}
# surface noise: none on silence (bit-exact zeros), about -52 dBFS on a whisper of a tone, different in each channel
ff -f lavfi -i "anullsrc=r=48000:cl=stereo" -t 6 -c:a flac "$W/vz.flac"
ff -f lavfi -i "aevalsrc=0.001*sin(2*PI*1000*t):s=48000:d=6:c=stereo" -t 6 -c:a flac "$W/vq.flac"
run "$W/vz.flac" "$W/vz.raw" $STARGS --loudness on=0,vinyl=1,vnoise=100 && run "$W/vq.flac" "$W/vq.raw" $STARGS --loudness on=0,vinyl=1,vamount=0,vmono=0,vwarmth=0,vnoise=100 && {
    r=$("$PY" -I -c "
import sys, math
from array import array
z = array('f'); z.frombytes(open(sys.argv[1], 'rb').read())
q = array('f'); q.frombytes(open(sys.argv[2], 'rb').read())
L = q[0::2][48000:]; R = q[1::2][48000:]
rms = 10 * math.log10(sum(v * v for v in L) / len(L))
diff = sum(abs(a - b) for a, b in zip(L, R)) / len(L)
ok = max(abs(v) for v in z) == 0 and -58 <= rms <= -46 and diff > 1e-4
print(('ok ' if ok else 'BAD ') + 'silence peak %g, whisper + noise %.1f dBFS RMS (the tone alone -63), L/R differ by %.1e' % (max(abs(v) for v in z), rms, diff))" "$W/vz.raw" "$W/vq.raw")
    case "$r" in ok*) pass "vinyl surface noise: ${r#ok }";; *) fail "vinyl surface noise: ${r#BAD }";; esac
}
# wow and flutter: a 1 kHz tone wanders by about 0.28 %, nothing lost or added
ff -f lavfi -i "aevalsrc=0.5*sin(2*PI*1000*t):s=48000:d=8:c=stereo" -t 8 -c:a flac "$W/vf.flac"
run "$W/vf.flac" "$W/vf0.raw" $STARGS && run "$W/vf.flac" "$W/vf.raw" $STARGS --loudness on=0,vinyl=1,vamount=0,vmono=0,vwarmth=0,vwow=100 && {
    r=$("$PY" -I -c "
import sys
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); x = a[0::2]
zs = [i - x[i] / (x[i] - x[i - 1]) for i in range(48000, len(x)) if x[i - 1] < 0 <= x[i]]
fr = [48000 / (b - a) for a, b in zip(zs, zs[1:])]
dev = 100 * max(max(fr) - 1000, 1000 - min(fr)) / 1000
n0 = len(open(sys.argv[2], 'rb').read()); n1 = len(open(sys.argv[1], 'rb').read())
ok = 0.18 <= dev <= 0.4 and n0 == n1
print(('ok ' if ok else 'BAD ') + '%.1f - %.1f Hz (%.2f %% peak), %d bytes (want %d)' % (min(fr), max(fr), dev, n1, n0))" "$W/vf.raw" "$W/vf0.raw")
    case "$r" in ok*) pass "vinyl wow and flutter: ${r#ok }";; *) fail "vinyl wow and flutter: ${r#BAD }";; esac
}
# 5.1: the LFE is left alone (no wow), the other channels are changed
run "$SIX" "$W/v6a.raw" $SIXARGS --loudness on=0 && run "$SIX" "$W/v6b.raw" $SIXARGS --loudness on=0,vinyl=1,vamount=300,vwarmth=100 && {
    r=$("$PY" -I -c "
import sys
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); b = array('f'); b.frombytes(open(sys.argv[2], 'rb').read())
same = [a[c::6] == b[c::6] for c in range(6)]
print(('ok ' if same == [False, False, False, True, False, False] else 'BAD ') + 'unchanged channels: %s' % [c for c in range(6) if same[c]])" "$W/v6a.raw" "$W/v6b.raw")
    case "$r" in ok*) pass "vinyl 5.1: LFE untouched, ${r#ok }";; *) fail "vinyl 5.1: ${r#BAD }";; esac
}
# encoded paths take it too (5.1 transcode: planar float for AC3, packed s32 for DTS)
run "$W/eac3.mkv" "$W/te1.spdif" --no-upmix --loudness listen=45 && { check_stream "loudness ac3" "$W/te1.spdif" "ac3" "5.1(side)" 6144; check_channels "loudness ac3" "$W/te1.spdif"; }
run "$W/eac3.mkv" "$W/te2.spdif" --dts --no-upmix --loudness listen=45 && { check_stream "loudness dts" "$W/te2.spdif" "dts" "5.1(side)" 2048; check_channels "loudness dts" "$W/te2.spdif"; }
# switched on and off while it plays (every 2 ms of wall clock: many times through a dump):
# no click, nothing lost or added
ff -f lavfi -i "aevalsrc=0.25*sin(2*PI*1000*t)|0.25*sin(2*PI*1000*t):s=48000:d=60" -t 60 -c:a flac "$W/tg.flac"
run "$W/tg.flac" "$W/tg.raw" --pcm --no-upmix --loudness listen=20,ref=83 --loud-toggle-ms 2 && {
    r=$("$PY" -I -c "
import sys
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); x = a[0::2]
step = max(abs(x[i] - x[i - 1]) for i in range(1000, len(x)))
print(('ok ' if len(x) == 2880000 and step < 0.05 else 'BAD ') + '%d frames, largest step %.4f (the sine alone: 0.033)' % (len(x), step))" "$W/tg.raw")
    case "$r" in ok*) pass "loudness toggled live $(grep -o '[0-9]* *$' <<< "$(grep '^loudness toggles' "$W/log.txt")")x: ${r#ok }";; *) fail "loudness toggled live: ${r#BAD }";; esac
}
# passthrough can't be changed: still the source's own packets
run "$W/ac3.mkv" "$W/te3.spdif" --no-upmix --loudness listen=45 && check_passthrough "loudness ac3 pass (untouched)" "$W/te3.spdif" "$W/ac3.mkv" ac3

echo "Pre-gain (headroom): decoded audio turned down before everything"
run "$W/vt.flac" "$W/pg0.raw" $STARGS --pregain 0 && cmp -s "$W/vt0.raw" "$W/pg0.raw" \
  && pass "pre-gain 0 dB: bit-identical to none" || fail "pre-gain 0 dB changed the output"
run "$W/vt.flac" "$W/pg6.raw" $STARGS --pregain -6 && [ -n "${v0:-}" ] \
  && within "pre-gain -6 dB, stereo PCM: 200 Hz, 1 kHz, 15 kHz" "$v0" "$("$PY" -I "$W/lev.py" "$W/pg6.raw" 2 0 $VF)" -6.05,-5.95 -6.05,-5.95 -6.05,-5.95
run "$W/vt.flac" "$W/pgu0.raw" --mc-pcm --upmix && run "$W/vt.flac" "$W/pgu6.raw" --mc-pcm --upmix --pregain -6 \
  && within "pre-gain -6 dB, before the upmix: front left 200 Hz, 1 kHz" "$("$PY" -I "$W/lev.py" "$W/pgu0.raw" 6 0 200 1000)" \
       "$("$PY" -I "$W/lev.py" "$W/pgu6.raw" 6 0 200 1000)" -6.1,-5.9 -6.1,-5.9
run "$SIX" "$W/pgm0.raw" --mc-pcm --no-upmix && run "$SIX" "$W/pgm6.raw" --mc-pcm --no-upmix --pregain -6 \
  && within "pre-gain -6 dB, native 5.1 PCM: FL 300 Hz, SR 1300 Hz" "$("$PY" -I "$W/lev.py" "$W/pgm0.raw" 6 0 300) $("$PY" -I "$W/lev.py" "$W/pgm0.raw" 6 5 1300)" \
       "$("$PY" -I "$W/lev.py" "$W/pgm6.raw" 6 0 300) $("$PY" -I "$W/lev.py" "$W/pgm6.raw" 6 5 1300)" -6.05,-5.95 -6.05,-5.95
for c in ac3 dts; do   # the encoders' formats: AC3 float planar, DTS s32
    a=""; [ $c = dts ] && a="--dts"
    run "$W/src.flac" "$W/pg$c.spdif" $a --no-passthrough && run "$W/src.flac" "$W/pg${c}6.spdif" $a --no-passthrough --pregain -6 && {
        ff -f spdif -i "$W/pg$c.spdif" -ac 6 -f f32le "$W/pg$c.raw"; ff -f spdif -i "$W/pg${c}6.spdif" -ac 6 -f f32le "$W/pg${c}6.raw"
        within "pre-gain -6 dB, $c transcode: FL 300 Hz" "$("$PY" -I "$W/lev.py" "$W/pg$c.raw" 6 0 300)" "$("$PY" -I "$W/lev.py" "$W/pg${c}6.raw" 6 0 300)" -6.2,-5.8
    }
done
run "$W/ac3.mkv" "$W/pgp.spdif" --no-upmix --pregain -6 && check_passthrough "pre-gain: ac3 passthrough untouched" "$W/pgp.spdif" "$W/ac3.mkv" ac3

echo "Follow volume: the player turns down what the system's volume can't reach"
run "$W/vt.flac" "$W/vo0.raw" $STARGS --volume -20 && cmp -s "$W/vt0.raw" "$W/vo0.raw" \
  && pass "volume -20 dB, shared PCM: untouched (the system does it)" || fail "volume -20 dB changed shared PCM"
run "$SIX" "$W/vom0.raw" --mc-pcm --no-upmix --volume 0 && cmp -s "$W/pgm0.raw" "$W/vom0.raw" \
  && pass "volume 0 dB, exclusive PCM: bit-identical" || fail "volume 0 dB changed exclusive PCM"
run "$SIX" "$W/vomh.raw" --mc-pcm --no-upmix --volume -20 --volume-hw && cmp -s "$W/pgm0.raw" "$W/vomh.raw" \
  && pass "volume -20 dB, exclusive PCM with a hardware volume: untouched" || fail "hardware volume applied twice"
run "$SIX" "$W/vom.raw" --mc-pcm --no-upmix --volume -20 \
  && within "volume -20 dB, exclusive 5.1 PCM: FL 300 Hz, SR 1300 Hz" "$("$PY" -I "$W/lev.py" "$W/pgm0.raw" 6 0 300) $("$PY" -I "$W/lev.py" "$W/pgm0.raw" 6 5 1300)" \
       "$("$PY" -I "$W/lev.py" "$W/vom.raw" 6 0 300) $("$PY" -I "$W/lev.py" "$W/vom.raw" 6 5 1300)" -20.05,-19.95 -20.05,-19.95
# starts at the followed volume (no burst at full level), and -96 is silence
run "$SIX" "$W/vos.raw" --mc-pcm --no-upmix --volume -96 && "$PY" -I -c "import sys,array; d=array.array('I',open(sys.argv[1],'rb').read()); sys.exit(not d or any(x & 0x7fffffff for x in d))" "$W/vos.raw" \
  && pass "volume -96 dB (muted): silent from the first sample" || fail "muted: not silent"
for c in ac3 dts; do
    a=""; [ $c = dts ] && a="--dts"
    run "$W/src.flac" "$W/vo$c.spdif" $a --no-passthrough --volume -20 && {
        ff -f spdif -i "$W/vo$c.spdif" -ac 6 -f f32le "$W/vo$c.raw"
        within "volume -20 dB, $c transcode: FL 300 Hz" "$("$PY" -I "$W/lev.py" "$W/pg$c.raw" 6 0 300)" "$("$PY" -I "$W/lev.py" "$W/vo$c.raw" 6 0 300)" -20.3,-19.7
    }
done
run "$W/ac3.mkv" "$W/vop.spdif" --no-upmix --volume -20 && check_passthrough "volume: ac3 passthrough untouched" "$W/vop.spdif" "$W/ac3.mkv" ac3

echo "Vocal enhancement"
VT=""; for f in 60 1000 3000 12000; do VT="$VT${VT:+ }$f"; done
vsum() { echo "0.04*sin(2*PI*60*t)+0.04*sin(2*PI*1000*t)+0.04*sin(2*PI*3000*t)+0.04*sin(2*PI*12000*t)"; }
ff -f lavfi -i "aevalsrc=$(vsum)|$(vsum):s=48000:d=5" -t 5 -c:a flac "$W/ve_mid.flac"
ff -f lavfi -i "aevalsrc=$(vsum)|0:s=48000:d=5" -t 5 -c:a flac "$W/ve_left.flac"
ff -f lavfi -i "aevalsrc=$(vsum)|-1*($(vsum)):s=48000:d=5" -t 5 -c:a flac "$W/ve_side.flac"
# 5.1: a film (voice in the centre, music bed in the fronts and rears), and two music mixes: the singer between the fronts with
# nothing in the centre (1.9.1 did nothing there), and in all three
VB="0.02*sin(2*PI*1300*t)+0.02*sin(2*PI*2200*t)"; VO51=":s=48000:d=5:c=5.1(side)"
ff -f lavfi -i "aevalsrc=$VB|$VB|$(vsum)|0.04*sin(2*PI*60*t)|$VB|$VB$VO51" -t 5 -c:a flac "$W/ve_51.flac"
ff -f lavfi -i "aevalsrc=$(vsum)|$(vsum)|0|0.04*sin(2*PI*60*t)|$VB|$VB$VO51" -t 5 -c:a flac "$W/ve_51f.flac"
ff -f lavfi -i "aevalsrc=$(vsum)|$(vsum)|0.5*($(vsum))|0.04*sin(2*PI*60*t)|$VB|$VB$VO51" -t 5 -c:a flac "$W/ve_51b.flac"
ff -f lavfi -i "aevalsrc=0.9*sin(2*PI*3000*t)|0.9*sin(2*PI*3000*t):s=48000:d=5" -t 5 -c:a flac "$W/ve_loud.flac"
vl() { "$PY" -I "$W/lev.py" "$1" $2 $3 $VT; }
VP="--pcm --no-upmix"
run "$W/ve_mid.flac" "$W/ve0.raw" $VP && run "$W/ve_mid.flac" "$W/veo.raw" $VP --vocal 0 && { cmp -s "$W/ve0.raw" "$W/veo.raw" && pass "vocal 0%: bit-identical" || fail "vocal 0% changed the sound"; }
run "$W/ve_mid.flac" "$W/ve1.raw" $VP --vocal 100 && within "vocal 100%, voice in the middle (60 Hz, 1, 3, 12 kHz)" "$(vl "$W/ve0.raw" 2 0)" "$(vl "$W/ve1.raw" 2 0)" 0,1.5 7.5,10 6.5,9 0,3
run "$W/ve_mid.flac" "$W/ve5.raw" $VP --vocal 50 && within "vocal 50%: half the dB" "$(vl "$W/ve0.raw" 2 0)" "$(vl "$W/ve5.raw" 2 0)" 0,1 3.6,5 3,4.6 0,1.7
run "$W/ve_mid.flac" "$W/ve2.raw" $VP --vocal 200 && within "vocal 200%: twice the dB of 100% (the limiter takes up to 2 dB off the whole)" "$(vl "$W/ve0.raw" 2 0)" "$(vl "$W/ve2.raw" 2 0)" -2,3 15,20 13,18 -2,6
run "$W/ve_mid.flac" "$W/ve3.raw" $VP --vocal 300 && { cmp -s "$W/ve2.raw" "$W/ve3.raw" && pass "vocal 300% is held to 200%" || fail "vocal 300% differs from 200%"; }
run "$W/ve_side.flac" "$W/vs0.raw" $VP && run "$W/ve_side.flac" "$W/vs1.raw" $VP --vocal 100 && within "vocal 100%, out of phase: untouched" "$(vl "$W/vs0.raw" 2 0)" "$(vl "$W/vs1.raw" 2 0)" -0.05,0.05 -0.05,0.05 -0.05,0.05 -0.05,0.05
run "$W/ve_left.flac" "$W/vle.raw" $VP --vocal 100 && run "$W/ve_left.flac" "$W/vl0.raw" $VP && {
    within "vocal 100%, all on the left: stays as it is" "$(vl "$W/vl0.raw" 2 0)" "$(vl "$W/vle.raw" 2 0)" -0.1,0.1 -0.1,0.1 -0.1,0.1 -0.1,0.1
    r=$(vl "$W/vle.raw" 2 1); "$PY" -I -c "import sys; sys.exit(max(map(float, sys.argv[1].split())) > -90)" "$r" && pass "vocal: nothing smeared to the right" || fail "vocal: left leaks to the right: $r"
}
for m in --mc-pcm "--dts --no-passthrough" "--no-passthrough"; do
    run "$W/ve_51.flac" "$W/v60.raw" $m --no-upmix && run "$W/ve_51.flac" "$W/v61.raw" $m --no-upmix --vocal 100 && {
        if [ "$m" != --mc-pcm ]; then for i in 0 1; do ff -f spdif -i "$W/v6$i.raw" -ac 6 -f f32le "$W/v6x.raw"; mv "$W/v6x.raw" "$W/v6$i.raw"; done; fi
        within "vocal 100%, 5.1 $m: centre" "$(vl "$W/v60.raw" 6 2)" "$(vl "$W/v61.raw" 6 2)" -0.2,1.5 7.5,10 6.5,9 -0.2,3
        for c in 0 4; do within "vocal 100%, 5.1 $m: channel $c ducked under the voice" "$("$PY" -I "$W/lev.py" "$W/v60.raw" 6 $c 1300 2200)" \
            "$("$PY" -I "$W/lev.py" "$W/v61.raw" 6 $c 1300 2200)" -14.5,-9 -14.5,-9; done
    }
done
# the ducking switched off: the same lift, the rest left as it is
run "$W/ve_51.flac" "$W/v60.raw" --mc-pcm --no-upmix && run "$W/ve_51.flac" "$W/v62.raw" --mc-pcm --no-upmix --vocal 100 --vocal-no-duck && {
    within "vocal 100%, no duck: centre lifted as with it" "$(vl "$W/v60.raw" 6 2)" "$(vl "$W/v62.raw" 6 2)" -0.2,1.5 7.5,10 6.5,9 -0.2,3
    for c in 0 4; do within "vocal 100%, no duck: channel $c left as it is" "$("$PY" -I "$W/lev.py" "$W/v60.raw" 6 $c 1300 2200)" \
        "$("$PY" -I "$W/lev.py" "$W/v62.raw" 6 $c 1300 2200)" -0.3,0.3 -0.3,0.3; done
}
for f in f b; do
    run "$W/ve_51$f.flac" "$W/v70.raw" --mc-pcm --no-upmix && run "$W/ve_51$f.flac" "$W/v71.raw" --mc-pcm --no-upmix --vocal 100 && {
        grep -q "vocal: voice in the middle of the fronts" "$W/log.txt" && pass "vocal, 5.1 music ($f): found in the fronts" || fail "vocal, 5.1 music ($f): $(grep vocal: "$W/log.txt")"
        for c in 0 1; do within "vocal 100%, 5.1 music with the singer in the fronts ($f): channel $c" "$(vl "$W/v70.raw" 6 $c)" "$(vl "$W/v71.raw" 6 $c)" -0.2,1.5 7.5,10 6.5,9 -0.2,3; done
        within "vocal 100%, 5.1 music ($f): rears ducked" "$("$PY" -I "$W/lev.py" "$W/v70.raw" 6 4 1300 2200)" "$("$PY" -I "$W/lev.py" "$W/v71.raw" 6 4 1300 2200)" -14.5,-9 -14.5,-9
    }
done
# what 1.9.0 missed: a loud master, where a limited boost alone did next to nothing. Voice (1 and 3 kHz, middle) against
# other sounds at the sides (1.4 and 2.4 kHz, out of phase), clipping-loud
LV="0.3*sin(2*PI*1000*t)+0.2*sin(2*PI*3000*t)+0.2*sin(2*PI*70*t)"; LS="0.15*sin(2*PI*1400*t)+0.15*sin(2*PI*2400*t)"
ff -f lavfi -i "aevalsrc=$LV+$LS|$LV-($LS):s=48000:d=5" -t 5 -c:a flac "$W/ve_master.flac"
run "$W/ve_master.flac" "$W/vm0.raw" $VP && run "$W/ve_master.flac" "$W/vm1.raw" $VP --vocal 100 && {
    r=$("$PY" -I -c "
b=[float(v) for v in '$("$PY" -I "$W/lev.py" "$W/vm0.raw" 2 0 1000 3000 1400 2400)'.split()]; x=[float(v) for v in '$("$PY" -I "$W/lev.py" "$W/vm1.raw" 2 0 1000 3000 1400 2400)'.split()]
d=[q-p for p,q in zip(b,x)]; c=(d[0]+d[1]-d[2]-d[3])/2; print('%s voice against the sides %+.1f dB' % ('ok' if c > 7 else 'BAD', c))")
    case "$r" in ok*) pass "vocal 100%, loud master: ${r#ok }";; *) fail "vocal 100%, loud master: ${r#BAD }";; esac
}
for a in "--pcm --no-upmix" "--mc-pcm --upmix" "--upmix" "--dts --upmix"; do
    run "$W/ve_mid.flac" "$W/vtg.raw" $a --vocal 100 --vocal-toggle-ms 5 && pass "vocal switched on and off while playing ($a)"
done
run "$W/ve_loud.flac" "$W/vel.raw" $VP --vocal 100 && {
    r=$("$PY" -I -c "
import sys
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); print('%.4f' % max(map(abs, a)))" "$W/vel.raw")
    "$PY" -I -c "import sys; sys.exit(not 0.85 < float(sys.argv[1]) < 0.8925)" "$r" && pass "vocal 100% on a loud voice: limited, peak $r" || fail "vocal limiter: peak $r"
}
run "$W/ve_loud.flac" "$W/vel2.raw" $VP --vocal 200 && {
    r=$("$PY" -I -c "
import sys
from array import array
a = array('f'); a.frombytes(open(sys.argv[1], 'rb').read()); print('%.4f' % max(map(abs, a)))" "$W/vel2.raw")
    "$PY" -I -c "import sys; sys.exit(not 0.85 < float(sys.argv[1]) < 0.8925)" "$r" && pass "vocal 200% on a loud voice: limited, peak $r" || fail "vocal limiter at 200%: peak $r"
}
run "$W/ve_mid.flac" "$W/vu0.raw" --mc-pcm --upmix && run "$W/ve_mid.flac" "$W/vu1.raw" --mc-pcm --upmix --vocal 100 && {
    for c in 0 2; do within "vocal 100%, stereo upmixed to 5.1: channel $c" "$(vl "$W/vu0.raw" 6 $c)" "$(vl "$W/vu1.raw" 6 $c)" -0.3,1.5 7.5,10 6.5,9 -0.3,3; done
}
run "$W/ac3.mkv" "$W/vep.spdif" --no-upmix --vocal 100 && check_passthrough "vocal: ac3 passthrough untouched" "$W/vep.spdif" "$W/ac3.mkv" ac3

echo "Chapters (MP4, M4A audiobook style, MKV, and swapped at a gapless join)"
cat > "$W/chap.txt" <<'EOF'
;FFMETADATA1
title=Chapters
[CHAPTER]
TIMEBASE=1/1000
START=0
END=1500
title=Opening
[CHAPTER]
TIMEBASE=1/1000
START=1500
END=3250
title=Café – Naïve 東京
[CHAPTER]
TIMEBASE=1/1000
START=3250
END=4000
EOF
# starts to 0.1 s: MKV's are on a timeline that begins with the AAC priming (21 ms earlier)
chapters() { grep "^chapter" "$W/log.txt" | sed -E 's/^(chapter [0-9]+ [0-9]+\.[0-9])[0-9]+/\1/' | tr '\n' '|'; }
for e in mp4 m4a mkv; do
    v=""; [ $e = m4a ] || v="-f lavfi -i color=black:s=64x64:r=25 -c:v mpeg4"
    [ $e = m4a ] && ff -f lavfi -i anullsrc=r=48000:cl=stereo -i "$W/chap.txt" -map 0:a -map_metadata 1 -map_chapters 1 -c:a aac -t 4 "$W/ch.$e" \
                 || ff -f lavfi -i anullsrc=r=48000:cl=stereo -i "$W/chap.txt" $v -map 0:a -map 2:v -map_metadata 1 -map_chapters 1 -c:a aac -t 4 "$W/ch.$e"
    run "$W/ch.$e" "$W/ch.raw" && {
        want="chapter 1 0.0 [Opening]|chapter 2 1.5 [Café – Naïve 東京]|chapter 3 3.2 []|"
        [ "$(chapters)" = "$want" ] && pass "chapters $e: three, names in UTF-8, the last unnamed" || fail "chapters $e: $(chapters)"
        grep -q "^subtitle track" "$W/log.txt" && fail "chapters $e: the chapter track is listed as subtitles" || true
    }
done
run "$W/gl_a.flac" "$W/ch.raw" && { [ -z "$(chapters)" ] && pass "chapters: none in a plain file" || fail "chapters: $(chapters) in a plain file"; }
ff -i "$W/gl_b.flac" -c copy -metadata CHAPTER001=00:00:01.000 "$W/gl_bch.flac"
run "$W/gl_a.flac" "$W/ch.raw" --then "$W/gl_bch.flac" && {
    if ! grep -q "^next started" "$W/log.txt"; then echo "  (gapless join didn't happen here: chapter swap not checked)"
    elif [ "$(sed -n '/^next started/,$p' "$W/log.txt" | grep "^chapter")" = "chapter 1 1.000 []" ] && [ "$(grep -c "^chapter" "$W/log.txt")" = 1 ]
    then pass "chapters: the next file's appear at the gapless join"; else fail "chapters at the join: $(cat "$W/log.txt")"; fi
}

[ $FAIL = 0 ] && echo "ALL PASSED" || echo "SOME CHECKS FAILED"
exit $FAIL
