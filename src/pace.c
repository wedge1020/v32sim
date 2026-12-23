#include "defines.h"

////////////////////////////////////////////////////////////////////////////////////////
//
// pace.c: the simulator's real-time pacing. Frames are due frame_us microseconds apart (see
// --frame-us and --fast; 0 = run as fast as possible), on a fixed schedule. Sleeping for "what
// is left of this frame" would add up every late wake-up of the host (milliseconds on macOS),
// and a host that plays the sound would run short of it.
//
////////////////////////////////////////////////////////////////////////////////////////

#define FRAME_TIME_NS    (frame_us * 1000ULL)            // ~16.67ms by default

uint32_t         frame_us       = 1000000 / V32_FRAMES_PER_SECOND;

static uint64_t  frame_start_ns = 0;
static uint64_t  deadline_ns    = 0;                     // when the frame being run is due to end

static uint64_t  get_ns (void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

//
// pace_frame(): called by update_frame() when the frame is done; ft_t_enter is when it began
// its work (--time-breakdown)
//
void  pace_frame (uint64_t ft_t_enter)
{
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
