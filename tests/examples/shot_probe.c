// v32shot probe (tests/run_harness_tests.sh): the screen colour tells what the cartridge sees.
//   red channel   gamepad 0 button A is pressed (so: gamepad 0 is connected)
//   green channel the clock reads 12:xx and day 100 (V32_FIXED_TIME / --fixed-time start the console clock there)
#include "video.h"
#include "time.h"
#include "input.h"

int main (void)
{
    while (1)
    {
        int  r  = (gamepad_button_a () > 0) ? 255 : 0;
        int  g  = (((get_time () / 60) == 720) && ((get_date () & 0xFFFF) == 100)) ? 255 : 0;

        clear_screen (make_color_rgba (r, g, 0, 255));
        end_frame ();
    }
}
