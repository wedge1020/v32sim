#include "defines.h"
#include <stdarg.h>
#ifdef V32_DEBUGLIB
void  v32dbg_note_stats (void);                          // simlib.c
#endif
////////////////////////////////////////////////////////////////////////////////////////
//
// corehooks.c: the simulator's side of core/hooks.h, as far as it is not in the file of the
// tool concerned (perfstats.c, turbo.c, v32trace.c, gputrace.c, shots.c, ...)
//
////////////////////////////////////////////////////////////////////////////////////////

#ifndef V32_DEBUGLIB                                     // there, they are v32core.c's
void  v32_message (const char *format, ...)
{
    va_list  args;

    va_start (args, format);
    vfprintf (stderr, format, args);
    va_end (args);
}

_Noreturn void  v32_fatal (int status)
{
    exit (status);
}
#endif

//
// profile_frame(): the subroutine being run has used another frame
//
void  profile_frame (void)
{
#ifdef V32_DEBUGLIB
    v32dbg_note_stats ();
#endif
    if ((profileflag == TRUE) && (csub != NULL)) {
        csub->CYCLES = csub->CYCLES + (V32_CYCLES_PER_FRAME - csub->COUNT);
        csub->FRAMES = csub->CYCLES / V32_CYCLES_PER_FRAME;
    }
}

//
// debug_unload(): a ROM has been taken out: its labels and debug files go too
//
void  debug_unload (uint32_t page)
{
    linked_l  *ltmp   = NULL;
    linked_l  *ltmp2  = NULL;

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // clear the established labels and offsets from the label list pertaining to
    // the page just unloaded
    //
    if ((page                      == V32_PAGE_BIOS) ||
        (page                      == V32_PAGE_CART))
    {
        ltmp                        = lpoint;
        while (ltmp                != NULL)
        {
            ////////////////////////////////////////////////////////////////////////////
            //
            // if the node pertains to the unloaded page, grab and free it
            //
             if (ltmp -> type       == page)   
            {
                ltmp2               = ltmp;
                ltmp                = ltmp -> next;
                ltmp2               = list_grab (&lpoint, ltmp2);
                rfree (ltmp2);
            }
            else
            {
                ltmp                = ltmp -> next;
            }
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // if a BIOS ASM debug file was specified, clear it
        //
        if ((biosasmdebug          != NULL) &&
            (page                  == V32_PAGE_BIOS))
        {
            rfree (biosasmdebug);
            biosasmdebug            = NULL;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // if a CART ASM debug file was specified, clear it
        //
        if ((cartasmdebug          != NULL) &&
            (page                  == V32_PAGE_CART))
        {
            rfree (cartasmdebug);
            cartasmdebug            = NULL;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // if a BIOS C debug file was specified, clear it
        //
        if ((bioscdebug            != NULL) &&
            (page                  == V32_PAGE_BIOS))
        {
            rfree (bioscdebug);
            bioscdebug              = NULL;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // if a CART C debug file was specified, clear it
        //
        if ((cartcdebug            != NULL) &&
            (page                  == V32_PAGE_CART))
        {
            rfree (cartcdebug);
            cartcdebug              = NULL;
        }
    }
}
