#include "check.h"
#include "fmt/mp4.h"

/* Audio switched on and off while video runs: the moov follows at once,
   outputs begun with the other header see it, and MP3 frames never reach
   a fragment whose moov has no audio track for them */

static int count(const struct BitBuf *b, const char *tag) {
    int n = 0;
    for (uint32_t i = 0; i + 4 <= b->offset; i++)
        if (!memcmp(b->buf + i, tag, 4)) n++;
    return n;
}

static const char sps[] = { 0x67, 0x4d, 0x00, 0x29, 0x96, 0x35, 0x40, 0xf0 };
static const char pps[] = { 0x68, 0xee, 0x31, 0xb2 };
static const char idr[] = { 0x65, 0x88, 0x80, 0x10, 0x00, 0x01 };
static char mp3[288];

int main(void) {
    struct BitBuf b;
    struct Mp4State st = { 0 };

    memset(mp3, 0xAA, sizeof(mp3));

    /* video only, as created with audio off */
    mp4_set_config(1920, 1080, 12, 0, 0, 0, 0);
    mp4_set_sps(sps, sizeof(sps), 0);
    mp4_set_pps(pps, sizeof(pps), 0);
    mp4_get_header(&b);
    CHECK(b.offset > 0);
    CHECK(count(&b, "trak") == 1);
    CHECK(count(&b, "mp4a") == 0);
    st.header_sent = true;
    st.header_gen = mp4_header_gen;
    CHECK(!mp4_header_stale(&st));

    /* MP3 frames with no track for them stay out of the mdat */
    CHECK(mp4_ingest_audio(mp3, sizeof(mp3)) == BUF_OK);
    CHECK(mp4_set_slice(idr, sizeof(idr), 1) == BUF_OK);
    mp4_get_mdat(&b);
    CHECK(b.offset == 8 + 4 + sizeof(idr));
    mp4_get_moof(&b);
    CHECK(count(&b, "traf") == 1);

    /* audio on: the header has two tracks without new parameter sets */
    mp4_set_audio(0x69, 32, 1, 8000);
    CHECK(mp4_header_stale(&st));
    mp4_get_header(&b);
    CHECK(b.offset > 0);
    CHECK(count(&b, "trak") == 2);
    CHECK(count(&b, "mp4a") == 1);

    CHECK(mp4_ingest_audio(mp3, sizeof(mp3)) == BUF_OK);
    CHECK(mp4_set_slice(idr, sizeof(idr), 0) == BUF_OK);
    mp4_get_mdat(&b);
    CHECK(b.offset == 8 + 4 + sizeof(idr) + sizeof(mp3));
    mp4_get_moof(&b);
    CHECK(count(&b, "traf") == 2);

    /* the same settings again change nothing */
    st.header_gen = mp4_header_gen;
    mp4_set_audio(0x69, 32, 1, 8000);
    CHECK(!mp4_header_stale(&st));

    /* audio off: back to one track, and buffered audio is dropped */
    CHECK(mp4_ingest_audio(mp3, sizeof(mp3)) == BUF_OK);
    mp4_set_audio(0, 0, 0, 0);
    CHECK(mp4_header_stale(&st));
    mp4_get_header(&b);
    CHECK(count(&b, "trak") == 1);
    CHECK(mp4_set_slice(idr, sizeof(idr), 0) == BUF_OK);
    mp4_get_mdat(&b);
    CHECK(b.offset == 8 + 4 + sizeof(idr));

    CHECK_DONE();
}
