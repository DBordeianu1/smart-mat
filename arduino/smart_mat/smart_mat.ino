// Smart Mat – ESP32 Prototype 2
//
// Pressure sensors:
//   Sensor 1 -> GPIO 34 -> Red
//   Sensor 2 -> GPIO 35 -> Blue
//   Sensor 3 -> GPIO 33 -> Green
//   Sensor 4 -> GPIO 32 -> Yellow
//
// Outputs:
//   WS2812 LED strip DIN -> GPIO 26
//   Speaker amplifier IN -> GPIO 25
//
// secrets.h must contain:
//
// const char *WIFI_SSID = "your wifi name";
// const char *WIFI_PASSWORD = "your wifi password";

#include <WiFi.h>
#include <ESPmDNS.h>
#include <WebSocketsServer.h>
#include <Adafruit_NeoPixel.h>
#include <esp_timer.h>
#include <driver/dac_continuous.h>
#include <driver/gpio.h>
#include "secrets.h"
#include "calm_sounds.h"

// --------------------------------------------------
// Configuration
// --------------------------------------------------

const char MAT_MODEL[] = "PU-2101";
const char HOSTNAME[] = "smartmat";

const int LED_PIN = 26;

// Keep this equal to the number that currently lights
// your entire LED strip.
const int LED_COUNT = 100;

const int SPEAKER_PIN = 25;

// Highest red + green + blue for a solid colour on the whole strip.
const int MAX_SOLID_COLOR_TOTAL = 220;

// Set this to false to switch Game Mode off while testing the other modes.
const bool GAME_MODE_ENABLED = true;

const int SENSOR_COUNT = 4;
// Each pad's section of the strip, in sensor order. 0 is the first LED from the
// data wire. Along the strip: blue 18, red 30, yellow 28, then green 24.
const int GAME_PAD_FIRST_LED[SENSOR_COUNT] = {18, 0, 76, 48};
const int GAME_PAD_LED_COUNT[SENSOR_COUNT] = {30, 18, 24, 28};
const uint8_t GAME_PAD_COLORS[SENSOR_COUNT][3] = {
  {255, 0, 0},
  {0, 70, 255},
  {0, 255, 40},
  {255, 170, 20}
};

const int PRESSURE_PINS[SENSOR_COUNT] = {
  34, // Sensor 1
  35, // Sensor 2
  33, // Sensor 3
  32  // Sensor 4
};

// Change these only if the Serial Monitor readings require it.
const int PRESSURE_ON_THRESHOLD = 750;
const int PRESSURE_OFF_THRESHOLD = 600;

const unsigned long PRESSURE_DEBOUNCE_MS = 80;

// A pad that is held down turns its light off after this long. Release the pad
// and press it again to light it again.
const unsigned long PAD_LIGHT_TIMEOUT_MS = 5000;
// How long one wave takes to cross the strip. Each calm clip is cut to the
// same length as its wave.
const unsigned long CALM_WAVE_MS = 1600;
// A slower wave for the slightly longer princess clip.
const unsigned long LONG_WAVE_MS = 1700;
// A faster wave for the short glissando clip.
const unsigned long SHORT_WAVE_MS = 1000;
// A quick wave for the short celesta clip.
const unsigned long CELESTA_WAVE_MS = 900;
// Time between redraws of the wave.
const unsigned long CALM_WAVE_FRAME_MS = 14;
const int CALM_WAVE_TAIL_PIXELS = 45;

// How long the strip stays lit for a flash with no sound (switching calm mode),
// to match a normal tap on a pressure pad. Flashes with a
// sound last as long as the sound.
const unsigned long FLASH_MS = 800;

Adafruit_NeoPixel strip(
  LED_COUNT,
  LED_PIN,
  NEO_GRB + NEO_KHZ800
);

WebSocketsServer webSocket(8080);

// --------------------------------------------------
// State
// --------------------------------------------------

bool lightsOn = false;
bool calmOn = false;

// The mat starts on so the pressure pads work without the app.
bool matOn = true;

int brightness = 80;

// Volume remains unchanged.
int volume = 60;

bool sensorPressed[SENSOR_COUNT] = {
  false,
  false,
  false,
  false
};

bool sensorCandidate[SENSOR_COUNT] = {
  false,
  false,
  false,
  false
};

unsigned long sensorCandidateSince[SENSOR_COUNT] = {
  0,
  0,
  0,
  0
};

// 0 = no sensor
// 1–4 = active pressure sensor
int activeSensor = 0;
unsigned long padLitSince = 0;
bool padLightTimedOut = false;
int gameTarget = 0;  // Zero means Game Mode is off.

bool calmWaveActive = false;
uint8_t calmWaveRed = 0;
uint8_t calmWaveGreen = 0;
uint8_t calmWaveBlue = 0;
int calmWaveHead = 0;
unsigned long calmWaveDurationMs = CALM_WAVE_MS;
unsigned long calmWaveStarted = 0;
unsigned long lastCalmWaveFrame = 0;

void updateCalmWave();

void waitWithCalmWave(unsigned long durationMs) {
  if (!calmWaveActive) {
    delay(durationMs);
    return;
  }

  unsigned long started = millis();
  while (millis() - started < durationMs) {
    updateCalmWave();
    delay(1);
  }
}

// Calm mode makes sounds quieter. This is the share of the normal volume that
// calm mode uses.
const int CALM_LEVEL_PERCENT = 20;

// Turns the app's volume (0-100) into a speaker level (0-255). Hearing isn't
// linear, so the volume is squared: the slider's steps then sound more even.
// `share` is the percentage of that level to use.
int speakerLevel(int share) {
  long level = (long)volume * volume * 255 / 10000;
  return max(1L, level * share / 100);
}

// Calm mode always lights the strip at full brightness, whatever the app's
// brightness is set to.
int lightLevel() {
  return calmOn ? 100 : brightness;
}

// --------------------------------------------------
// Speaker
// --------------------------------------------------

void stopSpeaker() {
  dacDisable(SPEAKER_PIN);

  // Holds the speaker line at zero while nothing is playing. A disconnected line
  // picks up noise, for example from the LED strip while it animates.
  gpio_config_t config = {};
  config.pin_bit_mask = 1ULL << SPEAKER_PIN;
  config.mode = GPIO_MODE_OUTPUT;
  gpio_set_level((gpio_num_t)SPEAKER_PIN, 0);
  gpio_config(&config);
}

// The square wave is toggled by a timer rather than by the main loop. Sending a
// frame to the strip takes about 3 ms, which would otherwise break up the tone
// whenever the calm wave is animating.
esp_timer_handle_t toneTimer = nullptr;
volatile uint8_t toneLevel = 0;
volatile bool toneHigh = false;

void toggleSpeaker(void *) {
  toneHigh = !toneHigh;
  dacWrite(SPEAKER_PIN, toneHigh ? toneLevel : 0);
}

void playToneWithVolume(int frequency, int durationMs) {
  if (volume <= 0 || frequency <= 0 || durationMs <= 0) {
    stopSpeaker();
    return;
  }

  int outputLevel = speakerLevel(calmOn ? CALM_LEVEL_PERCENT : 100);

  if (toneTimer == nullptr) {
    esp_timer_create_args_t timerArgs = {};
    timerArgs.callback = toggleSpeaker;
    timerArgs.name = "tone";
    esp_timer_create(&timerArgs, &toneTimer);
  }

  toneLevel = outputLevel;
  toneHigh = false;

  unsigned long halfPeriodUs = 500000UL / frequency;
  esp_timer_start_periodic(toneTimer, halfPeriodUs);

  // Keeps the calm wave moving while the timer plays the tone.
  waitWithCalmWave(durationMs);

  esp_timer_stop(toneTimer);
  stopSpeaker();
}

// Calm sounds are sine waves that fade in and out, which is much softer than
// the square wave used by the normal sounds.
const unsigned long CALM_SAMPLE_US = 100;
const unsigned long CALM_FADE_IN_MS = 50;
const unsigned long CALM_FADE_OUT_MS = 300;

esp_timer_handle_t calmToneTimer = nullptr;
volatile float calmPhaseStep = 0;
volatile float calmPhase = 0;
volatile uint32_t calmSample = 0;
volatile uint32_t calmSampleCount = 0;

void writeCalmSample(void *) {
  if (calmSample >= calmSampleCount) {
    dacWrite(SPEAKER_PIN, 0);
    return;
  }

  const uint32_t fadeIn = CALM_FADE_IN_MS * 1000 / CALM_SAMPLE_US;
  const uint32_t fadeOut = CALM_FADE_OUT_MS * 1000 / CALM_SAMPLE_US;
  uint32_t remaining = calmSampleCount - calmSample;

  float envelope = 1.0f;
  if (calmSample < fadeIn) {
    envelope = (float)calmSample / fadeIn;
  }
  if (remaining < fadeOut) {
    envelope = min(envelope, (float)remaining / fadeOut);
  }

  float wave = (1.0f + sinf(calmPhase)) / 2.0f;
  dacWrite(SPEAKER_PIN, (uint8_t)(wave * envelope * toneLevel));

  calmPhase += calmPhaseStep;
  if (calmPhase >= TWO_PI) {
    calmPhase -= TWO_PI;
  }
  calmSample++;
}

void playCalmNote(int frequency, int durationMs) {
  if (volume <= 0) {
    stopSpeaker();
    waitWithCalmWave(durationMs);
    return;
  }

  if (calmToneTimer == nullptr) {
    esp_timer_create_args_t timerArgs = {};
    timerArgs.callback = writeCalmSample;
    timerArgs.name = "calmTone";
    esp_timer_create(&timerArgs, &calmToneTimer);
  }

  toneLevel = speakerLevel(calmOn ? CALM_LEVEL_PERCENT : 100);
  calmPhaseStep = TWO_PI * frequency * CALM_SAMPLE_US / 1000000.0f;
  calmPhase = 0;
  calmSample = 0;
  calmSampleCount = durationMs * 1000UL / CALM_SAMPLE_US;

  esp_timer_start_periodic(calmToneTimer, CALM_SAMPLE_US);
  waitWithCalmWave(durationMs);
  esp_timer_stop(calmToneTimer);
  stopSpeaker();
}

// Plays a recorded clip from calm_sounds.h. The DAC's DMA hardware times each
// sample, so Wi-Fi and LED updates can't distort the sound.
const uint32_t CLIP_CHUNK_SAMPLES = 256;
// Share of the app's volume used for clips. It is higher than the calm tones' share
// because very quiet clips break up into static as they fade out.
const int CALM_CLIP_LEVEL_PERCENT = 50;
// A clip swings around a resting level above zero. The output glides up to that
// level before the clip and back down after it (150 ms each), because a sudden
// change is heard as a click or crackle.
const uint32_t CLIP_GLIDE_SAMPLES = CALM_CLIP_RATE * 150 / 1000;

void playCalmClip(const uint8_t *data, uint32_t length) {
  unsigned long durationMs = (uint64_t)length * 1000 / CALM_CLIP_RATE;

  if (volume <= 0) {
    stopSpeaker();
    waitWithCalmWave(durationMs);
    return;
  }

  stopSpeaker();

  dac_continuous_config_t config = {};
  config.chan_mask = DAC_CHANNEL_MASK_CH0;  // CH0 is GPIO 25.
  config.desc_num = 8;
  config.buf_size = CLIP_CHUNK_SAMPLES * 2;
  config.freq_hz = CALM_CLIP_RATE;
  // The default clock can't go as low as 16000 Hz.
  config.clk_src = DAC_DIGI_CLK_SRC_APLL;
  config.chan_mode = DAC_CHANNEL_MODE_SIMUL;

  dac_continuous_handle_t dac = nullptr;
  if (dac_continuous_new_channels(&config, &dac) != ESP_OK) {
    Serial.println("Could not start clip playback.");
    return;
  }
  dac_continuous_enable(dac);

  int level = speakerLevel(CALM_CLIP_LEVEL_PERCENT);
  uint8_t chunk[CLIP_CHUNK_SAMPLES];

  float resting = 128.0f * level / 255.0f;
  uint32_t clipEnd = CLIP_GLIDE_SAMPLES + length;
  uint32_t glideEnd = clipEnd + CLIP_GLIDE_SAMPLES;

  // After that, enough silence is sent to replace everything in the 8 audio
  // buffers, so the hardware has no old sound left to repeat.
  uint32_t totalSamples = glideEnd + 9 * CLIP_CHUNK_SAMPLES;

  for (uint32_t start = 0; start < totalSamples; start += CLIP_CHUNK_SAMPLES) {
    for (uint32_t i = 0; i < CLIP_CHUNK_SAMPLES; i++) {
      uint32_t position = start + i;
      float value = 0;

      if (position < CLIP_GLIDE_SAMPLES) {
        float progress = (float)position / CLIP_GLIDE_SAMPLES;
        value = resting * (1.0f - cosf(PI * progress)) / 2.0f;
      } else if (position < clipEnd) {
        int sample = data[position - CLIP_GLIDE_SAMPLES] - 128;
        value = resting + sample * level / 255.0f;
      } else if (position < glideEnd) {
        float progress = (float)(position - clipEnd) / CLIP_GLIDE_SAMPLES;
        value = resting * (1.0f + cosf(PI * progress)) / 2.0f;
      }

      chunk[i] = constrain((int)lroundf(value), 0, 255);
    }

    size_t written = 0;
    dac_continuous_write(dac, chunk, CLIP_CHUNK_SAMPLES, &written, -1);
    updateCalmWave();
  }

  dac_continuous_disable(dac);
  dac_continuous_del_channels(dac);
  stopSpeaker();
}

// The calm tones last about 2 seconds.
// Sensor 1: gentle rising chime.
void playSensor1Sound() {
  if (calmOn) {
    playCalmClip(MALLET_CLIP, sizeof(MALLET_CLIP));
    return;
  }

  playToneWithVolume(600, 120);
  waitWithCalmWave(40);
  playToneWithVolume(800, 160);
}

// Sensor 2: friendly double beep.
void playSensor2Sound() {
  if (calmOn) {
    calmWaveDurationMs = LONG_WAVE_MS;
    playCalmClip(PRINCESS_CLIP, sizeof(PRINCESS_CLIP));
    calmWaveDurationMs = CALM_WAVE_MS;
    return;
  }

  playToneWithVolume(700, 140);
  waitWithCalmWave(90);
  playToneWithVolume(700, 140);
}

// Sensor 3: low-high-low pattern.
void playSensor3Sound() {
  if (calmOn) {
    calmWaveDurationMs = CELESTA_WAVE_MS;
    playCalmClip(CELESTA_CLIP, sizeof(CELESTA_CLIP));
    calmWaveDurationMs = CALM_WAVE_MS;
    return;
  }

  playToneWithVolume(550, 100);
  waitWithCalmWave(40);
  playToneWithVolume(750, 130);
  waitWithCalmWave(40);
  playToneWithVolume(550, 100);
}

// Sensor 4: three short beeps.
void playSensor4Sound() {
  if (calmOn) {
    calmWaveDurationMs = SHORT_WAVE_MS;
    playCalmClip(GLISSANDO_CLIP, sizeof(GLISSANDO_CLIP));
    calmWaveDurationMs = CALM_WAVE_MS;
    return;
  }

  playToneWithVolume(650, 90);
  waitWithCalmWave(60);
  playToneWithVolume(650, 90);
  waitWithCalmWave(60);
  playToneWithVolume(650, 90);
}

// Praise: bright four-note rising "good dog" tune (C5, E5, G5, C6).
void playPraiseSound() {
  if (calmOn) {
    playCalmNote(262, 450);
    waitWithCalmWave(66);
    playCalmNote(330, 450);
    waitWithCalmWave(66);
    playCalmNote(392, 450);
    waitWithCalmWave(66);
    playCalmNote(523, 450);
    return;
  }

  playToneWithVolume(523, 110);
  waitWithCalmWave(30);
  playToneWithVolume(659, 110);
  waitWithCalmWave(30);
  playToneWithVolume(784, 110);
  waitWithCalmWave(30);
  playToneWithVolume(1047, 260);
}

// Whistle: a rising slide, a fast trill, then a falling tail, like a dog whistle.
void playWhistleSound() {
  for (int frequency = 1800; frequency <= 3000; frequency += 100) {
    playToneWithVolume(frequency, 15);
  }

  for (int i = 0; i < 12; i++) {
    playToneWithVolume(3000, 20);
    playToneWithVolume(2800, 20);
  }

  for (int frequency = 3000; frequency >= 2200; frequency -= 100) {
    playToneWithVolume(frequency, 15);
  }
}

void playSensorSound(int sensorNumber) {
  // Outside calm mode, each pad plays the same sound as the app button of its
  // colour.
  if (!calmOn) {
    switch (sensorNumber) {
      case 1:  // Red
        playPraiseSound();
        break;

      case 2:  // Blue
        playWhistleSound();
        break;

      case 3:  // Green
        playSensor1Sound();
        break;

      case 4:  // Yellow
        playSensor2Sound();
        break;
    }
    return;
  }

  switch (sensorNumber) {
    case 1:
      playSensor1Sound();
      break;

    case 2:
      playSensor2Sound();
      break;

    case 3:
      playSensor3Sound();
      break;

    case 4:
      playSensor4Sound();
      break;
  }
}

// --------------------------------------------------
// LEDs
// --------------------------------------------------

void drawCalmWave() {
  int level = lightLevel();
  strip.clear();

  int firstPixel = max(0, calmWaveHead - CALM_WAVE_TAIL_PIXELS + 1);
  int lastPixel = min(calmWaveHead, LED_COUNT - 1);

  for (int pixel = firstPixel; pixel <= lastPixel; pixel++) {
    int tailLevel = CALM_WAVE_TAIL_PIXELS - (calmWaveHead - pixel);
    int scale = level * tailLevel;
    int divisor = 100 * CALM_WAVE_TAIL_PIXELS;
    strip.setPixelColor(pixel, strip.Color(
      calmWaveRed * scale / divisor,
      calmWaveGreen * scale / divisor,
      calmWaveBlue * scale / divisor
    ));
  }

  strip.show();
}

void updateCalmWave() {
  unsigned long now = millis();

  if (!calmWaveActive || now - lastCalmWaveFrame < CALM_WAVE_FRAME_MS) {
    return;
  }

  lastCalmWaveFrame = now;
  // The position comes from the time passed, so the speed stays the same however
  // often this is called.
  calmWaveHead = (now - calmWaveStarted) *
    (LED_COUNT + CALM_WAVE_TAIL_PIXELS - 1) / calmWaveDurationMs;
  // The wave crosses the strip once, then the strip stays dark.
  if (calmWaveHead >= LED_COUNT + CALM_WAVE_TAIL_PIXELS - 1) {
    calmWaveActive = false;
    strip.clear();
    strip.show();
    return;
  }

  drawCalmWave();
}

void setStripColor(
  uint8_t red,
  uint8_t green,
  uint8_t blue
) {
  if (gameTarget != 0) {
    return;
  }

  if (calmOn) {
    // Every new trigger starts again from the beginning.
    calmWaveHead = 0;
    calmWaveActive = true;
    calmWaveRed = red;
    calmWaveGreen = green;
    calmWaveBlue = blue;
    lastCalmWaveFrame = millis();
    calmWaveStarted = lastCalmWaveFrame;
    drawCalmWave();
    return;
  }

  calmWaveActive = false;
  int level = lightLevel();

  int adjustedRed =
    (red * level) / 100;

  int adjustedGreen =
    (green * level) / 100;

  int adjustedBlue =
    (blue * level) / 100;

  // Mixed colours such as yellow draw much more current when the whole strip is
  // lit, which can dip the supply and restart the ESP32. Dim them to the limit,
  // keeping the same hue.
  int total = adjustedRed + adjustedGreen + adjustedBlue;
  if (total > MAX_SOLID_COLOR_TOTAL) {
    adjustedRed = adjustedRed * MAX_SOLID_COLOR_TOTAL / total;
    adjustedGreen = adjustedGreen * MAX_SOLID_COLOR_TOTAL / total;
    adjustedBlue = adjustedBlue * MAX_SOLID_COLOR_TOTAL / total;
  }

  uint32_t color = strip.Color(
    adjustedRed,
    adjustedGreen,
    adjustedBlue
  );

  for (int i = 0; i < LED_COUNT; i++) {
    strip.setPixelColor(i, color);
  }

  strip.show();

  // Troubleshooting: what was just sent to the strip (remove when fixed).
  Serial.printf(
    "LED data -> GPIO %d: R=%d G=%d B=%d (brightness %d%%)\n",
    LED_PIN, adjustedRed, adjustedGreen, adjustedBlue, level
  );
}

void turnLightsOff() {
  if (gameTarget != 0) {
    return;
  }

  calmWaveActive = false;
  strip.clear();
  strip.show();
}

// The strip is off unless lights are switched on (or flashing).
// Calm mode doesn't turn lights on. It only changes how they look
// when they are on: one travelling wave at full brightness.
void showNormalLights() {
  if (!lightsOn) {
    turnLightsOff();
    return;
  }

  setStripColor(255, 170, 25);
}

// Used when a sound or pad press ends. In calm mode the wave finishes its one
// pass by itself, so nothing is redrawn here.
void restoreLightsAfterTrigger() {
  if (calmOn) {
    return;
  }

  showNormalLights();
}

// Each pressure pad keeps its assigned colour in both modes.
void showSensorColor(int sensorNumber) {
  // A pad held past the timeout stays dark until it is pressed again.
  if (padLightTimedOut && sensorNumber == activeSensor) {
    showNormalLights();
    return;
  }

  switch (sensorNumber) {
    case 1:
      // Sensor 1: red.
      setStripColor(255, 0, 0);
      break;

    case 2:
      // Sensor 2: blue.
      setStripColor(0, 70, 255);
      break;

    case 3:
      // Sensor 3: green.
      setStripColor(0, 255, 40);
      break;

    case 4:
      // Sensor 4: yellow.
      setStripColor(255, 170, 20);
      break;

    default:
      showNormalLights();
      break;
  }
}

// Lights the strip in the given colour, then puts it back how it was. With an
// `action` (a sound) the lights last exactly as long as the action. Without one,
// they last FLASH_MS. Calm mode animates the same colour as a wave.
// While a pressure pad is lighting the strip, it only runs `action`.
void flashLightsDuring(
  void (*action)(),
  uint8_t red,
  uint8_t green,
  uint8_t blue
) {
  if (gameTarget != 0 || activeSensor != 0) {
    if (action != nullptr) {
      action();
    }

    return;
  }

  bool lightsWereOn = lightsOn;

  lightsOn = true;

  setStripColor(red, green, blue);

  if (action != nullptr) {
    // The lights stay on exactly as long as the sound.
    action();
  } else {
    // No sound: hold the flash for FLASH_MS.
    waitWithCalmWave(FLASH_MS);
  }

  lightsOn = lightsWereOn;
  restoreLightsAfterTrigger();
}

// The mode-change flash uses warm yellow.
void flashLights() {
  flashLightsDuring(nullptr, 255, 170, 25);
}

// --------------------------------------------------
// Game Mode
// --------------------------------------------------

void showGameTarget() {
  int padIndex = gameTarget - 1;
  const uint8_t *color = GAME_PAD_COLORS[padIndex];
  uint32_t pixelColor = strip.Color(
    color[0] * brightness / 100,
    color[1] * brightness / 100,
    color[2] * brightness / 100
  );

  strip.clear();
  int firstPixel = GAME_PAD_FIRST_LED[padIndex];
  int endPixel = firstPixel + GAME_PAD_LED_COUNT[padIndex];
  for (int pixel = firstPixel; pixel < endPixel; pixel++) {
    strip.setPixelColor(pixel, pixelColor);
  }
  strip.show();
}

void nextGameTarget() {
  int previousTarget = gameTarget;
  if (previousTarget == 0) {
    gameTarget = random(1, SENSOR_COUNT + 1);
  } else {
    gameTarget = random(1, SENSOR_COUNT);
    if (gameTarget >= previousTarget) {
      gameTarget++;
    }
  }

  showGameTarget();
}

void setGameMode(bool enabled) {
  if (enabled == (gameTarget != 0)) {
    return;
  }

  if (enabled) {
    calmWaveActive = false;
    nextGameTarget();
  } else {
    gameTarget = 0;
    if (activeSensor != 0) {
      showSensorColor(activeSensor);
    } else {
      showNormalLights();
    }
  }
}

// --------------------------------------------------
// Pressure sensors
// --------------------------------------------------

bool updateDebouncedSensor(
  int rawValue,
  bool currentState,
  bool &candidateState,
  unsigned long &candidateSince
) {
  bool requestedState = currentState;

  if (
    !currentState &&
    rawValue >= PRESSURE_ON_THRESHOLD
  ) {
    requestedState = true;
  } else if (
    currentState &&
    rawValue <= PRESSURE_OFF_THRESHOLD
  ) {
    requestedState = false;
  }

  if (requestedState != candidateState) {
    candidateState = requestedState;
    candidateSince = millis();
  }

  if (
    candidateState != currentState &&
    millis() - candidateSince >= PRESSURE_DEBOUNCE_MS
  ) {
    return candidateState;
  }

  return currentState;
}

void reportPressureState() {
  for (int i = 0; i < SENSOR_COUNT; i++) {
    String message =
      String("PAD") +
      String(i + 1) +
      ":" +
      String(sensorPressed[i] ? 1 : 0);

    webSocket.broadcastTXT(message);
  }

  webSocket.broadcastTXT(
    String("PLAY:") +
    String(activeSensor != 0 ? 1 : 0)
  );

  webSocket.broadcastTXT(
    String("ACTIVE:") +
    String(activeSensor)
  );
}

void printSensorChange(
  int sensorIndex,
  int rawValue
) {
  Serial.print("Sensor ");
  Serial.print(sensorIndex + 1);
  Serial.print(" on GPIO ");
  Serial.print(PRESSURE_PINS[sensorIndex]);
  Serial.print(": ");
  Serial.print(rawValue);

  if (sensorPressed[sensorIndex]) {
    Serial.println(" PRESSED");
  } else {
    Serial.println(" released");
  }
}

void updatePressureSensors() {
  bool stateChanged = false;
  bool gameTargetPressed = false;

  for (int i = 0; i < SENSOR_COUNT; i++) {
    int rawValue = analogRead(PRESSURE_PINS[i]);
    bool oldState = sensorPressed[i];

    sensorPressed[i] = updateDebouncedSensor(
      rawValue,
      sensorPressed[i],
      sensorCandidate[i],
      sensorCandidateSince[i]
    );

    if (sensorPressed[i] != oldState) {
      stateChanged = true;
      printSensorChange(i, rawValue);

      // Only a new debounced press can count as a tap.
      if (sensorPressed[i] && gameTarget == i + 1) {
        gameTargetPressed = true;
      }
    }
  }

  if (!stateChanged) {
    return;
  }

  int newActiveSensor = 0;

  // Check from sensor 4 down to sensor 1.
  // The highest-numbered pressed sensor has priority.
  for (int i = SENSOR_COUNT - 1; i >= 0; i--) {
    if (sensorPressed[i]) {
      newActiveSensor = i + 1;
      break;
    }
  }

  bool activeSensorChanged =
    newActiveSensor != activeSensor;

  activeSensor = newActiveSensor;

  if (gameTarget != 0) {
    reportPressureState();
    if (gameTargetPressed) {
      playPraiseSound();
      nextGameTarget();
    }
    return;
  }

  if (activeSensorChanged) {
    if (activeSensor == 0) {
      Serial.println("All pressure sensors released.");
      padLightTimedOut = false;
      restoreLightsAfterTrigger();
    } else {
      Serial.print("Active pressure sensor: ");
      Serial.println(activeSensor);

      padLightTimedOut = false;
      padLitSince = millis();
      showSensorColor(activeSensor);
      playSensorSound(activeSensor);
    }
  }

  reportPressureState();
}

// Turns off the light of a pad that has been held down for too long.
void updatePadLightTimeout() {
  if (activeSensor == 0 || gameTarget != 0 || padLightTimedOut) {
    return;
  }

  if (millis() - padLitSince < PAD_LIGHT_TIMEOUT_MS) {
    return;
  }

  padLightTimedOut = true;
  restoreLightsAfterTrigger();
}

// --------------------------------------------------
// WebSocket status
// --------------------------------------------------

// Turns the mat on or off and tells every connected app.
// Turning it off also switches everything off and forgets pad presses,
// so a pad held while turning back on counts as a new press.
void setMatPower(bool on) {
  matOn = on;

  if (!on) {
    lightsOn = false;
    calmOn = false;
    stopSpeaker();

    activeSensor = 0;
    padLightTimedOut = false;
    gameTarget = 0;

    for (int i = 0; i < SENSOR_COUNT; i++) {
      sensorPressed[i] = false;
      sensorCandidate[i] = false;
    }

    turnLightsOff();
    reportPressureState();
  }

  webSocket.broadcastTXT(
    String("POWER:") + String(matOn ? 1 : 0)
  );
}

void reportStatus(uint8_t clientNumber) {
  webSocket.sendTXT(
    clientNumber,
    String("MODEL:") + MAT_MODEL
  );

  webSocket.sendTXT(
    clientNumber,
    String("POWER:") + String(matOn ? 1 : 0)
  );

  webSocket.sendTXT(
    clientNumber,
    String("VOL:") + String(volume)
  );

  webSocket.sendTXT(
    clientNumber,
    String("PLAY:") +
    String(activeSensor != 0 ? 1 : 0)
  );

  webSocket.sendTXT(
    clientNumber,
    String("ACTIVE:") +
    String(activeSensor)
  );

  for (int i = 0; i < SENSOR_COUNT; i++) {
    String message =
      String("PAD") +
      String(i + 1) +
      ":" +
      String(sensorPressed[i] ? 1 : 0);

    webSocket.sendTXT(clientNumber, message);
  }
}

// --------------------------------------------------
// WebSocket commands
// --------------------------------------------------

void handleCommand(
  uint8_t clientNumber,
  String command
) {
  command.trim();

  if (command.length() == 0) {
    return;
  }

  Serial.print("WebSocket command: ");
  Serial.println(command);

  char commandType = command.charAt(0);

  // While the mat is off, only these commands are accepted.
  bool allowedWhileOff =
    commandType == 'O' ||
    commandType == 'X' ||
    commandType == 'V' ||
    commandType == 'B' ||
    commandType == '?';

  if (!matOn && !allowedWhileOff) {
    Serial.println("Mat is off, ignoring command.");
    return;
  }

  switch (commandType) {
    case 'O':
      setMatPower(
        command.length() > 1 &&
        command.charAt(1) == '1'
      );
      break;

    case 'G':
      if (!GAME_MODE_ENABLED) {
        Serial.println("Game Mode is disabled, ignoring command.");
        break;
      }

      if (command == "G1" || command == "G0") {
        setGameMode(command == "G1");
      }
      break;

    case 'L':
      lightsOn =
        command.length() > 1 &&
        command.charAt(1) == '1';

      if (activeSensor == 0) {
        showNormalLights();
      }
      break;

    case 'C':
      calmOn =
        command.length() > 1 &&
        command.charAt(1) == '1';

      if (activeSensor != 0) {
        // A pad is lighting the strip: recolour it for the new mode.
        showSensorColor(activeSensor);
      } else {
        // Flash the lights in the new look (a wave or a solid light), so
        // the user can see which mode the mat is in now.
        flashLights();
      }
      break;

    case 'S':
      // Sound: green.
      // In calm mode it plays the same clip as the green pad.
      flashLightsDuring(calmOn ? playSensor3Sound : playSensor1Sound, 0, 255, 40);
      break;

    case 'W':
      // Whistle: blue.
      flashLightsDuring(calmOn ? playSensor2Sound : playWhistleSound, 0, 70, 255);
      break;

    case 'P':
      // Praise: red.
      flashLightsDuring(calmOn ? playSensor1Sound : playPraiseSound, 255, 0, 0);
      break;

    case 'F':
      // Double beep: warm yellow.
      flashLightsDuring(calmOn ? playSensor4Sound : playSensor2Sound, 255, 170, 25);
      break;

    case 'X': {
      bool stoppingGame = gameTarget != 0;
      gameTarget = 0;
      lightsOn = false;
      calmOn = false;
      stopSpeaker();

      if (activeSensor == 0 || stoppingGame) {
        turnLightsOff();
      } else if (calmWaveActive) {
        showSensorColor(activeSensor);
      }
      break;

    }

    case 'V':
      if (command.length() > 1) {
        volume = constrain(
          command.substring(1).toInt(),
          0,
          100
        );

        webSocket.broadcastTXT(
          String("VOL:") + String(volume)
        );
      }
      break;

    case 'B':
      if (command.length() > 1) {
        brightness = constrain(
          command.substring(1).toInt(),
          0,
          100
        );

        if (gameTarget != 0) {
          showGameTarget();
        } else if (activeSensor != 0) {
          showSensorColor(activeSensor);
        } else {
          showNormalLights();
        }
      }
      break;

    case '?':
      reportStatus(clientNumber);
      break;
  }
}

void webSocketEvent(
  uint8_t clientNumber,
  WStype_t type,
  uint8_t *payload,
  size_t length
) {
  switch (type) {
    case WStype_CONNECTED: {
      IPAddress clientIP =
        webSocket.remoteIP(clientNumber);

      Serial.print("Website connected from ");
      Serial.println(clientIP);

      reportStatus(clientNumber);
      break;
    }

    case WStype_DISCONNECTED:
      Serial.println("Website disconnected.");
      break;

    case WStype_TEXT: {
      String command;

      for (size_t i = 0; i < length; i++) {
        command += (char)payload[i];
      }

      handleCommand(clientNumber, command);
      break;
    }

    default:
      break;
  }
}

// --------------------------------------------------
// Wi-Fi
// --------------------------------------------------

const unsigned long WIFI_RETRY_MS = 15000;
unsigned long lastWiFiAttempt = 0;
bool wifiWasConnected = false;
bool webSocketStarted = false;
bool mdnsStarted = false;

void connectToWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);

  Serial.print("Connecting to \"");
  Serial.print(WIFI_SSID);
  Serial.println("\"");

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  lastWiFiAttempt = millis();
}

void updateWiFi() {
  if (WiFi.status() != WL_CONNECTED) {
    if (wifiWasConnected) {
      Serial.println("Wi-Fi disconnected.");
      wifiWasConnected = false;
      lastWiFiAttempt = millis();

      if (mdnsStarted) {
        MDNS.end();
        mdnsStarted = false;
      }
    }

    if (millis() - lastWiFiAttempt >= WIFI_RETRY_MS) {
      Serial.println("Retrying Wi-Fi connection...");
      lastWiFiAttempt = millis();
      WiFi.reconnect();
    }

    return;
  }

  if (wifiWasConnected) {
    return;
  }

  wifiWasConnected = true;
  Serial.println("Wi-Fi connection successful!");

  Serial.print("SSID: ");
  Serial.println(WiFi.SSID());

  Serial.print("Signal: ");
  Serial.print(WiFi.RSSI());
  Serial.println(" dBm");

  Serial.print("IP address: ");
  Serial.println(WiFi.localIP());

  mdnsStarted = MDNS.begin(HOSTNAME);
  if (mdnsStarted) {
    MDNS.addService("ws", "tcp", 8080);

    Serial.print("Mat hostname: ");
    Serial.print(HOSTNAME);
    Serial.println(".local");

    Serial.print(
      "Permanent WebSocket name: ws://"
    );
    Serial.print(HOSTNAME);
    Serial.println(".local:8080");
  } else {
    Serial.println("Could not start mDNS.");
  }

  if (!webSocketStarted) {
    webSocket.begin();
    webSocket.onEvent(webSocketEvent);

    Serial.println(
      "WebSocket server started on port 8080."
    );
    webSocketStarted = true;
  }
}

// --------------------------------------------------
// Setup
// --------------------------------------------------

void setup() {
  Serial.begin(115200);
  delay(500);

  for (int i = 0; i < SENSOR_COUNT; i++) {
    pinMode(PRESSURE_PINS[i], INPUT);
  }

  analogReadResolution(12);

  strip.begin();
  strip.clear();
  strip.show();

  stopSpeaker();

  connectToWiFi();

  Serial.println("Pressure sensor assignments:");
  Serial.println("Sensor 1: GPIO 34, red");
  Serial.println("Sensor 2: GPIO 35, blue");
  Serial.println("Sensor 3: GPIO 33, green");
  Serial.println("Sensor 4: GPIO 32, yellow");
  Serial.println("Smart Mat is ready.");
}

// --------------------------------------------------
// Main loop
// --------------------------------------------------

void loop() {
  if (webSocketStarted && wifiWasConnected) {
    webSocket.loop();
  }

  if (matOn) {
    updatePressureSensors();
    updatePadLightTimeout();
    updateCalmWave();
  }

  updateWiFi();

  delay(5);
}
