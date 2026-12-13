#pragma once
#include <stdint.h>
#include <esp_http_server.h>
#include "pose_detector.h"
#include "ui_status.h"

void deviceBegin();
void devicePowerLedBegin(); // after M5.begin: retain the startup indicator
void devicePowerLedTick(uint32_t ms); // local readiness, independent of OTA/host
void deviceRegister(httpd_handle_t server);
void deviceTick(uint32_t ms, bool sleeping, bool busy);
bool deviceAuthorized(httpd_req_t* req);
void deviceStop();
void devicePause(); // transient power/transport interruption; keep pose eligible
bool deviceStreaming();
bool deviceCaptureRequested(); // includes prewarming and pending pose/manual starts
bool deviceVoicePreparing();
bool deviceHeldA();
bool deviceHeldB();
bool deviceHeld();
bool deviceWalkieKeysActive();
bool deviceMuted();
bool deviceLocalSound();
bool deviceInverted();
uint8_t deviceDisplayRotation();
bool deviceHealthy();
bool deviceBootHealthy(); // local resources/radio only; no router or paired host required
bool deviceControlConnected(uint32_t ms);
bool deviceDoubleTap(uint32_t now);
UIStatus::VoiceInputs deviceVoiceStatus(uint32_t ms);
const char* deviceVoiceBlock();
float deviceLevel();
uint8_t deviceBrightness();
const char* deviceName();
const char* devicePairPin();
bool devicePairWindow();
void deviceOpenPairing();
bool devicePaired();
bool deviceForgetPairing();
void deviceCancelPairing();
void deviceRefreshPairing();
bool devicePairCodeActive();
void deviceToggleMute();
void deviceMotion(float x, float y, float z, float gyro, uint32_t ms);
DevicePose devicePose();
DevicePose devicePoseCandidate();
bool deviceSaveForSleep();
void deviceSleepChanged();
