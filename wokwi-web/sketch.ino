// Bẫy côn trùng thông minh (Smart Insect Trap) - Firmware ESP32 (Arduino framework)
// Đồ án IoT - Nhóm 12. Chạy trên Wokwi (ESP32 DevKit V1) hoặc phần cứng thật.
//
// Luồng: PIR phát hiện -> camera (ảo) -> phân loại (kích thước + màu) -> có hại: bật quạt hút giữ lại khoang
//        có lợi/không chắc: tắt UV + mở cửa servo thả ra -> ghi bản ghi vào RING BUFFER -> gửi MQTT.
// Mất mạng: bản ghi nằm trong ring buffer (RTC memory), có mạng lại -> tự gửi bù theo thứ tự (auto-sync).
#include <Arduino.h>
#include <stdarg.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ESP32Servo.h>
#include <time.h>
#include <esp_sleep.h>
#if USE_TLS
#include <WiFiClientSecure.h>
#endif
#include "config.h"
#include "trap_core.h"
#if USE_ENV
#include <DHTesp.h>
#endif
#if USE_OLED
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#endif

using namespace trap;

// ------------------------------------------------------------------ Trạng thái lưu qua deep sleep (RTC memory)
#define RTC_MAGIC 0x54524150u
RTC_DATA_ATTR uint32_t rtcMagic;
RTC_DATA_ATTR uint32_t rtcSeq;
RTC_DATA_ATTR uint16_t rtcBoot;
RTC_DATA_ATTR uint16_t rtcHarmful, rtcBeneficial, rtcBin, rtcAlive, rtcEntries;   // rtcAlive: con có hại trong khoang chưa sấy diệt
RTC_DATA_ATTR RingBuffer<RING_CAPACITY> rtcRing;

// ------------------------------------------------------------------ Đối tượng toàn cục
#if USE_TLS
static WiFiClientSecure netClient;
#else
static WiFiClient netClient;
#endif
static PubSubClient mqtt(netClient);
static Servo door;
#if USE_STAGING
static Servo inlet;                                              // cửa VÀO buồng chờ
#endif
static Rng rng;
#if USE_STAGING
static PirFilter pirFilter(BEAM_CONFIRM_MS, BEAM_LOCKOUT_MS);   // cảm biến lối vào: đếm từng con, không khoá 3 s
#else
static PirFilter pirFilter(PIR_CONFIRM_MS, PIR_LOCKOUT_MS);
#endif
static Ema vbatEma(0.2f);
static Backoff backoff(1000, 60000);
#if USE_OLED
static Adafruit_SSD1306 oled(128, 64, &Wire, -1);
static bool oledOk = false;
#endif
static uint8_t lightPct = 50; static uint32_t buzzUntil = 0, lastOled = 0, lastLdrBlank = 0;
// Môi trường
static const EnvConfig envCfg = {LDR_DARK_PCT, LDR_LIGHT_PCT, RAIN_ON_PCT, RAIN_OFF_PCT, HOT_ON_C, HOT_OFF_C, COLD_ON_C, COLD_OFF_C, DRY_HOLD_MS};
static EnvState env(envCfg);
static EnvReading envR = {25.0f, 70.0f, false, 50, 0};
static EnvMode envMode = MODE_DAY; static bool envInit = false;
static uint32_t lastDht = 0; static uint16_t skippedByMode = 0;
#if USE_ENV
static DHTesp dht;
#endif
static uint8_t binPct = 0;
// Môi trường chỉnh từ dashboard (lệnh sim_env): ghi đè giá trị cảm biến để trình diễn; sim_env_off -> quay về cảm biến thật
struct EnvOverride { bool light, rain, temp; uint8_t lx, rn; float tc, hu; };
static EnvOverride envOv = {false, false, false, 0, 0, 25.0f, 70.0f};
static uint32_t autoInsectMs = AUTO_INSECT_MS, lastAutoInsect = 0;
// Buồng chờ hai cửa
enum StageState : uint8_t { SG_OPEN = 0, SG_GATHER, SG_CLOSING, SG_SUCK, SG_RELEASE, SG_REOPEN, SG_SHUT };
static const char* SG_NAME[] = {"mo", "gom", "dong", "hut", "tha", "molai", "dong!"};
static StageState sg = SG_OPEN; static uint32_t sgAt = 0;
static bool batchBen[BATCH_MAX]; static uint8_t batchN = 0;
static bool waitQ[20]; static uint8_t waitN = 0;                  // con chờ ngoài cửa vào (đang đóng); đèn vẫn giữ chúng quanh phễu
static bool intakeOn = false;   // tự thả côn trùng để thử
static bool dhtOk = true;                                        // tình trạng THẬT của DHT22 (tách khỏi envR.tempOk vì có thể bị dashboard ghi đè)
static void handleInsect(int forced = -1);                      // forced: -1 theo công tắc camera, 0 = có hại, 1 = có lợi
// Sấy diệt
static const HeatConfig heatCfg = {HEAT_TARGET_C, HEAT_HYST_C, HEAT_CUTOFF_C, HEAT_HOLD_MS, HEAT_MAX_WARM_MS, HEAT_MIN_INTERVAL_MS, HEAT_MIN_SOC, HEAT_ABORT_SOC};
static Sterilizer heater(heatCfg);
static float chamberC = 30.0f; static bool chamberOk = true, heatForce = false, heatAuto = true;   /* heatAuto: tự sấy mỗi ngày (lệnh heat_auto 0/1) */ static uint32_t lastHeatTick = 0;

static uint16_t inflight = 0; static bool ackSeen = false; static uint8_t ackFails = 0; static uint32_t lastSendAt = 0;   // xác nhận từ cloud
static String topicAck, topicTelemetry, topicEvent, topicAlert, topicStatus, topicCmd, topicPb, clientId;

static bool forcedOffline = false;
static bool ntpStarted = false;
static bool lowBatt = false, binFull = false, uvUser = true, fanOn = false, doorOpen = false, uvApplied = false;
static bool pendingPir = false;
static uint8_t critCount = 0;
static float vbat = 4.0f;
static uint32_t nextNetTry = 0, lastTelemetry = 0, lastSense = 0, fanUntil = 0, doorUntil = 0, lastActivity = 0;
static uint32_t btnOffAt = 0, btnEmptyAt = 0;

// ------------------------------------------------------------------ Tiện ích
static void tlog(const char* tag, const char* fmt, ...) {
  char buf[200];
  va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
  Serial.printf("[%7.1f] %-6s %s\r\n", millis() / 1000.0f, tag, buf);   // \r\n: terminal Wokwi/VS Code xuống dòng đúng
}
static void relay(uint8_t pin, bool on) { digitalWrite(pin, on ? RELAY_ON_LEVEL : !RELAY_ON_LEVEL); }
static uint32_t epochNow() { time_t t = time(nullptr); return t > 1700000000 ? (uint32_t)t : 0; }
static bool online() { return !forcedOffline && WiFi.status() == WL_CONNECTED && mqtt.connected(); }

static uint8_t flagsNow() {
  return (uvApplied ? F_UV : 0) | (fanOn ? F_FAN : 0) | (binFull ? F_BIN_FULL : 0) |
         (lowBatt ? F_LOW_BATT | F_POWER_SAVE : 0) | (doorOpen ? F_SERVO_OPEN : 0) | (USE_ENV && !envR.tempOk ? F_SENSOR_ERR : 0) | (heater.active() ? F_HEATING : 0);
}
static uint8_t stageNow() {
#if USE_STAGING
  return (uint8_t)sg;
#else
  return 0;
#endif
}

// ------------------------------------------------------------------ Ghi bản ghi vào ring buffer
static void enqueue(RecType type, Species cls, uint8_t conf, AlertCode alert) {
  Record r = {};
  r.seq = ++rtcSeq;
  r.ts = epochNow();
  r.uptime_s = millis() / 1000;
  r.harmful = rtcHarmful; r.beneficial = rtcBeneficial;
  r.vbat_mv = (uint16_t)(vbat * 1000.0f + 0.5f);
  r.dropped = rtcRing.dropped; r.boot = rtcBoot;
  r.rssi = WiFi.status() == WL_CONNECTED ? (int8_t)WiFi.RSSI() : 0;
  r.bin = (uint8_t)(rtcBin > 255 ? 255 : rtcBin); r.type = type; r.cls = cls; r.conf = conf; r.soc = socFromVoltage(vbat); r.flags = flagsNow(); r.alert = alert;
  r.temp_dC = (int16_t)(envR.tempC * 10.0f + (envR.tempC >= 0 ? 0.5f : -0.5f)); r.hum = (uint8_t)constrain(envR.hum, 0.0f, 100.0f);
  r.light = lightPct; r.rain = envR.rainPct; r.mode = (uint8_t)envMode; r.binPct = binPct;
  r.chamber_dC = (int16_t)(chamberC * 10.0f + (chamberC >= 0 ? 0.5f : -0.5f)); r.heat = (uint8_t)heater.state(); r.alive = rtcAlive;
  r.entries = rtcEntries; r.stage = stageNow(); r.intake = intakeOn ? 1 : 0; r.waiting = waitN;
  uint16_t before = rtcRing.dropped;
  rtcRing.push(r);
  if (rtcRing.dropped != before) inflight = 0;               // vòng đệm vừa loại một bản ghi -> chỉ số "đã gửi chờ ack" không còn đúng, gửi lại phần chưa ack (cloud khử trùng lặp)
}

// Gửi bù: lấy bản ghi CŨ NHẤT chưa gửi và publish.
//  - Khi đã từng nhận ack từ cloud: bản ghi CHỈ bị xoá khi cloud xác nhận (ack luỹ tiến) -> rớt mạng giữa chừng không mất dữ liệu.
//  - Khi chưa có cloud ack (demo chỉ có dashboard): gửi xong là xoá như trước.
static void drain(uint8_t maxN) {
  char json[360];
  while (maxN-- && online()) {
    size_t idx = ackSeen ? inflight : 0;
    const Record* r = rtcRing.at(idx);
    if (!r) break;
    bool replayed = r->boot != rtcBoot || (millis() / 1000) - r->uptime_s > 2;
    int n = encodeJson(*r, DEVICE_ID, replayed, json, sizeof(json));
    if (n < 0) { rtcRing.pop(); continue; }
    const String& t = r->type == REC_EVENT ? topicEvent : (r->type == REC_ALERT ? topicAlert : topicTelemetry);
    if (!mqtt.publish(t.c_str(), json)) { tlog("SYNC", "publish loi, giu lai (%u ban ghi)", (unsigned)rtcRing.size()); break; }
#if PAYLOAD_PROTOBUF
    uint8_t pb[112]; size_t m = encodeProto(*r, replayed, pb, sizeof(pb));
    if (m) mqtt.publish(topicPb.c_str(), pb, m);
#endif
    if (replayed) tlog("SYNC", "gui bu seq=%lu (con %u)", (unsigned long)r->seq, (unsigned)rtcRing.size() - (ackSeen ? 0 : 1));
    if (ackSeen) { inflight++; lastSendAt = millis(); } else rtcRing.pop();
  }
}

// Cloud xác nhận đã nhận bản ghi (bo, s): xoá mọi bản ghi từ cũ nhất tới bản ghi đó (ack luỹ tiến).
static void onAck(int bo, int s) {
  ackSeen = true; ackFails = 0;
  for (size_t i = 0; i < rtcRing.size(); i++) {
    const Record* r = rtcRing.at(i);
    if ((int)r->boot == bo && (int)r->seq == s) {
      for (size_t k = 0; k <= i; k++) rtcRing.pop();
      inflight = inflight > i + 1 ? inflight - (i + 1) : 0;
      return;
    }
  }
}

static void ackTimeoutTick(uint32_t now) {
  if (!ackSeen || inflight == 0 || now - lastSendAt < ACK_TIMEOUT_MS) return;
  inflight = 0;                                                 // gửi lại từ bản ghi cũ nhất chưa ack
  if (++ackFails >= ACK_MAX_FAILS) { ackSeen = false; tlog("SYNC", "cloud khong ack %u lan -> quay ve che do gui xong la xoa", ACK_MAX_FAILS); }
  else tlog("SYNC", "chua thay ack, gui lai (%u ban ghi)", (unsigned)rtcRing.size());
}

// ------------------------------------------------------------------ Lệnh từ cloud/dashboard
static bool jsonGetStr(const char* js, const char* key, char* out, size_t cap) {
  char pat[24]; snprintf(pat, sizeof(pat), "\"%s\":\"", key);
  const char* p = strstr(js, pat); if (!p) return false;
  p += strlen(pat); size_t i = 0;
  while (*p && *p != '"' && i + 1 < cap) out[i++] = *p++;
  out[i] = 0; return true;
}
static int jsonGetInt(const char* js, const char* key, int def) {
  char pat[24]; snprintf(pat, sizeof(pat), "\"%s\":", key);
  const char* p = strstr(js, pat); return p ? atoi(p + strlen(pat)) : def;
}

// ------------------------------------------------------------------ Thiết bị phụ: còi, ánh sáng, màn hình
static void buzz(uint16_t hz, uint32_t ms) {
#if USE_BUZZER
  ledcWriteTone(0, hz); buzzUntil = millis() + ms;
#endif
}
static uint8_t readPct(uint8_t pin, bool invert) {          // trung vị 5 mẫu ADC -> %
  float v[5]; for (int i = 0; i < 5; i++) v[i] = (float)analogReadMilliVolts(pin);
  float pct = median5(v) / 3300.0f * 100.0f; if (invert) pct = 100.0f - pct;
  return (uint8_t)constrain(pct, 0.0f, 100.0f);
}
// Đo ánh sáng KHÔNG bị đèn UV của chính bẫy làm sai: UV đang sáng thì chỉ đo trong khoảnh khắc tắt UV 40 ms, 10 s một lần.
static void readLight(uint32_t now) {
#if USE_LDR
  if (!uvApplied) { lightPct = readPct(PIN_LDR, !LDR_DARK_IS_LOW); return; }
  if (now - lastLdrBlank < LDR_BLANK_EVERY_MS) return;
  lastLdrBlank = now;
  relay(PIN_RELAY_UV, false); delay(LDR_BLANK_MS);
  lightPct = readPct(PIN_LDR, !LDR_DARK_IS_LOW);
  relay(PIN_RELAY_UV, true);
#endif
}
static void envTick(uint32_t now) {
  if (envOv.light) lightPct = envOv.lx; else readLight(now);
  envR.lightPct = lightPct;
#if USE_ENV
  envR.rainPct = readPct(PIN_RAIN_ADC, RAIN_WET_IS_LOW);
  if (now - lastDht >= 2500 || !lastDht) {                    // DHT22 đọc tối đa ~0,5 Hz
    lastDht = now;
    TempAndHumidity th = dht.getTempAndHumidity();
    bool ok = dht.getStatus() == 0 && th.temperature == th.temperature && th.humidity == th.humidity;   // loại NaN
    if (ok) { envR.tempC = th.temperature; envR.hum = th.humidity; }
    if (ok != dhtOk) tlog("ENV", ok ? "DHT22 doc duoc" : "DHT22 loi (kiem tra day SDA -> D4) -> bo qua luat nong/lanh, co the chinh nhiet do tu dashboard");
    dhtOk = ok; envR.tempOk = ok;
  }
#endif
  if (envOv.rain) envR.rainPct = envOv.rn;
  if (envOv.temp) { envR.tempC = envOv.tc; envR.hum = envOv.hu; envR.tempOk = true; }
  EnvMode m = env.update(envR, now);
  if (!envInit || m != envMode) {
    EnvMode old = envMode; envMode = m; envInit = true;
    ModePolicy p = policyFor(m, DAY_MIN_CONF);
    tlog("ENV", "che do %s (anh sang %u%%, mua %u%%, %.1fC, am %.0f%%) -> UV %s, bat con trung %s%s",
         modeName(m), lightPct, envR.rainPct, envR.tempC, envR.hum, p.uv ? "BAT" : "TAT",
         p.trapActive ? "CO" : "KHONG", m == MODE_DAY ? " (chi hut khi chac chan)" : "");
    if (m == MODE_HOT && old != MODE_HOT) { buzz(1200, 400); enqueue(REC_ALERT, UNCERTAIN, 0, AL_OVERHEAT); }
    enqueue(REC_TELEMETRY, UNCERTAIN, 0, AL_NONE);            // báo ngay cho cloud/dashboard khi đổi chế độ
  }
}

// Mức đầy khoang chứa bằng siêu âm (trung vị 3 lần đo)
static void binTick() {
#if USE_BIN_LEVEL
  float d[3];
  for (int i = 0; i < 3; i++) {
    digitalWrite(PIN_BIN_TRIG, LOW); delayMicroseconds(2); digitalWrite(PIN_BIN_TRIG, HIGH); delayMicroseconds(10); digitalWrite(PIN_BIN_TRIG, LOW);
    unsigned long us = pulseIn(PIN_BIN_ECHO, HIGH, 30000UL);
    d[i] = us ? us / 58.0f : 0.0f;                             // 0 = không có tiếng vọng (lỗi) -> bỏ qua
  }
  float cm = median3(d[0], d[1], d[2]);
  if (cm <= 0) return;
  binPct = binFillPct(cm, BIN_EMPTY_CM, BIN_FULL_CM);
  if (!binFull && binPct >= BIN_FULL_PCT) {
    binFull = true; tlog("ALERT", "khoang chua day %u%% -> ngung hut, tat UV", binPct); buzz(1200, 600); enqueue(REC_ALERT, HARMFUL, 100, AL_BIN_FULL);
  } else if (binFull && binPct <= BIN_CLEAR_PCT) { binFull = false; tlog("BIN", "khoang con %u%% -> hoat dong lai", binPct); }
#endif
}

// ------------------------------------------------------------------ Sấy diệt côn trùng theo mẻ
static void readChamber(uint32_t now) {
#if CHAMBER_SIM_MODEL
  // Mô hình nhiệt bậc 1 (chỉ để Wokwi thấy khoang nóng lên): dT/dt = sưởi - (T - T_môi trường) / tau
  float dt = lastHeatTick ? (now - lastHeatTick) / 1000.0f : 0.0f;
  float amb = envR.tempC + (envMode == MODE_DAY ? SIM_SUN_GAIN_C : 0.0f);
  chamberC += dt * ((heater.heaterOn() ? SIM_HEATER_RATE : 0.0f) - (chamberC - amb) / SIM_CHAMBER_TAU_S);
  chamberOk = true;
#else
  float v[5]; for (int i = 0; i < 5; i++) v[i] = (float)analogReadMilliVolts(PIN_CHAMBER_NTC);
  float ratio = median5(v) / 3300.0f;
  chamberOk = ratio > 0.02f && ratio < 0.98f;                  // hở mạch / chập -> lỗi cảm biến
  if (chamberOk) chamberC = ntcCelsius(ratio);
#endif
}
static bool heatWindowOk() {
  if (!HEAT_USE_CLOCK || !epochNow()) return true;              // không dùng giờ / chưa có giờ: chỉ dựa vào chế độ NGÀY (đủ nắng)
  time_t t = time(nullptr); struct tm tmv; localtime_r(&t, &tmv);
  return inWindow(tmv.tm_hour, HEAT_WINDOW_ON, HEAT_WINDOW_OFF);
}
static void heatTick(uint32_t now) {
#if USE_HEATER
  readChamber(now); lastHeatTick = now;
  bool allow = heatAuto && envMode == MODE_DAY && heatWindowOk();            // nắng: tấm pin đang sạc dư, hộp đen tự nóng thêm
  bool abortEnv = envMode != MODE_DAY;                           // mưa, tối, quá nóng (bảo vệ pin) -> dừng
  HeatEvent e = heater.update(now, chamberC, chamberOk, allow, abortEnv, socFromVoltage(vbat), rtcAlive, heatForce);
  if (e != HE_NONE) {
    if (e != HE_DONE) tlog("HEAT", "%s | khoang %.1fC, %u con chua diet, pin %u%%", heatEventName(e), chamberC, rtcAlive, socFromVoltage(vbat));
    switch (e) {
      case HE_STARTED: enqueue(REC_TELEMETRY, UNCERTAIN, 0, AL_NONE); break;
      case HE_DONE: tlog("HEAT", "say xong: da diet %u con trong khoang (giu >= %.0fC du %lus)", rtcAlive, HEAT_TARGET_C - HEAT_HYST_C, (unsigned long)(HEAT_HOLD_MS / 1000));
                    rtcAlive = 0; heatForce = false; buzz(800, 300); enqueue(REC_ALERT, HARMFUL, 100, AL_KILL_DONE); break;
      case HE_TIMEOUT: case HE_SENSOR: heatForce = false; buzz(1200, 600); enqueue(REC_ALERT, UNCERTAIN, 0, AL_HEAT_FAIL); break;
      case HE_CUTOFF: heatForce = false; buzz(1200, 1000); enqueue(REC_ALERT, UNCERTAIN, 0, AL_HEAT_CUTOFF); break;
      case HE_ABORT_ENV: case HE_ABORT_BATT: heatForce = false; enqueue(REC_TELEMETRY, UNCERTAIN, 0, AL_NONE); break;
      default: break;
    }
  }
  // Vì sao CHƯA sấy (chỉ in khi lý do thay đổi) -> dễ hiểu khi trình diễn
  static char lastWhy[72] = "";
  char why[72] = "";
  if (!heater.active() && rtcAlive > 0) {
    if (!heatAuto) snprintf(why, sizeof why, "tu say dang TAT (bam 'Bat tu say')");
    else if (envMode != MODE_DAY) snprintf(why, sizeof why, "chi say o che do NGAY (dang %s)", modeName(envMode));
    else if (!heatWindowOk()) snprintf(why, sizeof why, "ngoai khung gio %d-%dh", HEAT_WINDOW_ON, HEAT_WINDOW_OFF);
    else if (socFromVoltage(vbat) < HEAT_MIN_SOC) snprintf(why, sizeof why, "pin duoi %u%% (keo bien tro pin len cao)", HEAT_MIN_SOC);
    else if (!heater.due(now)) snprintf(why, sizeof why, "cho du %lus giua 2 me", (unsigned long)(HEAT_MIN_INTERVAL_MS / 1000));
    else if (!chamberOk) snprintf(why, sizeof why, "loi cam bien nhiet khoang");
  }
  if (strcmp(why, lastWhy) != 0) { if (why[0]) tlog("HEAT", "chua say (%u con): %s", rtcAlive, why); strcpy(lastWhy, why); }
  if (!heater.active() && heatForce && e == HE_NONE) { tlog("HEAT", "chua say duoc: %s", rtcAlive == 0 ? "khoang khong co con song" : "pin yeu / cam bien loi"); heatForce = false; }
  relay(PIN_HEATER, heater.heaterOn());
#endif
}

static void oledTick(uint32_t now) {
#if USE_OLED
  if (!oledOk || now - lastOled < 500) return;
  lastOled = now;
  oled.clearDisplay(); oled.setTextSize(1); oled.setTextColor(SSD1306_WHITE);
  oled.setCursor(0, 0);  oled.printf("%s %s b%u", DEVICE_ID, online() ? "ONLINE" : (forcedOffline ? "OFF(sim)" : "matmang"), (unsigned)rtcRing.size());
  oled.setCursor(0, 11); oled.printf("Hai:%u  Loi:%u", rtcHarmful, rtcBeneficial);
#if USE_BIN_LEVEL
  oled.setCursor(0, 22); oled.printf("Khoang %u%% %ucon %s", binPct, rtcBin, binFull ? "DAY!" : "");
#else
  oled.setCursor(0, 22); oled.printf("Khoang: %u/%u %s", rtcBin, BIN_CAPACITY, binFull ? "DAY!" : "");
#endif
  oled.setCursor(0, 33); oled.printf("Pin %.2fV %u%%%s", vbat, socFromVoltage(vbat), lowBatt ? " YEU" : "");
  if (heater.active()) { oled.setCursor(0, 44); oled.printf("SAY %.0fC %s %lus", chamberC, heater.state() == HEAT_HOLDING ? "giu" : "nung", (unsigned long)(heater.heldMs() / 1000)); }
  else {
#if USE_STAGING
    oled.setCursor(0, 44); oled.printf("UV:%s Nhe:%s B:%s%u", uvApplied ? "ON" : "-", intakeOn ? "ON" : "-", SG_NAME[sg], (unsigned)batchN);
#else
    oled.setCursor(0, 44); oled.printf("UV:%s Q:%s Cua:%s K%.0fC", uvApplied ? "ON" : "-", fanOn ? "ON" : "-", doorOpen ? "MO" : "-", chamberC);
#endif
  }
  oled.setCursor(0, 55); oled.printf("%s %.0fC M%u S%u", modeName(envMode), envR.tempC, envR.rainPct, lightPct);
  oled.display();
#endif
}

// Chạy thử: thả h con có hại + b con có lợi, in ma trận nhầm lẫn ra Serial và gửi JSON lên topic <root>/<id>/test
static void runSelfTest(int h, int b) {
  h = constrain(h, 0, 2000); b = constrain(b, 0, 2000);
  TrialResult t = {}; t.nHarm = (uint16_t)h; t.nBen = (uint16_t)b;
  int total = h + b; char one[160];
  static const char* NM[] = {"CO HAI", "CO LOI", "KHONG CHAC"};
  Serial.printf("\n----- Tung con (toi da 40 con dau) -----\n");
  for (int k = 0; k < total; k++) {
    bool ben = ((uint32_t)k * b / total) != ((uint32_t)(k + 1) * b / total);     // rải đều các con có lợi giữa các con có hại, đúng b con
    Features f = synthFeatures(rng, ben); Classification c = classify(f);
    if (!ben) { (c.cls == HARMFUL ? t.hAsH : c.cls == BENEFICIAL ? t.hAsB : t.hAsU)++; } else { (c.cls == HARMFUL ? t.bAsH : c.cls == BENEFICIAL ? t.bAsB : t.bAsU)++; }
    if (k < 40) {
      Serial.printf("#%02d that=%s size=%.1fmm rgb=(%u,%u,%u) -> may noi %s (%u%%) %s\n", k + 1, ben ? "CO LOI" : "CO HAI", f.size_mm, f.r, f.g, f.b, NM[c.cls], c.conf,
                    (ben ? c.cls == HARMFUL : c.cls == BENEFICIAL) ? "<- SAI" : "");
      snprintf(one, sizeof(one), "{\"i\":%d,\"t\":%d,\"sz\":%.1f,\"r\":%u,\"g\":%u,\"bl\":%u,\"c\":%u,\"cf\":%u}", k + 1, ben ? 1 : 0, f.size_mm, f.r, f.g, f.b, c.cls, c.conf);
      if (online()) { mqtt.publish((String(TOPIC_ROOT) + "/" + DEVICE_ID + "/test").c_str(), one); if ((k & 7) == 7) mqtt.loop(); }
    }
  }
  int trapped = t.hAsH + t.bAsH;                                  // số con bị hút vào khoang
  Serial.printf("\n===== CHAY THU: tha %d co hai + %d co loi =====\n", h, b);
  Serial.printf("              may noi:  CO HAI | CO LOI | KHONG CHAC\n");
  Serial.printf("  that = co hai  (%3d):   %4u  | %4u   | %4u\n", h, t.hAsH, t.hAsB, t.hAsU);
  Serial.printf("  that = co loi  (%3d):   %4u  | %4u   | %4u\n", b, t.bAsH, t.bAsB, t.bAsU);
  Serial.printf("  -> Bat dung sau hai:       %u/%d (%.0f%%)\n", t.hAsH, h, h ? 100.0f * t.hAsH / h : 0.0f);
  Serial.printf("  -> Tha dung co loi:        %u/%d (%.0f%%)  (khong chac cung duoc tha)\n", t.bAsB + t.bAsU, b, b ? 100.0f * (t.bAsB + t.bAsU) / b : 0.0f);
  Serial.printf("  -> Bat nham co loi:        %u/%d (%.0f%%)  <- chi so quan trong nhat\n", t.bAsH, b, b ? 100.0f * t.bAsH / b : 0.0f);
  Serial.printf("  -> Tong bi hut vao khoang: %d con\n=====\n", trapped);
  char js[200];
  snprintf(js, sizeof(js), "{\"d\":\"%s\",\"h\":%d,\"b\":%d,\"hh\":%u,\"hb\":%u,\"hu\":%u,\"bh\":%u,\"bb\":%u,\"bu\":%u}",
           DEVICE_ID, h, b, t.hAsH, t.hAsB, t.hAsU, t.bAsH, t.bAsB, t.bAsU);
  if (online()) mqtt.publish((String(TOPIC_ROOT) + "/" + DEVICE_ID + "/test").c_str(), js);
}

// Gõ vào Serial Monitor:  test 10 5   (10 có hại, 5 có lợi)
static void serialTick() {
  static String line;
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == '\n' || ch == '\r') {
      line.trim();
      if (line.startsWith("env")) { ModePolicy p = policyFor(envMode, DAY_MIN_CONF);
        Serial.printf("Che do %s | sang %u%% mua %u%% %.1fC am %.0f%% | khoang %u%% | UV %s quat %s bat %s (tin cay toi thieu %u%%) | bo qua %u kich\n",
          modeName(envMode), lightPct, envR.rainPct, envR.tempC, envR.hum, binPct, p.uv ? "duoc" : "khong", p.fan ? "duoc" : "khong", p.trapActive ? "co" : "khong", p.minTrapConf, skippedByMode);
        Serial.printf("Say: %s | khoang %.1fC | %u con chua diet | tu dong %s\n", heater.state() == HEAT_IDLE ? "nghi" : heater.state() == HEAT_WARMING ? "dang nung" : "dang giu nhiet",
          chamberC, rtcAlive, heatAuto ? "BAT" : "TAT"); }
      else if (line.startsWith("auto")) { int sec = 3; sscanf(line.c_str(), "auto %d", &sec); autoInsectMs = sec > 0 ? (uint32_t)sec * 1000UL : 0; lastAutoInsect = millis();
        tlog("PIR", autoInsectMs ? "tu tha con trung: BAT, moi %lu s" : "tu tha con trung: TAT", (unsigned long)(autoInsectMs / 1000)); }
      else if (line.startsWith("say")) { heatForce = true; tlog("HEAT", "lenh say ngay tu Serial"); }
      else if (line.startsWith("test")) { int h = 10, b = 10; sscanf(line.c_str(), "test %d %d", &h, &b); runSelfTest(h, b); }
      else if (line.length()) Serial.println("Lenh: test <so_co_hai> <so_co_loi> (vd: test 20 10) | env (xem moi truong) | say (say diet ngay) | auto 3 / auto 0 (tu tha con trung)");
      line = "";
    } else if (line.length() < 40) line += ch;
  }
}

static void openDoor(uint32_t ms) {
  door.write(SERVO_OPEN_DEG); doorOpen = true; doorUntil = millis() + ms;
}

static void onMessage(char* topic, byte* payload, unsigned int len) {
  char js[160]; if (len >= sizeof(js)) return;
  memcpy(js, payload, len); js[len] = 0;
  if (strlen(CMD_TOKEN)) {                                   // kiểm tra token đơn giản (thực tế: ACL + chữ ký/JWT)
    char tok[40] = {0};
    if (!jsonGetStr(js, "tok", tok, sizeof(tok)) || strcmp(tok, CMD_TOKEN) != 0) { tlog("CMD", "tu choi: sai token"); return; }
  }
  if (!strcmp(topic, topicAck.c_str())) { onAck(jsonGetInt(js, "bo", -1), jsonGetInt(js, "s", -1)); return; }
  char cmd[16] = {0}; jsonGetStr(js, "cmd", cmd, sizeof(cmd));
  tlog("CMD", "%s", cmd);
  if (!strcmp(cmd, "uv"))             uvUser = jsonGetInt(js, "v", 1) != 0;
  else if (!strcmp(cmd, "fan"))       { fanOn = true; fanUntil = millis() + FAN_RUN_MS; }
  else if (!strcmp(cmd, "release"))   openDoor(DOOR_OPEN_MS);
  else if (!strcmp(cmd, "empty_bin")) { rtcBin = 0; rtcAlive = 0; if (!USE_BIN_LEVEL) binFull = false; }
  else if (!strcmp(cmd, "sterilize")) { heatForce = true; tlog("HEAT", "lenh say ngay tu xa"); }
  else if (!strcmp(cmd, "sim_env")) {                         // {"cmd":"sim_env","lx":85,"rn":0,"tc":33,"hu":62} - trường nào bỏ trống thì giữ cảm biến thật
    int lx = jsonGetInt(js, "lx", -1), rn = jsonGetInt(js, "rn", -1), tc = jsonGetInt(js, "tc", -999), hu = jsonGetInt(js, "hu", -1);
    if (lx >= 0) { envOv.light = true; envOv.lx = (uint8_t)constrain(lx, 0, 100); }
    if (rn >= 0) { envOv.rain = true; envOv.rn = (uint8_t)constrain(rn, 0, 100); if (rn <= RAIN_OFF_PCT) env.forceDry(); }   // trình diễn: tạnh là chạy lại ngay
    if (tc > -60) { envOv.temp = true; envOv.tc = (float)constrain(tc, -20, 70); envOv.hu = hu >= 0 ? (float)constrain(hu, 0, 100) : envR.hum; }
    tlog("ENV", "chinh tu dashboard: anh sang %d%%, mua %d%%, %dC", lx, rn, tc);
    lastSense = 0;                                            // áp dụng ngay ở vòng lặp kế tiếp
  }
  else if (!strcmp(cmd, "insect")) {                          // {"cmd":"insect","b":0|1} - thả 1 con vào bẫy để thử (thay cho bấm PIR trên Wokwi)
    int b = jsonGetInt(js, "b", 0); tlog("PIR", "tha thu 1 con %s tu dashboard", b ? "CO LOI" : "CO HAI"); handleInsect(b ? 1 : 0);
  }
  else if (!strcmp(cmd, "auto_insect")) {                     // {"cmd":"auto_insect","ms":3000}; ms = 0 -> tắt
    int ms = jsonGetInt(js, "ms", 0); autoInsectMs = ms > 0 ? (uint32_t)constrain(ms, 500, 600000) : 0; lastAutoInsect = millis();
    tlog("PIR", autoInsectMs ? "tu tha con trung: BAT, moi %lu ms" : "tu tha con trung: TAT", (unsigned long)autoInsectMs);
  }
  else if (!strcmp(cmd, "sim_env_off")) { envOv.light = envOv.rain = envOv.temp = false; tlog("ENV", "quay ve doc cam bien that"); lastSense = 0; }
  else if (!strcmp(cmd, "heat_auto")) { heatAuto = jsonGetInt(js, "v", 1) != 0; tlog("HEAT", "tu dong say moi ngay: %s", heatAuto ? "BAT" : "TAT"); }
  else if (!strcmp(cmd, "test"))      runSelfTest(jsonGetInt(js, "h", 10), jsonGetInt(js, "b", 10));
  lastActivity = millis();
}

// ------------------------------------------------------------------ Kết nối (không chặn, có exponential backoff)
static void buildTopics() {
  String base = String(TOPIC_ROOT) + "/" + DEVICE_ID + "/";
  topicTelemetry = base + "telemetry"; topicEvent = base + "event"; topicAlert = base + "alert";
  topicAck = base + "ack"; topicStatus = base + "status";       topicCmd = base + "cmd";     topicPb = base + "pb";
  // Mã kết nối MQTT phải DUY NHẤT trên broker. Trên Wokwi, địa chỉ MAC giống nhau ở mọi máy nên thêm băm của TOPIC_ROOT:
  // đổi TOPIC_ROOT thành tên riêng của bạn là mã kết nối cũng riêng, không còn bị người khác "đá" khỏi broker.
  uint32_t h = 5381; for (const char* p = TOPIC_ROOT; *p; p++) h = h * 33 + (uint8_t)*p;
  clientId = String("trap-") + DEVICE_ID + "-" + String((uint32_t)(ESP.getEfuseMac() & 0xFFFFFF), HEX) + "-" + String(h, HEX);
}

static void setOffline(bool off) {
  forcedOffline = off;
  if (off) {
    if (mqtt.connected()) mqtt.disconnect();
    inflight = 0;
    WiFi.disconnect(true); WiFi.mode(WIFI_OFF);
    tlog("NET", "OFFLINE (gia lap mat mang) - du lieu se vao ring buffer");
  } else {
    WiFi.mode(WIFI_STA); WiFi.begin(WIFI_SSID, WIFI_PASS);
    backoff.reset(); nextNetTry = 0;
    tlog("NET", "bat lai mang, se tu dong dong bo (%u ban ghi dang cho)", (unsigned)rtcRing.size());
  }
}

static void netTick(uint32_t now) {
  if (forcedOffline) return;
  if (WiFi.status() != WL_CONNECTED) {
    if ((int32_t)(now - nextNetTry) >= 0) {
      WiFi.disconnect(); WiFi.begin(WIFI_SSID, WIFI_PASS);
      uint32_t w = backoff.next(esp_random());
      nextNetTry = now + w; tlog("NET", "ket noi Wi-Fi... thu lai sau %lu ms", (unsigned long)w);
    }
    return;
  }
  if (!ntpStarted) { configTime(TZ_OFFSET_S, 0, "pool.ntp.org", "time.google.com"); ntpStarted = true; }
  if (!mqtt.connected()) {
    if ((int32_t)(now - nextNetTry) >= 0) {
      tlog("NET", "Wi-Fi OK (RSSI %d). Ket noi MQTT %s:%d", WiFi.RSSI(), MQTT_HOST, MQTT_PORT);
      bool ok = mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS, topicStatus.c_str(), 1, true,
                             "{\"online\":false}", false /* giữ phiên */);
      if (ok) {
        mqtt.subscribe(topicCmd.c_str(), 1); mqtt.subscribe(topicAck.c_str(), 1);
        inflight = 0;                                          // phiên MQTT mới: gửi lại phần chưa được ack
        mqtt.publish(topicStatus.c_str(), "{\"online\":true,\"fw\":\"1.0\"}", true);
        backoff.reset(); tlog("NET", "MQTT OK, topic %s", topicTelemetry.c_str());
      } else {
        uint32_t w = backoff.next(esp_random()); nextNetTry = now + w;
        tlog("NET", "MQTT loi rc=%d, thu lai sau %lu ms", mqtt.state(), (unsigned long)w);
      }
    }
    return;
  }
  mqtt.loop();
}

// ------------------------------------------------------------------ Xử lý một lần phát hiện côn trùng
static void handleSingle(int forced);
static void stageEnter(int forced);
static void handleInsect(int forced) {
#if USE_STAGING
  stageEnter(forced);
#else
  handleSingle(forced);
#endif
}

#if USE_STAGING
// ------------------------------------------------------------------ Buồng chờ hai cửa
static bool stageAllowed(const char** why) {
  ModePolicy pol = policyFor(envMode, DAY_MIN_CONF);
  if (heater.active()) { if (why) *why = "khoang dang say"; return false; }
  if (!pol.trapActive) { if (why) *why = modeName(envMode); return false; }
  if (binFull) { if (why) *why = "khoang day"; return false; }
  return true;
}
static void stageEnter(int forced) {
  const char* why = nullptr;
  if (!stageAllowed(&why)) { skippedByMode++; tlog("STG", "cua vao dang dong (%s): bo qua (%u lan)", why, skippedByMode); return; }
  bool ben = forced >= 0 ? forced == 1 : digitalRead(PIN_CAM_SWITCH) == HIGH;   // công tắc (hoặc dashboard) đóng vai "con vừa bay vào là loại gì"
  rtcEntries++; lastActivity = millis();
  if ((sg == SG_OPEN || sg == SG_GATHER) && batchN < BATCH_MAX) {
    batchBen[batchN++] = ben;
    if (sg == SG_OPEN) { sg = SG_GATHER; sgAt = millis(); }
    tlog("STG", "1 con vao buong cho (%u con trong buong)", batchN);
  } else if (waitN < 20) { waitQ[waitN++] = ben; tlog("STG", "cua vao dang %s - 1 con cho ngoai (%u con)", SG_NAME[sg], waitN); }
}
static void stageReopen(uint32_t now) {
  batchN = 0;
  if (stageAllowed(nullptr)) { inlet.write(INLET_OPEN_DEG); sg = SG_REOPEN; sgAt = now; }
  else { sg = SG_SHUT; tlog("STG", "giu cua vao dong"); }
}
static void stageProcess(uint32_t now) {
  ModePolicy pol = policyFor(envMode, DAY_MIN_CONF);
  static const char* NAME[] = {"CO HAI", "CO LOI", "KHONG CHAC"};
  Classification cs[BATCH_MAX];
  for (uint8_t i = 0; i < batchN; i++) {
    Features f = synthFeatures(rng, batchBen[i]); cs[i] = classify(f);
    tlog("CAM", "con %u/%u: size=%.1fmm rgb=(%u,%u,%u) -> %s (conf %u%%)", i + 1, batchN, f.size_mm, f.r, f.g, f.b, NAME[cs[i].cls], cs[i].conf);
  }
  BatchResult br = decideBatch(cs, batchN, pol.minTrapConf, UNCERTAIN_RELEASES);
  if (br.action == BATCH_SUCK) {
    for (uint8_t i = 0; i < batchN; i++) { rtcHarmful++; rtcBin++; if (rtcAlive < 65535) rtcAlive++; enqueue(REC_EVENT, HARMFUL, cs[i].conf, AL_NONE); }
    fanOn = true; fanUntil = now + SUCK_MS; sg = SG_SUCK; sgAt = now;
#if USE_BIN_LEVEL
    tlog("ACT", "ca dot %u con deu co hai -> hut manh xuong khoang. Co hai=%u, khoang %u%%", batchN, rtcHarmful, binPct);
#else
    tlog("ACT", "ca dot %u con deu co hai -> hut manh xuong khoang. Co hai=%u", batchN, rtcHarmful);
#endif
    buzz(2000, 120);
    if (!USE_BIN_LEVEL && rtcBin >= BIN_CAPACITY) { binFull = true; tlog("ALERT", "khoang chua day"); buzz(1200, 600); enqueue(REC_ALERT, HARMFUL, 100, AL_BIN_FULL); }
  } else {
    for (uint8_t i = 0; i < batchN; i++) {
      bool ben = cs[i].cls == BENEFICIAL; if (ben) rtcBeneficial++;
      enqueue(REC_EVENT, ben ? BENEFICIAL : UNCERTAIN, cs[i].conf, AL_NONE);   // con có hại bị thả theo đợt ghi là "không chắc - thả"
    }
    openDoor(DOOR_OPEN_MS); sg = SG_RELEASE; sgAt = now;
    if (br.harmful) tlog("ACT", "dot co %u co loi, %u khong chac, %u tin cay thap -> THA CA DOT (%u con co hai se bi den du lai)", br.beneficial, br.uncertain, br.lowConf, br.harmful);
    else tlog("ACT", "tha %u con (co loi %u, khong chac %u). Co loi=%u", batchN, br.beneficial, br.uncertain + br.lowConf, rtcBeneficial);
    buzz(800, 250);
  }
}
static void stageTick(uint32_t now) {
  switch (sg) {
    case SG_OPEN: {
      const char* why = nullptr;
      if (!stageAllowed(&why)) { inlet.write(INLET_CLOSED_DEG); sg = SG_SHUT; tlog("STG", "dong cua vao (%s)", why); break; }
      if (waitN) {                                              // con chờ ngoài bay vào khi cửa mở lại
        uint8_t k = 0; while (k < waitN && batchN < BATCH_MAX) batchBen[batchN++] = waitQ[k++];
        for (uint8_t i = k; i < waitN; i++) waitQ[i - k] = waitQ[i];
        waitN -= k; sg = SG_GATHER; sgAt = now; tlog("STG", "%u con cho ngoai bay vao buong", k);
      }
      break;
    }
    case SG_SHUT:
      if (stageAllowed(nullptr)) { inlet.write(INLET_OPEN_DEG); sg = SG_REOPEN; sgAt = now; tlog("STG", "mo lai cua vao"); }
      break;
    case SG_GATHER:
      if (now - sgAt >= GATHER_MS || batchN >= BATCH_MAX) { inlet.write(INLET_CLOSED_DEG); sg = SG_CLOSING; sgAt = now; tlog("STG", "dong cua vao, phan loai %u con", batchN); }
      break;
    case SG_CLOSING: if (now - sgAt >= DOOR_MOVE_MS + CLASSIFY_MS) stageProcess(now); break;
    case SG_SUCK:    if (now - sgAt >= SUCK_MS) { fanOn = false; stageReopen(now); } break;
    case SG_RELEASE: if (now - sgAt >= DOOR_OPEN_MS) stageReopen(now); break;
    case SG_REOPEN:  if (now - sgAt >= DOOR_MOVE_MS) sg = SG_OPEN; break;
  }
}
#endif

static void handleSingle(int forced) {
  ModePolicy pol = policyFor(envMode, DAY_MIN_CONF);
  if (heater.active()) { skippedByMode++; tlog("ACT", "khoang dang say (%.0fC), dong kin - bo qua kich PIR", chamberC); return; }
  if (!pol.trapActive) {                                     // mưa / quá nóng: không xử lý (giọt mưa hay kích PIR giả)
    skippedByMode++; tlog("ACT", "che do %s: bo qua kich PIR (da bo qua %u lan) - muon thu bat/tha: chuyen sang NGAY hoac DEM", modeName(envMode), skippedByMode); return;
  }
  bool wantBeneficial = forced >= 0 ? forced == 1 : digitalRead(PIN_CAM_SWITCH) == HIGH;   // công tắc (hoặc dashboard) đóng vai "camera nhìn thấy gì"
  Features f = synthFeatures(rng, wantBeneficial);
  Classification c = classify(f);
  static const char* NAME[] = {"CO HAI", "CO LOI", "KHONG CHAC"};
  tlog("CAM", "size=%.1fmm rgb=(%u,%u,%u) -> %s (conf %u%%)", f.size_mm, f.r, f.g, f.b, NAME[c.cls], c.conf);

  bool release = (c.cls == BENEFICIAL) || (c.cls == UNCERTAIN && UNCERTAIN_RELEASES);
  if (!release && c.conf < pol.minTrapConf) {               // ban ngày: chưa đủ chắc chắn -> coi như không chắc, thả
    tlog("ACT", "ban ngay: tin cay %u%% < %u%% -> tha (bao ve ong/buom)", c.conf, pol.minTrapConf); c.cls = UNCERTAIN; release = true;
  }
  if (!release) {
    if (binFull) { tlog("ACT", "khoang day - bo qua"); return; }
    rtcHarmful++; rtcBin++; if (rtcAlive < 65535) rtcAlive++;
    fanOn = true; fanUntil = millis() + FAN_RUN_MS;
#if USE_BIN_LEVEL
    tlog("ACT", "hut + giu lai. Co hai=%u, khoang %u%%", rtcHarmful, binPct);
#else
    tlog("ACT", "hut + giu lai. Co hai=%u, khoang %u/%u", rtcHarmful, rtcBin, BIN_CAPACITY);
#endif
    buzz(2000, 120);
    enqueue(REC_EVENT, c.cls, c.conf, AL_NONE);
    if (!USE_BIN_LEVEL && rtcBin >= BIN_CAPACITY) { binFull = true; tlog("ALERT", "khoang chua day"); buzz(1200, 600); enqueue(REC_ALERT, c.cls, 100, AL_BIN_FULL); }
  } else {
    if (c.cls == BENEFICIAL) rtcBeneficial++;
    openDoor(DOOR_OPEN_MS);
    tlog("ACT", "tat UV + mo cua tha. Co loi=%u", rtcBeneficial);
    buzz(800, 250);
    enqueue(REC_EVENT, c.cls, c.conf, AL_NONE);
  }
  lastActivity = millis();
}

// ------------------------------------------------------------------ Pin & nguồn
static float readBatteryV() {
  float s[5];
  for (int i = 0; i < 5; i++) s[i] = (float)analogReadMilliVolts(PIN_VBAT_ADC);
  float mv = vbatEma.update(median5(s));                // trung vị 5 mẫu (loại gai) -> EMA (làm mượt)
#if SIM_BATTERY_POT
  return 3.0f + (mv / 3300.0f) * 1.2f;
#else
  return mv * VBAT_DIVIDER / 1000.0f;
#endif
}

static void goDeepSleep(uint32_t seconds, bool pirWake) {
  if (online()) { drain(255); mqtt.publish(topicStatus.c_str(), "{\"online\":false,\"sleep\":1}", true); mqtt.disconnect(); }
  tlog("SLEEP", "deep sleep %lus (PIR wake=%d), con %u ban ghi chua gui", (unsigned long)seconds, pirWake, (unsigned)rtcRing.size());
  Serial.flush();
  relay(PIN_RELAY_UV, false); relay(PIN_RELAY_FAN, false);
#if USE_HEATER
  relay(PIN_HEATER, false);
#endif
  esp_sleep_enable_timer_wakeup((uint64_t)seconds * 1000000ULL);
  if (pirWake) esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_PIR, 1);
  esp_deep_sleep_start();
}

static void senseTick() {
  vbat = readBatteryV();
  bool prevLow = lowBatt;
  if (!lowBatt && vbat < VBAT_LOW_ON) lowBatt = true;
  else if (lowBatt && vbat > VBAT_LOW_OFF) lowBatt = false;
  if (lowBatt && !prevLow) { buzz(1200, 600); tlog("ALERT", "pin yeu %.2fV (<%.2fV) -> che do tiet kiem, tat UV. Wokwi: keo bien tro len >=%.2fV de thoat", vbat, VBAT_LOW_ON, VBAT_LOW_OFF); enqueue(REC_ALERT, UNCERTAIN, 0, AL_LOW_BATT); }
  if (!lowBatt && prevLow) tlog("PWR", "pin phuc hoi %.2fV, thoat tiet kiem", vbat);

  if (vbat < VBAT_CRITICAL) { if (++critCount >= 3) { enqueue(REC_ALERT, UNCERTAIN, 0, AL_CRITICAL); goDeepSleep(SLEEP_WAKE_S, false); } }
  else critCount = 0;
}

static void actuatorsTick(uint32_t now) {
#if USE_BUZZER
  if (buzzUntil && (int32_t)(now - buzzUntil) >= 0) { ledcWriteTone(0, 0); buzzUntil = 0; }
#endif
  if (fanOn && (int32_t)(now - fanUntil) >= 0) fanOn = false;
  if (doorOpen && (int32_t)(now - doorUntil) >= 0) { door.write(SERVO_CLOSED_DEG); doorOpen = false; }

  bool nightOk = true;
#if UV_NIGHT_ONLY
  if (epochNow()) { time_t t = time(nullptr); struct tm tmv; localtime_r(&t, &tmv);
    nightOk = inWindow(tmv.tm_hour, UV_ON_HOUR, UV_OFF_HOUR); }
#endif
  ModePolicy pol = policyFor(envMode, DAY_MIN_CONF);            // ngày/đêm/mưa/nóng/lạnh quyết định có bật UV không
  bool uvWanted = uvUser && nightOk && pol.uv && !lowBatt && !binFull && !doorOpen && !heater.active();
  if (uvWanted != uvApplied) { uvApplied = uvWanted; tlog("UV", uvWanted ? "BAT" : "TAT"); }
  relay(PIN_RELAY_UV, uvApplied);
  if (fanOn && !pol.fan) { fanOn = false; tlog("FAN", "che do %s: tat quat", modeName(envMode)); }
  relay(PIN_RELAY_FAN, fanOn || heater.active());               // khi sấy: quạt đảo khí cho nhiệt đều trong khoang
#if USE_STAGING
  // Quạt hút NHẸ ở cổ phễu: đêm chạy liên tục; ngày/lạnh hút ngắt quãng khi pin dư; tắt khi cửa vào đóng
  bool intakeWanted = false;
  if ((sg == SG_OPEN || sg == SG_GATHER) && !lowBatt && pol.trapActive && !heater.active() && !binFull) {
    if (envMode == MODE_NIGHT) intakeWanted = true;
    else if (socFromVoltage(vbat) >= INTAKE_DAY_MIN_SOC) intakeWanted = (now % (INTAKE_DAY_ON_MS + INTAKE_DAY_OFF_MS)) < INTAKE_DAY_ON_MS;
  }
  if (intakeWanted != intakeOn) { intakeOn = intakeWanted; tlog("FAN", "quat hut nhe %s (%s)", intakeOn ? "BAT" : "TAT", modeName(envMode)); }
  digitalWrite(PIN_INTAKE_FAN, intakeOn ? HIGH : LOW);
#endif
  digitalWrite(PIN_LED_ALERT, (lowBatt || binFull) ? HIGH : LOW);

  // LED liên kết: sáng = online; nháy nhanh = offline đang đệm; nháy chậm = đang kết nối
  if (online()) digitalWrite(PIN_LED_LINK, HIGH);
  else if (!rtcRing.empty() || forcedOffline) digitalWrite(PIN_LED_LINK, (now / 150) & 1);
  else digitalWrite(PIN_LED_LINK, (now / 500) & 1);
}

static bool pressed(uint8_t pin, uint32_t& lastAt, uint32_t now) {      // nút nhấn: kéo lên, tác động mức thấp, chống dội 80 ms
  if (digitalRead(pin) == LOW && now - lastAt > 300) { delay(80); if (digitalRead(pin) == LOW) { lastAt = now; return true; } }
  return false;
}

// ------------------------------------------------------------------ setup / loop
void setup() {
  Serial.begin(115200);
  pinMode(PIN_PIR, INPUT); pinMode(PIN_CAM_SWITCH, INPUT);
  pinMode(PIN_BTN_OFFLINE, INPUT_PULLUP); pinMode(PIN_BTN_EMPTY, INPUT_PULLUP);
  pinMode(PIN_RELAY_UV, OUTPUT); pinMode(PIN_RELAY_FAN, OUTPUT);
  pinMode(PIN_LED_LINK, OUTPUT); pinMode(PIN_LED_ALERT, OUTPUT);
  relay(PIN_RELAY_UV, false); relay(PIN_RELAY_FAN, false);
  analogReadResolution(12);
#if USE_BIN_LEVEL
  pinMode(PIN_BIN_TRIG, OUTPUT); pinMode(PIN_BIN_ECHO, INPUT); digitalWrite(PIN_BIN_TRIG, LOW);
#endif
#if USE_ENV
  dht.setup(PIN_DHT, DHTesp::DHT22);
#endif
#if USE_HEATER
  pinMode(PIN_HEATER, OUTPUT); relay(PIN_HEATER, false);
#endif
  door.attach(PIN_SERVO, 500, 2400); door.write(SERVO_CLOSED_DEG);
#if USE_STAGING
  inlet.attach(PIN_INLET_SERVO, 500, 2400); inlet.write(INLET_OPEN_DEG);
  pinMode(PIN_INTAKE_FAN, OUTPUT); digitalWrite(PIN_INTAKE_FAN, LOW);
#endif
#if USE_BUZZER
  ledcSetup(0, 2000, 8); ledcAttachPin(PIN_BUZZER, 0); ledcWriteTone(0, 0);
#endif
#if USE_OLED
  Wire.begin(PIN_SDA, PIN_SCL); oledOk = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  if (oledOk) { oled.clearDisplay(); oled.setTextSize(1); oled.setTextColor(SSD1306_WHITE); oled.setCursor(0, 20); oled.println("Smart Insect Trap"); oled.println("Nhom 12 - HUIT"); oled.display(); }
  else tlog("OLED", "khong thay man hinh (bo qua)");
#endif

  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  if (rtcMagic != RTC_MAGIC) {                               // lần cấp nguồn đầu tiên
    rtcMagic = RTC_MAGIC; rtcSeq = 0; rtcBoot = (uint16_t)(esp_random() & 0xFFFF); rtcHarmful = rtcBeneficial = rtcBin = rtcAlive = rtcEntries = 0; rtcRing.init();
  }
  rtcBoot++;                                                 // MỖI lần khởi động/thức dậy là một "phiên" mới: uptime về 0 nên cloud cần mốc thời gian riêng cho phiên này
  binFull = !USE_BIN_LEVEL && rtcBin >= BIN_CAPACITY;
  binTick(); envTick(millis());                               // đo môi trường + khoang trước khi gửi bản ghi đầu tiên
  rng = Rng(esp_random());
  buildTopics();
  vbat = readBatteryV();
  if (autoInsectMs) tlog("BOOT", "TU THA CON TRUNG moi %lu ms (tat: go 'auto 0' trong Serial hoac AUTO_INSECT_MS 0 trong config.h)", (unsigned long)autoInsectMs);
  tlog("BOOT", "Smart Insect Trap %s | wake=%d | co hai=%u co loi=%u | ring=%u", DEVICE_ID, (int)cause, rtcHarmful, rtcBeneficial, (unsigned)rtcRing.size());
  if (cause == ESP_SLEEP_WAKEUP_EXT0) pendingPir = true;       // PIR đã đánh thức -> xử lý ngay, không để mất sự kiện

#if USE_TLS
  netClient.setInsecure();                                    // DEMO. Triển khai thật: netClient.setCACert(...) + cert thiết bị
#endif
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMessage);
  mqtt.setBufferSize(512);
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(3);
  WiFi.mode(WIFI_STA); WiFi.begin(WIFI_SSID, WIFI_PASS);
  lastActivity = millis();
  enqueue(REC_TELEMETRY, UNCERTAIN, 0, AL_NONE);               // telemetry đầu tiên ngay khi khởi động
}

void loop() {
  uint32_t now = millis();

  serialTick();
  if (pressed(PIN_BTN_OFFLINE, btnOffAt, now)) setOffline(!forcedOffline);
  if (pressed(PIN_BTN_EMPTY, btnEmptyAt, now)) {
    rtcBin = 0; rtcAlive = 0; if (!USE_BIN_LEVEL) binFull = false;
    tlog("BIN", USE_BIN_LEVEL ? "da do khoang chua (Wokwi: keo khoang cach HC-SR04 ve ~20 cm)" : "da do khoang chua"); lastActivity = now; }

  if (pendingPir || pirFilter.update(digitalRead(PIN_PIR) == HIGH, now)) { pendingPir = false; tlog("PIR", "phat hien"); handleInsect(); }
#if USE_STAGING
  stageTick(now);
#endif
  if (autoInsectMs && now - lastAutoInsect >= autoInsectMs) {     // chế độ thử: tự thả côn trùng, khỏi bấm PIR
    lastAutoInsect = now; bool ben = rng.next() % 100 < AUTO_BEN_PCT;
    tlog("PIR", "tu tha 1 con %s (auto)", ben ? "CO LOI" : "CO HAI"); handleInsect(ben ? 1 : 0);
  }

  if (now - lastSense >= SENSE_MS) { lastSense = now; senseTick(); envTick(now); binTick(); heatTick(now); }
  oledTick(now);
  if (now - lastTelemetry >= TELEMETRY_MS) { lastTelemetry = now; enqueue(REC_TELEMETRY, UNCERTAIN, 0, AL_NONE); }

  actuatorsTick(now);
  netTick(now);
  ackTimeoutTick(now);
  if (online()) drain(DRAIN_PER_LOOP);

#if ENABLE_IDLE_DEEP_SLEEP
  if (now - lastActivity > IDLE_SLEEP_S * 1000UL && !doorOpen && !fanOn && !heater.active() && !intakeOn && stageNow() == 0) goDeepSleep(SLEEP_WAKE_S, true);
#endif
  delay(2);
}
