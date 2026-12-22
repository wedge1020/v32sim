#include "defines.h"

#include "defines.h"

// === NEW: High-resolution timer helper ===
static uint64_t get_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

// === NEW: Frame-based throttling state ===
static uint64_t frame_start_ns = 0;
static uint64_t deadline_ns    = 0;                     // when the frame being run is due to end
#define CYCLES_PER_FRAME V32_CYCLES_PER_FRAME            // 250k cycles: 15 MHz at 60 frames per second
#define FRAME_TIME_NS    (frame_us * 1000ULL)                    // ~16.67ms by default

//
// Pacing and limits (see --frame-us, --fast and --max-frames): frames are due
// frame_us microseconds of real time apart (0 = run as fast as possible); with a frame limit
// the simulator halts when that many frames have been completed
//
uint32_t  frame_us      = 1000000 / V32_FRAMES_PER_SECOND;
uint32_t  max_frames    = 0;       // 0 = no limit
uint8_t   fixed_clock   = 0;       // --fixed-clock
uint32_t  fixed_year    = 2026, fixed_day = 0, fixed_secs = 0;   // days count from 0, as on the console
uint8_t   rng_seed_set  = 0;       // --seed
uint32_t  rng_seed      = 0;
uint32_t  frames_run    = 0;       // frames completed since start
uint8_t   frame_limit   = FALSE;   // set when max_frames was reached

////////////////////////////////////////////////////////////////////////////////////////
//
// cycle_begin(): the console counts an instruction's cycle BEFORE it runs
// (V32Console::RunNextFrame calls Timer.RunNextCycle() and then CPU.RunNextCycle()), so
// the first instruction of a frame reads TIM_CycleCounter = 1 and an instruction that
// raises a hardware error has already been counted.
//
// The counter is a plain port word (any write, forced or not, just stores it), so it is kept
// through a pointer instead of two trips through the port decoder per instruction.
static int32_t  *cyclecounter(void) {
    return (&(*(ioports + ((TIM_CycleCounter & 0x0700) >> 8)))[TIM_CycleCounter & 0x00FF].value.i32);
}

void cycle_begin(void) {
    *cyclecounter() += 1;
}

////////////////////////////////////////////////////////////////////////////////////////
//
// update_cycle(): run after each executed instruction. The frame ends when the cycle
// budget is used up, or when the instruction was a WAIT (it is still counted as a cycle,
// the console just stops running the frame)
//
void update_cycle(void) {
    uint32_t cycles = (uint32_t) *cyclecounter();

    if ((waitflag == TRUE) || (cycles >= CYCLES_PER_FRAME)) {
        update_frame();
    }
}

////////////////////////////////////////////////////////////////////////////////////////
//
// timer_change_frame(): V32Timer::ChangeFrame. The console does this at the START of a
// frame, before the program runs: the cycle counter returns to 0, the frame counter goes
// up (so the first frame runs with TIM_FrameCounter = 1), the clock advances once a second
// and the date once a day. Days are numbered from 0 (tm_yday), as on the console.
//
void timer_change_frame(void) {
    uint32_t value = 0;

    SYSPORTSET(TIM_CycleCounter, 0);

    value = IPORTGET(TIM_FrameCounter) + 1;
    SYSPORTSET(TIM_FrameCounter, value);

    if ((value % 60) == 0) {
        SYSPORTSET(TIM_CurrentTime, IPORTGET(TIM_CurrentTime) + 1);
    }

    if (IPORTGET(TIM_CurrentTime) >= 86400) {
        uint32_t date, year, days, daysinyear;

        SYSPORTSET(TIM_CurrentTime, 0);

        date  = IPORTGET(TIM_CurrentDate) + 1;
        year  = date >> 16;
        days  = date & 0xFFFF;
        daysinyear = ((((year % 4) == 0) && ((year % 100) != 0)) ||
                      ((year % 400) == 0)) ? 366 : 365;
        if (days >= daysinyear) {
            date = (year + 1) << 16;         // new year, back to day 0
        }
        SYSPORTSET(TIM_CurrentDate, date);
    }
}

void update_frame(void) {
    turbo_reset ();                      // a repeating loop is only a loop within one frame
    uint64_t ft_t_enter = ft_now ();
    ft_enter ();
    ////////////////////////////////////////////////////////////////////////////////////
    //
    // --frame-stats: the load of the frame that has just ended (reads ports only)
    //
    framestats_frame ();
    heap_frame ();                       // --heap: the heap at the end of this frame (reads RAM only)
    perf_new_frame ();                   // the GPU/SPU counters of the frame that ended (perfstats.c)
    if (v32trace_on == TRUE)
    {
        v32trace_frame_end ();
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // profiler stats update
    //
    if ((profileflag == TRUE) && (csub != NULL)) {
        csub->CYCLES = csub->CYCLES + (CYCLES_PER_FRAME - csub->COUNT);
        csub->FRAMES = csub->CYCLES / CYCLES_PER_FRAME;
    }

    waitflag = FALSE;  // a WAIT has had its effect: the frame ends here

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // the next frame starts: the console's timer changes frame before the CPU runs again
    //
    timer_change_frame();

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // the memory card: what the program wrote during the frame goes to its file, and
    // what a v32dev host wrote to the mailbox comes in, ready for the next frame
    //
    memc_frame ();

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // update all the ports that require per-frame changes
    //
    shots_frame ();                      // --screenshot-at: the screen as this frame left it
    gputrace_frame ();                   // --gpu-trace / --spu-trace: the frame boundary
    gpu_new_frame ();
    spu_new_frame ();
    update_ioports();

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // frame limit (used by scripted runs)
    //
    if (v32trace_on == TRUE)
    {
        v32trace_frame ();
    }
    frames_run = frames_run + 1;
    if ((max_frames != 0) && (frames_run >= max_frames) && (shots_pending () == FALSE))
    {
        frame_limit  = TRUE;
        haltflag     = TRUE;
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // 'run N' and 'until TEXT' (runctl.c) look at the end of every frame
    //
    runctl_frame ();

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // --input: the scripted gamepad state for the frame that runs next
    //
    padscript_frame ();

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // pacing: frames are due frame_us apart, on a fixed schedule. Sleeping for "what is
    // left of this frame" would add up every late wake-up of the host (milliseconds on
    // macOS), and a host that plays the sound would run short of it.
    //
    uint64_t ft_t_throttle = ft_now ();

    if (frame_us == 0)
    {
        deadline_ns = 0;
    }
    else
    {
        uint64_t now_ns = get_ns();

        // start of the schedule, or too far behind it to catch up (a long frame, the debugger's prompt)
        if (deadline_ns == 0)
            deadline_ns = frame_start_ns + FRAME_TIME_NS;
        else
            deadline_ns = deadline_ns + FRAME_TIME_NS;
        if (now_ns > deadline_ns + 2 * FRAME_TIME_NS)
            deadline_ns = now_ns;
        if (now_ns < deadline_ns)
        {
            uint64_t        wait_ns = deadline_ns - now_ns;
            struct timespec delay   = { .tv_sec = wait_ns / 1000000000ULL, .tv_nsec = wait_ns % 1000000000ULL };

            nanosleep(&delay, NULL);
        }
    }
    {
        uint64_t  ft_t_end  = ft_now ();

        ft_frame (frame_start_ns, ft_t_enter, ft_t_throttle, ft_t_end);
    }
    frame_start_ns = get_ns();
}
