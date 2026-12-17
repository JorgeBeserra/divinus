#pragma once

/*
 * Xiongmai V200 series (XM232, and the XM530V200, XM533 and XM535 that
 * libxmv200 also drives) on OpenIPC's open userspace, libxmv200
 * (github.com/OpenIPC/openxiongmai, MIT). The library is static, so this
 * HAL is built only when HAL_XM is defined and the binary is linked with
 * libxmv200.a (build.sh xm232).
 */

#if defined(HAL_XM)

#include "../globals.h"
#include "../tools.h"
#include "../../fmt/nal.h"

#include <xmv200.h>

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define XM_VENC_CHN_NUM 4
/* the largest picture an encoder returns: an IDR of two 1080p sensors
 * spliced stays well under it at the library's default QP */
#define XM_STREAM_BUF (2 << 20)
#define XM_SNAP_BUF (1 << 20)

extern hal_chnstate xm_state[XM_VENC_CHN_NUM];
extern int (*xm_aud_cb)(hal_audframe*);
extern int (*xm_vid_cb)(char, hal_vidstream*);

void xm_hal_deinit(void);
int xm_hal_init(void);

void xm_audio_deinit(void);
int xm_audio_init(int samplerate);
void *xm_audio_thread(void);

int xm_channel_bind(char index);
int xm_channel_grayscale(char enable);
int xm_channel_unbind(char index);

int xm_pipeline_create(char *layout, short width, short height,
    short subWidth, short subHeight, char framerate, char mirror, char flip);
void xm_pipeline_destroy(void);

int xm_region_create(char handle, hal_rect rect, short opacity);
void xm_region_destroy(char handle);
int xm_region_setbitmap(char handle, hal_bitmap *bitmap);

int xm_video_create(char index, hal_vidconfig *config);
int xm_video_destroy(char index);
int xm_video_destroy_all(void);
void xm_video_request_idr(char index);
int xm_video_snapshot_grab(short width, short height, char quality,
    hal_jpegdata *jpeg);
void *xm_video_thread(void);

void xm_system_deinit(void);
int xm_system_init(void);

int xm_system_identify(void);

#endif
