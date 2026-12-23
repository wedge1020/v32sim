#include "defines.h"

void  init_memory (void)
{
    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Declare and initialize variables
    //
    int32_t  page                           = 0;
    size_t   len                            = 0;
    uint8_t  chk                            = FALSE;

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Allocate the memory device
    //
    len                                     = NUM_MEMORY_PAGES;
    memory                                  = (mem_t *) ralloc (sizeof (mem_t),
                                                                len, FLAG_RETERR | FLAG_ZERO);   // zeroed: 'extra' is set for few pages (OpenBSD fills malloc with junk)

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Verify ralloc() was successful
    //
    if (memory                             == NULL)
    {
        v32_message ("[init_memory] ERROR: failed to allocate memory!\n");
        v32_fatal (MEMORY_ALLOC_FAIL);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Initialize each page
    //
    for (page                               = 0;
         page                              <  NUM_MEMORY_PAGES;
         page                               = page  + 1)
    {
        (memory+page) -> extra      = 0;
        switch (page)
        {
            case V32_PAGE_RAM:  // Vircon32 RAM is 16MB / 4MW
                (memory+page) -> type       = V32_PAGE_RAM;
                (memory+page) -> firstaddr  = RAM_FIRST_ADDR;
                (memory+page) -> size       = 1024 * 1024 * 4;
                (memory+page) -> flag       = FLAG_READ | FLAG_WRITE;
                (memory+page) -> data       = NULL;
                break;

            case V32_PAGE_BIOS:
                (memory+page) -> type       = V32_PAGE_BIOS;
                (memory+page) -> firstaddr  = BIOS_FIRST_ADDR;
                (memory+page) -> size       = 0;     // sized by load_memory() from the ROM header
                (memory+page) -> flag       = FLAG_READ;
                (memory+page) -> data       = NULL;
                break;

            case V32_PAGE_CART:
                (memory+page) -> type       = V32_PAGE_CART;
                (memory+page) -> firstaddr  = CART_FIRST_ADDR;
                (memory+page) -> size       = 0;
                (memory+page) -> flag       = FLAG_READ;
                (memory+page) -> data       = NULL;
                break;

            case V32_PAGE_MEMC:
                (memory+page) -> type       = V32_PAGE_MEMC;
                (memory+page) -> firstaddr  = MEMC_FIRST_ADDR;
                (memory+page) -> size       = 0;     // sized by load_image() when a card is loaded
                (memory+page) -> flag       = FLAG_READ | FLAG_WRITE;
                (memory+page) -> data       = NULL;
                break;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Calculate the memory page last_addr
        //
        (memory+page) -> last_addr          = (memory+page) -> firstaddr;
        (memory+page) -> last_addr         += (memory+page) -> size;

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Check that memory has been allocated for the page
        //
        chk                                 = alloc_memory (page);
        if (chk                            == FALSE)
        {
            continue;
        }
    }
}

uint8_t  alloc_memory (int32_t  page)
{
    size_t   len                            = 0;
    uint8_t  result                         = FALSE;

    if ((page                              >= V32_PAGE_RAM) &&
        (page                              <= V32_PAGE_MEMC))
    {
        ////////////////////////////////////////////////////////////////////////////////
        //
        // determine size of page
        //
        len                                 = (memory+page) -> size + (memory+page) -> extra;

        ////////////////////////////////////////////////////////////////////////////////
        //
        // if pagesize is 0, skip
        //
        if (len                            >  0)
        {
            ////////////////////////////////////////////////////////////////////////////
            //
            // dallocate memory for the page, if it exists
            //
            if ((memory+page) -> data      != NULL)
            {
                free ((memory+page) -> data);
                (memory+page) -> data       = NULL;
            }

            ////////////////////////////////////////////////////////////////////////////
            //
            // allocate memory for the page
            //
            (memory+page)     -> data       = (word_t *) ralloc (sizeof (word_t),
                                                                 len,
                                                                 FLAG_RETERR | FLAG_ZERO);   // RAM starts as zeros, whatever malloc leaves in it
            if ((memory+page) -> data      == NULL)
            {
                v32_message ("[error] failed to allocate for memory page\n");
                v32_fatal (MEMORY_ALLOC_FAIL);
            }

            result                          = TRUE;
        }
    }

    return (result);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// memory_chk(): check that the address being transacted is valid
//
// returns a TRUE or FALSE
//
uint8_t  memory_chk (uint32_t  address, uint8_t  flag, uint8_t  sys_force)
{
    ////////////////////////////////////////////////////////////////////////////////////
    //
    // The memory bus decodes only bits 28-29 of an address as the device and the low 28
    // bits as the address inside it (V32MemoryBus): bits 30 and 31 are ignored, so
    // 0x40000000 is RAM, 0x90000000 is the BIOS, 0xE0000000 the cartridge and -1 is
    // the last word of the memory card's range. There is no "invalid page"; an access
    // is refused only by the device itself (outside its size, or a write to ROM)
    //
    uint32_t  page             = (address & V32_PAGE_MASK) >> 28;
    uint32_t  offset           = (address & 0x0FFFFFFF);
    const mem_t *m             = memory + page;
    uint8_t   attr             = m -> flag;
    uint8_t   result           = TRUE;
    int8_t    error            = ((flag & FLAG_READ) == FLAG_READ) ? ERROR_MEMORY_READ : ERROR_MEMORY_WRITE;

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // report the error, set system error (the texts are only built for a message that
    // will be printed: this function runs for every memory access)
    //
    if ((offset               >= m -> size) ||
        ((sys_force           == FALSE) &&
         (flag                != (flag & attr))))
    {
        if (sys_force         == FALSE)
        {
            if (verbose       != devnull)
            {
                const char  *action  = ((flag & FLAG_READ) == FLAG_READ) ? "read" : "write";
                const char  *type    = (page == V32_PAGE_RAM)  ? "RAM " :
                                       (page == V32_PAGE_BIOS) ? "BIOS" :
                                       (page == V32_PAGE_CART) ? "CART" : "MEMC";

                fprintf (verbose, "[ERROR] invalid %s %s at 0x%.8X\n", type, action, address);
            }
            sys_error          = error;
        }
        result                 = FALSE;
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // memory not loaded (so any access would be an error)
    //
    if (m -> data == NULL)
    {
        if ((result           == TRUE) &&
            (sys_force        == FALSE))
        {
            sys_error          = error;
        }
        result                 = FALSE;
    }

    return (result);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// memory_texel(): a pixel of a ROM texture. Pixels are kept after the program ROM in the
// page's storage but are not part of the CPU-visible memory (the program ROM alone is
// what the console maps), so they are reached by this, not by memory_get()
//
word_t *memory_texel (uint32_t  address)
{
    uint32_t  page   = (address & V32_PAGE_MASK) >> 28;
    uint32_t  offset = (address & 0x0FFFFFFF);

    if ((memory+page) -> data == NULL ||
        offset >= (memory+page) -> size + (memory+page) -> extra)
    {
        return (NULL);
    }
    return ((memory+page) -> data + offset);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// memory_get(): retrieve word_t located at requested memory address
//
// returns a word_t pointer to the requested content
//
word_t *memory_get (uint32_t  address, uint8_t  sys_force)
{
    word_t   *dptr                 = NULL;
    uint32_t  page                 = (address & V32_PAGE_MASK) >> 28;
    uint32_t  offset               = (address & 0x0FFFFFFF);
    uint8_t   check                = FLAG_NONE;
    word_t   *wptr                 = NULL;

    {
        // the common case, without the checks' bookkeeping: inside the page, readable (or forced), loaded
        const mem_t  *m            = memory + page;

        if (__builtin_expect ((offset < m -> size) && (m -> data != NULL) &&
                              ((sys_force == TRUE) || ((m -> flag & FLAG_READ) == FLAG_READ)), 1))
        {
            if ((page == V32_PAGE_MEMC) && (sys_force == FALSE))  perf_memc_access ();
            return (m -> data + offset);
        }
    }
    check                          = memory_chk (address, FLAG_READ, sys_force);
    if (check                     == TRUE)
    {
        if ((page == V32_PAGE_MEMC) && (sys_force == FALSE))  perf_memc_access ();
        dptr                       = (memory+page)  -> data;
        wptr                       = dptr + offset;
    }

    return (wptr);
}

void    memory_set (uint32_t  address, uint32_t  dataword, uint8_t  sys_force)
{
    word_t   *dptr                  = NULL;
    uint32_t  page                  = (address & V32_PAGE_MASK) >> 28;
    uint32_t  offset                = (address & 0x0FFFFFFF);
    uint8_t   check                 = TRUE;

    {
        const mem_t  *m             = memory + page;

        if (__builtin_expect ((page != V32_PAGE_MEMC) && ((m -> flag & FLAG_WRITE) == FLAG_WRITE) && (offset < m -> size) && (m -> data != NULL), 1))
        {
            if (__builtin_expect (spin_tracking == TRUE, 0))  spin_note_store (m -> data + offset);   // turbo.c
            (m -> data + offset) -> i32  = dataword;       // not the memory card (which tracks its writes)
            return;
        }
    }
    check                           = memory_chk (address, FLAG_WRITE, sys_force);
    if (check                      == TRUE)
    {
        dptr                        = (memory+page)  -> data;
        spin_epoch                  = spin_epoch + 1;
        (dptr+offset) -> i32  = dataword;
        if (page                   == V32_PAGE_MEMC)
        {
            memc_touch (offset);      // the card file is saved at the end of the frame
            if (sys_force == FALSE)  { perf_memc_access ();  memc_bell (offset); }
        }
    }
}

void    fmemory_set (uint32_t  address, float  dataword, uint8_t  sys_force)
{
    word_t   *dptr                  = NULL;
    uint32_t  page                  = (address & V32_PAGE_MASK) >> 28;
    uint32_t  offset                = (address & 0x0FFFFFFF);
    uint8_t   check                 = TRUE;

    {
        const mem_t  *m             = memory + page;

        if (__builtin_expect ((page != V32_PAGE_MEMC) && ((m -> flag & FLAG_WRITE) == FLAG_WRITE) && (offset < m -> size) && (m -> data != NULL), 1))
        {
            if (__builtin_expect (spin_tracking == TRUE, 0))  spin_note_store (m -> data + offset);
            (m -> data + offset) -> f32  = dataword;
            return;
        }
    }
    check                           = memory_chk (address, FLAG_WRITE, sys_force);
    if (check                      == TRUE)
    {
        dptr                        = (memory+page)  -> data;
        spin_epoch                  = spin_epoch + 1;
        (dptr+offset) -> f32  = dataword;
        if (page                   == V32_PAGE_MEMC)
        {
            memc_touch (offset);
            if (sys_force == FALSE)  { perf_memc_access ();  memc_bell (offset); }
        }
    }
}
