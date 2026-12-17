#if defined(HAL_XM)

#include "xm_hal.h"

#include <errno.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>

hal_chnstate xm_state[XM_VENC_CHN_NUM] = {0};
int (*xm_aud_cb)(hal_audframe*);
int (*xm_vid_cb)(char, hal_vidstream*);

/* What each Divinus channel is on the library's side: H.264/H.265 on
 * stream 0, MJPEG on the last stream (the XM232's stream 0 goes to the
 * encoder online, from vi_mu.ko's line buffer; the others are pictures in
 * memory, which the JPEG path takes). */
typedef struct {
    struct xmv200_venc *venc;
    struct xmv200_jpeg *jpeg;
    int stream;
    int quality;
    int skip, count;
    char bound;
} xm_chn;

static xm_chn _xm_chn[XM_VENC_CHN_NUM];
static struct xmv200_board_info _xm_info;
static char _xm_started = 0;
static pthread_mutex_t _xm_mtx = PTHREAD_MUTEX_INITIALIZER;

static unsigned char *_xm_buf = NULL;

static struct xmv200_jpeg *_xm_snap_jpeg = NULL;
static int _xm_snap_stream = 0;
static pthread_cond_t _xm_snap_cond = PTHREAD_COND_INITIALIZER;
static char _xm_snap_req = 0;
static int _xm_snap_quality = 80;
static unsigned char *_xm_snap_buf = NULL;
static int _xm_snap_len = -1;

static int _xm_aud_rate = 8000;

/* The XM232's JPEG is encoded in software (libxmv200's hardware JPEG gives
 * a broken scan there). That takes far longer than a picture period, so it
 * runs on a thread of its own: the video thread only copies the picture
 * out of its buffer. */
static char _xm_swjpeg = 0;
static char _xm_jpg_run = 0;
static pthread_t _xm_jpg_tid;
static pthread_cond_t _xm_jpg_cond = PTHREAD_COND_INITIALIZER;
static struct {
    char busy, snap, mjpeg; /* mjpeg: the MJPEG channel, or -1 */
    unsigned char *pic;
    unsigned int cap, width, height, stride;
    int quality;
    unsigned long long ts;
} _xm_job;
static unsigned char *_xm_jpg_buf = NULL;
static unsigned char *_xm_snap_out = NULL;

static int xm_jpeg_stream(short width, short height);
static void xm_send_jpeg(char index, unsigned char *buf, unsigned int len,
    unsigned long long ts);

#define XM_RGN_NUM 16
typedef struct {
    hal_rect rect;
    short opacity;
    char made;
} xm_rgn;
static xm_rgn _xm_rgn[XM_RGN_NUM];

static unsigned long long xm_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ULL + ts.tv_nsec / 1000;
}

void xm_hal_deinit(void)
{
    free(_xm_buf);
    _xm_buf = NULL;
    free(_xm_snap_buf);
    _xm_snap_buf = NULL;
}

int xm_hal_init(void)
{
    if (!(_xm_buf = malloc(XM_STREAM_BUF)))
        HAL_ERROR("xm_hal", "Allocating the stream buffer failed!\n");
    if (!(_xm_snap_buf = malloc(XM_SNAP_BUF)))
        HAL_ERROR("xm_hal", "Allocating the snapshot buffer failed!\n");
    memset(_xm_chn, 0, sizeof(_xm_chn));
    memset(_xm_rgn, 0, sizeof(_xm_rgn));

    return EXIT_SUCCESS;
}

void xm_audio_deinit(void)
{
    xmv200_audio_close();
}

int xm_audio_init(int samplerate)
{
    unsigned int rate;

    _xm_aud_rate = samplerate ? samplerate : 8000;
    if (xmv200_audio_open(_xm_aud_rate, 1, 0))
        HAL_ERROR("xm_aud", "Opening the audio input failed! (are acodec.ko "
            "and i2s.ko loaded?)\n");
    /* The XM232's codec runs at 8 or 16 kHz only, and i2s.ko keeps its
     * rate when asked for another: samples labelled with a rate they were
     * not taken at play too fast or too slow */
    rate = xmv200_audio_rate();
    if (rate && rate != _xm_aud_rate) {
        xmv200_audio_close();
        HAL_ERROR("xm_aud", "The audio input runs at %u Hz, not %u: set "
            "audio.srate to it\n", rate, _xm_aud_rate);
    }
    xmv200_audio_set_gain(80);

    return EXIT_SUCCESS;
}

void *xm_audio_thread(void)
{
    /* 20 ms of 16-bit mono PCM a frame */
    int samples = _xm_aud_rate / 50;
    int16_t *pcm = malloc(samples * sizeof(int16_t));
    unsigned int seq = 0;

    if (!pcm) {
        HAL_DANGER("xm_aud", "Allocating the audio buffer failed!\n");
        return NULL;
    }

    while (keepRunning && audioOn) {
        int got = xmv200_audio_read(pcm, samples);
        if (got <= 0) {
            usleep(10000);
            continue;
        }
        if (xm_aud_cb) {
            hal_audframe frame;
            memset(&frame, 0, sizeof(frame));
            frame.channelCnt = 1;
            frame.data[0] = (unsigned char*)pcm;
            frame.length[0] = got * sizeof(int16_t);
            frame.seq = seq++;
            frame.timestamp = (unsigned int)(xm_now_us() / 1000);
            (xm_aud_cb)(&frame);
        }
    }

    HAL_INFO("xm_aud", "Shutting down capture thread...\n");
    free(pcm);
    return NULL;
}

int xm_channel_bind(char index)
{
    pthread_mutex_lock(&_xm_mtx);
    _xm_chn[index].bound = 1;
    pthread_mutex_unlock(&_xm_mtx);
    return EXIT_SUCCESS;
}

int xm_channel_grayscale(char enable)
{
    struct xmv200_image im;

    if (!_xm_started) return EXIT_FAILURE;
    xmv200_image_get(&im);
    im.mono = enable ? 1 : 0;
    return xmv200_image_set(&im) ? EXIT_FAILURE : EXIT_SUCCESS;
}

int xm_channel_unbind(char index)
{
    pthread_mutex_lock(&_xm_mtx);
    _xm_chn[index].bound = 0;
    pthread_mutex_unlock(&_xm_mtx);
    return EXIT_SUCCESS;
}

/* The layout: a libxmv200 layout file (the format in libxmv200's
 * layout.c), a known board's name ("x6s-weq-h", ...), or, empty or not
 * found, "auto". A board's own streams take the sizes and frame rate asked
 * for here; a layout file's are kept as written. */
static int xm_layout_load(char *layout, struct xmv200_layout *l, char *fromFile)
{
    *fromFile = 0;

    if (layout && *layout && !access(layout, R_OK)) {
        static char text[8192];
        FILE *file = fopen(layout, "r");
        size_t len;

        if (!file)
            HAL_ERROR("xm_hal", "Opening the layout %s failed!\n", layout);
        len = fread(text, 1, sizeof(text) - 1, file);
        fclose(file);
        text[len] = '\0';
        if (xmv200_layout_parse(text, l))
            HAL_ERROR("xm_hal", "Parsing the layout %s failed!\n", layout);
        *fromFile = 1;
        HAL_INFO("xm_hal", "Using the layout %s\n", layout);
        return EXIT_SUCCESS;
    }

    const char *board = "auto";
    if (layout && *layout && !strchr(layout, '/'))
        board = layout;
    if (xmv200_board_layout(board, l))
        HAL_ERROR("xm_hal", "No layout for the board \"%s\"!\n", board);
    HAL_INFO("xm_hal", "Using the board layout \"%s\"\n", board);

    return EXIT_SUCCESS;
}

static void *xm_jpeg_thread(void *arg)
{
    (void)arg;
    /* behind the video thread, which must not miss a picture */
    setpriority(PRIO_PROCESS, syscall(SYS_gettid), 10);

    pthread_mutex_lock(&_xm_mtx);
    while (_xm_jpg_run) {
        if (!_xm_job.busy) {
            pthread_cond_wait(&_xm_jpg_cond, &_xm_mtx);
            continue;
        }
        char snap = _xm_job.snap, mjpeg = _xm_job.mjpeg;
        int quality = _xm_job.quality, sq = _xm_snap_quality;
        unsigned int w = _xm_job.width, h = _xm_job.height,
            stride = _xm_job.stride;
        unsigned char *pic = _xm_job.pic, *out = NULL;
        unsigned long long ts = _xm_job.ts;
        int mlen = -1, slen = -1;
        pthread_mutex_unlock(&_xm_mtx);

        if (mjpeg >= 0 && (_xm_jpg_buf ||
            (_xm_jpg_buf = malloc(XM_SNAP_BUF))))
            mlen = xmv200_jpeg_nv12(pic, w, h, stride, quality,
                _xm_jpg_buf, XM_SNAP_BUF);
        if (snap) {
            unsigned int cap = w * h + 65536;
            if ((out = malloc(cap)))
                slen = xmv200_jpeg_nv12(pic, w, h, stride, sq, out, cap);
            if (slen <= 0) {
                free(out);
                out = NULL;
            }
        }

        pthread_mutex_lock(&_xm_mtx);
        if (mlen > 0 && xm_state[(int)mjpeg].enable &&
            _xm_chn[(int)mjpeg].bound && xm_vid_cb)
            xm_send_jpeg(mjpeg, _xm_jpg_buf, mlen, ts);
        if (snap) {
            free(_xm_snap_out);
            _xm_snap_out = out;
            _xm_snap_len = slen;
            _xm_snap_req = 0;
            pthread_cond_broadcast(&_xm_snap_cond);
        }
        /* a full-size picture is not kept between snapshots */
        if (_xm_job.cap > XM_SNAP_BUF) {
            free(_xm_job.pic);
            _xm_job.pic = NULL;
            _xm_job.cap = 0;
        }
        _xm_job.busy = 0;
    }
    pthread_mutex_unlock(&_xm_mtx);
    return NULL;
}

/* Called by the video thread with _xm_mtx held: hands the picture to the
 * JPEG thread if a snapshot or an MJPEG channel wants it */
static void xm_jpeg_offer(struct xmv200_frame *f, unsigned long long ts)
{
    char snap = _xm_snap_req && (int)f->chn == _xm_snap_stream, mjpeg = -1;

    if (_xm_job.busy)
        return;
    for (char i = 0; i < XM_VENC_CHN_NUM; i++) {
        xm_chn *c = &_xm_chn[i];
        if (!xm_state[i].enable || c->venc || !c->jpeg || !c->bound ||
            c->stream != (int)f->chn)
            continue;
        if (++c->count < c->skip)
            continue;
        c->count = 0;
        mjpeg = i;
        break;
    }
    if (!snap && mjpeg < 0)
        return;

    unsigned int need = f->stride * f->height +
        f->stride * ((f->height + 1) / 2);
    if (need > _xm_job.cap) {
        free(_xm_job.pic);
        _xm_job.cap = (_xm_job.pic = malloc(need)) ? need : 0;
    }
    if (!_xm_job.pic || xmv200_frame_copy(f, _xm_job.pic, _xm_job.cap) < 0) {
        HAL_WARNING("xm_venc", "Copying a picture for JPEG failed!\n");
        if (snap) {
            _xm_snap_len = -1;
            _xm_snap_req = 0;
            pthread_cond_broadcast(&_xm_snap_cond);
        }
        return;
    }
    _xm_job.snap = snap;
    _xm_job.mjpeg = mjpeg;
    _xm_job.quality = mjpeg >= 0 ? _xm_chn[(int)mjpeg].quality : 0;
    _xm_job.width = f->width;
    _xm_job.height = f->height;
    _xm_job.stride = f->stride;
    _xm_job.ts = ts;
    _xm_job.busy = 1;
    pthread_cond_signal(&_xm_jpg_cond);
}

int xm_pipeline_create(char *layout, short width, short height,
    short subWidth, short subHeight, char framerate, char mirror, char flip)
{
    struct xmv200_layout l;
    char fromFile;
    int ret;

    memset(&l, 0, sizeof(l));
    if (ret = xm_layout_load(layout, &l, &fromFile))
        return ret;

    if (!fromFile) {
        if (width > 0 && height > 0 && l.n_streams > 0) {
            l.stream[0].width = width;
            l.stream[0].height = height;
        }
        if (subWidth > 0 && subHeight > 0 && l.n_streams > 1) {
            l.stream[1].width = subWidth;
            l.stream[1].height = subHeight;
        }
        if (framerate > 0)
            l.fps = framerate;
    }

    if (l.n_sensors > 0 && l.sensor[0].model)
        snprintf(sensor, sizeof(sensor), "%s", l.sensor[0].model);

    ret = xmv200_layout_start(&l, &_xm_info);
    xmv200_layout_free(&l);
    if (ret)
        HAL_ERROR("xm_hal", "Starting the pipeline failed!\n");
    _xm_started = 1;

    for (int s = 0; s < _xm_info.n_streams; s++)
        HAL_INFO("xm_hal", "Stream %d: %ux%u@%u\n", s,
            _xm_info.stream[s].width, _xm_info.stream[s].height, _xm_info.fps);

    {
        struct xmv200_image im;
        xmv200_image_get(&im);
        im.mirror = mirror ? 1 : 0;
        im.flip = flip ? 1 : 0;
        if (xmv200_image_set(&im))
            HAL_WARNING("xm_hal", "Setting mirror/flip failed!\n");
    }

    /* Snapshots from the last stream, a picture in memory on every chip */
    _xm_snap_stream = _xm_info.n_streams > 1 ? _xm_info.n_streams - 1 : 0;
    if (xmv200_jpeg_create(&_xm_snap_jpeg,
        _xm_info.stream[_xm_snap_stream].width,
        _xm_info.stream[_xm_snap_stream].height)) {
        _xm_snap_jpeg = NULL;
        HAL_WARNING("xm_hal", "Creating the snapshot encoder failed!\n");
    }

    {
        const char *name = xmv200_chip_name();
        _xm_swjpeg = name && !strcmp(name, "xm232") &&
            !getenv("XMV200_JPEG_HW");
    }
    if (_xm_swjpeg) {
        memset(&_xm_job, 0, sizeof(_xm_job));
        _xm_jpg_run = 1;
        if (pthread_create(&_xm_jpg_tid, NULL, xm_jpeg_thread, NULL)) {
            _xm_jpg_run = 0;
            HAL_WARNING("xm_hal", "Starting the JPEG thread failed!\n");
        }
    }

    return EXIT_SUCCESS;
}

void xm_pipeline_destroy(void)
{
    if (_xm_jpg_run) {
        pthread_mutex_lock(&_xm_mtx);
        _xm_jpg_run = 0;
        pthread_cond_broadcast(&_xm_jpg_cond);
        pthread_mutex_unlock(&_xm_mtx);
        pthread_join(_xm_jpg_tid, NULL);
    }

    pthread_mutex_lock(&_xm_mtx);
    free(_xm_job.pic);
    memset(&_xm_job, 0, sizeof(_xm_job));
    free(_xm_jpg_buf);
    _xm_jpg_buf = NULL;
    free(_xm_snap_out);
    _xm_snap_out = NULL;
    for (char i = 0; i < XM_RGN_NUM; i++)
        if (_xm_rgn[i].made) {
            for (int s = 0; s < _xm_info.n_streams; s++)
                xmv200_osd_detach(i, s);
            xmv200_osd_destroy(i);
            _xm_rgn[i].made = 0;
        }
    if (_xm_snap_jpeg) {
        xmv200_jpeg_destroy(_xm_snap_jpeg);
        _xm_snap_jpeg = NULL;
    }
    if (_xm_started) {
        xmv200_layout_stop();
        _xm_started = 0;
    }
    pthread_mutex_unlock(&_xm_mtx);
}

int xm_region_create(char handle, hal_rect rect, short opacity)
{
    if (handle < 0 || handle >= XM_RGN_NUM)
        HAL_ERROR("xm_rgn", "Region %d is out of range!\n", handle);
    _xm_rgn[handle].rect = rect;
    _xm_rgn[handle].opacity = opacity;
    return EXIT_SUCCESS;
}

void xm_region_destroy(char handle)
{
    if (handle < 0 || handle >= XM_RGN_NUM || !_xm_rgn[handle].made)
        return;
    pthread_mutex_lock(&_xm_mtx);
    for (int s = 0; s < _xm_info.n_streams; s++)
        xmv200_osd_detach(handle, s);
    xmv200_osd_destroy(handle);
    _xm_rgn[handle].made = 0;
    pthread_mutex_unlock(&_xm_mtx);
}

/* Divinus' bitmaps are ARGB1555; the XM232's encoder draws them at x and y
 * in 16-pixel steps (the library rounds them). */
int xm_region_setbitmap(char handle, hal_bitmap *bitmap)
{
    if (handle < 0 || handle >= XM_RGN_NUM)
        HAL_ERROR("xm_rgn", "Region %d is out of range!\n", handle);

    xm_region_destroy(handle);

    struct xmv200_osd o;
    memset(&o, 0, sizeof(o));
    o.format = XMV200_OSD_ARGB1555;
    o.x = _xm_rgn[handle].rect.x;
    o.y = _xm_rgn[handle].rect.y;
    o.width = bitmap->dim.width;
    o.height = bitmap->dim.height;
    o.alpha = _xm_rgn[handle].opacity < 0 ? 0 :
        _xm_rgn[handle].opacity > 255 ? 255 : _xm_rgn[handle].opacity;

    pthread_mutex_lock(&_xm_mtx);
    if (xmv200_osd_create(handle, &o) ||
        xmv200_osd_bitmap(handle, bitmap->data,
            bitmap->dim.width * bitmap->dim.height * 2)) {
        xmv200_osd_destroy(handle);
        pthread_mutex_unlock(&_xm_mtx);
        HAL_ERROR("xm_rgn", "Creating region %d failed!\n", handle);
    }
    for (int s = 0; s < _xm_info.n_streams; s++)
        if (xmv200_osd_attach(handle, s))
            HAL_WARNING("xm_rgn", "Attaching region %d to stream %d "
                "failed!\n", handle, s);
    _xm_rgn[handle].made = 1;
    pthread_mutex_unlock(&_xm_mtx);

    return EXIT_SUCCESS;
}

int xm_video_create(char index, hal_vidconfig *config)
{
    xm_chn *c = &_xm_chn[index];
    int ret = 0;

    if (!_xm_started)
        HAL_ERROR("xm_venc", "The pipeline is not running!\n");

    pthread_mutex_lock(&_xm_mtx);
    memset(c, 0, sizeof(*c));

    switch (config->codec) {
        case HAL_VIDCODEC_H264:
        case HAL_VIDCODEC_H265: {
            c->stream = 0;
            for (char i = 0; i < XM_VENC_CHN_NUM; i++)
                if (i != index && _xm_chn[i].venc) {
                    pthread_mutex_unlock(&_xm_mtx);
                    HAL_ERROR("xm_venc", "Stream 0 has an encoder already!\n");
                }
            unsigned int w = _xm_info.stream[0].width;
            unsigned int h = _xm_info.stream[0].height;
            if (w != config->width || h != config->height)
                HAL_WARNING("xm_venc", "Channel %d encodes %ux%u, the "
                    "layout's stream 0, not %ux%u\n", index, w, h,
                    config->width, config->height);

            ret = config->codec == HAL_VIDCODEC_H264 ?
                xmv200_venc_create_h264(&c->venc, w, h, _xm_info.fps, 0,
                    config->gop) :
                xmv200_venc_create(&c->venc, w, h, _xm_info.fps, 0,
                    config->gop);
            if (ret) {
                c->venc = NULL;
                break;
            }
            if (config->codec == HAL_VIDCODEC_H264 &&
                config->profile != HAL_VIDPROFILE_BASELINE)
                xmv200_venc_set_cabac(c->venc, 1);

            struct xmv200_venc_rc rc;
            memset(&rc, 0, sizeof(rc));
            switch (config->mode) {
                case HAL_VIDMODE_CBR: rc.mode = XMV200_RC_CBR; break;
                case HAL_VIDMODE_QP:  rc.mode = XMV200_RC_FIXQP; break;
                default:              rc.mode = XMV200_RC_VBR; break;
            }
            /* the engine keeps each macroblock within 5 of this, so the
             * floor keeps a still scene from spending the whole rate */
            rc.qp_min = 22;
            rc.kbps = config->mode == HAL_VIDMODE_CBR ? config->bitrate :
                MAX(config->bitrate, config->maxBitrate);
            if (xmv200_venc_set_rc(c->venc, &rc))
                HAL_WARNING("xm_venc", "Rate control was not taken!\n");
            break;
        }
        case HAL_VIDCODEC_MJPG: {
            c->stream = xm_jpeg_stream(config->width, config->height);
            ret = xmv200_jpeg_create(&c->jpeg,
                _xm_info.stream[c->stream].width,
                _xm_info.stream[c->stream].height);
            if (ret) {
                c->jpeg = NULL;
                break;
            }
            c->quality = MAX(config->minQual, config->maxQual);
            if (c->quality < 1 || c->quality > 100) c->quality = 80;
            c->skip = config->framerate > 0 && config->framerate < _xm_info.fps ?
                _xm_info.fps / config->framerate : 1;
            break;
        }
        default:
            pthread_mutex_unlock(&_xm_mtx);
            HAL_ERROR("xm_venc", "This codec is not supported by the hardware!\n");
    }

    if (ret) {
        pthread_mutex_unlock(&_xm_mtx);
        HAL_ERROR("xm_venc", "Creating encoder %d failed!\n", index);
    }

    xm_state[index].payload = config->codec;
    pthread_mutex_unlock(&_xm_mtx);

    return EXIT_SUCCESS;
}

int xm_video_destroy(char index)
{
    xm_chn *c = &_xm_chn[index];

    pthread_mutex_lock(&_xm_mtx);
    if (c->venc) xmv200_venc_destroy(c->venc);
    if (c->jpeg) xmv200_jpeg_destroy(c->jpeg);
    memset(c, 0, sizeof(*c));
    xm_state[index].enable = 0;
    xm_state[index].payload = HAL_VIDCODEC_UNSPEC;
    pthread_mutex_unlock(&_xm_mtx);

    return EXIT_SUCCESS;
}

int xm_video_destroy_all(void)
{
    for (char i = 0; i < XM_VENC_CHN_NUM; i++)
        if (xm_state[i].enable)
            xm_video_destroy(i);

    return EXIT_SUCCESS;
}

/* Taken by the video thread before its next picture: the RTSP server asks
 * from under its own locks, which the video thread's sends take, so this
 * must not wait on _xm_mtx */
static volatile char _xm_idr_req[XM_VENC_CHN_NUM];

void xm_video_request_idr(char index)
{
    if (index >= 0 && index < XM_VENC_CHN_NUM)
        _xm_idr_req[(int)index] = 1;
}

/* The smallest stream at least width x height, else the largest: JPEG
 * pictures are taken as they are, not scaled */
static int xm_jpeg_stream(short width, short height)
{
    int s = -1;

    for (int i = 0; i < _xm_info.n_streams; i++)
        if (_xm_info.stream[i].width >= width &&
            _xm_info.stream[i].height >= height &&
            (s < 0 || _xm_info.stream[i].width < _xm_info.stream[s].width))
            s = i;
    return s < 0 ? 0 : s;
}

/* The video thread takes the next picture of the snapshot stream and
 * encodes it; this waits for it. */
int xm_video_snapshot_grab(short width, short height, char quality,
    hal_jpegdata *jpeg)
{
    struct timespec deadline;
    int ret = 0, s = xm_jpeg_stream(width, height);

    pthread_mutex_lock(&_xm_mtx);
    if (_xm_jpg_run)
        _xm_snap_stream = s;
    else if (s != _xm_snap_stream && _xm_info.n_streams > 0) {
        struct xmv200_jpeg *j;

        if (!xmv200_jpeg_create(&j, _xm_info.stream[s].width,
            _xm_info.stream[s].height)) {
            if (_xm_snap_jpeg)
                xmv200_jpeg_destroy(_xm_snap_jpeg);
            _xm_snap_jpeg = j;
            _xm_snap_stream = s;
        } else
            HAL_WARNING("xm_venc", "No snapshot encoder for stream %d, "
                "taking stream %d\n", s, _xm_snap_stream);
    }
    if (!_xm_snap_jpeg && !_xm_jpg_run) {
        pthread_mutex_unlock(&_xm_mtx);
        HAL_ERROR("xm_venc", "There is no snapshot encoder!\n");
    }

    _xm_snap_quality = quality > 0 && quality <= 100 ? quality : 80;
    _xm_snap_len = -1;
    _xm_snap_req = 1;

    clock_gettime(CLOCK_REALTIME, &deadline);
    /* a software 1080p picture takes about a second */
    deadline.tv_sec += _xm_jpg_run ? 5 : 2;
    while (_xm_snap_req && ret != ETIMEDOUT)
        ret = pthread_cond_timedwait(&_xm_snap_cond, &_xm_mtx, &deadline);

    if (_xm_snap_req || _xm_snap_len <= 0) {
        _xm_snap_req = 0;
        pthread_mutex_unlock(&_xm_mtx);
        HAL_ERROR("xm_venc", "Taking a snapshot failed!\n");
    }

    if (_xm_jpg_run) {
        /* the JPEG thread's own buffer, handed over */
        jpeg->data = _xm_snap_out;
        _xm_snap_out = NULL;
    } else
        jpeg->data = malloc(_xm_snap_len);
    if (!jpeg->data) {
        pthread_mutex_unlock(&_xm_mtx);
        HAL_ERROR("xm_venc", "Allocating the snapshot failed!\n");
    }
    if (!_xm_jpg_run)
        memcpy(jpeg->data, _xm_snap_buf, _xm_snap_len);
    jpeg->jpegSize = jpeg->length = _xm_snap_len;
    pthread_mutex_unlock(&_xm_mtx);

    return EXIT_SUCCESS;
}

/* An Annex B access unit as one pack per NAL unit, as the HiSilicon and
 * Ingenic HALs give them */
static void xm_send_h26x(char index, unsigned char *buf, unsigned int len,
    char isH265, unsigned long long ts)
{
    hal_vidpack pack[16];
    hal_vidstream stream;
    unsigned int n = 0, sc = nal_find_startcode(buf, 0, len);

    while (sc < len && n < sizeof(pack) / sizeof(*pack)) {
        unsigned int scLen = buf[sc + 2] == 1 ? 3 : 4;
        unsigned int next = nal_find_startcode(buf, sc + scLen, len);
        unsigned char hdr = sc + scLen < len ? buf[sc + scLen] : 0;

        memset(&pack[n], 0, sizeof(pack[n]));
        pack[n].data = buf + sc;
        pack[n].length = next - sc;
        pack[n].offset = 0;
        pack[n].naluCnt = 1;
        pack[n].nalu[0].offset = 0;
        pack[n].nalu[0].length = next - sc;
        pack[n].nalu[0].type = isH265 ? (hdr >> 1) & 0x3F : hdr & 0x1F;
        pack[n].timestamp = ts;
        n++;
        sc = next;
    }
    if (!n) return;

    stream.pack = pack;
    stream.count = n;
    stream.seq = 0;
    (*xm_vid_cb)(index, &stream);
}

static void xm_send_jpeg(char index, unsigned char *buf, unsigned int len,
    unsigned long long ts)
{
    hal_vidpack pack;
    hal_vidstream stream;

    memset(&pack, 0, sizeof(pack));
    pack.data = buf;
    pack.length = len;
    pack.timestamp = ts;
    stream.pack = &pack;
    stream.count = 1;
    stream.seq = 0;
    (*xm_vid_cb)(index, &stream);
}

void *xm_video_thread(void)
{
    HAL_INFO("xm_venc", "Encoding thread started\n");

    while (keepRunning) {
        struct xmv200_frame f;

        if (xmv200_frame_get(&f)) {
            HAL_WARNING("xm_venc", "No picture came within 2s!\n");
            continue;
        }

        /* AE and AWB sample every picture first */
        xmv200_ae_frame(&f);

        unsigned long long ts = xm_now_us();

        pthread_mutex_lock(&_xm_mtx);
        for (char i = 0; i < XM_VENC_CHN_NUM; i++) {
            xm_chn *c = &_xm_chn[i];

            if (!xm_state[i].enable || c->stream != (int)f.chn)
                continue;
            if (c->venc && _xm_idr_req[(int)i]) {
                _xm_idr_req[(int)i] = 0;
                xmv200_venc_request_idr(c->venc);
            }
            if (c->venc) {
                /* the encoder runs on every picture of its stream, bound
                 * or not: its references stay in step */
                int len = xmv200_venc_encode(c->venc, &f, _xm_buf,
                    XM_STREAM_BUF);
                if (len < 0)
                    HAL_WARNING("xm_venc", "Channel %d: encoding failed!\n", i);
                else if (len > 0 && c->bound && xm_vid_cb)
                    xm_send_h26x(i, _xm_buf, len,
                        xm_state[i].payload == HAL_VIDCODEC_H265, ts);
            } else if (!_xm_jpg_run && c->jpeg && c->bound && xm_vid_cb) {
                if (++c->count < c->skip) continue;
                c->count = 0;
                int len = xmv200_jpeg_encode(c->jpeg, &f, c->quality,
                    _xm_buf, XM_STREAM_BUF);
                if (len > 0)
                    xm_send_jpeg(i, _xm_buf, len, ts);
            }
        }

        if (_xm_jpg_run)
            xm_jpeg_offer(&f, ts);
        else if (_xm_snap_req && _xm_snap_jpeg &&
            (int)f.chn == _xm_snap_stream) {
            _xm_snap_len = xmv200_jpeg_encode(_xm_snap_jpeg, &f,
                _xm_snap_quality, _xm_snap_buf, XM_SNAP_BUF);
            _xm_snap_req = 0;
            pthread_cond_broadcast(&_xm_snap_cond);
        }
        pthread_mutex_unlock(&_xm_mtx);

        xmv200_frame_release(&f);
    }

    HAL_INFO("xm_venc", "Shutting down encoding thread...\n");
    return NULL;
}

void xm_system_deinit(void) {}

int xm_system_init(void)
{
    const char *tunings = getenv("XMV200_TUNINGS");

    /* the sensor tunings, /usr/share/xmv200/<family>.bin by default */
    if (tunings && *tunings)
        xmv200_tunings_dir(tunings);

    return EXIT_SUCCESS;
}

int xm_system_identify(void)
{
    const char *name = xmv200_chip_name();

    if (!name)
        return 0;

    plat = HAL_PLATFORM_XM;
    snprintf(chip, sizeof(chip), "%s", name);
    for (char *p = chip; *p; p++)
        if (*p >= 'a' && *p <= 'z') *p -= 'a' - 'A';
    strcpy(family, "xiongmai-v200");
    chnCount = XM_VENC_CHN_NUM;
    chnState = (hal_chnstate*)xm_state;
    aud_thread = xm_audio_thread;
    isp_thread = NULL;
    vid_thread = xm_video_thread;
    return 1;
}

#endif
