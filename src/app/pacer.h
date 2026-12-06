/* How many frames a second: 60, a steady 30, or 60 as long as it is held. */
#ifndef LOTR_PACER_H
#define LOTR_PACER_H

#include <stdint.h>

/* once per frame drawn in a level: the options' choice (0 automatic, 1 60, 2 30) and how long the frame took; 1: 60, 0: 30 */
int pacer_frame(int choice, uint32_t frame_us);
void pacer_level(void);             /* a level begins: 60 again, its first seconds not counted */
extern int pacer_sixty;

#endif
