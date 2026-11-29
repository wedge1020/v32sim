/* btloop.c -- a function called from inside a loop: the backtrace names the frame `main`, not the compiler's loop label
   (__function_main__for_N_start); tests/run_harness_tests.sh. */
#include "video.h"
#include "time.h"
int total;
int add(int a, int b)
{
    return a + b;
}
void main(void)
{
    int i;
    for(i = 0; i < 3; i++)
    {
        total = add(total, i);
        clear_screen(color_black);
        end_frame();
    }
    while(1) end_frame();
}
