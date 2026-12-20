// DVD-Video and Blu-ray (BDMV) titles as one continuous byte stream, for the engine (portable).
//
// No libdvdread / libbluray (they are GPL / bring dependencies): this reads the disc's own structures.
//   DVD:     VIDEO_TS.IFO (titles) and VTS_nn_0.IFO (program chains: cells as sector ranges of VTS_nn_1..9.VOB,
//            chapters, audio and subpicture languages, the subpicture palette). Multi-angle cells: the first
//            angle only. The stream is MPEG-PS.
//   Blu-ray: BDMV/PLAYLIST/*.mpls (play items: clips with in / out times, chapters as playlist marks, the stream
//            table's PIDs and languages). The stream is the clips' M2TS (192-byte packets) cut to in / out.
// A title is a list of segments (a DVD cell, a Blu-ray play item) laid end to end. Timestamps restart between
// segments, so the engine smooths them into one timeline (engine.c, disc_fix) and seeks through
// pc_disc_locate, which finds the exact place from the disc's own timing (DVD navigation packs, Blu-ray PTS).
//
// Copy protection is detected, not handled: DVD CSS (scrambled PES packets, or sectors the drive refuses to
// read) and Blu-ray AACS / BD+ (encrypted aligned units). Such titles don't open.
#ifndef PC_DISC_H
#define PC_DISC_H

#include <stdint.h>

#include "playercore.h"

typedef struct PCDisc PCDisc;

#define PC_DISC_PREFIX "pcdisc:"   // "pcdisc:<title index>:<disc root>"

// Opens title `index` (0-based, in pc_disc_title's order) of the disc at `root`.
PCDisc *pc_disc_open(const char *root, int index, char *err, int errlen);
void pc_disc_close(PCDisc *d);

int pc_disc_is_bluray(const PCDisc *d);
// The byte stream (AVIOContext callbacks); seek takes FFmpeg's whence, including AVSEEK_SIZE.
int pc_disc_read(void *d, uint8_t *buf, int n);
int64_t pc_disc_seek(void *d, int64_t pos, int whence);

double pc_disc_duration(const PCDisc *d);
int pc_disc_chapter_count(const PCDisc *d);
double pc_disc_chapter(const PCDisc *d, int i);

// Timestamp base of segment k: title time = pts / 90000 + pc_disc_base(d, k). Segment 0 at the start.
double pc_disc_base(const PCDisc *d, int k);
// For a title time: the byte position to read from (a navigation pack / a PES start at or before it) and
// its segment. -1 if out of range.
int64_t pc_disc_locate(PCDisc *d, double t, int *seg);

// Stream details by FFmpeg stream id (MPEG-PS: 0x80.. AC3, 0x88.. DTS, 0xA0.. LPCM, 0x1C0.. MPEG audio,
// 0x20.. subpictures; M2TS: the PID). Language as 2 or 3 letters, or "".
const char *pc_disc_language(const PCDisc *d, int id);
// DVD subpicture streams (not found by probing, they start late): count, id, and the palette as
// FFmpeg's dvdsub extradata ("palette: rrggbb, ...").
int pc_disc_sub_count(const PCDisc *d);
int pc_disc_sub_id(const PCDisc *d, int i);
const char *pc_disc_sub_extradata(const PCDisc *d);

#endif
