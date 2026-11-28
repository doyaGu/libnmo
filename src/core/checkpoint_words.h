#ifndef NMO_CHECKPOINT_WORDS_H
#define NMO_CHECKPOINT_WORDS_H

#include <stdbool.h>
#include <stddef.h>

bool nmo_checkpoint_words_accelerated(void);
/* Returns an owned buffer only if the encoding fits limit and is smaller than raw_size. */
unsigned char *nmo_checkpoint_words_encode(const unsigned char *raw, size_t raw_size,
                                           size_t limit, size_t *stored_size);
/* On rejection only the caller's scratch output may have been written. */
bool nmo_checkpoint_words_decode(const unsigned char *encoded, size_t size,
                                 unsigned char *raw, size_t raw_size);

#endif
