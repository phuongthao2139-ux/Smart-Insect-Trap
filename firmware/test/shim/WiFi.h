#pragma once
#include "Arduino.h"
enum { WL_CONNECTED=3, WL_DISCONNECTED=6 }; enum { WIFI_OFF=0, WIFI_STA=1 };
struct WiFiClass { int status(); void begin(const char*,const char*); void disconnect(bool=false); void mode(int); int RSSI(); };
extern WiFiClass WiFi;
struct WiFiClient {}; struct WiFiClientSecure : WiFiClient { void setInsecure(){} };
