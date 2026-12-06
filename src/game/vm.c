/* Game memory (see vm.h). The test oracle defines its own (the recomp's guest memory). */
#include "vm.h"

#include <stdlib.h>

uint8_t *vm_base;
uint32_t vm_size;

int vm_init(uint32_t size)
{
    vm_base = calloc(1, size);
    vm_size = vm_base ? size : 0;
    return vm_base ? 0 : -1;
}
