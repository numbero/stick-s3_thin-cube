#include "imu_service.h"
#include "tap_control.h"
#include "device.h"
#include "voice_state.h"
#include "walkie_keys.h"
#include "control_lease.h"
#include "gesture_events.h"
#include "pose_voice.h"
#include "display_motion.h"
#include "audio_input.h"
#include "sound_effects.h"
#include "ota.h"
#include "maintenance.h"
#include "connection_setup.h"
#include "ui.h"
#include "desk_clock.h"
#include <esp_timer.h>
#include "transport.h"
#include "ble_link.h"
#include "connection_timing.h"
#include "power_status.h"
#include "power_save.h"
#include "power_save_policy.h"
#include "power_led_policy.h"
#include "motion.h"
#include "deep_sleep.h"
#include "idle_power.h"
#include "ima_adpcm.h"
#include "wifi_prov.h"
#include "pairing_policy.h"
#include <M5Unified.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <cJSON.h>
#include <esp_system.h>
#include <esp_ota_ops.h>
#include <mbedtls/md.h>
#include <lwip/sockets.h>
#include "peer_address.h"
#include <algorithm>
#include <atomic>
extern const char* firmwareVersion();

namespace {
struct Command {
  DeskClock::Sample wall;
  TapParameters tap;
  TapAction tapAction=TapAction::Configure;
  char op[24] = {}, ssid[33] = {}, pass[65] = {}, target[5] = {}, requestId[37] = {};
  int fd = -1, port = 0, flags = 0, brightness = 128, soundVolume = 35;
  uint32_t ack = 0, gestureAck = 0, epoch = 0, address = 0;
  int keyProtocol = 1, gestureProtocol = 0, tapProtocol = 0;
  float gain = 1;
  bool allowed = false, muted = false, local = true, ready = false, soundMuted = false,powerLedDebug=false;
};
bool readKeyProtocol(cJSON* j,Command& c){
  const auto v=cJSON_GetObjectItemCaseSensitive(j,"keyProtocol");
  if(!v)return true;
  if(!cJSON_IsNumber(v)||(v->valuedouble!=1&&v->valuedouble!=2))return false;
  c.keyProtocol=int(v->valuedouble);return true;
}
bool readGestureProtocol(cJSON* j,Command& c){
  const auto version=cJSON_GetObjectItemCaseSensitive(j,"gestureProtocol"),ack=cJSON_GetObjectItemCaseSensitive(j,"gestureAck");
  if(version){if(!cJSON_IsNumber(version)||(version->valuedouble!=0&&version->valuedouble!=1))return false;c.gestureProtocol=int(version->valuedouble);}
  const auto tap=cJSON_GetObjectItemCaseSensitive(j,"tapProtocol");
  if(tap){if(!cJSON_IsNumber(tap)||(tap->valuedouble!=0&&tap->valuedouble!=1))return false;c.tapProtocol=int(tap->valuedouble);}
  if(ack){if(!cJSON_IsNumber(ack)||!isfinite(ack->valuedouble)||ack->valuedouble<0||ack->valuedouble>UINT32_MAX||ack->valuedouble!=uint32_t(ack->valuedouble))return false;c.gestureAck=uint32_t(ack->valuedouble);}
  return true;
}
QueueHandle_t commands;
SemaphoreHandle_t publication;
VoiceState voice;
ControlLease controlLease;
PoseDetector pose;
DisplayOrientation displayOrientation;
WiFiUDP udp;
char name[24], pin[7], key[33] = {}, published[2048] = "{}";
char tapPublished[2048]="{\"supported\":false}";
bool bleSnapshotDirty=true;
PowerLedPolicy powerLedPolicy;
bool powerLedDebug=false,powerLedOn=true,powerLedAvailable=false;
uint32_t powerLedAttemptAt=0;
PairingPolicy pairing;
std::atomic<bool> pairingVisible{false},pairingCodeActive{false};
char candidateKey[33]{};
uint32_t candidateAt=0, epoch = 0, seq = 0, clockSample = 0;
int owner = -1, outputPort = 0;
IPAddress outputIP;
float gain = 1;
uint8_t brightness = 128, nonce[16] = {};
WalkieKeyQueue keyEdges;
WalkieKeys walkieKeys;
GestureEvents gestureEvents;
bool gesturesNegotiated=false,tapsNegotiated=false;
#ifdef THINCUBE_TAP_SHORTCUT
constexpr unsigned GestureProtocol=1;
#else
constexpr unsigned GestureProtocol=0;
#endif
#ifdef THINCUBE_TAP_SHORTCUT
constexpr unsigned TapProtocol=1;
#else
constexpr unsigned TapProtocol=0;
#endif
bool dualKeys=false,lastHeldB=false;
bool lastHeld = false, lastStreaming = false, healthy = false;
uint32_t lastVoiceGeneration = 0;
void resetKeyControl(){dualKeys=false;gesturesNegotiated=tapsNegotiated=false;gestureEvents.clear();keyEdges.clear();walkieKeys.update(false,false,false);lastHeld=lastHeldB=false;}
void stopVoice(){voice.stop();walkieKeys.update(false,false,false);}
bool captureRequested=false,voicePreparing=false;
PoseVoiceController poseVoice;
uint32_t calibrationSeq = 0;
char calibrationOp[24] = {};
bool calibrationOK = false;
bool runtimeRegistered = false;
bool bleAuthenticated=false;
uint32_t bleSeenGeneration=0, challengeUntil=0;
char challenge[33]={}, switchError[40]={}, rejectedRequest[37]={};


void hexRandom(char* out, size_t bytes) {
  for (size_t i=0;i<bytes;i++) { uint8_t b=esp_random(); snprintf(out+i*2,3,"%02x",b); }
}
bool sameKey(const char* a,const char* b){
  if(!a||!b||strlen(a)!=32||strlen(b)!=32)return false;
  unsigned diff=0;for(unsigned i=0;i<32;i++)diff|=uint8_t(a[i])^uint8_t(b[i]);return !diff;
}
void publishPairing(){pairingVisible=pairing.visible;pairingCodeActive=pairing.active(millis());}
void newPairCode(){snprintf(pin,sizeof(pin),"%06u",unsigned(esp_random()%1000000));memset(candidateKey,0,sizeof(candidateKey));}
bool beginPairing(){
  if(maintenanceActive()||maintenancePending())return false;
  xSemaphoreTake(publication,portMAX_DELAY);
  const bool allowed=pairing.visible||!key[0];
  if(allowed){if(!pairing.visible)pairing.offer(millis(),false);if(pairing.begin(millis()))newPairCode();publishPairing();}
  xSemaphoreGive(publication);return allowed;
}
const char* issuePairKey(const char* code,char* result){
  xSemaphoreTake(publication,portMAX_DELAY);
  const bool allowed=pairing.attempt(millis())&&code&&strlen(code)==6&&!strcmp(code,pin);
  if(allowed){hexRandom(candidateKey,16);candidateAt=millis();strcpy(result,candidateKey);}
  xSemaphoreGive(publication);return allowed?nullptr:"invalid_pin_or_window";
}
// The Mac saves the candidate to Keychain before proving possession. A failed
// PIN, cancelled dialog or failed storage write never destroys the old key.
bool commitCandidate(){
  if(!candidateKey[0]||!pairing.active(millis())||uint32_t(millis()-candidateAt)>30000)return false;
  Preferences p;if(!p.begin("thincube",false))return false;
  const bool saved=p.putString("key",candidateKey)==32;p.end();if(!saved)return false;
  strcpy(key,candidateKey);memset(candidateKey,0,sizeof(candidateKey));pairing.close();publishPairing();return true;
}
bool persist() {
  Preferences p;
  if (!p.begin("thincube", false)) return false;
  p.putBool("allowed",voice.allowed); p.putBool("muted",voice.muted);
  p.putBool("local",voice.localSound); p.putFloat("gain",gain); p.putUChar("bright",brightness);
  p.putUChar("sndVol",soundVolume());p.putBool("sndMute",soundMuted());
  p.putInt("upright",pose.uprightSign);
  const bool saved=p.putInt("faceup",pose.faceUpSign)==sizeof(int32_t);p.end();return saved;
}
bool applyPowerLed(bool enabled) {
  // PM1 PWR_CFG bit4 controls only LED_EN; preserve charging and power rails.
  powerLedAttemptAt=millis();
  uint8_t config=0;
  powerLedAvailable=M5.Power.M5pm1.setLedEnLevel(enabled)&&
    M5.Power.M5pm1.readRegister(0x06,&config,1)&&bool(config&0x10)==enabled;
  if(powerLedAvailable)powerLedOn=enabled;
  return powerLedAvailable;
}
void changePowerLedDebug(bool enabled) {
  const bool applied=applyPowerLed(powerLedPolicy.light(enabled));
  bool saved=false;
  if(applied){
    Preferences p;
    if(p.begin("thincube",false)){saved=p.putBool("ledDebug",enabled)==1;p.end();}
  }
  if(saved)powerLedDebug=enabled;
  else applyPowerLed(powerLedPolicy.light(powerLedDebug));
  Serial.printf("[power-led] debug requested %d applied %d saved %d current %d ready %d on %d available %d\n",enabled,applied,saved,powerLedDebug,powerLedPolicy.ready,powerLedOn,powerLedAvailable);
}
esp_err_t json(httpd_req_t* r, const char* data, const char* status="200 OK") {
  httpd_resp_set_status(r,status); httpd_resp_set_type(r,"application/json");
  httpd_resp_set_hdr(r,"Cache-Control","no-store");
  return httpd_resp_send(r,data,HTTPD_RESP_USE_STRLEN);
}
cJSON* body(httpd_req_t* r) {
  if (r->content_len < 2 || r->content_len > 768) return nullptr;
  char b[769]; size_t n=0;
  while (n<r->content_len) {
    int got=httpd_req_recv(r,b+n,r->content_len-n);
    if (got<=0) return nullptr;
    n+=got;
  }
  b[n]=0; return cJSON_ParseWithLength(b,n);
}
bool enqueue(const Command& c) { return xQueueSend(commands,&c,0)==pdTRUE; }
bool auth(httpd_req_t* r) {
  if(maintenanceActive()||maintenancePending()){
    json(r,"{\"error\":\"busy\"}","409 Conflict");return false;
  }
  if (deviceAuthorized(r)) return true;
  json(r,"{\"error\":\"pairing_required\"}","401 Unauthorized"); return false;
}
esp_err_t info(httpd_req_t* r) {
  char b[384];
  xSemaphoreTake(publication,portMAX_DELAY);bool paired=key[0];xSemaphoreGive(publication);
  snprintf(b,sizeof(b),"{\"name\":\"%s\",\"version\":\"%s\",\"protocol\":1,\"transport\":\"wifi\",\"transportSwitch\":true,\"maintenanceOTA\":true,\"pairingV2\":true,\"pairingOpen\":%s,\"wifiProvisioning\":true,\"paired\":%s}",name,firmwareVersion(),devicePairWindow()?"true":"false",paired?"true":"false");
  return json(r,b);
}
esp_err_t pairingBegin(httpd_req_t* r){
  cJSON* request=body(r);const bool valid=cJSON_IsObject(request);cJSON_Delete(request);
  if(!valid)return json(r,"{\"error\":\"bad_json\"}","400 Bad Request");
  return beginPairing()?json(r,"{\"expiresIn\":120}"):json(r,"{\"error\":\"pairing_not_open\"}","403 Forbidden");
}
esp_err_t pair(httpd_req_t* r) {
  cJSON* j=body(r); const cJSON* p=cJSON_GetObjectItemCaseSensitive(j,"pin");
  char issued[33]{};const auto error=issuePairKey(cJSON_IsString(p)?p->valuestring:nullptr,issued);cJSON_Delete(j);
  if(error)return json(r,"{\"error\":\"invalid_pin_or_window\"}","403 Forbidden");
  char b[128];snprintf(b,sizeof(b),"{\"key\":\"%s\",\"name\":\"%s\"}",issued,name);memset(issued,0,sizeof(issued));return json(r,b);
}
esp_err_t status(httpd_req_t* r) {
  if(!auth(r)) return ESP_OK;
  char b[sizeof(published)]; xSemaphoreTake(publication,portMAX_DELAY); strcpy(b,published); xSemaphoreGive(publication);
  return json(r,b);
}
esp_err_t tapStatus(httpd_req_t* r){
  if(!auth(r))return ESP_OK;
  char b[sizeof(tapPublished)];xSemaphoreTake(publication,portMAX_DELAY);strcpy(b,tapPublished);xSemaphoreGive(publication);
  return json(r,b);
}
esp_err_t tapSettings(httpd_req_t* r){
  if(!auth(r))return ESP_OK;
  cJSON* j=body(r);Command c;strcpy(c.op,"tap");
  const bool valid=tapReadRequest(j,c.tap,c.requestId,sizeof(c.requestId),c.tapAction);cJSON_Delete(j);
  if(!valid)return json(r,"{\"error\":\"invalid_tap_parameters\"}","400 Bad Request");
  return enqueue(c)?json(r,"{\"accepted\":true}"):json(r,"{\"error\":\"busy\"}","503 Service Unavailable");
}
void networkResult(cJSON* result){
  const auto network=provChangeRecord();
  cJSON_AddStringToObject(result,"requestId",network.request);
  cJSON_AddStringToObject(result,"phase",network.phase==WiFiChange::Pending?"pending":network.phase==WiFiChange::Succeeded?"succeeded":network.phase==WiFiChange::Failed?"failed":"idle");
  cJSON_AddStringToObject(result,"error",network.error);
}
esp_err_t networkStatus(httpd_req_t* r){
  if(!auth(r))return ESP_OK;
  auto result=cJSON_CreateObject();networkResult(result);char b[192]{};
  cJSON_PrintPreallocated(result,b,sizeof(b),false);cJSON_Delete(result);return json(r,b);
}
esp_err_t settings(httpd_req_t* r) {
  if(!auth(r)) return ESP_OK;
  cJSON* j=body(r); if(!cJSON_IsObject(j)){cJSON_Delete(j);return json(r,"{\"error\":\"bad_json\"}","400 Bad Request");}
  Command c; strcpy(c.op,"settings"); bool valid=true;
  auto flag=[&](const char* n,int bit,bool& v){auto x=cJSON_GetObjectItemCaseSensitive(j,n);if(x){if(!cJSON_IsBool(x))valid=false;else{c.flags|=bit;v=cJSON_IsTrue(x);}}};
  // The retired deepSleep setting is ignored, like other unknown settings.
  flag("allowed",1,c.allowed); flag("muted",2,c.muted); flag("localSound",4,c.local); flag("soundMuted",32,c.soundMuted);flag("powerLedDebug",256,c.powerLedDebug);
  auto b=cJSON_GetObjectItemCaseSensitive(j,"brightness");
  if(b){if(!cJSON_IsNumber(b)||b->valuedouble<8||b->valuedouble>255)valid=false;else{c.flags|=8;c.brightness=b->valueint;}}
  auto g=cJSON_GetObjectItemCaseSensitive(j,"gain");
  if(g){if(!cJSON_IsNumber(g)||g->valuedouble<.1||g->valuedouble>4)valid=false;else{c.flags|=16;c.gain=g->valuedouble;}}
  auto volume=cJSON_GetObjectItemCaseSensitive(j,"soundVolume");
  if(volume){if(!cJSON_IsNumber(volume)||!isfinite(volume->valuedouble)||volume->valuedouble<0||volume->valuedouble>100||volume->valuedouble!=volume->valueint)valid=false;else{c.flags|=64;c.soundVolume=volume->valueint;}}
  cJSON_Delete(j);
  if(!valid)return json(r,"{\"error\":\"invalid_settings\"}","400 Bad Request");
  return enqueue(c)?json(r,"{\"accepted\":true}"):json(r,"{\"error\":\"busy\"}","503 Service Unavailable");
}
esp_err_t wifi(httpd_req_t* r) {
  if(!auth(r))return ESP_OK;
  cJSON* j=body(r);auto s=cJSON_GetObjectItemCaseSensitive(j,"ssid");auto p=cJSON_GetObjectItemCaseSensitive(j,"password");
  if(!cJSON_IsString(s)||!cJSON_IsString(p)||!validWiFiCredentials(s->valuestring,p->valuestring)){
    cJSON_Delete(j);return json(r,"{\"error\":\"invalid_wifi\"}","400 Bad Request");
  }
  auto id=cJSON_GetObjectItemCaseSensitive(j,"requestId");char generated[37];snprintf(generated,sizeof(generated),"wifi-%08x-%08x",unsigned(esp_random()),unsigned(millis()));
  const char* error=provRequestNetwork(s->valuestring,p->valuestring,cJSON_IsString(id)?id->valuestring:generated);cJSON_Delete(j);
  if(!error)return json(r,"{\"accepted\":true}");
  char message[80];snprintf(message,sizeof(message),"{\"error\":\"%s\"}",error);return json(r,message,"409 Conflict");
}
esp_err_t maintenance(httpd_req_t* r){
  // A repeated request can prove possession of the same key after admission;
  // all actual admission/state mutation remains under transportAdmission().
  if(!deviceAuthorized(r))return json(r,"{\"error\":\"pairing_required\"}","401 Unauthorized");
  cJSON* request=body(r);const auto id=cJSON_GetObjectItemCaseSensitive(request,"requestId");
  const char* error=cJSON_IsString(id)?maintenanceRequest(id->valuestring):"invalid_request";
  cJSON_Delete(request);
  if(!error)return json(r,"{\"accepted\":true}");
  char message[80];snprintf(message,sizeof(message),"{\"error\":\"%s\"}",error);
  return json(r,message,"409 Conflict");
}
esp_err_t ws(httpd_req_t* r) {
  if(r->method==HTTP_GET) {
    if(!auth(r))return ESP_FAIL;
    Command c; strcpy(c.op,"connect");c.fd=httpd_req_to_sockfd(r);
    sockaddr_storage peer{};socklen_t len=sizeof(peer);
    if(getpeername(c.fd,(sockaddr*)&peer,&len)!=0)return ESP_FAIL;
    if(!peerIPv4(peer,len,c.address))return ESP_FAIL;
    return enqueue(c)?ESP_OK:ESP_FAIL;
  }
  httpd_ws_frame_t f{}; f.type=HTTPD_WS_TYPE_TEXT;
  if(httpd_ws_recv_frame(r,&f,0)!=ESP_OK || f.len>768)return ESP_FAIL;
  if(f.type==HTTPD_WS_TYPE_CLOSE)return ESP_FAIL;
  // Consume both JSON frame representations; leaving a binary payload unread
  // desynchronizes the next WebSocket header and tears down the control lease.
  if(f.type!=HTTPD_WS_TYPE_TEXT&&f.type!=HTTPD_WS_TYPE_BINARY)return ESP_FAIL;
  char b[769];f.payload=(uint8_t*)b;
  if(httpd_ws_recv_frame(r,&f,768)!=ESP_OK)return ESP_FAIL;
  b[f.len]=0;
  cJSON* j=cJSON_Parse(b);auto op=cJSON_GetObjectItemCaseSensitive(j,"op");
  Command c;c.fd=httpd_req_to_sockfd(r);
  if(!cJSON_IsString(op)||strlen(op->valuestring)>=sizeof(c.op)){cJSON_Delete(j);return ESP_FAIL;}
  strcpy(c.op,op->valuestring);
  auto number=[&](const char* n){auto v=cJSON_GetObjectItemCaseSensitive(j,n);return cJSON_IsNumber(v)?v->valuedouble:0;};
  if(!strcmp(c.op,"heartbeat")&&cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(j,"tzMin")))
    c.wall.parse(number("utcMs"),number("tzMin"));
  c.epoch=uint32_t(number("epoch"));c.ack=uint32_t(number("ack"));c.port=int(number("port"));
  if(!strcmp(c.op,"sleep_ack")){
    const double id=number("sleepId");
    if(!isfinite(id)||id<1||id>UINT32_MAX||id!=uint32_t(id)){cJSON_Delete(j);return ESP_FAIL;}
    c.ack=uint32_t(id);
  }
  if(!readKeyProtocol(j,c)||!readGestureProtocol(j,c)){cJSON_Delete(j);return ESP_FAIL;}
  c.ready=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j,"ready"));
  auto target=cJSON_GetObjectItemCaseSensitive(j,"target"),id=cJSON_GetObjectItemCaseSensitive(j,"requestId");
  if(cJSON_IsString(target)&&strlen(target->valuestring)<sizeof(c.target))strcpy(c.target,target->valuestring);
  if(cJSON_IsString(id)&&strlen(id->valuestring)<sizeof(c.requestId))strcpy(c.requestId,id->valuestring);
  cJSON_Delete(j);
  if(!enqueue(c))return ESP_FAIL;
  char response[sizeof(published)];xSemaphoreTake(publication,portMAX_DELAY);strcpy(response,published);xSemaphoreGive(publication);
  httpd_ws_frame_t out{};out.type=HTTPD_WS_TYPE_TEXT;out.payload=(uint8_t*)response;out.len=strlen(response);
  return httpd_ws_send_frame(r,&out);
}
void edge(bool down,char key='a') {
  if(keyEdges.push(down,key))return;
  voice.stop();walkieKeys.update(false,false,false);keyEdges.clear();
  keyEdges.push(false,'a');if(dualKeys)keyEdges.push(false,'b');
}
const char* voiceBlock() {
  if(!voice.allowed)return "disabled";
  if(voice.muted)return "muted";
  if(voice.busy)return "busy";
  if(!voice.peer)return "disconnected";
  if(!pose.uprightSign)return "calibration";
  if(voice.sleeping)return "sleeping";
  if(transportMode()==TransportMode::BLE&&audioReady()&&!blePerformanceReady())return "radio";
  if(!voice.captureReady&&captureRequested)return "microphone";
  if(voice.streaming)return "";
  return voice.inverted&&voice.poseRearmRequired ? "rearm" : "invert";
}
void publish() {
  cJSON* j=cJSON_CreateObject();
  // One cached, optional power sample per second. Older clients ignore it.
  static char powerJSON[640]={};static uint32_t powerAt=0;
  if(!powerJSON[0]||powerAt!=powerSampleAt()){
    if(powerFormatJSON(powerJSON,sizeof(powerJSON),millis()))powerAt=powerSampleAt();
    else powerJSON[0]=0;
  }
  if(powerJSON[0])cJSON_AddRawToObject(j,"power",powerJSON);
  cJSON_AddNumberToObject(j,"epoch",epoch);
  cJSON_AddStringToObject(j,"deviceId",name);
  cJSON_AddStringToObject(j,"transport",transportName(transportMode()));
  cJSON_AddBoolToObject(j,"transportSwitch",true);
  cJSON_AddBoolToObject(j,"wifiProvisioning",true);
  cJSON_AddNumberToObject(j,"audioRate",transportMode()==TransportMode::BLE?16000:48000);
  cJSON_AddStringToObject(j,"audioCodec",transportMode()==TransportMode::BLE?"ima_adpcm":"pcm_s16le");
  cJSON_AddBoolToObject(j,"transportAudioReady",transportMode()!=TransportMode::BLE||bleAudioReady());
  if(transportMode()==TransportMode::BLE){cJSON_AddNumberToObject(j,"bleMtu",bleMTU());cJSON_AddNumberToObject(j,"bleAudioDropped",bleAudioDropped());}
  const auto& transaction=transportRecord();auto tr=cJSON_AddObjectToObject(j,"transportTransaction");
  cJSON_AddStringToObject(tr,"requestId",transaction.request);cJSON_AddStringToObject(tr,"source",transaction.source);
  const auto requested=transaction.phase==SwitchPhase::RolledBack?(transaction.previous==TransportMode::BLE?TransportMode::WiFi:TransportMode::BLE):transaction.mode;
  cJSON_AddStringToObject(tr,"target",transportName(requested));cJSON_AddStringToObject(tr,"previous",transportName(transaction.previous));
  cJSON_AddStringToObject(tr,"phase",switchName(transaction.phase));
  cJSON_AddStringToObject(j,"transportError",switchError);cJSON_AddStringToObject(j,"rejectedRequest",rejectedRequest);
  cJSON_AddBoolToObject(j,"allowed",voice.allowed);cJSON_AddBoolToObject(j,"muted",voice.muted);
  cJSON_AddBoolToObject(j,"localSound",voice.localSound);cJSON_AddBoolToObject(j,"streaming",voice.streaming);
  // Keep legacy status fields readable by older clients; sleep is automatic.
  cJSON_AddBoolToObject(j,"deepSleep",true);cJSON_AddBoolToObject(j,"deepSleepAvailable",deepSleepAvailable());
  cJSON_AddBoolToObject(j,"deepSleepStaged",true);
  cJSON_AddBoolToObject(j,"deepSleepUnified",true);
  cJSON_AddBoolToObject(j,"powerLedDebug",powerLedDebug);cJSON_AddBoolToObject(j,"powerLedAvailable",powerLedAvailable);
  cJSON_AddBoolToObject(j,"powerLedReady",powerLedPolicy.ready);cJSON_AddBoolToObject(j,"powerLedOn",powerLedOn);
  auto sleeping=cJSON_AddObjectToObject(j,"sleep");
  cJSON_AddNumberToObject(sleeping,"id",deepSleepSequence());cJSON_AddStringToObject(sleeping,"phase",deepSleepPending()?"preparing":"awake");
  cJSON_AddNumberToObject(j,"keyProtocol",2);cJSON_AddNumberToObject(j,"keyMode",dualKeys?2:1);
  cJSON_AddBoolToObject(j,"heldB",walkieKeys.heldB);
  cJSON_AddNumberToObject(j,"gestureProtocol",GestureProtocol);cJSON_AddNumberToObject(j,"gestureMode",gesturesNegotiated?1:0);
  cJSON_AddNumberToObject(j,"tapProtocol",TapProtocol);cJSON_AddNumberToObject(j,"tapMode",tapsNegotiated?1:0);
  if(const auto event=gestureEvents.front(millis())){
    auto g=cJSON_AddObjectToObject(j,"gesture");cJSON_AddNumberToObject(g,"seq",event->seq);
    cJSON_AddStringToObject(g,"type","double_tap");cJSON_AddNumberToObject(g,"ageMs",uint32_t(millis()-event->at));
  }else cJSON_AddNullToObject(j,"gesture");
  cJSON_AddBoolToObject(j,"manual",voice.manual);cJSON_AddBoolToObject(j,"held",voice.held);
  cJSON_AddBoolToObject(j,"micReady",voice.captureReady);cJSON_AddBoolToObject(j,"inverted",voice.inverted);
  cJSON_AddBoolToObject(j,"micDemand",captureRequested);
  cJSON_AddBoolToObject(j,"calibrated",pose.uprightSign!=0);cJSON_AddBoolToObject(j,"faceCalibrated",pose.faceUpSign!=0);
  cJSON_AddStringToObject(j,"pose",poseName(pose.stable));
  cJSON_AddStringToObject(j,"voiceBlock",voiceBlock());
  if(calibrationSeq){
    auto report=cJSON_AddObjectToObject(j,"calibration");
    cJSON_AddNumberToObject(report,"seq",calibrationSeq);
    cJSON_AddStringToObject(report,"op",calibrationOp);
    cJSON_AddBoolToObject(report,"ok",calibrationOK);
  }
  cJSON_AddNumberToObject(j,"gain",gain);cJSON_AddNumberToObject(j,"brightness",brightness);cJSON_AddNumberToObject(j,"level",audioLevel());
  cJSON_AddNumberToObject(j,"soundVolume",soundVolume());cJSON_AddBoolToObject(j,"soundMuted",soundMuted());
  cJSON_AddBoolToObject(j,"soundPlaying",soundPlaying());cJSON_AddNumberToObject(j,"soundCount",soundCount());
  cJSON_AddNumberToObject(j,"audioFrames",audioFrameCount());
  cJSON_AddNumberToObject(j,"audioDropped",audioDropCount());
  cJSON_AddStringToObject(j,"ota",otaStageName(otaStage()));
  esp_ota_img_states_t bootState;
  const bool verified=esp_ota_get_state_partition(esp_ota_get_running_partition(),&bootState)!=ESP_OK||bootState!=ESP_OTA_IMG_PENDING_VERIFY;
  cJSON_AddBoolToObject(j,"bootVerified",verified);
  cJSON_AddBoolToObject(j,"maintenanceOTA",true);
  char cookie[33];for(int i=0;i<16;i++)snprintf(cookie+i*2,3,"%02x",nonce[i]);cJSON_AddStringToObject(j,"session",cookie);
  if(const auto next=keyEdges.front()){
    auto e=cJSON_AddObjectToObject(j,"edge");cJSON_AddNumberToObject(e,"seq",next->seq);cJSON_AddBoolToObject(e,"down",next->down);
    if(dualKeys){const char source[]={next->key,0};cJSON_AddStringToObject(e,"key",source);}
  }
  static char b[sizeof(published)]; if(cJSON_PrintPreallocated(j,b,sizeof(b),false)){
    xSemaphoreTake(publication,portMAX_DELAY);strcpy(published,b);xSemaphoreGive(publication);
  }
  cJSON_Delete(j);
}
void bleResponse(cJSON* request,cJSON* result){
  auto rid=cJSON_GetObjectItemCaseSensitive(request,"rid");
  if(cJSON_IsNumber(rid))cJSON_AddNumberToObject(result,"rid",rid->valuedouble);
  static char text[2048];if(cJSON_PrintPreallocated(result,text,sizeof(text),false))bleSendControl(text);cJSON_Delete(result);
}
void bleRequest(const char* text){
  cJSON* j=cJSON_Parse(text);auto op=cJSON_GetObjectItemCaseSensitive(j,"op");
  if(!cJSON_IsObject(j)||!cJSON_IsString(op)){cJSON_Delete(j);return;}
  const char* operation=op->valuestring;cJSON* result=cJSON_CreateObject();
  const char* error=nullptr;
  if(!strcmp(operation,"info")){
    connectionTimingMark(ConnectionStage::Info);
    cJSON_AddStringToObject(result,"name",name);cJSON_AddStringToObject(result,"version",firmwareVersion());
    cJSON_AddNumberToObject(result,"protocol",1);cJSON_AddBoolToObject(result,"paired",key[0]);
    cJSON_AddStringToObject(result,"transport","ble");cJSON_AddBoolToObject(result,"transportSwitch",true);
    cJSON_AddBoolToObject(result,"maintenanceOTA",true);
    cJSON_AddBoolToObject(result,"pairingV2",true);cJSON_AddBoolToObject(result,"pairingOpen",devicePairWindow());cJSON_AddBoolToObject(result,"wifiProvisioning",true);
  }else if(!strcmp(operation,"pair_begin")){
    if(!beginPairing())error="pairing_not_open";else cJSON_AddNumberToObject(result,"expiresIn",120);
  }else if(!strcmp(operation,"challenge")){
    connectionTimingMark(ConnectionStage::Challenge);
    hexRandom(challenge,16);challengeUntil=millis()+10000;cJSON_AddStringToObject(result,"nonce",challenge);
  }else if(!strcmp(operation,"pair")){
    auto p=cJSON_GetObjectItemCaseSensitive(j,"pin");char issued[33]{};
    error=issuePairKey(cJSON_IsString(p)?p->valuestring:nullptr,issued);
    if(!error){cJSON_AddStringToObject(result,"key",issued);cJSON_AddStringToObject(result,"name",name);}memset(issued,0,sizeof(issued));
  }else if(!strcmp(operation,"auth")){
    auto proof=cJSON_GetObjectItemCaseSensitive(j,"proof");uint8_t binaryKey[16]={},digest[32]={};char message[128],hex[65]={};
    const char* proofKey=pairing.visible?candidateKey:key;
    for(int i=0;i<16;i++){char h[3]={proofKey[i*2],proofKey[i*2+1],0};binaryKey[i]=strtoul(h,nullptr,16);}
    snprintf(message,sizeof(message),"ThinCube-BLE-v1|%s|%s",name,challenge);
    const auto* md=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    mbedtls_md_hmac(md,binaryKey,16,(const uint8_t*)message,strlen(message),digest);
    for(int i=0;i<32;i++)snprintf(hex+i*2,3,"%02x",digest[i]);
    unsigned diff=0;if(cJSON_IsString(proof)&&strlen(proof->valuestring)==64)for(int i=0;i<64;i++)diff|=uint8_t(hex[i])^uint8_t(proof->valuestring[i]);else diff=1;
    bool valid=proofKey[0]&&challenge[0]&&int32_t(challengeUntil-millis())>0&&!diff;
    if(valid&&pairing.visible){xSemaphoreTake(publication,portMAX_DELAY);valid=commitCandidate();xSemaphoreGive(publication);}
    challenge[0]=0;memset(binaryKey,0,sizeof(binaryKey));memset(digest,0,sizeof(digest));
    if(!valid)error="pairing_required";
    else{bleAuthenticated=true;Command c;strcpy(c.op,"connect");c.fd=-2;if(!enqueue(c)){bleAuthenticated=false;error="busy";}else{connectionTimingMark(ConnectionStage::Authenticated);cJSON_AddBoolToObject(result,"authenticated",true);}}
  }else if(!bleAuthenticated)error="pairing_required";
  else if(!strcmp(operation,"maintenance")){
    const auto id=cJSON_GetObjectItemCaseSensitive(j,"requestId");
    error=cJSON_IsString(id)?maintenanceRequest(id->valuestring):"invalid_request";
    if(!error)cJSON_AddBoolToObject(result,"accepted",true);
  }
  else if((maintenanceActive()||maintenancePending())&&strcmp(operation,"status"))error="busy";
  else if(!strcmp(operation,"status")){cJSON_Delete(result);result=cJSON_Parse(published);if(!result)result=cJSON_CreateObject();}
  else if(!strcmp(operation,"network_result")){networkResult(result);}
  else if(!strcmp(operation,"tap")){
    auto action=cJSON_GetObjectItemCaseSensitive(j,"action");
    if(!action||(cJSON_IsString(action)&&!strcmp(action->valuestring,"status"))){
      cJSON_Delete(result);result=cJSON_Parse(tapPublished);if(!result)result=cJSON_CreateObject();
    }else{
      Command c;strcpy(c.op,"tap");c.fd=-2;
      if(!tapReadRequest(j,c.tap,c.requestId,sizeof(c.requestId),c.tapAction))error="invalid_tap_parameters";
      else if(!enqueue(c))error="busy";else cJSON_AddBoolToObject(result,"accepted",true);
    }
  }
  else if(!strcmp(operation,"wifi")){
    auto s=cJSON_GetObjectItemCaseSensitive(j,"ssid"),p=cJSON_GetObjectItemCaseSensitive(j,"password"),id=cJSON_GetObjectItemCaseSensitive(j,"requestId");
    if(!cJSON_IsString(s)||!cJSON_IsString(p)||!cJSON_IsString(id))error="invalid_wifi";
    else error=provRequestNetwork(s->valuestring,p->valuestring,id->valuestring);
    if(!error)cJSON_AddBoolToObject(result,"accepted",true);
  }
  else{
    Command c;c.fd=-2;bool valid=true;snprintf(c.op,sizeof(c.op),"%s",operation);
    auto number=[&](const char* n){auto v=cJSON_GetObjectItemCaseSensitive(j,n);return cJSON_IsNumber(v)?v->valuedouble:0;};
    if(!strcmp(c.op,"heartbeat")&&cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(j,"tzMin")))
      c.wall.parse(number("utcMs"),number("tzMin"));
    if(!readKeyProtocol(j,c)||!readGestureProtocol(j,c))valid=false;
    c.epoch=uint32_t(number("epoch"));c.ack=uint32_t(number("ack"));c.ready=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j,"ready"));
    if(!strcmp(operation,"settings")){
      auto flag=[&](const char* n,int bit,bool& v){auto x=cJSON_GetObjectItemCaseSensitive(j,n);if(x){if(!cJSON_IsBool(x))valid=false;else{c.flags|=bit;v=cJSON_IsTrue(x);}}};
      flag("allowed",1,c.allowed);flag("muted",2,c.muted);flag("localSound",4,c.local);flag("soundMuted",32,c.soundMuted);flag("powerLedDebug",256,c.powerLedDebug);
      auto numeric=[&](const char* n,int bit,double low,double high,double& value){auto x=cJSON_GetObjectItemCaseSensitive(j,n);if(x){if(!cJSON_IsNumber(x)||!isfinite(x->valuedouble)||x->valuedouble<low||x->valuedouble>high)valid=false;else{c.flags|=bit;value=x->valuedouble;}}};
      double bright=c.brightness,volume=c.soundVolume,g=c.gain;numeric("brightness",8,8,255,bright);numeric("gain",16,.1,4,g);numeric("soundVolume",64,0,100,volume);
      if(bright!=int(bright)||volume!=int(volume))valid=false;c.brightness=bright;c.gain=g;c.soundVolume=volume;
    }else if(!strcmp(operation,"transport_switch")||!strcmp(operation,"transport_commit")){
      auto id=cJSON_GetObjectItemCaseSensitive(j,"requestId"),t=cJSON_GetObjectItemCaseSensitive(j,"target");
      if(!cJSON_IsString(id)||!id->valuestring[0]||strlen(id->valuestring)>36)valid=false;else strcpy(c.requestId,id->valuestring);
      if(cJSON_IsString(t)&&strlen(t->valuestring)<sizeof(c.target))strcpy(c.target,t->valuestring);
    }else if(!strcmp(operation,"sleep_ack")){
      auto id=cJSON_GetObjectItemCaseSensitive(j,"sleepId");
      if(!cJSON_IsNumber(id)||!isfinite(id->valuedouble)||id->valuedouble<1||id->valuedouble>UINT32_MAX||id->valuedouble!=uint32_t(id->valuedouble))valid=false;
      else c.ack=uint32_t(id->valuedouble);
    }else if(strcmp(operation,"heartbeat")&&strcmp(operation,"start")&&strcmp(operation,"stop")&&strcmp(operation,"sound_preview")&&strcmp(operation,"calibrate_inverted")&&strcmp(operation,"calibrate_upright")&&strcmp(operation,"calibrate_faceup")&&strcmp(operation,"battery_cal_arm")&&strcmp(operation,"battery_cal_cancel"))valid=false;
    if(!valid)error="invalid_command";else if(!enqueue(c))error="busy";else cJSON_AddBoolToObject(result,"accepted",true);
  }
  if(error)cJSON_AddStringToObject(result,"error",error);
  // Fire-and-forget heartbeats already have the ATT write response.
  // Only correlated exchanges need an additional application acknowledgement.
  if((!strcmp(operation,"heartbeat")||!strcmp(operation,"sleep_ack"))&&!cJSON_GetObjectItemCaseSensitive(j,"rid")&&!error)cJSON_Delete(result);
  else bleResponse(j,result);
  cJSON_Delete(j);
}

}

void devicePowerLedBegin(){
  powerLedPolicy=PowerLedPolicy{};
  applyPowerLed(true);
}
void devicePowerLedTick(uint32_t now){
  const bool captureWanted=captureRequested&&!soundPlaying();
  const PowerLedPolicy::Health health{
    uiStartupReady(),motionActivityHealthy(now),
    audioInitialized()&&(!captureWanted||(audioReady()&&audioDelivered())),healthy,
    transportMode()==TransportMode::BLE?bleHealthy():WiFi.getMode()!=WIFI_OFF
  };
  const bool wasReady=powerLedPolicy.ready,wasAvailable=powerLedAvailable,wasOn=powerLedOn;
  powerLedPolicy.update(now,health);
  const bool target=powerLedPolicy.light(powerLedDebug);
  if((!powerLedAvailable||target!=powerLedOn)&&
     (powerLedAvailable||uint32_t(now-powerLedAttemptAt)>=1000)){
    const bool applied=applyPowerLed(target);
    Serial.printf("[power-led] output %d confirmed %d\n",target,applied);
  }
  if(wasReady!=powerLedPolicy.ready||wasAvailable!=powerLedAvailable||wasOn!=powerLedOn)bleSnapshotDirty=true;
  if(!wasReady&&powerLedPolicy.ready)Serial.printf("[boot-ready] local startup stable %ums; LED debug %d on %d available %d\n",unsigned(PowerLedPolicy::StableMs),powerLedDebug,powerLedOn,powerLedAvailable);
  static uint32_t lastReport=0;
  if(!powerLedPolicy.ready&&uint32_t(now-lastReport)>=5000){
    lastReport=now;
    Serial.printf("[boot-ready] waiting display %d motion %d audio %d control %d radio %d\n",health.display,health.motion,health.audio,health.control,health.radio);
  }
}

void deviceBegin() {
  commands=xQueueCreate(12,sizeof(Command));publication=xSemaphoreCreateMutex();
  snprintf(name,sizeof(name),"ThinCube-%06X",unsigned(ESP.getEfuseMac()>>24)&0xffffff);
  Preferences p;if(p.begin("thincube",true)){
    voice.allowed=p.getBool("allowed",false);voice.muted=p.getBool("muted",false);voice.localSound=p.getBool("local",true);
    soundConfigure(p.getUChar("sndVol",35),p.getBool("sndMute",false));
    gain=p.getFloat("gain",1);brightness=p.getUChar("bright",128);pose.uprightSign=p.getInt("upright",0);pose.faceUpSign=p.getInt("faceup",0);
    // Legacy NVS "deep" is deliberately ignored: all devices use 5/10/20m.
    powerLedDebug=p.getBool("ledDebug",p.getBool("pwrLed",false));
    snprintf(key,sizeof(key),"%s",p.getString("key","").c_str());p.end();
  }
  Serial.printf("[power-led] boot debug %d on %d available %d\n",powerLedDebug,powerLedOn,powerLedAvailable);
  snprintf(pin,sizeof(pin),"%06u",unsigned(esp_random()%1000000));
  audioBegin(transportMode()==TransportMode::BLE);
  if(!key[0]){pairing.offer(millis(),false);publishPairing();}
  healthy=commands&&publication&&M5.Mic.isEnabled();
}
void deviceRegister(httpd_handle_t server) {
  const httpd_uri_t routes[]={
    {.uri="/api/info",.method=HTTP_GET,.handler=info},
    {.uri="/api/pair",.method=HTTP_POST,.handler=pair},
    {.uri="/api/pair/begin",.method=HTTP_POST,.handler=pairingBegin},
    {.uri="/api/status",.method=HTTP_GET,.handler=status},
    {.uri="/api/tap",.method=HTTP_GET,.handler=tapStatus},
    {.uri="/api/tap",.method=HTTP_POST,.handler=tapSettings},
    {.uri="/api/network",.method=HTTP_GET,.handler=networkStatus},
    {.uri="/api/settings",.method=HTTP_POST,.handler=settings},
    {.uri="/api/wifi",.method=HTTP_POST,.handler=wifi},
    {.uri="/api/maintenance",.method=HTTP_POST,.handler=maintenance},
    {.uri="/control",.method=HTTP_GET,.handler=ws,.is_websocket=true},
  };
  for(auto& route:routes)if(httpd_register_uri_handler(server,&route)!=ESP_OK)healthy=false;
  String host=String(name);host.toLowerCase();
  if(MDNS.begin(host.c_str())){MDNS.setInstanceName(name);MDNS.addService("thincube","tcp",80);MDNS.addServiceTxt("thincube","tcp","protocol","1");connectionTimingMark(ConnectionStage::Bonjour);}
  else healthy=false;
  runtimeRegistered=healthy;
  if(healthy)connectionTimingMark(ConnectionStage::Services);
}
bool deviceAuthorized(httpd_req_t* req) {
  char supplied[33]{};
  if(httpd_req_get_hdr_value_str(req,"X-ThinCube-Key",supplied,sizeof(supplied))!=ESP_OK)return false;
  xSemaphoreTake(publication,portMAX_DELAY);
  const bool ok=pairing.visible?(sameKey(supplied,candidateKey)&&commitCandidate()):sameKey(supplied,key);
  xSemaphoreGive(publication);return ok;
}
void deviceOpenPairing() {
  const int previousOwner=owner;
  voice.pause();voice.setPeer(false,millis());controlLease.reset();owner=-1;resetKeyControl();
  xSemaphoreTake(publication,portMAX_DELAY);
  pairing.offer(millis(),true);newPairCode();publishPairing();
  xSemaphoreGive(publication);
  // Revoking the owner must also end its socket: otherwise stale heartbeats
  // still receive snapshots and the Mac reports online without control.
  otaCloseControlConnection(previousOwner);
  bleAuthenticated=false;bleDisconnect();
}
bool devicePairWindow(){return pairingVisible.load();}
bool devicePairCodeActive(){return pairingCodeActive.load();}
bool devicePaired(){return key[0];}
void deviceRefreshPairing(){xSemaphoreTake(publication,portMAX_DELAY);pairing.offer(millis(),true);newPairCode();publishPairing();xSemaphoreGive(publication);}
void deviceCancelPairing(){
  xSemaphoreTake(publication,portMAX_DELAY);memset(candidateKey,0,sizeof(candidateKey));
  if(key[0])pairing.close();else pairing.offer(millis(),false);publishPairing();xSemaphoreGive(publication);
  bleAuthenticated=false;bleDisconnect();
}
bool deviceForgetPairing(){
  Preferences p;if(!p.begin("thincube",false))return false;
  const bool ok=!p.isKey("key")||p.remove("key");p.end();if(!ok)return false;
  xSemaphoreTake(publication,portMAX_DELAY);memset(key,0,sizeof(key));memset(candidateKey,0,sizeof(candidateKey));
  pairing.offer(millis(),false);publishPairing();xSemaphoreGive(publication);bleAuthenticated=false;devicePause();bleDisconnect();return true;
}
const char* devicePairPin(){return pin;}
const char* deviceName(){return name;}
void deviceStop(){stopVoice();}
void devicePause(){voice.pause();walkieKeys.update(false,false,false);}
void deviceToggleMute(){voice.muted=!voice.muted;if(voice.muted)stopVoice();persist();}
bool deviceStreaming(){return voice.streaming;}
bool deviceCaptureRequested(){return captureRequested;}
bool deviceVoicePreparing(){return voicePreparing||voice.pendingGesture||voice.pendingManual;}
bool deviceHeldA(){return voice.held;}
bool deviceHeldB(){return walkieKeys.heldB;}
bool deviceHeld(){return deviceHeldA()||deviceHeldB();}
bool deviceWalkieKeysActive(){return otaBootNotice()==OtaBootNotice::None&&dualKeys&&voice.streaming&&voice.inverted&&voice.canStream()&&!(displayOrientation.rotation&1)&&!uiLandscapeActive();}
bool deviceMuted(){return voice.muted;}
bool deviceLocalSound(){return voice.localSound&&!voice.muted;}
bool deviceInverted(){return voice.inverted;}
uint8_t deviceDisplayRotation(){return displayOrientation.rotation;}
bool deviceHealthy(){return healthy&&(transportMode()==TransportMode::BLE?bleHealthy():runtimeRegistered)&&
  audioInitialized()&&(!captureRequested||(audioReady()&&audioDelivered()));}
bool deviceBootHealthy(){
  if(!healthy||!audioInitialized()||(captureRequested&&(!audioReady()||!audioDelivered())))return false;
  if(maintenanceActive())return maintenanceReady();
  if(connectionSetupActive())return connectionSetupPage()==SetupPage::Choose||connectionSetupPage()==SetupPage::Saving;
  if(provActive())return provServiceHealthy();
  // Wi-Fi starts before association and provisioning can be healthy offline.
  // Once associated, the local HTTP services must actually start as well.
  if(transportMode()==TransportMode::BLE)return bleHealthy();
  return WiFi.getMode()!=WIFI_OFF&&(WiFi.status()!=WL_CONNECTED||runtimeRegistered);
}
bool deviceControlConnected(uint32_t ms){
  const bool link=transportMode()==TransportMode::BLE?(bleConnected()&&bleAuthenticated):WiFi.status()==WL_CONNECTED;
  return link&&!transportBusy()&&controlLease.connected(ms);
}
bool deviceDoubleTap(uint32_t now){
  if(!TapProtocol||!tapsNegotiated||!gesturesNegotiated||!deviceWalkieKeysActive()||!deviceControlConnected(now)||
     M5.BtnA.isPressed()||M5.BtnB.isPressed())return false;
  const bool queued=gestureEvents.push(now);
  Serial.printf("[gesture] type=double_tap seq=%u queued=%d\n",unsigned(gestureEvents.sequence),queued);
  return queued;
}
UIStatus::VoiceInputs deviceVoiceStatus(uint32_t ms){
  return {voice.muted,voice.streaming,voice.allowed,deviceControlConnected(ms),voice.peer,voice.captureReady,pose.uprightSign!=0,voice.sleeping,captureRequested};
}
const char* deviceVoiceBlock(){return voiceBlock();}
float deviceLevel(){return voice.muted||soundSuppressListening(millis())?0:audioLevel();}
uint8_t deviceBrightness(){return brightness;}
DevicePose devicePose(){return pose.stable;}
DevicePose devicePoseCandidate(){return pose.candidate;}
void deviceMotion(float x,float y,float z,float gyro,uint32_t ms){
  // The session keeps this guard through moving/Other, even after the detector
  // has left Inverted. Explicit stop/mute/disconnect releases it immediately.
  const bool guarded=voice.poseExitGuarded();
  pose.update(x,y,z,gyro,ms,guarded);
  const uint8_t previous=displayOrientation.rotation;
  // Wait for the voice pose exit before handing A to a landscape game. The
  // independent 90ms visual rotation must not bypass voice's confirmation.
  displayOrientation.update(x,y,z,gyro,pose.uprightSign,ms,uiOrientationLocked()||guarded);
  if(displayOrientation.rotation!=previous)Serial.printf("[orientation] target %u confirmed %ums\n",displayOrientation.rotation,unsigned(displayOrientation.confirmedAfterMs));
}
void deviceTick(uint32_t ms,bool sleeping,bool busy) {
  xSemaphoreTake(publication,portMAX_DELAY);
  // Sample under the lock: uiTick/HTTP can open or refresh after loop's ms.
  const bool expired=pairing.expire(millis(),key[0]);if(expired)memset(candidateKey,0,sizeof(candidateKey));publishPairing();
  xSemaphoreGive(publication);
  if(expired&&key[0]){bleAuthenticated=false;bleDisconnect();}
  if(transportMode()==TransportMode::BLE){
    if(bleSeenGeneration!=bleGeneration()){bleSeenGeneration=bleGeneration();bleAuthenticated=false;challenge[0]=0;voice.setPeer(false,ms);controlLease.reset();owner=-1;resetKeyControl();}
    static char message[769];for(int i=0;i<4&&bleTake(message,sizeof(message));i++)bleRequest(message);
  }
  const bool maintenanceBusy=maintenanceActive()||maintenancePending();
  voice.sleeping=sleeping;voice.busy=busy||maintenanceBusy||transportBusy()||powerCalibrationOwnsUI()||deepSleepPending();
  Command c;
  bool commandChanged=false;
  while(xQueueReceive(commands,&c,0)==pdTRUE) {
    if(strcmp(c.op,"heartbeat"))commandChanged=true;
    if((maintenanceActive()||maintenancePending())&&strcmp(c.op,"stop")&&strcmp(c.op,"heartbeat"))continue;
    if(idleControlActivity(c.op))uiPowerActivity();
    if(strcmp(c.op,"heartbeat")&&strcmp(c.op,"sleep_ack"))deepSleepCancel();
    voice.busy=busy||maintenanceBusy||transportBusy()||powerCalibrationOwnsUI()||deepSleepPending();
    if(!strcmp(c.op,"connect")){
      if(owner!=c.fd)otaCloseControlConnection(owner);
      voice.setPeer(false,ms);controlLease.reset();owner=c.fd;outputIP=IPAddress(c.address);epoch=esp_random();resetKeyControl();
      connectionTimingMark(ConnectionStage::Session);
      Serial.printf("[control] IPv4 audio peer %s\n",outputIP.toString().c_str());
    } else if(!strcmp(c.op,"tap")) {
      if(c.tapAction==TapAction::ResetCounters)imuTapReset(c.requestId);
      else if(c.tapAction==TapAction::RestoreRecommended)imuTapRestore(c.requestId);
      else imuTapConfigure(c.tap,c.requestId);
    } else if(!strcmp(c.op,"settings")) {
      bleSnapshotDirty=true;
      if(c.flags&1)voice.allowed=c.allowed;if(c.flags&2)voice.muted=c.muted;if(c.flags&4)voice.localSound=c.local;
      if(c.flags&8)brightness=c.brightness;if(c.flags&16)gain=c.gain;
      if(c.flags&(32|64))soundConfigure(c.flags&64?c.soundVolume:soundVolume(),c.flags&32?c.soundMuted:soundMuted());
      if(!voice.allowed||voice.muted)stopVoice();persist();
      if(c.flags&256)changePowerLedDebug(c.powerLedDebug);
    } else if(c.fd==owner&&c.epoch==epoch) {
      if(!strcmp(c.op,"heartbeat")){
        controlLease.heartbeat(ms);
        DeskClock::wall().sync(c.wall,esp_timer_get_time()/1000);
        connectionTimingMark(ConnectionStage::ControlReady);
        if(c.ready&&(transportMode()!=TransportMode::BLE||(bleAudioReady()&&blePerformanceReady())))connectionTimingMark(ConnectionStage::AudioReady);
        if(transportMode()==TransportMode::BLE){voice.setPeer(c.ready&&bleAuthenticated&&bleAudioReady(),ms);}
        else if(c.port>=1024&&c.port<=65535){outputPort=c.port;voice.setPeer(c.ready,ms);}
        if(dualKeys!=(c.keyProtocol==2)){
          dualKeys=c.keyProtocol==2;keyEdges.clear();walkieKeys.update(false,false,false);
          voice.held=voice.armed=false;lastHeld=lastHeldB=false;bleSnapshotDirty=true;
        }else keyEdges.acknowledge(c.ack);
        const bool gestures=GestureProtocol&&c.gestureProtocol==1;
        if(gesturesNegotiated!=gestures){gestureEvents.clear();gesturesNegotiated=gestures;bleSnapshotDirty=true;}
        const bool taps=TapProtocol&&gestures&&c.tapProtocol==1;
        if(tapsNegotiated!=taps){gestureEvents.clear();tapsNegotiated=taps;bleSnapshotDirty=true;Serial.printf("[gesture-mode] tap=%d\n",taps);}
        if(gesturesNegotiated)gestureEvents.acknowledge(c.gestureAck);
      } else if(!strcmp(c.op,"sleep_ack")){
        deepSleepAcknowledge(c.ack);
      } else if(!strcmp(c.op,"battery_cal_arm")){
        powerCalibrationArm();bleSnapshotDirty=true;
      } else if(!strcmp(c.op,"battery_cal_cancel")){
        powerCalibrationCancel();bleSnapshotDirty=true;
      } else if(!strcmp(c.op,"transport_switch")){
        bleSnapshotDirty=true;
        const char* error;
        if(powerCalibrationOwnsUI())error="busy";
        else if(strcmp(c.target,"wifi")&&strcmp(c.target,"ble"))error="invalid_target";
        else error=requestTransportSwitch(!strcmp(c.target,"ble")?TransportMode::BLE:TransportMode::WiFi,"mac",c.requestId);
        snprintf(switchError,sizeof(switchError),"%s",error?error:"");snprintf(rejectedRequest,sizeof(rejectedRequest),"%s",error?c.requestId:"");
      } else if(!strcmp(c.op,"transport_commit")){
        bleSnapshotDirty=true;
        if(!transportCommit(c.requestId)){strcpy(switchError,"commit_rejected");strcpy(rejectedRequest,c.requestId);}
        else{switchError[0]=rejectedRequest[0]=0;}
      } else if(!strcmp(c.op,"start")) {
        // An explicit start from the Mac is also a wake action. A sleeping
        // companion must not silently ignore the user's meeting controls.
        if(voice.allowed&&!voice.muted&&!voice.busy&&voice.peer){
          uiWakeForVoice();voice.sleeping=false;
          soundCancel();audioTick(true);voice.captureReady=audioReady()&&(transportMode()!=TransportMode::BLE||blePerformanceReady());
          voice.requestManual(M5.BtnA.isPressed(),ms);
        }
      }
      else if(!strcmp(c.op,"stop"))stopVoice();
      else if(!strcmp(c.op,"sound_preview"))soundRequest(SoundCue::Preview);
      else if(!strcmp(c.op,"calibrate_inverted")||!strcmp(c.op,"calibrate_upright")||!strcmp(c.op,"calibrate_faceup")){
        bleSnapshotDirty=true;
        auto a=imuSample().accel;
        bool calibrated=false;
        if(imuHealthy(ms)){
          if(!strcmp(c.op,"calibrate_inverted"))calibrated=pose.calibrateInverted(a.x,a.y,a.z);
          else if(!strcmp(c.op,"calibrate_upright"))calibrated=pose.calibrateUpright(a.x,a.y,a.z);
          else calibrated=pose.calibrateFaceUp(a.x,a.y,a.z);
        }
        if(calibrated){
          poseVoice.calibrated(voice,pose.stable);persist();
        }
        calibrationSeq++;strcpy(calibrationOp,c.op);calibrationOK=calibrated;
        Serial.printf("[pose] %s %s a %.2f %.2f %.2f upright %d faceup %d\n",c.op,calibrated?"ok":"rejected",a.x,a.y,a.z,pose.uprightSign,pose.faceUpSign);
      }
    }
  }
  if(transportMode()==TransportMode::BLE?(!bleConnected()||!bleAuthenticated):WiFi.status()!=WL_CONNECTED){voice.setPeer(false,ms);controlLease.reset();}
  voice.busy=busy||maintenanceBusy||transportBusy()||deepSleepPending();
  voice.tick(ms,imuHealthy(millis()));
  // Prepare capture before reconciling the confirmed inverted pose. Temporary
  // wake/link/microphone delays leave that pose eligible; explicit stops latch.
  if(powerCalibrationOwnsUI()){voice.busy=true;stopVoice();}
  // Reserve audio as soon as an inverted gesture is forming, before pose
  // confirmation. A manual start cancels effects above before starting capture.
  voicePreparing=imuHealthy(ms)&&poseVoice.prepareCapture(voice,pose.candidate,uiLandscapeActive());
  const bool voiceReserved=voice.streaming||voice.pendingGesture||voice.pendingManual||voicePreparing;
  soundTick(millis(),voiceReserved||voice.busy||devicePairWindow());
  captureRequested=voice.captureWanted(voicePreparing,uiAmbientCaptureWanted(ms));
  audioTick(captureRequested&&!soundPlaying(),voiceReserved);
  voice.captureReady=audioReady()&&(transportMode()!=TransportMode::BLE||blePerformanceReady());
  poseVoice.update(voice,pose.stable,uiButtonAForVoice(),uiLandscapeActive(),imuHealthy(millis())&&pose.candidate==pose.stable);
  // A pause and recovery can both occur in this tick. Reset the physical key
  // context even when the final streaming flag matches the previous tick.
  if(voice.streamGeneration!=lastVoiceGeneration)walkieKeys.update(false,false,false);
  if(dualKeys){
    walkieKeys.update(deviceWalkieKeysActive(),M5.BtnA.isPressed(),M5.BtnB.isPressed(),uiButtonAForVoice());
    voice.held=walkieKeys.heldA;
  }else voice.button(uiButtonAForVoice() && !(displayOrientation.rotation&1));
  voice.tick(ms,imuHealthy(millis()));
  static DevicePose loggedPose=DevicePose::Other;
  if(pose.stable!=loggedPose){loggedPose=pose.stable;Serial.printf("[pose] %s confirmed %ums live %d block %s\n",poseName(loggedPose),unsigned(ms-pose.since),voice.streaming,voiceBlock());}
  static unsigned bleBlock=0;static uint8_t blePacket[196];static int imaIndex=32;
  if(voice.streaming!=lastStreaming||voice.streamGeneration!=lastVoiceGeneration){
    bleBlock=0;keyEdges.clear();gestureEvents.clear();
    if(!voice.streaming)walkieKeys.update(false,false,false);
    Serial.printf("[voice] %s pose %s manual %d ready %d reason %s\n",voice.streaming?"start":"stop",poseName(pose.stable),voice.manual,voice.captureReady,voiceBlock());
    if(voice.streaming){esp_fill_random(nonce,sizeof(nonce));seq=clockSample=0;}
  }
  if(!deviceWalkieKeysActive())walkieKeys.update(false,false,false);
  if(voice.held!=lastHeld){edge(voice.held);lastHeld=voice.held;}
  if(walkieKeys.heldB!=lastHeldB){edge(walkieKeys.heldB,'b');lastHeldB=walkieKeys.heldB;}
  lastStreaming=voice.streaming;
  lastVoiceGeneration=voice.streamGeneration;
  if(!deviceWalkieKeysActive()||!deviceControlConnected(ms)||M5.BtnA.isPressed()||M5.BtnB.isPressed())gestureEvents.clear();
  gestureEvents.expire(ms);
  static int16_t pcm[480];
  // A slow network must not keep an independently refilled capture queue
  // nonempty forever and starve buttons, control leases, or OTA cancellation.
  for(unsigned drained=0;drained<4&&audioTake(pcm);++drained) {
    if(!voiceReserved&&!voice.streaming)uiAmbientSample(millis(),audioRms());
    if(!voice.streaming)continue;
    const unsigned count=transportMode()==TransportMode::BLE?160:480;
    static uint8_t packet[988];memcpy(packet,count==160?"TCB2":"TCM1",4);memcpy(packet+4,nonce,16);
    const uint32_t nseq=htonl(seq++),nclock=htonl(clockSample);clockSample+=count;
    memcpy(packet+20,&nseq,4);memcpy(packet+24,&nclock,4);
    for(unsigned i=0;i<count;i++){int32_t s=lroundf(pcm[i]*gain);s=std::max(-32768,std::min(32767,int(s)));pcm[i]=s;packet[28+i*2]=s&255;packet[29+i*2]=(s>>8)&255;}
    if(count==160){
      if(!bleBlock){memcpy(blePacket,"TCB3",4);memcpy(blePacket+4,packet+4,24);}
      ThinCubeIMA::encode160(pcm,blePacket+28+bleBlock*84,imaIndex);
      if(++bleBlock==2){if(bleSendAudio(blePacket,sizeof(blePacket)))connectionTimingMark(ConnectionStage::FirstAudioQueued);bleBlock=0;}
    }
    else{udp.beginPacket(outputIP,outputPort);udp.write(packet,sizeof(packet));if(udp.endPacket())connectionTimingMark(ConnectionStage::FirstAudioQueued);}
  }
  static uint32_t lastPublish=0;
  static uint32_t lastTapPublish=0;
  if(ms-lastTapPublish>=100||commandChanged){
    char b[sizeof(tapPublished)];
    if(imuTapFormatJSON(b,sizeof(b))){xSemaphoreTake(publication,portMAX_DELAY);strcpy(tapPublished,b);xSemaphoreGive(publication);}
    lastTapPublish=ms;
  }
  static SwitchPhase lastTransportPhase=SwitchPhase::Stable;
  if(lastTransportPhase!=transportRecord().phase){lastTransportPhase=transportRecord().phase;bleSnapshotDirty=true;}
  if(ms-lastPublish>=(powerSaveReduced()?IdleWorkProfile::IdlePublishMs:40u)||commandChanged||(bleAuthenticated&&bleSnapshotDirty)){publish();lastPublish=ms;}
  static uint32_t lastBleStatus=0;
  if(bleAuthenticated){
    unsigned flags=unsigned(voice.allowed)|(unsigned(voice.muted)<<1)|(unsigned(voice.localSound)<<2)|
      (unsigned(voice.streaming)<<3)|(unsigned(voice.manual)<<4)|(unsigned(voice.held)<<5)|
      (unsigned(voice.captureReady)<<6)|(unsigned(voice.inverted)<<7);
    const auto pending=keyEdges.front();
    const uint32_t currentEdge=pending?pending->seq:0;
    const auto gesture=gestureEvents.front(ms);const uint32_t currentGesture=gesture?gesture->seq:0;
    static unsigned lastFlags=~0u;static uint32_t lastEdge=~0u,lastGesture=~0u;
    if(ms-lastBleStatus>=200||flags!=lastFlags||currentEdge!=lastEdge||currentGesture!=lastGesture){
    char cookie[33];for(int i=0;i<16;i++)snprintf(cookie+i*2,3,"%02x",nonce[i]);
    static char live[1280];char edgeJSON[96],gestureJSON[112],powerField[656]={};
    static uint32_t lastPowerSent=0,lastPowerEpoch=0;
    if(lastPowerSent!=powerSampleAt()||lastPowerEpoch!=epoch){
      char powerJSON[640];
      if(powerFormatJSON(powerJSON,sizeof(powerJSON),ms)){
        snprintf(powerField,sizeof(powerField),",\"power\":%s",powerJSON);
        lastPowerSent=powerSampleAt();lastPowerEpoch=epoch;
      }
    }
    if(pending){
      if(dualKeys)snprintf(edgeJSON,sizeof(edgeJSON),"{\"seq\":%u,\"down\":%s,\"key\":\"%c\"}",unsigned(pending->seq),pending->down?"true":"false",pending->key);
      else snprintf(edgeJSON,sizeof(edgeJSON),"{\"seq\":%u,\"down\":%s}",unsigned(pending->seq),pending->down?"true":"false");
    }
    else strcpy(edgeJSON,"null");
    if(gesture)snprintf(gestureJSON,sizeof(gestureJSON),"{\"seq\":%u,\"type\":\"%s\",\"ageMs\":%u}",unsigned(gesture->seq),"double_tap",unsigned(ms-gesture->at));else strcpy(gestureJSON,"null");
    snprintf(live,sizeof(live),"{\"s\":[%u,%u,\"%s\",%.4f,\"%s\",\"%s\",%u],\"edge\":%s,\"keyMode\":%u,\"heldB\":%s,\"gestureMode\":%u,\"tapMode\":%u,\"gesture\":%s,\"sleep\":{\"id\":%u,\"phase\":\"%s\"}%s}",unsigned(epoch),flags,cookie,audioLevel(),poseName(pose.stable),voiceBlock(),unsigned(bleAudioDropped()),edgeJSON,dualKeys?2u:1u,walkieKeys.heldB?"true":"false",gesturesNegotiated?1u:0u,tapsNegotiated?1u:0u,gestureJSON,unsigned(deepSleepSequence()),deepSleepPending()?"preparing":"awake",powerField);
    bleSendStatus(live);lastBleStatus=ms;lastFlags=flags;lastEdge=currentEdge;lastGesture=currentGesture;
    }
  }
  static uint32_t lastBleSnapshot=0;
  if(bleAuthenticated&&(bleSnapshotDirty||(!voice.streaming&&ms-lastBleSnapshot>=5000))){bleSendSnapshot(published);connectionTimingMark(ConnectionStage::SnapshotQueued);lastBleSnapshot=ms;bleSnapshotDirty=false;}
  if(!voice.streaming&&transportMode()==TransportMode::BLE)bleClearAudio();
}
bool deviceSaveForSleep(){return persist();}
void deviceSleepChanged(){bleSnapshotDirty=true;publish();if(bleAuthenticated)bleSendSnapshot(published);}
