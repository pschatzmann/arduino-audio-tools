#pragma once

#include "AudioTools/AudioCodecs/AudioCodecsBase.h"
#include "faad3.h"

// Must be big enough for a complete ADTS frame: max 768 bytes per channel plus
// the header
#ifndef FAAD3_INPUT_BUFFER_SIZE
#define FAAD3_INPUT_BUFFER_SIZE (1024 * 2)
#endif

namespace audio_tools {

/**
 * @brief AAC Decoder (AAC-LC, HE-AAC v1 and v2) using libfaad3 which is part of
 * https://github.com/pschatzmann/codec-faac
 *
 * By default we expect ADTS, which can be written in chunks of any size. To
 * decode raw AAC, provide the AudioSpecificConfig with setCodecConfig(): each
 * write() must then contain exactly one access unit (frame).
 * The output is 16 bit PCM.
 *
 * On Arduino codec-faac supports max 2 channels, unless you increase its
 * MAX_CHANNELS define.
 *
 * Stack usage measured on an ESP32: 2.5 kByte for AAC-LC and 9 kByte for HE-AAC
 * v1 and v2. The default of 8 kByte is only sufficient for AAC-LC, so add
 * SET_LOOP_TASK_STACK_SIZE(16 * 1024); to your sketch to support all formats.
 * @ingroup codecs
 * @ingroup decoder
 * @author Phil Schatzmann
 * @copyright GPLv3
 */
class AACDecoderFAAD3 : public AudioDecoder {
 public:
  AACDecoderFAAD3() {
    info.channels = 2;
    info.sample_rate = 44100;
    info.bits_per_sample = 16;
  }

  ~AACDecoderFAAD3() override { end(); }

  const char *mime() override { return "audio/aac"; }

  using AudioDecoder::begin;

  /// Starts the processing
  bool begin() override {
    TRACED();
    end();

    faad_config config;
    faad_config_init(&config, sizeof(config));
    config.stream_format = isRaw() ? FAAD_STREAM_RAW : FAAD_STREAM_ADTS;
    config.output_format = FAAD_OUTPUT_16BIT;
    config.downmix_mode = downmix_mode;

    faad_status rc = faad_decoder_open(&config, isRaw() ? asc.data() : nullptr,
                                       asc.size(), &dec);
    if (rc != FAAD_OK) {
      LOGE("faad_decoder_open: %s", faad_strerror(rc));
      dec = nullptr;
      return false;
    }

    faad_stream_info stream_info;
    if (!getStreamInfo(stream_info)) {
      end();
      return false;
    }
    pcm_buffer.resize(stream_info.max_output_bytes / sizeof(int16_t));
    if (!isRaw()) input_buffer.resize(buffer_size_input);
    input_buffer.reset();
    return true;
  }

  /// Releases the decoder
  void end() override {
    TRACED();
    if (dec != nullptr) {
      faad_decoder_close(&dec);
      dec = nullptr;
    }
  }

  /// Write AAC data: ADTS in chunks of any size or one complete raw frame
  size_t write(const uint8_t *data, size_t len) override {
    if (dec == nullptr || data == nullptr) return 0;
    if (isRaw()) {
      uint32_t consumed = 0;
      decodeFrame(data, len, consumed);
      return len;
    }

    size_t result = 0;
    while (result < len) {
      result += input_buffer.writeArray(data + result, len - result);
      decodeBuffer();
      if (input_buffer.isFull()) {
        // the frame does not fit into the buffer: usually this is a false sync
        // word, so we continue with the search after it
        LOGW("Frame too big for input buffer: %d", (int)input_buffer.size());
        input_buffer.clearArray(1);
        decodeBuffer();
      }
    }
    return result;
  }

  /// Provides the AudioSpecificConfig to decode raw AAC. Call it with a length
  /// of 0 to switch back to ADTS. An active decoder is restarted.
  bool setCodecConfig(const uint8_t *data, size_t len) override {
    if (data == nullptr) len = 0;
    asc.resize(len);
    if (len > 0) memcpy(asc.data(), data, len);
    return dec == nullptr ? true : begin();
  }

  /// Defines the downmix e.g. FAAD_DOWNMIX_MONO or FAAD_DOWNMIX_STEREO (default
  /// is FAAD_DOWNMIX_NONE): call before begin()
  void setDownmix(faad_downmix_mode mode) { downmix_mode = mode; }

  /// Defines the input buffer size for ADTS: call before begin()
  void setInputBufferSize(int len) { buffer_size_input = len; }

  /// Forget the audio history and buffered data: call this after a seek
  void reset() {
    input_buffer.reset();
    if (dec != nullptr) faad_decoder_flush(dec);
  }

  /// Provides the details about the decoded stream (e.g. the object type)
  bool getStreamInfo(faad_stream_info &result) {
    memset(&result, 0, sizeof(result));
    result.struct_size = sizeof(result);
    if (dec == nullptr) return false;
    faad_status rc = faad_decoder_get_info(dec, &result);
    if (rc != FAAD_OK) {
      LOGE("faad_decoder_get_info: %s", faad_strerror(rc));
      return false;
    }
    return true;
  }

  /// Provides access to the faad decoder handle
  faad_decoder *driver() { return dec; }

  /// checks if the class is active
  operator bool() override { return dec != nullptr; }

 protected:
  faad_decoder *dec = nullptr;
  faad_downmix_mode downmix_mode = FAAD_DOWNMIX_NONE;
  int buffer_size_input = FAAD3_INPUT_BUFFER_SIZE;
  SingleBuffer<uint8_t> input_buffer{0};
  Vector<int16_t> pcm_buffer{0};
  Vector<uint8_t> asc{0};

  /// Raw AAC is used when we have an AudioSpecificConfig
  bool isRaw() { return asc.size() > 0; }

  /// Decodes all complete ADTS frames in the input buffer
  void decodeBuffer() {
    while (input_buffer.available() > 0) {
      uint32_t consumed = 0;
      faad_status rc =
          decodeFrame(input_buffer.data(), input_buffer.available(), consumed);
      if (rc == FAAD_ERR_NEED_MORE_DATA) break;
      // always advance to prevent an endless loop
      input_buffer.clearArray(consumed > 0 ? consumed : 1);
    }
  }

  /// Decodes a single frame and outputs the result
  faad_status decodeFrame(const uint8_t *data, uint32_t len,
                          uint32_t &consumed) {
    uint32_t written = 0;
    uint32_t flags = 0;
    faad_status rc = faad_decode_frame(
        dec, data, len, &consumed, pcm_buffer.data(),
        pcm_buffer.size() * sizeof(int16_t), &written, &flags);
    if (rc != FAAD_OK) {
      if (rc != FAAD_ERR_NEED_MORE_DATA || isRaw()) {
        LOGW("faad_decode_frame: %s", faad_strerror(rc));
      }
      return rc;
    }

    // this is always set for the first frame
    if (flags & FAAD_FRAME_FORMAT_CHANGED) {
      faad_stream_info stream_info;
      if (getStreamInfo(stream_info)) {
        info.sample_rate = stream_info.sample_rate;
        info.channels = stream_info.channels;
        info.bits_per_sample = 16;
        notifyAudioChange(info);
      }
    }

    if (written > 0 && p_print != nullptr) {
      size_t result = p_print->write((uint8_t *)pcm_buffer.data(), written);
      if (result != written) {
        LOGW("Output truncated: %d of %d", (int)result, (int)written);
      }
    }
    return rc;
  }
};

}  // namespace audio_tools
