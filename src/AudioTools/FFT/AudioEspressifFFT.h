#pragma once

#include "AudioFFT.h"
#include "esp_dsp.h"

/** 
 * @defgroup fft-dsp esp32-dsp
 * @ingroup fft
 * @brief FFT using esp32 esp-dsp library 
**/

// Compiled with -O2 (the Arduino ESP32 core builds everything with -Os): the FFT and the echo
// canceller are about 20 % faster. AUDIOTOOLS_NO_O2 keeps the optimization of the build.
#if defined(__GNUC__) && !defined(__clang__) && !defined(AUDIOTOOLS_NO_O2)
#pragma GCC push_options
#pragma GCC optimize("O2")
#endif

namespace audio_tools {

/**
 * @brief fft Driver for espressif dsp library: https://espressif-docs.readthedocs-hosted.com/projects/esp-dsp/en/latest/esp-dsp-apis.html
 *
 * The real FFT of len values is done with a complex FFT of len/2 (dsps_fft2r_fc32): the even samples
 * are its real parts, the odd ones its imaginary parts; the spectrum is split out of the result. The
 * inverse (rfft()) does the same backwards. Like FFTReal (AudioRealFFT): the bins are
 * e^(-i 2 pi k n / len), and rfft() is not scaled (it gives len times the signal).
 *
 * The sin/cos table of esp-dsp is global: it is created by the first driver, for
 * CONFIG_DSP_MAX_FFT_SIZE (16 KB, in internal RAM when there is room), and kept.
 * @ingroup fft-dsp
 * @author Phil Schatzmann
 * @copyright GPLv3
 *
 * @note Supported only on ESP32 platforms with esp-dsp library.
 */
class FFTDriverEspressifFFT : public FFTDriver {
    public:
        ~FFTDriverEspressifFFT() { end(); }

        /// len: a power of 2, at most 2 x CONFIG_DSP_MAX_FFT_SIZE
        bool begin(int len) override {
            if (ready && this->len == len) return true;
            end();
            if (len < 4 || (len & (len - 1)) != 0 || len / 2 > CONFIG_DSP_MAX_FFT_SIZE) {
                LOGE("len must be a power of 2 between 4 and %d: %d", 2 * CONFIG_DSP_MAX_FFT_SIZE, len);
                return false;
            }
            if (!useTables()) return false;
            ready = true;
            this->len = len;
            const int half = len / 2;
            // the complex work buffer: aligned for the optimized FFT of the ESP32-S3
            work = (float*)heap_caps_aligned_alloc(16, sizeof(float) * len, MALLOC_CAP_DEFAULT);
            time_data.resize(len);
            spectrum.resize(len + 2);  // bins 0 .. len/2: real, imaginary
            twiddle.resize(len);       // cos, sin of 2 pi k / len for k < len/2
            if (work == nullptr || time_data.size() != (size_t)len || spectrum.size() != (size_t)len + 2 ||
                twiddle.size() != (size_t)len) {
                LOGE("not enough memory");
                end();
                return false;
            }
            for (int k = 0; k < half; k++) {
                twiddle[2 * k] = cosf(2.0f * (float)M_PI * k / len);
                twiddle[2 * k + 1] = sinf(2.0f * (float)M_PI * k / len);
            }
            return true;
        }

        void end() override {
            if (work != nullptr) heap_caps_free(work);
            work = nullptr;
            time_data.resize(0);
            spectrum.resize(0);
            twiddle.resize(0);
            ready = false;
            len = 0;
        }

        /// The time domain: the input of fft(), the result of rfft()
        void setValue(int idx, float value) override { time_data[idx] = value; }

        float getValue(int idx) override { return time_data[idx]; }

        void fft() override {
            const int half = len / 2;
            // z[n] = x[2n] + i x[2n+1]: the samples are already in this order
            memcpy(work, time_data.data(), sizeof(float) * len);
            ret = dsps_fft2r_fc32(work, half);
            if (ret == ESP_OK) ret = dsps_bit_rev_fc32(work, half);
            if (ret != ESP_OK) {
                LOGE("dsps_fft2r_fc32 %d", ret);
                return;
            }
            // X[k] = E[k] + W^k O[k], E[k] = (Z[k] + conj(Z[h-k])) / 2, O[k] = (Z[k] - conj(Z[h-k])) / 2i,
            // W = e^(-i 2 pi / len), h = len / 2, Z[h] = Z[0]
            for (int k = 0; k <= half; k++) {
                const int a = k % half, b = (half - k) % half;
                const float zr = work[2 * a], zi = work[2 * a + 1];
                const float cr = work[2 * b], ci = -work[2 * b + 1];  // conj(Z[h-k])
                const float er = 0.5f * (zr + cr), ei = 0.5f * (zi + ci);
                // (Z - conj) / 2i = (zi - ci) / 2 - i (zr - cr) / 2
                const float orr = 0.5f * (zi - ci), oi = -0.5f * (zr - cr);
                float c, s;
                angle(k, c, s);  // W^k = c - i s
                spectrum[2 * k] = er + c * orr + s * oi;
                spectrum[2 * k + 1] = ei + c * oi - s * orr;
            }
        }

        /// Inverse fft: the bins 0 .. len/2 (setBin()) -> the time domain (getValue()), len times the
        /// signal
        void rfft() override {
            const int half = len / 2;
            // Z[k] = E[k] + i O[k], E[k] = (X[k] + conj(X[h-k])) / 2, O[k] = (X[k] - conj(X[h-k])) W^-k / 2
            // and z = IFFT(Z) = conj(FFT(conj(Z))) / h
            for (int k = 0; k < half; k++) {
                const float xr = spectrum[2 * k], xi = spectrum[2 * k + 1];
                const float yr = spectrum[2 * (half - k)], yi = -spectrum[2 * (half - k) + 1];  // conj
                const float er = 0.5f * (xr + yr), ei = 0.5f * (xi + yi);
                const float dr = 0.5f * (xr - yr), di = 0.5f * (xi - yi);
                float c, s;
                angle(k, c, s);  // W^-k = c + i s
                const float orr = dr * c - di * s, oi = dr * s + di * c;
                // Z = E + i O, stored conjugated
                work[2 * k] = er - oi;
                work[2 * k + 1] = -(ei + orr);
            }
            ret = dsps_fft2r_fc32(work, half);
            if (ret == ESP_OK) ret = dsps_bit_rev_fc32(work, half);
            if (ret != ESP_OK) {
                LOGE("dsps_fft2r_fc32 %d", ret);
                return;
            }
            // x[2n] = Re z[n], x[2n+1] = Im z[n]; z = conj(work) / h, and len times: 2 conj(work)
            for (int n = 0; n < half; n++) {
                time_data[2 * n] = 2.0f * work[2 * n];
                time_data[2 * n + 1] = -2.0f * work[2 * n + 1];
            }
        }

        float magnitude(int idx) override { return sqrt(magnitudeFast(idx)); }

        /// magnitude w/o sqrt
        float magnitudeFast(int idx) override {
            FFTBin bin;
            if (!getBin(idx, bin)) return 0;
            return bin.real * bin.real + bin.img * bin.img;
        }

        /// Sets the bin pos (0 .. len/2): the bins above len/2 are its mirror
        bool setBin(int pos, float real, float img) override {
            if (pos < 0 || pos > len / 2) return false;
            spectrum[2 * pos] = real;
            spectrum[2 * pos + 1] = img;
            return true;
        }

        bool setBin(int pos, FFTBin &bin) { return FFTDriver::setBin(pos, bin); }

        /// The bin pos (0 .. len - 1); above len/2 the complex conjugate of the mirror
        bool getBin(int pos, FFTBin &bin) override {
            if (pos < 0 || pos >= len) return false;
            const bool upper = pos > len / 2;
            const int k = upper ? len - pos : pos;
            bin.real = spectrum[2 * k];
            bin.img = upper ? -spectrum[2 * k + 1] : spectrum[2 * k + 1];
            return true;
        }

        bool isReverseFFT() override { return true; }

        bool isValid() override { return ready && ret == ESP_OK; }

        esp_err_t ret = ESP_OK;
        Vector<float> spectrum{0};
        int len = 0;

    protected:
        bool ready = false;
        float* work = nullptr;
        Vector<float> time_data{0};
        Vector<float> twiddle{0};

        // cos and sin of 2 pi k / len, for k <= len / 2
        void angle(int k, float& c, float& s) {
            const int half = len / 2;
            if (k < half) {
                c = twiddle[2 * k];
                s = twiddle[2 * k + 1];
            } else {  // k == half: pi
                c = -1.0f;
                s = 0.0f;
            }
        }

        // The global sin/cos table of esp-dsp, shared by all drivers. It is created once, for
        // CONFIG_DSP_MAX_FFT_SIZE, in internal RAM when there is room (it is read for each butterfly;
        // esp-dsp would allocate it in PSRAM), and kept: after dsps_fft2r_deinit_fc32() of a table
        // that the caller gave, dsps_fft2r_init_fc32() does not set it up again.
        static bool useTables() {
            static bool initialized = false;
            if (initialized) return true;
            const int floats = CONFIG_DSP_MAX_FFT_SIZE;
            float* table = (float*)heap_caps_malloc(sizeof(float) * floats, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (table == nullptr) table = (float*)heap_caps_malloc(sizeof(float) * floats, MALLOC_CAP_DEFAULT);
            if (table == nullptr) {
                LOGE("no memory for the FFT table");
                return false;
            }
            esp_err_t rc = dsps_fft2r_init_fc32(table, floats);
            if (rc == ESP_ERR_DSP_REINITIALIZED) {  // another user of esp-dsp created it already
                heap_caps_free(table);
                rc = ESP_OK;
            } else if (rc != ESP_OK) {
                LOGE("dsps_fft2r_init_fc32 %d", rc);
                heap_caps_free(table);
                return false;
            }
            initialized = true;
            return true;
        }
};

/**
 * @brief AudioFFT using esp-dsp. The only specific functionality is the access to the dataArray
 * @ingroup fft-dsp
 * @author Phil Schatzmann
 * @copyright GPLv3
 */
class AudioEspressifFFT : public AudioFFTBase {
    public:
        AudioEspressifFFT():AudioFFTBase(new FFTDriverEspressifFFT()) {}

        /// Provides the spectrum of the last fft(): real and imaginary parts of the bins 0 .. len/2
        float *dataArray() {
            return driverEx()->spectrum.data();
        }

        FFTDriverEspressifFFT* driverEx() {
            return (FFTDriverEspressifFFT*)driver();
        }
};


}

#if defined(__GNUC__) && !defined(__clang__) && !defined(AUDIOTOOLS_NO_O2)
#pragma GCC pop_options
#endif
