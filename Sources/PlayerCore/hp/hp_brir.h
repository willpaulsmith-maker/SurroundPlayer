// BRIR (binaural room impulse response) sets and their convolution, for hp_virt.c's "BRIR" room model.
//
// A set holds, for each loudspeaker it has, the impulse response at the left and the right ear. Files:
//   14 channels: HeSuVi order (Impulcifer's hesuvi.wav): FL-L FL-R SL-L SL-R BL-L BL-R FC-L FR-R FR-L SR-R SR-L
//                BR-R BR-L FC-R
//   16 channels: Impulcifer's hrir.wav: FL-L FL-R FR-L FR-R FC-L FC-R LFE-L LFE-R BL-L BL-R BR-L BR-R SL-L SL-R
//                SR-L SR-R
//    4 channels: a stereo pair: FL-L FL-R FR-L FR-R
// Speaker angles as Impulcifer's: FL -30, FR 30, FC 0, SL -90, SR 90, BL -150, BR 150.
//
// The convolution is uniformly partitioned overlap-save (block B, FFT 2B): B samples of latency.
#ifndef HP_BRIR_H
#define HP_BRIR_H

enum { BS_FL, BS_FR, BS_FC, BS_BL, BS_BR, BS_SL, BS_SR, BS_LFE, BS_SLOTS };
extern const double BS_AZ[BS_SLOTS];

typedef struct BrirSet {
    int refs;
    int rate, len;               // after resampling and trimming
    int have[BS_SLOTS];
    float *ir[BS_SLOTS][2];      // [speaker][ear], len samples each
} BrirSet;

// data: interleaved, nch channels (14, 16 or 4), frames long, at `rate`. Resampled to out_rate, trimmed after its
// tail falls 100 dB under the peak, and cut at 1.2 s. NULL with a message in err on failure.
BrirSet *brir_parse(const float *data, int nch, int frames, int rate, int out_rate, char *err, int errlen);
void brir_ref(BrirSet *s);
void brir_unref(BrirSet *s);

// Real FFT of n points (a power of two >= 4): n/2 + 1 bins. The inverse is unscaled (n/2 x the signal).
typedef struct RFFT RFFT;
RFFT *rfft_create(int n);
void rfft_free(RFFT *f);
void rfft_fwd(RFFT *f, const float *x, float *re, float *im);
void rfft_inv(RFFT *f, const float *re, const float *im, float *x);

// nin inputs, two ears; irs[2*j + ear] is input j's response at that ear, len samples (NULL = silence).
typedef struct BrirConv BrirConv;
BrirConv *bconv_create(int nin, int block, int len, const float *const *irs);
void bconv_free(BrirConv *c);
// One frame: nin inputs in, two ears out (block samples late).
void bconv_push(BrirConv *c, const float *in, float *out2);
int bconv_latency(const BrirConv *c);
void bconv_reset(BrirConv *c);

#endif
