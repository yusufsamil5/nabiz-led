#include <Preferences.h>
#include "pulse.h"
#include "strip.h"
#include "effects.h"

#define VERSION "1.0"

const int PULSE_PIN = 34;
const int LED_PIN = 13;
const int BOARD_LED = 2;

struct Sample {
  uint16_t raw;
  int16_t signal;
  int16_t threshold;
};

Pulse pulse;
Strip strip;
Effects effects;
Preferences prefs;
QueueHandle_t samples;
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
State state;

volatile bool demo = false;
volatile int demoBpm = 72;
volatile int sensitivity = 1;

uint32_t changed = 0;
char line[64];
int lineLen = 0;

float demoSignal(uint32_t t) {
  static float phase = 0;
  static uint32_t last = 0;
  float dt = min<uint32_t>(t - last, 50);
  last = t;
  phase += dt * demoBpm * (1 + 0.03f * sinf(t * 0.0016f)) / 60000;
  if (phase >= 1) phase -= 1;
  float a = (phase - 0.18f) / 0.07f;
  float b = (phase - 0.45f) / 0.09f;
  float v = 420 * expf(-a * a) + 130 * expf(-b * b);
  return 1850 + v + 60 * sinf(t * 0.0013f) + random(-25, 26);
}

void sensorTask(void *) {
  uint16_t ring[10] = {0};
  uint32_t sum = 0;
  int pos = 0;
  int tick = 0;
  TickType_t wake = xTaskGetTickCount();
  while (true) {
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(2));
    uint32_t t = millis();
    int v = demo ? demoSignal(t) : analogRead(PULSE_PIN);
    sum += v - ring[pos];
    ring[pos] = v;
    pos = (pos + 1) % 10;
    if (++tick % 5) continue;

    static const float levels[] = {180, 80, 35};
    pulse.minAmplitude = levels[sensitivity];
    float raw = sum / 10.0f;
    pulse.add(raw, t);

    float level = pulse.amplitude > 1 ? (pulse.signal - pulse.threshold) / pulse.amplitude + 0.58f : 0;
    portENTER_CRITICAL(&lock);
    state = {pulse.bpm, pulse.finger, pulse.locked, constrain(level, 0.0f, 1.0f), pulse.lastBeat, pulse.beats};
    portEXIT_CRITICAL(&lock);

    if (tick % 10 == 0) {
      Sample s = {(uint16_t)raw, (int16_t)pulse.signal, (int16_t)pulse.threshold};
      xQueueSend(samples, &s, 0);
    }
  }
}

void loadSettings() {
  prefs.begin("nabiz");
  strip.count = constrain(prefs.getInt("count", 30), 1, Strip::MAX_LEDS);
  strip.brightness = prefs.getInt("bright", 120);
  strip.maxCurrent = prefs.getInt("current", 400);
  strip.rgb = prefs.getBool("rgb", false);
  effects.mode = constrain(prefs.getInt("mode", HEART), 0, EFFECT_COUNT - 1);
  effects.autoColor = prefs.getBool("auto", true);
  uint32_t c = prefs.getUInt("color", 0xFF1428);
  effects.color = {(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
  sensitivity = constrain(prefs.getInt("sens", 1), 0, 2);
}

void saveSettings() {
  prefs.putInt("count", strip.count);
  prefs.putInt("bright", strip.brightness);
  prefs.putInt("current", strip.maxCurrent);
  prefs.putBool("rgb", strip.rgb);
  prefs.putInt("mode", effects.mode);
  prefs.putBool("auto", effects.autoColor);
  prefs.putUInt("color", effects.color.r << 16 | effects.color.g << 8 | effects.color.b);
  prefs.putInt("sens", sensitivity);
}

void sendSettings() {
  Serial.printf("S,%s,%d,%d,%d,%d,%d,%d,%02x%02x%02x,%d,%d,%d\n", VERSION, strip.count, strip.brightness,
                strip.maxCurrent, strip.rgb, effects.mode, effects.autoColor, effects.color.r, effects.color.g,
                effects.color.b, sensitivity, demo, demoBpm);
}

void command(char *s) {
  char *arg = strchr(s, ' ');
  if (arg) *arg++ = 0;
  int v = arg ? atoi(arg) : 0;

  if (!strcmp(s, "count")) strip.count = constrain(v, 1, Strip::MAX_LEDS);
  else if (!strcmp(s, "bright")) strip.brightness = constrain(v, 0, 255);
  else if (!strcmp(s, "current")) strip.maxCurrent = constrain(v, 100, 20000);
  else if (!strcmp(s, "rgb")) strip.rgb = v;
  else if (!strcmp(s, "mode")) effects.mode = constrain(v, 0, EFFECT_COUNT - 1);
  else if (!strcmp(s, "auto")) effects.autoColor = v;
  else if (!strcmp(s, "sens")) sensitivity = constrain(v, 0, 2);
  else if (!strcmp(s, "color") && arg) {
    uint32_t c = strtoul(arg, NULL, 16);
    effects.color = {(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
  } else if (!strcmp(s, "demo")) {
    demo = v;
    sendSettings();
    return;
  } else if (!strcmp(s, "demobpm")) {
    demoBpm = constrain(v, 40, 180);
    return;
  } else {
    sendSettings();
    return;
  }
  changed = millis() | 1;
  sendSettings();
}

void readSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      line[lineLen] = 0;
      if (lineLen) command(line);
      lineLen = 0;
    } else if (lineLen < (int)sizeof(line) - 1) {
      line[lineLen++] = c;
    }
  }
}

void sendSamples(const State &d) {
  Sample s;
  while (xQueueReceive(samples, &s, 0)) {
    if (Serial.availableForWrite() < 64) continue;
    Serial.printf("P,%u,%d,%d,%d,%d,%d,%lu\n", s.raw, s.signal, s.threshold, d.bpm, d.finger, d.locked,
                  (unsigned long)d.beats);
  }
}

void sendLeds() {
  static char out[200];
  int n = min(strip.count, 60);
  if (Serial.availableForWrite() < n * 3 + 16) return;
  int p = sprintf(out, "L,%d,", strip.current);
  for (int i = 0; i < n; i++) {
    Color c = strip.led[i * strip.count / n];
    out[p++] = '0' + (c.r >> 2);
    out[p++] = '0' + (c.g >> 2);
    out[p++] = '0' + (c.b >> 2);
  }
  out[p++] = '\n';
  Serial.write((uint8_t *)out, p);
}

void setup() {
  Serial.setTxBufferSize(1024);
  Serial.begin(115200);
  pinMode(BOARD_LED, OUTPUT);
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  loadSettings();
  strip.begin(LED_PIN);
  samples = xQueueCreate(16, sizeof(Sample));
  xTaskCreatePinnedToCore(sensorTask, "sensor", 4096, NULL, 5, NULL, 1);
  sendSettings();
}

void loop() {
  static uint32_t frame = 0;
  static int n = 0;

  readSerial();

  portENTER_CRITICAL(&lock);
  State d = state;
  portEXIT_CRITICAL(&lock);

  sendSamples(d);

  uint32_t t = millis();
  if (t - frame >= 20) {
    frame = t;
    effects.draw(strip, d, t);
    strip.show();
    digitalWrite(BOARD_LED, d.finger && t - d.lastBeat < 100);
    if (n++ % 2 == 0) sendLeds();
  }
  if (changed && t - changed > 2000) {
    changed = 0;
    saveSettings();
  }
  delay(2);
}
