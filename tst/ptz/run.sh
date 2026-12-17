#!/bin/sh
set -eu

CC=${CC:-cc}
# onvif.c and app_config.h have warnings of their own that are not the subject of this test
CFLAGS=${CFLAGS:--std=gnu99 -w}

# The motor device is a plain file here, and the test's own ioctl() plays
# the driver
: > motor
$CC $CFLAGS \
    -I"$PROJECT_ROOT/src" -I"$PROJECT_ROOT/tst" \
    -DCLOCK_MONOTONIC_COARSE=CLOCK_MONOTONIC -Dmmap64=mmap -DMOTOR_DEV=\"motor\" \
    "$TEST_DIR/ptz_test.c" "$PROJECT_ROOT/src/ptz.c" "$PROJECT_ROOT/src/onvif.c" \
    "$PROJECT_ROOT/src/hal/tools.c" -lpthread -lm -o ptz_test
./ptz_test
