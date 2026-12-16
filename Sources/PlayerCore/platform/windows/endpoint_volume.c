// Windows: a render endpoint's volume (the taskbar slider), for "Follow Windows volume".
// Kept out of audio_wasapi.c, which is shared with Surround Bridge.
#if defined(_WIN32) && !defined(PC_STUB_BACKENDS)

#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>

#include "playercore.h"

static const CLSID ev_CLSID_MMDeviceEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const IID ev_IID_IMMDeviceEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const IID ev_IID_IAudioEndpointVolume = {0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}};

int pc_win_device_volume(const char *uid, float *db, int *muted, int *hardware) {
    static volatile LONG mta;
    if (InterlockedCompareExchange(&mta, 1, 0) == 0) {   // COM usable from any thread (as in audio_wasapi.c)
        CO_MTA_USAGE_COOKIE cookie;
        CoIncrementMTAUsage(&cookie);
    }
    IMMDeviceEnumerator *e = NULL;
    IMMDevice *d = NULL;
    IAudioEndpointVolume *v = NULL;
    WCHAR w[512];
    int rc = -1;
    if (FAILED(CoCreateInstance(&ev_CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &ev_IID_IMMDeviceEnumerator, (void **)&e)))
        return -1;
    HRESULT hr = !uid || !uid[0] ? IMMDeviceEnumerator_GetDefaultAudioEndpoint(e, eRender, eConsole, &d)
               : MultiByteToWideChar(CP_UTF8, 0, uid, -1, w, 512) ? IMMDeviceEnumerator_GetDevice(e, w, &d) : E_INVALIDARG;
    if (SUCCEEDED(hr) && SUCCEEDED(IMMDevice_Activate(d, &ev_IID_IAudioEndpointVolume, CLSCTX_ALL, NULL, (void **)&v))) {
        float level = 0, scalar = 1;
        BOOL mute = FALSE;
        DWORD hw = 0;
        if (SUCCEEDED(IAudioEndpointVolume_GetMasterVolumeLevel(v, &level))) {
            IAudioEndpointVolume_GetMasterVolumeLevelScalar(v, &scalar);
            IAudioEndpointVolume_GetMute(v, &mute);
            IAudioEndpointVolume_QueryHardwareSupport(v, &hw);
            *db = level > 0 ? 0 : level;
            *muted = mute || scalar <= 0;
            *hardware = (hw & ENDPOINT_HARDWARE_SUPPORT_VOLUME) != 0;
            rc = 0;
        }
    }
    if (v) IAudioEndpointVolume_Release(v);
    if (d) IMMDevice_Release(d);
    IMMDeviceEnumerator_Release(e);
    return rc;
}

#endif
