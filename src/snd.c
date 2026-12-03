/*
 * snd.c - TERRORDROME ARCADE: sound through SDL3 (replaces the DirectSound wrapper attic/dsutil.c).
 *
 * The engine's interface is kept: kgtwBuildWav() makes a sound object from a RIFF WAVE image in
 * memory, iStopAndResetWav() stops it, vFreeKgtWav() frees it, and vSndPlayWav() replaces the
 * IDirectSoundBuffer_Play() call of vHandlePlayingSingleSound().  A sound plays on one of SND_VOICES
 * SDL audio streams bound to the default playback device; SDL converts and mixes them.  Looping
 * sounds (the stage / demo music) are refilled from the stream callback and use the music volume,
 * everything else the effects volume.
 */
#include "kgt.h"
#include <SDL3/SDL.h>

#define SND_VOICES 48

typedef struct SndWav {
    Uint8 *pBuf;
    Uint32 uLen;
    SDL_AudioSpec spec;
    int iVoice;                 /* voice it last played on, -1 none */
} SndWav;

typedef struct SndVoice {
    SDL_AudioStream *pStream;
    SndWav *pWav;               /* sound playing, NULL = free */
    int bLoop;
    Uint64 uStarted;            /* for stealing the oldest voice */
    int iOwner, bVoice;         /* fighter slot that made it (-1 none), and whether it is his voice */
} SndVoice;

/* the next vSndPlayWav's context (vSndSetNext): stereo position and owner */
static int giNextPan, giNextOwner = -1, gbNextVoice;

static SDL_AudioDeviceID gDev;
static SndVoice gVoices[SND_VOICES];
static int gbSndOk;
static float gfMaster = 1.0f, gfMusic = 1.0f, gfSfx = 1.0f;
static Uint64 guPlayCount;


/* refills a looping voice (called by SDL with the stream locked) */
static void SDLCALL vSndGetCallback(void *pUser, SDL_AudioStream *pStream, int iAdditional, int iTotal)
{
    SndVoice *v = (SndVoice *)pUser;
    (void)iTotal;
    if (!v->pWav || !v->bLoop || iAdditional <= 0)
        return;
    while (SDL_GetAudioStreamQueued(pStream) < iAdditional + 4096) {
        if (!SDL_PutAudioStreamData(pStream, v->pWav->pBuf, (int)v->pWav->uLen))
            break;
    }
}

int iSndInit(void)
{
    int i;
    if (gbSndOk)
        return 1;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        return 0;
    gDev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    if (!gDev)
        return 0;
    for (i = 0; i < SND_VOICES; i++) {
        SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 44100 };
        gVoices[i].pStream = SDL_CreateAudioStream(&spec, NULL);
        if (!gVoices[i].pStream)
            return 0;
        SDL_SetAudioStreamGetCallback(gVoices[i].pStream, vSndGetCallback, &gVoices[i]);
        SDL_BindAudioStream(gDev, gVoices[i].pStream);
    }
    gbSndOk = 1;
    return 1;
}

void vSndShutdown(void)
{
    int i;
    if (!gbSndOk)
        return;
    for (i = 0; i < SND_VOICES; i++)
        if (gVoices[i].pStream)
            SDL_DestroyAudioStream(gVoices[i].pStream);
    SDL_CloseAudioDevice(gDev);
    gbSndOk = 0;
}

static float fGainFor(int bLoop)
{
    return gfMaster * (bLoop ? gfMusic : gfSfx);
}

/* volumes in percent (operator settings) */
void vSndSetVolumes(int iMaster, int iMusic, int iSfx)
{
    int i;
    gfMaster = iMaster / 100.0f;
    gfMusic = iMusic / 100.0f;
    gfSfx = iSfx / 100.0f;
    if (!gbSndOk)
        return;
    for (i = 0; i < SND_VOICES; i++)
        SDL_SetAudioStreamGain(gVoices[i].pStream, fGainFor(gVoices[i].bLoop));
}

/* the engine's constructor: pWaveData is a RIFF WAVE image (size from its header) */
kgtWav *kgtwBuildWav(LPDIRECTSOUND pDirectSound, void *pWaveData, int iConcurrent)
{
    SndWav *w;
    SDL_IOStream *io;
    Uint32 uRiff;
    (void)pDirectSound;
    (void)iConcurrent;
    if (!gbSndOk || !pWaveData || memcmp(pWaveData, "RIFF", 4) != 0)
        return NULL;
    uRiff = *(Uint32 *)((Uint8 *)pWaveData + 4) + 8;
    {   /* never trust the header beyond the buffer (GlobalAlloc'ed by bReadKgtCore) */
        SIZE_T uAvail = GlobalSize((HGLOBAL)pWaveData);
        if (uAvail && (uRiff < 12 || uRiff > uAvail))
            uRiff = (Uint32)uAvail;
    }
    w = (SndWav *)SDL_calloc(1, sizeof(SndWav));
    if (!w)
        return NULL;
    w->iVoice = -1;
    io = SDL_IOFromConstMem(pWaveData, uRiff);
    if (!io || !SDL_LoadWAV_IO(io, true, &w->spec, &w->pBuf, &w->uLen) || w->uLen == 0) {
        SDL_free(w);
        return NULL;
    }
    return (kgtWav *)w;
}

kgtWav *kgtwBuildWavFromFileSdl(const char *szFile)
{
    SndWav *w;
    if (!gbSndOk)
        return NULL;
    w = (SndWav *)SDL_calloc(1, sizeof(SndWav));
    if (!w)
        return NULL;
    w->iVoice = -1;
    if (!SDL_LoadWAV(szFile, &w->spec, &w->pBuf, &w->uLen) || w->uLen == 0) {
        SDL_free(w);
        return NULL;
    }
    return (kgtWav *)w;
}

static void vStopVoice(SndVoice *v)
{
    SDL_LockAudioStream(v->pStream);
    SDL_ClearAudioStream(v->pStream);
    if (v->pWav)
        v->pWav->iVoice = -1;
    v->pWav = NULL;
    v->bLoop = 0;
    SDL_UnlockAudioStream(v->pStream);
}

int iStopAndResetWav(kgtWav *pWav)
{
    SndWav *w = (SndWav *)pWav;
    if (!gbSndOk || !w)
        return 0;
    if (w->iVoice >= 0 && gVoices[w->iVoice].pWav == w)
        vStopVoice(&gVoices[w->iVoice]);
    w->iVoice = -1;
    return 1;
}

void vFreeKgtWav(kgtWav *pWav)
{
    SndWav *w = (SndWav *)pWav;
    if (!w)
        return;
    iStopAndResetWav(pWav);
    SDL_free(w->pBuf);
    SDL_free(w);
}

/* ARCADE: the context of the next sound played: its stereo position iPan (-100 left .. 100 right, 0
   centre), the fighter slot iOwner it belongs to (-1 none) and whether it is that fighter's voice (a
   new voice of his cuts his last one short: one throat per fighter) */
void vSndSetNext(int iPan, int iOwner, int bVoice)
{
    giNextPan = iPan < -100 ? -100 : (iPan > 100 ? 100 : iPan);
    giNextOwner = iOwner;
    gbNextVoice = bVoice;
}

/* play from the start (a sound restarts its own voice, as one DirectSound buffer did) */
void vSndPlayWav(kgtWav *pWav, int bLoop)
{
    SndWav *w = (SndWav *)pWav;
    SndVoice *v = NULL;
    int i, iOldest = 0;
    int iPan = giNextPan, iOwner = giNextOwner, bVoice = gbNextVoice;

    giNextPan = 0;
    giNextOwner = -1;
    gbNextVoice = 0;
    if (!gbSndOk || !w)
        return;
    if (bLoop)
        iPan = 0, iOwner = -1, bVoice = 0;
    /* one voice per fighter */
    if (bVoice && iOwner >= 0)
        for (i = 0; i < SND_VOICES; i++)
            if (gVoices[i].pWav && gVoices[i].pWav != w && gVoices[i].iOwner == iOwner && gVoices[i].bVoice && !gVoices[i].bLoop)
                vStopVoice(&gVoices[i]);
    if (w->iVoice >= 0 && gVoices[w->iVoice].pWav == w) {
        v = &gVoices[w->iVoice];
    } else {
        for (i = 0; i < SND_VOICES; i++) {
            SndVoice *c = &gVoices[i];
            if (!c->pWav || (!c->bLoop && SDL_GetAudioStreamQueued(c->pStream) == 0)) {
                v = c;
                break;
            }
            /* never steal music */
            if (!c->bLoop && (gVoices[iOldest].bLoop || c->uStarted < gVoices[iOldest].uStarted))
                iOldest = i;
        }
        if (!v)
            v = &gVoices[iOldest];
    }
    SDL_LockAudioStream(v->pStream);
    SDL_ClearAudioStream(v->pStream);
    if (v->pWav && v->pWav != w)
        v->pWav->iVoice = -1;
    v->pWav = w;
    v->bLoop = bLoop;
    v->uStarted = ++guPlayCount;
    v->iOwner = iOwner;
    v->bVoice = bVoice;
    w->iVoice = (int)(v - gVoices);
    SDL_SetAudioStreamGain(v->pStream, fGainFor(bLoop));
    {
        /* off centre: a stereo float copy with the two sides' gains (at most 60% towards a side) */
        Uint8 *pOut = NULL;
        int iOutLen = 0;
        SDL_AudioSpec dst = { SDL_AUDIO_F32, 2, w->spec.freq };
        if (iPan && w->spec.channels <= 2
            && SDL_ConvertAudioSamples(&w->spec, w->pBuf, (int)w->uLen, &dst, &pOut, &iOutLen)) {
            float *f = (float *)pOut, x = iPan * 0.006f;
            float gl = x > 0 ? 1.0f - x : 1.0f, gr = x < 0 ? 1.0f + x : 1.0f;
            int k, n = iOutLen / (int)sizeof(float);
            for (k = 0; k + 1 < n; k += 2) {
                f[k] *= gl;
                f[k + 1] *= gr;
            }
            SDL_SetAudioStreamFormat(v->pStream, &dst, NULL);
            SDL_PutAudioStreamData(v->pStream, pOut, iOutLen);
            SDL_free(pOut);
        } else {
            SDL_free(pOut);
            SDL_SetAudioStreamFormat(v->pStream, &w->spec, NULL);
            SDL_PutAudioStreamData(v->pStream, w->pBuf, (int)w->uLen);
        }
    }
    if (!bLoop)
        SDL_FlushAudioStream(v->pStream);   /* (else the resampler keeps the last samples back) */
    SDL_UnlockAudioStream(v->pStream);
}

void vSndStopAll(void)
{
    int i;
    if (!gbSndOk)
        return;
    for (i = 0; i < SND_VOICES; i++)
        vStopVoice(&gVoices[i]);
}

/* (kept for the engine's references; there is no DirectSound buffer any more) */
LPDIRECTSOUNDBUFFER kgtdxReturnSoundBuffer(kgtWav *pWav)
{
    (void)pWav;
    return NULL;
}
