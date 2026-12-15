#pragma once
#include <Arduino.h>

struct Color {
  uint8_t r, g, b;
};

class Strip {
public:
  static const int MAX_LEDS = 300;

  Color led[MAX_LEDS];
  int count = 30;
  int brightness = 120;
  int maxCurrent = 400;
  int current = 0;
  bool rgb = false;

  bool begin(int p) {
    pin = p;
    return rmtInit(pin, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_4, 10000000);
  }

  void clear() {
    memset(led, 0, sizeof(led));
  }

  void show() {
    uint32_t sum = 0;
    for (int i = 0; i < count; i++) sum += led[i].r + led[i].g + led[i].b;
    float k = brightness / 255.0f;
    float leds = sum * k * 20 / 255;
    float room = max(0, maxCurrent - count);
    if (leds > room) {
      k *= room / leds;
      leds = room;
    }
    current = leds + count;

    int n = max(count, shown);
    shown = count;
    int p = 0;
    for (int i = 0; i < n; i++) {
      Color c = i < count ? led[i] : Color{0, 0, 0};
      uint8_t r = c.r * k;
      uint8_t g = c.g * k;
      uint8_t b = c.b * k;
      p = put(p, rgb ? r : g);
      p = put(p, rgb ? g : r);
      p = put(p, b);
    }
    rmtWrite(pin, bits, p, 50);
  }

private:
  int pin = -1;
  int shown = 0;
  rmt_data_t bits[MAX_LEDS * 24];

  int put(int p, uint8_t v) {
    for (int i = 7; i >= 0; i--) {
      bool one = v >> i & 1;
      bits[p].level0 = 1;
      bits[p].duration0 = one ? 8 : 4;
      bits[p].level1 = 0;
      bits[p].duration1 = one ? 4 : 8;
      p++;
    }
    return p;
  }
};
