// Compares the FFT drivers for the MDF echo canceller (MDFEchoCancellation), written for an ESP32-S3
// with PSRAM: MDF at 8 kHz (blocks of 128, FFT of 256) and 16 kHz (blocks of 256, FFT of 512) with a
// 128 ms tail, on the same synthetic echo. It first checks each driver against a direct DFT, the way MDF
// uses it (forward: bins 0..N/2; inverse from bins 0..N/2, N x the signal). Then it prints the CPU per
// second of audio, the dB removed, the time of one FFT pair (forward + reverse) and the memory taken.
//
// Needs https://github.com/pschatzmann/esp32-fft and https://github.com/pschatzmann/kissfft; the
// Espressif driver uses esp-dsp, part of the ESP32 core.
//
// Results on an ESP32-S3 at 240 MHz (Arduino core 3, -Os build, the FFT drivers compiled with -O2):
//
//   FFT            8 kHz CPU   16 kHz CPU   FFT pair 256 / 512   dB removed
//   ESP32FFT         18.6 %      41.7 %        279 / 574 us       41.8 / 41.5
//   RealFFT          21.9 %      51.5 %        341 / 722 us       41.8 / 41.5
//   EspressifFFT     22.2 %      50.6 %        370 / 757 us       41.8 / 41.5
//   KissFFT          47.3 %     105.0 %      1282 / 2729 us       21.7 / 13.7
//
// KissFFT is built with 16 bit integers on Arduino (FIXED_POINT in kiss_arduino_config.h of kissfft):
// that limits how much echo MDF removes. With float (or 32 bit) it removes as much as the others.
//
// AudioFixedFFT (float, int32, int16) does not work with MDF (0.6 / 0.1 dB removed) and is slower:
// it is left out.
#include "AudioTools.h"
#include "AudioTools/FFT/AudioRealFFT.h"
#include "AudioTools/FFT/AudioKissFFT.h"
#include "AudioTools/FFT/AudioESP32FFT.h"
#include "AudioTools/FFT/AudioEspressifFFT.h"
#include "AudioTools/AEC/MDFEchoCancellation.h"
using namespace audio_tools;

static const int kSeconds = 6;
static const int kTailMs = 128;

// far-end audio (noise with a changing loudness) and its echo: 5 ms later, three paths, room noise
static void makeEcho(uint32_t rate, int16_t* far, int16_t* mic, size_t n) {
  uint32_t seed = 12345;
  auto noise = [&]() {
    seed = seed * 1103515245u + 12345u;
    return ((int)((seed >> 16) & 0x7fff) - 16384) / 16384.0f;
  };
  float lp = 0;
  for (size_t i = 0; i < n; i++) {
    const float env = 0.15f + 0.85f * fabsf(sinf(i * 2 * PI * 2.3f / rate));
    lp = 0.7f * lp + 0.3f * noise();
    far[i] = (int16_t)(lp * 15000 * env);
  }
  const size_t d = rate * 5 / 1000;
  for (size_t i = 0; i < n; i++) {
    float e = 0;
    if (i >= d) e += 0.5f * far[i - d];
    if (i >= d + 7) e -= 0.25f * far[i - d - 7];
    if (i >= d + 20) e += 0.1f * far[i - d - 20];
    mic[i] = (int16_t)(e + 20 * noise());
  }
}


// The driver against a direct DFT, used as MDF uses it (forward with getBin(0..N/2), inverse after
// setBin(0..N/2)): RealFFT gives the DFT and N x the signal back
template <class FFT>
void check(const char* name, int N) {
  FFT fft;
  auto cfg = fft.defaultConfig(RXTX_MODE);
  cfg.length = N / 2;
  cfg.channels = 1;
  cfg.bits_per_sample = 16;
  cfg.sample_rate = 8000;
  fft.begin(cfg);
  FFTDriver* d = fft.driver();
  if (!d->begin(N)) {
    Serial.printf("RESULT check %-13s N=%d: begin failed\n", name, N);
    return;
  }
  float* x = new float[N];
  FFTBin* got = new FFTBin[N / 2 + 1];
  for (int i = 0; i < N; i++) x[i] = sinf(i * 0.37f) + 0.5f * cosf(i * 1.9f) + (i % 7) * 0.1f;
  for (int i = 0; i < N; i++) d->setValue(i, x[i]);
  d->fft();
  double err = 0, mag = 0;
  for (int k = 0; k <= N / 2; k++) {
    double re = 0, im = 0;
    for (int n = 0; n < N; n++) {
      re += x[n] * cos(2 * M_PI * k * n / N);
      im -= x[n] * sin(2 * M_PI * k * n / N);
    }
    d->getBin(k, got[k]);
    err = fmax(err, fabs(got[k].real - re) + fabs(got[k].img - im));
    mag = fmax(mag, fabs(re) + fabs(im));
  }
  for (int k = 0; k <= N / 2; k++) d->setBin(k, got[k].real, got[k].img);
  d->rfft();
  double errInv = 0;
  for (int i = 0; i < N; i++) errInv = fmax(errInv, fabs(d->getValue(i) - N * x[i]));
  Serial.printf("RESULT check %-13s N=%d: forward error %.2g of %.3g, inverse error %.2g of %d\n", name, N, err,
                mag, errInv / N, 1);
  delete[] x;
  delete[] got;
}

template <class FFT>
void bench(const char* name, uint32_t rate) {
  const size_t block = rate >= 16000 ? 256 : 128;
  const size_t n = rate * kSeconds;
  int16_t* far = (int16_t*)ps_malloc(n * 2);  // 6 s of audio: PSRAM
  int16_t* mic = (int16_t*)ps_malloc(n * 2);
  int16_t* out = (int16_t*)ps_malloc(n * 2);
  if (!far || !mic || !out) {
    Serial.println("RESULT no PSRAM");
    return;
  }
  makeEcho(rate, far, mic, n);

  Serial.printf("START %s %u\n", name, rate);
  const size_t heap0 = ESP.getFreeHeap(), psram0 = ESP.getFreePsram();
  FFT* fft = new FFT();
  auto cfg = fft->defaultConfig(RXTX_MODE);
  cfg.length = (int)block;
  cfg.channels = 1;
  cfg.bits_per_sample = 16;
  cfg.sample_rate = (int)rate;
  if (!fft->begin(cfg)) {
    Serial.printf("RESULT %-13s %5u Hz: FFT begin failed\n", name, rate);
    delete fft;
    free(far); free(mic); free(out);
    return;
  }
  auto* mdf = new MDFEchoCancellation<int16_t>((int)(rate * kTailMs / 1000), *fft);
  mdf->reset();
  if (!mdf->getState()) {
    Serial.printf("RESULT %-13s %5u Hz: MDF state failed\n", name, rate);
    delete mdf; delete fft;
    free(far); free(mic); free(out);
    return;
  }
  mdf->setSamplingRate((int)rate);
  const size_t heapUsed = heap0 - ESP.getFreeHeap(), psramUsed = psram0 - ESP.getFreePsram();

  uint32_t us = 0;
  for (size_t b = 0; b + block <= n; b += block) {
    const uint32_t t = micros();
    mdf->cancel(&mic[b], &far[b], &out[b]);
    us += micros() - t;
  }
  double in = 0, left = 0;
  for (size_t i = n - 2 * rate; i < n; i++) {
    in += (double)mic[i] * mic[i];
    left += (double)out[i] * out[i];
  }
  const float db = 10 * log10((in + 1) / (left + 1));
  const float cpu = us / (kSeconds * 1000.0f * 1000.0f) * 100.0f;

  // one FFT pair as MDF does it: N values in, forward, N/2+1 bins out, bins in, reverse, N values out
  FFTDriver* d = fft->driver();
  const int N = 2 * (int)block;
  const int reps = 50;
  const uint32_t t0 = micros();
  for (int r = 0; r < reps; r++) {
    for (int i = 0; i < N; i++) d->setValue(i, (float)mic[i] / N);
    d->fft();
    FFTBin bin;
    for (int k = 0; k <= N / 2; k++) d->getBin(k, bin);
    for (int k = 0; k <= N / 2; k++) d->setBin(k, (float)k, 0.0f);
    d->rfft();
    volatile float sink = 0;
    for (int i = 0; i < N; i++) sink += d->getValue(i);
  }
  const float pairUs = (micros() - t0) / (float)reps;

  Serial.printf("RESULT %-13s %5u Hz: CPU %5.1f %% of a core, %5.1f dB removed, FFT pair (N=%d) %6.0f us, "
                "memory %u B internal + %u B PSRAM\n",
                name, rate, cpu, db, N, pairUs, (unsigned)heapUsed, (unsigned)psramUsed);
  delete mdf;
  delete fft;
  free(far);
  free(mic);
  free(out);
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  AudioToolsLogger.begin(Serial, AudioToolsLogLevel::Warning);
  for (int N : {256, 512}) {
    check<AudioRealFFT>("RealFFT", N);
    check<AudioESP32FFT>("ESP32FFT", N);
    check<AudioEspressifFFT>("EspressifFFT", N);
    check<AudioKissFFT>("KissFFT", N);
  }
  const uint32_t rates[] = {8000, 16000};
  for (uint32_t rate : rates) {
    bench<AudioRealFFT>("RealFFT", rate);
    bench<AudioEspressifFFT>("EspressifFFT", rate);
    bench<AudioESP32FFT>("ESP32FFT", rate);
    bench<AudioKissFFT>("KissFFT", rate);
  }
  Serial.println("RESULT done");
}

void loop() {}
