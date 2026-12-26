////////////////////////////////////////////////////////////////////////////////////////
//
// spu.c: model of the Vircon32 sound processing unit
//
// Keeps the sound table (BIOS sound + up to 1024 cartridge sounds), the 16 channels,
// and implements the SPU port semantics of DesktopEmulator (ConsoleLogic/V32SPU.cpp,
// V32SPUWriters.cpp): selection pointers, clamping, read-only ports, play/pause/stop
// commands, and per-frame playback (position advance, looping, stop at end of sound).
// Each frame the playing channels are mixed into 735 stereo samples, as the console does
// (UpdateOutputBuffer), so programs observe the same port behaviour and the same sound.
// v32sim does not play them: --audio=FILE writes them out (audio.c), and V32toC's host
// reads them with spu_frame_samples().
//
////////////////////////////////////////////////////////////////////////////////////////
#include "defines.h"
#include "globals.h"
#include "ioports.h"
#include "v32pack.h"
#include <math.h>

#define  SPU_MAX_SOUNDS          1024
#define  SPU_CHANNELS            16
#define  SPU_SAMPLES_PER_FRAME   (44100 / 60)

typedef struct
{
    uint32_t  length;                // samples
    uint32_t *samples;               // each word: left (low 16) | right (high 16)
    int32_t   loop;                  // PlayWithLoop
    int32_t   loopstart;
    int32_t   loopend;

    // a sound of a compressed cartridge that is expanded while it is played: samples is NULL until then
    uint32_t        method;                    // 0: an ordinary one
    uint8_t        *packed;                    // as it is in the cartridge
    size_t          packedsize;
    v32pack_sound  *reader;                    // NULL if not open (or, with samples, if it is damaged)
    uint8_t        *have;                      // a byte for every block: it is in samples
    uint32_t        unused;                    // frames since a channel had it
} sound_t;

typedef struct
{
    int32_t   state;                 // SPUChannelState_*
    int32_t   sound;                 // assigned sound id (-1 = BIOS)
    float     volume;
    float     speed;
    int32_t   loop;
    double    position;
} channel_t;

static sound_t    sounds[SPU_MAX_SOUNDS];
static sound_t    biossound;
static channel_t  channels[SPU_CHANNELS];
static uint32_t   loaded_sounds   = 0;
static int16_t    mix[SPU_SAMPLES_PER_FRAME * 2];    // this frame's output: left, right
static int32_t    selsound        = -1;
static int32_t    selchannel      = 0;

#define  SPUP(port)   ((*(ioports+SPU_PORT)) + ((port) & 0xFF))

//
// --spu-trace: the sound table at the start of the trace
//
void  spu_trace_snapshot (FILE *f)
{
    uint32_t  i  = 0;

    fputc ('N', f);
    gputrace_write_u16 (f, loaded_sounds);
    for (i = 0; i <= loaded_sounds; i = i + 1)
    {
        sound_t  *s  = (i == 0) ? &biossound : &sounds[i - 1];

        fputc ('S', f);
        gputrace_write_u32 (f, (i == 0) ? 0xFFFFFFFFu : (i - 1));
        gputrace_write_u32 (f, s -> length);
        gputrace_write_u32 (f, (uint32_t) s -> loop);
        gputrace_write_u32 (f, (uint32_t) s -> loopstart);
        gputrace_write_u32 (f, (uint32_t) s -> loopend);
    }
}

int  spu_channels_playing (void)
{
    int  i  = 0;
    int  n  = 0;

    for (i = 0; i < SPU_CHANNELS; i = i + 1)
    {
        if (channels[i].state == SPUChannelState_Playing)  n = n + 1;
    }
    return (n);
}

// what a late sound takes beyond its packed form: given back once no channel has had it for this many frames
#define  SPU_LATE_KEPT  600

static void  late_close (sound_t *s)
{
    v32pack_close (s -> reader);
    free (s -> have);
    free (s -> samples);
    s -> reader   = NULL;
    s -> have     = NULL;
    s -> samples  = NULL;
}

static void  sound_free (sound_t *s)
{
    late_close (s);
    free (s -> packed);
    s -> packed  = NULL;
    s -> method  = 0;
}

////////////////////////////////////////////////////////////////////////////////////////
//
// late_ready(): the samples from FIRST to LAST of a sound of a compressed cartridge are wanted.
// Those blocks are expanded that are not there yet, usually one or none. What a program hears,
// and when, does not depend on it. A damaged block is silent
//
static void  late_ready (sound_t *s, uint32_t first, uint32_t last)
{
    uint32_t  size   = 0;
    uint32_t  block  = 0;

    if (s -> samples == NULL)
    {
        s -> reader   = v32pack_open (s -> method, s -> packed, s -> packedsize, s -> length);
        s -> samples  = calloc (s -> length, sizeof (uint32_t));
        s -> have     = (s -> reader == NULL) ? NULL : calloc (s -> length / v32pack_block (s -> reader) + 1, 1);
        if ((s -> samples == NULL) || (s -> have == NULL))
        {
            v32pack_close (s -> reader);
            s -> reader  = NULL;
        }
    }
    if (s -> reader == NULL)
    {
        return;
    }
    size  = v32pack_block (s -> reader);
    for (block = first / size; block <= last / size; block = block + 1)
    {
        uint32_t  *to  = s -> samples + block * size;
        uint32_t   n   = s -> length - block * size;
        uint32_t   i   = 0;

        if (s -> have[block])
        {
            continue;
        }
        s -> have[block]  = 1;
        n  = (n < size) ? n : size;
        if (!v32pack_read (s -> reader, block, (uint8_t *) to))
        {
            memset (to, 0, n * 4);
            continue;
        }
        for (i = 0; i < n; i = i + 1)          // the bytes, as the word they are
        {
            const uint8_t *b  = (const uint8_t *) (to + i);

            to[i]  = (uint32_t) b[0] | ((uint32_t) b[1] << 8) | ((uint32_t) b[2] << 16) | ((uint32_t) b[3] << 24);
        }
    }
}

static sound_t *sound_ptr (int32_t id)
{
    return ((id < 0) ? &biossound : &sounds[id]);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// refresh the read-back ports from the pointed sound / channel
//
static void  refresh_sound (void)
{
    sound_t  *s  = sound_ptr (selsound);

    SPUP(SPU_SoundLength)      -> value.i32  = (int32_t) s -> length;
    SPUP(SPU_SoundPlayWithLoop)-> value.i32  = s -> loop;
    SPUP(SPU_SoundLoopStart)   -> value.i32  = s -> loopstart;
    SPUP(SPU_SoundLoopEnd)     -> value.i32  = s -> loopend;
}

static void  refresh_channel (void)
{
    channel_t  *c  = &channels[selchannel];

    SPUP(SPU_ChannelState)         -> value.i32  = c -> state;
    SPUP(SPU_ChannelAssignedSound) -> value.i32  = c -> sound;
    SPUP(SPU_ChannelVolume)        -> value.f32  = c -> volume;
    SPUP(SPU_ChannelSpeed)         -> value.f32  = c -> speed;
    SPUP(SPU_ChannelLoopEnabled)   -> value.i32  = c -> loop;
    SPUP(SPU_ChannelPosition)      -> value.i32  = (int32_t) c -> position;
}

static void  sound_defaults (sound_t *s)
{
    s -> loop       = 0;
    s -> loopstart  = 0;
    s -> loopend    = (int32_t) s -> length - 1;
}

////////////////////////////////////////////////////////////////////////////////////////
//
// spu_reset(): power-on state
//
void  spu_reset (void)
{
    int  i  = 0;

    selsound    = -1;
    selchannel  = 0;
    memset (mix, 0, sizeof (mix));
    for (i = 0; i < SPU_CHANNELS; i = i + 1)
    {
        channels[i].state     = SPUChannelState_Stopped;
        channels[i].sound     = -1;
        channels[i].volume    = 0.5f;
        channels[i].speed     = 1.0f;
        channels[i].loop      = 0;
        channels[i].position  = 0.0;
    }
    sound_defaults (&biossound);
    for (i = 0; i < SPU_MAX_SOUNDS; i = i + 1)
    {
        sound_defaults (&sounds[i]);
    }
    SPUP(SPU_GlobalVolume)  -> value.f32  = 1.0f;
    SPUP(SPU_SelectedSound) -> value.i32  = -1;
    SPUP(SPU_SelectedChannel) -> value.i32  = 0;
    refresh_sound ();
    refresh_channel ();
}

////////////////////////////////////////////////////////////////////////////////////////
//
// sound loading: id -1 is the BIOS sound, 0..n-1 cartridge sounds. 'samples' is
// owned by the SPU afterwards.
//
void  spu_sound_load (int32_t id, uint32_t length, uint32_t *samples)
{
    sound_t  *s  = NULL;

    if ((id < -1) || (id >= SPU_MAX_SOUNDS))
    {
        free (samples);
        return;
    }
    s  = sound_ptr (id);
    sound_free (s);
    s -> samples  = samples;
    s -> length   = length;
    sound_defaults (s);
    refresh_sound ();
}

// one that stays compressed until it is played (load.c); PACKED is copied
void  spu_sound_late (int32_t id, uint32_t length, uint32_t method, const uint8_t *packed, size_t size)
{
    sound_t  *s     = &sounds[id];
    uint8_t  *copy  = malloc (size);

    if (copy != NULL)
    {
        memcpy (copy, packed, size);
    }
    spu_sound_load (id, length, NULL);
    s -> packed      = copy;
    s -> packedsize  = size;
    s -> method      = (copy == NULL) ? 0 : method;
}

void  spu_cart_insert (uint32_t count)
{
    loaded_sounds  = (count > SPU_MAX_SOUNDS) ? SPU_MAX_SOUNDS : count;
}

void  spu_cart_remove (void)
{
    int  i  = 0;

    for (i = 0; i < SPU_MAX_SOUNDS; i = i + 1)
    {
        sound_free (&sounds[i]);
        sounds[i].length   = 0;
        sound_defaults (&sounds[i]);
    }
    for (i = 0; i < SPU_CHANNELS; i = i + 1)
    {
        if (channels[i].sound >= 0)
        {
            channels[i].sound     = -1;
            channels[i].state     = SPUChannelState_Stopped;
            channels[i].position  = 0.0;
        }
    }
    loaded_sounds  = 0;
    if (selsound >= 0)
    {
        selsound  = -1;
        SPUP(SPU_SelectedSound) -> value.i32  = -1;
    }
    refresh_sound ();
    refresh_channel ();
}

////////////////////////////////////////////////////////////////////////////////////////
//
// channel commands
//
static void  play_channel (channel_t *c)
{
    if ((c -> state == SPUChannelState_Stopped) ||
        (c -> state == SPUChannelState_Playing))
    {
        c -> loop      = sound_ptr (c -> sound) -> loop;
        c -> position  = 0.0;
    }
    c -> state  = SPUChannelState_Playing;
}

static void  stop_channel (channel_t *c)
{
    c -> state     = SPUChannelState_Stopped;
    c -> position  = 0.0;
}

static float  clampf (float v, float lo, float hi)
{
    return ((v < lo) ? lo : ((v > hi) ? hi : v));
}

static int32_t  clampi (int32_t v, int32_t lo, int32_t hi)
{
    return ((v < lo) ? lo : ((v > hi) ? hi : v));
}

////////////////////////////////////////////////////////////////////////////////////////
//
// spu_write(): a write to an SPU port has been accepted by ioports_set(); apply the
// SPU semantics (validation, clamping, side effects). Writes that the console would
// ignore leave the port value untouched.
//
static void  spu_write_impl (uint16_t port, int32_t i32, float f32)
{
    sound_t    *s  = sound_ptr (selsound);
    channel_t  *c  = &channels[selchannel];
    int         i  = 0;

    switch (port)
    {
        case SPU_Command:
            perf_spu_command (i32);
            switch (i32)
            {
                case SPUCommand_PlaySelectedChannel:  play_channel (c);  break;
                case SPUCommand_PauseSelectedChannel: c -> state = SPUChannelState_Paused;  break;
                case SPUCommand_StopSelectedChannel:  stop_channel (c);  break;
                case SPUCommand_PauseAllChannels:
                    for (i = 0; i < SPU_CHANNELS; i = i + 1)
                        if (channels[i].state == SPUChannelState_Playing)
                            channels[i].state = SPUChannelState_Paused;
                    break;
                case SPUCommand_ResumeAllChannels:
                    for (i = 0; i < SPU_CHANNELS; i = i + 1)
                        if (channels[i].state == SPUChannelState_Paused)
                            play_channel (&channels[i]);
                    break;
                case SPUCommand_StopAllChannels:
                    for (i = 0; i < SPU_CHANNELS; i = i + 1)
                        if (channels[i].state != SPUChannelState_Stopped)
                            stop_channel (&channels[i]);
                    break;
                default: break;
            }
            refresh_channel ();
            break;

        case SPU_GlobalVolume:
            if (!isnan (f32) && !isinf (f32))
            {
                SPUP(port) -> value.f32  = clampf (f32, 0.0f, 2.0f);
            }
            break;

        case SPU_SelectedSound:
            if ((i32 >= -1) && (i32 < (int32_t) loaded_sounds))
            {
                selsound  = i32;
                SPUP(port) -> value.i32  = i32;
                refresh_sound ();
            }
            break;

        case SPU_SelectedChannel:
            if ((i32 >= 0) && (i32 < SPU_CHANNELS))
            {
                selchannel  = i32;
                SPUP(port) -> value.i32  = i32;
                refresh_channel ();
            }
            break;

        case SPU_SoundPlayWithLoop:
            s -> loop  = (i32 != 0) ? 1 : 0;
            refresh_sound ();
            break;

        case SPU_SoundLoopStart:
            i32  = clampi (i32, 0, (int32_t) s -> length - 1);
            s -> loopstart  = (i32 < s -> loopend) ? i32 : s -> loopend;
            refresh_sound ();
            break;

        case SPU_SoundLoopEnd:
            i32  = clampi (i32, 0, (int32_t) s -> length - 1);
            s -> loopend  = (i32 > s -> loopstart) ? i32 : s -> loopstart;
            refresh_sound ();
            break;

        case SPU_ChannelAssignedSound:
            if ((i32 >= -1) && (i32 < (int32_t) loaded_sounds) &&
                (c -> state == SPUChannelState_Stopped))
            {
                c -> sound  = i32;
                refresh_channel ();
            }
            break;

        case SPU_ChannelVolume:
            if (!isnan (f32) && !isinf (f32))
            {
                c -> volume  = clampf (f32, 0.0f, 8.0f);
                refresh_channel ();
            }
            break;

        case SPU_ChannelSpeed:
            if (!isnan (f32) && !isinf (f32))
            {
                c -> speed  = clampf (f32, 0.0f, 128.0f);
                refresh_channel ();
            }
            break;

        case SPU_ChannelLoopEnabled:
            c -> loop  = (i32 != 0) ? 1 : 0;
            refresh_channel ();
            break;

        case SPU_ChannelPosition:
            c -> position  = (double) clampi (i32, 0, (int32_t) sound_ptr (c -> sound) -> length - 1);
            refresh_channel ();
            break;

        default:   // SoundLength and ChannelState are read-only
            break;
    }
}

////////////////////////////////////////////////////////////////////////////////////////
//
// spu_new_frame(): mix every playing channel into one frame of samples, advancing it
//
// The sum is kept in 16 bits and each channel's contribution is truncated into it, with no
// clipping: a sum out of range wraps around, as in the console's build on x86 and ARM.
//
static void  mix_sample (int16_t *out, float volume, int16_t in)
{
    *out  = (int16_t) (int32_t) ((float) *out + volume * (float) in);
}

static void  spu_new_frame_impl (void)
{
    int  i  = 0;
    int  n  = 0;

    memset (mix, 0, sizeof (mix));
    for (i = 0; i < (int) loaded_sounds; i = i + 1)
    {
        sounds[i].unused  = sounds[i].unused + 1;
    }
    for (i = 0; i < SPU_CHANNELS; i = i + 1)
    {
        channel_t  *c       = &channels[i];
        sound_t    *s       = NULL;
        float       volume  = 0.0f;

        if (c -> state != SPUChannelState_Stopped)
        {
            sound_ptr (c -> sound) -> unused  = 0;
        }
        if (c -> state != SPUChannelState_Playing)
        {
            continue;
        }
        s       = sound_ptr (c -> sound);
        volume  = SPUP(SPU_GlobalVolume) -> value.f32 * c -> volume;
        if (s -> method != 0)
        {
            double  end   = c -> position + (double) c -> speed * SPU_SAMPLES_PER_FRAME + 1;
            double  most  = (double) s -> length - 1;

            late_ready (s, (uint32_t) c -> position, (uint32_t) ((end < most) ? end : most));
            if ((c -> loop) && (s -> loopend > s -> loopstart) && (end > s -> loopend))     // back at the loop's start in this frame
            {
                end  = end - c -> position + s -> loopstart;
                late_ready (s, (uint32_t) s -> loopstart, (uint32_t) ((end < s -> loopend) ? end : s -> loopend));
            }
        }
        for (n = 0; n < SPU_SAMPLES_PER_FRAME; n = n + 1)
        {
            double  prev  = c -> position;

            if (s -> samples != NULL)
            {
                uint32_t  w  = s -> samples[(int32_t) prev];

                mix_sample (&mix[2 * n],     volume, (int16_t) (w & 0xFFFF));
                mix_sample (&mix[2 * n + 1], volume, (int16_t) (w >> 16));
            }

            c -> position  = c -> position + c -> speed;
            if ((c -> loop) && (s -> loopend > s -> loopstart))
            {
                if ((prev <= s -> loopend) && (c -> position > s -> loopend))
                {
                    c -> position  = s -> loopstart +
                                     fmod (c -> position - s -> loopstart,
                                           (double) (s -> loopend - s -> loopstart));
                }
            }
            if (c -> position > (double) ((int32_t) s -> length - 1))
            {
                stop_channel (c);
                break;
            }
        }
    }
    for (i = 0; i < (int) loaded_sounds; i = i + 1)
    {
        if ((sounds[i].method != 0) && (sounds[i].samples != NULL) && (sounds[i].unused > SPU_LATE_KEPT))
        {
            late_close (&sounds[i]);
        }
    }
    refresh_channel ();
}

////////////////////////////////////////////////////////////////////////////////////////
//
// save states: selections, channels, and the loop settings of the loaded sounds
//
#define  SPW(v)   do { if (state_wr32 (f, (uint32_t) (v)) != 0) return (-1); } while (0)
#define  SPR(v)   do { if (state_rd32 (f, &(v)) != 0) return (-1); } while (0)

static uint32_t  float_word (float v)
{
    uint32_t  w  = 0;

    memcpy (&w, &v, sizeof (w));
    return (w);
}

int  spu_save (FILE *f)
{
    int       i  = 0;
    uint64_t  p  = 0;

    SPW (loaded_sounds);
    SPW (selsound);
    SPW (selchannel);
    for (i = 0; i < SPU_CHANNELS; i = i + 1)
    {
        memcpy (&p, &channels[i].position, sizeof (p));
        SPW (channels[i].state);
        SPW (channels[i].sound);
        SPW (float_word (channels[i].volume));
        SPW (float_word (channels[i].speed));
        SPW (channels[i].loop);
        SPW ((uint32_t) p);
        SPW ((uint32_t) (p >> 32));
    }
    SPW (biossound.loop);  SPW (biossound.loopstart);  SPW (biossound.loopend);
    for (i = 0; i < (int) loaded_sounds; i = i + 1)
    {
        SPW (sounds[i].loop);  SPW (sounds[i].loopstart);  SPW (sounds[i].loopend);
    }
    return (0);
}

int  spu_restore (FILE *f)
{
    int       i   = 0;
    uint32_t  v   = 0;
    uint32_t  lo  = 0;
    uint32_t  hi  = 0;
    uint64_t  p   = 0;

    SPR (v);
    if (v != loaded_sounds)
    {
        return (-1);
    }
    SPR (v);  selsound    = (int32_t) v;
    SPR (v);  selchannel  = (int32_t) v;
    if ((selsound < -1) || (selsound >= (int32_t) loaded_sounds) ||
        (selchannel < 0) || (selchannel >= SPU_CHANNELS))
    {
        return (-1);
    }
    for (i = 0; i < SPU_CHANNELS; i = i + 1)
    {
        SPR (v);  channels[i].state   = (int32_t) v;
        SPR (v);  channels[i].sound   = (int32_t) v;
        SPR (v);  memcpy (&channels[i].volume, &v, sizeof (v));
        SPR (v);  memcpy (&channels[i].speed,  &v, sizeof (v));
        SPR (v);  channels[i].loop    = (int32_t) v;
        SPR (lo);
        SPR (hi);
        p  = ((uint64_t) hi << 32) | lo;
        memcpy (&channels[i].position, &p, sizeof (p));
        if ((channels[i].sound < -1) || (channels[i].sound >= (int32_t) loaded_sounds))
        {
            return (-1);
        }
    }
    SPR (v);  biossound.loop       = (int32_t) v;
    SPR (v);  biossound.loopstart  = (int32_t) v;
    SPR (v);  biossound.loopend    = (int32_t) v;
    for (i = 0; i < (int) loaded_sounds; i = i + 1)
    {
        SPR (v);  sounds[i].loop       = (int32_t) v;
        SPR (v);  sounds[i].loopstart  = (int32_t) v;
        SPR (v);  sounds[i].loopend    = (int32_t) v;
    }
    refresh_sound ();
    refresh_channel ();
    return (0);
}

void  spu_write (uint16_t port, int32_t i32, float f32)
{
    uint64_t  t0  = ft_now ();

    spu_write_impl (port, i32, f32);
    ft_spu (t0);
}

void  spu_new_frame (void)
{
    uint64_t  t0  = ft_now ();

    spu_new_frame_impl ();
    audio_frame ();                      // --audio
    ft_spu (t0);
}

const int16_t  *spu_frame_samples (void)
{
    return (mix);
}
