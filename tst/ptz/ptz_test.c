#include <stdarg.h>

#include "check.h"
#include "onvif.h"
#include "ptz.h"

volatile char graceful = 0, keepRunning = 1;
char chip[16] = "TEST";
struct AppConfig app_config;
NetInfo netinfo;

void network_address(char *address) { strcpy(address, "192.0.2.10"); }

/* The step motor driver: commands are recorded, the position is fixed */
#define MOTOR_CMD    0x40184d01
#define MOTOR_STATUS 0x80184d02
#define MOTOR_INFO   0x80184d03

static unsigned int cmds[16][6];
static int cmdCnt;

int ioctl(int fd, unsigned long req, ...) {
    va_list ap;
    va_start(ap, req);
    unsigned int *a = va_arg(ap, unsigned int*);
    va_end(ap);
    (void)fd;
    if (req == MOTOR_CMD) {
        if (cmdCnt < 16) memcpy(cmds[cmdCnt++], a, sizeof(cmds[0]));
    } else if (req == MOTOR_STATUS) {
        a[0] = 0xffff; a[1] = 600; a[2] = 150;
    } else if (req == MOTOR_INFO) {
        a[1] = 2400; a[2] = 600;
    } else
        return -1;
    return 0;
}

static char response[16384];
static int respLen;

int main(void) {
    CHECK(ptz_available());

    /* Right at half speed: direction 2, speed 9 of 17 */
    CHECK(!ptz_move(0.5f, 0));
    CHECK(cmdCnt == 1 && cmds[0][0] == 2 && cmds[0][1] == 9 && cmds[0][2] == 0);
    /* A new direction stops first */
    CHECK(!ptz_move(0, -1));
    CHECK(cmdCnt == 3 && cmds[1][0] == 0x12 && cmds[2][0] == 8 && cmds[2][2] == 17);
    /* Nothing to move is a stop */
    CHECK(!ptz_move(0.01f, 0));
    CHECK(cmdCnt == 4 && cmds[3][0] == 0x12);

    /* Positions are clamped to the travel */
    cmdCnt = 0;
    CHECK(!ptz_goto(5000, -3));
    CHECK(cmdCnt == 1 && cmds[0][0] == 0x11 && cmds[0][1] == 2400 && cmds[0][2] == 0);

    ptz_state st;
    CHECK(!ptz_status(&st));
    CHECK(st.x == 600 && st.y == 150 && st.max_x == 2400 && st.max_y == 600);

    /* ONVIF: ContinuousMove from the Velocity's PanTilt */
    cmdCnt = 0;
    respLen = sizeof(response);
    CHECK(onvif_respond_ptz("ContinuousMove", "<tptz:ContinuousMove><tptz:ProfileToken>000</tptz:ProfileToken>"
        "<tptz:Velocity><tt:PanTilt x=\"-1\" y=\"0\"/></tptz:Velocity></tptz:ContinuousMove>",
        response, &respLen));
    CHECK(strstr(response, "<tptz:ContinuousMoveResponse/>"));
    CHECK(cmdCnt >= 1 && cmds[cmdCnt - 1][0] == 1 && cmds[cmdCnt - 1][1] == 17);

    /* GetStatus: -1..1 over the travel */
    respLen = sizeof(response);
    CHECK(onvif_respond_ptz("GetStatus", "", response, &respLen));
    CHECK(strstr(response, "x=\"-0.500\" y=\"-0.500\""));
    CHECK(strstr(response, "<tt:PanTilt>IDLE</tt:PanTilt>"));

    /* AbsoluteMove: -1..1 back to half steps */
    cmdCnt = 0;
    respLen = sizeof(response);
    CHECK(onvif_respond_ptz("AbsoluteMove", "<tptz:Position><tt:PanTilt x=\"0\" y=\"1\"/></tptz:Position>",
        response, &respLen));
    CHECK(cmdCnt >= 1 && cmds[cmdCnt - 1][0] == 0x11 && cmds[cmdCnt - 1][1] == 1200 && cmds[cmdCnt - 1][2] == 600);

    CHECK(!onvif_respond_ptz("GetUsers", "", response, &respLen));

    /* The profiles and the services carry the PTZ */
    app_config.mp4_enable = true;
    respLen = sizeof(response);
    onvif_respond_mediaprofiles(response, &respLen);
    CHECK(strstr(response, "<tt:PTZConfiguration token=\"PTZC_1\">"));
    respLen = sizeof(response);
    CHECK(onvif_respond_device_extra("GetServices", "", response, &respLen));
    CHECK(strstr(response, "/onvif/ptz_service"));

    CHECK_DONE();
}
