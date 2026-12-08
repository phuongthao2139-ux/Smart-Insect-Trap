#pragma once
#include "Arduino.h"
struct TwoWire { void begin(int,int){} }; inline TwoWire Wire;
