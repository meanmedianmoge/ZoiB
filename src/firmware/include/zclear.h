/* The ZBASE graph-clear hook advances this before native teardown. */
#ifndef ZCLEAR_H
#define ZCLEAR_H
unsigned zclear_generation(void);
struct zoib_ZCLEAR_v1 {
    __typeof__(zclear_generation) *generation;
};
#endif
