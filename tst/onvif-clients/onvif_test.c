#include "check.h"
#include "onvif.h"

volatile char graceful = 0, keepRunning = 1;
char chip[16] = "TEST";
struct AppConfig app_config;
NetInfo netinfo;

void network_address(char *address) { strcpy(address, "192.0.2.10"); }

static char response[16384];
static int respLen;

#define RESPOND(call) do { respLen = sizeof(response); call; } while (0)

int main(void) {
    app_config.web_port = 8080;
    app_config.rtsp_port = 554;
    app_config.mp4_enable = true;
    app_config.mp4_width = 1920;
    app_config.mp4_height = 1080;
    app_config.mp4_fps = 12;
    app_config.mp4_bitrate = 1024;

    /* Media2 calls are told apart by their namespace, whatever the address */
    CHECK(onvif_is_media2("<s:Envelope xmlns:tr2=\"http://www.onvif.org/ver20/media/wsdl\">"
        "<s:Body><tr2:GetProfiles><tr2:Type>All</tr2:Type></tr2:GetProfiles></s:Body></s:Envelope>",
        "GetProfiles"));
    CHECK(onvif_is_media2("<Envelope><Body><GetStreamUri xmlns=\"http://www.onvif.org/ver20/media/wsdl\">"
        "</GetStreamUri></Body></Envelope>", "GetStreamUri"));
    CHECK(!onvif_is_media2("<s:Envelope xmlns:trt=\"http://www.onvif.org/ver10/media/wsdl\">"
        "<s:Body><trt:GetProfiles/></s:Body></s:Envelope>", "GetProfiles"));
    CHECK(!onvif_is_media2(NULL, "GetProfiles"));

    /* Stream URIs: a plain one by default, the Xiongmai form on request */
    char uri[256];
    onvif_stream_uri(uri, sizeof(uri), 1);
    CHECK(!strcmp(uri, "rtsp://192.0.2.10:554/"));
    app_config.onvif_xm_stream_uri = true;
    onvif_stream_uri(uri, sizeof(uri), 1);
    CHECK(strstr(uri, "rtsp://192.0.2.10:554/user=admin_password=_channel=0_stream=1") == uri);
    app_config.onvif_xm_stream_uri = false;

    /* Two profiles over the one H.264 stream, the sub one for VMS grids */
    RESPOND(onvif_respond_mediaprofiles(response, &respLen));
    CHECK(strstr(response, "<tt:Name>000</tt:Name>"));
    CHECK(strstr(response, "<tt:Name>001</tt:Name>"));
    CHECK(strstr(response, "<tt:GovLength>24</tt:GovLength>"));
    RESPOND(onvif_respond_mediaprofile_one(response, &respLen));
    CHECK(strstr(response, "GetProfileResponse"));
    CHECK(strstr(response, "<trt:Profile "));
    CHECK(!strstr(response, "<tt:Name>001</tt:Name>"));
    CHECK(respLen == (int)strlen(response));

    /* Services: device, media, media2 and events */
    CHECK(onvif_respond_device_extra("GetServices",
        "<tds:GetServices><tds:IncludeCapability>true</tds:IncludeCapability></tds:GetServices>",
        response, (respLen = sizeof(response), &respLen)));
    CHECK(strstr(response, "http://192.0.2.10:8080/onvif/media2_service"));
    CHECK(strstr(response, "http://192.0.2.10:8080/onvif/event_service"));
    CHECK(strstr(response, "<trt:Capabilities"));
    CHECK(!onvif_respond_device_extra("GetUsers", "", response, (respLen = sizeof(response), &respLen)));

    /* Event subscriptions are taken, and nothing is pulled */
    CHECK(onvif_respond_events("CreatePullPointSubscription", "", response,
        (respLen = sizeof(response), &respLen)));
    CHECK(strstr(response, "<wsa:Address>http://192.0.2.10:8080/onvif/event_service</wsa:Address>"));
    CHECK(onvif_respond_events("PullMessages", "", response, (respLen = sizeof(response), &respLen)));
    CHECK(!strstr(response, "NotificationMessage"));
    CHECK(!onvif_respond_events("GetVideoSources", "", response, (respLen = sizeof(response), &respLen)));

    /* Media2 profiles and stream URIs */
    CHECK(onvif_respond_media2("GetStreamUri", "<tr2:ProfileToken>001</tr2:ProfileToken>",
        response, (respLen = sizeof(response), &respLen)));
    CHECK(strstr(response, "<tr2:Uri>rtsp://192.0.2.10:554/</tr2:Uri>"));
    CHECK(onvif_respond_media2("GetProfiles", "", response, (respLen = sizeof(response), &respLen)));
    CHECK(strstr(response, "<tt:Encoding>H264</tt:Encoding>"));

    /* Encoder options and configurations, which NVRs read before a channel */
    CHECK(onvif_respond_media_extra("GetVideoEncoderConfigurationOptions",
        "<trt:ConfigurationToken>VEC_1</trt:ConfigurationToken>", response,
        (respLen = sizeof(response), &respLen)));
    CHECK(strstr(response, "<trt:GetVideoEncoderConfigurationOptionsResponse><trt:Options>"));
    CHECK(strstr(response, "<tt:FrameRateRange><tt:Min>1</tt:Min><tt:Max>12</tt:Max></tt:FrameRateRange>"));
    CHECK(strstr(response, "<tt:Width>1920</tt:Width><tt:Height>1080</tt:Height>"));
    CHECK(strstr(response, "<tt:BitrateRange><tt:Min>256</tt:Min><tt:Max>4096</tt:Max></tt:BitrateRange>"));
    CHECK(respLen == (int)strlen(response));
    CHECK(onvif_respond_media_extra("GetVideoEncoderConfiguration",
        "<trt:ConfigurationToken>VEC_2</trt:ConfigurationToken>", response,
        (respLen = sizeof(response), &respLen)));
    CHECK(strstr(response, "<trt:Configuration token=\"VEC_2\">"));
    CHECK(onvif_respond_media_extra("GetVideoEncoderConfigurations", "", response,
        (respLen = sizeof(response), &respLen)));
    CHECK(strstr(response, "token=\"VEC_1\"") && strstr(response, "token=\"VEC_2\""));
    CHECK(onvif_respond_media_extra("GetVideoSourceConfigurations", "", response,
        (respLen = sizeof(response), &respLen)));
    CHECK(strstr(response, "<tt:SourceToken>VideoSource_1</tt:SourceToken>"));
    CHECK(!onvif_respond_media_extra("GetAudioSources", "", response,
        (respLen = sizeof(response), &respLen)));
    CHECK(onvif_respond_media2("GetVideoEncoderConfigurationOptions", "", response,
        (respLen = sizeof(response), &respLen)));
    CHECK(strstr(response, "FrameRatesSupported=\"12\""));
    CHECK(strstr(response, "<tt:Encoding>H264</tt:Encoding>"));

    /* The time zone: onvif.timezone, else the TZ variable, else UTC */
    app_config.onvif_timezone[0] = '\0';
    unsetenv("TZ");
    CHECK(!strcmp(onvif_timezone(), "UTC0"));

    /* A client's time zone sticks; NTP keeps the clock untouched */
    CHECK(onvif_set_systemtime("<tds:SetSystemDateAndTime><tds:DateTimeType>NTP</tds:DateTimeType>"
        "<tds:TimeZone><tt:TZ>BRT3</tt:TZ></tds:TimeZone></tds:SetSystemDateAndTime>"));
    CHECK(!strcmp(onvif_timezone(), "BRT3"));
    RESPOND(onvif_respond_systemtime(response, &respLen));
    CHECK(strstr(response, "<tt:DateTimeType>NTP</tt:DateTimeType>"));
    CHECK(strstr(response, "<tt:TZ>BRT3</tt:TZ>"));
    CHECK(strstr(response, "<tt:UTCDateTime>"));

    CHECK_DONE();
}
