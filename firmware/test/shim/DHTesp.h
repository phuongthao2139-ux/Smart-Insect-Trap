// Shim DHT22 cho mô phỏng trên máy tính: giá trị lấy từ biến của sim_host
#pragma once
struct TempAndHumidity { float temperature, humidity; };
extern float g_dhtT, g_dhtH; extern bool g_dhtOk;
class DHTesp {
 public:
  enum Model { DHT22 = 2 };
  void setup(int, Model) {}
  TempAndHumidity getTempAndHumidity() { return {g_dhtT, g_dhtH}; }
  int getStatus() { return g_dhtOk ? 0 : 1; }
};
