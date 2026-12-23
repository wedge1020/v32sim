#ifndef  _HOOKS_H
#define  _HOOKS_H
////////////////////////////////////////////////////////////////////////////////////////
//
// hooks.h: what the hardware in core/ calls that is not hardware. A program that uses the core
// links something for each of them: v32sim has its tools (statistics, traces, screenshots, the
// debugger's labels); for the rest there is hooks_none.c, built once per group below and put in
// the library libv32core.a, where the linker takes a group from only if the program lacks it.
//
////////////////////////////////////////////////////////////////////////////////////////

// always the program's own (v32core.c has them for hosts that use its interface)
void      v32_message (const char *, ...);               // an error or warning, one line, for the user
_Noreturn void  v32_fatal (int);                         // the core cannot go on: does not return

// HOOKS_out: where what is printed goes (inc/simout.h; libraries only)
//   FILE *v32_stdout (void), *v32_stderr (void)

// HOOKS_host: the end of a frame, and what the debugger keeps about a ROM
void      pace_frame     (uint64_t);                      // wait until the next frame is due; argument: ft_now() at its start
void      profile_frame  (void);                          // the subroutine profiler
void      heap_frame     (void);                          // --heap
void      runctl_frame   (void);                          // 'run N' and 'until TEXT'
void      debug_unload   (uint32_t);                      // the ROM of a page is gone: its labels and debug files too

// HOOKS_perf: counters of what the program does
void      framestats_frame (void);                        // a frame has ended: the ports still show its load
void      perf_new_frame   (void);
void      perf_gpu_draw    (int32_t, int32_t, int32_t, int32_t);   // texture, region, pixels left before and after
void      perf_gpu_clear   (void);
void      perf_gpu_command (int32_t);
void      perf_spu_command (int32_t);
void      perf_port_read   (uint16_t);
void      perf_port_write  (uint16_t);
void      perf_memc_access (void);

// HOOKS_turbo: the detection of loops that only wait
extern uint32_t  spin_epoch;                              // bumped by anything a repeating loop could not repeat over
extern uint8_t   spin_tracking;                           // a snapshot is live: stores are reported
void      spin_note_store  (word_t *);                    // a store is about to change this word
void      turbo_reset      (void);

// HOOKS_trace: V32TRACE (v32trace.c)
extern uint8_t   v32trace_on;
void      v32trace_power_on  (void);                      // v32core.h's hosts: a new session, if one is asked for
void      v32trace_frame_end (void);                      // a frame has ended
void      v32trace_frame     (void);                      // ...and the next is about to start; may restart the cartridge
void      v32trace_instr     (uint32_t);                  // the instruction at this address is about to run
void      v32trace_cpu_error (int32_t, uint32_t);
void      v32trace_write     (void);

// HOOKS_gputrace: --gpu-trace and --spu-trace
void      gputrace_frame     (void);
void      gputrace_write     (uint16_t, int32_t, float);
void      gputrace_write_u16 (FILE *, uint32_t);
void      gputrace_write_u32 (FILE *, uint32_t);

// HOOKS_shots, HOOKS_pad, HOOKS_audio
void      shots_frame     (void);                         // the screen as this frame left it
int       shots_pending   (void);                         // a requested picture is still to come (--max-frames waits)
void      padscript_frame (void);                         // set the gamepads for the next frame
void      audio_frame     (void);                         // a frame of sound has been mixed

// HOOKS_time: where the simulator's own time goes
uint64_t  ft_now    (void);
void      ft_gpu    (uint64_t);
void      ft_spu    (uint64_t);
void      ft_enter  (void);

// HOOKS_state: save states
int       state_wr32 (FILE *, uint32_t);
int       state_rd32 (FILE *, uint32_t *);

// HOOKS_v32io: keyboard, mouse (v32io.c, v32mouse.c). HOOKS_devhost: storage, serial (devhost.h, devhost.c)
void      v32io_frame (void);
#endif
