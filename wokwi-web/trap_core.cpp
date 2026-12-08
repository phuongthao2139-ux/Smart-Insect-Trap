#include "trap_core.h"
#include <stdio.h>
#include <math.h>

namespace trap {

static float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

Classification classify(const Features& f, float band) {
  // 1) điểm kích thước: <=2mm -> -1 (muỗi, ruồi nhỏ) ... >=14mm -> +1 (ong, bướm)
  float sizeScore = clampf((f.size_mm - 8.0f) / 6.0f, -1.0f, 1.0f);
  // 2) điểm màu: độ bão hoà S = (max-min)/max. Ong/bướm vàng-cam sặc sỡ (S cao), muỗi/ruồi xám-nâu (S thấp)
  uint8_t mx = f.r > f.g ? (f.r > f.b ? f.r : f.b) : (f.g > f.b ? f.g : f.b);
  uint8_t mn = f.r < f.g ? (f.r < f.b ? f.r : f.b) : (f.g < f.b ? f.g : f.b);
  float sat = mx ? (float)(mx - mn) / (float)mx : 0.0f;
  float colorScore = clampf((sat - 0.45f) / 0.30f, -1.0f, 1.0f);
  float score = 0.6f * sizeScore + 0.4f * colorScore;

  Classification c;
  c.score = score;
  float a = fabsf(score);
  c.conf = (uint8_t)(a >= 1.0f ? 100 : (int)(a * 100.0f + 0.5f));
  if (score >= band)       c.cls = BENEFICIAL;
  else if (score <= -band) c.cls = HARMFUL;
  else                     c.cls = UNCERTAIN;
  return c;
}

Features synthFeatures(Rng& g, bool ben, uint8_t ambPct) {
  Features f;
  if ((g.next() % 100) < ambPct) {                       // mẫu nhập nhằng: cỡ trung bình, màu trung gian
    f.size_mm = g.f(6.5f, 10.0f);
    float r = g.f(150, 210), sat = g.f(0.30f, 0.55f);
    f.r = (uint8_t)r; f.g = (uint8_t)(r * g.f(0.75f, 0.9f)); f.b = (uint8_t)(r * (1.0f - sat));
  } else if (ben) {                                       // ong/bướm: lớn, vàng-cam sặc sỡ
    f.size_mm = g.f(9.0f, 18.0f);
    float r = g.f(200, 255);
    f.r = (uint8_t)r; f.g = (uint8_t)(r * g.f(0.55f, 0.85f)); f.b = (uint8_t)(r * g.f(0.05f, 0.30f));
  } else {                                                // muỗi/ruồi: nhỏ, xám-nâu tối
    f.size_mm = g.f(2.0f, 7.0f);
    float r = g.f(60, 110);
    f.r = (uint8_t)r; f.g = (uint8_t)(r * g.f(0.85f, 0.97f)); f.b = (uint8_t)(r * g.f(0.75f, 0.95f));
  }
  return f;
}

uint8_t socFromVoltage(float v) {
  static const float V[]   = {3.00f, 3.30f, 3.50f, 3.60f, 3.70f, 3.80f, 3.95f, 4.10f, 4.20f};
  static const float P[]   = {0,     3,     12,    25,    40,    55,    75,    90,    100};
  const int n = sizeof(V) / sizeof(V[0]);
  if (v <= V[0]) return 0;
  if (v >= V[n - 1]) return 100;
  for (int i = 1; i < n; i++) {
    if (v <= V[i]) {
      float t = (v - V[i - 1]) / (V[i] - V[i - 1]);
      return (uint8_t)(P[i - 1] + t * (P[i] - P[i - 1]) + 0.5f);
    }
  }
  return 100;
}

float median3(float a, float b, float c) {
  if (a > b) { float t = a; a = b; b = t; }
  if (b > c) { b = c; }
  return a > b ? a : b;
}

float median5(const float* x) {
  float t[5];
  for (int i = 0; i < 5; i++) t[i] = x[i];
  for (int i = 1; i < 5; i++) { float k = t[i]; int j = i - 1; while (j >= 0 && t[j] > k) { t[j + 1] = t[j]; j--; } t[j + 1] = k; }
  return t[2];
}

bool PirFilter::update(bool rawHigh, uint32_t now) {
  if (!rawHigh) { wasHigh_ = false; return false; }
  if (!wasHigh_) { wasHigh_ = true; highSince_ = now; armed_ = true; }
  if (!armed_) return false;
  if ((uint32_t)(now - highSince_) < confirm_) return false;          // chưa đủ thời gian xác nhận -> coi là gai nhiễu
  if (haveEvt_ && (uint32_t)(now - lastEvt_) < lockout_) { armed_ = false; return false; }  // đang trong thời gian khoá
  armed_ = false; haveEvt_ = true; lastEvt_ = now;
  return true;
}

int encodeJson(const Record& r, const char* id, bool replayed, char* out, size_t cap) {
  int t = r.temp_dC < 0 ? -r.temp_dC : r.temp_dC, ct = r.chamber_dC < 0 ? -r.chamber_dC : r.chamber_dC;
  int n = snprintf(out, cap,
    "{\"d\":\"%s\",\"s\":%lu,\"t\":%lu,\"u\":%lu,\"k\":%u,\"c\":%u,\"cf\":%u,\"a\":%u,"
    "\"h\":%u,\"n\":%u,\"bn\":%u,\"v\":%u.%02u,\"p\":%u,\"fl\":%u,\"r\":%d,\"dr\":%u,\"bo\":%u,\"bf\":%u,"
    "\"tc\":%s%d.%d,\"hu\":%u,\"lx\":%u,\"rn\":%u,\"md\":%u,\"bp\":%u,\"ct\":%s%d.%d,\"hs\":%u,\"al\":%u,"
    "\"en\":%u,\"sg\":%u,\"in\":%u,\"wt\":%u}",
    id, (unsigned long)r.seq, (unsigned long)r.ts, (unsigned long)r.uptime_s, r.type, r.cls, r.conf, r.alert,
    r.harmful, r.beneficial, r.bin, r.vbat_mv / 1000, (r.vbat_mv % 1000) / 10, r.soc, r.flags, (int)r.rssi, r.dropped, r.boot,
    replayed ? 1 : 0, r.temp_dC < 0 ? "-" : "", t / 10, t % 10, r.hum, r.light, r.rain, r.mode, r.binPct,
    r.chamber_dC < 0 ? "-" : "", ct / 10, ct % 10, r.heat, r.alive, r.entries, r.stage, r.intake, r.waiting);
  return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

// ---- protobuf wire format: tag=(field<<3)|wiretype, varint (wiretype 0). Trường = 0 được bỏ qua (proto3).
static size_t putVarint(uint8_t* o, size_t cap, size_t pos, uint32_t v) {
  do { if (pos >= cap) return (size_t)-1; uint8_t b = v & 0x7F; v >>= 7; if (v) b |= 0x80; o[pos++] = b; } while (v);
  return pos;
}
static size_t putField(uint8_t* o, size_t cap, size_t pos, uint32_t field, uint32_t v) {
  if (pos == (size_t)-1 || v == 0) return pos;
  pos = putVarint(o, cap, pos, field << 3);
  if (pos == (size_t)-1) return pos;
  return putVarint(o, cap, pos, v);
}
size_t encodeProto(const Record& r, bool replayed, uint8_t* out, size_t cap) {
  size_t p = 0;
  p = putField(out, cap, p, 1, r.seq);
  p = putField(out, cap, p, 2, r.ts);
  p = putField(out, cap, p, 3, r.uptime_s);
  p = putField(out, cap, p, 4, r.type);
  p = putField(out, cap, p, 5, r.cls);
  p = putField(out, cap, p, 6, r.conf);
  p = putField(out, cap, p, 7, r.harmful);
  p = putField(out, cap, p, 8, r.beneficial);
  p = putField(out, cap, p, 9, r.vbat_mv);
  p = putField(out, cap, p, 10, r.soc);
  p = putField(out, cap, p, 11, r.flags);
  { int32_t z = (int32_t)r.rssi; uint32_t zz = (uint32_t)((z << 1) ^ (z >> 31)); p = putField(out, cap, p, 12, zz); }  // sint32 (zigzag)
  p = putField(out, cap, p, 13, r.dropped);
  p = putField(out, cap, p, 14, r.alert);
  p = putField(out, cap, p, 15, replayed ? 1 : 0);
  p = putField(out, cap, p, 16, r.bin);
  p = putField(out, cap, p, 17, r.boot);
  { int32_t z = (int32_t)r.temp_dC; uint32_t zz = (uint32_t)((z << 1) ^ (z >> 31)); p = putField(out, cap, p, 18, zz); }   // sint32
  p = putField(out, cap, p, 19, r.hum);
  p = putField(out, cap, p, 20, r.light);
  p = putField(out, cap, p, 21, r.rain);
  p = putField(out, cap, p, 22, r.mode);
  p = putField(out, cap, p, 23, r.binPct);
  { int32_t z = (int32_t)r.chamber_dC; uint32_t zz = (uint32_t)((z << 1) ^ (z >> 31)); p = putField(out, cap, p, 24, zz); }
  p = putField(out, cap, p, 25, r.heat);
  p = putField(out, cap, p, 26, r.alive);
  p = putField(out, cap, p, 27, r.entries);
  p = putField(out, cap, p, 28, r.stage);
  p = putField(out, cap, p, 29, r.intake);
  p = putField(out, cap, p, 30, r.waiting);
  return p == (size_t)-1 ? 0 : p;
}

// ---------------------------------------------------------------- Môi trường
const char* modeName(EnvMode m) {
  switch (m) { case MODE_NIGHT: return "DEM"; case MODE_DAY: return "NGAY"; case MODE_RAIN: return "MUA";
               case MODE_HOT: return "NONG"; case MODE_COLD: return "LANH"; }
  return "?";
}

ModePolicy policyFor(EnvMode m, uint8_t dayMinConf) {
  switch (m) {
    case MODE_NIGHT: return {true,  true,  true,  0};            // giờ hoạt động chính: UV dẫn dụ sâu hại bay đêm
    case MODE_DAY:   return {false, true,  true,  dayMinConf};   // UV vô ích dưới nắng; ong/bướm bay nhiều -> chỉ hút khi chắc chắn
    case MODE_RAIN:  return {false, false, false, 0};            // côn trùng không bay, giọt mưa kích PIR giả, giữ cửa đóng cho khô mạch
    case MODE_HOT:   return {false, false, false, 0};            // giảm tải, bảo vệ pin/quạt; côn trùng vào cũng không xử lý
    case MODE_COLD:  return {false, true,  true,  0};            // côn trùng ít bay: tắt UV tiết kiệm pin, vẫn xử lý nếu có con vào
  }
  return {false, false, false, 0};
}

EnvMode EnvState::update(const EnvReading& r, uint32_t now) {
  if (!dark_ && r.lightPct < c_.darkPct) dark_ = true;
  else if (dark_ && r.lightPct > c_.brightPct) dark_ = false;
  if (r.rainPct >= c_.rainOnPct) { rain_ = true; lastWet_ = now; }
  else if (r.rainPct > c_.rainOffPct) lastWet_ = now;                         // còn ẩm: chưa tính là khô
  else if (rain_ && now - lastWet_ >= c_.dryHoldMs) rain_ = false;
  if (r.tempOk) {
    if (!hot_ && r.tempC >= c_.hotOnC) hot_ = true; else if (hot_ && r.tempC <= c_.hotOffC) hot_ = false;
    if (!cold_ && r.tempC <= c_.coldOnC) cold_ = true; else if (cold_ && r.tempC >= c_.coldOffC) cold_ = false;
  } else { hot_ = cold_ = false; }
  mode_ = rain_ ? MODE_RAIN : hot_ ? MODE_HOT : cold_ ? MODE_COLD : dark_ ? MODE_NIGHT : MODE_DAY;
  return mode_;
}

const char* heatEventName(HeatEvent e) {
  switch (e) { case HE_NONE: return ""; case HE_STARTED: return "bat dau say"; case HE_REACHED: return "dat nhiet, bat dau giu";
    case HE_DONE: return "say xong"; case HE_ABORT_ENV: return "huy (mua/het nang)"; case HE_ABORT_BATT: return "huy (pin yeu)";
    case HE_TIMEOUT: return "khong dat nhiet"; case HE_CUTOFF: return "QUA NHIET - ngat khan"; case HE_SENSOR: return "loi cam bien nhiet khoang"; }
  return "?";
}

HeatEvent Sterilizer::update(uint32_t now, float t, bool ok, bool startAllowed, bool abortEnv, uint8_t soc, uint16_t alive, bool force) {
  uint32_t dt = now - last_; last_ = now;
  if (st_ == HEAT_IDLE) {
    on_ = false;
    bool due = !ran_ || now - lastEnd_ >= c_.minIntervalMs;
    if (ok && soc >= c_.minSoc && alive > 0 && t < c_.cutoffC && (force || (startAllowed && due))) {
      st_ = HEAT_WARMING; on_ = true; start_ = now; held_ = 0; return HE_STARTED;
    }
    return HE_NONE;
  }
  // ----- đang sấy: kiểm tra an toàn trước
  if (!ok) return stop(now, HE_SENSOR);
  if (t >= c_.cutoffC) return stop(now, HE_CUTOFF);                       // ngắt khẩn, không phụ thuộc trạng thái
  if (soc < c_.abortSoc) return stop(now, HE_ABORT_BATT);
  if (abortEnv && !force) return stop(now, HE_ABORT_ENV);
  if (st_ == HEAT_WARMING) {
    on_ = true;
    if (t >= c_.targetC) { st_ = HEAT_HOLDING; return HE_REACHED; }
    if (now - start_ >= c_.maxWarmMs) return stop(now, HE_TIMEOUT);
    return HE_NONE;
  }
  // HEAT_HOLDING: ổn nhiệt kiểu bật/tắt có trễ; chỉ cộng thời gian giữ khi điểm đo >= target - hyst
  if (t < c_.targetC - c_.hystC) on_ = true;
  else if (t > c_.targetC + c_.hystC) on_ = false;
  if (t >= c_.targetC - c_.hystC) held_ += dt;
  if (held_ >= c_.holdMs) return stop(now, HE_DONE);
  if (now - start_ >= c_.maxWarmMs + c_.holdMs * 3) return stop(now, HE_TIMEOUT);   // không giữ nổi nhiệt (hở nắp, gió lạnh)
  return HE_NONE;
}

float ntcCelsius(float ratio, float beta) {
  if (ratio <= 0.001f) ratio = 0.001f;
  if (ratio >= 0.999f) ratio = 0.999f;
  float r = ratio / (1.0f - ratio);                         // R_ntc / 10k
  return 1.0f / (logf(r) / beta + 1.0f / 298.15f) - 273.15f;
}

BatchResult decideBatch(const Classification* c, uint8_t n, uint8_t minConf, bool uncertainReleases) {
  BatchResult r = {BATCH_SUCK, 0, 0, 0, 0};
  for (uint8_t i = 0; i < n; i++) {
    if (c[i].cls == BENEFICIAL) r.beneficial++;
    else if (c[i].cls == UNCERTAIN) r.uncertain++;
    else if (c[i].conf < minConf) r.lowConf++;
    else r.harmful++;
  }
  bool doubt = r.uncertain + r.lowConf > 0;
  r.action = (n == 0 || r.beneficial > 0 || (doubt && (uncertainReleases || r.lowConf > 0))) ? BATCH_RELEASE : BATCH_SUCK;
  return r;
}

uint8_t binFillPct(float d, float emptyCm, float fullCm) {
  if (d <= 0 || emptyCm <= fullCm) return 0;
  float p = (emptyCm - d) / (emptyCm - fullCm) * 100.0f;
  return (uint8_t)(p < 0 ? 0 : p > 100 ? 100 : p + 0.5f);
}

TrialResult runTrial(Rng& rng, uint16_t nHarm, uint16_t nBen, uint8_t ambPct) {
  TrialResult t = {}; t.nHarm = nHarm; t.nBen = nBen;
  for (uint16_t i = 0; i < nHarm; i++) { Species c = classify(synthFeatures(rng, false, ambPct)).cls; (c == HARMFUL ? t.hAsH : c == BENEFICIAL ? t.hAsB : t.hAsU)++; }
  for (uint16_t i = 0; i < nBen;  i++) { Species c = classify(synthFeatures(rng, true,  ambPct)).cls; (c == HARMFUL ? t.bAsH : c == BENEFICIAL ? t.bAsB : t.bAsU)++; }
  return t;
}

}  // namespace trap
