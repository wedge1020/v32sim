#include "defines.h"
#ifndef V32_NO_READLINE
#include <readline/readline.h>
#include <readline/history.h>
#endif
#include "command.h"

#ifdef _WIN32
// getline(), which Windows' C library does not have
static ssize_t  getline (char **line, size_t *cap, FILE *f)
{
    size_t  n  = 0;
    int     c  = 0;

    while ((c = fgetc (f)) != EOF)
    {
        if ((*line == NULL) || (n + 2 > *cap))
        {
            size_t  room  = (*cap < 128) ? 256 : *cap * 2;
            char   *more  = realloc (*line, room);

            if (more == NULL)  return (-1);
            *line  = more;
            *cap   = room;
        }
        (*line)[n++]  = (char) c;
        if (c == '\n')  break;
    }
    if (n == 0)  return (-1);
    (*line)[n]  = '\0';
    return ((ssize_t) n);
}
#endif

#ifdef V32_NO_READLINE
////////////////////////////////////////////////////////////////////////////////////////
//
// A build without GNU readline (make NO_READLINE=1, for a system where its headers cannot
// be had): the prompt is written and a line is read plainly from standard input. No line
// editing, no history; everything else behaves as with readline. Returns a malloc'd line
// (without its newline), or NULL at the end of the input.
//
static char *readline (const char *prompt)
{
    static char   *line  = NULL;
    static size_t  cap   = 0;
    ssize_t        got   = 0;

    if (prompt != NULL)  fputs (prompt, stdout);
    fflush (stdout);
    got  = getline (&line, &cap, stdin);
    if (got < 0)  return (NULL);
    while ((got > 0) && ((line[got-1] == '\n') || (line[got-1] == '\r')))
    {
        got  = got - 1;
        line[got]  = '\0';
    }
    return (strdup (line));
}
#define add_history(x)  ((void) 0)
#endif

uint8_t *get_input (FILE *fptr, const uint8_t *prompt)
{
    ////////////////////////////////////////////////////////////////////////////////
    //
    // declare and initialize variables
    //
    size_t   input_length  = 0;
    uint8_t *input_string  = NULL;

    ////////////////////////////////////////////////////////////////////////////////
    //
    // Batch mode (--batch): the commands are read plainly from the file: no prompt, no
    // echo, no history, no colors; blank lines are skipped (they would otherwise
    // repeat the previous action); the end of the input quits
    //
    if (batchflag         == TRUE)
    {
        static char   *line   = NULL;
        static size_t  cap    = 0;
        ssize_t        got    = 0;

        while ((got = getline (&line, &cap, fptr)) >= 0)
        {
            while ((got > 0) && ((line[got-1] == '\n') || (line[got-1] == '\r')))
            {
                got = got - 1;
                line[got] = '\0';
            }
            if (got > 0)
            {
                return ((uint8_t *) strdup (line));
            }
        }
        action             = INPUT_QUIT;
        return (NULL);
    }

    ////////////////////////////////////////////////////////////////////////////////
    //
    // If colors are enabled, highlight the decoded instruction
    //
    if (colorflag         == TRUE)
    {
        fprintf (stdout, "\e[1;32m");
    }

    ////////////////////////////////////////////////////////////////////////////////
    //
    // obtain input (via readline)
    //
    input_string           = readline (prompt);

    if (input_string      == NULL)
    {
        action             = INPUT_QUIT;
        return (NULL);
    }

    ////////////////////////////////////////////////////////////////////////////////
    //
    // If colors are enabled, complete the highlight the decoded instruction
    //
    if (colorflag         == TRUE)
    {
        fprintf (stdout, "\e[m");
    }

    ////////////////////////////////////////////////////////////////////////////////
    //
    // if the line is not empty, add it to the readline history
    //
    input_length           = strlen (input_string);
    if (input_length      >  0)
    {
        add_history (input_string);
    }

    ////////////////////////////////////////////////////////////////////////////////
    //
    // display what was input
    //
    DPRINTF(debug, "[get_input] input_string: \"%s\" (input_length: %lu)\n",
                    input_string, input_length);

    if (input_length      == 0)
    {
        action             = INPUT_NONE;
    }

    return (input_string);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// command_line(): next line of the -C command file, served by prompt() exactly as if
// it had been typed (so the instruction at the prompt has been fetched, and `step`,
// `next` and `continue` act); NULL when there is none (left), after which the prompt
// reads the terminal
//
static FILE *cmdfp                      = NULL;     // the open -C file, shared by load_command() (-r) and command_line() (the prompt)

static uint8_t *command_line (void)
{
    uint8_t      line[1024];
    size_t       len                    = 0;

    if ((cmdfp == NULL) && (commandfile != NULL))
    {
        command_started                 = TRUE;     // from now on the prompt owns the file: a `continue` must not make main() run it again
        cmdfp                           = fopen (commandfile, "r");
        if (cmdfp                      == NULL)
        {
            fprintf (stderr, "[ERROR] Could not open '%s' for reading!\n", commandfile);
            exit (1);
        }
    }
    while ((cmdfp != NULL) && (fgets ((char *) line, sizeof (line), cmdfp) != NULL))
    {
        len                             = strlen ((char *) line);
        if ((len > 0) && (line[len - 1] == '\n'))
        {
            line[len - 1]               = '\0';
        }
        if (line[0] != '\0')
        {
            return ((uint8_t *) strdup ((char *) line));
        }
    }
    if (cmdfp                          != NULL)
    {
        fclose (cmdfp);
        cmdfp                           = NULL;
    }
    commandfile                         = NULL;

    return (NULL);
}

static uint8_t    lastaction            = INPUT_INIT;

uint8_t  prompt (uint32_t  word)
{
    static uint8_t   *input             = NULL;

    v32io_term_suspend ();      // the prompt takes the host terminal back (if v32kbd had it)
    runctl_reset ();            // a 'run N' or 'until' that did not finish is over

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Display the prompt and obtain input
    //
    if (input                          != NULL)
    {
        free (input);
    }

    input                               = command_line ();
    if (input                          == NULL)
    {
        input                           = get_input (stdin, "v32sim> ");
    }

    if (input                          == NULL)
    {
        action                          = INPUT_QUIT;
        lastaction                      = INPUT_QUIT;
        return (2);
    }
    return (prompt_line (input, word));
}

//
// prompt_line(): a command, at the instruction 'word'. TRUE: the CPU moves on; FALSE: another command is wanted;
// 2: quit
//
uint8_t  prompt_line (uint8_t *input, uint32_t  word)
{
    int32_t    value                    = 0;
    uint8_t    processflag              = FALSE;

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // an empty line repeats the previous action (eg: hit Enter to keep stepping);
    // anything else is parsed (flex/bison) and executed by process_command(), which
    // leaves `action` set to what must happen next: INPUT_INIT for the commands that
    // do not move the CPU, otherwise step/next/continue/ignore/quit
    //
    if (*input                         == '\0')
    {
        action                          = lastaction;
    }
    else
    {
        process_command (input);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // a 'next' over a CALL that was cut short (a breakpoint inside the call, a watchpoint,
    // Ctrl-C) must not leave its return address armed: any command that moves the CPU
    // forgets it, and INPUT_NEXT below sets a new one
    //
    if ((action == INPUT_IGNORE) || (action == INPUT_CONTINUE) || (action == INPUT_STEP) ||
        (action == INPUT_NEXT)   || (action == INPUT_SRCSTEP))
    {
        seek_word                       = 0xFFFFFFFF;
    }

    switch (action)
    {
        case INPUT_IGNORE:
            ignoreflag                  = TRUE;   // skip the current instruction
            // fall through: then run freely
        case INPUT_CONTINUE:
            processflag                 = TRUE;
            runflag                     = TRUE;
            nextflag                    = FALSE;
            break;

        case INPUT_SRCSTEP:
            if (*input                 == '\0')    // a blank line repeats the previous source step
            {
                if (srcdebug_rearm ()  == FALSE)
                {
                    processflag        = FALSE;
                    break;
                }
            }
            processflag                = TRUE;
            runflag                    = TRUE;
            nextflag                   = FALSE;
            break;

        case INPUT_QUIT:
            processflag                = 2;
            break;

        case INPUT_STEP:
            processflag                = TRUE;
            break;

        case INPUT_NEXT:
            ////////////////////////////////////////////////////////////////////////////
            //
            // Save the current backtrace depth
            //
            next_tpoint                = tpoint;  // Save the current backtrace list

            ////////////////////////////////////////////////////////////////////////////
            //
            // if the instruction is a CALL, set seek_word and then
            // set runflag to TRUE; otherwise, should behave like step
            //
            value                      = (word & OPCODE_MASK) >> OPCODESHIFT;
            if (value                 == CALL)  // nexting over a CALL instruction
            {
                runflag                = TRUE;
                seek_word              = REG(IP) + 1;
                value                  = (word & IMMVAL_MASK);
                if (value             >  0)
                {
                    seek_word          = seek_word + 1;  // Adjust for immediate value
                }
            }
            processflag                = TRUE;
            nextflag                   = TRUE;
            break;

        default:                // nothing else moves the CPU
            processflag                = FALSE;
            break;
    }
    lastaction                         = action;

    return (processflag);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// open_search_file(): find and open a file that goes with a V32 file: DATAFILE with its
// extension replaced by SUFFIX (e.g. game.v32 -> game.vbin.debug). These directories
// are tried in order:
//
//     --debug-dir=DIR (if given)      next to the V32 file       DIR/obj
//     obj/ below the V32 file's dir   ../obj/ from the V32 file  obj/ and . (cwd)
//
// The name of the file that was opened is left in 'found'. Debug files and the symbol
// file (symbols.c) are looked for this way.
//
FILE  *open_search_file (const char *datafile, const char *suffix, char *found, size_t foundlen)
{
    char        dir[1024];
    char        base[512];
    char        cand[2048];
    const char *slash   = NULL;
    const char *dot     = NULL;
    FILE       *fptr    = NULL;
    int         i       = 0;
    char        sub[6][1100];
    int         nsub    = 0;

    found[0]  = '\0';

    slash  = v32_last_slash (datafile);
    if (slash != NULL)
    {
        snprintf (dir, sizeof (dir), "%.*s", (int) (slash - datafile), datafile);
        slash  = slash + 1;
    }
    else
    {
        snprintf (dir, sizeof (dir), ".");
        slash  = datafile;
    }
    snprintf (base, sizeof (base), "%s", slash);
    dot  = strrchr (base, '.');
    if (dot != NULL)
    {
        base[dot - base]  = '\0';      // strip the final extension only
    }

    if (debugdir != NULL)
    {
        snprintf (sub[nsub++], sizeof (sub[0]), "%s", debugdir);
    }
    snprintf (sub[nsub++], sizeof (sub[0]), "%s",        dir);
    snprintf (sub[nsub++], sizeof (sub[0]), "%s/obj",    dir);
    snprintf (sub[nsub++], sizeof (sub[0]), "%s/../obj", dir);
    snprintf (sub[nsub++], sizeof (sub[0]), "obj");
    snprintf (sub[nsub++], sizeof (sub[0]), ".");

    for (i = 0; i < nsub; i = i + 1)
    {
        snprintf (cand, sizeof (cand), "%s/%s%s", sub[i], base, suffix);
        fptr  = fopen (cand, "r");
        if (fptr != NULL)
        {
            snprintf (found, foundlen, "%s", cand);
            return (fptr);
        }
        DPRINTF(debug, "[search] No file '%s' found.\n", cand);
    }
    return (NULL);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// open_debug_file(): find and open the debug file that goes with a V32 file.
//
// With FLAG_SEARCH, 'datafile' is the V32 file (e.g. dir/game.v32) and the debug file
// is named game.vbin.debug (assembler) or game.asm.debug (C compiler), see
// open_search_file(). Without FLAG_SEARCH, 'datafile' is the debug file itself.
//
static FILE  *open_debug_file (const char *datafile, uint8_t flag, char *found, size_t foundlen)
{
    const char *suffix  = ((flag & FLAG_ASM) == FLAG_ASM) ? ".vbin.debug" : ".asm.debug";

    found[0]  = '\0';
    if ((flag & FLAG_SEARCH) != FLAG_SEARCH)
    {
        snprintf (found, foundlen, "%s", datafile);
        return (fopen (found, "r"));
    }
    return (open_search_file (datafile, suffix, found, foundlen));
}

////////////////////////////////////////////////////////////////////////////////////////
//
// next_field(): destructively split a comma separated line; returns the next field
// (possibly empty) or NULL at the end of the line
//
static char  *next_field (char **cursor)
{
    char  *start  = *cursor;
    char  *comma  = NULL;

    if (start == NULL)
    {
        return (NULL);
    }
    comma  = strchr (start, ',');
    if (comma != NULL)
    {
        *comma   = '\0';
        *cursor  = comma + 1;
    }
    else
    {
        *cursor  = NULL;
    }
    return (start);
}

static const char  *base_of (const char *path)
{
    const char  *slash  = v32_last_slash (path);

    return ((slash == NULL) ? path : slash + 1);
}

static char  *copy_string (const char *text)
{
    size_t  len   = strlen (text) + 1;
    char   *copy  = (char *) ralloc (sizeof (char), len, FLAG_NONE);

    memcpy (copy, text, len);
    return (copy);
}

////////////////////////////////////////////////////////////////////////////////////////
#define LABEL_SLOTS  65536

typedef struct
{
    linked_l *node;
    uint32_t  next;
} label_e;

//
// label_append(): add a node behind the last one of the label list. list_add() walks the whole list for
// every node, which took over 20 seconds for the 120,000 entries of a large cartridge's debug file.
//
static linked_l *label_append (linked_l *tail, linked_l *node)
{
    node -> next  = NULL;
    if (tail == NULL)
    {
        lpoint  = node;
    }
    else
    {
        tail -> next  = node;
    }
    lpoint -> end  = node;
    return (node);
}

//
// label_index(): the assembler entries of a page in chains by line number, each chain in list order
// (entry 0 is not used: it ends a chain). The caller frees both arrays.
//
static label_e *label_index (uint8_t page, uint32_t **index)
{
    linked_l *node   = NULL;
    label_e  *entry  = NULL;
    uint32_t *last   = NULL;
    uint32_t  count  = 1;
    uint32_t  slot   = 0;

    for (node = lpoint; node != NULL; node = node -> next)
    {
        count  = count + 1;
    }
    entry   = (label_e *)  calloc (count, sizeof (label_e));
    *index  = (uint32_t *) calloc (LABEL_SLOTS, sizeof (uint32_t));
    last    = (uint32_t *) calloc (LABEL_SLOTS, sizeof (uint32_t));
    if ((entry == NULL) || (*index == NULL) || (last == NULL))
    {
        fprintf (stderr, "[error] failed to allocate for the label index\n");
        exit (1);
    }

    count  = 1;
    for (node = lpoint; node != NULL; node = node -> next)
    {
        if ((node -> type != page) || (node -> cname != NULL) || (node -> name == NULL))
        {
            continue;
        }
        slot                 = node -> NUMBER % LABEL_SLOTS;
        entry[count].node    = node;
        if (last[slot] == 0)
        {
            (*index)[slot]   = count;
        }
        else
        {
            entry[last[slot]].next  = count;
        }
        last[slot]           = count;
        count                = count + 1;
    }
    free (last);
    return (entry);
}

//
// load_labels(): read the label data of a debug file into the label list (lpoint).
//
// Vircon32 assembler .debug files (FLAG_ASM) look like:
//
//     0x10001AE4,obj/debuggerBIOS.asm,4654
//     0x10001AE6,obj/debuggerBIOS.asm,4656,__for_3281_continue
//
// and C compiler .debug files (FLAG_C) like:
//
//     obj/debuggerBIOS.asm,24,/PATH/TO/audio.h,40
//     obj/debuggerBIOS.asm,31,/PATH/TO/audio.h,49,get_selected_sound
//
// Returns the number of entries added.
//
uint32_t  load_labels (uint8_t *datafile, uint8_t  page, uint8_t  flag)
{
    FILE     *fptr                          = NULL;
    linked_l *ltmp                          = NULL;
    linked_l *ltmp2                         = NULL;
    uint32_t  tally                         = 0;
    char      found[2048];
    char      line[4096];
    char     *cursor                        = NULL;
    char     *f0                            = NULL;
    char     *f1                            = NULL;
    char     *f2                            = NULL;
    char     *f3                            = NULL;
    char     *f4                            = NULL;
    size_t    len                           = 0;
    linked_l *tail                          = NULL;      // the list's last node: a cartridge has 100,000 labels and more
    label_e  *entry                         = NULL;      // the assembler entries by line number (FLAG_C); 0 ends a chain
    uint32_t *index                         = NULL;
    uint32_t  slot                          = 0;

    if (datafile                           == NULL)
    {
        return (0);
    }

    fptr  = open_debug_file ((const char *) datafile, flag, found, sizeof (found));
    if (fptr                               == NULL)
    {
        DPRINTF(debug, "[load_labels] no debug file for '%s'\n", datafile);
        return (0);
    }
    DPRINTF(debug, "[load_labels] debugfile:    '%s'\n", found);
    {
        // debug-file names are relative to the build directory: remember where the
        // debug file and the V32 file live (and their parents) to resolve them
        char   root[2048];
        char  *slash  = NULL;
        int    k      = 0;
        const char *from[2]  = { found, (const char *) datafile };

        for (k = 0; k < 2; k = k + 1)
        {
            snprintf (root, sizeof (root), "%s", from[k]);
            slash  = v32_last_slash (root);
            if (slash == NULL)
            {
                continue;
            }
            *slash  = '\0';
            source_add_root (root);
            strncat (root, "/..", sizeof (root) - strlen (root) - 1);
            source_add_root (root);
        }
    }

    if (page                               == V32_PAGE_BIOS)
    {
        DPRINTF(verbose, "[BIOS] ");
    }
    else if (page                          == V32_PAGE_CART)
    {
        DPRINTF(verbose, "[CART] ");
    }
    DPRINTF(verbose, "LOADING DEBUGGING DATA FROM: %s\n", found);

    for (tail = lpoint; (tail != NULL) && (tail -> next != NULL); tail = tail -> next);
    if ((flag & FLAG_C) == FLAG_C)
    {
        entry  = label_index (page, &index);
    }

    while (fgets (line, sizeof (line), fptr) != NULL)
    {
        len  = strlen (line);
        while ((len > 0) && ((line[len-1] == '\n') || (line[len-1] == '\r')))
        {
            line[len-1]  = '\0';
            len          = len - 1;
        }
        if ((len == 0) || (line[0] == '#'))       // blank lines and comments (the side files may carry a header)
        {
            continue;
        }

        cursor  = line;
        f0      = next_field (&cursor);
        f1      = next_field (&cursor);
        f2      = next_field (&cursor);
        f3      = next_field (&cursor);
        f4      = next_field (&cursor);

        if ((flag & FLAG_ASM) == FLAG_ASM)
        {
            // f0 offset, f1 asm file, f2 asm line, f3 label (optional)
            if ((f0 == NULL) || (f1 == NULL) || (f2 == NULL))
            {
                DPRINTF(debug, "[load_labels] skipping malformed line '%s'\n", line);
                continue;
            }
            ltmp            = listnode (page, (uint32_t) strtoul (f0, NULL, 16));
            ltmp -> name    = copy_string (f1);
            ltmp -> NUMBER  = (uint32_t) strtoul (f2, NULL, 10);
            if ((f3 != NULL) && (*f3 != '\0'))
            {
                ltmp -> label  = copy_string (f3);
            }
            tail    = label_append (tail, ltmp);
            tally   = tally + 1;
        }
        else if ((flag & FLAG_C) == FLAG_C)
        {
            // f0 asm file, f1 asm line, f2 C file, f3 C line, f4 function (optional)
            if ((f0 == NULL) || (f1 == NULL) || (f2 == NULL) || (f3 == NULL))
            {
                DPRINTF(debug, "[load_labels] skipping malformed line '%s'\n", line);
                continue;
            }
            ltmp            = listnode (page, 0);
            ltmp -> name    = copy_string (f0);
            ltmp -> NUMBER  = (uint32_t) strtoul (f1, NULL, 10);
            ltmp -> cname   = copy_string (f2);
            ltmp -> LINE    = (uint32_t) strtoul (f3, NULL, 10);

            if ((f4 != NULL) && (*f4 != '\0'))
            {
                ltmp -> pointer  = (void *) copy_string (f4);     // the function (srcdebug.c)
            }

            // find the matching assembler entry (same page, same asm line, same asm file) for
            // the offset. The file matters: the assembler entries of a ;@src program name the
            // source file (a Lua file), not the assembly, and their line numbers are not the
            // compiler's assembly lines.
            for (slot  = index[ltmp -> NUMBER % LABEL_SLOTS]; slot != 0; slot = entry[slot].next)
            {
                ltmp2  = entry[slot].node;
                if ((ltmp2 -> NUMBER == ltmp -> NUMBER) &&
                    (ltmp2 -> type   == page)           &&
                    (ltmp2 -> cname  == NULL)           &&
                    (ltmp2 -> name   != NULL)           &&
                    (0 == strcmp (base_of (ltmp2 -> name), base_of (ltmp -> name))))
                {
                    ltmp -> RAW  = ltmp2 -> RAW;
                    break;
                }
            }
            tail    = label_append (tail, ltmp);
            tally   = tally + 1;
        }
    }
    fclose (fptr);
    free (entry);
    free (index);
    srcdebug_invalidate ();

    return (tally);
}

//
// load_command(): -r (no prompt at the start): run the -C file's lines up to the first one that lets the
// CPU go on (continue, run N, until, step, next, ignore), as the prompt would. The rest of the file stays
// open for the prompt, which serves it line by line whenever the run stops (a breakpoint, the end of a
// `run N`). Before 20261213-dev the whole file was executed at once here, so `run 600` followed by
// `break X` set the breakpoint at frame 0 and the wait was lost.
//
void load_command(void)
{
    uint8_t  *input  = NULL;
    uint8_t   moves  = FALSE;
    long      at     = 0;

    while ((moves == FALSE) && (haltflag == FALSE))
    {
        at = (cmdfp != NULL) ? ftell (cmdfp) : 0;
        if ((input = command_line ()) == NULL)
        {
            break;
        }

        // Parse (flex/bison) and execute the command
        process_command((char *)input);
        free (input);

        switch (action)
        {
            case INPUT_IGNORE:
                ignoreflag = TRUE;   // skip the current instruction
                // fall through
            case INPUT_CONTINUE:     // continue, run N, until: the run goes on; the prompt serves the next line when it stops
                runflag = TRUE;
                nextflag = FALSE;
                moves = TRUE;
                break;

            case INPUT_STEP:         // step / next by instruction or by source line: give the line back to the prompt,
            case INPUT_NEXT:         // which is entered before this instruction and does it as if it had been typed
            case INPUT_SRCSTEP:
                if (cmdfp != NULL)
                {
                    fseek (cmdfp, at, SEEK_SET);
                }
                runflag = FALSE;
                moves = TRUE;
                break;

            case INPUT_QUIT:
                haltflag = TRUE;     // 'quit' (or a failed 'expect') ends the file and the run
                break;

            // Display, break, watch, etc. are handled by process_command itself
            default:
                break;
        }
    }
    if (haltflag == TRUE)
    {
        if (cmdfp != NULL)
        {
            fclose (cmdfp);
            cmdfp = NULL;
        }
        commandfile = NULL;
    }
}
