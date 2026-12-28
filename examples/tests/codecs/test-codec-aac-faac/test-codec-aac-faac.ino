// https://github.com/pschatzmann/codec-faac.git
#include "AudioTools.h"
#include "AudioTools/AudioCodecs/CodecAACFAAC.h"

#ifdef ESP32
SET_LOOP_TASK_STACK_SIZE(16 * 1024);
#endif

// test case for sine -> aac encoder -> hex output
AudioInfo info(44100,2,16);
AACEncoderFAAC faac;
SineGenerator<int16_t> sineWave;            
GeneratedSoundStream<int16_t> in(sineWave);     
HexDumpOutput out(Serial);
EncodedAudioStream encoder(&out, &faac);
StreamCopy copier(encoder, in);     


void setup() {
  Serial.begin(115200);
  AudioToolsLogger.begin(Serial, AudioToolsLogLevel::Warning);

  auto cfg = encoder.defaultConfig();
  cfg.copyFrom(info);
  encoder.begin(cfg);

  // start generation of sound
  sineWave.begin(info, N_B4);
}


// copy the data
void loop() {
  copier.copy();
}