#pragma once

#include <stdbool.h>

/* Pan/tilt through the step motor driver (/dev/motor: the vendor kmotor.ko
   or OpenIPC's open_motor.ko, which share the ioctls) */

typedef struct {
    int action, x, y, max_x, max_y;
} ptz_state;

bool ptz_available(void);
/* pan and tilt -1..1 (right and up positive); both 0 stops */
int ptz_move(float pan, float tilt);
int ptz_stop(void);
/* positions in half steps, clamped to the travel */
int ptz_goto(int x, int y);
int ptz_status(ptz_state *st);
