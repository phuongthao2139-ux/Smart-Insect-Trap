// Shim tối thiểu để biên dịch main.cpp trên máy tính (kiểm tra cú pháp/kiểu), KHÔNG phải thư viện Arduino thật.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define HEX 16
typedef bool boolean; typedef uint8_t byte;
struct String { std::string s; String(){} String(const char* c):s(c){} String(uint32_t v,int=10){s=std::to_string(v);} String operator+(const String&o)const{String r;r.s=s+o.s;return r;} String operator+(const char*o)const{String r;r.s=s+o;return r;} const char* c_str()const{return s.c_str();} String& operator+=(char c){s+=c;return *this;} size_t length()const{return s.size();} void trim(){while(!s.empty()&&isspace((unsigned char)s.back()))s.pop_back();size_t i=0;while(i<s.size()&&isspace((unsigned char)s[i]))i++;s.erase(0,i);} bool startsWith(const char* p)const{return s.rfind(p,0)==0;} };
inline String operator+(const char* a,const String& b){String r(a);r.s+=b.s;return r;}
struct SerialClass { void begin(int){} void flush(){} int available(){return 0;} int read(){return -1;} void println(const char* c){::fputs(c,stdout);::fputc(10,stdout);} template<typename... A> void printf(const char* f, A...a){ ::printf(f,a...);} };
extern SerialClass Serial;
uint32_t millis(); void delay(uint32_t); void pinMode(uint8_t,uint8_t); void digitalWrite(uint8_t,uint8_t); int digitalRead(uint8_t);
uint32_t analogReadMilliVolts(uint8_t); void analogReadResolution(int); uint32_t esp_random();
void delayMicroseconds(uint32_t); unsigned long pulseIn(uint8_t, uint8_t, unsigned long);
#define RTC_DATA_ATTR
struct EspClass { uint64_t getEfuseMac(){return 0xA1B2C3;} }; extern EspClass ESP;
void configTime(long, int, const char*, const char*);

#ifndef constrain
#define constrain(x,a,b) ((x)<(a)?(a):((x)>(b)?(b):(x)))
#endif
inline double ledcSetup(uint8_t,double,uint8_t){return 0;} inline void ledcAttachPin(uint8_t,uint8_t){} inline uint32_t ledcWriteTone(uint8_t,uint32_t f){ return f; }
