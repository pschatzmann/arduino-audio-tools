#pragma once

#include "AudioFFT.h"
#include "fft.h"

/** 
 * @defgroup fft-esp32 esp32-fft
 * @ingroup fft
 * @brief FFT using esp32-fft 
**/


// Compiled with -O2 (the Arduino ESP32 core builds everything with -Os): the FFT and the echo
// canceller are about 20 % faster. AUDIOTOOLS_NO_O2 keeps the optimization of the build.
#if defined(__GNUC__) && !defined(__clang__) && !defined(AUDIOTOOLS_NO_O2)
#pragma GCC push_options
#pragma GCC optimize("O2")
#endif

namespace audio_tools {

/**
 * @brief Driver for ESP32-FFT https://github.com/pschatzmann/esp32-fft  
 * @ingroup fft-esp32
 * @author Phil Schatzmann
 * @copyright GPLv3
 */
class FFTDriverESP32FFT : public FFTDriver {
    public:
        /// Creates the real FFT of len (a power of 2); again when the length changes
        bool begin(int len) override {
            if (p_fft_object != nullptr && this->len == len) return true;
            end();
            this->len = len;
            p_fft_object = fft_init(len, FFT_REAL, FFT_FORWARD, NULL, NULL);
            if (p_fft_object == nullptr) LOGE("fft_init(%d) failed: len must be a power of 2", len);
            return p_fft_object != nullptr;
        }

        void end() override {
            if (p_fft_object != nullptr) fft_destroy(p_fft_object);
            p_fft_object = nullptr;
        }

        /// The time domain: the input of fft(), the result of rfft()
        void setValue(int idx, float value) override {
            p_fft_object->input[idx] = value;
        }

        float getValue(int idx) override { return p_fft_object->input[idx]; }

        /// input (len real values) -> output (the spectrum, packed: see getBin())
        void fft() override {
            fft_execute(p_fft_object);
        };

        /// Inverse fft: output (the spectrum, set with setBin()) -> input. Like FFTReal (AudioRealFFT)
        /// it is not scaled: the result is len times the signal. The spectrum is destroyed.
        void rfft() override {
            // irfft() gives the signal itself
            irfft(p_fft_object->output, p_fft_object->input, p_fft_object->twiddle_factors, len);
            for (int i = 0; i < len; i++) p_fft_object->input[i] *= len;
        }

        float magnitude(int idx) override {
            return sqrt(magnitudeFast(idx));
        }

        /// magnitude w/o sqrt
        float magnitudeFast(int idx) override {
            FFTBin bin;
            if (!getBin(idx, bin)) return 0;
            return bin.real * bin.real + bin.img * bin.img;
        }

        /// Sets the bin pos (0 .. len/2) of the spectrum: the bins above len/2 are its mirror
        bool setBin(int pos, float real, float img) override {
            if (pos < 0 || pos > len / 2) return false;
            float* y = p_fft_object->output;
            if (pos == 0) {
                y[0] = real;  // DC: real only
            } else if (pos == len / 2) {
                y[1] = real;  // Nyquist: real only, kept in y[1]
            } else {
                y[2 * pos] = real;
                y[2 * pos + 1] = img;
            }
            return true;
        }

        /// The bin pos (0 .. len - 1) of the spectrum, as e^(-i 2 pi k n / len). esp32-fft packs it into
        /// len floats: y[0] is DC, y[1] Nyquist (both real), then real and imaginary of the bins
        /// 1 .. len/2 - 1.
        bool getBin(int pos, FFTBin &bin) override {
            if (pos < 0 || pos >= len) return false;
            const float* y = p_fft_object->output;
            const bool upper = pos > len / 2;  // the mirror: the complex conjugate
            const int k = upper ? len - pos : pos;
            if (k == 0) {
                bin.real = y[0];
                bin.img = 0;
            } else if (k == len / 2) {
                bin.real = y[1];
                bin.img = 0;
            } else {
                bin.real = y[2 * k];
                bin.img = y[2 * k + 1];
            }
            if (upper) bin.img = -bin.img;
            return true;
        }

        bool isReverseFFT() override {return true;}

        bool isValid() override{ return p_fft_object!=nullptr; }

        fft_config_t *p_fft_object=nullptr;
        int len = 0;
};

/**
 * @brief AudioFFT using https://github.com/pschatzmann/esp32-fft 
 * @ingroup fft-esp32
 * @author Phil Schatzmann
 * Warning: This does not work as expected yet: I did not get the expected results...
 * @copyright GPLv3
 */
class AudioESP32FFT : public AudioFFTBase {
    public:
        AudioESP32FFT():AudioFFTBase(new FFTDriverESP32FFT()) {}

        /// Provides the result array returned by the FFT: The real part of a magnitude at a frequency is followed by the corresponding imaginary part in the output*/
        float* array() {
            return driverEx()->p_fft_object->output;
        }

        FFTDriverESP32FFT* driverEx() {
            return (FFTDriverESP32FFT*)driver();
        }
};

}

#if defined(__GNUC__) && !defined(__clang__) && !defined(AUDIOTOOLS_NO_O2)
#pragma GCC pop_options
#endif
