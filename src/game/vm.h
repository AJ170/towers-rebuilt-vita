/* Game memory with the original 32-bit layout.
 *
 * Game structures (the script heap snapshot, bundle images...) keep their original byte
 * layout and 32-bit pointers, as in an earlier port's vmem: `vm_base + addr` is the host address
 * of game address `addr`. On the PC test harness vm_base is the oracle's guest memory, so the
 * port and the original code read the very same bytes.
 */
#ifndef LOTR_VM_H
#define LOTR_VM_H

#include <stdint.h>
#include <string.h>

extern uint8_t *vm_base;
extern uint32_t vm_size;
int vm_init(uint32_t size);   /* allocate zeroed game memory */

typedef uint32_t vaddr; /* a game address; 0 = NULL */

static inline uint32_t vm_u32(vaddr a) { uint32_t v; memcpy(&v, vm_base + a, 4); return v; }
static inline int32_t vm_i32(vaddr a) { return (int32_t)vm_u32(a); }
static inline uint16_t vm_u16(vaddr a) { uint16_t v; memcpy(&v, vm_base + a, 2); return v; }
static inline float vm_f32(vaddr a) { float v; memcpy(&v, vm_base + a, 4); return v; }
static inline void vm_w32(vaddr a, uint32_t v) { memcpy(vm_base + a, &v, 4); }

#endif
