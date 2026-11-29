/* forever.c -- a cartridge that never ends: every frame it reads ports (the frame counter, the gamepad) and writes ports
   (the clear color, a draw), for the leak check of tests/run_cli_tests.sh: the peak memory of a long headless run must not grow. */
#include "video.h"
#include "time.h"
#include "input.h"
int sink;
void main(void)
{
    while(1)
    {
        sink = get_frame_counter() + gamepad_left();
        clear_screen(make_color_rgb(sink & 255, 0, 0));
        end_frame();
    }
}
