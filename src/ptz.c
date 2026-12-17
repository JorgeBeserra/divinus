#include "ptz.h"

#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <unistd.h>

#ifndef MOTOR_DEV
#define MOTOR_DEV    "/dev/motor"
#endif
#define MOTOR_CMD    0x40184d01
#define MOTOR_STATUS 0x80184d02
#define MOTOR_INFO   0x80184d03

#define DIR_LEFT  1
#define DIR_RIGHT 2
#define DIR_UP    4
#define DIR_DOWN  8
#define ACT_PRESET 0x11
#define ACT_STOP   0x12

#define SPEED_MAX 17

static pthread_mutex_t ptz_mtx = PTHREAD_MUTEX_INITIALIZER;
static unsigned int ptz_last;

static int ptz_ioctl(unsigned long req, unsigned int *a) {
    int fd = open(MOTOR_DEV, O_RDWR);
    if (fd < 0) return -1;
    int ret = ioctl(fd, req, a);
    close(fd);
    return ret;
}

bool ptz_available(void) {
    return !access(MOTOR_DEV, R_OK | W_OK);
}

static int ptz_speed(float v) {
    int s = (int)lroundf(fabsf(v) * SPEED_MAX);
    if (s < 1) s = 1;
    if (s > SPEED_MAX) s = SPEED_MAX;
    return s;
}

int ptz_move(float pan, float tilt) {
    unsigned int a[6] = {0};
    if (fabsf(pan) < 0.05f) pan = 0;
    if (fabsf(tilt) < 0.05f) tilt = 0;
    if (!pan && !tilt) return ptz_stop();

    if (pan) a[0] |= pan > 0 ? DIR_RIGHT : DIR_LEFT;
    if (tilt) a[0] |= tilt > 0 ? DIR_UP : DIR_DOWN;
    a[1] = pan ? ptz_speed(pan) : 0;
    a[2] = tilt ? ptz_speed(tilt) : 0;

    pthread_mutex_lock(&ptz_mtx);
    /* The driver only changes the speed when the same direction comes
       again, so a change of direction stops first */
    if (ptz_last && ptz_last != a[0]) {
        unsigned int s[6] = {ACT_STOP};
        ptz_ioctl(MOTOR_CMD, s);
    }
    int ret = ptz_ioctl(MOTOR_CMD, a);
    ptz_last = ret ? 0 : a[0];
    pthread_mutex_unlock(&ptz_mtx);
    return ret;
}

int ptz_stop(void) {
    unsigned int a[6] = {ACT_STOP};
    pthread_mutex_lock(&ptz_mtx);
    int ret = ptz_ioctl(MOTOR_CMD, a);
    ptz_last = 0;
    pthread_mutex_unlock(&ptz_mtx);
    return ret;
}

int ptz_status(ptz_state *st) {
    unsigned int a[6] = {0}, b[6] = {0};
    if (ptz_ioctl(MOTOR_STATUS, a) || ptz_ioctl(MOTOR_INFO, b)) return -1;
    st->action = a[0];
    st->x = a[1];
    st->y = a[2];
    st->max_x = b[1];
    st->max_y = b[2];
    return 0;
}

int ptz_goto(int x, int y) {
    ptz_state st;
    if (ptz_status(&st)) return -1;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (st.max_x && x > st.max_x) x = st.max_x;
    if (st.max_y && y > st.max_y) y = st.max_y;
    unsigned int a[6] = {ACT_PRESET, x, y, 12, 12};
    pthread_mutex_lock(&ptz_mtx);
    if (ptz_last || st.action != 0xffff) {
        unsigned int s[6] = {ACT_STOP};
        ptz_ioctl(MOTOR_CMD, s);
        usleep(50000);
    }
    int ret = ptz_ioctl(MOTOR_CMD, a);
    ptz_last = 0;
    pthread_mutex_unlock(&ptz_mtx);
    return ret;
}
