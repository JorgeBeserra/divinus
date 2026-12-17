#pragma once

#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <stdlib.h>
#include <time.h>

#include "app_config.h"
#include "network.h"

int start_onvif(void);
void stop_onvif(void);

void *onvif_thread();

char* onvif_extract_soap_action(const char* soap_data);
bool onvif_is_preauth_action(const char *action);
bool onvif_validate_soap_auth(const char *soap_data);

void onvif_respond_capabilities(char *response, int *respLen);
void onvif_respond_deviceinfo(char *response, int *respLen);
void onvif_respond_mediaprofiles(char *response, int *respLen);
void onvif_respond_snapshot(char *response, int *respLen);
void onvif_respond_stream(char *response, int *respLen);
void onvif_respond_systemtime(char *response, int *respLen);
void onvif_respond_videosources(char *response, int *respLen);
const char *onvif_ptz_profile_conf(void);
bool onvif_respond_ptz(const char *action, const char *soap, char *response, int *respLen);
bool onvif_respond_device_extra(const char *action, const char *soap, char *response, int *respLen);
void onvif_respond_mediaprofile_one(char *response, int *respLen);
bool onvif_respond_events(const char *action, const char *soap, char *response, int *respLen);
bool onvif_respond_media_extra(const char *action, const char *soap, char *response, int *respLen);
bool onvif_respond_media2(const char *action, const char *soap, char *response, int *respLen);
bool onvif_is_media2(const char *soap, const char *action);
void onvif_stream_uri(char *uri, int len, int stream);
bool onvif_set_systemtime(const char *soap);
const char *onvif_timezone(void);
extern const char onvifgood[];
