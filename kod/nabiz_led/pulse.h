#pragma once
#include <Arduino.h>

class Pulse {
public:
  int bpm = 0;
  bool finger = false;
  bool locked = false;
  float signal = 0;
  float threshold = 0;
  float amplitude = 0;
  float minAmplitude = 80;
  uint32_t lastBeat = 0;
  uint32_t beats = 0;

  bool add(float raw, uint32_t t) {
    if (!started) {
      start(raw, t);
      return false;
    }
    float dt = t - lastSample;
    if (dt <= 0) return false;
    if (dt > 100) dt = 100;
    lastSample = t;

    base += (raw - base) * dt / (600 + dt);
    float prev = signal;
    signal += (raw - base - signal) * dt / (20 + dt);

    travel += fabsf(signal - prev);

    updateRange(t);
    amplitude = high - low;
    finger = amplitude > minAmplitude && raw > 40 && raw < 4060;
    threshold = low + amplitude * 0.58f;

    if (!finger) {
      if (t - lastBeat > 2500) reset();
      return false;
    }

    if (signal < low + amplitude * 0.38f) armed = true;

    bool beat = false;
    uint32_t wait = max(280.0f, median * 0.5f);
    if (armed && prev < threshold && signal >= threshold && t - lastBeat > wait) {
      double at = t - dt * (signal - threshold) / (signal - prev);
      if (travel < amplitude * 4) {
        addInterval(at - lastAt);
        beats++;
        noisy = 0;
        beat = true;
      } else if (++noisy > 2) {
        reset();
      }
      lastAt = at;
      lastBeat = t;
      travel = 0;
      armed = false;
    }
    if (t - lastBeat > 2500) reset();
    return beat;
  }

private:
  static const int SLOTS = 8;
  static const int COUNT = 8;

  bool started = false;
  bool armed = false;
  float base = 0;
  float high = 0;
  float low = 0;
  float median = 0;
  float travel = 0;
  int noisy = 0;
  double lastAt = 0;
  uint32_t lastSample = 0;
  float slotHigh[SLOTS];
  float slotLow[SLOTS];
  uint32_t slot = 0;
  float intervals[COUNT];
  int intervalCount = 0;
  int intervalPos = 0;

  void start(float raw, uint32_t t) {
    base = raw;
    lastSample = t;
    lastBeat = t;
    lastAt = t;
    slot = t / 250;
    for (int i = 0; i < SLOTS; i++) slotHigh[i] = slotLow[i] = 0;
    started = true;
  }

  void reset() {
    intervalCount = 0;
    intervalPos = 0;
    median = 0;
    bpm = 0;
    locked = false;
  }

  void updateRange(uint32_t t) {
    uint32_t now = t / 250;
    while (slot != now) {
      slot++;
      slotHigh[slot % SLOTS] = slotLow[slot % SLOTS] = signal;
    }
    int s = now % SLOTS;
    slotHigh[s] = max(slotHigh[s], signal);
    slotLow[s] = min(slotLow[s], signal);
    high = slotHigh[0];
    low = slotLow[0];
    for (int i = 1; i < SLOTS; i++) {
      high = max(high, slotHigh[i]);
      low = min(low, slotLow[i]);
    }
  }

  void addInterval(float ms) {
    if (ms < 280 || ms > 1900) return;
    intervals[intervalPos] = ms;
    intervalPos = (intervalPos + 1) % COUNT;
    if (intervalCount < COUNT) intervalCount++;

    float s[COUNT];
    for (int i = 0; i < intervalCount; i++) {
      int j = i;
      while (j > 0 && s[j - 1] > intervals[i]) {
        s[j] = s[j - 1];
        j--;
      }
      s[j] = intervals[i];
    }
    median = s[intervalCount / 2];

    float sum = 0;
    int n = 0;
    for (int i = 0; i < intervalCount; i++) {
      if (fabsf(s[i] - median) < median * 0.2f) {
        sum += s[i];
        n++;
      }
    }
    if (intervalCount >= 4 && n * 4 >= intervalCount * 3) locked = true;
    else if (n * 2 < intervalCount) locked = false;
    bpm = locked ? (int)(60000.0f * n / sum + 0.5f) : 0;
  }
};
