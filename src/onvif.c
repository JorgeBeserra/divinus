#include "onvif.h"
#include "ptz.h"

IMPORT_STR(.rodata, "../res/onvif/capabilities.xml", capabilitiesxml);
extern const char capabilitiesxml[];
IMPORT_STR(.rodata, "../res/onvif/deviceinfo.xml", deviceinfoxml);
extern const char deviceinfoxml[];
IMPORT_STR(.rodata, "../res/onvif/discovery.xml", discoveryxml);
extern const char discoveryxml[];
IMPORT_STR(.rodata, "../res/onvif/mediaprofile.xml", mediaprofilexml);
extern const char mediaprofilexml[];
IMPORT_STR(.rodata, "../res/onvif/mediaprofiles.xml", mediaprofilesxml);
extern const char mediaprofilesxml[];
IMPORT_STR(.rodata, "../res/onvif/snapshot.xml", snapshotxml);
extern const char snapshotxml[];
IMPORT_STR(.rodata, "../res/onvif/stream.xml", streamxml);
extern const char streamxml[];
IMPORT_STR(.rodata, "../res/onvif/systemtime.xml", systemtimexml);
extern const char systemtimexml[];
IMPORT_STR(.rodata, "../res/onvif/videosources.xml", videosourcesxml);
extern const char videosourcesxml[];

const char onvifgood[] = "HTTP/1.1 200 OK\r\n" \
                         "Content-Type: application/soap+xml; charset=utf-8\r\n" \
                         "Connection: close\r\n" \
                         "\r\n";

extern NetInfo netinfo;
static FILE *onvif_open_mac(void);
pthread_t onvifPid = 0;

int start_onvif(void) {
    pthread_attr_t thread_attr;
    pthread_attr_init(&thread_attr);
    size_t stacksize;
    pthread_attr_getstacksize(&thread_attr, &stacksize);
    size_t new_stacksize = 16 * 1024;
    if (pthread_attr_setstacksize(&thread_attr, new_stacksize))
        HAL_DANGER("onvif", "Can't set stack size %zu\n", new_stacksize);
    pthread_create(&onvifPid, &thread_attr, (void *(*)(void *))onvif_thread, NULL);
    if (pthread_attr_setstacksize(&thread_attr, stacksize))
        HAL_DANGER("onvif", "Can't set stack size %zu\n", stacksize);
    pthread_attr_destroy(&thread_attr);
}

void stop_onvif(void) {
    pthread_join(onvifPid, NULL);
}

void *onvif_thread(void) {
    struct ifaddrs *ifaddr, *ifa;
    char request[4096], response[4096];
    int servfd, reqLen;
    struct sockaddr_in servaddr, clntaddr;
    socklen_t clntsz;

    if ((servfd = socket(AF_INET, SOCK_DGRAM, 0)) == -1) {
        HAL_DANGER("onvif", "Failed to create socket!\n");
        return (void*)EXIT_FAILURE;
    }

    memset(&servaddr, 0, sizeof(servaddr));
    servaddr.sin_family = AF_INET;
    servaddr.sin_addr.s_addr = INADDR_ANY;
    servaddr.sin_port = htons(3702);

    struct ip_mreq group = {
        .imr_multiaddr.s_addr = inet_addr("239.255.255.250"),
        .imr_interface.s_addr = htonl(INADDR_ANY)
    };

    if (bind(servfd, (struct sockaddr *)&servaddr, sizeof(servaddr)) == -1) {
        HAL_DANGER("onvif", "Failed to bind socket!\n");
        return (void*)EXIT_FAILURE;
    }

    bool joined = false, joinReported = false;

    while (keepRunning) {
        if (!joined) {
            joined = !setsockopt(servfd, IPPROTO_IP, IP_ADD_MEMBERSHIP,
                (char *)&group, sizeof(group));
            if (!joined) {
                /* Without a default route the kernel cannot choose the
                   interface for INADDR_ANY (ENODEV), so name the one that
                   holds our address */
                char address[INET_ADDRSTRLEN];
                network_address(address);
                if (!EMPTY(address)) {
                    group.imr_interface.s_addr = inet_addr(address);
                    joined = !setsockopt(servfd, IPPROTO_IP, IP_ADD_MEMBERSHIP,
                        (char *)&group, sizeof(group));
                    group.imr_interface.s_addr = htonl(INADDR_ANY);
                }
            }
            if (!joined && !joinReported) {
                HAL_WARNING("onvif", "Failed to join the discovery group, retrying: %s\n",
                    strerror(errno));
                joinReported = true;
            }
        }

        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(servfd, &readfds);

        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        int ret = select(servfd + 1, &readfds, NULL, NULL, &tv);
        if (ret < 0) {
            HAL_DANGER("onvif", "Polling using select failed: %s\n", strerror(errno));
            continue;
        } else if (!ret) continue;

        clntsz = sizeof(clntaddr);
        /* Keep one byte for the terminating zero */
        if ((reqLen = recvfrom(servfd, request, sizeof(request) - 1, 0, (struct sockaddr *)&clntaddr, &clntsz)) < 0)
            continue;

        request[reqLen] = '\0';
#ifdef DEBUG_ONVIF
        HAL_INFO("onvif", "Received message: %s\n", msgbuf);
#endif

        if (!CONTAINS(request, "http://schemas.xmlsoap.org/ws/2005/04/discovery/Probe"))
            continue;

        char device_name[64], device_url[128], msgid[100] = "";
        /* One identity for the whole run: a client that probes twice, or
           hears us on two paths, would list a new uuid as a second camera */
        static char device_uuid[64];
        if (!device_uuid[0]) {
            /* from the MAC, so it also survives a restart; random without one */
            unsigned int m[6];
            FILE *f = onvif_open_mac();
            if (f && fscanf(f, "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6)
                snprintf(device_uuid, sizeof(device_uuid),
                    "urn:uuid:d1f1e5a0-0000-4000-8000-%02x%02x%02x%02x%02x%02x",
                    m[0], m[1], m[2], m[3], m[4], m[5]);
            else {
                char uuid[37];
                uuid_generate(uuid);
                snprintf(device_uuid, sizeof(device_uuid), "urn:uuid:%s", uuid);
            }
            if (f) fclose(f);
        }
        snprintf(device_name, sizeof(device_name), "Divinus");
        char address[INET_ADDRSTRLEN];
        network_address(address);
        snprintf(device_url, sizeof(device_url), "http://%s:%d/onvif/device_service",
            address, app_config.web_port);
    
        char *msgid_init = strstr(request, "MessageID>");
        if (msgid_init) {
            msgid_init += 10;
            char *msgid_end = strstr(msgid_init, "<");
            if (msgid_end && (msgid_end - msgid_init) < sizeof(msgid)) {
                strncpy(msgid, msgid_init, msgid_end - msgid_init);
                msgid[msgid_end - msgid_init] = '\0';
            }
        }
        
        int respLen = snprintf(response, sizeof(response), discoveryxml,
            device_uuid, msgid, device_uuid, device_name, device_url);
    
        HAL_INFO("onvif", "Sending discovery response to %s:%d\n", 
                 inet_ntoa(clntaddr.sin_addr), ntohs(clntaddr.sin_port));
    
        if (sendto(servfd, response, strlen(response), 0, (struct sockaddr *)&clntaddr, clntsz) < 0)
            HAL_WARNING("onvif", "Failed to send discovery response: %s\n", strerror(errno));
    }

    close(servfd);
    return (void*)EXIT_SUCCESS;
}

char* onvif_extract_soap_action(const char* soap_data) {
    static char action[128];
    char *action_start = NULL;

    char *body_start = strstr(soap_data, "Body");
    if (!body_start) return NULL;

    body_start = strchr(body_start, '>');
    if (!body_start) return NULL;
    body_start++;

    while (*body_start && isspace(*body_start)) body_start++;

    if (*body_start != '<') return NULL;
    body_start++;

    /* The name ends at a space, a '>' or a '/', and may carry a namespace
       prefix ("tds:GetCapabilities"), which is not part of the action */
    char *action_end = action_start = body_start;
    while (*action_end && !isspace((unsigned char)*action_end) &&
        *action_end != '>' && *action_end != '/') {
        if (*action_end == ':') action_start = action_end + 1;
        action_end++;
    }

    int action_len = action_end - action_start;
    if (action_len <= 0) return NULL;
    if (action_len >= sizeof(action)) action_len = sizeof(action) - 1;

    strncpy(action, action_start, action_len);
    action[action_len] = '\0';

    return action;
}

bool onvif_is_preauth_action(const char *action) {
    if (!action || EMPTY(action))
        return false;

    if (EQUALS(action, "GetCapabilities") ||
        EQUALS(action, "GetSystemDateAndTime"))
        return true;

    return false;
}

/* Copies the text of the first element with the given name, whatever its
   namespace prefix is (<Username> or <wsse:Username>), and optionally the
   attributes of its opening tag. Fails if the element is missing or if the
   text or the attributes do not fit. */
static bool onvif_xml_value(const char *xml, const char *name,
    char *value, size_t valueSize, char *attrs, size_t attrsSize) {
    size_t nameLen = strlen(name);
    const char *tag = xml;

    while ((tag = strchr(tag, '<'))) {
        const char *local = ++tag, *end = tag;
        while (*end && *end != '>' && *end != '/' && !isspace((unsigned char)*end)) {
            if (*end == ':') local = end + 1;
            end++;
        }
        if (*tag == '/' || (size_t)(end - local) != nameLen || strncmp(local, name, nameLen))
            continue;

        const char *open = strchr(end, '>');
        if (!open || open[-1] == '/') return false;
        const char *text = open + 1, *close = strchr(text, '<');
        if (!close) return false;
        if (close[1] != '/') continue;

        if (attrs) {
            size_t attrsLen = open - end;
            if (attrsLen >= attrsSize) return false;
            memcpy(attrs, end, attrsLen);
            attrs[attrsLen] = '\0';
        }

        while (text < close && isspace((unsigned char)*text)) text++;
        while (close > text && isspace((unsigned char)close[-1])) close--;
        size_t len = close - text;
        if (len >= valueSize) return false;
        memcpy(value, text, len);
        value[len] = '\0';
        return true;
    }
    return false;
}

bool onvif_validate_soap_auth(const char *soap_data) {
    char created[64], nonce[64], pass[64], pass_attrs[256], user[64];

    if (!onvif_xml_value(soap_data, "Username", user, sizeof(user), NULL, 0))
        return false;

    if (!EQUALS(user, app_config.onvif_auth_user)) {
        HAL_WARNING("onvif", "Invalid username: %s\n", user);
        return false;
    }

    if (!onvif_xml_value(soap_data, "Password", pass, sizeof(pass),
            pass_attrs, sizeof(pass_attrs)))
        return false;

    if (CONTAINS(pass_attrs, "PasswordDigest")) {
        char digest_comp[SHA1_DIGEST_SIZE] = {0}, nonce_dec[64], pass_dec[64];
        sha1_context ctx;

        if (!onvif_xml_value(soap_data, "Nonce", nonce, sizeof(nonce), NULL, 0))
            return false;

        if (!onvif_xml_value(soap_data, "Created", created, sizeof(created), NULL, 0))
            return false;

        int nonce_len = base64_decode(nonce_dec, nonce, sizeof(nonce_dec));
        if (nonce_len < 0) return false;

        sha1_init(&ctx);
        sha1_update(&ctx, (unsigned char *)nonce_dec, nonce_len);
        sha1_update(&ctx, (unsigned char *)created, strlen(created));
        sha1_update(&ctx, (unsigned char *)app_config.onvif_auth_pass, strlen(app_config.onvif_auth_pass));
        sha1_final(digest_comp, &ctx);

        int pass_len = base64_encode(pass_dec, digest_comp, SHA1_DIGEST_SIZE);
        if (pass_len < 0) return false;
        pass_dec[pass_len] = '\0';

        bool valid = !memcmp(pass, pass_dec, pass_len);
        if (valid)
            HAL_INFO("onvif", "Valid password digest!\n");
        else
            HAL_WARNING("onvif", "Invalid password digest!\n");
        return valid;
    } else {
        bool valid = EQUALS(pass, app_config.onvif_auth_pass);
        if (valid)
            HAL_INFO("onvif", "Valid password provided!\n");
        else
            HAL_WARNING("onvif", "Invalid password provided!\n");
        return valid;
    }
}

void onvif_respond_capabilities(char *response, int *respLen) {
    if (!response || !respLen) return;

    int maxLen = *respLen;
    int headerLen = strlen(onvifgood);
    memcpy(response, onvifgood, headerLen);
    *respLen = headerLen;

    char address[INET_ADDRSTRLEN], events[512] = "";
    network_address(address);
    /* Some VMS (Multi GIGA) only go on to the stream after subscribing to
       events: announce the service (it takes subscriptions, sends nothing) */
    snprintf(events, sizeof(events),
            "        <tt:Events>\n"
            "          <tt:XAddr>http://%s:%d/onvif/event_service</tt:XAddr>\n"
            "          <tt:WSSubscriptionPolicySupport>false</tt:WSSubscriptionPolicySupport>\n"
            "          <tt:WSPullPointSupport>false</tt:WSPullPointSupport>\n"
            "          <tt:WSPausableSubscriptionManagerInterfaceSupport>false</tt:WSPausableSubscriptionManagerInterfaceSupport>\n"
            "        </tt:Events>\n", address, app_config.web_port);
    *respLen += snprintf(response + headerLen, maxLen - headerLen,
        capabilitiesxml,
        address, app_config.web_port,    // Device
        events,
        address, app_config.web_port,    // Media
        address, app_config.web_port);   // PTZ
}

void onvif_respond_deviceinfo(char *response, int *respLen) {
    if (!response || !respLen) return;

    int maxLen = *respLen;
    int headerLen = strlen(onvifgood);
    memcpy(response, onvifgood, headerLen);
    *respLen = headerLen;

    *respLen += snprintf(response + headerLen, maxLen - headerLen,
        deviceinfoxml,
        "OpenIPC", "IP Camera", "1.0", "To be replaced", chip);
}

void onvif_respond_mediaprofiles(char *response, int *respLen) {
    if (!response || !respLen) return;

    char profile[12288];
    char profileCnt = 0;
    int profileLen = 0;

    if (app_config.mp4_enable) {
        profileLen += sprintf(&profile[profileLen], mediaprofilexml,
            "MainStream", "000",
            profileCnt + 1, profileCnt + 1,
            app_config.mp4_height, app_config.mp4_width,
            profileCnt + 1, profileCnt + 1,
            app_config.mp4_codecH265 ? "H265" : "H264",
            app_config.mp4_width, app_config.mp4_height,
            app_config.mp4_fps, app_config.mp4_bitrate, app_config.mp4_gop ? app_config.mp4_gop : app_config.mp4_fps * 2, onvif_ptz_profile_conf());
        profileCnt++;
    }

    /* A second H.264 profile on the same stream: VMSs show their grid from
       the second (sub) profile and leave the tile empty without one */
    if (app_config.mp4_enable && !app_config.mjpeg_enable) {
        profileLen += sprintf(&profile[profileLen], mediaprofilexml,
            "SubStream", "001",
            profileCnt + 1, profileCnt + 1,
            app_config.mp4_height, app_config.mp4_width,
            profileCnt + 1, profileCnt + 1,
            app_config.mp4_codecH265 ? "H265" : "H264",
            app_config.mp4_width, app_config.mp4_height,
            app_config.mp4_fps, app_config.mp4_bitrate, app_config.mp4_gop ? app_config.mp4_gop : app_config.mp4_fps * 2, onvif_ptz_profile_conf());
        profileCnt++;
    }

    if (app_config.mjpeg_enable) {
        profileLen += sprintf(&profile[profileLen], mediaprofilexml,
            "SubStream", "001",
            profileCnt + 1, profileCnt + 1,
            app_config.mjpeg_height, app_config.mjpeg_width,
            profileCnt + 1, profileCnt + 1,
            "JPEG", app_config.mjpeg_width, app_config.mjpeg_height,
            app_config.mjpeg_fps, app_config.mjpeg_bitrate, app_config.mjpeg_fps * 2, onvif_ptz_profile_conf());
        profileCnt++;
    }

    int maxLen = *respLen;
    int headerLen = strlen(onvifgood);
    memcpy(response, onvifgood, headerLen);
    *respLen = headerLen;

    *respLen += snprintf(response + headerLen, maxLen - headerLen,
        mediaprofilesxml,
        profile);
}

void onvif_respond_snapshot(char *response, int *respLen) {
    if (!response || !respLen) return;

    char snapshot_url[256];
    char address[INET_ADDRSTRLEN];
    network_address(address);

    /* Never with credentials in it. /onvif answers before the web UI's own
       auth check, and ONVIF auth is a separate setting that defaults off, so
       the web admin's user:password in this URI went to anyone who asked --
       and unlocked the whole /api. A client authenticates to the URI it is
       given, as it does for every other camera. */
    snprintf(snapshot_url, sizeof(snapshot_url), "http://%s:%d/image.jpg",
        address, app_config.web_port);

    int maxLen = *respLen;
    int headerLen = strlen(onvifgood);
    memcpy(response, onvifgood, headerLen);
    *respLen = headerLen;

    *respLen += snprintf(response + headerLen, maxLen - headerLen,
        snapshotxml,
        snapshot_url);
}

/* The path is ignored by the RTSP server. Xiongmai VMSs (Multi Station,
   CMS) take the channel and stream from an XM-style path and never open a
   bare "/" URI: onvif.xm_stream_uri gives them the one their own cameras
   give. */
void onvif_stream_uri(char *uri, int len, int stream) {
    char address[INET_ADDRSTRLEN];
    network_address(address);
    if (!app_config.onvif_xm_stream_uri)
        snprintf(uri, len, "rtsp://%s:%d/", address, app_config.rtsp_port);
    else
        snprintf(uri, len, "rtsp://%s:%d/user=admin_password=_channel=0_stream=%d&amp;onvif=0.sdp?real_stream",
            address, app_config.rtsp_port, stream);
}

void onvif_respond_stream(char *response, int *respLen) {
    if (!response || !respLen) return;

    char stream_url[256];
    char address[INET_ADDRSTRLEN];
    network_address(address);

    /* Without the RTSP credentials, for the same reason as the snapshot URI. */
    onvif_stream_uri(stream_url, sizeof(stream_url), 0);

    int maxLen = *respLen;
    int headerLen = strlen(onvifgood);
    memcpy(response, onvifgood, headerLen);
    *respLen = headerLen;

    *respLen += snprintf(response + headerLen, maxLen - headerLen,
        streamxml,
        stream_url);
}

static char onvif_time_type[16] = "NTP", onvif_tz[64];

/* The POSIX TZ reported to clients: the one a client set, else
   onvif.timezone, else the TZ environment variable, else UTC */
const char *onvif_timezone(void) {
    if (!onvif_tz[0]) {
        const char *tz = app_config.onvif_timezone[0] ? app_config.onvif_timezone : getenv("TZ");
        snprintf(onvif_tz, sizeof(onvif_tz), "%s", tz && *tz ? tz : "UTC0");
    }
    return onvif_tz;
}

/* /sys/class/net/<interface>/address of the interface we answer on */
static FILE *onvif_open_mac(void) {
    char path[64];
    FILE *f = NULL;
    if (netinfo.count) {
        snprintf(path, sizeof(path), "/sys/class/net/%s/address", netinfo.intf[0]);
        f = fopen(path, "r");
    }
    if (!f) f = fopen("/sys/class/net/eth0/address", "r");
    if (!f) f = fopen("/sys/class/net/wlan0/address", "r");
    return f;
}

/* the number in <...name>NUMBER</...name>, whatever the prefix */
static int onvif_xml_int(const char *xml, const char *name, int *out) {
    char pat[32];
    snprintf(pat, sizeof(pat), "%s>", name);
    const char *p = xml;
    while ((p = strstr(p, pat))) {
        if (p > xml && (p[-1] == ':' || p[-1] == '<')) {
            const char *q = p + strlen(pat);
            if (*q >= '0' && *q <= '9') { *out = atoi(q); return 1; }
        }
        p += strlen(pat);
    }
    return 0;
}

/* SetSystemDateAndTime: a client told "ok" reads the time back and sets it
   again until it changed, so really set the clock */
bool onvif_set_systemtime(const char *soap) {
    if (!soap) return false;
    const char *t = strstr(soap, "DateTimeType>");
    if (t) {
        t += 13;
        snprintf(onvif_time_type, sizeof(onvif_time_type), "%s",
            !strncmp(t, "Manual", 6) ? "Manual" : "NTP");
    }
    const char *tz = strstr(soap, "TZ>");
    if (tz && tz[-1] != '/') {
        tz += 3;
        int i = 0;
        while (tz[i] && tz[i] != '<' && i < (int)sizeof(onvif_tz) - 1) { onvif_tz[i] = tz[i]; i++; }
        onvif_tz[i] = 0;
        if (!i) strcpy(onvif_tz, "UTC");
    }
    const char *u = strstr(soap, "UTCDateTime");
    if (u && !strncmp(onvif_time_type, "Manual", 6)) {
        struct tm tm = {0};
        int Y, M, D, h, m, sec;
        if (onvif_xml_int(u, "Year", &Y) && onvif_xml_int(u, "Month", &M) && onvif_xml_int(u, "Day", &D) &&
            onvif_xml_int(u, "Hour", &h) && onvif_xml_int(u, "Minute", &m) && onvif_xml_int(u, "Second", &sec)) {
            tm.tm_year = Y - 1900; tm.tm_mon = M - 1; tm.tm_mday = D;
            tm.tm_hour = h; tm.tm_min = m; tm.tm_sec = sec;
            struct timeval tv = { .tv_sec = timegm(&tm), .tv_usec = 0 };
            if (tv.tv_sec > 0 && settimeofday(&tv, NULL))
                HAL_WARNING("onvif", "settimeofday failed\n");
        }
    }
    return true;
}

void onvif_respond_systemtime(char *response, int *respLen) {
    if (!response || !respLen) return;

    time_t now;
    struct tm tm_info;

    time(&now);
    gmtime_r(&now, &tm_info);

    int maxLen = *respLen;
    int headerLen = strlen(onvifgood);
    memcpy(response, onvifgood, headerLen);
    *respLen = headerLen;

    *respLen += snprintf(response + headerLen, maxLen - headerLen,
        systemtimexml, onvif_time_type, onvif_timezone(),
        tm_info.tm_hour, tm_info.tm_min, tm_info.tm_sec,
        tm_info.tm_year + 1900, tm_info.tm_mon + 1, tm_info.tm_mday);
}

void onvif_respond_videosources(char *response, int *respLen) {
    if (!response || !respLen) return;

    int width = app_config.mp4_enable ?
        app_config.mp4_width : app_config.mjpeg_width;
    int height = app_config.mp4_enable ?
        app_config.mp4_height : app_config.mjpeg_height;
    int framerate = app_config.mp4_enable ?
        app_config.mp4_fps : app_config.mjpeg_fps;

    int maxLen = *respLen;
    int headerLen = strlen(onvifgood);
    memcpy(response, onvifgood, headerLen);
    *respLen = headerLen;

    *respLen += snprintf(response + headerLen, maxLen - headerLen,
        videosourcesxml,
        framerate, width, height);
}
/* PTZ service, over the step motors of /dev/motor (ptz.c) */

#define PTZ_SPACE_VEL "http://www.onvif.org/ver10/tptz/PanTiltSpaces/VelocityGenericSpace"
#define PTZ_SPACE_POS "http://www.onvif.org/ver10/tptz/PanTiltSpaces/PositionGenericSpace"
#define PTZ_SPACE_TRN "http://www.onvif.org/ver10/tptz/PanTiltSpaces/TranslationGenericSpace"
#define PTZ_SPACE_SPD "http://www.onvif.org/ver10/tptz/PanTiltSpaces/GenericSpeedSpace"

static const char ptzhead[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<s:Envelope xmlns:s=\"http://www.w3.org/2003/05/soap-envelope\" "
    "xmlns:tptz=\"http://www.onvif.org/ver20/ptz/wsdl\" xmlns:tt=\"http://www.onvif.org/ver10/schema\">"
    "<s:Body>";
static const char ptztail[] = "</s:Body></s:Envelope>";

static const char ptzconf[] =
    "<tt:Name>PTZ</tt:Name><tt:UseCount>1</tt:UseCount>"
    "<tt:NodeToken>PTZNode_1</tt:NodeToken>"
    "<tt:DefaultAbsolutePantTiltPositionSpace>" PTZ_SPACE_POS "</tt:DefaultAbsolutePantTiltPositionSpace>"
    "<tt:DefaultRelativePanTiltTranslationSpace>" PTZ_SPACE_TRN "</tt:DefaultRelativePanTiltTranslationSpace>"
    "<tt:DefaultContinuousPanTiltVelocitySpace>" PTZ_SPACE_VEL "</tt:DefaultContinuousPanTiltVelocitySpace>"
    "<tt:DefaultPTZSpeed><tt:PanTilt x=\"0.5\" y=\"0.5\" space=\"" PTZ_SPACE_SPD "\"/></tt:DefaultPTZSpeed>"
    "<tt:DefaultPTZTimeout>PT10S</tt:DefaultPTZTimeout>"
    "<tt:PanTiltLimits><tt:Range><tt:URI>" PTZ_SPACE_POS "</tt:URI>"
    "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
    "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:Range></tt:PanTiltLimits>";

static const char ptzspaces[] =
    "<tt:AbsolutePanTiltPositionSpace><tt:URI>" PTZ_SPACE_POS "</tt:URI>"
    "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
    "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:AbsolutePanTiltPositionSpace>"
    "<tt:RelativePanTiltTranslationSpace><tt:URI>" PTZ_SPACE_TRN "</tt:URI>"
    "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
    "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:RelativePanTiltTranslationSpace>"
    "<tt:ContinuousPanTiltVelocitySpace><tt:URI>" PTZ_SPACE_VEL "</tt:URI>"
    "<tt:XRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:XRange>"
    "<tt:YRange><tt:Min>-1</tt:Min><tt:Max>1</tt:Max></tt:YRange></tt:ContinuousPanTiltVelocitySpace>"
    "<tt:PanTiltSpeedSpace><tt:URI>" PTZ_SPACE_SPD "</tt:URI>"
    "<tt:XRange><tt:Min>0</tt:Min><tt:Max>1</tt:Max></tt:XRange></tt:PanTiltSpeedSpace>";

const char *onvif_ptz_profile_conf(void) {
    static char conf[2048];
    if (!ptz_available()) return "";
    snprintf(conf, sizeof(conf),
        "        <tt:PTZConfiguration token=\"PTZC_1\">%s</tt:PTZConfiguration>\n", ptzconf);
    return conf;
}

/* x="..." and y="..." of the first <...PanTilt .../> in the body */
static bool onvif_ptz_pantilt(const char *soap, const char *within, float *x, float *y) {
    const char *p = soap;
    if (within && !(p = strstr(p, within))) return false;
    if (!(p = strstr(p, "PanTilt"))) return false;
    const char *end = strchr(p, '>');
    if (!end) return false;
    const char *px = strstr(p, " x=\""), *py = strstr(p, " y=\"");
    *x = (px && px < end) ? strtof(px + 4, NULL) : 0;
    *y = (py && py < end) ? strtof(py + 4, NULL) : 0;
    return true;
}

static float ptz_norm(int v, int max) {
    return max > 0 ? 2.0f * v / max - 1.0f : 0;
}

static int ptz_denorm(float v, int max) {
    if (v < -1) v = -1;
    if (v > 1) v = 1;
    return (int)((v + 1.0f) * max / 2);
}

bool onvif_respond_ptz(const char *action, const char *soap, char *response, int *respLen) {
    char body[4096];
    int n = -1;
    float x, y;
    ptz_state st;

    if (EQUALS(action, "GetServiceCapabilities")) {
        n = snprintf(body, sizeof(body), "<tptz:GetServiceCapabilitiesResponse>"
            "<tptz:Capabilities EFlip=\"false\" Reverse=\"false\" GetCompatibleConfigurations=\"false\" MoveStatus=\"true\" StatusPosition=\"true\"/>"
            "</tptz:GetServiceCapabilitiesResponse>");
    } else if (EQUALS(action, "GetNodes") || EQUALS(action, "GetNode")) {
        n = snprintf(body, sizeof(body),
            "<tptz:%sResponse><tptz:PTZNode token=\"PTZNode_1\" FixedHomePosition=\"true\">"
            "<tt:Name>PTZNode_1</tt:Name><tt:SupportedPTZSpaces>%s</tt:SupportedPTZSpaces>"
            "<tt:MaximumNumberOfPresets>0</tt:MaximumNumberOfPresets><tt:HomeSupported>true</tt:HomeSupported>"
            "</tptz:PTZNode></tptz:%sResponse>",
            action, ptzspaces, action);
    } else if (EQUALS(action, "GetConfigurations") || EQUALS(action, "GetConfiguration")) {
        n = snprintf(body, sizeof(body),
            "<tptz:%sResponse><tptz:PTZConfiguration token=\"PTZC_1\">%s</tptz:PTZConfiguration></tptz:%sResponse>",
            action, ptzconf, action);
    } else if (EQUALS(action, "GetConfigurationOptions")) {
        n = snprintf(body, sizeof(body),
            "<tptz:GetConfigurationOptionsResponse><tptz:PTZConfigurationOptions>"
            "<tt:Spaces>%s</tt:Spaces><tt:PTZTimeout><tt:Min>PT1S</tt:Min><tt:Max>PT60S</tt:Max></tt:PTZTimeout>"
            "</tptz:PTZConfigurationOptions></tptz:GetConfigurationOptionsResponse>", ptzspaces);
    } else if (EQUALS(action, "ContinuousMove")) {
        if (!onvif_ptz_pantilt(soap, "Velocity", &x, &y)) x = y = 0;
        ptz_move(x, y);
        n = snprintf(body, sizeof(body), "<tptz:ContinuousMoveResponse/>");
    } else if (EQUALS(action, "Stop")) {
        ptz_stop();
        n = snprintf(body, sizeof(body), "<tptz:StopResponse/>");
    } else if (EQUALS(action, "AbsoluteMove")) {
        if (!ptz_status(&st) && onvif_ptz_pantilt(soap, "Position", &x, &y))
            ptz_goto(ptz_denorm(x, st.max_x), ptz_denorm(y, st.max_y));
        n = snprintf(body, sizeof(body), "<tptz:AbsoluteMoveResponse/>");
    } else if (EQUALS(action, "RelativeMove")) {
        if (!ptz_status(&st) && onvif_ptz_pantilt(soap, "Translation", &x, &y))
            ptz_goto(st.x + (int)(x * st.max_x / 2), st.y + (int)(y * st.max_y / 2));
        n = snprintf(body, sizeof(body), "<tptz:RelativeMoveResponse/>");
    } else if (EQUALS(action, "GotoHomePosition")) {
        if (!ptz_status(&st)) ptz_goto(st.max_x / 2, st.max_y / 2);
        n = snprintf(body, sizeof(body), "<tptz:GotoHomePositionResponse/>");
    } else if (EQUALS(action, "GetPresets")) {
        n = snprintf(body, sizeof(body), "<tptz:GetPresetsResponse/>");
    } else if (EQUALS(action, "GetStatus")) {
        if (ptz_status(&st)) memset(&st, 0, sizeof(st));
        char now[32];
        time_t t = time(NULL);
        strftime(now, sizeof(now), "%Y-%m-%dT%H:%M:%SZ", gmtime(&t));
        n = snprintf(body, sizeof(body),
            "<tptz:GetStatusResponse><tptz:PTZStatus>"
            "<tt:Position><tt:PanTilt x=\"%.3f\" y=\"%.3f\" space=\"" PTZ_SPACE_POS "\"/></tt:Position>"
            "<tt:MoveStatus><tt:PanTilt>%s</tt:PanTilt></tt:MoveStatus>"
            "<tt:UtcTime>%s</tt:UtcTime></tptz:PTZStatus></tptz:GetStatusResponse>",
            ptz_norm(st.x, st.max_x), ptz_norm(st.y, st.max_y),
            st.action == 0xffff ? "IDLE" : "MOVING", now);
    }
    if (n < 0) return false;

    int maxLen = *respLen;
    int headerLen = strlen(onvifgood);
    memcpy(response, onvifgood, headerLen);
    *respLen = headerLen + snprintf(response + headerLen, maxLen - headerLen,
        "%s%s%s", ptzhead, body, ptztail);
    return true;
}

static void onvif_wrap(char *response, int *respLen, const char *ns, const char *body) {
    int maxLen = *respLen;
    int headerLen = strlen(onvifgood);
    memcpy(response, onvifgood, headerLen);
    *respLen = headerLen + snprintf(response + headerLen, maxLen - headerLen,
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<s:Envelope xmlns:s=\"http://www.w3.org/2003/05/soap-envelope\" %s "
        "xmlns:tt=\"http://www.onvif.org/ver10/schema\"><s:Body>%s</s:Body></s:Envelope>",
        ns, body);
}

#define NS_TDS "xmlns:tds=\"http://www.onvif.org/ver10/device/wsdl\" xmlns:trt=\"http://www.onvif.org/ver10/media/wsdl\" xmlns:tptz=\"http://www.onvif.org/ver20/ptz/wsdl\" xmlns:tev=\"http://www.onvif.org/ver10/events/wsdl\" xmlns:tr2=\"http://www.onvif.org/ver20/media/wsdl\""

bool onvif_respond_device_extra(const char *action, const char *soap, char *response, int *respLen) {
    char body[3072], address[INET_ADDRSTRLEN];
    network_address(address);
    int p = app_config.web_port;

    if (EQUALS(action, "GetServices")) {
        static const char svc[] =
            "<tds:Service><tds:Namespace>%s</tds:Namespace><tds:XAddr>http://%s:%d/onvif/%s</tds:XAddr>"
            "%s<tds:Version><tt:Major>2</tt:Major><tt:Minor>40</tt:Minor></tds:Version></tds:Service>";
        bool caps = CONTAINS(soap, "IncludeCapability>true") || CONTAINS(soap, "IncludeCapability>TRUE")
            || CONTAINS(soap, "IncludeCapability>1");
        int n = snprintf(body, sizeof(body), "<tds:GetServicesResponse>");
        n += snprintf(body + n, sizeof(body) - n, svc,
            "http://www.onvif.org/ver10/device/wsdl", address, p, "device_service",
            caps ? "<tds:Capabilities><tds:Capabilities>"
                "<tds:Network IPFilter=\"false\" ZeroConfiguration=\"false\" IPVersion6=\"false\" DynDNS=\"false\"/>"
                "<tds:Security UsernameToken=\"true\" HttpDigest=\"false\"/>"
                "<tds:System DiscoveryResolve=\"true\" DiscoveryBye=\"false\" RemoteDiscovery=\"false\" SystemBackup=\"false\" SystemLogging=\"false\" FirmwareUpgrade=\"false\"/>"
                "</tds:Capabilities></tds:Capabilities>" : "");
        n += snprintf(body + n, sizeof(body) - n, svc,
            "http://www.onvif.org/ver10/media/wsdl", address, p, "media_service",
            caps ? "<tds:Capabilities><trt:Capabilities SnapshotUri=\"false\" Rotation=\"false\">"
                "<trt:ProfileCapabilities MaximumNumberOfProfiles=\"2\"/>"
                "<trt:StreamingCapabilities RTPMulticast=\"false\" RTP_TCP=\"true\" RTP_RTSP_TCP=\"true\"/>"
                "</trt:Capabilities></tds:Capabilities>" : "");
        n += snprintf(body + n, sizeof(body) - n, svc,
                "http://www.onvif.org/ver20/media/wsdl", address, p, "media2_service",
                caps ? "<tds:Capabilities><tr2:Capabilities SnapshotUri=\"true\" Rotation=\"false\" VideoSourceMode=\"false\" OSD=\"false\" Mask=\"false\" SourceMask=\"false\">"
                    "<tr2:ProfileCapabilities MaximumNumberOfProfiles=\"2\"/>"
                    "<tr2:StreamingCapabilities RTSPStreaming=\"true\" RTPMulticast=\"false\" RTP_RTSP_TCP=\"true\" NonAggregateControl=\"false\" AutoStartMulticast=\"false\"/>"
                    "</tr2:Capabilities></tds:Capabilities>" : "");
        n += snprintf(body + n, sizeof(body) - n, svc,
            "http://www.onvif.org/ver10/events/wsdl", address, p, "event_service",
            caps ? "<tds:Capabilities><tev:Capabilities WSSubscriptionPolicySupport=\"false\" WSPullPointSupport=\"true\" WSPausableSubscriptionManagerInterfaceSupport=\"false\"/></tds:Capabilities>" : "");
        if (ptz_available())
            n += snprintf(body + n, sizeof(body) - n, svc,
                "http://www.onvif.org/ver20/ptz/wsdl", address, p, "ptz_service",
                caps ? "<tds:Capabilities><tptz:Capabilities EFlip=\"false\" Reverse=\"false\"/></tds:Capabilities>" : "");
        snprintf(body + n, sizeof(body) - n, "</tds:GetServicesResponse>");
    } else if (EQUALS(action, "GetScopes")) {
        snprintf(body, sizeof(body), "<tds:GetScopesResponse>"
            "<tds:Scopes><tt:ScopeDef>Fixed</tt:ScopeDef><tt:ScopeItem>onvif://www.onvif.org/type/video_encoder</tt:ScopeItem></tds:Scopes>"
            "<tds:Scopes><tt:ScopeDef>Fixed</tt:ScopeDef><tt:ScopeItem>onvif://www.onvif.org/type/ptz</tt:ScopeItem></tds:Scopes>"
            "<tds:Scopes><tt:ScopeDef>Fixed</tt:ScopeDef><tt:ScopeItem>onvif://www.onvif.org/Profile/Streaming</tt:ScopeItem></tds:Scopes>"
            "<tds:Scopes><tt:ScopeDef>Fixed</tt:ScopeDef><tt:ScopeItem>onvif://www.onvif.org/name/Divinus</tt:ScopeItem></tds:Scopes>"
            "</tds:GetScopesResponse>");
    } else if (EQUALS(action, "GetHostname")) {
        char host[64] = "camera";
        gethostname(host, sizeof(host));
        snprintf(body, sizeof(body), "<tds:GetHostnameResponse><tds:HostnameInformation>"
            "<tt:FromDHCP>false</tt:FromDHCP><tt:Name>%s</tt:Name></tds:HostnameInformation></tds:GetHostnameResponse>", host);
    } else if (EQUALS(action, "GetNetworkInterfaces")) {
        char mac[32] = "00:00:00:00:00:00";
        const char *intf = netinfo.count ? netinfo.intf[0] : "eth0";
        FILE *f = onvif_open_mac();
        if (f) { if (fscanf(f, "%31s", mac) != 1) strcpy(mac, "00:00:00:00:00:00"); fclose(f); }
        snprintf(body, sizeof(body), "<tds:GetNetworkInterfacesResponse>"
            "<tds:NetworkInterfaces token=\"%s\"><tt:Enabled>true</tt:Enabled>"
            "<tt:Info><tt:Name>%s</tt:Name><tt:HwAddress>%s</tt:HwAddress><tt:MTU>1500</tt:MTU></tt:Info>"
            "<tt:IPv4><tt:Enabled>true</tt:Enabled><tt:Config><tt:Manual><tt:Address>%s</tt:Address>"
            "<tt:PrefixLength>24</tt:PrefixLength></tt:Manual><tt:DHCP>true</tt:DHCP></tt:Config></tt:IPv4>"
            "</tds:NetworkInterfaces></tds:GetNetworkInterfacesResponse>", intf, intf, mac, address);
    } else
        return false;

    onvif_wrap(response, respLen, NS_TDS, body);
    return true;
}

void onvif_respond_mediaprofile_one(char *response, int *respLen) {
    int maxLen = *respLen;
    onvif_respond_mediaprofiles(response, respLen);
    /* the first profile, as GetProfileResponse/Profile */
    char *r;
    while ((r = strstr(response, "GetProfilesResponse")))
        memmove(r + 10, r + 11, strlen(r + 11) + 1);
    char *first = strstr(response, "<trt:Profiles");
    if (first) {
        memmove(first + 12, first + 13, strlen(first + 13) + 1);
        char *end = strstr(first, "</trt:Profiles>");
        if (end) {
            char *tail = strstr(end, "</trt:GetProfileResponse>");
            memcpy(end, "</trt:Profile>", 14);
            if (tail) memmove(end + 14, tail, strlen(tail) + 1);
        }
    }
    *respLen = strlen(response);
    (void)maxLen;
}

/* Events: no event source here, but some VMS (Multi GIGA) only go on to the
   stream once a subscription has been made, so take it and pull nothing */
#define NS_EV "xmlns:tev=\"http://www.onvif.org/ver10/events/wsdl\" " \
    "xmlns:wsnt=\"http://docs.oasis-open.org/wsn/b-2\" xmlns:wsa=\"http://www.w3.org/2005/08/addressing\" " \
    "xmlns:wstop=\"http://docs.oasis-open.org/wsn/t-1\""

bool onvif_respond_events(const char *action, const char *soap, char *response, int *respLen) {
    char body[2048], address[INET_ADDRSTRLEN], now[32], end[32];
    time_t t = time(NULL), te = t + 600;
    strftime(now, sizeof(now), "%Y-%m-%dT%H:%M:%SZ", gmtime(&t));
    strftime(end, sizeof(end), "%Y-%m-%dT%H:%M:%SZ", gmtime(&te));
    network_address(address);
    (void)soap;

    if (EQUALS(action, "CreatePullPointSubscription")) {
        snprintf(body, sizeof(body), "<tev:CreatePullPointSubscriptionResponse>"
            "<tev:SubscriptionReference><wsa:Address>http://%s:%d/onvif/event_service</wsa:Address></tev:SubscriptionReference>"
            "<wsnt:CurrentTime>%s</wsnt:CurrentTime><wsnt:TerminationTime>%s</wsnt:TerminationTime>"
            "</tev:CreatePullPointSubscriptionResponse>", address, app_config.web_port, now, end);
    } else if (EQUALS(action, "Subscribe")) {
        snprintf(body, sizeof(body), "<wsnt:SubscribeResponse>"
            "<wsnt:SubscriptionReference><wsa:Address>http://%s:%d/onvif/event_service</wsa:Address></wsnt:SubscriptionReference>"
            "<wsnt:CurrentTime>%s</wsnt:CurrentTime><wsnt:TerminationTime>%s</wsnt:TerminationTime>"
            "</wsnt:SubscribeResponse>", address, app_config.web_port, now, end);
    } else if (EQUALS(action, "PullMessages")) {
        snprintf(body, sizeof(body), "<tev:PullMessagesResponse>"
            "<tev:CurrentTime>%s</tev:CurrentTime><tev:TerminationTime>%s</tev:TerminationTime>"
            "</tev:PullMessagesResponse>", now, end);
    } else if (EQUALS(action, "Renew")) {
        snprintf(body, sizeof(body), "<wsnt:RenewResponse><wsnt:TerminationTime>%s</wsnt:TerminationTime>"
            "<wsnt:CurrentTime>%s</wsnt:CurrentTime></wsnt:RenewResponse>", end, now);
    } else if (EQUALS(action, "Unsubscribe")) {
        snprintf(body, sizeof(body), "<wsnt:UnsubscribeResponse/>");
    } else if (EQUALS(action, "SetSynchronizationPoint")) {
        snprintf(body, sizeof(body), "<tev:SetSynchronizationPointResponse/>");
    } else if (EQUALS(action, "GetServiceCapabilities")) {
        snprintf(body, sizeof(body), "<tev:GetServiceCapabilitiesResponse><tev:Capabilities "
            "WSSubscriptionPolicySupport=\"false\" WSPullPointSupport=\"true\" "
            "WSPausableSubscriptionManagerInterfaceSupport=\"false\" MaxNotificationProducers=\"1\" "
            "MaxPullPoints=\"4\"/></tev:GetServiceCapabilitiesResponse>");
    } else if (EQUALS(action, "GetEventProperties")) {
        snprintf(body, sizeof(body), "<tev:GetEventPropertiesResponse>"
            "<tev:TopicNamespaceLocation>http://www.onvif.org/onvif/ver10/topics/topicns.xml</tev:TopicNamespaceLocation>"
            "<wsnt:FixedTopicSet>true</wsnt:FixedTopicSet><wstop:TopicSet/>"
            "<wsnt:TopicExpressionDialect>http://www.onvif.org/ver10/tev/topicExpression/ConcreteSet</wsnt:TopicExpressionDialect>"
            "<tev:MessageContentFilterDialect>http://www.onvif.org/ver10/tev/messageContentFilter/ItemFilter</tev:MessageContentFilterDialect>"
            "<tev:MessageContentSchemaLocation>http://www.onvif.org/onvif/ver10/schema/onvif.xsd</tev:MessageContentSchemaLocation>"
            "</tev:GetEventPropertiesResponse>");
    } else
        return false;

    onvif_wrap(response, respLen, NS_EV, body);
    return true;
}

/* ---- Media1 configurations (ver10/media) ---- */
#define NS_TRT "xmlns:trt=\"http://www.onvif.org/ver10/media/wsdl\""

static int onvif_gop(void) {
    return app_config.mp4_gop ? app_config.mp4_gop : app_config.mp4_fps * 2;
}

/* The one encoder both profiles stream from, as a Media1 configuration */
static int m1_vec(char *b, int max, const char *tag, int i) {
    int n = snprintf(b, max,
        "<%s token=\"VEC_%d\"><tt:Name>VideoEncoderConfig_%d</tt:Name><tt:UseCount>1</tt:UseCount>"
        "<tt:Encoding>%s</tt:Encoding>"
        "<tt:Resolution><tt:Width>%d</tt:Width><tt:Height>%d</tt:Height></tt:Resolution>"
        "<tt:Quality>5</tt:Quality>"
        "<tt:RateControl><tt:FrameRateLimit>%d</tt:FrameRateLimit><tt:EncodingInterval>1</tt:EncodingInterval>"
        "<tt:BitrateLimit>%d</tt:BitrateLimit></tt:RateControl>",
        tag, i, i, app_config.mp4_codecH265 ? "H265" : "H264",
        app_config.mp4_width, app_config.mp4_height,
        app_config.mp4_fps, app_config.mp4_bitrate);
    if (!app_config.mp4_codecH265)
        n += snprintf(b + n, max - n,
            "<tt:H264><tt:GovLength>%d</tt:GovLength><tt:H264Profile>Main</tt:H264Profile></tt:H264>",
            onvif_gop());
    n += snprintf(b + n, max - n,
        "<tt:Multicast><tt:Address><tt:Type>IPv4</tt:Type><tt:IPv4Address>0.0.0.0</tt:IPv4Address></tt:Address>"
        "<tt:Port>0</tt:Port><tt:TTL>0</tt:TTL><tt:AutoStart>false</tt:AutoStart></tt:Multicast>"
        "<tt:SessionTimeout>PT60S</tt:SessionTimeout></%s>", tag);
    return n;
}

static int m1_vsc(char *b, int max, const char *tag) {
    return snprintf(b, max,
        "<%s token=\"VSC_1\"><tt:Name>VideoSourceConfig_1</tt:Name><tt:UseCount>2</tt:UseCount>"
        "<tt:SourceToken>VideoSource_1</tt:SourceToken>"
        "<tt:Bounds x=\"0\" y=\"0\" width=\"%d\" height=\"%d\"/></%s>",
        tag, app_config.mp4_width, app_config.mp4_height, tag);
}

/* "VEC_2" in the request: the sub profile's configuration, else the main's */
static int vec_index(const char *soap) {
    return soap && (strstr(soap, ">VEC_2<") || strstr(soap, ">001<")) ? 2 : 1;
}

/* What the encoder takes: the stream's own size, rate and GOP; the bitrate
   from a quarter to four times the configured one. NVRs read this before
   they show or set a channel's encoding (and some stop without it). */
bool onvif_respond_media_extra(const char *action, const char *soap, char *response, int *respLen) {
    char body[4096];
    int n = 0, max = sizeof(body);
    int fps = app_config.mp4_fps ? app_config.mp4_fps : 1;
    int kbps = app_config.mp4_bitrate ? app_config.mp4_bitrate : 1024;

    if (!app_config.mp4_enable)
        return false;

    if (EQUALS(action, "GetVideoEncoderConfigurationOptions")) {
        n += snprintf(body + n, max - n,
            "<trt:GetVideoEncoderConfigurationOptionsResponse><trt:Options>"
            "<tt:QualityRange><tt:Min>1</tt:Min><tt:Max>6</tt:Max></tt:QualityRange>");
        if (!app_config.mp4_codecH265) {
            static const char h264[] =
                "<tt:H264><tt:ResolutionsAvailable><tt:Width>%d</tt:Width><tt:Height>%d</tt:Height></tt:ResolutionsAvailable>"
                "<tt:GovLengthRange><tt:Min>1</tt:Min><tt:Max>%d</tt:Max></tt:GovLengthRange>"
                "<tt:FrameRateRange><tt:Min>1</tt:Min><tt:Max>%d</tt:Max></tt:FrameRateRange>"
                "<tt:EncodingIntervalRange><tt:Min>1</tt:Min><tt:Max>1</tt:Max></tt:EncodingIntervalRange>"
                "<tt:H264ProfilesSupported>Main</tt:H264ProfilesSupported>%s</tt:H264>";
            char range[160];
            int gmax = MAX(onvif_gop(), fps * 10);
            n += snprintf(body + n, max - n, h264, app_config.mp4_width, app_config.mp4_height,
                gmax, fps, "");
            snprintf(range, sizeof(range),
                "<tt:BitrateRange><tt:Min>%d</tt:Min><tt:Max>%d</tt:Max></tt:BitrateRange>",
                MAX(kbps / 4, 64), kbps * 4);
            n += snprintf(body + n, max - n, "<tt:Extension>");
            n += snprintf(body + n, max - n, h264, app_config.mp4_width, app_config.mp4_height,
                gmax, fps, range);
            n += snprintf(body + n, max - n, "</tt:Extension>");
        }
        snprintf(body + n, max - n, "</trt:Options></trt:GetVideoEncoderConfigurationOptionsResponse>");
    } else if (EQUALS(action, "GetVideoEncoderConfigurations") ||
        EQUALS(action, "GetCompatibleVideoEncoderConfigurations")) {
        const char *resp = EQUALS(action, "GetVideoEncoderConfigurations") ?
            "GetVideoEncoderConfigurationsResponse" : "GetCompatibleVideoEncoderConfigurationsResponse";
        n += snprintf(body + n, max - n, "<trt:%s>", resp);
        n += m1_vec(body + n, max - n, "trt:Configurations", 1);
        n += m1_vec(body + n, max - n, "trt:Configurations", 2);
        snprintf(body + n, max - n, "</trt:%s>", resp);
    } else if (EQUALS(action, "GetVideoEncoderConfiguration")) {
        n += snprintf(body + n, max - n, "<trt:GetVideoEncoderConfigurationResponse>");
        n += m1_vec(body + n, max - n, "trt:Configuration", vec_index(soap));
        snprintf(body + n, max - n, "</trt:GetVideoEncoderConfigurationResponse>");
    } else if (EQUALS(action, "GetVideoSourceConfigurations") ||
        EQUALS(action, "GetCompatibleVideoSourceConfigurations")) {
        const char *resp = EQUALS(action, "GetVideoSourceConfigurations") ?
            "GetVideoSourceConfigurationsResponse" : "GetCompatibleVideoSourceConfigurationsResponse";
        n += snprintf(body + n, max - n, "<trt:%s>", resp);
        n += m1_vsc(body + n, max - n, "trt:Configurations");
        snprintf(body + n, max - n, "</trt:%s>", resp);
    } else if (EQUALS(action, "GetVideoSourceConfiguration")) {
        n += snprintf(body + n, max - n, "<trt:GetVideoSourceConfigurationResponse>");
        n += m1_vsc(body + n, max - n, "trt:Configuration");
        snprintf(body + n, max - n, "</trt:GetVideoSourceConfigurationResponse>");
    } else if (EQUALS(action, "GetVideoSourceConfigurationOptions")) {
        snprintf(body, max,
            "<trt:GetVideoSourceConfigurationOptionsResponse><trt:Options>"
            "<tt:BoundsRange><tt:XRange><tt:Min>0</tt:Min><tt:Max>0</tt:Max></tt:XRange>"
            "<tt:YRange><tt:Min>0</tt:Min><tt:Max>0</tt:Max></tt:YRange>"
            "<tt:WidthRange><tt:Min>%d</tt:Min><tt:Max>%d</tt:Max></tt:WidthRange>"
            "<tt:HeightRange><tt:Min>%d</tt:Min><tt:Max>%d</tt:Max></tt:HeightRange></tt:BoundsRange>"
            "<tt:VideoSourceTokensAvailable>VideoSource_1</tt:VideoSourceTokensAvailable>"
            "</trt:Options></trt:GetVideoSourceConfigurationOptionsResponse>",
            app_config.mp4_width, app_config.mp4_width, app_config.mp4_height, app_config.mp4_height);
    } else
        return false;

    onvif_wrap(response, respLen, NS_TRT, body);
    return true;
}

/* ---- Media2 (ver20/media) ---- */
#define NS_TR2 "xmlns:tr2=\"http://www.onvif.org/ver20/media/wsdl\""

/* true when the element <prefix:action> of the request is in the Media2
   namespace: some clients send Media2 calls to the Media1 address */
bool onvif_is_media2(const char *soap, const char *action) {
    if (!soap || !action) return false;
    const char *p = soap;
    while ((p = strstr(p, action))) {
        const char *lt = p;
        while (lt > soap && *lt != '<' && *lt != '/' && *lt != ' ' && *lt != '>') lt--;
        if (*lt == '<' && (p[strlen(action)] == '>' || p[strlen(action)] == ' ' || p[strlen(action)] == '/')) {
            char want[64];
            int plen = (int)(p - lt - 1);
            if (plen > 0 && p[-1] == ':' && plen - 1 < 40)
                snprintf(want, sizeof(want), "xmlns:%.*s=\"", plen - 1, lt + 1);
            else
                snprintf(want, sizeof(want), "xmlns=\"");
            const char *ns = strstr(soap, want);
            return ns && !strncmp(ns + strlen(want), "http://www.onvif.org/ver20/media/wsdl", 37);
        }
        p += strlen(action);
    }
    return false;
}

static int m2_vsc(char *b, int max, const char *tag, int i, int w, int h) {
    return snprintf(b, max,
        "<%s token=\"VSC_%d\"><tt:Name>VideoSourceConfig_%d</tt:Name><tt:UseCount>1</tt:UseCount>"
        "<tt:SourceToken>VideoSource_1</tt:SourceToken><tt:Bounds x=\"0\" y=\"0\" width=\"%d\" height=\"%d\"/></%s>",
        tag, i, i, w, h, tag);
}

static int m2_vec(char *b, int max, const char *tag, int i) {
    int gop = app_config.mp4_gop ? app_config.mp4_gop : app_config.mp4_fps * 2;
    return snprintf(b, max,
        "<%s token=\"VEC_%d\" GovLength=\"%d\" Profile=\"Main\"><tt:Name>VideoEncoderConfig_%d</tt:Name>"
        "<tt:UseCount>1</tt:UseCount><tt:Encoding>%s</tt:Encoding>"
        "<tt:Resolution><tt:Width>%d</tt:Width><tt:Height>%d</tt:Height></tt:Resolution>"
        "<tt:RateControl ConstantBitRate=\"%s\"><tt:FrameRateLimit>%d</tt:FrameRateLimit><tt:BitrateLimit>%d</tt:BitrateLimit></tt:RateControl>"
        "<tt:Multicast><tt:Address><tt:Type>IPv4</tt:Type><tt:IPv4Address>0.0.0.0</tt:IPv4Address></tt:Address>"
        "<tt:Port>0</tt:Port><tt:TTL>0</tt:TTL><tt:AutoStart>false</tt:AutoStart></tt:Multicast>"
        "<tt:Quality>5</tt:Quality></%s>",
        tag, i, gop, i, app_config.mp4_codecH265 ? "H265" : "H264",
        app_config.mp4_width, app_config.mp4_height,
        app_config.mp4_mode == HAL_VIDMODE_CBR ? "true" : "false",
        app_config.mp4_fps, app_config.mp4_bitrate, tag);
}

bool onvif_respond_media2(const char *action, const char *soap, char *response, int *respLen) {
    char body[8192], address[INET_ADDRSTRLEN];
    int n = 0, max = sizeof(body);
    network_address(address);
    (void)soap;

    if (EQUALS(action, "GetProfiles") || EQUALS(action, "GetProfile")) {
        n += snprintf(body + n, max - n, "<tr2:GetProfilesResponse>");
        if (app_config.mp4_enable) {
            n += snprintf(body + n, max - n,
                "<tr2:Profiles token=\"000\" fixed=\"true\"><tr2:Name>MainStream</tr2:Name><tr2:Configurations>");
            n += m2_vsc(body + n, max - n, "tr2:VideoSource", 1, app_config.mp4_width, app_config.mp4_height);
            n += m2_vec(body + n, max - n, "tr2:VideoEncoder", 1);
            if (ptz_available())
                n += snprintf(body + n, max - n, "<tr2:PTZ token=\"PTZC_1\">%s</tr2:PTZ>", ptzconf);
            n += snprintf(body + n, max - n, "</tr2:Configurations></tr2:Profiles>");
            n += snprintf(body + n, max - n,
                "<tr2:Profiles token=\"001\" fixed=\"true\"><tr2:Name>SubStream</tr2:Name><tr2:Configurations>");
            n += m2_vsc(body + n, max - n, "tr2:VideoSource", 1, app_config.mp4_width, app_config.mp4_height);
            n += m2_vec(body + n, max - n, "tr2:VideoEncoder", 2);
            if (ptz_available())
                n += snprintf(body + n, max - n, "<tr2:PTZ token=\"PTZC_1\">%s</tr2:PTZ>", ptzconf);
            n += snprintf(body + n, max - n, "</tr2:Configurations></tr2:Profiles>");
        }
        snprintf(body + n, max - n, "</tr2:GetProfilesResponse>");
    } else if (EQUALS(action, "GetStreamUri")) {
        char uri[256];
        onvif_stream_uri(uri, sizeof(uri), soap && strstr(soap, ">001<") ? 1 : 0);
        snprintf(body, max, "<tr2:GetStreamUriResponse><tr2:Uri>%s</tr2:Uri></tr2:GetStreamUriResponse>", uri);
    } else if (EQUALS(action, "GetSnapshotUri")) {
        snprintf(body, max, "<tr2:GetSnapshotUriResponse><tr2:Uri>http://%s:%d/image.jpg</tr2:Uri></tr2:GetSnapshotUriResponse>",
            address, app_config.web_port);
    } else if (EQUALS(action, "GetVideoSourceConfigurations")) {
        n += snprintf(body + n, max - n, "<tr2:GetVideoSourceConfigurationsResponse>");
        n += m2_vsc(body + n, max - n, "tr2:Configurations", 1, app_config.mp4_width, app_config.mp4_height);
        snprintf(body + n, max - n, "</tr2:GetVideoSourceConfigurationsResponse>");
    } else if (EQUALS(action, "GetVideoEncoderConfigurations")) {
        n += snprintf(body + n, max - n, "<tr2:GetVideoEncoderConfigurationsResponse>");
        n += m2_vec(body + n, max - n, "tr2:Configurations", 1);
        snprintf(body + n, max - n, "</tr2:GetVideoEncoderConfigurationsResponse>");
    } else if (EQUALS(action, "GetVideoEncoderConfigurationOptions")) {
        int fps = app_config.mp4_fps ? app_config.mp4_fps : 1;
        int kbps = app_config.mp4_bitrate ? app_config.mp4_bitrate : 1024;
        snprintf(body, max,
            "<tr2:GetVideoEncoderConfigurationOptionsResponse>"
            "<tr2:Options GovLengthRange=\"1 %d\" FrameRatesSupported=\"%d\" ProfilesSupported=\"Main\" "
            "ConstantBitRateSupported=\"true\"><tt:Encoding>%s</tt:Encoding>"
            "<tt:QualityRange><tt:Min>1</tt:Min><tt:Max>6</tt:Max></tt:QualityRange>"
            "<tt:ResolutionsAvailable><tt:Width>%d</tt:Width><tt:Height>%d</tt:Height></tt:ResolutionsAvailable>"
            "<tt:BitrateRange><tt:Min>%d</tt:Min><tt:Max>%d</tt:Max></tt:BitrateRange>"
            "</tr2:Options></tr2:GetVideoEncoderConfigurationOptionsResponse>",
            MAX(app_config.mp4_gop ? (int)app_config.mp4_gop : fps * 2, fps * 10), fps,
            app_config.mp4_codecH265 ? "H265" : "H264",
            app_config.mp4_width, app_config.mp4_height, MAX(kbps / 4, 64), kbps * 4);
    } else if (EQUALS(action, "GetServiceCapabilities")) {
        snprintf(body, max, "<tr2:GetServiceCapabilitiesResponse><tr2:Capabilities SnapshotUri=\"true\" Rotation=\"false\" "
            "VideoSourceMode=\"false\" OSD=\"false\" Mask=\"false\" SourceMask=\"false\">"
            "<tr2:ProfileCapabilities MaximumNumberOfProfiles=\"2\" ConfigurationsSupported=\"VideoSource VideoEncoder%s\"/>"
            "<tr2:StreamingCapabilities RTSPStreaming=\"true\" RTPMulticast=\"false\" RTP_RTSP_TCP=\"true\" "
            "NonAggregateControl=\"false\" AutoStartMulticast=\"false\"/></tr2:Capabilities></tr2:GetServiceCapabilitiesResponse>",
            ptz_available() ? " PTZ" : "");
    } else if (EQUALS(action, "SetSynchronizationPoint")) {
        snprintf(body, max, "<tr2:SetSynchronizationPointResponse/>");
    } else
        return false;

    onvif_wrap(response, respLen, NS_TR2, body);
    return true;
}
