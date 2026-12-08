// Mô phỏng trên máy tính: chạy NGUYÊN VĂN src/main.cpp với "phần cứng ảo" (thời gian, GPIO, Wi-Fi, MQTT ảo)
// và một kịch bản kiểm thử tích hợp. Dòng "MQTT> topic payload" là thứ broker nhận được.
//   make sim
#include <stdarg.h>
#include <map>
#include <string>
#include <vector>
#include "Arduino.h"
#include "WiFi.h"
#include "PubSubClient.h"
#include "ESP32Servo.h"
#include "esp_sleep.h"
#include "config.h"   // lấy TOPIC_ROOT, DEVICE_ID để "cloud ảo" trả ack đúng topic

static uint32_t g_ms = 0; static int g_pin[40]; static uint32_t g_adc = 2400;
// Môi trường ảo: ánh sáng/mưa (mV ADC), DHT22, khoảng cách siêu âm khoang chứa
static uint32_t g_ldrMv = 2800, g_rainMv = 0; static bool g_uvLeak = false; /* ánh đèn UV của bẫy rọi vào LDR */ float g_dhtT = 29.0f, g_dhtH = 78.0f; bool g_dhtOk = true; static float g_binCm = 20.0f;
static bool g_wifiWanted = false; static uint32_t g_wifiAt = 0; static int g_mode = 0; static bool g_mqttOn = false; static int g_servo = 0;
SerialClass Serial; EspClass ESP; WiFiClass WiFi;
uint32_t millis() { return g_ms; } void delay(uint32_t d) { g_ms += d; }
void pinMode(uint8_t p, uint8_t m) { if (m == INPUT_PULLUP) g_pin[p] = HIGH; }
void digitalWrite(uint8_t p, uint8_t v) { g_pin[p] = v; } int digitalRead(uint8_t p) { return g_pin[p]; }
uint32_t analogReadMilliVolts(uint8_t p) {
  uint32_t base = p == PIN_LDR ? (g_uvLeak && g_pin[PIN_RELAY_UV] == RELAY_ON_LEVEL ? (LDR_DARK_IS_LOW ? g_ldrMv + 1650 : g_ldrMv - 1650) : g_ldrMv) : p == PIN_RAIN_ADC ? g_rainMv : g_adc;
  int v = (int)base + (rand() % 21) - 10; return v < 0 ? 0 : (uint32_t)v; }
void delayMicroseconds(uint32_t) {}
unsigned long pulseIn(uint8_t, uint8_t, unsigned long) { return (unsigned long)(g_binCm * 58.0f); } void analogReadResolution(int) {}
uint32_t esp_random() { static uint32_t s = 99; s = s * 1664525u + 1013904223u; return s; }
void configTime(long, int, const char*, const char*) {}
int WiFiClass::status() { return (g_wifiWanted && g_ms >= g_wifiAt && g_mode) ? WL_CONNECTED : WL_DISCONNECTED; }
void WiFiClass::begin(const char*, const char*) { g_wifiWanted = true; g_wifiAt = g_ms + 800; }
void WiFiClass::disconnect(bool) { g_wifiWanted = false; g_mqttOn = false; } void WiFiClass::mode(int m) { g_mode = m; if (!m) { g_wifiWanted = false; g_mqttOn = false; } }
int WiFiClass::RSSI() { return -58; }
static void (*g_cb)(char*, byte*, unsigned int) = nullptr;
// "Cloud ảo": khi bật g_cloudAck, mỗi bản ghi thiết bị publish sẽ được trả ack ở lần loop() kế tiếp (g_dropAcks=true: ack bị mất trên đường)
static bool g_cloudAck = false, g_dropAcks = false; static std::vector<std::string> g_acks; static int g_publishes = 0; static int g_alertCount[16];
PubSubClient& PubSubClient::setCallback(void (*cb)(char*, byte*, unsigned int)) { g_cb = cb; return *this; }
bool PubSubClient::connect(const char*, const char*, const char*, const char*, uint8_t, boolean, const char*, boolean) { if (WiFi.status() != WL_CONNECTED) return false; g_mqttOn = true; return true; }
bool PubSubClient::connected() { return g_mqttOn && WiFi.status() == WL_CONNECTED; } void PubSubClient::disconnect() { g_mqttOn = false; } int PubSubClient::state() { return -2; }
bool PubSubClient::subscribe(const char*, uint8_t) { return true; } bool PubSubClient::loop() {
  if (!g_acks.empty() && g_cb && connected()) { std::vector<std::string> a; a.swap(g_acks); static std::string t = std::string(TOPIC_ROOT) + "/" + DEVICE_ID + "/ack";
    for (auto& s : a) { std::vector<char> tp(t.begin(), t.end()); tp.push_back(0); g_cb(tp.data(), (byte*)s.data(), (unsigned)s.size()); } }
  return true; }
bool PubSubClient::publish(const char* t, const char* p, boolean) { if (!connected()) return false; printf("MQTT> %u %s %s\n", g_ms, t, p);
  std::string ts(t); bool rec = ts.size() > 6 && (ts.find("/telemetry") != std::string::npos || ts.find("/event") != std::string::npos || ts.find("/alert") != std::string::npos);
  if (ts.find("/alert") != std::string::npos) { const char* a = strstr(p, "\"a\":"); if (a) { int c = atoi(a + 4); if (c >= 0 && c < 16) g_alertCount[c]++; } }
  if (rec) { g_publishes++; if (g_cloudAck && !g_dropAcks) { int bo = 0, s = 0; const char* a = strstr(p, "\"bo\":"); const char* b = strstr(p, "\"s\":"); if (a) bo = atoi(a + 5); if (b) s = atoi(b + 4);
      char buf[48]; snprintf(buf, sizeof buf, "{\"bo\":%d,\"s\":%d}", bo, s); g_acks.push_back(buf); } }
  return true; }
bool PubSubClient::publish(const char*, const uint8_t*, unsigned int, boolean) { return connected(); }
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() { return 0; } void esp_sleep_enable_timer_wakeup(uint64_t) {} void esp_sleep_enable_ext0_wakeup(gpio_num_t, int) {} void esp_deep_sleep_start() { printf("(deep sleep)\n"); }
void Servo::attach(int, int, int) {} void Servo::write(int a) { g_servo = a; }

// Giờ ảo cố định (11:06 UTC ngày 2026-11-18 + thời gian mô phỏng) -> kết quả không phụ thuộc giờ chạy test
#include <time.h>
static time_t sim_time(time_t* o) { time_t t = (time_t)1795000000 + g_ms / 1000; if (o) *o = t; return t; }
#define time sim_time
// SerialClass::printf trong shim in ra stdout kèm tiền tố
#include "../src/main.cpp"
#undef time

static void run(uint32_t ms) { uint32_t end = g_ms + ms; while (g_ms < end) { loop(); } }
static void pulsePir(bool beneficial) { g_pin[PIN_CAM_SWITCH] = beneficial ? HIGH : LOW; g_pin[PIN_PIR] = HIGH; run(200); g_pin[PIN_PIR] = LOW; }
static void press(int pin) { g_pin[pin] = LOW; run(100); g_pin[pin] = HIGH; }
static void note(const char* s) { printf("\n===== %s =====\n", s); }

static int g_fail = 0;
#define EXPECT(c, msg) do { if (c) printf("  OK : %s\n", msg); else { printf("  FAIL: %s\n", msg); g_fail++; } } while (0)

// Kịch bản xác nhận (ack) từ cloud:  ./sim_host ack
static int ackScenarios() {
  for (int i = 0; i < 40; i++) g_pin[i] = LOW;
  g_pin[PIN_BTN_OFFLINE] = HIGH; g_pin[PIN_BTN_EMPTY] = HIGH;
  setup(); autoInsectMs = 0; /* kịch bản tự điều khiển côn trùng */
  note("A1. Cloud co ack: ban ghi chi bi xoa khi duoc xac nhan"); g_cloudAck = true; run(15000);
  EXPECT(ackSeen, "thiet bi da nhan ack tu cloud -> bat che do giu ban ghi toi khi duoc ack");
  EXPECT(rtcRing.size() <= 1, "vong dem gan nhu trong khi cloud ack deu");
  note("A2. Ack bi mat tren duong: ban ghi phai duoc GIU va GUI LAI, khong mat"); g_dropAcks = true;
  pulsePir(false); run(3500); pulsePir(false); run(2000);   /* buồng chờ: gom 0,8 s + đóng/phân loại 0,6 s rồi mới có bản ghi */
  uint32_t seqNow = rtcSeq; size_t held = rtcRing.size(); int pubBefore = g_publishes;
  printf("(dang giu %u ban ghi chua ack, seq=%lu)\n", (unsigned)held, (unsigned long)seqNow);
  EXPECT(held >= 2, "ban ghi chua ack van nam trong vong dem (khong bi xoa som)");
  run(ACK_TIMEOUT_MS + 1500);
  EXPECT(g_publishes > pubBefore, "het thoi gian cho ack -> gui lai");
  note("A3. Ack tro lai: vong dem duoc don sach theo thu tu"); g_dropAcks = false; run(ACK_TIMEOUT_MS * 2 + 3000);
  EXPECT(rtcRing.size() <= 1, "co ack -> da xoa het ban ghi cu");
  EXPECT(ackSeen, "van o che do ack");
  note("A4. Cloud bien mat han: sau vai lan khong ack thi quay ve che do gui xong la xoa"); g_cloudAck = false;
  pulsePir(false); run(ACK_TIMEOUT_MS * (ACK_MAX_FAILS + 1) + 6000);
  EXPECT(!ackSeen, "khong con cloud ack -> tu quay ve kieu gui xong la xoa (khong gui lap mai)");
  EXPECT(rtcRing.size() <= 1, "vong dem khong bi day len khi khong co cloud");
  printf("\n%s: %d loi\n", g_fail ? "ACK THAT BAI" : "ACK DAT", g_fail);
  return g_fail ? 1 : 0;
}

// Ánh sáng/mưa theo % (đổi sang mV giống Wokwi: LDR tối = điện áp CAO; mưa điện áp cao = ướt)
static void setLight(int pct) { g_ldrMv = (uint32_t)((LDR_DARK_IS_LOW ? pct : 100 - pct) * 33); }
static void setRain(int pct)  { g_rainMv = (uint32_t)(pct * 33); }
static int  harmNow() { return rtcHarmful; }

static void sendCmd(const char* js) { std::string t = topicCmd.c_str(); std::vector<char> tp(t.begin(), t.end()); tp.push_back(0); onMessage(tp.data(), (byte*)js, (unsigned)strlen(js)); }

// Kịch bản thời tiết:  ./sim_host weather
static int weatherScenarios() {
  for (int i = 0; i < 40; i++) g_pin[i] = LOW;
  g_pin[PIN_BTN_OFFLINE] = HIGH; g_pin[PIN_BTN_EMPTY] = HIGH;
  setLight(85); setRain(0); g_dhtT = 31; g_dhtH = 65;
  setup(); autoInsectMs = 0; /* kịch bản tự điều khiển côn trùng */ heatAuto = false;                                     // kịch bản này chỉ xét thời tiết; sấy có kịch bản riêng (make simheat)
  run(3000);
  note("W1. BAN NGAY nang (anh sang 85%, 31C): UV tat, chi hut con co hai khi chac chan");
  EXPECT(envMode == MODE_DAY, "che do NGAY"); EXPECT(!uvApplied, "UV tat ban ngay");
  int h0 = harmNow(); for (int i = 0; i < 6; i++) { pulsePir(false); run(3300); }
  printf("(ban ngay: 6 con co hai bay vao -> hut %d con, con lai tha vi chua du chac chan)\n", harmNow() - h0);
  h0 = harmNow(); pulsePir(true); bool opened = doorOpen; run(4000);
  EXPECT(harmNow() == h0 && opened, "ong/buom ban ngay: khong hut, mo cua tha");

  note("W2. CHANG VANG -> DEM (anh sang 85% -> 40% -> 10%)");
  setLight(40); run(3000); EXPECT(envMode == MODE_DAY, "40% (vung tre) -> chua doi che do");
  setLight(10); run(3000); EXPECT(envMode == MODE_NIGHT, "10% -> DEM"); EXPECT(uvApplied, "UV bat ban dem");
  h0 = harmNow(); for (int i = 0; i < 6; i++) { pulsePir(false); run(3300); }
  printf("(ban dem: 6 con co hai bay vao -> hut %d con)\n", harmNow() - h0);
  EXPECT(harmNow() - h0 >= 5, "ban dem hut gan het con co hai");

  note("W3. Den UV sang lam LDR 'thay sang' 60% - bay chi do luc tat UV 40 ms nen khong tuong la ban ngay");
  // mô phỏng: khi relay UV đang bật, LDR đọc thêm 50% (thành ~60%); khi UV tắt đọc 10% (trời vẫn tối)
  setLight(10); g_uvLeak = true; run(LDR_BLANK_EVERY_MS * 3 + 2000);
  EXPECT(envMode == MODE_NIGHT && uvApplied, "van DEM, UV van bat sau 3 lan do (khong tu tat/bat lien tuc)");
  EXPECT(lightPct < LDR_DARK_PCT, "anh sang do duoc la cua troi (<30%), khong phai cua den UV");

  g_uvLeak = false;
  note("W4. TROI MUA (cam bien mua 75%): tat UV + quat, bo qua kich PIR (giot mua kich gia)");
  setRain(75); run(2000);
  EXPECT(envMode == MODE_RAIN, "che do MUA"); EXPECT(!uvApplied, "UV tat khi mua");
  h0 = harmNow(); uint16_t sk = skippedByMode; pulsePir(false); run(3300); pulsePir(false); run(3300);
  EXPECT(harmNow() == h0 && skippedByMode == sk + 2, "kich PIR khi mua bi bo qua, khong hut");
  EXPECT(!fanOn, "quat khong chay khi mua");

  note("W5. TANH MUA: phai kho lien tuc 30 s moi hoat dong lai");
  setRain(10); run(15000); EXPECT(envMode == MODE_RAIN, "kho 15 s -> van MUA (mach/quat con uot)");
  run(DRY_HOLD_MS); EXPECT(envMode == MODE_NIGHT && uvApplied, "kho du 30 s -> ve DEM, bat UV lai");

  note("W6. NANG NONG 42C (ban ngay): giam tai, bao canh bao qua nhiet");
  setLight(90); g_dhtT = 42; run(4000);
  EXPECT(envMode == MODE_HOT, "che do NONG"); EXPECT(!uvApplied && !fanOn, "UV + quat tat");
  g_dhtT = 38; run(4000); EXPECT(envMode == MODE_HOT, "38C (tre) -> van NONG");
  g_dhtT = 35; run(4000); EXPECT(envMode == MODE_DAY, "35C -> het NONG, ve NGAY");

  note("W7. DEM LANH 13C: con trung it bay -> tat UV tiet kiem pin, van xu ly neu co con vao");
  setLight(8); g_dhtT = 13; run(4000);
  EXPECT(envMode == MODE_COLD && !uvApplied, "che do LANH, UV tat");
  h0 = harmNow(); pulsePir(false); run(3300); EXPECT(harmNow() == h0 + 1, "con co hai vao van bi hut");

  note("W8. DHT22 hong: bo qua luat nhiet do, van chay theo anh sang/mua");
  g_dhtOk = false; run(4000);
  EXPECT(envMode == MODE_NIGHT, "DHT loi -> theo anh sang (DEM)"); EXPECT(flagsNow() & F_SENSOR_ERR, "co bao loi cam bien");
  g_dhtOk = true; g_dhtT = 27; run(4000);

  note("W9. Khoang chua day dan (sieu am 20 cm -> 4 cm)");
  for (float cm = 20; cm >= 3 && !binFull; cm -= 1.5f) { g_binCm = cm; run(1200); }
  EXPECT(binFull, "khoang >= 85% -> bao day"); run(2000); EXPECT(!uvApplied, "khoang day -> tat UV");
  h0 = harmNow(); pulsePir(false); run(3300); EXPECT(harmNow() == h0, "khoang day -> khong hut them");
  press(PIN_BTN_EMPTY); g_binCm = 19.5f; run(3000);
  EXPECT(!binFull && uvApplied, "do khoang -> hoat dong lai");

  note("W10. CHINH THOI TIET TU DASHBOARD (lenh sim_env), cam bien that dang bao: sang, kho, 27C");
  setLight(85); setRain(0); g_dhtT = 27; run(LDR_BLANK_EVERY_MS + 2000);
  sendCmd("{\"cmd\":\"sim_env\",\"lx\":8,\"rn\":0,\"tc\":27,\"hu\":85}"); run(1500);
  EXPECT(envMode == MODE_NIGHT, "dashboard chon DEM -> bay chuyen DEM du LDR dang sang");
  sendCmd("{\"cmd\":\"sim_env\",\"lx\":20,\"rn\":80,\"tc\":25,\"hu\":97}"); run(1500);
  EXPECT(envMode == MODE_RAIN, "dashboard chon MUA -> MUA");
  sendCmd("{\"cmd\":\"sim_env\",\"lx\":95,\"rn\":0,\"tc\":42,\"hu\":40}"); run(DRY_HOLD_MS + 2000);
  EXPECT(envMode == MODE_HOT, "dashboard chon NONG 42C -> (sau khi kho) NONG");
  g_dhtOk = false; sendCmd("{\"cmd\":\"sim_env\",\"tc\":13,\"hu\":80}"); run(1500);
  EXPECT(envMode == MODE_COLD && !(flagsNow() & F_SENSOR_ERR), "DHT hong nhung dashboard dat 13C -> LANH, khong bao loi");
  note("W11. Dashboard: tanh mua thi chay lai NGAY (khong cho 30 s); tha thu con trung tu dashboard");
  sendCmd("{\"cmd\":\"sim_env\",\"lx\":8,\"rn\":80,\"tc\":27,\"hu\":95}"); run(1500); EXPECT(envMode == MODE_RAIN, "MUA");
  sendCmd("{\"cmd\":\"sim_env\",\"lx\":8,\"rn\":0,\"tc\":27,\"hu\":85}"); run(1500); EXPECT(envMode == MODE_NIGHT, "dashboard tanh mua -> DEM ngay");
  { uint16_t h0 = rtcHarmful, b0 = rtcBeneficial;
    sendCmd("{\"cmd\":\"insect\",\"b\":0}"); run(3300); sendCmd("{\"cmd\":\"insect\",\"b\":1}"); run(3300);
    EXPECT(rtcHarmful == h0 + 1, "tha 1 con co hai tu dashboard -> bi hut"); EXPECT(rtcBeneficial == b0 + 1, "tha 1 con co loi tu dashboard -> duoc tha"); }
  note("W12. Tu tha con trung moi 3 s (lenh auto_insect), roi tat");
  { uint16_t t0 = rtcHarmful + rtcBeneficial; uint16_t s0 = skippedByMode;
    sendCmd("{\"cmd\":\"auto_insect\",\"ms\":3000}"); run(30500);
    int got = (rtcHarmful + rtcBeneficial) - t0; printf("(30 s: %d con duoc xu ly, %u bi bo qua)\n", got, skippedByMode - s0);
    EXPECT(got >= 6, "30 s tu tha ~10 con, phan lon duoc xu ly (ban dem)");
    sendCmd("{\"cmd\":\"auto_insect\",\"ms\":0}"); run(8000); /* xử lý nốt đợt đang trong buồng + con chờ ngoài */ uint16_t t1 = rtcHarmful + rtcBeneficial; run(10000);
    EXPECT(rtcHarmful + rtcBeneficial == t1, "tat -> khong tha nua"); }
  note("S1. BUONG CHO: 3 con co hai bay vao lien tiep -> gom 1 dot, dong cua vao, hut ca dot");
  sendCmd("{\"cmd\":\"sim_env\",\"lx\":8,\"rn\":0,\"tc\":27,\"hu\":85}"); run(2000);
  EXPECT(intakeOn, "ban dem: quat hut nhe chay lien tuc keo con trung vao phieu");
  { uint16_t h0 = rtcHarmful, e0 = rtcEntries;
    for (int i = 0; i < 3; i++) { sendCmd("{\"cmd\":\"insect\",\"b\":0}"); run(150); }
    EXPECT(sg == SG_GATHER && batchN == 3, "3 con trong buong (dang gom)");
    run(900); EXPECT(sg == SG_CLOSING || sg == SG_SUCK, "het thoi gian gom -> dong cua vao");
    EXPECT(!intakeOn || sg == SG_CLOSING, "cua vao dong -> tat quat hut nhe");
    run(3000); EXPECT(rtcHarmful == h0 + 3 && rtcEntries == e0 + 3 && sg == SG_OPEN, "hut ca dot 3 con, mo lai cua vao"); }
  note("S2. BUONG CHO: dot lan 1 con co loi -> tha ca dot (bao ve con co loi)");
  { uint16_t h0 = rtcHarmful, b0 = rtcBeneficial;
    sendCmd("{\"cmd\":\"insect\",\"b\":0}"); run(100); sendCmd("{\"cmd\":\"insect\",\"b\":1}"); run(100); sendCmd("{\"cmd\":\"insect\",\"b\":0}");
    run(1500); EXPECT(doorOpen && rtcHarmful == h0 && rtcBeneficial == b0 + 1, "co con co loi trong dot -> mo cua tha, khong hut con nao"); run(4000); }
  note("S3. BUONG CHO: con den luc cua vao dang dong -> cho ngoai, vao o dot sau (khong mat)");
  { uint16_t h0 = rtcHarmful;
    sendCmd("{\"cmd\":\"insect\",\"b\":0}"); run(1000);                 // đợt 1 đang đóng cửa / phân loại
    sendCmd("{\"cmd\":\"insect\",\"b\":0}"); sendCmd("{\"cmd\":\"insect\",\"b\":0}");
    EXPECT(waitN == 2, "2 con cho ngoai cua vao"); run(8000);
    EXPECT(waitN == 0 && rtcHarmful == h0 + 3, "cua mo lai -> 2 con vao dot sau, ca 3 con deu bi hut"); }
  note("S4. BAN NGAY: quat hut nhe chay ngat quang khi pin du");
  sendCmd("{\"cmd\":\"sim_env\",\"lx\":85,\"rn\":0,\"tc\":31,\"hu\":65}"); run(1500);
  { int onCnt = 0, offCnt = 0; for (int i = 0; i < 40; i++) { run(1000); if (intakeOn) onCnt++; else offCnt++; }
    printf("(40 s ban ngay: quat nhe chay %d s, nghi %d s)\n", onCnt, offCnt);
    EXPECT(onCnt >= 15 && offCnt >= 15, "ban ngay hut ngat quang ~20 s chay / 20 s nghi"); }
  sendCmd("{\"cmd\":\"sim_env\",\"lx\":20,\"rn\":80,\"tc\":25,\"hu\":95}"); run(1500);
  EXPECT(sg == SG_SHUT && !intakeOn, "mua -> dong cua vao, tat quat hut nhe");
  sendCmd("{\"cmd\":\"sim_env\",\"lx\":85,\"rn\":0,\"tc\":27,\"hu\":65}"); run(1500);
  EXPECT(sg == SG_OPEN || sg == SG_REOPEN, "tanh -> mo lai cua vao");
  g_dhtOk = true; sendCmd("{\"cmd\":\"sim_env_off\"}"); run(LDR_BLANK_EVERY_MS + 4000);
  EXPECT(envMode == MODE_DAY, "sim_env_off -> quay ve cam bien that (sang, kho, 27C = NGAY)");

  printf("\n%s: %d loi\n", g_fail ? "THOI TIET THAT BAI" : "THOI TIET DAT", g_fail);
  return g_fail ? 1 : 0;
}

static int alertsSeen(int code) { return g_alertCount[code]; }

// Kịch bản sấy diệt theo mẻ:  ./sim_host heat
static int heatScenarios() {
  for (int i = 0; i < 40; i++) g_pin[i] = LOW;
  g_pin[PIN_BTN_OFFLINE] = HIGH; g_pin[PIN_BTN_EMPTY] = HIGH;
  setLight(8); setRain(0); g_dhtT = 27; g_dhtH = 85; g_adc = 2400;
  setup(); autoInsectMs = 0; /* kịch bản tự điều khiển côn trùng */ run(3000);
  note("H1. BAN DEM: bat 8 con co hai vao khoang - chua say (dem khong co nang, pin khong du du)");
  for (int i = 0; i < 8; i++) { pulsePir(false); g_binCm -= 0.3f; run(3300); }
  printf("(con song trong khoang: %u)\n", rtcAlive);
  EXPECT(rtcAlive >= 6, "khoang co con song"); EXPECT(!heater.active(), "ban dem khong say");
  note("H2. SANG -> TRUA NANG: tu dong say ca me (nung -> giu 60C du 20 s -> xong)");
  setLight(85); g_dhtT = 33; int done0 = alertsSeen(AL_KILL_DONE);
  run(LDR_BLANK_EVERY_MS + 3000);                                // UV đang sáng: ánh sáng chỉ được đo mỗi 10 s (lúc tắt UV 40 ms) EXPECT(heater.active() && digitalRead(PIN_HEATER) == HIGH, "ngay nang + co con song + pin du -> bat say");
  EXPECT(!uvApplied, "dang say -> UV tat");
  float peak = 0; bool reached = false; uint32_t t0 = millis();
  while (heater.active() && millis() - t0 < 200000) { run(1000); if (chamberC > peak) peak = chamberC; if (heater.state() == HEAT_HOLDING) reached = true; }
  printf("(khoang nong toi da %.1fC, mat %lus)\n", peak, (unsigned long)((millis() - t0) / 1000));
  EXPECT(reached, "khoang dat 60C"); EXPECT(peak < HEAT_CUTOFF_C, "khong cham nguong ngat khan");
  EXPECT(rtcAlive == 0, "xong: so con song = 0"); EXPECT(alertsSeen(AL_KILL_DONE) == done0 + 1, "gui thong bao 'say xong' len cloud");
  EXPECT(digitalRead(PIN_HEATER) == LOW, "tat tam suoi");
  note("H3. Con trung vao TRONG LUC say -> bo qua (khoang dong kin, dang nong)");
  pulsePir(false); g_dhtT = 33; run(4000);
  int a0 = rtcAlive; sendCmd("{\"cmd\":\"sterilize\"}"); run(2000);
  EXPECT(heater.active(), "lenh 'say ngay' tu dashboard -> bat dau say");
  uint16_t h0 = rtcHarmful, sk = skippedByMode; pulsePir(false); run(3300);
  EXPECT(rtcHarmful == h0 && skippedByMode == sk + 1, "dang say: khong hut them con moi");
  while (heater.active()) run(1000);
  printf("(me say thu hai xong, truoc do co %d con)\n", a0);
  note("H4. Vua say xong, co con moi -> chua say lai ngay (toi thieu 3 phut giua 2 me, thuc te 20 gio)");
  pulsePir(false); run(4000);
  EXPECT(rtcAlive >= 1 && !heater.active(), "co con song nhung chua den luot -> cho");
  run(HEAT_MIN_INTERVAL_MS); EXPECT(heater.active(), "het khoang cach -> say me moi");
  note("H5. Dang say thi MUA -> huy ngay, tat suoi");
  run(5000); setRain(80); run(3000);
  EXPECT(!heater.active() && digitalRead(PIN_HEATER) == LOW, "mua -> huy say");
  EXPECT(rtcAlive >= 1, "con chua diet duoc giu lai cho lan sau");
  setRain(0); run(DRY_HOLD_MS + 3000);
  note("H6. Pin yeu (khoang 3.6 V) -> khong say du ban ngay");
  run(HEAT_MIN_INTERVAL_MS); while (heater.active()) run(1000);
  pulsePir(false); run(4000); g_adc = 1600; run(12000); run(HEAT_MIN_INTERVAL_MS);
  printf("(pin %.2fV = %u%%)\n", vbat, socFromVoltage(vbat));
  EXPECT(!heater.active(), "pin < 50% -> khong say");
  g_adc = 2400; run(15000); EXPECT(heater.active(), "pin hoi phuc -> say");
  printf("\n%s: %d loi\n", g_fail ? "SAY THAT BAI" : "SAY DAT", g_fail);
  return g_fail ? 1 : 0;
}

int main(int argc, char** argv) {
  if (argc > 1 && !strcmp(argv[1], "ack")) return ackScenarios();
  if (argc > 1 && !strcmp(argv[1], "heat")) return heatScenarios();
  if (argc > 1 && !strcmp(argv[1], "weather")) return weatherScenarios();
  for (int i = 0; i < 40; i++) g_pin[i] = LOW;
  g_pin[PIN_BTN_OFFLINE] = HIGH; g_pin[PIN_BTN_EMPTY] = HIGH;
  setLight(10);                                                 // kịch bản chính chạy BAN ĐÊM (giờ hoạt động chính của bẫy)
  setup(); autoInsectMs = 0; /* kịch bản tự điều khiển côn trùng */
  note("1. Khoi dong, ket noi Wi-Fi + MQTT"); run(6000);
  note("2. PIR: con trung CO HAI (camera ao = muoi/ruoi)"); pulsePir(false); run(8000);
  note("3. PIR: con trung CO LOI (camera ao = ong/buom)"); pulsePir(true); run(6000);
  note("4. Bam nut MAT MANG, 3 con co hai + 1 co loi xay ra khi offline"); press(PIN_BTN_OFFLINE); run(2000);
  pulsePir(false); run(4000); pulsePir(false); run(4000); pulsePir(true); run(4000); pulsePir(false); run(4000);
  printf("(ring buffer dang giu %u ban ghi)\n", (unsigned)rtcRing.size());
  note("5. Bam nut lai: tu dong dong bo"); press(PIN_BTN_OFFLINE); run(12000);
  printf("(ring buffer con %u ban ghi)\n", (unsigned)rtcRing.size());
  note("6. Pin yeu (Vbat ~3.45V)"); g_adc = 1250; run(12000);
  note("7. Pin phuc hoi (Vbat ~3.9V)"); g_adc = 2500; run(30000);
  note("8. Khoang day dan: moi con hut vao muc xac cao them (sieu am 20 cm -> 4 cm)"); g_pin[PIN_CAM_SWITCH] = LOW;
  for (int i = 0; i < 40 && !binFull; i++) { pulsePir(false); g_binCm -= 1.0f; run(3300); }
  run(3000);
  note("9. Do khoang"); press(PIN_BTN_EMPTY); g_binCm = 20.0f; run(3000);
  printf("\nKET THUC: co hai=%u co loi=%u khoang=%u%% seq=%lu\n", rtcHarmful, rtcBeneficial, binPct, (unsigned long)rtcSeq);
  return 0;
}
