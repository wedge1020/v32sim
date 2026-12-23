#include "defines.h"

////////////////////////////////////////////////////////////////////////////////////////
//
// ralloc(): resource allocation function. A wrapper around malloc()/calloc() based
// on passed flag
//
void *ralloc (size_t  size, size_t  number, uint8_t  flag)
{
    ////////////////////////////////////////////////////////////////////////////////////
    //
    // declare and initialize variables
    //
    void     *resource          = NULL;

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // only proceed if there is something to allocate
    //
    if ((size                  >  0) &&
        (number                >  0))
    {
        ////////////////////////////////////////////////////////////////////////////////
        //
        // difference between calloc(3) and malloc(3) is whether we are zeroing the
        // allocated memory. That is controlled by whether or not FLAG_ZERO is set
        //
        if ((flag & FLAG_ZERO) == FLAG_ZERO)
        {
            resource            = calloc (size, number);
            if ((resource      == NULL) &&
                (FLAG_RETERR   != (flag & FLAG_RETERR)))
            {
                v32_message (
                         "[alloc] calloc() ERROR: unable to allocate memory!\n");
                v32_fatal (MEMORY_ALLOC_FAIL);
            }
        }
        else
        {
            resource            = malloc (size * number);
            if ((resource      == NULL) &&
                (FLAG_RETERR   != (flag & FLAG_RETERR)))
            {
                v32_message (
                         "[alloc] malloc() ERROR: unable to allocate memory!\n");
                v32_fatal (MEMORY_ALLOC_FAIL);
            }
        }
    }

    return (resource);
}

void  rfree (void *resource)
{
    if (resource != NULL)
        free (resource);
}
