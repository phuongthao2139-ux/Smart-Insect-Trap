#pragma once
#include "Arduino.h"
#include "Wire.h"
#define SSD1306_WHITE 1
#define SSD1306_SWITCHCAPVCC 2
struct Adafruit_SSD1306 { Adafruit_SSD1306(int,int,TwoWire*,int){} bool begin(int,int){return true;} void clearDisplay(){} void display(){} void setTextSize(int){} void setTextColor(int){} void setCursor(int,int){}
  template<typename... A> void printf(const char* f, A...a){ char b[64]; snprintf(b,sizeof b,f,a...); if(getenv("OLED_DUMP")) puts(b);} void println(const char*){} };
