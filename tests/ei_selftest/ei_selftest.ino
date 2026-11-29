// Model self-test: classifies sounds generated in code (no mic needed), so we can see how the
// model reacts to known inputs. Prints the Mosquito score for each, once, then repeats every 10 s.
//   silence        all zeros
//   hiss -52 dBFS  white noise at the level the filtered mic gives in a quiet room
//   hiss -34 dBFS  the same noise x8 (GAIN 8)
//   tone 550 Hz    a mosquito-like wingbeat tone with 2nd and 3rd harmonics, -30 dBFS
#include <MozTrap_inferencing.h>

static int16_t audio[EI_CLASSIFIER_RAW_SAMPLE_COUNT];

static int getAudio(size_t offset, size_t length, float *out) {
  numpy::int16_to_float(&audio[offset], out, length);
  return 0;
}

static float classify(const char *name) {
  signal_t signal;
  signal.total_length = EI_CLASSIFIER_RAW_SAMPLE_COUNT;
  signal.get_data = &getAudio;
  ei_impulse_result_t result = {0};
  if (run_classifier(&signal, &result, false) != EI_IMPULSE_OK) { Serial.printf("%-16s error\n", name); return NAN; }
  int mi = strcmp(ei_classifier_inferencing_categories[0], "Mosquito") == 0 ? 0 : 1;
  Serial.printf("%-16s mosquito %.2f\n", name, result.classification[mi].value);
  return result.classification[mi].value;
}

static void fillNoise(float rms) {
  randomSeed(1);
  for (int i = 0; i < EI_CLASSIFIER_RAW_SAMPLE_COUNT; i++)
    audio[i] = (int16_t)constrain((random(-1000, 1001) / 1000.0f) * rms * 1.732f, -32768, 32767);   // uniform, given RMS
}

void setup() {
  Serial.begin(115200);
  delay(1500);
}

void loop() {
  Serial.println("---- model self-test ----");
  memset(audio, 0, sizeof(audio));
  classify("silence");

  fillNoise(32768 * powf(10, -52 / 20.0f));
  classify("hiss -52 dBFS");

  fillNoise(32768 * powf(10, -34 / 20.0f));
  classify("hiss -34 dBFS");

  float a = 32768 * powf(10, -30 / 20.0f);
  for (int i = 0; i < EI_CLASSIFIER_RAW_SAMPLE_COUNT; i++) {
    float t = (float)i / EI_CLASSIFIER_FREQUENCY;
    audio[i] = (int16_t)(a * (sinf(2 * PI * 550 * t) + 0.5f * sinf(2 * PI * 1100 * t) + 0.25f * sinf(2 * PI * 1650 * t)) / 1.75f);
  }
  classify("tone 550 Hz");

  delay(10000);
}
