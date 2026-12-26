#include "defines.h"
#include "v32pack.h"

////////////////////////////////////////////////////////////////////////////////////////
//
// load.c: BIOS, cartridge and memory card images. load_image() puts an image that is in memory
// into the machine; load_memory() reads the file first. Both return FALSE, with the reason
// given to v32_message(), when the image is not acceptable.
//
////////////////////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////////////////////
//
// le32(): the little endian word at a byte offset of the image (0 past its end)
//
static uint32_t  le32 (const uint8_t *data, size_t size, uint64_t pos)
{
    if (pos + 4 > size)
    {
        return (0);
    }
    data  = data + pos;
    return ((uint32_t) data[0] | ((uint32_t) data[1] << 8) | ((uint32_t) data[2] << 16) | ((uint32_t) data[3] << 24));
}

#define  ROM_HEADER   128          // bytes

////////////////////////////////////////////////////////////////////////////////////////
//
// rom_fail(): report a malformed BIOS or cartridge file
//
static uint8_t  rom_fail (const char *filename, const char *what, const char *msg)
{
    v32_message ("[ERROR:ROM] cannot load %s '%s': %s\n", what, filename, msg);
    return (FALSE);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// rom_check(): validate a BIOS or cartridge file the way the console does before it
// loads one (V32Console::LoadBios/LoadCartridge): file and header sanity, section
// layout, program ROM size limits, and the signature and limits of every texture and
// sound. Returns the counts that size the page: program ROM words, number of textures
// and sounds, and the total pixels of all textures.
//
// The console reads sections without noticing a file that ends early, so a ROM whose
// sections do not fit its own file is accepted there (with whatever the read left in
// memory); here it is refused, as there is nothing sensible to run.
//
static uint8_t  rom_check (const uint8_t *data, size_t filebytes, const char *filename, uint32_t page,
                           uint32_t *nwords, uint32_t *ntex, uint32_t *nsnd, uint32_t *texwords)
{
    const char *what      = (page == V32_PAGE_BIOS) ? "BIOS" : "cartridge";
    uint64_t    pos       = 0;
    uint32_t    words     = 0;
    uint32_t    total     = 0;
    uint32_t    i         = 0;
    uint32_t    w[8];

    if ((filebytes % 4) != 0)
    {
        return (rom_fail (filename, what, "Incorrect V32 file format (file size must be a multiple of 4)"));
    }
    if (filebytes < ROM_HEADER)
    {
        return (rom_fail (filename, what, "Incorrect V32 file format (file is too small)"));
    }

    if (memcmp (data, (page == V32_PAGE_BIOS) ? "V32-CART" : "V32-BIOS", 8) == 0)
    {
        return (rom_fail (filename, what, (page == V32_PAGE_BIOS)
                ? "Input V32 ROM cannot be loaded as a BIOS (is it a cartridge instead)"
                : "Input V32 ROM cannot be loaded as a cartridge (is it a BIOS instead)"));
    }
    if (memcmp (data, (page == V32_PAGE_BIOS) ? "V32-BIOS" : "V32-CART", 8) != 0)
    {
        return (rom_fail (filename, what, "Incorrect V32 file format (file does not have a valid signature)"));
    }
    if ((le32 (data, filebytes, 8) > 1) || (le32 (data, filebytes, 12) > 0))     // Vircon version 1.0
    {
        return (rom_fail (filename, what, "made for a more recent version of Vircon32. Please use an updated simulator"));
    }

    for (i = 0; i < 8; i = i + 1)       // words 22..29: textures, sounds, three sections
    {
        w[i] = le32 (data, filebytes, (uint64_t) (22 + i) * 4);
    }
    *ntex = w[0];
    *nsnd = w[1];

    if (page == V32_PAGE_BIOS)
    {
        if (w[0] != 1)
        {
            return (rom_fail (filename, what, "A BIOS video rom should have exactly 1 texture"));
        }
        if (w[1] != 1)
        {
            return (rom_fail (filename, what, "A BIOS audio rom should have exactly 1 sound"));
        }
    }
    else
    {
        if (w[0] > 256)
        {
            return (rom_fail (filename, what, "Video ROM contains too many textures (Vircon GPU only allows up to 256)"));
        }
        if (w[1] > 1024)
        {
            return (rom_fail (filename, what, "Audio ROM contains too many sounds (Vircon SPU only allows up to 1024)"));
        }
    }
    if (w[2] != ROM_HEADER)
    {
        return (rom_fail (filename, what, "Incorrect V32 file format (program ROM is not located after file header)"));
    }
    if (w[4] != (uint32_t) (w[2] + w[3]))
    {
        return (rom_fail (filename, what, "Incorrect V32 file format (video ROM is not located after program ROM)"));
    }
    if (w[6] != (uint32_t) (w[4] + w[5]))
    {
        return (rom_fail (filename, what, "Incorrect V32 file format (audio ROM is not located after video ROM)"));
    }
    if (filebytes != (uint32_t) (w[6] + w[7]))
    {
        return (rom_fail (filename, what, "Incorrect V32 file format (file size does not match indicated ROM contents)"));
    }

    // program ROM: "V32-VBIN", number of words, the words
    pos = ROM_HEADER;
    if ((pos + 12 > filebytes) || (le32 (data, filebytes, pos) != 0x2D323356) || (le32 (data, filebytes, pos + 4) != 0x4E494256))
    {
        return (rom_fail (filename, what, (page == V32_PAGE_BIOS) ? "BIOS binary does not have a valid signature"
                                                                  : "Cartridge binary does not have a valid signature"));
    }
    words = le32 (data, filebytes, pos + 8);
    if ((words < 1) || (words > ((page == V32_PAGE_BIOS) ? 1024U * 1024U : 128U * 1024U * 1024U)))
    {
        return (rom_fail (filename, what, (page == V32_PAGE_BIOS)
                ? "BIOS binary does not have a correct size (from 1 word up to 1M words)"
                : "Cartridge program ROM does not have a correct size (from 1 word up to 128M words)"));
    }
    pos = pos + 12 + (uint64_t) words * 4;
    if (pos > filebytes)
    {
        return (rom_fail (filename, what, "Unexpected end of file reading the program ROM"));
    }

    // video ROM: "V32-VTEX", width, height, then width*height pixels; each way up to 1024
    *texwords = 0;
    for (i = 0; i < w[0]; i = i + 1)
    {
        uint32_t  wide = 0;
        uint32_t  high = 0;

        if ((pos + 16 > filebytes) || (le32 (data, filebytes, pos) != 0x2D323356) || (le32 (data, filebytes, pos + 4) != 0x58455456))
        {
            return (rom_fail (filename, what, (page == V32_PAGE_BIOS) ? "BIOS texture does not have a valid signature"
                                                                      : "Cartridge texture does not have a valid signature"));
        }
        wide = le32 (data, filebytes, pos + 8);
        high = le32 (data, filebytes, pos + 12);
        if ((wide < 1) || (wide > 1024) || (high < 1) || (high > 1024))
        {
            return (rom_fail (filename, what, (page == V32_PAGE_BIOS)
                    ? "BIOS texture does not have correct dimensions (from 1x1 up to 1024x1024 pixels)"
                    : "Cartridge texture does not have correct dimensions (1x1 up to 1024x1024 pixels)"));
        }
        pos = pos + 16 + (uint64_t) wide * high * 4;
        if (pos > filebytes)
        {
            return (rom_fail (filename, what, "Unexpected end of file reading a texture"));
        }
        *texwords = *texwords + wide * high;
    }

    // audio ROM: "V32-VSND", number of samples, the samples
    for (i = 0; i < w[1]; i = i + 1)
    {
        uint32_t  samples = 0;
        uint32_t  limit   = (page == V32_PAGE_BIOS) ? 1024U * 1024U : 256U * 1024U * 1024U;

        if ((pos + 12 > filebytes) || (le32 (data, filebytes, pos) != 0x2D323356) || (le32 (data, filebytes, pos + 4) != 0x444E5356))
        {
            return (rom_fail (filename, what, (page == V32_PAGE_BIOS) ? "BIOS sound does not have a valid signature"
                                                                      : "Cartridge sound does not have a valid signature"));
        }
        samples = le32 (data, filebytes, pos + 8);
        if ((samples < 1) || (samples > limit))
        {
            return (rom_fail (filename, what, (page == V32_PAGE_BIOS)
                    ? "BIOS sound does not have a correct length (from 1 up to 1M samples)"
                    : "Cartridge sound does not have correct length (1 up to 256M samples)"));
        }
        total = total + samples;
        if ((page == V32_PAGE_CART) && ((total > limit) || (total < samples)))
        {
            return (rom_fail (filename, what, "Cartridge sounds contain too many total samples (Vircon SPU only allows up to 256M total samples)"));
        }
        pos = pos + 12 + (uint64_t) samples * 4;
        if (pos > filebytes)
        {
            return (rom_fail (filename, what, "Unexpected end of file reading a sound"));
        }
    }

    *nwords = words;
    return (TRUE);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// load_words(): copy N little endian words into a page, from word FIRST on, adding them to
// the page's checksum
//
static void  load_words (uint32_t  page, uint32_t  first, const uint8_t *data, size_t size, uint64_t pos, uint32_t  n)
{
    word_t   *to   = (memory+page) -> data + first;
    uint32_t  sum  = (memory+page) -> checksum;
    uint32_t  i    = 0;

    for (i = 0; i < n; i = i + 1)
    {
        to[i].raw  = le32 (data, size, pos + (uint64_t) i * 4);
        sum        = sum + to[i].raw;
    }
    (memory+page) -> checksum  = sum;
}

////////////////////////////////////////////////////////////////////////////////////////
//
// load_card(): a memory card image must carry the V32-MEMC signature (2 words) followed by
// exactly 262144 words. NAME is its file: from now on the controller keeps the file in step
// (and may find that the card carries a live v32dev mailbox)
//
static uint8_t  load_card (const char *name, const uint8_t *data, size_t size)
{
    if ((le32 (data, size, 0) != MEMC_SIGNATURE0) || (le32 (data, size, 4) != MEMC_SIGNATURE1))
    {
        v32_message ("[ERROR:MEMC] '%s' is not a V32-MEMC memory card file\n", name);
        return (FALSE);
    }
    if (size != (2 + MEMC_WORDS) * 4)
    {
        v32_message ("[ERROR:MEMC] '%s' has the wrong size for a memory card (expected %u bytes)\n",
                     name, (uint32_t) ((2 + MEMC_WORDS) * 4));
        return (FALSE);
    }
    (memory+V32_PAGE_MEMC) -> size       = MEMC_WORDS;
    (memory+V32_PAGE_MEMC) -> last_addr  = (memory+V32_PAGE_MEMC) -> firstaddr + MEMC_WORDS;
    (memory+V32_PAGE_MEMC) -> checksum   = 0;
    alloc_memory (V32_PAGE_MEMC);
    load_words (V32_PAGE_MEMC, 0, data, size, 8, MEMC_WORDS);
    SYSPORTSET(MEM_Connected, TRUE);
    DPRINTF(debug, "[LOAD:MEMC] %u words\n", (uint32_t) MEMC_WORDS);
    memc_attach (name);
    return (TRUE);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// load_image(): put a BIOS, cartridge or memory card into the machine. A BIOS or cartridge is
// validated as the console does. Its page is as large as the program ROM (the CPU sees nothing
// past it); the texture pixels are kept beyond that, outside the addressable range. The sounds
// belong to the SPU (see spu.c).
//
uint8_t  load_image (uint32_t  page, const char *name, const uint8_t *data, size_t size)
{
    uint32_t  words     = 0;
    uint32_t  ntex      = 0;
    uint32_t  nsnd      = 0;
    uint32_t  texwords  = 0;
    uint32_t  offset    = 0;
    uint32_t  i         = 0;
    uint32_t  n         = 0;
    uint64_t  pos       = 0;
    vtex_t   *tex       = NULL;

    gpu_flush ();                       // queued draws refer to the textures about to be replaced
    if (page == V32_PAGE_MEMC)
    {
        return (load_card (name, data, size));
    }
    if (v32pack_is (data, size))        // a compressed one: from here on, the ROM it was made from
    {
        const char *why       = NULL;
        size_t      whole     = 0;
        uint8_t     result    = FALSE;
        uint64_t    total     = 0;
        static v32pack_late  late[V32PACK_SOUNDS];           // long sounds of a cartridge: the SPU expands them as it plays them
        uint8_t    *expanded  = v32pack_expand_most (data, size, &whole, &why, (page == V32_PAGE_CART) ? late : NULL);

        if (expanded == NULL)
        {
            return (rom_fail (name, (page == V32_PAGE_BIOS) ? "BIOS" : "cartridge", why));
        }
        for (i = 0; (page == V32_PAGE_CART) && (i < V32PACK_SOUNDS); i = i + 1)
        {
            total  = total + late[i].samples;
        }
        if (total > 256u * 1024 * 1024)
        {
            free (expanded);
            return (rom_fail (name, "cartridge", "Cartridge sounds contain too many total samples (Vircon SPU only allows up to 256M total samples)"));
        }
        result  = load_image (page, name, expanded, whole);
        free (expanded);
        for (i = 0; result && (page == V32_PAGE_CART) && (i < V32PACK_SOUNDS); i = i + 1)
        {
            if (late[i].method != V32PACK_STORED)
            {
                spu_sound_late ((int32_t) i, late[i].samples, late[i].method, data + late[i].at, late[i].size);
            }
        }
        return (result);
    }
    if (rom_check (data, size, name, page, &words, &ntex, &nsnd, &texwords) == FALSE)
    {
        return (FALSE);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // the program ROM
    //
    (memory+page) -> size       = words;
    (memory+page) -> extra      = texwords;
    (memory+page) -> last_addr  = (memory+page) -> firstaddr + words;
    (memory+page) -> checksum   = 0;
    alloc_memory (page);
    pos     = ROM_HEADER + 12;
    load_words (page, 0, data, size, pos, words);
    pos     = pos + (uint64_t) words * 4;
    offset  = words;

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // the textures, each with up to 4096 regions: cart_vtex is an array (NULL for a cartridge
    // without textures), the BIOS has one
    //
    tex     = (vtex_t *) ralloc (sizeof (vtex_t), ntex, FLAG_ZERO);
    if (tex != NULL)
    {
        tex -> qty  = ntex;
    }
    for (i = 0; i < ntex; i = i + 1)
    {
        (tex+i) -> region  = (region_t *) ralloc (sizeof (region_t), V32_REGIONS_PER_TEXTURE, FLAG_ZERO);
        (tex+i) -> wide    = le32 (data, size, pos + 8);
        (tex+i) -> high    = le32 (data, size, pos + 12);
        (tex+i) -> size    = (tex+i) -> wide * (tex+i) -> high;
        (tex+i) -> offset  = (page << 28) | offset;
        load_words (page, offset, data, size, pos + 16, (tex+i) -> size);
        offset             = offset + (tex+i) -> size;
        pos                = pos + 16 + (uint64_t) (tex+i) -> size * 4;
    }
    if (page == V32_PAGE_CART)
    {
        cart_vtex  = tex;
        SYSPORTSET(CAR_NumberOfTextures, ntex);
        SYSPORTSET(CAR_NumberOfSounds,   nsnd);
        SYSPORTSET(CAR_Connected,        TRUE);
        SYSPORTSET(CAR_ProgramROMSize,   words);
        spu_cart_insert (nsnd);
    }
    else
    {
        bios_vtex  = tex;
    }
    DPRINTF(debug, "[LOAD:%s] #vtex: %u, #vsnd: %u, romsize: 0x%.8X\n",
                    (page == V32_PAGE_CART) ? "CART" : "BIOS", ntex, nsnd, words);

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // the sounds: a V32-VSND header (signature, number of samples), then the samples
    //
    for (i = 0; i < nsnd; i = i + 1)
    {
        uint32_t   nsamples  = le32 (data, size, pos + 8);
        uint32_t  *samples   = (uint32_t *) ralloc (sizeof (uint32_t), nsamples, FLAG_NONE);

        for (n = 0; n < nsamples; n = n + 1)
        {
            samples[n]  = le32 (data, size, pos + 12 + (uint64_t) n * 4);
        }
        pos  = pos + 12 + (uint64_t) nsamples * 4;
        DPRINTF(debug, "[LOAD:VSND] sound #%u: %u samples\n", i, nsamples);
        spu_sound_load ((page == V32_PAGE_BIOS) ? -1 : (int32_t) i, nsamples, samples);
    }
    return (TRUE);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// load_memory(): load an image from a file. A file that cannot be read ends the program
//
uint8_t  load_memory (uint32_t  page, int8_t *filename)
{
    FILE     *fptr    = NULL;
    uint8_t  *data    = NULL;
    long      size    = 0;
    uint8_t   result  = FALSE;

    if (filename == NULL)
    {
        gpu_flush ();
        return (FALSE);
    }
    fptr  = fopen ((char *) filename, "rb");
    if (fptr == NULL)
    {
        v32_message ("[ERROR] Could not open '%s' for reading\n", filename);
        v32_fatal   (FILE_OPEN_ERROR);
    }
    if ((fseek (fptr, 0, SEEK_END) != 0) || ((size = ftell (fptr)) < 0) || (fseek (fptr, 0, SEEK_SET) != 0))
    {
        v32_message ("[ERROR] Unable to obtain the size of '%s'\n", filename);
        v32_fatal   (FILE_POSITION_ERROR);
    }
    data  = (uint8_t *) ralloc (1, (size_t) size + 1, FLAG_NONE);
    if (fread (data, 1, (size_t) size, fptr) != (size_t) size)
    {
        v32_message ("[ERROR] Unexpected end of file reading '%s'\n", filename);
        v32_fatal   (FILE_POSITION_ERROR);
    }
    fclose (fptr);
    result  = load_image (page, (const char *) filename, data, (size_t) size);
    rfree (data);
    return (result);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// unload_memory(): unload data files from memory
//
uint8_t  unload_memory (uint32_t  page)
{
    gpu_flush ();
    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Declare and initialize variables
    //
    int32_t   index                 = 0;
    uint8_t   result                = TRUE;

    switch (page)
    {
        case V32_PAGE_BIOS:
            if (bios_vtex != NULL)
            {
                rfree (bios_vtex -> region);
                rfree (bios_vtex);
                bios_vtex = NULL;
            }
            break;

        case V32_PAGE_CART:
            SYSPORTSET(CAR_Connected,        FALSE);
            SYSPORTSET(CAR_NumberOfTextures, 0);
            SYSPORTSET(CAR_NumberOfSounds,   0);
            SYSPORTSET(CAR_ProgramROMSize,   0);
            spu_cart_remove ();
            if (cart_vtex != NULL) // a CART without textures has no cart_vtex
            {
                for (index          = 0;
                     index         <  cart_vtex -> qty;
                     index          = index + 1)
                {
                    rfree ((cart_vtex+index) -> region);
                }
                rfree (cart_vtex);
                cart_vtex           = NULL;
            }
            break;

        case V32_PAGE_MEMC:
            memc_detach ();        // write MEMC data back to its file
            SYSPORTSET(MEM_Connected,        FALSE);
            break;

        default:
            DPRINTF(verbose, "[unload_memory] invalid page %u specified\n", page);
            result                  = FALSE;
            break;
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // If a valid unload transaction, clear the allocated memory and reset the
    // page attributes to reflect the unloaded state
    //
    if (result                     == TRUE)
    {
        rfree ((memory+page) -> data);
        (memory+page) -> data       = NULL;
        (memory+page) -> size       = 0;
        (memory+page) -> extra      = 0;
        (memory+page) -> last_addr  = (memory+page) -> firstaddr;
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // what the debugger knows about the page (labels, debug files) goes with it
    //
    debug_unload (page);

    return (result);
}
