#include "imu_service.h"
#include "ui.h"
#include "diagnostics.h"
#include <esp_timer.h>
#include "connection_setup.h"
#include "power_save.h"
#include "deep_sleep.h"
#include "theme.h"
#include "pet.h"
#include "companion.h"
#include "firefly.h"
#include "motion.h"
#include "wifi_prov.h"
#include "ota.h"
#include "ota_confirmation_buttons.h"
#include "ota_boot_notice_buttons.h"
#include "ota_complete_badge.h"

extern const char* firmwareVersion();
#include "maintenance.h"
#include "device.h"
#include "display_motion.h"
#include "landscape_games.h"
#include "deck_preview.h"
#include "game_pet.h"
#include "desk_clock_render.h"
#include <esp_timer.h>
#include "audio_input.h"
#include "sound_effects.h"
#include "ui_timing.h"
#include "idle_power.h"
#include "face_down_rest.h"
#include "awake_power.h"
#include "clock_power.h"
#include "power_status.h"
#include "button_gestures.h"
#include "transport.h"
#include "connection_hint.h"
#include "ble_link.h"
#include "ui_status.h"
#include "clawd_stories.h"
#include "clawd_words_render.h"
#include "clawd_words_font.h"
#include "clawd_sound_meter.h"
#include <WiFi.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <stdarg.h>
#include <string.h>
#include <algorithm>

namespace {
void goWake(const char* why,bool natural=false);
bool bootNoticeActive(){return otaBootNotice()!=OtaBootNotice::None;}
LGFX_Sprite canvas(&M5.Display);
LGFX_Sprite rotatedCanvas(&M5.Display);
RotationTransition rotation;
uint8_t displayRotation = 0;
void* canvasMemory=nullptr;
void* rotationMemory=nullptr;
LandscapeGames games;
DeskClock::Motion clockPet;
ClockPower::DirtyFrame clockFrame;
bool savingClock=false;
Exploration& exploration=games.exploration;
StarCatch& catchStars=games.catchStars;
LandscapeButton gameButton;
LandscapePressOwner gameAOwner,gameBOwner;
uint32_t gamePreferencesAt=0,gamePreferencesRetryAt=0;
bool landscapeVisible=false;
IdlePowerPolicy idlePower;
FaceDownRestPolicy faceDownRest;
IdleDimPolicy idleDim;
SleepFrameGate sleepFrames;
bool standby=false,screenOff=false,codecOff=false;
bool presented=false;
bool wakeAConsumed=false;
bool wakeBConsumed=false;
ClawdStory::Policy stories;
ClawdStory::Surprises surprises;
Companion::Events companion;
DeckPreview::Slide deckSlide;
DeckPreview::Tilt deckTilt;
GamePet::State gamePet;
uint32_t storySeed=0;
ClawdStory::Id storyDemoRequest=ClawdStory::Id::None;
Diagnostics::Timeout statusTimeout;
uint32_t storyDemoRequestedAt=0,storyQuietAt=0,storyPokeAt=0,storyPortraitAt=0;
bool storyButton=false,storyMotion=false,storyStrongMotion=false,storyPoked=false,storyPortrait=false;
uint32_t codecAttemptAt=0;
ButtonGestures gestures;
char transportHint[48]={};
uint32_t transportHintUntil=0;
bool s_debug=false;
void toggleDebug(uint32_t now){
  s_debug=!s_debug;
  statusTimeout.last=now;
  storyDemoRequest=ClawdStory::Id::None;
  if(stories.isDemo())stories.cancel(esp_random());
}
ClawdWords::Policy words;
ClawdWords::Font wordsFont;
ClawdPlay::Player play;
ClawdSound::Meter soundMeter;
bool playRequested=false;
ClawdWords::Event pendingWords=ClawdWords::Event::None;
uint32_t pendingWordsAt=0;
bool wordsGamePlayed=false,wordsCaught=false;
ClawdWords::Gate wordsGate(uint32_t ms);
ClawdSound::Gate soundMeterGate(uint32_t ms);
void requestWords(ClawdWords::Event event,uint32_t ms){
  static const unsigned priority[]={0,6,2,3,1,4,5};
  if(ClawdWords::valid(event)&&(!ClawdWords::valid(pendingWords)||
     petStateElapsed(ms,pendingWordsAt)>750||priority[unsigned(event)]>=priority[unsigned(pendingWords)])){
    pendingWords=event;pendingWordsAt=ms;
  }
}
uint32_t rotationFrames = 0;
struct FrameTiming {
  uint32_t count=0,totalUs=0,maxUs=0,rotatingCount=0,rotatingMaxUs=0,skipped=0;
} frameTiming;
struct FrameTimer {
  uint32_t started=micros();
  bool rotating=rotation.active;
  ~FrameTimer(){
    const uint32_t elapsed=micros()-started;
    frameTiming.count++;frameTiming.totalUs+=elapsed;
    frameTiming.maxUs=std::max(frameTiming.maxUs,elapsed);
    if(rotating){frameTiming.rotatingCount++;frameTiming.rotatingMaxUs=std::max(frameTiming.rotatingMaxUs,elapsed);}
  }
};

int W = 135, H = 240;
constexpr int PAD = 4;
constexpr size_t FrameBytes=135*240*2+2;

uint8_t canvasRotation(uint32_t ms){
  const bool halfway=!rotation.active||uint32_t(ms-rotation.started)>=rotation.duration/2;
  return halfway?rotation.target:displayRotation;
}
void prepareCanvas(uint32_t ms){
  // Reflow halfway through the turn while the image is small. Both buffers
  // reuse their original internal RAM allocations, including odd rotations.
  const bool landscape=canvasRotation(ms)&1;
  const int width=landscape?240:135,height=landscape?135:240;
  if(W!=width){
    W=width;H=height;canvas.setBuffer(canvasMemory,W,H,16);
    canvas.setPivot((W-1)*.5f,(H-1)*.5f);
    Serial.printf("[layout] %s %dx%d\n",landscape?"landscape":"portrait",W,H);
  }
}

void present(uint32_t ms,bool clockPage=false){
  const bool wasActive=rotation.active;
  const bool partial=clockPage&&savingClock&&!wasActive&&displayRotation==3&&
    rotation.target==3&&W==240&&H==135&&rotationMemory&&canvasMemory;
  if(!partial)clockFrame.valid=false;
  const uint8_t previousRotation=displayRotation;
  const float angle=rotation.step(ms);
  if(rotation.active && rotatedCanvas.getBuffer()){
    rotatedCanvas.fillSprite(C::screen);
    const float relative=angle-displayRotation*90;
    const int outW=rotatedCanvas.width(),outH=rotatedCanvas.height();
    const float zoom=RotationTransition::fit(relative,W,H,outW,outH);
    canvas.pushRotateZoom(&rotatedCanvas,(outW-1)*.5f,(outH-1)*.5f,relative,zoom,zoom);
    rotatedCanvas.pushSprite(0,0);
    rotationFrames++;
  } else {
    if(displayRotation!=rotation.target){
      displayRotation=rotation.target;
      M5.Display.setRotation(displayRotation);
      if(rotationMemory)rotatedCanvas.setBuffer(rotationMemory,W,H,16);
    }
    if(partial){
      clockFrame.push(static_cast<const uint16_t*>(canvasMemory),static_cast<uint16_t*>(rotationMemory),
        [](int x,int y,int w,int h){
          M5.Display.setClipRect(x,y,w,h);
          canvas.pushSprite(0,0);
          M5.Display.clearClipRect();
        });
    }else canvas.pushSprite(0,0);
  }
  presented=true;
  if(wasActive && !rotation.active){
    if((previousRotation&1)&&rotation.target==0&&!s_debug){
      storyPortrait=true;storyPortraitAt=ms;
      if(wordsGamePlayed)requestWords(wordsCaught?ClawdWords::Event::Catch:ClawdWords::Event::Game,ms);
      wordsGamePlayed=wordsCaught=false;
    }
    Serial.printf("[rotation] done target %d elapsed %ums frames %u\n",rotation.target,unsigned(millis()-rotation.started),unsigned(rotationFrames));
  }
}

/* 逐字符字宽表：设备上 textWidth() 不可信，开机把 95 个可打印字符各画一次、
   扫像素量真实宽度，之后所有摆放/截断/右对齐都按这张表算。 */
uint8_t s_w[95];
float   s_wscale = 1.0f;   /* 整体比例校正：字宽表按墨迹量，比真实步进之和偏大 */
int s_glyphH = 13;

char echo[32] = "ready";
uint32_t lastBlink = 0;

// UI only consumes the shared filtered estimate; I2C sampling lives in powerTick.
bool s_chgShown = false;
bool s_approximate = false;
#ifdef THINCUBE_EXPERIMENTAL_CHARGE_LIMIT
bool s_chargeHeld = false;
#endif
int s_lvlShown = -1;

void setFontNow(){
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextSize(1);
  canvas.setTextWrap(false,false);
  canvas.setTextDatum(textdatum_t::top_left);
}
/* 字符串真实宽度：字宽表之和 × 比例校正 */
int strW(const char* s){
  int w = 0;
  for (const char* p = s; *p; ++p){
    const int c = (unsigned char)*p - 32;
    w += (c >= 0 && c < 95) ? s_w[c] : s_w['?' - 32];
  }
  return (int)(w * s_wscale + 0.5f);
}

const char* stateName(PetState st){
  switch (st){
    case PET_CURIOUS: return "curious";
    case PET_EXCITED: return "excited";
    case PET_UPSET:   return "upset";
    case PET_CHARGING:return "charging";
    case PET_WAKE:   return "awake";
    case PET_DIZZY:   return "dizzy";
    case PET_SLEEP:   return "sleep";
    default:          return "idle";
  }
}
const char* thought(){
  switch (petState()){
    case PET_CURIOUS: return "investigate";
    case PET_EXCITED: return "challenge on";
    case PET_UPSET:   return "hey, focus";
    case PET_CHARGING:return "energy sync";
    case PET_DIZZY:   return "recalibrating";
    case PET_SLEEP:   return "standby";
    case PET_WAKE:    return "ready to explore";
    default:          return "what's next?";
  }
}

void put(const char* s, int x, int y, uint16_t col){
  setFontNow();
  canvas.setTextColor(col);
  canvas.drawString(s, x, y);
}
/* 超宽就按真实字宽从尾部砍，砍到放得下再加 .. */
void putClip(const char* s, int x, int y, uint16_t col){
  const int maxW = (W - PAD) - x;
  if (strW(s) <= maxW){ put(s, x, y, col); return; }
  char buf[32];
  snprintf(buf, sizeof(buf), "%s", s);
  int n = (int)strlen(buf);
  while (n > 1 && strW(buf) > maxW - strW("..")) buf[--n] = 0;
  snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), "..");
  put(buf, x, y, col);
}
void rule(int y){ canvas.fillRect(PAD, y, W - PAD * 2, 1, C::dim2); }
/* 10 段分段条：宽度自适应，右对齐到 W-PAD */
void segBar(int x, int y, int segs, uint16_t on){
  const int avail = (W - PAD) - x;
  const int gap = 2;
  int segW = (avail - 9 * gap) / 10;
  if (segW < 2) segW = 2;
  for (int i = 0; i < 10; i++) canvas.fillRect(x + i * (segW + gap), y, segW, 5, i < segs ? on : C::dim2);
}
int  rowPitch(){ int p = s_glyphH + 2; if (p < 12) p = 12; if (p > 18) p = 18; return p; }
// Center with the same font metrics used by drawString. The calibrated strW
// estimate varies with the characters and shifts longer labels to the right.
void putCenter(const char* s, int y, uint16_t col, const lgfx::IFont* font=nullptr){
  setFontNow();
  if(font)canvas.setFont(font);
  canvas.setTextDatum(textdatum_t::top_center);
  canvas.setTextColor(col);
  canvas.drawString(s,W/2,y);
  setFontNow();
}

constexpr int BATTERY_W = 46;  // 34px 电池主体 + 电极 + 充电闪电
constexpr int BATTERY_H = 14;
void drawBattery(int x, int y){
  constexpr int bodyW = 34, inset = 2, innerW = bodyW - inset * 2;
  const bool known = s_lvlShown >= 0;
  const int level = std::max(0, std::min(100, s_lvlShown));
  const int fillW = known ? (innerW * level + 99) / 100 : 0;
  const bool low=powerBatteryLow(millis());
  const uint16_t color=low?C::err:C::ok;
  canvas.drawRoundRect(x, y, bodyW, BATTERY_H, 2, low?C::err:C::ink);
  canvas.fillRect(x + bodyW + 1, y + 4, 2, 6, C::ink);
  if(fillW)canvas.fillRect(x + inset, y + inset, fillW, BATTERY_H - inset * 2, color);

  // Font0 的 6×8 固定字格可容纳 ~100%。
  char label[6];
  if(low)snprintf(label,sizeof(label),"LOW");
  else if(known)snprintf(label, sizeof(label), "%s%d%%", s_approximate?"~":"",level);
  else snprintf(label, sizeof(label), "--%%");
  const int tx = x + (bodyW - int(strlen(label)) * 6) / 2;
  const int ty = y + (BATTERY_H - 8) / 2;
  canvas.setFont(&fonts::Font0);
  canvas.setTextSize(1);
  canvas.setTextWrap(false, false);
  canvas.setTextDatum(textdatum_t::top_left);
  canvas.setTextColor(C::ink);
  canvas.drawString(label, tx, ty);
  if(fillW){
    // 绿色区域用深色字，空白区域用亮色字，跨过填充边界仍清晰。
    canvas.setClipRect(x + inset, y + inset, fillW, BATTERY_H - inset * 2);
    canvas.setTextColor(C::screen);
    canvas.drawString(label, tx, ty);
    canvas.clearClipRect();
  }
  setFontNow();
#ifdef THINCUBE_EXPERIMENTAL_CHARGE_LIMIT
  if(s_chargeHeld){
    const int bx = x + 40, by = y + 3;
    canvas.fillRect(bx, by, 2, 9, C::ink);
    canvas.fillRect(bx + 4, by, 2, 9, C::ink);
    return;
  }
#endif
  if(s_chgShown){
    const int bx = x + 40, by = y + 3;
    canvas.fillTriangle(bx + 3, by, bx, by + 5, bx + 3, by + 5, C::ok);
    canvas.fillTriangle(bx + 2, by + 4, bx + 5, by + 4, bx + 2, by + 9, C::ok);
  }
}
void pixelText(const char* s,int x,int y,uint16_t color,int size=1){
  canvas.setFont(&fonts::Font0);canvas.setTextSize(size);canvas.setTextWrap(false,false);
  canvas.setTextDatum(textdatum_t::top_left);canvas.setTextColor(color);canvas.drawString(s,x,y);
}
void drawStatusIcons(int x,int y,uint32_t ms){
  const bool bluetooth=transportMode()==TransportMode::BLE;
  const bool linked=bluetooth?bleConnected():otaConnected();
  const bool joining=bluetooth?bleConnecting():WiFi.status()==WL_IDLE_STATUS;
  // Keep the persistent indicators at the right edge: voice, Mac, transport.
  UIStatus::drawIcon(canvas,bluetooth?UIStatus::Icon::Bluetooth:UIStatus::Icon::WiFi,x+2*UIStatus::SlotPitch,y,
                    linked?C::ok:joining?C::ink:C::offline,!linked&&!joining);
  const bool mac=deviceControlConnected(ms);
  UIStatus::drawIcon(canvas,UIStatus::Icon::Mac,x+UIStatus::SlotPitch,y,mac?C::ok:C::offline,!mac);
  const auto voice=UIStatus::voiceIcon(deviceVoiceStatus(ms));
  const int vx=x;
  if(voice==UIStatus::VoiceIcon::Wave)UIStatus::drawIcon(canvas,UIStatus::Icon::Wave,vx,y,C::ok);
  else if(voice==UIStatus::VoiceIcon::Muted)UIStatus::drawIcon(canvas,UIStatus::Icon::Muted,vx,y,C::err);
  else if(voice==UIStatus::VoiceIcon::Warning)UIStatus::drawIcon(canvas,UIStatus::Icon::Warning,vx,y,C::warn);
}
const char* connectionCaption(uint32_t ms){
  const auto state=deviceVoiceStatus(ms);
  if(state.muted)return "mic muted";
  if(state.streaming)return deviceHeld()?"key held":"voice on";
  if(!state.connected)return "waiting for Mac";
  if(!state.allowed)return "voice off";
  if(state.sleeping)return "sleep";
  if(!state.calibrated)return "calibration needed";
  if(!state.audioReady)return "audio not ready";
  if(!state.captureReady&&state.captureDemand)return "mic not ready";
  return !strcmp(deviceVoiceBlock(),"rearm")?"flip again to talk":"Mac online";
}
}

void uiBegin(){
  {
    Preferences prefs;uint8_t bytes[4]{};size_t size=0;
    if(prefs.begin("tcgames",true)){
      if(prefs.getBytesLength("modes")==sizeof(bytes))size=prefs.getBytes("modes",bytes,sizeof(bytes));
      prefs.end();
    }
    games.loadPreferences(bytes,size);
    Serial.printf("[games] memories left %s right %s\n",LandscapeGames::name(games.left),LandscapeGames::name(games.right));
  }
  soundMeter.reset();
  play={};playRequested=false;
  wordsFont.begin(fonts::Font2.widthtbl,reinterpret_cast<const uint8_t* const*>(fonts::Font2.chartbl));
  words.begin();
  idlePower.activity(millis());
  stories.begin(millis(),esp_random());storyQuietAt=millis();
  Serial.printf("[idle] unified screen %us deep-sleep %us power-off %us battery-only\n",
    unsigned(IdlePowerPolicy::SleepMs/1000),unsigned(IdlePowerPolicy::DeepSleepMs/1000),
    unsigned(IdlePowerPolicy::OffMs/1000));
  canvas.setPsram(false);        /* 内部 RAM：PSRAM 上整屏 DMA 推屏会有缓存一致性抖动 */
  canvas.setColorDepth(16);
  canvasMemory=heap_caps_malloc(FrameBytes,MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA);
  if(canvasMemory)canvas.setBuffer(canvasMemory,W,H,16);
  canvas.setPivot((W-1)*.5f,(H-1)*.5f);
  rotatedCanvas.setPsram(false);
  rotatedCanvas.setColorDepth(16);
  rotationMemory=heap_caps_malloc(FrameBytes,MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA);
  if(rotationMemory)rotatedCanvas.setBuffer(rotationMemory,W,H,16);
  Serial.printf("[rotation] buffer %s (%d bytes)\n",rotatedCanvas.getBuffer()?"ready":"unavailable; direct rotation",W*H*2);
  canvas.fillSprite(C::screen);
  uiCalibrate();
}
bool uiHealthy(){return canvas.getBuffer()!=nullptr;}
bool uiStartupReady(){return uiHealthy()&&M5.Display.width()>0&&M5.Display.height()>0&&presented;}
uint8_t uiActualBrightness(){return M5.Display.getBrightness();}
uint32_t uiIdleAgeMs(uint32_t ms){return idlePower.elapsed(ms);}
uint32_t uiSleepAgeMs(uint32_t ms){return idlePower.sleepAge(ms);}
void uiPowerActivity(){idlePower.activity(millis());}
void uiSetOrientation(uint8_t requested,uint32_t ms){
  if(powerCalibrationOwnsUI()||bootNoticeActive())requested=0;
  const bool critical=bootNoticeActive()||connectionSetupActive()||provActive()||otaActive()||maintenanceActive()||maintenancePending()||devicePairWindow()||transportBusy()||gestures.switchReady||gestures.comboReady||s_debug;
  if(critical){games.cancel();wordsGamePlayed=wordsCaught=false;}
  else if(games.active())return;
  if(critical)requested=requested==2?2:0;
  if(!rotation.request(requested,ms))return;
  idlePower.activity(ms);
  rotationFrames=0;
  Serial.printf("[rotation] begin target %u duration %ums\n",requested,unsigned(rotation.duration));
  if(!rotatedCanvas.getBuffer()||critical)rotation.active=false;
}
bool uiRotationActive(){return rotation.active;}
uint32_t uiFrameIntervalMs(){
  return ClockPower::frameMs(savingClock,clockPet.quiet,
    clockPet.act==DeskClock::Act::Walk&&!clockPet.chasing);
}
bool uiOrientationLocked(){return bootNoticeActive()||games.active();}
void uiReportTiming(){
  Serial.printf("[render] frames %u mean %uus max %uus rotation_frames %u rotation_max %uus skipped %u\n",unsigned(frameTiming.count),unsigned(frameTiming.count?frameTiming.totalUs/frameTiming.count:0),unsigned(frameTiming.maxUs),unsigned(frameTiming.rotatingCount),unsigned(frameTiming.rotatingMaxUs),unsigned(frameTiming.skipped));
  frameTiming=FrameTiming{};
  Serial.printf("[idle] age %us standby %d face_down %d screen_off %d bright %u codec_off %d dimmed %d mic_demand %d\n",unsigned(idlePower.elapsed(millis())/1000),standby,faceDownRest.active,screenOff,unsigned(M5.Display.getBrightness()),codecOff,idleDim.dimmed,deviceCaptureRequested());
  Serial.printf("[story] active %s demo %d awake %us timer %us next %us\n",ClawdStory::name(stories.current()),stories.isDemo(),unsigned(stories.awakeMs()/1000),unsigned(stories.elapsedMs()/1000),unsigned(stories.opportunityAt()/1000));
  Serial.printf("[words] mode %s event %s demo %d revision %u\n",!words.visible()?"hidden":words.talking()?"talk":"thought",ClawdWords::name(words.event()),words.isPreview(),words.revision());
  Serial.printf("[ambient] enabled %d capture %d ready %d level %.3f attention %.3f flinch %.3f samples %u\n",deviceLocalSound(),uiAmbientCaptureWanted(millis()),audioReady(),soundMeter.level(millis()),soundMeter.attention(millis()),soundMeter.flinch(millis()),soundMeter.samples());
}

// Local USB-only idle screenshot, for checking the exact pixels sent to the LCD.
void uiUsbDebug(){
  static char command[769];static unsigned length=0;static bool overflow=false;
  for(unsigned n=0;n<64&&Serial.available();n++){
    const char c=Serial.read();
    if(c=='\r')continue;
    if(c!='\n'){if(length<sizeof(command)-1)command[length++]=c;else overflow=true;continue;}
    if(overflow){length=0;overflow=false;Serial.println("[usb-error] command_too_long");continue;}
    command[length]=0;length=0;
    if(imuDiagnosticCommand(command))continue;
    if(!strcmp(command,"power")){powerReportConfig();powerReport(millis());continue;}
#ifdef THINCUBE_EXPERIMENTAL_CHARGE_LIMIT
    if(!strcmp(command,"power full")){
      Serial.println(powerChargeFull(millis())?"[charge-limit] full for this cable session":"[charge-limit] connect USB power first");
      continue;
    }
    if(!strcmp(command,"power limit")){powerChargeUseLimit();Serial.println("[charge-limit] using limit");continue;}
#endif
    if(!strncmp(command,"words ",6)){
      const uint32_t now=millis();const auto gate=wordsGate(now);
      if(!strcmp(command+6,"stop")){words.stopPreview(now,esp_random());Serial.println("[words] preview stopped");continue;}
      const bool thinking=!strcmp(command+6,"think");
      const auto event=thinking||!strcmp(command+6,"talk")?ClawdWords::Event::Poke:ClawdWords::command(command+6);
      play.playing=false;
      const bool accepted=words.preview(event,!thinking,now,gate);
      Serial.printf("[words] preview %s %s\n",command+6,accepted?"accepted":"unavailable: device busy");continue;
    }
    if(!strcmp(command,"debug")){if(!bootNoticeActive()&&!games.active()&&!provActive()&&!otaActive()&&!maintenanceActive()&&!maintenancePending()&&!devicePairWindow()&&!deviceStreaming()&&!transportBusy()){
      toggleDebug(millis());idlePower.activity(millis());goWake("diagnostics");
    }continue;}
    const auto requested=!strncmp(command,"story ",6)?ClawdStory::demoCommand(command+6):ClawdStory::Id::None;
    if(ClawdStory::valid(requested)){
      if(!bootNoticeActive()&&!games.active()&&!provActive()&&!otaActive()&&!maintenanceActive()&&!maintenancePending()&&!devicePairWindow()&&!deviceStreaming()&&!transportBusy()){
        if(!s_debug)toggleDebug(millis());
        idlePower.activity(millis());goWake("story demo");storyDemoRequest=requested;storyDemoRequestedAt=millis();
        Serial.printf("[story] preview requested %s\n",ClawdStory::name(storyDemoRequest));
      }else Serial.println("[story] preview unavailable: device busy");
      continue;
    }
    if(!strcmp(command,"story stop")){storyDemoRequest=ClawdStory::Id::None;stories.cancel(esp_random());s_debug=false;continue;}
    if(strcmp(command,"screen"))continue;
  if(otaActive()||maintenanceActive()||maintenancePending()||(devicePairWindow()&&!connectionSetupActive()&&!provActive()&&!bootNoticeActive())||transportBusy()||deviceStreaming()||rotation.active||!uiHealthy()){Serial.println("TCFB unavailable: idle stable screen only");continue;}
    // Serial frame export can take longer than the local capture queue. Do not
    // export in a live session; pause only local capture until the next tick.
    audioTick(false);
    Serial.printf("\nTCFB %d %d RGB565LE %d\n",W,H,W*H*2);
    uint8_t row[240*2];
    for(int y=0;y<H;y++){
      for(int x=0;x<W;x++){const uint16_t pixel=canvas.readPixel(x,y);row[x*2]=pixel&255;row[x*2+1]=pixel>>8;}
      Serial.write(row,W*2);
    }
    Serial.println("\nTCFB-END");
  }
}

/* 标定：逐字符画一遍、扫像素量真实宽度；再用 Mg 量字形高 */
void uiCalibrate(){
  constexpr int BOX_W = 40, BOX_H = 22;
  for (int c = 0; c < 95; c++){
    char ch[2] = { (char)(32 + c), 0 };
    canvas.fillRect(0, 0, BOX_W, BOX_H, C::screen);
    setFontNow();
    canvas.setTextColor(C::ink);
    canvas.drawString(ch, 0, 3);

    int maxX = -1;
    for (int y = 0; y < BOX_H; y++)
      for (int x = 0; x < BOX_W; x++)
        if (canvas.readPixel(x, y) != C::screen && x > maxX) maxX = x;

    /* 空格没有墨迹，给一个常规值 */
    s_w[c] = (ch[0] == ' ') ? 5 : (uint8_t)(maxX < 0 ? 5 : maxX + 2);
  }

  /* 字形高：用带升部与降部的 Mg 量 */
  canvas.fillRect(0, 0, BOX_W, BOX_H, C::screen);
  setFontNow();
  canvas.setTextColor(C::ink);
  canvas.drawString("Mg", 0, 3);
  int maxY = 0;
  for (int y = 0; y < BOX_H; y++)
    for (int x = 0; x < BOX_W; x++)
      if (canvas.readPixel(x, y) != C::screen && y > maxY) maxY = y;
  s_glyphH = maxY + 1;
  if (s_glyphH < 8) s_glyphH = 8;

  /* 比例校正：字宽表按「墨迹 + 内边距」量，字符步进里还有侧边距，
     直接用会系统性偏大（状态栏右对齐就会压到左边文字）。用一条代表性
     字符串量真实宽度，与表之和求比值，之后所有宽度都乘它。 */
  const char* ref = "BAT 97% up 00:42";
  int tableSum = 0;
  for (const char* p = ref; *p; ++p) tableSum += s_w[(unsigned char)*p - 32];
  canvas.fillRect(0, 0, W, BOX_H, C::screen);
  setFontNow();
  canvas.setTextColor(C::ink);
  canvas.drawString(ref, 0, 3);
  int refMaxX = -1;
  for (int y = 0; y < BOX_H; y++)
    for (int x = 0; x < W; x++)
      if (canvas.readPixel(x, y) != C::screen && x > refMaxX) refMaxX = x;
  if (tableSum > 0 && refMaxX > 0){
    s_wscale = (float)(refMaxX + 1) / (float)tableSum;
    if (s_wscale < 0.6f) s_wscale = 0.6f;
    if (s_wscale > 1.2f) s_wscale = 1.2f;
  }

  canvas.fillRect(0, 0, W, BOX_H, C::screen);
}

void uiDumpMetrics(){
  Serial.printf("[ui] display %dx%d rot=%d | fontHeight %d textWidth(M) %d\n",
                (int)M5.Display.width(), (int)M5.Display.height(),
                (int)M5.Display.getRotation(), canvas.fontHeight(), canvas.textWidth("M"));
  Serial.printf("[ui] glyphH %d wscale %.3f | strW BAT %d up %d ENERGY %d\n",
                s_glyphH, s_wscale, strW("BAT 97%"), strW("up 00:42"), strW("ENERGY"));
}

void uiLog(const char* fmt, ...){
  char buf[24];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);

  const uint32_t s = millis() / 1000;
  Serial.printf("[%02u:%02u] %s\n", (unsigned)(s / 60), (unsigned)(s % 60), buf);
}

void uiPoke(){ petPoke();soundRequest(SoundCue::Poke);requestWords(ClawdWords::Event::Poke,millis()); }

namespace {
uint32_t s_stateAt = 0;          /* 当前状态进入时刻，用于状态自然回落 */
constexpr uint8_t BRIGHT_ASLEEP = 12;

/* 统一的换状态入口：记录时刻 + 串口留痕（调试用） */
void setPet(PetState st, const char* why){
  if (petState() == st) return;
  petSetState(st);
  s_stateAt = millis();
  if(st==PET_WAKE)soundRequest(SoundCue::Wake);
  else if(st==PET_SLEEP)soundRequest(SoundCue::Sleep);
  else if(st==PET_DIZZY)soundRequest(SoundCue::Dizzy);
  else if(st==PET_CURIOUS&&!strcmp(why,"sound"))soundRequest(SoundCue::Curious);
  Serial.printf("[pet] -> %s (%s)\n", stateName(st), why);
}
void goSleep(const char* why){
  soundMeter.reset();
  if (petState() == PET_SLEEP) return;
  setPet(PET_SLEEP, why);
  M5.Display.setBrightness(BRIGHT_ASLEEP);
  snprintf(echo, sizeof(echo), "sleep");
  uiLog("sleep: %s", why);
}
void goRest(const char* why){
  goSleep(why);
  // Face-down rest and the idle deadline enter the same silent online standby.
  // Stop capture/playback immediately without restarting the activity clock.
  soundCancel();audioTick(false);M5.Speaker.end();codecOff=false;
}
void goWake(const char* why,bool natural){
  faceDownRest.cancel();
  powerSavePerformance();
  standby=false;
  if (petState() != PET_SLEEP) return;
  idlePower.activity(millis());
  M5.Display.setBrightness(deviceBrightness());
  setPet(PET_WAKE, why);
  if(natural)surprises.wake(millis());
  requestWords(ClawdWords::Event::Wake,millis());
  snprintf(echo, sizeof(echo), "wake");
  uiLog("wake: %s", why);
}

/* 配网期间：屏幕交给 PROV 页，小爪只摆姿态，不吃主界面的按键/睡眠逻辑 */
void tickProv(){
  const ProvStage st = provStage();
  petSetState(st == PROV_OK ? PET_EXCITED : st == PROV_FAIL ? PET_UPSET : PET_CURIOUS);
  if (st == PROV_FAIL && M5.BtnA.wasClicked()) provRetry();
}

/* OTA 期间：A 确认 / B 取消，失败后 B 回主界面；不睡不切页 */
void tickOta(){
  static OtaConfirmationButtons buttons;
  const uint32_t generation=otaSessionGeneration();
  const OtaStage st = otaStage();
  const bool stable=generation==otaSessionGeneration();
  petSetState(st == OTA_DONE ? PET_EXCITED : st == OTA_FAIL ? PET_UPSET : PET_IDLE);
  if (st == OTA_CONFIRM){
    const auto action=buttons.update(generation,stable,M5.BtnA.isPressed(),M5.BtnB.isPressed(),
      M5.BtnA.wasClicked(),M5.BtnB.wasClicked());
    if(action==OtaConfirmationButtons::Action::Cancel)otaCancel();
    else if(action==OtaConfirmationButtons::Action::Confirm)otaConfirm(generation);
  } else {
    buttons.reset();
    if (st == OTA_READY || st == OTA_RECV){
      if (M5.BtnB.wasClicked()) otaCancel();
    } else if (st == OTA_FAIL){
      if (M5.BtnB.wasClicked()) otaDismiss();
    }
  }
}
}

bool uiButtonAForVoice(){return !(deviceDisplayRotation()&1)&&!(gameAOwner.tracking&&(gameAOwner.owner&1))&&!bootNoticeActive()&&!maintenanceActive()&&!maintenancePending()&&M5.BtnA.isPressed()&&!wakeAConsumed&&!gestures.suppressA&&!games.active()&&!gameButton.blocked;}
bool uiLandscapeActive(){return games.active();}

void uiWakeForVoice(){ if(bootNoticeActive())return;faceDownRest.overrideWake();idlePower.activity(millis());goWake("Mac voice start"); }

void uiTick(uint32_t ms){
  if(deviceStreaming())s_debug=false;
  s_lvlShown = powerDisplayLevel(ms,s_approximate);
  s_chgShown = powerCharging();
#ifdef THINCUBE_EXPERIMENTAL_CHARGE_LIMIT
  s_chargeHeld = powerChargeHeld(ms);
#endif
  // Keep sensor acquisition and diagnostics alive while setup/OTA own the UI.
  const MotionEv ev = motionPoll(ms);
  const uint8_t gameRotation=deviceDisplayRotation();
  const bool gameKeysAllowed=petState()!=PET_SLEEP&&!uiRotationActive()&&!bootNoticeActive()&&!powerCalibrationOwnsUI()&&
    !connectionSetupActive()&&!provActive()&&!otaActive()&&!maintenanceActive()&&!maintenancePending()&&!devicePairWindow()&&!transportBusy()&&!s_debug;
  const auto ownedA=gameAOwner.update(M5.BtnA.isPressed(),M5.BtnA.wasClicked(),gameRotation,gameKeysAllowed&&!wakeAConsumed);
  const auto ownedB=gameBOwner.update(M5.BtnB.isPressed(),M5.BtnB.wasClicked(),gameRotation,gameKeysAllowed&&!wakeBConsumed);
  // A new admitted maintenance operation can replace an acknowledged healthy
  // boot result. Checking itself always owns input and display until IDF VALID.
  if(otaBootNotice()==OtaBootNotice::Complete&&(otaActive()||maintenanceActive()||maintenancePending()||transportBusy()))otaBootDismiss();
  static OtaBootNoticeButtons bootButtons;
  if(bootNoticeActive()){
    faceDownRest.cancel();games.cancel();s_debug=false;standby=false;screenOff=false;
    deepSleepCancel();idlePower.activity(ms);
    storyButton=storyMotion=storyStrongMotion=storyPoked=storyPortrait=false;
    storyDemoRequest=ClawdStory::Id::None;
    gestures.update(ms,M5.BtnA.isPressed(),M5.BtnB.isPressed(),false,false,false);
    gameButton.update(ms,M5.BtnA.isPressed(),false,false,false,true);
    wakeAConsumed=true;
    if(bootButtons.update(otaBootNotice()==OtaBootNotice::Complete,
        M5.BtnA.isPressed(),M5.BtnB.isPressed(),M5.BtnA.wasClicked(),M5.BtnB.wasClicked())){
      otaBootDismiss();idlePower.activity(ms);
      Serial.println("[ota-ui] completion acknowledged");
    }
    return;
  }
  bootButtons.reset();
  if(powerCalibrationOwnsUI()){
    faceDownRest.cancel();games.cancel();s_debug=false;standby=false;
    if(powerCalibrationRunning()&&(motionActivityDetected()||M5.BtnA.isPressed()||M5.BtnB.isPressed()))powerCalibrationCancel(7);
    if(petState()!=PET_IDLE)setPet(PET_IDLE,"battery calibration");
    return;
  }
  if(!M5.BtnA.isPressed()&&!M5.BtnA.wasClicked())wakeAConsumed=false;
  if(!M5.BtnB.isPressed()&&!M5.BtnB.wasClicked())wakeBConsumed=false;
  if(petState()==PET_SLEEP&&M5.BtnA.isPressed())wakeAConsumed=true;
  if(petState()==PET_SLEEP&&M5.BtnB.isPressed())wakeBConsumed=true;
  const bool button=M5.BtnA.isPressed()||M5.BtnB.isPressed()||M5.BtnA.wasClicked()||M5.BtnB.wasClicked()||M5.BtnPWR.wasClicked()||M5.BtnPWR.wasHold();
  // Motion alone must not keep the status screen awake. USB previews own their playback time.
  if(s_debug&&statusTimeout.expired(ms,button||stories.isDemo()||ClawdStory::valid(storyDemoRequest))){
    toggleDebug(ms);
    Serial.println("[status] idle exit");
  }
  storyButton=button;storyMotion=motionActivityDetected()||ev!=MEV_NONE;
  storyStrongMotion=ev==MEV_SHAKE||ev==MEV_FACE_DOWN;
  if(button||motionActivityDetected()){
    bleAdvertisingActivity(ms);
    deepSleepCancel();
    idlePower.activity(ms);
    standby=false;
    if(petState()==PET_SLEEP&&(button||(!faceDownRest.active&&devicePose()!=DevicePose::FaceDown)))goWake(button?"button":"motion",true);
  }
  const bool special=connectionSetupActive()||provActive()||otaActive()||maintenanceActive()||maintenancePending()||devicePairWindow()||transportBusy()||gestures.switchReady||gestures.comboReady||s_debug;
  if(special)games.cancel();
  const auto restAction=faceDownRest.update(ms,devicePose(),devicePoseCandidate(),motionActivityHealthy(ms),
    special||games.active()||deviceStreaming()||uiRotationActive(),motionActivityDetected(),button);
  if(restAction==FaceDownRestPolicy::Action::Sleep){
    goRest("face down standby");
  }else if(restAction==FaceDownRestPolicy::Action::Wake){
    deepSleepCancel();goWake("face down lifted or interrupted",true);
  }

  /* 配网 / OTA 期间接管屏幕与按键，暂停小爪的日常循环 */
  if(connectionSetupActive()){
    gameButton.update(ms,M5.BtnA.isPressed(),false,false,false,true);
    gestures.update(ms,M5.BtnA.isPressed(),M5.BtnB.isPressed(),false,false,false);
    connectionSetupTick(M5.BtnA.isPressed(),M5.BtnB.isPressed(),M5.BtnA.wasClicked(),M5.BtnB.wasClicked());return;
  }
  if (provActive()){
    gameButton.update(ms,M5.BtnA.isPressed(),M5.BtnA.wasClicked(),false,false,true);
    const auto action=gestures.update(ms,M5.BtnA.isPressed(),M5.BtnB.isPressed(),false,provCanLeave(provStage())&&!transportBusy(),false);
    if(action==ButtonGestures::Action::Switch){
      char id[37];snprintf(id,sizeof(id),"setup-%08x",unsigned(ms));
      const char* error=requestTransportSwitch(TransportMode::BLE,"button",id);if(error)uiLog("switch: %s",error);
    }
    tickProv();return;
  }
  if (otaActive()){ gameButton.update(ms,M5.BtnA.isPressed(),M5.BtnA.wasClicked(),false,false,true);gestures.update(ms,M5.BtnA.isPressed(),M5.BtnB.isPressed(),false,false,false);tickOta(); return; }
  if(maintenanceActive()||maintenancePending()){
    gameButton.update(ms,M5.BtnA.isPressed(),M5.BtnA.wasClicked(),false,false,true);
    gestures.update(ms,M5.BtnA.isPressed(),M5.BtnB.isPressed(),false,false,false);
    if(M5.BtnB.wasClicked())maintenanceExit();
    return;
  }

  // Clock hold is committed on release only. A full 3s hold still owns transport.
  const bool clockHold=gameRotation==3&&ownedB.valid&&gestures.previousB&&!M5.BtnB.isPressed()&&
    !gestures.combo&&!gestures.blocked&&!gestures.consumedB&&ms-gestures.bSince>=650&&ms-gestures.bSince<ButtonGestures::SwitchMs;
  const auto gesture=gestures.update(ms,M5.BtnA.isPressed(),M5.BtnB.isPressed(),M5.BtnB.wasClicked(),!transportBusy(),!deviceStreaming(),deviceWalkieKeysActive());
  // A alone in idle mode opens diagnostics; B/combo and live shortcuts retain priority.
  static bool debugHeld=false,debugBlocked=false;
  if(!M5.BtnA.isPressed()&&!M5.BtnA.wasClicked()){debugHeld=false;debugBlocked=false;}
  const bool deck=(deviceDisplayRotation()&1)&&!devicePairWindow();
  const bool clockMode=deck&&gameRotation==3;
  if(!deck||clockMode||special||uiRotationActive()||deviceStreaming()||petState()==PET_SLEEP||
     games.phase!=LandscapeGames::Phase::Select)deckTilt=DeckPreview::Tilt{};
  if(!special)games.observe(deck&&!clockMode?gameRotation:0);
  const auto gameAction=gameButton.update(ms,M5.BtnA.isPressed(),M5.BtnA.wasClicked(),games.active(),
    deck&&!uiRotationActive()&&!special&&!debugHeld&&ownedA.valid,
    gestures.suppressA||devicePairWindow()||transportBusy()||(deck&&!ownedA.valid&&!s_debug)||wakeAConsumed,true);
  if(M5.BtnA.isPressed()&&(gestures.suppressA||deviceStreaming()||devicePairWindow()||transportBusy()))debugBlocked=true;
  if(M5.BtnA.isPressed()&&M5.BtnA.pressedFor(1200)&&(s_debug||(!deck&&!ownedA.landscape))&&!debugHeld&&!debugBlocked&&!games.active()&&!gameButton.blocked){
    debugHeld=true;toggleDebug(ms);goWake("diagnostics");idlePower.activity(ms);
  }
  if(clockMode&&!special&&!wakeBConsumed&&ownedB.valid&&(clockHold||gesture==ButtonGestures::Action::Mute)){
    clockPet.button(ms,clockHold?'Q':'B',esp_random());
  }else if(gesture==ButtonGestures::Action::Mute&&!devicePairWindow()){
    if(ownedB.landscape||deck){
      if(ownedB.valid&&!wakeBConsumed&&!uiRotationActive()&&!special){
        deckSlide.start(games.selected,gameRotation,ms);
        games.next(gameRotation);idlePower.activity(ms);
        uiLog("game %s",LandscapeGames::name(games.selected));
      }
    }else if(!wakeBConsumed){deviceToggleMute();petGlanceAtB(ms);uiLog(deviceMuted()?"mic muted":"mic unmuted");}
  }
  if(devicePairWindow()){
    if(M5.BtnA.wasClicked()&&!gestures.suppressA)deviceRefreshPairing();
    if(gesture==ButtonGestures::Action::Mute)deviceCancelPairing();
  }
  if(gesture==ButtonGestures::Action::Pair){deviceOpenPairing();goWake("pairing");uiLog("pair via %s",transportName(transportMode()));}
  if(gesture==ButtonGestures::Action::Switch){
    char id[37];snprintf(id,sizeof(id),"button-%08x-%08x",unsigned(esp_random()),unsigned(ms));
    const auto target=transportMode()==TransportMode::BLE?TransportMode::WiFi:TransportMode::BLE;
    const char* error=requestTransportSwitch(target,"button",id);
    if(error){snprintf(transportHint,sizeof(transportHint),"switch: %s",error);transportHintUntil=ms+3000;uiLog("%s",transportHint);}
    goWake("transport");
  }
  if(devicePairWindow()||transportBusy()||gestures.switchReady||gestures.comboReady)games.cancel();
  if(deck&&!landscapeVisible)goWake("landscape");
  landscapeVisible=deck;
  if(clockMode&&!special&&gameAction==LandscapeButton::Action::Enter)clockPet.button(ms,'A',esp_random());
  if(deck&&!clockMode&&!special){
    const MotionDiag input=motionDiag();
    const bool healthy=motionActivityHealthy(ms);
    const bool mazeInput=games.selected==LandscapeGames::Scene::Maze;
    const float tilt=!healthy?NAN:mazeInput?LandscapeTilt::mazeHorizontalDegrees(input.ax,input.ay,gameRotation):
      LandscapeTilt::tiltDegrees(input.ax,input.ay,gameRotation);
    const float vertical=!healthy?NAN:mazeInput?
      LandscapeTilt::mazePitchDegrees(input.ax,input.ay,input.az,gameRotation):LandscapeTilt::verticalDegrees(input.ax,input.ay,input.az);
    if(M5.BtnA.wasPressed()&&ownedA.valid&&!gestures.suppressA)games.latchAim();
    if(gameAction==LandscapeButton::Action::Exit){
      games.cancel();idlePower.activity(ms);uiLog("game ended");
    }
    const bool resuming=games.resumable();
    if(gameAction==LandscapeButton::Action::Enter&&!wakeAConsumed&&!debugHeld&&!s_debug){
      if(petState()==PET_SLEEP)goWake("game A");
      else if(games.active()){
        if(games.fire(ms)){idlePower.activity(ms);soundRequest(SoundCue::Poke);uiLog("launch shot %u",games.launch.shots);}
      }else if(games.begin(gameRotation,tilt,vertical,ms)){
        if(!resuming)gamePet=GamePet::State{};
        deckSlide.previous=LandscapeGames::Scene::None;
        wordsGamePlayed=true;wordsCaught=false;
        idlePower.activity(ms);uiLog("%s start",LandscapeGames::name(games.selected));
        if(games.preferencesDirty)gamePreferencesAt=ms;
        Serial.printf("[games] start %s rot %u base %.1f,%.1f left %s right %s\n",LandscapeGames::name(games.selected),gameRotation,tilt,vertical,LandscapeGames::name(games.left),LandscapeGames::name(games.right));
      }
    }
    if(!M5.BtnA.isPressed()&&!M5.BtnA.wasClicked())games.shotLatched=false;
    const auto event=games.update(gameRotation,tilt,vertical,petState()!=PET_SLEEP,ms);
    gamePet.update(games,event,ms);
    if(event.explore==Exploration::Event::Locked){
      idlePower.activity(ms);petPoke();soundRequest(SoundCue::Scan);s_stateAt=ms;uiLog("target locked");
    }else if(event.explore==Exploration::Event::Found){
      idlePower.activity(ms);petBlinkNow();soundRequest(SoundCue::Discovery);uiLog("discovery %u",exploration.discoveries);
    }
    if(event.catchStars.caught){
      wordsCaught=true;
      idlePower.activity(ms);petPoke();s_stateAt=ms;soundRequest(SoundCue::Poke);
      Serial.printf("[catch] caught %u combo %u x %.1f\n",catchStars.score,catchStars.combo,catchStars.hitX);
    }
    if(event.catchStars.missed){petBlinkNow();Serial.printf("[catch] missed score %u combo %u\n",catchStars.score,catchStars.combo);}
    if(event.catchStars.finished){
      idlePower.activity(ms);petBlinkNow();soundRequest(SoundCue::Discovery);
      uiLog("catch done %u",catchStars.score);Serial.printf("[catch] finished score %u best %u elapsed %ums\n",catchStars.score,catchStars.bestCombo,unsigned(games.clock-catchStars.started));
    }
    if(event.mazeFinished||event.launch.finished){
      idlePower.activity(ms);petBlinkNow();soundRequest(SoundCue::Discovery);
      uiLog(event.mazeFinished?"maze complete":games.launch.won?"orbits lit":"launch retry");
    }else if(event.launch.hits){idlePower.activity(ms);petPoke();soundRequest(SoundCue::Scan);uiLog("orbit %u / 3",games.launch.litCount());}
  }

  /* ---- 姿态输入 ---- */
  if (ev == MEV_SHAKE && !games.active()){
    if (petState() != PET_SLEEP){
      setPet(PET_DIZZY, "shake");
      snprintf(echo, sizeof(echo), "shaken");
      uiLog("shaken");
    }
  } else if (ev == MEV_PICKUP && !faceDownRest.active){
    requestWords(ClawdWords::Event::Pickup,ms);
    if (petState() == PET_SLEEP) goWake("picked up",true);
    else if (petState() == PET_IDLE) setPet(PET_CURIOUS, "moved");
  }

  /* ---- 按键 ---- */
  // Motion wakes a new inversion above; a stationary inverted device must not
  // undo automatic standby on every tick when voice input is disabled.
  if (M5.BtnA.wasClicked() && !wakeAConsumed && !gestures.suppressA && !gameButton.blocked && !debugHeld && !s_debug && !deviceStreaming() && !deck){
    idlePower.activity(ms);
    if (petState() == PET_SLEEP) goWake("btn.A",true);
    else {
      playRequested=true;
      storyPoked=true;storyPokeAt=ms;
      snprintf(echo,sizeof(echo),"poke");
    }
  }
  if(s_debug&&M5.BtnA.wasClicked()&&!debugHeld&&!debugBlocked&&!wakeAConsumed&&!gestures.suppressA&&
     !devicePairWindow()&&!deviceStreaming()&&!transportBusy()){
    if(stories.isDemo()||ClawdStory::valid(storyDemoRequest)){
      storyDemoRequest=ClawdStory::Id::None;
      if(stories.isDemo())stories.cancel(esp_random());
    }
  }

  /* ---- 状态自然回落 ---- */
  const uint32_t inState = petStateElapsed(ms,s_stateAt);
  switch (petState()){
    case PET_CURIOUS: if (inState > 3000) setPet(PET_IDLE, "timeout"); break;
    case PET_EXCITED: if (inState > 2600) setPet(PET_IDLE, "timeout"); break;
    case PET_UPSET:   if (inState > 3000) setPet(PET_IDLE, "timeout"); break;
    case PET_WAKE:    if (inState > 3200) setPet(PET_IDLE, "timeout"); break;
    case PET_DIZZY:   if (inState > 3500) setPet(PET_IDLE, "recovered"); break;
    default: break;
  }
  if (petState() == PET_EXCITED && inState > 2600) setPet(PET_IDLE, "timeout");

  /* ---- Clawd 的视觉睡眠先出现；息屏待机由独立的 5 分钟期限控制 ---- */
  if (!s_debug && !clockMode && !games.active() && petState() != PET_SLEEP && petIdleSleepDue(ms,idlePower.lastActivity,motionStillSec(ms),deviceStreaming(),deviceInverted(),devicePairWindow())) goSleep("still 30s");

  if (petState()==PET_IDLE && s_chgShown && !deviceStreaming())setPet(PET_CHARGING,"charging");
  if (petState()==PET_CHARGING && !s_chgShown)setPet(PET_IDLE,"charged");

  if (petState() == PET_IDLE && ms - lastBlink > 3200){ petBlinkNow(); lastBlink = ms; }
  if(games.preferencesDirty&&uint32_t(ms-gamePreferencesAt)>=800&&int32_t(ms-gamePreferencesRetryAt)>=0&&
     !deviceStreaming()&&!deviceVoicePreparing()&&!otaActive()&&!maintenanceActive()&&!maintenancePending()&&!provActive()&&
     !connectionSetupActive()&&!devicePairWindow()&&!transportBusy()&&!M5.BtnA.isPressed()&&!M5.BtnB.isPressed()){
    Preferences prefs;uint8_t wanted[4],actual[4]{};games.preferences(wanted);
    bool ok=prefs.begin("tcgames",false);
    if(ok){ok=prefs.putBytes("modes",wanted,sizeof(wanted))==sizeof(wanted)&&
      prefs.getBytes("modes",actual,sizeof(actual))==sizeof(actual)&&!memcmp(wanted,actual,sizeof(wanted));prefs.end();}
    if(ok){games.preferencesDirty=false;Serial.println("[games] memories saved");}
    else{gamePreferencesRetryAt=ms+5000;Serial.println("[games] preference write failed; retry deferred");}
  }
}

bool uiScreenOff(){return screenOff;}
void uiStoriesTick(uint32_t ms){
  if(powerCalibrationOwnsUI()){
    stories.cancel(esp_random());surprises={};playRequested=false;return;
  }
  static bool known=false,lastCharging=false,lastConnected=false,lastTakeover=false;
  static int lastPowerSource=-1;
  static PetState lastState=PET_IDLE;
  const bool connected=deviceControlConnected(ms);
  const int powerSource=powerInputSource(ms);
  const bool changing=known&&(lastCharging!=s_chgShown||lastState!=petState());
  const bool connectionChanged=known&&lastConnected!=connected;
  const bool disconnected=known&&lastConnected&&!connected;
  const bool busy=bootNoticeActive()||connectionSetupActive()||provActive()||otaActive()||maintenanceActive()||maintenancePending()||transportBusy()||devicePairWindow()||games.active()||
    connectionSetupActive()||deviceStreaming()||deviceHeld()||uiRotationActive()||gestures.switchReady||gestures.comboReady||
    (transportHintUntil&&int32_t(transportHintUntil-ms)>0)||(play.playing&&!playRequested);
  const bool takeover=busy||s_debug||deviceVoicePreparing()||deviceInverted()||
    devicePoseCandidate()==DevicePose::Inverted||faceDownRest.active||
    devicePose()==DevicePose::FaceDown||devicePoseCandidate()==DevicePose::FaceDown;
  if(!known||changing||connectionChanged||storyButton||storyMotion||takeover||lastTakeover!=takeover)storyQuietAt=ms;
  ClawdStory::Inputs in;
  const bool portrait=W==135&&displayRotation==0&&rotation.target==0&&!rotation.active;
  in.awake=petState()!=PET_SLEEP&&!screenOff;
  in.home=portrait&&!s_debug&&(petState()==PET_IDLE||petState()==PET_CHARGING);
  companion.update(ms,connected,in.awake&&portrait&&!takeover&&!powerCalibrationOwnsUI()&&
    !deviceVoicePreparing()&&!deviceInverted()&&!storyButton&&!storyStrongMotion&&
    (in.home||petState()==PET_CURIOUS),powerSource,powerBatteryLevel(ms),s_chgShown);
  in.takeover=takeover||companion.active!=Companion::Reaction::None;
  in.motionHealthy=motionActivityHealthy(ms);
  in.source=powerSource;
  in.sleepingHome=portrait&&petState()==PET_SLEEP&&!s_debug;
  in.interactive=in.awake&&portrait&&petState()!=PET_DIZZY;
  in.interrupt=storyButton||storyMotion||disconnected;
  // A normal wake gets a single draw after standing up. Release clicks of a
  // wake gesture never become a second, independent short-A attempt.
  in.trigger=surprises.poll(ms,playRequested,in.interactive&&!in.takeover&&in.motionHealthy,
    !in.interrupt&&!gestures.suppressA,esp_random());
  if(storyStrongMotion||disconnected)in.trigger=ClawdStory::Trigger::Timer;
  // A diagnostic clip survives charger termination pulses at full battery;
  // unplugging/changing input or losing trustworthy power data still cancels.
  in.manualInterrupt=storyButton||storyStrongMotion||disconnected||(known&&lastPowerSource!=powerSource);
  in.manualSafe=s_debug&&portrait&&in.awake&&uiHealthy()&&!busy&&!deviceInverted()&&in.motionHealthy&&powerSource>=0;
  in.battery=powerBatteryLevel(ms);in.charging=s_chgShown;
  in.quietMs=petStateElapsed(ms,storyQuietAt);
  in.stableMs=uint32_t(std::max(0.f,motionStillSec(ms))*1000);
  in.sleepRemainingMs=30000-std::min(30000u,idlePower.elapsed(ms));
  in.preferRepair=storyPoked&&petStateElapsed(ms,storyPokeAt)<90000;
  in.preferGravity=storyPortrait&&petStateElapsed(ms,storyPortraitAt)<90000;
  if(!in.awake||takeover){storyPoked=false;storyPortrait=false;}
  const auto previous=stories.current();const bool wasDemo=stories.isDemo();
  const auto event=stories.update(ms,in,esp_random());
  if(event==ClawdStory::Event::Started){
    if(in.trigger==ClawdStory::Trigger::Tap){
      playRequested=false;
      soundRequest(SoundCue::Poke);
    }
    storySeed=esp_random();
    // Story admission happens after uiPowerTick; restore before its first frame.
    powerSavePerformance();
    idleDim.update(ms,idlePower.elapsed(ms),deviceBrightness(),false,false);
    M5.Display.setBrightness(deviceBrightness());
    if(stories.deskShow())screenOff=false;
    const char* reason=in.trigger==ClawdStory::Trigger::Tap?"tap":
      in.trigger==ClawdStory::Trigger::Wake?"wake":stories.deskShow()?"desk":"battery";
    Serial.printf("[story] start %s %s\n",ClawdStory::name(stories.current()),reason);
  }
  else if(event!=ClawdStory::Event::None)Serial.printf("[story] %s %s %s\n",event==ClawdStory::Event::Finished?"finish":"cancel",ClawdStory::name(previous),wasDemo?"demo":"auto");
  if(ClawdStory::valid(storyDemoRequest)){
    if(petStateElapsed(ms,storyDemoRequestedAt)>2000||busy||!s_debug){Serial.println("[story] preview rejected");storyDemoRequest=ClawdStory::Id::None;}
    else if(in.manualSafe&&stories.startDemo(storyDemoRequest,ms,in,esp_random())){
      storySeed=esp_random();
      Serial.printf("[story] start %s demo\n",ClawdStory::name(storyDemoRequest));storyDemoRequest=ClawdStory::Id::None;
    }
  }
  known=true;lastCharging=s_chgShown;lastConnected=connected;lastState=petState();lastTakeover=takeover;lastPowerSource=powerSource;
}
namespace {
ClawdWords::Gate wordsGate(uint32_t ms){
  ClawdWords::Gate gate;
  gate.awake=petState()!=PET_SLEEP&&!screenOff&&!standby&&!faceDownRest.active;
  gate.portrait=W==135&&displayRotation==0&&rotation.target==0;
  gate.healthy=motionActivityHealthy(ms);
  gate.voice=deviceStreaming()||deviceHeld();gate.preparing=deviceVoicePreparing();
  gate.inverted=deviceInverted()||devicePoseCandidate()==DevicePose::Inverted||
    devicePose()==DevicePose::FaceDown||devicePoseCandidate()==DevicePose::FaceDown;
  gate.rotation=rotation.active;gate.game=games.active()||landscapeVisible;
  gate.setup=connectionSetupActive()||provActive()||devicePairWindow();
  gate.operation=bootNoticeActive()||otaActive()||maintenanceActive()||maintenancePending()||transportBusy()||powerCalibrationOwnsUI()||s_debug||
    (transportHintUntil&&int32_t(transportHintUntil-ms)>0);
  gate.gesture=gestures.switchReady||gestures.comboReady||gestures.suppressA;
  gate.story=stories.playing();
  return gate;
}
ClawdSound::Gate soundMeterGate(uint32_t ms){
  ClawdSound::Gate gate;gate.home=wordsGate(ms);
  gate.enabled=deviceLocalSound();
  gate.cue=soundSuppressListening(ms);
  return gate;
}
}
bool uiAmbientCaptureWanted(uint32_t ms){return soundMeterGate(ms).captureWanted();}
void uiAmbientSample(uint32_t ms,float rms){
  if(uiAmbientCaptureWanted(ms))soundMeter.sample(ms,rms);
}
void uiWordsTick(uint32_t ms){
  if(!uiAmbientCaptureWanted(ms))soundMeter.reset();
  static int previousSource=-1;
  const int source=powerInputSource(ms);
  if(previousSource==0&&source==1)requestWords(ClawdWords::Event::Charge,ms);
  previousSource=source;
  auto gate=wordsGate(ms);
  // Reactions borrow the caption, without changing ambient microphone demand.
  gate.story=gate.story||companion.active!=Companion::Reaction::None;
  if(gate.voice||gate.preparing||gate.inverted||gate.setup||gate.operation)wordsGamePlayed=wordsCaught=false;
  auto event=petStateElapsed(ms,pendingWordsAt)<=750?pendingWords:ClawdWords::Event::None;
  const auto before=words.revision();
  play.update(ms,gate);
  if(playRequested){
    playRequested=false;
    if(play.press(ms,esp_random(),gate,words)){
      powerSavePerformance();
      soundRequest(SoundCue::Poke);
      event=ClawdWords::Event::None;
      uiLog("play %s",ClawdPlay::script(play.current).mood);
    }
  }
  words.update(ms,gate,event,esp_random());
  pendingWords=ClawdWords::Event::None;
  if(words.visible()&&before!=words.revision())Serial.printf("[words] %s %s: %s / %s\n",
    words.talking()?"say":"think",ClawdWords::name(words.event()),words.text().line[0],words.text().line[1]);
}
void uiPowerTick(uint32_t ms,bool bootVerified){
  savingClock=false;
  idlePower.observeSource(ms,powerInputSource(ms));
  if(bootNoticeActive()){
    // Keep the health prerequisites alive; parking the codec here would prevent
    // deviceBootHealthy() from ever passing. No sensor or audio teardown.
    faceDownRest.cancel();idlePower.activity(ms);standby=false;screenOff=false;
    idleDim.update(ms,0,deviceBrightness(),false,false);powerSavePerformance();
    const uint8_t brightness=std::max(uint8_t(96),deviceBrightness());
    if(M5.Display.getBrightness()!=brightness)M5.Display.setBrightness(brightness);
    return;
  }
  if(powerCalibrationOwnsUI()){
    faceDownRest.cancel();
    powerSavePerformance();
    idlePower.activity(ms);standby=false;screenOff=false;
    M5.Display.setBrightness(powerCalibrationBrightness(ms));
    if(!codecOff){soundCancel();audioTick(false);codecOff=audioPowerDown();}
    if(bootVerified&&powerCalibrationShutdownDue(ms)){
      std::unique_lock<std::mutex> admission(transportAdmission(),std::try_to_lock);
      if(admission.owns_lock()&&!otaActive()&&!maintenanceActive()&&!maintenancePending()&&!transportBusy()&&powerConfirmAutoOff()){
        powerCalibrationShutdownAttempted();deviceStop();soundCancel();M5.Speaker.end();M5.Display.setBrightness(0);
        Serial.println("[battery-cal] endpoint complete; power-off");
        for(unsigned attempt=0;attempt<3;++attempt){if(M5.Power.M5pm1.powerOff())break;delay(10);}
      }
    }
    return;
  }
  const bool busy=bootNoticeActive()||connectionSetupActive()||provActive()||otaActive()||maintenanceActive()||maintenancePending()||transportBusy()||devicePairWindow()||
    connectionSetupActive()||games.active()||deviceStreaming()||deviceVoicePreparing()||s_debug||uiRotationActive()||gestures.switchReady||gestures.comboReady;
  // Broken/stale IMU input cannot be interpreted as prolonged inactivity.
  const bool poweredClock=deviceDisplayRotation()==3&&powerInputSource(ms)==1&&!faceDownRest.active&&
    devicePose()!=DevicePose::FaceDown&&devicePoseCandidate()!=DevicePose::FaceDown;
  const bool blocked=busy||!motionActivityHealthy(ms)||poweredClock;
  // Commands may start a protected task after uiTick in the same main loop.
  if(blocked){
    const bool wasResting=faceDownRest.active;faceDownRest.cancel();
    if(wasResting)goWake("face down task or sensor interruption");
  }
  const bool clockVisible=bootVerified&&deviceDisplayRotation()==3&&!faceDownRest.active&&
    !standby&&!screenOff&&petState()!=PET_SLEEP&&DeskClock::wall().sample.utc!=0;
  const bool extendClock=ClockPower::extend(clockVisible,powerBatteryLevel(ms),powerBatteryLow(ms));
  const auto action=idlePower.update(ms,blocked,standby,powerAutoOffAllowed(ms),extendClock);
  if(blocked)standby=false;
  if(deepSleepTick(ms,bootVerified&&!blocked&&!soundPlaying(),deviceControlConnected(ms)))return;
  if(bootVerified&&action==IdlePowerPolicy::Action::Sleep){
    goRest("idle standby");standby=true;
    Serial.printf("[idle] standby after %us inactive\n",unsigned(idlePower.elapsed(ms)/1000));
  }
  if(bootVerified&&!soundPlaying()&&action==IdlePowerPolicy::Action::PowerOff){
    // OTA begin shares this admission lock. Recheck after acquiring it so an
    // upload arriving at the deadline cannot race a physical power cut.
    std::unique_lock<std::mutex> admission(transportAdmission(),std::try_to_lock);
    if(admission.owns_lock()&&!otaActive()&&!maintenanceActive()&&!maintenancePending()&&!provActive()&&!transportBusy()&&powerConfirmAutoOff()&&deepSleepDisarm()){
      Serial.printf("[idle] power-off after %us inactive\n",unsigned(idlePower.elapsed(ms)/1000));
      deviceStop();soundCancel();audioTick(false);M5.Speaker.end();
      M5.Display.setBrightness(0);
      for(unsigned attempt=0;attempt<3;attempt++){
        if(M5.Power.M5pm1.powerOff())break;
        delay(10);
      }
      // If I2C/power-off fails or power remains on, stay responsive and grant
      // a fresh timeout rather than entering deep sleep with no wake source.
      idlePower.activity(millis());
      Serial.println("[idle] power-off returned; remaining in standby");
    }
  }
  const bool resting=standby||faceDownRest.active;
  // A desk performance borrows only the panel. The sleeping device keeps its
  // microphone parked and all user activity, standby and shutdown clocks intact.
  const bool desk=stories.deskShow()&&powerInputSource(ms)==1&&!faceDownRest.active;
  const bool settled=!desk&&petState()==PET_SLEEP&&!busy&&(resting||petStateElapsed(ms,s_stateAt)>=1200);
  const bool blank=resting&&settled;
  const bool dimEligible=!blocked&&petState()!=PET_SLEEP&&!deviceInverted()&&
    devicePoseCandidate()!=DevicePose::Inverted&&!deviceVoicePreparing()&&!soundPlaying()&&!stories.playing()&&
    !(transportHintUntil&&int32_t(transportHintUntil-ms)>0);
  uint8_t awakeBrightness=idleDim.update(ms,idlePower.elapsed(ms),deviceBrightness(),
    powerInputSource(ms)==0,dimEligible);
  if(clockVisible&&idleDim.dimmed)
    awakeBrightness=ClockPower::brightness(deviceBrightness(),awakeBrightness,idlePower.elapsed(ms));
  const uint8_t brightness=blank?0:petState()==PET_SLEEP&&!busy&&!desk?BRIGHT_ASLEEP:awakeBrightness;
  if(M5.Display.getBrightness()!=brightness)M5.Display.setBrightness(brightness);
  if(blank!=screenOff){screenOff=blank;Serial.printf("[idle] screen %s inactive %us\n",screenOff?"off":"on",unsigned(idlePower.elapsed(ms)/1000));}
  // Intentional on-demand standby may park the codec while the pet is awake.
  // Actual capture/playback must invalidate the parked state before reuse.
  const bool audioIdle=!deviceCaptureRequested()&&!audioReady()&&!soundPlaying();
  if(!audioIdle)codecOff=false;
  else if(!codecOff&&uint32_t(ms-codecAttemptAt)>=1000){
    codecAttemptAt=ms;codecOff=audioPowerDown();
    Serial.printf("[idle] codec power-down %s\n",codecOff?"ok":"retry");
  }
  // Local RMS capture remains continuous at 160MHz. Voice/game/rotation/setup
  // retain full performance; the home profile never slows BLE or IMU input.
  const bool home=bootVerified&&dimEligible&&companion.active==Companion::Reaction::None&&!play.playing&&!landscapeVisible&&
    W==135&&displayRotation==0&&rotation.target==0&&
    (petState()==PET_IDLE||petState()==PET_CHARGING);
  savingClock=bootVerified&&dimEligible&&audioIdle&&powerInputSource(ms)==0&&
    displayRotation==3&&rotation.target==3&&deviceDisplayRotation()==3&&
    !resting&&idlePower.elapsed(ms)>=IdleDimPolicy::DelayMs;
  powerSaveTick(bootVerified&&settled&&!soundPlaying(),home||savingClock);
}

void renderDeviceStatus(uint32_t ms){
  canvas.fillSprite(C::screen);
  const bool wide=W==240;
  pixelText("DEVICE STATUS",(W-13*6)/2,wide?5:9,C::glow);
  rule(wide?17:23);
  if(wide)canvas.fillRect(W/2,24,1,79,C::dim2);
  else{rule(91);rule(161);}
  auto row=[&](int i,const char* label,const char* value,uint16_t color){
    const int width=wide?W/2:W;
    const int x=wide&&i>=4?width:0;
    const int y=Diagnostics::rowY(wide,i);
    pixelText(label,x+PAD,y,C::ink);
    pixelText(value,x+width-PAD-int(strlen(value))*6,y,color);
  };
  const bool ble=transportMode()==TransportMode::BLE;
  const bool linked=ble?bleConnected():otaConnected();
  const bool joining=ble?bleConnecting():WiFi.status()==WL_IDLE_STATUS;
  row(0,ble?"Bluetooth":"Wi-Fi",linked?"ON":joining?"WAIT":"OFF",linked?C::ok:joining?C::warn:C::err);
  const auto voice=deviceVoiceStatus(ms);
  row(1,"Mac",voice.connected?"ONLINE":"OFFLINE",voice.connected?C::ok:C::warn);
  using Diagnostics::Voice;
  switch(Diagnostics::voiceStatus(voice,deviceVoiceBlock())){
    case Voice::Ready:   row(2,"Voice","READY",C::ok);break;
    case Voice::Muted:   row(2,"Voice","MUTED",C::offline);break;
    case Voice::Off:     row(2,"Voice","OFF",C::offline);break;
    case Voice::Waiting: row(2,"Voice","WAIT",C::warn);break;
    case Voice::Limited: row(2,"Voice","LIMITED",C::warn);break;
  }
  char buf[20];
  snprintf(buf,sizeof(buf),"%s%d%%",s_approximate?"~":"",s_lvlShown);
  row(3,"Battery",s_lvlShown<0?"--":buf,s_lvlShown<0?C::offline:powerBatteryLow(ms)?C::err:C::ok);
  const int source=powerInputSource(ms);
  row(4,"Power",source<0?"--":source?"USB":"BATTERY",source<0?C::offline:C::ok);
  const bool imu=motionActivityHealthy(ms);
  row(5,"IMU",imu?"OK":"NO DATA",imu?C::ok:C::err);
  row(6,"FW",firmwareVersion(),C::glow);
  Diagnostics::uptime(buf,sizeof(buf),esp_timer_get_time()/1000000);
  row(7,"Uptime",buf,C::glow);
  rule(H-22);
  pixelText("Hold A to exit",(W-14*6)/2,H-15,C::dim);
  present(ms);
}

void renderConnectionSetup(uint32_t ms){
  canvas.fillSprite(C::screen);canvas.setTextWrap(false,false);
  auto line=[&](const char* text,int y,uint16_t color,const lgfx::IFont* font=&fonts::Font0){
    canvas.setFont(font);canvas.setTextSize(1);canvas.setTextDatum(textdatum_t::top_center);canvas.setTextColor(color);canvas.drawString(text,W/2,y);
  };
  const auto page=connectionSetupPage();
  if(page==SetupPage::Choose){
    line("ThinCube",12,C::ink,&fonts::Font2);rule(39);line("CHOOSE CONNECTION",48,C::dim);
    canvas.drawRect(8,70,W-16,54,C::dim2);line("A  BLUETOOTH",79,C::ok,&fonts::Font2);line("No Wi-Fi required",105,C::dim);
    canvas.drawRect(8,138,W-16,54,C::dim2);line("B  WI-FI",147,C::glow,&fonts::Font2);line("Use device hotspot",173,C::dim);
    line("Then pair on Mac",216,C::dim);
  }else if(page==SetupPage::ResetConfirm){
    line("FACTORY RESET",18,C::glow,&fonts::Font2);rule(45);
    line("Erase all settings",64,C::ink);line("Wi-Fi + Bluetooth",84,C::dim);
    line("Pairing + calibration",104,C::dim);line("Sound + display",124,C::dim);
    line("Cannot be undone",146,C::err);
    line("A: CONFIRM",174,C::err,&fonts::Font2);line("B: CANCEL",205,C::dim,&fonts::Font2);
  }else if(page==SetupPage::Resetting){
    line("RESETTING",70,C::glow,&fonts::Font2);line("Clearing settings...",113,C::dim);
  }else if(page==SetupPage::Error){
    line("SETUP FAILED",35,C::err,&fonts::Font2);line(connectionSetupError(),95,C::ink);line("B: restart",175,C::dim);
  }else if(!transportBootVerified()){
    line("CHECKING",70,C::glow,&fonts::Font2);line("Firmware self-test",113,C::dim);line("Keep power on",136,C::dim);
  }else{line("RESTARTING",70,C::ok,&fonts::Font2);line("Restarting...",113,C::dim);}
  setFontNow();present(ms);
}

/* Fixed 135x240 setup layout. Critical strings are complete, never ellipsized. */
void renderProv(uint32_t ms){
  canvas.fillSprite(C::screen);
  if(provManagedChange()){
    putCenter("WI-FI",30,C::glow,&fonts::Font2);
    const auto st=provStage();
    putCenter(st==PROV_OK?"CONNECTED":st==PROV_FAIL?"FAILED":"VERIFYING",78,st==PROV_FAIL?C::err:C::ink,&fonts::Font2);
    char progress[24];snprintf(progress,sizeof(progress),"Attempt %d/%d",provTries(),PROV_MAX_TRIES);
    putCenter(progress,114,C::dim,&fonts::Font0);putCenter("Pairing kept",160,C::ok,&fonts::Font0);
    putCenter(st==PROV_FAIL?"Restoring connection":"Please wait",188,C::dim,&fonts::Font0);
    present(ms);return;
  }
  canvas.setTextWrap(false,false);
  canvas.setTextDatum(textdatum_t::top_left);
  int rightmost=0,bottommost=0;
  auto line=[&](const char* text,int y,const lgfx::IFont* font,float size,uint16_t color,bool centered=true){
    canvas.setFont(font);canvas.setTextSize(size);
    int width=canvas.textWidth(text);
    if(width>W-2*PAD){canvas.setTextSize(size*float(W-2*PAD)/width);width=canvas.textWidth(text);}
    const int x=centered?(W-width)/2:PAD;
    rightmost=std::max(rightmost,x+width);bottommost=std::max(bottommost,y+int(canvas.fontHeight()));
    canvas.setTextColor(color);canvas.drawString(text,x,y);
  };
  line("WIFI SETUP",5,&fonts::Font2,1,C::ink);
  rule(27);
  line("1 CONNECT HOTSPOT",36,&fonts::Font0,1,C::dim);
  line(provApSsid(),50,&fonts::Font0,1,C::ink,false);
  line("PASSWORD",69,&fonts::Font0,1,C::dim);
  line(provApPass(),82,&fonts::Font2,1.5f,C::glow);
  rule(115);

  const ProvStage st = provStage();
  petSetScale(.8f);petDraw(&canvas,124,ms);
  if (st == PROV_WAIT || st == PROV_VERIFY){
    const int phase=(ms/400)%3;
    for(int i=0;i<phase;i++){
      const int x=104+i*5;
      canvas.drawLine(x,133-i*3,x+2,135-i*3,C::dim);
      canvas.drawLine(x+2,135-i*3,x+2,139+i*3,C::dim);
      canvas.drawLine(x+2,139+i*3,x,141+i*3,C::dim);
    }
  }
  line("2 OPEN BROWSER",180,&fonts::Font0,1,C::dim);
  line("192.168.4.1",194,&fonts::Font2,1,C::ink);
  char status[24];
  switch (st){
    case PROV_AP: snprintf(status,sizeof(status),"Starting hotspot");break;
    case PROV_VERIFY:snprintf(status,sizeof(status),"Connecting %d/%d",provTries(),PROV_MAX_TRIES);break;
    case PROV_OK:snprintf(status,sizeof(status),"%s",transportBootVerified()?"Saved. Restarting":"Checking firmware");break;
    case PROV_FAIL:snprintf(status,sizeof(status),"Failed. Retry: A");break;
    default:snprintf(status,sizeof(status),"Waiting for Wi-Fi");break;
  }
  line(status,216,&fonts::Font0,1,st==PROV_FAIL?C::err:C::dim);
  if(provCanLeave(st))line("hold B: Bluetooth",230,&fonts::Font0,1,C::ok);
  static bool reported=false;
  if(!reported){Serial.printf("[prov-ui] text bounds right=%d bottom=%d viewport=%dx%d\n",rightmost,bottommost,W,H);reported=true;}
  setFontNow();
  present(ms);
}

void renderMaintenance(uint32_t ms){
  canvas.clearClipRect();canvas.fillSprite(C::screen);canvas.setTextWrap(false,false);
  auto line=[&](const char* text,int y,uint16_t color,int size=1){
    // Keep the 6x8 bitmap on whole pixel rows. Shrinking the 132px SSID to
    // 123px also shrank its height, deleting the first row of GLCD glyphs.
    const int width=int(strlen(text))*6*size;
    pixelText(text,(W-width)/2,y,color,size);
  };
  line("PHONE UPDATE",10,C::ink);
  rule(30);
  if(maintenancePending()){
    line("RESTARTING",82,C::glow);
    line(maintenanceActive()?"Restoring connection":"Opening hotspot",122,C::dim);
    line("Please wait",158,C::dim);
  }else if(!maintenanceReady()){
    line("HOTSPOT FAILED",62,C::err);
    line(maintenanceLastErr(),101,C::err);
    line("B: EXIT",225,C::ink);
  }else{
    line("1 CONNECT WI-FI",40,C::dim);
    // The generated name is always this 16-character prefix plus six hex
    // digits. Split at the existing hyphen without omitting any character.
    char prefix[17]{},suffix[7]{};
    const char* ssid=maintenanceApSsid();
    memcpy(prefix,ssid,std::min(size_t(16),strlen(ssid)));
    if(strlen(ssid)>16)snprintf(suffix,sizeof(suffix),"%s",ssid+16);
    line(prefix,56,C::ink);
    line(suffix,72,C::glow,2);
    line("OPEN WI-FI",98,C::ok);
    line("NO PASSWORD",111,C::dim);
    rule(128);
    line("2 OPEN BROWSER",139,C::dim);
    line("192.168.4.1",154,C::ink);
    line("3 ENTER SCREEN CODE",180,C::dim);
    line(maintenanceCode(),195,C::glow,2);
    char footer[32];snprintf(footer,sizeof(footer),"B: EXIT   %ds",maintenanceIdleLeftSec(ms));
    line(footer,225,C::dim);
  }
  setFontNow();present(ms);
}

/* OTA forces the portrait viewport. Fixed Font0 cells and an anchored footer
   keep every stage inside 135x240, independent of the calibrated UI font. */
void renderOta(uint32_t ms){
  canvas.fillSprite(C::screen);
  constexpr int margin=8;
  auto line=[&](const char* text,int y,uint16_t color,int size=1){
    const int maxChars=(W-2*margin)/(6*size);
    char label[40];snprintf(label,sizeof(label),"%s",text);
    int length=strlen(label);
    if(length>maxChars){length=maxChars;label[length]=0;memcpy(label+length-3,"...",3);}
    pixelText(label,(W-length*6*size)/2,y,color,size);
  };
  line("FIRMWARE",8,C::ink,2);
  const char* version=otaTargetVer();
  line(version[0]?version:"-",39,C::dim);
  canvas.drawFastHLine(margin,55,W-2*margin,C::dim2);
  const OtaStage st = otaStage();
  const int progress=std::max(0,std::min(100,otaPct()));
  const char* name="CONFIRM",*hint="Confirm on device",*footer="A: YES   B: NO";
  uint16_t color=C::glow;
  switch (st){
    case OTA_READY: name="WAITING";hint=maintenanceActive()?"Waiting for phone":"Waiting for Mac";footer="B: CANCEL";break;
    case OTA_RECV: name="RECEIVING";hint="Keep power on";footer="B: CANCEL";break;
    case OTA_VERIFY: name="VERIFYING";hint="Checking image";footer="PLEASE WAIT";break;
    case OTA_DONE: name="WRITTEN";hint="Restarting to check";footer="DO NOT RESTART";break;
    case OTA_FAIL: name="FAILED";hint=maintenanceActive()?"Retry on phone":"Try again on Mac";footer="B: BACK";color=C::err;break;
    default: break;
  }
  line(name,73,color,2);
  if(st==OTA_FAIL){
    // Show the whole bounded error, including long underscored reasons.
    char error[40];snprintf(error,sizeof(error),"%s",otaLastErr());
    if(!error[0])snprintf(error,sizeof(error),"Upload failed");
    for(char* p=error;*p;p++)if(*p=='_')*p=' ';
    const int columns=(W-2*margin)/6;
    const int length=strlen(error);
    for(int offset=0,row=0;offset<length;offset+=columns,row++){
      char part[40];const int count=std::min(columns,length-offset);
      memcpy(part,error+offset,count);part[count]=0;line(part,108+row*14,C::err);
    }
  }else{
    char value[8];
    if(st==OTA_CONFIRM){
      snprintf(value,sizeof(value),"%ds",std::max(0,std::min(30,otaConfirmLeftSec())));
      line("Time remaining",154,C::dim);
    }else{
      snprintf(value,sizeof(value),"%d%%",progress);
      canvas.drawRect(margin,153,W-2*margin,10,C::dim2);
      const int fill=(W-2*margin-4)*progress/100;
      if(fill)canvas.fillRect(margin+2,155,fill,6,color);
    }
    line(value,106,color,4);
  }
  line(hint,183,C::dim);
  canvas.drawFastHLine(margin,H-32,W-2*margin,C::dim2);
  line(footer,H-18,st==OTA_DONE?C::glow:C::ink);
  setFontNow();
  present(ms);
}

// A landscape scene, rather than a rotated portrait dashboard. Everything in
// the play field is local fiction; battery and status icons remain real state.
void drawGameFooter(uint32_t ms,bool pressingStart=false){
  canvas.drawFastHLine(8,118,224,C::dim2);
  const auto scene=games.scene(canvasRotation(ms));
  const bool asleep=petState()==PET_SLEEP;
  const char* action=asleep?"A:WAKE":games.resumable()?"A:RESUME":games.active()?
    (!games.ready(ms)?"READY...":scene==LandscapeGames::Scene::Launch?
      (games.launch.phase==TelekineticLaunch::Phase::Flight?"FLYING":"A:FIRE"):"HOLD A:EXIT"):
    games.result()?((scene==LandscapeGames::Scene::Maze||(scene==LandscapeGames::Scene::Launch&&games.launch.won))?"A:NEXT LV":scene==LandscapeGames::Scene::Launch?"A:RETRY":"A:AGAIN"):"A:START";
  if(pressingStart)canvas.fillRect(6,122,6*strlen(action)+4,12,C::glow);
  pixelText(action,8,124,pressingStart?C::screen:games.resumable()?C::ok:C::ink);
  pixelText(asleep?"B:WAKE":"B:GAME",163,124,C::dim);
  for(int i=0;i<4;i++){
    const bool selected=DeckPreview::choice(i)==scene;
    const int x=210+i*6;
    if(DeckPreview::choice(i)==games.paused){
      for(int d:{0,3})canvas.fillRect(x+d,124,2,7,C::ok);
    }else canvas.fillRect(x,selected?125:128,4,selected?6:3,selected?C::glow:C::dim2);
  }
}

static void renderDeck(uint32_t ms,LandscapeGames::Scene scene){
  canvas.fillSprite(C::screen);
  pixelText("CLAWD //",8,6,C::ink);
  pixelText(LandscapeGames::name(scene),62,6,C::glow);
  drawStatusIcons(W-8-BATTERY_W-6-UIStatus::Width,4,ms);
  drawBattery(W-8-BATTERY_W,3);
  canvas.drawFastHLine(8,19,224,C::dim2);
  const DeckPreview::Colors colors{C::ink,C::glow,C::dim,C::dim2,C::ok};
  if(!uiRotationActive()&&motionActivityHealthy(ms)){
    const auto input=motionDiag();
    const auto rotation=canvasRotation(ms);
    deckTilt.sample(LandscapeTilt::mazeHorizontalDegrees(input.ax,input.ay,rotation),
                    LandscapeTilt::mazePitchDegrees(input.ax,input.ay,input.az,rotation),ms);
  }else deckTilt=DeckPreview::Tilt{};
  const int offset=deckSlide.offset(ms);
  const auto draw=[&](LandscapeGames::Scene id,int x){
    const uint32_t tick=id==games.paused?games.clock:ms;
    return DeckPreview::card(canvas,[](const char* s,int a,int b,uint16_t ink){pixelText(s,a,b,ink);},
      colors,id,games.paused,tick,x,deckTilt);
  };
  canvas.setClipRect(DeckPreview::PanelX,20,DeckPreview::PanelWidth,98);
  if(offset)draw(deckSlide.previous,offset-deckSlide.direction*DeckPreview::PanelWidth);
  const float gaze=draw(scene,offset);
  canvas.clearClipRect();

  const bool pressingStart=gameButton.previousA&&!gameButton.blocked&&!uiRotationActive();
  canvas.drawFastVLine(92,25,88,C::dim2);
  canvas.setClipRect(0,20,92,98);
  DeckPreview::companion(canvas,scene,scene==games.paused?games.clock:ms,ms,gaze,
                         float(abs(offset))/DeckPreview::PanelWidth,pressingStart,deckTilt);
  canvas.clearClipRect();
  drawGameFooter(ms,pressingStart);present(ms);
}

// Keep the existing radio and rest sprites whenever they own the character.
static bool drawRoundPet(uint32_t ms){
  if(deviceStreaming()||petState()==PET_SLEEP||(!games.active()&&!games.result()))return false;
  const bool wide=games.playing==LandscapeGames::Scene::Explore;
  canvas.setClipRect(1,38,wide?117:71,wide?72:63);
  GamePet::draw(canvas,GamePet::frame(games,gamePet,ms));
  canvas.clearClipRect();
  return true;
}

void renderExploration(uint32_t ms){
  canvas.fillSprite(C::screen);
  auto text=[&](const char* s,int x,int y,uint16_t color){
    canvas.setFont(&fonts::Font0);canvas.setTextSize(1);canvas.setTextWrap(false,false);
    canvas.setTextDatum(textdatum_t::top_left);canvas.setTextColor(color);canvas.drawString(s,x,y);
  };
  text("CLAWD // EXPLORE",8,6,C::ink);
  drawStatusIcons(W-8-BATTERY_W-6-UIStatus::Width,4,ms);
  drawBattery(W - 8 - BATTERY_W, 3);
  canvas.drawFastHLine(8,19,224,C::dim2);
  canvas.drawFastVLine(119,26,88,C::dim2);
  const bool asleep=petState()==PET_SLEEP;
  text(asleep||deviceStreaming()?stateName(petState()):exploration.revealed?"FOUND":
       exploration.scanning?"SCANNING":exploration.near?"CLOSE":"SEARCH",10,26,C::dim);
  for(int i=0;i<5;i++)canvas.fillRect(15+i*20,111,8,1,C::dim2);
  if(!drawRoundPet(ms)){petSetScale(1.35f);petDraw(&canvas,38,ms,deviceStreaming()?2:10,exploration.offset);}

  text(asleep?"REST / A:WAKE":games.resumable()?"PAUSED":exploration.scanning?"LOCKED / SCAN":exploration.active?"AIM / ROT LOCK":exploration.revealed?"DISCOVERY":"A:EXPLORE",130,26,exploration.scanning?C::ok:C::glow);
  for(int x=136;x<232;x+=12)for(int y=43;y<100;y+=12)canvas.drawPixel(x,y,C::dim2);
  const float progress=exploration.progress(games.clock);
  const int px=lroundf(exploration.probeX());
  const int tx=lroundf(exploration.targetX());
  const int ty=lroundf(exploration.targetY());
  const float sound=!asleep&&deviceLocalSound()?deviceLevel():0;
  const int py=exploration.active?lroundf(exploration.probeY()):lroundf(Exploration::CenterY)+(asleep?0:lroundf(sinf(ms/390.f)*2-sound*3));
  canvas.setClipRect(129,39,104,60);
  if(exploration.active){
    canvas.drawCircle(tx,ty,4,exploration.near?C::glow:C::dim);
    canvas.drawFastHLine(tx-7,ty,3,C::dim);canvas.drawFastHLine(tx+5,ty,3,C::dim);
    if(exploration.scanning)canvas.drawRect(tx-10,ty-10,21,21,C::ok);
  }
  if(!asleep&&(!exploration.revealed||exploration.active)){
    // Suspended probe: two detached particles keep a clear gap to the pet.
    canvas.fillRect(px-15,py+5,2,2,C::lite);
    canvas.fillRect(px-12,py-5,2,2,C::lite);
    canvas.drawLine(px,py-8,px+8,py,C::ink);canvas.drawLine(px+8,py,px,py+8,C::ink);
    canvas.drawLine(px,py+8,px-8,py,C::ink);canvas.drawLine(px-8,py,px,py-8,C::ink);
    canvas.fillRect(px-2,py-2,5,5,exploration.scanning?C::ok:C::glow);
    if(exploration.scanning){
      const int radius=10+int(progress*23);
      canvas.drawCircle(px,py,radius,C::dim);
    }
  }
  const char* names[]={"CHIP","CRYSTAL","ORBIT","SIGNAL"};
  if(exploration.revealed){
    const int x=tx,y=ty;
    switch(exploration.artifact()){
      case 0:
        canvas.drawRect(x-7,y-7,14,14,C::ok);canvas.fillRect(x-3,y-3,6,6,C::dim);
        for(int i=-4;i<=4;i+=4){canvas.drawFastVLine(x+i,y-10,3,C::ok);canvas.drawFastVLine(x+i,y+7,3,C::ok);}break;
      case 1:
        canvas.drawLine(x,y-10,x+7,y,C::lite);canvas.drawLine(x+7,y,x,y+9,C::lite);
        canvas.drawLine(x,y+9,x-7,y,C::lite);canvas.drawLine(x-7,y,x,y-10,C::lite);canvas.drawFastVLine(x,y-7,14,C::body);break;
      case 2:
        canvas.drawCircle(x,y,6,C::ink);canvas.drawEllipse(x,y,13,4,C::lite);canvas.fillRect(x+9,y-5,3,3,C::ok);break;
      default:
        for(int i=0;i<4;i++)canvas.fillRect(x-10+i*6,y+7-i*5,3,3+i*5,C::ok);break;
    }
  }
  canvas.clearClipRect();
  if(exploration.scanning){canvas.fillRect(130,111,100,2,C::dim2);canvas.fillRect(130,111,int(progress*100),2,C::ok);}
  text(asleep?"probe parked":exploration.scanning?"scanning...":exploration.active?(exploration.near?"hold to lock":"tilt to aim"):exploration.revealed?names[exploration.artifact()]:"A to start",130,101,C::dim);
  drawGameFooter(ms);
  present(ms);
}

void drawCatchStar(int x,int y,uint16_t color){
  canvas.fillRect(x-1,y-5,3,11,color);canvas.fillRect(x-5,y-1,11,3,color);
  canvas.fillRect(x-3,y-3,7,7,color);canvas.fillRect(x-1,y-1,3,3,C::screen);
}
void renderStarCatch(uint32_t ms){
  canvas.fillSprite(C::screen);
  auto text=[&](const char* s,int x,int y,uint16_t color=C::ink){pixelText(s,x,y,color);};
  text("CLAWD // CATCH",8,6);
  drawStatusIcons(W-8-BATTERY_W-6-UIStatus::Width,4,ms);
  drawBattery(W-8-BATTERY_W,3);
  canvas.drawFastHLine(8,19,224,C::dim2);canvas.drawFastVLine(75,26,86,C::dim2);
  const bool asleep=petState()==PET_SLEEP;
  text(asleep?"REST":games.resumable()?"PAUSED":catchStars.active?"FOCUS":"READY",8,26,C::dim);
  if(!drawRoundPet(ms)){
    canvas.setClipRect(1,38,73,63);
    petSetScale(deviceStreaming()?.74f:.87f);petDraw(&canvas,47,ms,deviceStreaming()?2:8,catchStars.offset);
    canvas.clearClipRect();
  }
  char label[24];
  if(catchStars.combo>1){snprintf(label,sizeof(label),"X%u",catchStars.combo);text(label,8,102,C::ok);}
  else text("CLAWD",8,102,C::dim);
  snprintf(label,sizeof(label),"STARS %02u",catchStars.score);text(label,84,26);
  snprintf(label,sizeof(label),"%02uS",unsigned((catchStars.leftMs(games.clock)+999)/1000));text(label,208,26,catchStars.active?C::glow:C::dim);
  for(int x=88;x<232;x+=12)for(int y=43;y<116;y+=12)canvas.drawPixel(x,y,C::dim2);
  canvas.setClipRect(82,38,151,79);
  const bool recent=catchStars.feedback!=StarCatch::Feedback::None&&uint32_t(games.clock-catchStars.feedbackAt)<500;
  if(catchStars.active){
    for(const auto& star:catchStars.stars)if(star.active)drawCatchStar(lroundf(star.x),lroundf(star.y),C::glow);
    const int x=lroundf(catchStars.trayX()),half=StarCatch::TrayWidth/2;
    const uint16_t color=recent&&catchStars.feedback==StarCatch::Feedback::Caught?C::ok:C::ink;
    canvas.fillRect(x-half,104,StarCatch::TrayWidth,3,color);
    canvas.fillRect(x-half,99,2,5,C::ink);canvas.fillRect(x+half-2,99,2,5,C::ink);
    if(recent)text(catchStars.feedback==StarCatch::Feedback::Caught?"+1":"MISS",lroundf(catchStars.hitX)-6,87,color);
  }else{
    drawCatchStar(131,55,C::glow);drawCatchStar(196,66,C::dim);
    if(asleep){text("A:WAKE",130,89);text("PROBE PARKED",118,103,C::dim);}
    else if(catchStars.finished){
      text("ROUND CLEAR",116,80,C::ok);
      snprintf(label,sizeof(label),"BEST X%u",catchStars.bestCombo);text(label,124,93,C::dim);text("A:AGAIN",130,106);
    }else{text("A:START",128,90);text("TILT:CATCH",121,104,C::dim);}
    canvas.fillRect(145,113,StarCatch::TrayWidth,2,C::ink);
  }
  canvas.clearClipRect();
  // Detached particles, never arms or a solid tether to the tray.
  if(catchStars.active){canvas.fillRect(69,73,2,2,C::lite);canvas.fillRect(79,83,2,2,C::lite);}
  drawGameFooter(ms);
  present(ms);
}

void drawNewGameHeader(const char* title,uint32_t ms){
  canvas.fillSprite(C::screen);pixelText(title,8,6,C::ink);
  drawStatusIcons(W-8-BATTERY_W-6-UIStatus::Width,4,ms);drawBattery(W-8-BATTERY_W,3);
  canvas.drawFastHLine(8,19,224,C::dim2);
  pixelText(petState()==PET_SLEEP?"REST":games.resumable()?"PAUSED":games.active()?"FOCUS":"READY",8,26,C::dim);
  if(!drawRoundPet(ms)){
    canvas.setClipRect(1,38,70,64);petSetScale(.83f);petDraw(&canvas,47,ms,8,games.offsetX);canvas.clearClipRect();
  }
  pixelText("CLAWD",8,106,C::dim);
  for(int x=83;x<231;x+=12)for(int y=40;y<112;y+=12)canvas.drawPixel(x,y,C::dim2);
}
void renderStarMaze(uint32_t ms){
  drawNewGameHeader("CLAWD // MAZE",ms);
  const auto& g=games.maze;
  char label[28];snprintf(label,sizeof(label),"L%u %s",g.level+1,g.finished?"DELIVERED":"TILT:ROLL");pixelText(label,80,24,g.finished?C::ok:C::ink);
  canvas.drawRect(76,34,155,79,C::dim2);
  for(const auto& w:g.walls)canvas.fillRect(lroundf(w.x),lroundf(w.y),lroundf(w.w),lroundf(w.h),C::dim);
  const int gx=lroundf(g.goalX),gy=lroundf(g.goalY);
  canvas.drawCircle(gx,gy,6,g.finished?C::ok:C::glow);canvas.drawPixel(gx,gy,C::glow);
  const int x=lroundf(g.x),y=lroundf(g.y);
  canvas.fillCircle(x,y,3,C::glow);canvas.drawPixel(x-1,y-1,C::lite);
  if(!games.active()&&!g.finished)pixelText(games.resumable()?"A:RESUME":"A:START",110,104,C::ink);
  drawGameFooter(ms);present(ms);
}
void renderTelekineticLaunch(uint32_t ms){
  drawNewGameHeader("CLAWD // LAUNCH",ms);
  const auto& g=games.launch;
  char label[28];snprintf(label,sizeof(label),"L%u %u/3 %s",g.level+1,g.litCount(),g.finished?(g.won?"CLEAR":"RETRY"):g.phase==TelekineticLaunch::Phase::Flight?"FLYING":"AIM");
  pixelText(label,80,24,g.won?C::ok:C::ink);
  canvas.drawRect(80,38,152,75,C::dim2);
  for(const auto& w:g.walls)canvas.fillRect(lroundf(w.x),lroundf(w.y),lroundf(w.w),lroundf(w.h),C::dim);
  for(const auto& r:g.rings){
    canvas.drawCircle(lroundf(r.x),lroundf(r.y),6,r.lit?C::ok:C::dim);
    canvas.fillRect(lroundf(r.x)-1,lroundf(r.y)-1,2,2,r.lit?C::ok:C::glow);
  }
  for(unsigned i=0;i<3;i++)canvas.fillRect(12+i*11,44,6,3,i<g.shots?C::dim2:C::glow);
  const float a=g.angle*.01745329252f;
  if(g.phase==TelekineticLaunch::Phase::Aim){
    for(int d=5;d<29;d+=5)canvas.drawPixel(lroundf(93+cosf(a)*d),lroundf(98+sinf(a)*d),C::glow);
    canvas.drawCircle(93,98,4,C::dim);
  }else if(g.phase==TelekineticLaunch::Phase::Flight){
    for(unsigned i=0;i<g.trailCount;i+=2)canvas.drawPixel(lroundf(g.trail[i].x),lroundf(g.trail[i].y),C::dim);
  }
  canvas.fillCircle(lroundf(g.x),lroundf(g.y),2,C::glow);
  if(g.shotHits>1){snprintf(label,sizeof(label),"X%u",g.shotHits);pixelText(label,50,44,C::ok);}
  snprintf(label,sizeof(label),"%dD",int(lroundf(g.angle)));pixelText(label,8,94,C::dim);
  canvas.fillRect(8,102,50,2,C::dim2);canvas.fillRect(8,102,int(g.power*50),2,C::glow);
  drawGameFooter(ms);present(ms);
}

// The timer is informational only. Completion comes exclusively from the
// successful PENDING_VERIFY -> VALID transition, never from elapsed seconds.
void renderBootNotice(uint32_t ms){
  const auto state=otaBootNotice();
  const bool complete=state==OtaBootNotice::Complete;
  static OtaBootNotice previous=OtaBootNotice::None;
  if(state!=previous){
    Serial.printf("[ota-ui] %s %s\n",complete?"upgrade complete; safe to restart":"checking; do not restart",firmwareVersion());
    previous=state;
  }
  canvas.fillSprite(C::screen);
  const uint16_t color=complete?C::ok:C::glow;
  auto label=[&](const char* text,int y,uint16_t ink,int size=2){
    pixelText(text,(W-int(strlen(text))*6*size)/2,y,ink,size);
  };
  putCenter("FIRMWARE UPDATE",12,complete?C::ink:color,&fonts::Font0);
  canvas.drawFastHLine(10,29,W-20,C::dim2);
  putCenter(firmwareVersion(),40,C::dim,&fonts::Font0);
  if(complete){
    OtaCompleteBadge::draw(canvas,W/2,86);
    label("UPDATE",121,color);
    label("COMPLETE",143,color);
    putCenter("SAFE TO RESTART",170,color,&fonts::Font0);
    canvas.drawFastHLine(22,196,W-44,C::dim2);
    char countdown[24];snprintf(countdown,sizeof(countdown),"CONTINUE IN %u s",otaBootCompleteLeftSec());
    putCenter(countdown,210,C::ink,&fonts::Font0);
    putCenter("A / B: CONTINUE",224,C::dim,&fonts::Font0);
  }else{
    label("SELF CHECK",70,color);
    label("DO NOT",106,color);
    label("RESTART",126,color);
    putCenter("KEEP POWER ON",148,C::ink,&fonts::Font0);
    const unsigned elapsed=otaBootStableSec(),required=OtaBootPolicy::StableMs/1000;
    char label[32];
    if(elapsed<required)snprintf(label,sizeof(label),"STABLE %u/%u s",elapsed,required);
    else snprintf(label,sizeof(label),"CHECKING HEALTH...");
    putCenter(label,177,C::dim,&fonts::Font0);
    canvas.drawRect(12,198,W-24,7,C::dim2);
    // Filling the bar still means waiting; only the backend can turn it green.
    canvas.fillRect(14,200,int((W-28)*std::min(required,elapsed)/required),3,color);
    putCenter("PLEASE WAIT",223,C::dim,&fonts::Font0);
  }
  present(ms);
}

static void drawReaction(uint32_t ms){
  const bool search=companion.active==Companion::Reaction::Search;
  const uint32_t age=companion.age(ms);
  clawdReactionDraw(canvas,search,age);
  if(search&&age>=380){
    const int size=age<510?1:2;
    pixelText("?",99-3*size+int(2*sinf(age*.002f)),54-4*size+int(2*sinf(age*.0033f)),C::glow,size);
  }else if(!search&&age<1350){
    const int y=48-int(9*sinf(std::min(age,480u)*.006545f));
    pixelText("!",96,y,C::ok,2);
    if(age<750){canvas.fillRect(89,y-1,2,2,C::ok);canvas.fillRect(111,y+3,2,2,C::ok);}
  }
}

static void drawChargeParticles(uint32_t ms){
  const uint32_t tick=ms%4400;
  for(int i=0;i<3;i++){
    const int age=int(tick)-350*i;
    if(age<0||age>1250)continue;
    const float u=age/1250.f;
    // Pass between the title and live sound trace, then curve toward the head.
    const int y=10+int(67*u);
    const int x=46+21*Companion::smooth(u/.23f)+23*Companion::smooth((u-.53f)/.47f);
    if(y>=19&&y<=22)continue;
    canvas.fillRect(x-1,y,3,1,C::ok);canvas.fillRect(x,y-1,1,3,C::ok);
  }
}

static void drawSwitchProgress(uint32_t elapsed){
  const bool ready=elapsed==ButtonGestures::SwitchMs;
  const auto current=transportMode();
  const auto target=connectionHintMode(current,true,false,current);
  const char* label=target==TransportMode::BLE?"Bluetooth":"Wi-Fi";
  const char* prompt=ready?"release B":target==TransportMode::BLE?"hold B > Bluetooth":"hold B > Wi-Fi";
  pixelText(prompt,(W-int(strlen(prompt))*6)/2,169,ready?C::ok:C::glow);
  constexpr int segments=19;
  const int filled=elapsed*segments/ButtonGestures::SwitchMs;
  for(int i=0;i<segments;i++)
    canvas.fillRect(11+i*6,184,4,5,i<filled?(ready?C::ok:C::ink):C::dim2);
  if(ready)pixelText(label,(W-int(strlen(label))*6)/2,195,C::ok);
}

static void drawKeyHint(const char* label,int x,bool held){
  if(held)canvas.fillRect(x-2,228,int(strlen(label))*6+3,11,C::glow);
  pixelText(label,x,230,held?C::screen:C::ink);
}

void uiDraw(uint32_t ms){
  prepareCanvas(ms);
  const auto voice=deviceVoiceStatus(ms);
  const bool bluetooth=transportMode()==TransportMode::BLE;
  const bool linked=bluetooth?bleConnected():otaConnected();
  const bool joining=bluetooth?bleConnecting():WiFi.status()==WL_IDLE_STATUS;
  uint32_t flags=unsigned(s_chgShown)|(unsigned(powerBatteryLow(ms))<<1)|(unsigned(bluetooth)<<2)|
    (unsigned(linked)<<3)|(unsigned(joining)<<4)|(unsigned(voice.muted)<<5)|(unsigned(voice.streaming)<<6)|
    (unsigned(voice.allowed)<<7)|(unsigned(voice.connected)<<8)|(unsigned(voice.audioReady)<<9)|
    (unsigned(voice.captureReady)<<10)|(unsigned(voice.calibrated)<<11)|(unsigned(voice.sleeping)<<12)|
    (unsigned(voice.captureDemand)<<13)|(unsigned(s_approximate)<<14);
#ifdef THINCUBE_EXPERIMENTAL_CHARGE_LIMIT
  flags|=unsigned(s_chargeHeld)<<15;
#endif
  // Landscape backgrounds, games, stories, entry/wake transitions and all
  // operation pages retain their animation cadence. Only a settled static
  // portrait sleep frame can be cached; every visible input is part of its key.
  const bool staticSleep=petState()==PET_SLEEP&&W==135&&!rotation.active&&!games.active()&&
    !bootNoticeActive()&&!deviceStreaming()&&!connectionSetupActive()&&!provActive()&&!otaActive()&&!maintenanceActive()&&!maintenancePending()&&!devicePairWindow()&&!transportBusy()&&
    !powerCalibrationOwnsUI()&&!s_debug&&!stories.playing()&&!gestures.switchReady&&!gestures.comboReady&&
    !(transportHintUntil&&int32_t(transportHintUntil-ms)>0);
  if(!sleepFrames.draw(ms,s_stateAt,staticSleep,{s_lvlShown,flags,rotation.target})){
    frameTiming.skipped++;return;
  }
  FrameTimer frameTimer;
  if(bootNoticeActive()){renderBootNotice(ms);return;}
  if(connectionSetupActive()){renderConnectionSetup(ms);return;}
  if (provActive()&&!gestures.switchReady&&!transportBusy()){ renderProv(ms); return; }
  if (otaActive()){ renderOta(ms); return; }
  if(maintenanceActive()||maintenancePending()){renderMaintenance(ms);return;}
  const uint32_t stateAge=petStateElapsed(ms,s_stateAt);
  const float storyRest=stories.restFraction(ms);
  const bool resting=storyRest>=0||(!stories.playing()&&Companion::reserveCaption(petState()==PET_SLEEP,petState()==PET_WAKE,stateAge,voice.streaming));
  const uint32_t switchProgress=!resting&&W==135&&!provActive()&&!devicePairWindow()&&!s_debug&&
    !voice.streaming&&!powerCalibrationOwnsUI()&&!stories.playing()
    ?gestures.switchProgressMs(ms):0;
  if((gestures.switchReady&&!switchProgress)||gestures.comboReady||transportBusy()||(transportHintUntil&&int32_t(transportHintUntil-ms)>0)){
    canvas.fillSprite(C::screen);const bool shortLayout=H==135;putCenter("ThinCube",shortLayout?6:12,C::ink);
    const bool switching=transportBusy();
    putCenter(switching?"SWITCHING":gestures.comboReady?"RE-PAIR":"CONNECTION",shortLayout?35:55,C::glow);
    putCenter(gestures.comboReady?"release A + B":gestures.switchReady?"release B":transportHint[0]?transportHint:"reconnecting...",shortLayout?68:95,C::ink);
    const auto shown=connectionHintMode(transportMode(),gestures.switchReady&&!gestures.comboReady,switching,transportRecord().mode);
    putCenter(connectionHintLabel(shown),shortLayout?100:130,C::ok);present(ms);return;
  }
  if(devicePairWindow()){
    canvas.fillSprite(C::screen);const bool shortLayout=H==135;
    putCenter("ThinCube",shortLayout?4:8,C::ink);rule(shortLayout?26:30);
    if(devicePairCodeActive()){
      putCenter("PAIR PIN",shortLayout?36:70,C::dim);
      constexpr int pinBoxWidth=96;
      canvas.drawRect((W-pinBoxWidth)/2,shortLayout?60:94,pinBoxWidth,shortLayout?28:32,C::glow);
      putCenter(devicePairPin(),shortLayout?64:100,C::glow,&fonts::FreeSans12pt7b);
    }else{
      putCenter("PAIR READY",shortLayout?42:76,C::ink);
      putCenter("A: show code",shortLayout?72:108,C::dim,&fonts::Font0);
    }
    putCenter(connectionHintLabel(transportMode()),shortLayout?104:142,C::ok);
    if(!shortLayout){
      rule(H-42);putCenter("A: new code",H-30,C::dim,&fonts::Font0);
      putCenter(devicePaired()?"B: cancel":"hold B: mode",H-16,C::dim,&fonts::Font0);
    }
    present(ms);return;
  }
  if (s_debug&&!stories.isDemo()){ renderDeviceStatus(ms); return; }
  if(W==240){
    if(canvasRotation(ms)==3){
      canvas.fillSprite(C::screen);
      DeskClock::Reading time;
      if(DeskClock::wall().read(esp_timer_get_time()/1000,time)){
        clockPet.tick(ms,time,esp_random(),powerInputSource(ms),s_approximate?-1:s_lvlShown);
        DeskClock::render(canvas,[](const char* s,int x,int y,uint16_t color){pixelText(s,x,y,color);},
          {C::screen,C::ink,C::glow,C::dim,C::dim2,C::body,C::eye,C::err,
           rgb565(255,180,15),rgb565(255,227,168),rgb565(191,139,59)},time,clockPet,ms);
      }else{
        pixelText("CLAWD // CLOCK",10,7,C::ink);
        pixelText("--:--",60,35,C::ink,4);
        pixelText("> waiting for Mac time...",12,102,C::glow);
      }
      drawBattery(W-8-BATTERY_W,3);
      present(ms,true);return;
    }
    const auto scene=games.scene(canvasRotation(ms));
    if(games.phase==LandscapeGames::Phase::Select&&petState()!=PET_SLEEP&&!deviceStreaming()&&LandscapeGames::valid(scene)){
      renderDeck(ms,scene);return;
    }
    if(scene==LandscapeGames::Scene::Catch)renderStarCatch(ms);
    else if(scene==LandscapeGames::Scene::Maze)renderStarMaze(ms);
    else if(scene==LandscapeGames::Scene::Launch)renderTelekineticLaunch(ms);
    else renderExploration(ms);
    return;
  }
  canvas.fillSprite(C::screen);

  drawBattery(PAD,3);
  drawStatusIcons(W-PAD-UIStatus::Width,4,ms);
  rule(20);
  const bool live=deviceStreaming();
  const bool asleep = (petState() == PET_SLEEP);
  const bool reacting=companion.active!=Companion::Reaction::None&&!live&&!resting&&
    !switchProgress&&!stories.playing()&&!play.playing&&!powerCalibrationOwnsUI();
  const bool searching=reacting&&companion.active==Companion::Reaction::Search;
  const bool audioHint=!live&&!resting&&!reacting&&!stories.playing()&&deviceInverted()&&
    !powerCalibrationOwnsUI()&&!voice.muted&&voice.allowed&&voice.connected&&voice.calibrated&&!voice.audioReady;
  const bool firefly=stories.current()==ClawdStory::Id::Firefly;
  const bool particles=s_chgShown&&!live&&!resting&&!reacting&&!stories.playing()&&
    petState()==PET_CHARGING&&!switchProgress&&!powerCalibrationOwnsUI();
  pixelText(live||audioHint?"VOICE":"CLAWD",PAD,27,C::ink,2);
  static float level=0;
  const float input=live?std::max(0.f,std::min(1.f,deviceLevel())):0;
  level=live?level+(input-level)*(input>level?.65f:.18f):0;
  const bool playing=play.playing&&words.talking()&&!live&&!resting&&!switchProgress&&!stories.playing();
  const char* status=playing?ClawdPlay::script(play.current).mood:audioHint?"check audio":live?(level>.08f?"speaking":"listening"):searching?"searching":
    reacting?"excited":firefly?"curious":stories.playing()?"story":stateName(petState());
  pixelText(powerCalibrationOwnsUI()?powerCalibrationLabel():status,PAD,48,asleep?C::dim:petState()==PET_UPSET?C::err:C::dim);
  if(!live&&!resting&&!reacting&&!stories.playing()&&!powerCalibrationOwnsUI())ClawdSound::draw(canvas,soundMeter,ms,
    uiAmbientCaptureWanted(ms)&&audioReady(),C::ink,C::glow,C::dim2);
  if(stories.playing()){
    if(storyRest>=0)clawdRestDraw(canvas,storyRest);
    else clawdStoryDraw(canvas,stories.current(),stories.elapsed(ms),storySeed);
    if(stories.isDemo()){char label[16];snprintf(label,sizeof(label),"DEMO %u/%u",unsigned(stories.current())+1,ClawdStory::Count);pixelText(label,W-PAD-int(strlen(label))*6,48,C::dim);}
  }else if(playing){
    clawdPlayDraw(canvas,play.current,play.elapsed(ms));
  }else if(reacting){
    drawReaction(ms);
  }else{
    if(particles)drawChargeParticles(ms);
    const auto imu=motionDiag();
    const float sign=displayRotation==2?-1.f:1.f;
    const float factor=motionActivityHealthy(ms)&&imu.gRef>.01f?sign/imu.gRef:0;
    petTilt(-imu.ax*factor*2,-imu.az*fabsf(factor)*.8f);
    petSetScale(1.55f);
    const bool expressive=words.visible()&&!live&&!asleep;
    const float attention=expressive&&!words.talking()?-.4f:0;
    petDraw(&canvas,77,ms,-1,attention,expressive&&words.talking(),words.entry(ms),
      soundMeter.attention(ms),soundMeter.flinch(ms));
  }
  if(live){
    // The large meter shows microphone level; the small status wave is static.
    for(int i=0;i<15;i++){
      const int shape=3+((i*7+3)%11);
      const int h=2+int(shape*level*1.6f);
      canvas.fillRect(9+i*8,183-h/2,3,h,C::ink);
    }
  }else{
    if(switchProgress){
      drawSwitchProgress(switchProgress);
    }else if(resting){
      if(asleep&&storyRest<0&&stateAge>=1100){
        for(int i=0;i<3;i++)pixelText("z",85+i*10,125-i*10,C::dim);
      }
    }else if(audioHint){
      pixelText("check Mac audio",22,176,C::warn);
    }else if(reacting||firefly){
      const char* text=firefly?Firefly::words(stories.elapsed(ms)):
        searching?(companion.age(ms)<480?"":"where are you?"):
        companion.active==Companion::Reaction::Full?"fully charged!":"welcome back!";
      pixelText(text,(W-int(strlen(text))*6)/2,176,C::ink);
    }else if(words.visible()&&!asleep&&!stories.playing()){
      ClawdWords::draw(canvas,[](const char* value,int x,int y,uint16_t ink){wordsFont.draw(canvas,value,x,y,ink);},
        [](const char* value){return wordsFont.width(value);},
        words,ms,C::ink,rgb565(183,133,48),C::screen);
    }else{
      const char* s=stories.playing()?ClawdStory::name(stories.current()):thought();pixelText(s,(W-int(strlen(s))*6)/2,176,C::ink);
    }
  }
  const char* caption=live?"voice on":connectionCaption(ms);
  if(!resting&&!(asleep&&stories.playing())){
    const auto color=UIStatus::voiceIcon(voice)==UIStatus::VoiceIcon::Warning?C::warn:voice.muted?C::err:C::ok;
    pixelText(caption,PAD,live?201:209,color);
  }
  rule(224);
  const auto keys=UIStatus::portraitKeys(live,deviceWalkieKeysActive(),voice.muted,asleep,
    deviceHeldA(),deviceHeldB());
  drawKeyHint(keys.a,PAD,keys.highlightA);
  drawKeyHint(keys.b,W-PAD-int(strlen(keys.b))*6,keys.highlightB);
  present(ms);
}
