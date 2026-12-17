#!/bin/sh
set -eu

CC=${CC:-cc}
# bitbuf.c and moov.c have warnings of their own that are not the subject of this test
CFLAGS=${CFLAGS:--std=gnu99 -w}

$CC $CFLAGS \
    -I"$PROJECT_ROOT/src" -I"$PROJECT_ROOT/tst" \
    "$TEST_DIR/mp4_test.c" "$PROJECT_ROOT"/src/fmt/mp4.c "$PROJECT_ROOT"/src/fmt/moov.c \
    "$PROJECT_ROOT"/src/fmt/moof.c "$PROJECT_ROOT"/src/fmt/bitbuf.c -lpthread -o mp4_test
./mp4_test
