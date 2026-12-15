#pragma once
#include "strip.h"

enum { HEART, WAVE, METER, FLOW, EFFECT_COUNT };

struct State {
  int bpm;
  bool finger;
  bool locked;
  float level;
  uint32_t lastBeat;
  uint32_t beats;
};

inline Color hsv(float h, float s, float v) {
  h = fmodf(h, 360) / 60;
  int i = h;
  float f = h - i;
  float p = v * (1 - s);
  float q = v * (1 - s * f);
  float t = v * (1 - s * (1 - f));
  float r = v, g = p, b = q;
  if (i == 0) { r = v; g = t; b = p; }
  if (i == 1) { r = q; g = v; b = p; }
  if (i == 2) { r = p; g = v; b = t; }
  if (i == 3) { r = p; g = q; b = v; }
  if (i == 4) { r = t; g = p; b = v; }
  return {(uint8_t)(r * 255), (uint8_t)(g * 255), (uint8_t)(b * 255)};
}

inline Color dim(Color c, float k) {
  k = constrain(k, 0.0f, 1.0f);
  k *= k;
  return {(uint8_t)(c.r * k), (uint8_t)(c.g * k), (uint8_t)(c.b * k)};
}

inline float bpmHue(float bpm) {
  static const float x[] = {50, 75, 100, 140};
  static const float y[] = {210, 130, 35, 0};
  if (bpm <= x[0]) return y[0];
  for (int i = 1; i < 4; i++) {
    if (bpm <= x[i]) return y[i - 1] + (y[i] - y[i - 1]) * (bpm - x[i - 1]) / (x[i] - x[i - 1]);
  }
  return y[3];
}

class Effects {
public:
  int mode = HEART;
  bool autoColor = true;
  Color color = {255, 20, 40};

  void draw(Strip &s, const State &d, uint32_t t) {
    s.clear();
    if (d.beats != seen) {
      seen = d.beats;
      waves[wavePos] = d.lastBeat;
      wavePos = (wavePos + 1) % WAVES;
    }
    if (t - trailTime > 500) trailTime = t - 20;
    while (t - trailTime >= 20) {
      trailTime += 20;
      trailPos = (trailPos + 1) % TRAIL;
      trail[trailPos] = d.finger ? d.level : 0;
    }

    if (!d.finger) {
      idle(s, t);
      return;
    }
    Color c = autoColor ? hsv(d.bpm ? bpmHue(d.bpm) : 210, 1, 1) : color;
    if (mode == HEART) heart(s, d, t, c);
    if (mode == WAVE) wave(s, t, c);
    if (mode == METER) meter(s, d, t);
    if (mode == FLOW) flow(s, c);
  }

private:
  static const int WAVES = 4;
  static const int TRAIL = 128;

  uint32_t seen = 0;
  uint32_t waves[WAVES] = {0};
  int wavePos = 0;
  float trail[TRAIL] = {0};
  int trailPos = 0;
  uint32_t trailTime = 0;

  static float kick(uint32_t ms, int bpm) {
    float gap = min(260.0f, (bpm ? 60000.0f / bpm : 800.0f) * 0.3f);
    float a = expf(-(float)ms / 150);
    float b = ms > gap ? 0.65f * expf(-(ms - gap) / 170) : 0;
    return max(a, b);
  }

  void idle(Strip &s, uint32_t t) {
    float k = 0.2f + 0.14f * sinf(t * 0.0016f);
    for (int i = 0; i < s.count; i++) s.led[i] = dim({60, 110, 255}, k);
  }

  void heart(Strip &s, const State &d, uint32_t t, Color c) {
    float v = kick(t - d.lastBeat, d.bpm);
    float radius = 0.25f + 0.95f * v;
    float mid = (s.count - 1) / 2.0f;
    for (int i = 0; i < s.count; i++) {
      float u = mid > 0 ? fabsf(i - mid) / mid : 0;
      float edge = constrain((radius - u) / 0.2f, 0.0f, 1.0f);
      s.led[i] = dim(c, 0.22f + (0.03f + 0.75f * v) * edge);
    }
  }

  void wave(Strip &s, uint32_t t, Color c) {
    for (int i = 0; i < s.count; i++) {
      float v = 0.16f;
      for (int k = 0; k < WAVES; k++) {
        if (!waves[k]) continue;
        float back = (t - waves[k]) / 600.0f - (float)i / s.count;
        if (back >= 0 && back < 0.45f) v = max(v, 1 - back / 0.45f);
      }
      s.led[i] = dim(c, v);
    }
  }

  void meter(Strip &s, const State &d, uint32_t t) {
    float fill = constrain((d.bpm - 40) / 140.0f, 0.0f, 1.0f) * s.count;
    float v = 0.6f + 0.4f * kick(t - d.lastBeat, d.bpm);
    for (int i = 0; i < s.count; i++) {
      Color c = hsv(bpmHue(40 + 140.0f * i / s.count), 1, 1);
      s.led[i] = dim(c, max(0.13f, constrain(fill - i, 0.0f, 1.0f) * v));
    }
  }

  void flow(Strip &s, Color c) {
    for (int i = 0; i < s.count; i++) {
      int back = i * 100 / s.count;
      s.led[i] = dim(c, 0.12f + 0.88f * trail[(trailPos - back + TRAIL) % TRAIL]);
    }
  }
};
