#include "defines.h"

////////////////////////////////////////////////////////////////////////////////////////
//
// int2word() - convert i32 element into a word_t and return it
//
word_t    int2word     (uint32_t  value)
{
    word_t  wtmp;
    
    wtmp.i32          = value;

    return (wtmp);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// word2int() - extract i32 element of provided `word_t` and return it
//
// in the event that the passed-in word_t is NULL, return 0.
//
uint32_t  word2int     (word_t *info)
{
    uint32_t  result  = 0;
    if (info         != NULL)
    {
        result        = info -> i32;
    }
    else
    {
        result        = 0;
    }
    return (result);
}

float     word2float   (word_t *info)
{
    float     result  = 0.0;
    if (info         != NULL)
    {
        result        = info -> f32;
    }
    return (result);
}

uint32_t  word2raw     (word_t *info)
{
    uint32_t  result  = 0;
    if (info         != NULL)
    {
        result        = info -> raw;
    }
    return (result);
}

word_t   *new_word_i32 (uint32_t *value, uint8_t  num)
{
    int32_t  index               = 0;
    word_t  *new_word            = (word_t *) ralloc (sizeof (word_t), num, FLAG_NONE);

    for (index                   = 0;
         index                  <  num;
         index                   = index + 1)
    {
        (new_word+index) -> i32  = *(value+index);
    }

    return (new_word);
}
