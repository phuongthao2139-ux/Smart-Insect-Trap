// Kiểm thử phần lõi trên máy tính:  make test
#include "trap_core.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
using namespace trap;
static int fails = 0, checks = 0;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); } } while (0)

static void test_classifier() {
  printf("[classifier] mo phong 10000 mau moi loai (du lieu tong hop, 8%% nhap nhang)\n");
  Rng rng(12345);
  int cm[2][3] = {{0}};                          // hàng: nhãn thật (0 hại, 1 lợi); cột: dự đoán
  for (int k = 0; k < 2; k++)
    for (int i = 0; i < 10000; i++) { Features f = synthFeatures(rng, k == 1); cm[k][classify(f).cls]++; }
  printf("             du doan:  HAI    LOI   KHONG_CHAC\n");
  printf("  that HAI        %6d %6d %6d\n", cm[0][0], cm[0][1], cm[0][2]);
  printf("  that LOI        %6d %6d %6d\n", cm[1][0], cm[1][1], cm[1][2]);
  CHECK(cm[0][0] > 9000, "co hai nhan dung > 90%");
  CHECK(cm[1][1] > 9000, "co loi nhan dung > 90%");
  CHECK(cm[0][1] < 100 && cm[1][0] < 100, "nham truc tiep hai<->loi < 1% (chi xay ra o mau nhap nhang)");
  int cross = 0; Rng r2(777);
  for (int k = 0; k < 2; k++) for (int i = 0; i < 10000; i++) { Features f = synthFeatures(r2, k == 1, 0); Species c = classify(f).cls; if (c != (k ? BENEFICIAL : HARMFUL)) cross++; }
  printf("  mau ro rang (0%% nhap nhang): sai/khong chac = %d / 20000\n", cross);
  CHECK(cross == 0 || cross < 200, "mau ro rang gan nhu luon dung");
  Features mosq = {3.0f, 80, 75, 65};   CHECK(classify(mosq).cls == HARMFUL, "muoi -> hai");
  Features bee  = {13.0f, 240, 170, 30}; CHECK(classify(bee).cls == BENEFICIAL, "ong -> loi");
  Features amb  = {8.0f, 180, 160, 110}; CHECK(classify(amb).cls == UNCERTAIN, "nhap nhang -> khong chac");
}
static void test_soc() {
  CHECK(socFromVoltage(4.25f) == 100, "soc 4.25V"); CHECK(socFromVoltage(2.9f) == 0, "soc 2.9V");
  CHECK(socFromVoltage(3.70f) == 40, "soc 3.7V=40%");
  uint8_t prev = 0; bool mono = true;
  for (int mv = 3000; mv <= 4200; mv += 10) { uint8_t s = socFromVoltage(mv / 1000.0f); if (s < prev) mono = false; prev = s; }
  CHECK(mono, "soc don dieu tang");
}
static void test_filters() {
  CHECK(median3(1, 100, 2) == 2 && median3(5, 4, 3) == 4 && median3(1, 2, 3) == 2, "median3");
  float x[5] = {3300, 3310, 9000, 3305, 3295};   CHECK(median5(x) == 3305, "median5 loai gai nhieu");
  Ema e(0.5f); e.update(0); float y = e.update(100); CHECK(fabsf(y - 50) < 1e-3, "ema");
  // PIR: gai 20 ms bị loại; mức cao 80 ms được nhận 1 lần; kích lại trong 3 s bị khoá; sau 3 s nhận lại
  PirFilter p(50, 3000); uint32_t t = 0; int cnt = 0;
  for (; t < 20; t++) { cnt += p.update(true, t); }
  p.update(false, t++);                                                    // gai 20 ms
  CHECK(cnt == 0, "gai nhieu 20ms bi loai");
  for (t = 1000; t < 1080; t++) { cnt += p.update(true, t); }
  p.update(false, t++);
  CHECK(cnt == 1, "muc cao 80ms -> dung 1 su kien");
  for (t = 1500; t < 1600; t++) { cnt += p.update(true, t); }
  p.update(false, t++);
  CHECK(cnt == 1, "kich lai trong 3s bi khoa");
  for (t = 5000; t < 5100; t++) cnt += p.update(true, t);
  CHECK(cnt == 2, "sau thoi gian khoa nhan lai");
  // PIR giữ mức cao liên tục (HC-SR501 hold) chỉ sinh 1 sự kiện
  PirFilter q(50, 3000); int c2 = 0; for (uint32_t k = 0; k < 20000; k++) c2 += q.update(true, k);
  CHECK(c2 == 1, "PIR giu muc cao -> 1 su kien");
}
static Record mk(uint32_t seq) { Record r = {}; r.seq = seq; r.harmful = seq; return r; }
static void test_ring() {
  RingBuffer<8> rb; rb.init();
  for (uint32_t i = 1; i <= 5; i++) rb.push(mk(i));
  CHECK(rb.size() == 5 && rb.peek()->seq == 1, "push 5, dau la seq 1");
  rb.pop(); rb.pop(); CHECK(rb.peek()->seq == 3, "FIFO");
  RingBuffer<8> ov; ov.init();
  for (uint32_t i = 1; i <= 20; i++) ov.push(mk(i));          // tràn: 12 bản cũ nhất bị ghi đè
  CHECK(ov.size() == 8 && ov.dropped == 12, "tran: giu 8, mat 12");
  CHECK(ov.peek()->seq == 13, "giu lai 8 ban moi nhat (13..20)");
  uint32_t expect = 13; bool ordered = true; while (!ov.empty()) { if (ov.peek()->seq != expect++) ordered = false; ov.pop(); }
  CHECK(ordered && expect == 21, "gui bu dung thu tu");
}
static void test_priority_drop() {
  RingBuffer<6> rb; rb.init();
  Record ev = {}; ev.type = REC_EVENT; Record tl = {}; tl.type = REC_TELEMETRY; Record al = {}; al.type = REC_ALERT;
  for (uint32_t i = 1; i <= 3; i++) { ev.seq = i; rb.push(ev); }        // 3 sự kiện quan trọng
  for (uint32_t i = 4; i <= 30; i++) { tl.seq = i; rb.push(tl); }       // 27 telemetry tràn vào khi offline
  int events = 0; while (!rb.empty()) { if (rb.peek()->type == REC_EVENT) events++; rb.pop(); }
  CHECK(events == 3, "tran bo dem: telemetry bi loai truoc, 3 su kien van con");
  RingBuffer<4> r2; r2.init(); for (uint32_t i = 1; i <= 6; i++) { ev.seq = i; rb.init(); r2.push(ev); }
  CHECK(r2.size() == 4 && r2.peek()->seq == 3, "khong con telemetry -> loai ban cu nhat");
  RingBuffer<4> r3; r3.init(); ev.seq = 1; r3.push(ev); tl.seq = 2; r3.push(tl); ev.seq = 3; r3.push(ev); al.seq = 4; r3.push(al); ev.seq = 5; r3.push(ev);
  uint32_t exp[] = {1, 3, 4, 5}; bool ok = true; for (int i = 0; i < 4; i++) { if (r3.peek()->seq != exp[i]) ok = false; r3.pop(); }
  CHECK(ok, "loai dung telemetry giua hang doi, giu thu tu FIFO cua phan con lai");
  printf("[ring] uu tien xa: 27 telemetry tran vao, 3/3 su kien duoc giu\n");
}
static void test_window() {
  CHECK(!inWindow(17, 18, 21) && inWindow(18, 18, 21) && inWindow(20, 18, 21) && !inWindow(21, 18, 21), "khung 18-21");
  CHECK(inWindow(23, 18, 6) && inWindow(3, 18, 6) && !inWindow(12, 18, 6) && !inWindow(6, 18, 6), "khung qua nua dem 18-6");
}
static void test_sync_sim() {
  // Mô phỏng kịch bản: online 10 bản -> offline 50 bản (ring 32) -> online lại, drain 3 bản/vòng lặp
  RingBuffer<32> rb; rb.init(); uint32_t seq = 0, sent = 0, lastSeq = 0; bool order = true; int loops = 0;
  auto drain = [&](int maxN, bool online) { while (maxN-- && online && !rb.empty()) { if (rb.peek()->seq <= lastSeq) order = false; lastSeq = rb.peek()->seq; rb.pop(); sent++; } };
  for (int i = 0; i < 10; i++) { rb.push(mk(++seq)); drain(3, true); }
  for (int i = 0; i < 50; i++) { rb.push(mk(++seq)); drain(3, false); }
  CHECK(rb.size() == 32 && rb.dropped == 18, "offline 50 ban: giu 32, mat 18");
  while (!rb.empty()) { drain(3, true); loops++; }
  CHECK(order, "khong dao thu tu"); CHECK(sent == 10 + 32, "tong da gui = 10 + 32");
  CHECK(loops == 11, "xa het 32 ban trong 11 vong (3 ban/vong)");
  printf("[sync] online 10 -> offline 50 -> online: gui %u ban, mat %u (ghi de), xa buffer sau %d vong lap\n", sent, (unsigned)rb.dropped, loops);
}
static void test_backoff() {
  Backoff b(1000, 60000); uint32_t prev = 0; bool grow = true, cap = true;
  printf("[backoff] "); for (int i = 0; i < 9; i++) { uint32_t w = b.next(i * 7919u); printf("%lums ", (unsigned long)w); if (i < 6 && w < prev) grow = false; if (w > 60000 + 15000) cap = false; prev = w; }
  printf("\n"); CHECK(grow, "tang dan"); CHECK(cap, "co tran tren"); b.reset(); CHECK(b.current() == 1000, "reset");
}
static void test_codec() {
  Record r = {}; r.seq = 1234; r.ts = 1763432100; r.uptime_s = 812; r.type = REC_EVENT; r.cls = HARMFUL; r.conf = 87;
  r.harmful = 15; r.beneficial = 4; r.bin = 15; r.boot = 4242; r.vbat_mv = 3874; r.soc = 58; r.flags = F_UV | F_FAN; r.rssi = -61; r.dropped = 0;
  r.temp_dC = 287; r.hum = 82; r.light = 12; r.rain = 0; r.mode = MODE_NIGHT; r.binPct = 35; r.chamber_dC = 612; r.heat = HEAT_HOLDING; r.alive = 140; r.entries = 0; r.stage = 0; r.intake = 0; r.waiting = 0;
  char js[320]; int n = encodeJson(r, "trap01", false, js, sizeof js); uint8_t pb[96]; size_t m = encodeProto(r, false, pb, sizeof pb);
  printf("[codec] JSON %d B: %s\n", n, js);
  printf("[codec] Protobuf %zu B (-%.0f%%): ", m, 100.0 * (1 - (double)m / n)); for (size_t i = 0; i < m; i++) printf("%02x", pb[i]); printf("\n");
  CHECK(n > 0 && m > 0 && m < (size_t)n / 3, "protobuf < 1/3 JSON");
  CHECK(encodeJson(r, "trap01", false, js, 20) == -1, "JSON tran bo dem -> -1");
  encodeJson(r, "trap01", false, js, sizeof js);          // lần gọi trước ghi đè js với bộ đệm 20 B
  CHECK(strstr(js, "\"tc\":28.7,\"hu\":82,\"lx\":12,\"rn\":0,\"md\":0,\"bp\":35,\"ct\":61.2,\"hs\":2,\"al\":140,\"en\":0,\"sg\":0,\"in\":0,\"wt\":0}") != nullptr, "JSON co truong moi truong");
  Record c = r; c.temp_dC = -35; encodeJson(c, "trap01", false, js, sizeof js);
  CHECK(strstr(js, "\"tc\":-3.5,") != nullptr, "nhiet do am ma hoa dung");
  encodeJson(r, "trap01", false, js, sizeof js);
  FILE* f = fopen("test/golden_proto.hex", "w"); if (f) { for (size_t i = 0; i < m; i++) fprintf(f, "%02x", pb[i]); fclose(f); }
  f = fopen("test/golden_json.txt", "w"); if (f) { fputs(js, f); fclose(f); }
}
static void test_trial() {
  Rng g(7); TrialResult t = runTrial(g, 1000, 1000);
  printf("[trial] 1000 hai: %u/%u/%u | 1000 loi: %u/%u/%u (hai/loi/khong chac)\n", t.hAsH, t.hAsB, t.hAsU, t.bAsH, t.bAsB, t.bAsU);
  CHECK(t.hAsH + t.hAsB + t.hAsU == 1000 && t.bAsH + t.bAsB + t.bAsU == 1000, "tong ma tran = so con tha");
  CHECK(t.hAsH > 900 && t.bAsB > 850, "bat dung sau hai > 90%, nhan dung co loi > 85%");
  CHECK(t.bAsH < 20, "bat nham co loi < 2%");
  Rng a(5), b(5); TrialResult x = runTrial(a, 50, 50), y = runTrial(b, 50, 50);
  CHECK(x.hAsH == y.hAsH && x.bAsB == y.bAsB, "cung seed -> cung ket qua (tai lap duoc)");
  CHECK(runTrial(g, 0, 0).nHarm == 0, "tha 0 con an toan");
}
static void test_env() {
  EnvConfig cfg = {30, 45, 60, 40, 40.0f, 37.0f, 15.0f, 17.0f, 5000};
  EnvState e(cfg); uint32_t t = 0;
  auto R = [](float tc, uint8_t lx, uint8_t rn, bool ok = true) { EnvReading r = {tc, 70, ok, lx, rn}; return r; };
  CHECK(e.update(R(30, 80, 0), t) == MODE_DAY, "troi sang, kho, 30C -> NGAY");
  CHECK(e.update(R(30, 20, 0), t += 1000) == MODE_NIGHT, "toi -> DEM");
  CHECK(e.update(R(30, 40, 0), t += 1000) == MODE_NIGHT, "anh sang 40% (trong vung tre 30-45) -> van DEM");
  CHECK(e.update(R(30, 50, 0), t += 1000) == MODE_DAY, "sang han > 45% -> NGAY");
  e.update(R(30, 10, 0), t += 1000);
  CHECK(e.update(R(30, 10, 70), t += 1000) == MODE_RAIN, "mua 70% -> MUA (uu tien hon dem)");
  CHECK(e.update(R(30, 10, 10), t += 1000) == MODE_RAIN, "vua tanh: chua kho du 5 s -> van MUA");
  CHECK(e.update(R(30, 10, 50), t += 3000) == MODE_RAIN, "con am 50% -> dong ho kho bat dau lai");
  CHECK(e.update(R(30, 10, 10), t += 4000) == MODE_RAIN, "kho 4 s (<5 s) -> van MUA");
  CHECK(e.update(R(30, 10, 10), t += 2000) == MODE_NIGHT, "kho du 5 s -> het MUA, ve DEM");
  CHECK(e.update(R(41, 80, 0), t += 1000) == MODE_HOT, ">= 40C -> NONG");
  CHECK(e.update(R(38, 80, 0), t += 1000) == MODE_HOT, "38C (tre) -> van NONG");
  CHECK(e.update(R(36, 80, 0), t += 1000) == MODE_DAY, "<= 37C -> het NONG");
  CHECK(e.update(R(14, 10, 0), t += 1000) == MODE_COLD, "<= 15C -> LANH (uu tien hon dem)");
  CHECK(e.update(R(14, 10, 0, false), t += 1000) == MODE_NIGHT, "DHT loi -> bo luat nhiet, theo anh sang");
  ModePolicy n = policyFor(MODE_NIGHT, 60), d = policyFor(MODE_DAY, 60), r = policyFor(MODE_RAIN, 60), h = policyFor(MODE_HOT, 60), c = policyFor(MODE_COLD, 60);
  CHECK(n.uv && n.trapActive && n.fan && n.minTrapConf == 0, "DEM: bat UV, bat day du");
  CHECK(!d.uv && d.trapActive && d.minTrapConf == 60, "NGAY: tat UV, chi hut khi tin cay >= 60%");
  CHECK(!r.uv && !r.trapActive && !r.fan, "MUA: tat het, bo qua PIR");
  CHECK(!h.uv && !h.fan && !h.trapActive, "NONG: giam tai");
  CHECK(!c.uv && c.trapActive, "LANH: tat UV tiet kiem, van xu ly con vao");
  CHECK(binFillPct(20, 20, 4) == 0 && binFillPct(4, 20, 4) == 100 && binFillPct(12, 20, 4) == 50, "muc day khoang 0/100/50%");
  CHECK(binFillPct(30, 20, 4) == 0 && binFillPct(2, 20, 4) == 100 && binFillPct(0, 20, 4) == 0, "ngoai pham vi / loi do -> kep");
}
static void test_heat() {
  HeatConfig hc = {60.0f, 2.0f, 75.0f, 20000, 60000, 100000, 50, 40};
  // mô hình nhiệt bậc 1: dT/dt = heater*k - (T - Tamb)/tau
  auto sim = [&](Sterilizer& s, float& T, float amb, uint32_t& now, uint32_t ms, bool allow, bool abortEnv, uint8_t soc, uint16_t alive,
                 HeatEvent* last = nullptr, bool force = false) {
    HeatEvent e = HE_NONE;
    for (uint32_t k = 0; k < ms; k += 500) { now += 500;
      HeatEvent x = s.update(now, T, true, allow, abortEnv, soc, alive, force); if (x != HE_NONE) e = x;
      T += 0.5f * ((s.heaterOn() ? 1.6f : 0.0f) - (T - amb) / 25.0f);
      if (x == HE_DONE || x == HE_TIMEOUT || x == HE_CUTOFF || x == HE_ABORT_ENV || x == HE_ABORT_BATT) break; }
    if (last) *last = e;
    return e; };
  { Sterilizer s(hc); float T = 32; uint32_t now = 0; HeatEvent e;
    CHECK(s.update(now += 500, T, true, true, false, 80, 0) == HE_NONE, "khoang khong co con song -> khong say");
    CHECK(s.update(now += 500, T, true, false, false, 80, 30) == HE_NONE, "chua den gio (dem/mua) -> khong say");
    CHECK(s.update(now += 500, T, true, true, false, 45, 30) == HE_NONE, "pin 45% < 50% -> khong say");
    CHECK(s.update(now += 500, T, true, true, false, 80, 30) == HE_STARTED && s.heaterOn(), "ngay nang, pin du, co con -> bat dau say");
    float maxT = 0; bool reached = false;
    for (int i = 0; i < 400; i++) { now += 500; HeatEvent x = s.update(now, T, true, true, false, 80, 30); if (x == HE_REACHED) reached = true; e = x;
      T += 0.5f * ((s.heaterOn() ? 1.6f : 0.0f) - (T - 32) / 25.0f); if (s.state() == HEAT_HOLDING && T > maxT) maxT = T; if (x == HE_DONE) break; }
    CHECK(reached && e == HE_DONE, "dat 60C, giu du thoi gian -> say xong");
    CHECK(maxT < 63.5f, "on nhiet: khong vuot qua target + tre nhieu");
    CHECK(!s.heaterOn() && s.state() == HEAT_IDLE, "xong -> tat say");
    CHECK(s.update(now += 1000, T, true, true, false, 80, 5) == HE_NONE, "chua du khoang cach giua 2 me -> khong say lai");
  }
  { Sterilizer s(hc); float T = 30; uint32_t now = 0; HeatEvent e;
    s.update(now += 500, T, true, true, false, 80, 10); sim(s, T, 30, now, 5000, true, false, 80, 10);
    sim(s, T, 30, now, 1000, true, true, 80, 10, &e); CHECK(e == HE_ABORT_ENV && !s.heaterOn(), "dang say thi mua -> huy, tat say");
  }
  { Sterilizer s(hc); float T = 30; uint32_t now = 0; HeatEvent e;
    s.update(now += 500, T, true, true, false, 80, 10); sim(s, T, 30, now, 3000, true, false, 30, 10, &e);
    CHECK(e == HE_ABORT_BATT, "pin tut < 40% -> huy");
  }
  { Sterilizer s(hc); float T = 20; uint32_t now = 0; HeatEvent e = HE_NONE;     // tấm sưởi yếu / hở nắp: không bao giờ đạt 60
    s.update(now += 500, T, true, true, false, 80, 10);
    for (int i = 0; i < 200 && e != HE_TIMEOUT; i++) { now += 500; e = s.update(now, T, true, true, false, 80, 10); T = 20 + i * 0.05f; }
    CHECK(e == HE_TIMEOUT && !s.heaterOn(), "khong dat nhiet trong 60 s -> bao loi, tat say");
  }
  { Sterilizer s(hc); uint32_t now = 0;
    s.update(now += 500, 40, true, true, false, 80, 10);
    CHECK(s.update(now += 500, 76, true, true, false, 80, 10) == HE_CUTOFF && !s.heaterOn(), ">= 75C -> ngat khan");
    CHECK(s.update(now += 500, 40, false, true, false, 80, 10) == HE_NONE, "cam bien loi -> khong bat dau");
    Sterilizer f(hc); CHECK(f.update(1000, 40, true, false, true, 80, 10, true) == HE_STARTED, "lenh say ngay: bo qua dieu kien gio/thoi tiet");
    CHECK(f.update(1500, 40, false, false, true, 80, 10, true) == HE_SENSOR, "cam bien hong khi dang say -> dung");
  }
  CHECK(fabsf(ntcCelsius(0.5f) - 25.0f) < 0.1f, "NTC: ty le 0.5 = 25C");
  float t60 = ntcCelsius(0.1991f); CHECK(t60 > 59.0f && t60 < 61.0f, "NTC: R=2.49k (ty le ~0.199) ~ 60C");
  CHECK(ntcCelsius(0.8f) < 0.0f, "NTC lanh -> nhiet do am");
}
static void test_batch() {
  Classification H = {HARMFUL, 85}, Hlow = {HARMFUL, 45}, B = {BENEFICIAL, 80}, U = {UNCERTAIN, 30};
  Classification a[] = {H, H, H}; BatchResult r = decideBatch(a, 3, 0, true);
  CHECK(r.action == BATCH_SUCK && r.harmful == 3, "dot 3 con co hai chac chan -> hut ca dot");
  Classification b[] = {H, B, H}; r = decideBatch(b, 3, 0, true);
  CHECK(r.action == BATCH_RELEASE && r.beneficial == 1 && r.harmful == 2, "lan 1 con co loi -> tha ca dot");
  Classification c[] = {H, U}; CHECK(decideBatch(c, 2, 0, true).action == BATCH_RELEASE, "co con khong chac -> tha ca dot");
  CHECK(decideBatch(c, 2, 0, false).action == BATCH_SUCK, "UNCERTAIN_RELEASES 0 -> con khong chac khong can tro hut");
  Classification d[] = {H, Hlow}; r = decideBatch(d, 2, 60, true);
  CHECK(r.action == BATCH_RELEASE && r.lowConf == 1, "ban ngay: 1 con tin cay 45% < 60% -> tha ca dot");
  CHECK(decideBatch(d, 2, 0, true).action == BATCH_SUCK, "ban dem (khong nguong) -> hut");
  Classification e[] = {B}; CHECK(decideBatch(e, 1, 0, true).action == BATCH_RELEASE, "1 con co loi -> tha");
  CHECK(decideBatch(a, 0, 0, true).action == BATCH_RELEASE, "buong rong -> khong hut");
}
int main() {
  test_batch(); test_heat(); test_env(); test_classifier(); test_soc(); test_filters(); test_ring(); test_priority_drop(); test_window(); test_sync_sim(); test_backoff(); test_codec(); test_trial();
  printf("\n%d kiem tra, %d loi\n", checks, fails); return fails ? 1 : 0;
}
