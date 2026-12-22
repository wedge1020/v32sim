////////////////////////////////////////////////////////////////////////////////////////
//
// audio.c: --audio=FILE, the SPU's output as a WAV file (44100 Hz, stereo, 16 bits).
//
// One block of 735 samples per frame. As on the console, the sound of a frame is mixed
// before the frame runs, so the first block is silence and block k holds what the
// program had set up by the end of frame k - 1.
//
////////////////////////////////////////////////////////////////////////////////////////
#include "defines.h"
#include "globals.h"

#define  BLOCK   (735 * 2)                // 16-bit values in one frame

int8_t          *audio_out   = NULL;      // --audio=FILE

static FILE      *wav        = NULL;
static int        failed     = 0;
static uint32_t   databytes  = 0;

static void  put16 (uint32_t v)  { fputc (v & 0xFF, wav);  fputc ((v >> 8) & 0xFF, wav); }
static void  put32 (uint32_t v)  { put16 (v & 0xFFFF);     put16 (v >> 16); }

static void  put_block (const int16_t *samples)
{
    int  i  = 0;

    for (i = 0; i < BLOCK; i = i + 1)
    {
        put16 ((samples == NULL) ? 0 : (uint16_t) samples[i]);
    }
    databytes  = databytes + BLOCK * 2;
}

static void  put_header (void)
{
    fwrite ("RIFF", 1, 4, wav);  put32 (36 + databytes);
    fwrite ("WAVEfmt ", 1, 8, wav);  put32 (16);
    put16 (1);  put16 (2);                // PCM, two channels
    put32 (44100);  put32 (44100 * 4);
    put16 (4);  put16 (16);
    fwrite ("data", 1, 4, wav);  put32 (databytes);
}

static void  audio_close (void)
{
    if (wav != NULL)
    {
        rewind (wav);                     // the sizes are only known now
        put_header ();
        fclose (wav);
        wav  = NULL;
    }
}

//
// audio_open(): create the file, with the first frame's silence
//
void  audio_open (void)
{
    if ((audio_out == NULL) || (wav != NULL) || failed)  return;
    wav  = v32_fopen_out ((const char *) audio_out, "wb");
    if (wav == NULL)
    {
        fprintf (stderr, "[ERROR] could not write the audio file '%s'\n", (const char *) audio_out);
        failed  = 1;
        return;
    }
    put_header ();
    put_block (NULL);
    atexit (audio_close);
}

void  audio_frame (void)
{
    audio_open ();
    if ((wav != NULL) && (databytes < 0xFFFF0000u))
    {
        put_block (spu_frame_samples ());
    }
}
