// Tests the echo cancellers on a synthetic echo: the speaker's audio (noise with a changing loudness)
// comes back 5 ms later over three paths, with some room noise. MDFEchoCancellation (128 ms tail, with
// FFTReal) and LMSEchoCancellationStream (32 taps after a lag of 5 ms) each cancel 6 seconds of it at
// 8 kHz and 16 kHz. Prints the dB removed in the last 2 seconds, the CPU per second of audio and PASS
// or FAIL. The audio is made block by block: no large buffers are needed.
//
// Results on an ESP32-S3 at 240 MHz:
//   MDF  8000 Hz: 41.5 dB removed, CPU 20.3 %     MDF 16000 Hz: 41.3 dB, 50.8 %
//   LMS  8000 Hz: 42.4 dB removed, CPU  3.5 %     LMS 16000 Hz: 42.6 dB,  7.1 %
// LMS does well here because the echo is short and its delay is known (the lag). With a real speaker
// and microphone, which have a longer and changing echo, it removes much less, and its step size
// (mu) must suit the loudness.
//
// MDF can use any FFT driver that can do the inverse: AudioESP32FFT (esp32-fft) is the fastest on
// an ESP32 (see examples/tests/fft/fft-aec-benchmark).
#include "AudioTools.h"
#include "AudioTools/FFT/AudioRealFFT.h"
#include "AudioTools/AEC/MDFEchoCancellation.h"
#include "AudioTools/AEC/LMSEchoCancellationStream.h"
using namespace audio_tools;

static const int kSeconds = 6;
static const int kTailMs = 128;
static const float kMinDbMdf = 30;  // PASS when at least this much echo is removed
static const float kMinDbLms = 30;

/// The far end's audio and its echo at the microphone, made block by block
class SyntheticEcho {
 public:
  explicit SyntheticEcho(uint32_t rate) : rate(rate), delay(rate * 5 / 1000) {
    history.resize(delay + 21);
  }
  size_t delaySamples() const { return delay; }

  void next(int16_t* far, int16_t* mic, size_t n) {
    for (size_t j = 0; j < n; j++, pos++) {
      const float env = 0.15f + 0.85f * fabsf(sinf(pos * 2 * PI * 2.3f / rate));
      lp = 0.7f * lp + 0.3f * noise();
      far[j] = (int16_t)(lp * 15000 * env);
      history[pos % history.size()] = far[j];
      float e = 0;
      if (pos >= delay) e += 0.5f * past(delay);
      if (pos >= delay + 7) e -= 0.25f * past(delay + 7);
      if (pos >= delay + 20) e += 0.1f * past(delay + 20);
      mic[j] = (int16_t)(e + 20 * noise());
    }
  }

 protected:
  uint32_t rate;
  size_t delay;
  size_t pos = 0;
  float lp = 0;
  uint32_t seed = 12345;
  Vector<int16_t> history;
  float past(size_t d) { return history[(pos - d) % history.size()]; }
  float noise() {
    seed = seed * 1103515245u + 12345u;
    return ((int)((seed >> 16) & 0x7fff) - 16384) / 16384.0f;
  }
};

/// Runs a canceller (cancel(mic, far, out, n)) over kSeconds of the echo: dB removed and CPU
template <typename Cancel>
void run(const char* name, uint32_t rate, size_t block, float minDb, Cancel cancel) {
  SyntheticEcho echo(rate);
  Vector<int16_t> far, mic, out;
  far.resize(block);
  mic.resize(block);
  out.resize(block);
  const size_t total = rate * kSeconds, from = total - 2 * rate;
  double in = 0, left = 0;
  uint32_t us = 0;
  for (size_t done = 0; done + block <= total; done += block) {
    echo.next(far.data(), mic.data(), block);
    const uint32_t t = micros();
    cancel(mic.data(), far.data(), out.data(), block);
    us += micros() - t;
    if (done >= from) {
      for (size_t j = 0; j < block; j++) {
        in += (double)mic[j] * mic[j];
        left += (double)out[j] * out[j];
      }
    }
  }
  const float db = 10 * log10((in + 1) / (left + 1));
  const float cpu = us / (kSeconds * 10000.0f);
  Serial.printf("%s %s %5u Hz: %5.1f dB removed, CPU %5.1f %% of a core\n", db >= minDb ? "PASS" : "FAIL",
                name, (unsigned)rate, db, cpu);
}

void testMDF(uint32_t rate) {
  const size_t block = rate >= 16000 ? 256 : 128;
  AudioRealFFT fft;
  auto cfg = fft.defaultConfig(RXTX_MODE);
  cfg.length = block;  // MDF works on frames of this size, with an FFT of twice it
  cfg.channels = 1;
  cfg.bits_per_sample = 16;
  cfg.sample_rate = rate;
  fft.begin(cfg);
  MDFEchoCancellation<int16_t> mdf(rate * kTailMs / 1000, fft);
  mdf.reset();
  mdf.setSamplingRate(rate);
  run("MDF", rate, block, kMinDbMdf, [&](const int16_t* mic, const int16_t* far, int16_t* out, size_t) {
    mdf.cancel(mic, far, out);
  });
}

void testLMS(uint32_t rate) {
  NullStream none;  // cancel() does not read the stream
  const size_t lag = rate * 5 / 1000;
  LMSEchoCancellationStream<int16_t> lms(none, lag, 0, 32, 1e-10f);
  run("LMS", rate, 32, kMinDbLms, [&](const int16_t* mic, const int16_t* far, int16_t* out, size_t n) {
    lms.cancel(mic, far, out, n);
  });
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  AudioToolsLogger.begin(Serial, AudioToolsLogLevel::Warning);
  for (uint32_t rate : {8000u, 16000u}) {
    testMDF(rate);
    testLMS(rate);
  }
  Serial.println("done");
}

void loop() {}
