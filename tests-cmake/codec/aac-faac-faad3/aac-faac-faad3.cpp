// Round trip test: sine -> AACEncoderFAAC -> AACDecoderFAAD3 -> check the PCM.
// The exit code is 0 only if all formats could be processed.
#include <math.h>

#include "Arduino.h"
#include "AudioTools.h"
#include "AudioTools/AudioCodecs/CodecAACFAAC.h"
#include "AudioTools/AudioCodecs/CodecAACFAAD3.h"

const int FRAMES = 44100;
const float AMPLITUDE = 10000;

/// Determines the number of samples, the level and the notified audio format
class CheckOutput : public AudioOutput {
 public:
  size_t write(const uint8_t *data, size_t len) override {
    const int16_t *pcm = (const int16_t *)data;
    for (size_t j = 0; j < len / sizeof(int16_t); j++) {
      sum += (double)pcm[j] * pcm[j];
    }
    samples += len / sizeof(int16_t);
    return len;
  }
  void setAudioInfo(AudioInfo info) override { notified = info; }
  double rms() { return samples > 0 ? sqrt(sum / samples) : 0; }

  AudioInfo notified{0, 0, 0};
  size_t samples = 0;
  double sum = 0;
};

bool roundTrip(AudioInfo info, faac_object_type type, uint32_t bitrate) {
  CheckOutput out;
  AACDecoderFAAD3 decoder;
  decoder.setOutput(out);
  EncodedAudioOutput aac(&decoder);

  AACEncoderFAAC encoder;
  encoder.setOutput(aac);
  encoder.setObjectType(type);
  if (bitrate != (uint32_t)-1) encoder.setBitrate(bitrate);
  if (!aac.begin() || !encoder.begin(info)) return false;

  int16_t frame[2];
  for (int j = 0; j < FRAMES; j++) {
    int16_t value = AMPLITUDE * sinf(2.0f * PI * 440.0f * j / info.sample_rate);
    frame[0] = frame[1] = value;
    encoder.write((uint8_t *)frame, info.channels * sizeof(int16_t));
  }
  encoder.end();

  // the codecs add some delay, so we get slightly more samples than we provided
  int frames = out.samples / info.channels;
  double expected = AMPLITUDE / sqrt(2.0);
  bool ok = out.notified == info && frames >= FRAMES &&
            frames < FRAMES + 4 * 2048 && fabs(out.rms() - expected) < 0.15 * expected;
  printf("%s: %d Hz, %d channels, type %d, bitrate %d -> %d frames, rms %d\n",
         ok ? "OK" : "FAILED", (int)info.sample_rate, (int)info.channels,
         (int)type, (int)bitrate, frames, (int)out.rms());
  return ok;
}

void setup() {
  AudioToolsLogger.begin(Serial, AudioToolsLogLevel::Warning);
  const uint32_t dflt = (uint32_t)-1;
  bool ok = true;
  ok &= roundTrip(AudioInfo(44100, 2, 16), FAAC_OBJ_LC, dflt);
  ok &= roundTrip(AudioInfo(44100, 1, 16), FAAC_OBJ_LC, dflt);
  ok &= roundTrip(AudioInfo(16000, 1, 16), FAAC_OBJ_LC, dflt);
  ok &= roundTrip(AudioInfo(48000, 2, 16), FAAC_OBJ_LC, 320000);
  ok &= roundTrip(AudioInfo(44100, 2, 16), FAAC_OBJ_LC, 0);  // VBR
  ok &= roundTrip(AudioInfo(44100, 2, 16), FAAC_OBJ_HE_AAC_V1, 48000);
  exit(ok ? 0 : 1);
}

void loop() {}
