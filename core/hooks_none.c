#ifdef HOOKS_out
FILE  *v32_stdout (void) { return (v32_real_stdout ()); }
FILE  *v32_stderr (void) { return (v32_real_stderr ()); }
#endif
#include "defines.h"
#include "devhost.h"
////////////////////////////////////////////////////////////////////////////////////////
//
// hooks_none.c: hooks that do nothing, a group at a time (see hooks.h): cc -DHOOKS_perf ...
//
////////////////////////////////////////////////////////////////////////////////////////

#ifdef HOOKS_host
void      pace_frame    (uint64_t t) {}
void      profile_frame (void) {}
void      heap_frame    (void) {}
void      runctl_frame  (void) {}
void      debug_unload  (uint32_t page) {}
#endif

#ifdef HOOKS_perf
//
// the few counters v32core.h's v32_get_stats() shows
//
#include "v32core.h"
v32_stats   v32hw_stats;
static int  draws, dropped, clears, textures, last_texture;

void  perf_gpu_draw (int32_t tex, int32_t region, int32_t before, int32_t after)
{
    draws         = draws + 1;
    dropped       = dropped + (((before < 0) || (after < 0)) ? 1 : 0);
    textures      = textures + ((tex != last_texture) ? 1 : 0);
    last_texture  = tex;
}

void  perf_gpu_clear (void)
{
    clears  = clears + 1;
}

void  framestats_frame (void)
{
    int32_t  left  = ioports_ptr (GPU_RemainingPixels) -> value.i32;

    v32hw_stats.frame     = frames_run + 1;
    v32hw_stats.cycles    = ioports_ptr (TIM_CycleCounter) -> value.i32;
    v32hw_stats.pixels    = V32_MAXPIX - ((left < 0) ? 0 : left);
    v32hw_stats.draws     = draws;
    v32hw_stats.dropped   = dropped;
    v32hw_stats.clears    = clears;
    v32hw_stats.textures  = textures;
    v32hw_stats.sounds    = spu_channels_playing ();
    v32hw_stats.waited    = waitflag;
    draws                 = dropped = clears = textures = 0;
}

void      perf_new_frame   (void) {}
void      perf_gpu_command (int32_t c) {}
void      perf_spu_command (int32_t c) {}
void      perf_port_read   (uint16_t p) {}
void      perf_port_write  (uint16_t p) {}
void      perf_memc_access (void) {}
#endif

#ifdef HOOKS_turbo
uint32_t  spin_epoch;
uint8_t   spin_tracking;
void      spin_note_store (word_t *w) {}
void      turbo_reset     (void) {}
#endif

#ifdef HOOKS_trace
uint8_t   v32trace_on;
void      v32trace_power_on  (void) {}
void      v32trace_frame_end (void) {}
void      v32trace_frame     (void) {}
void      v32trace_instr     (uint32_t ip) {}
void      v32trace_cpu_error (int32_t code, uint32_t ip) {}
void      v32trace_write     (void) {}
#endif

#ifdef HOOKS_gputrace
void      gputrace_frame     (void) {}
void      gputrace_write     (uint16_t port, int32_t i, float f) {}
void      gputrace_write_u16 (FILE *f, uint32_t v) {}
void      gputrace_write_u32 (FILE *f, uint32_t v) {}
#endif

#ifdef HOOKS_shots
void      shots_frame     (void) {}
int       shots_pending   (void) { return (FALSE); }
#endif

#ifdef HOOKS_pad
void      padscript_frame (void) {}
#endif

#ifdef HOOKS_audio
void      audio_frame     (void) {}
#endif

#ifdef HOOKS_time
uint64_t  ft_now    (void) { return (0); }
void      ft_gpu    (uint64_t t) {}
void      ft_spu    (uint64_t t) {}
void      ft_enter  (void) {}
#endif

#ifdef HOOKS_state
int       state_wr32 (FILE *f, uint32_t v) { return (-1); }
int       state_rd32 (FILE *f, uint32_t *v) { return (-1); }
#endif

#ifdef HOOKS_v32io
void      v32io_frame (void) {}
#endif

#ifdef HOOKS_devhost
uint8_t   devhost_force;
uint8_t   devhost_configured (void) { return (FALSE); }
uint8_t   devhost_server     (void) { return (FALSE); }
uint8_t   devhost_ok         (void) { return (FALSE); }
uint8_t   devhost_serves     (int c) { return (FALSE); }
int       devhost_types      (uint32_t *t) { return (0); }
void      devhost_start      (void) {}
void      devhost_fail       (void) {}
void      devhost_stop       (void) {}
void      devhost_resync     (void) {}
void      devhost_frame      (void) {}
void      devhost_poll       (int c) {}
void      devhost_describe   (int c, char *s, size_t n) { if (n > 0) s[0] = '\0'; }
#endif
