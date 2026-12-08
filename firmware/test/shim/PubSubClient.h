#pragma once
#include "Arduino.h"
#include "WiFi.h"
struct PubSubClient { PubSubClient(WiFiClient&){}
 PubSubClient& setServer(const char*,uint16_t){return *this;} PubSubClient& setCallback(void(*)(char*,byte*,unsigned int));
 bool setBufferSize(uint16_t){return true;} PubSubClient& setKeepAlive(uint16_t){return *this;} PubSubClient& setSocketTimeout(uint16_t){return *this;}
 bool connect(const char*,const char*,const char*,const char*,uint8_t,boolean,const char*,boolean); bool connected(); void disconnect(); int state();
 bool subscribe(const char*,uint8_t=0); bool publish(const char*,const char*,boolean=false); bool publish(const char*,const uint8_t*,unsigned int,boolean=false); bool loop(); };
