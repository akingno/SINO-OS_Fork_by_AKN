#ifndef PAVONIS_MM_KMAP_H
#define PAVONIS_MM_KMAP_H
#include "addr.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Map a user backing page into kernel virtual address space; the pointer is
 * valid only until the matching kunmap.  Pages inside the direct mapping use
 * the identity window; pages above it occupy a KMAP slot with invlpg. */
void kmap_init(u32* table);
void* kmap(phys_t page);
void kunmap(void* pointer);
void kmap_selftest(void);
#ifdef PAVONIS_SHELL_BRIDGE
u32 kmap_active_slots(void);
#endif

#ifdef __cplusplus
}
#endif
#endif
