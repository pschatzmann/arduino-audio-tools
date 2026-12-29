#pragma once

#include <type_traits>
#include "kiss_fix.h" 
#include "AudioFFT.h"

/** 
 * @defgroup fft-kiss KISS
 * @ingroup fft
 * @brief FFT using KISS 
**/

namespace audio_tools {

/**
 * @brief Driver for RealFFT
 * @ingroup fft-kiss
 * @author Phil Schatzmann
 * @copyright GPLv3
 */
class FFTDriverKissFFT : public FFTDriver {
    public:
        ~FFTDriverKissFFT() { end(); }

        /// A complex FFT of len values (a new plan when the length changes)
        bool begin(int len) override {
            if (len <= 0) return false;
            if (len != this->len) end();
            this->len = len;
            k_data.resize(len);
            for (int j = 0; j < len; j++) k_data[j] = kiss_fft_cpx{0, 0};
            if (isFixedPoint()) {
                stage.resize(2 * len);
                for (int j = 0; j < 2 * len; j++) stage[j] = 0;
            }
            if (p_fft_object == nullptr) p_fft_object = cpp_kiss_fft_alloc(len, false, nullptr, nullptr);
            return p_fft_object != nullptr;
        }

        void end() override {
            if (p_fft_object != nullptr) kiss_fft_free(p_fft_object);
            if (p_fft_object_inv != nullptr) kiss_fft_free(p_fft_object_inv);
            p_fft_object = nullptr;
            p_fft_object_inv = nullptr;
            k_data.resize(0);
            stage.resize(0);
            len = 0;
        }

        /// a real value: the imaginary part from the last transform is cleared
        void setValue(int idx, float value) override { set(idx, value, 0); }

        void fft() override {
            if (p_fft_object == nullptr) return;
            transform(p_fft_object);
        };

        /// The inverse, not scaled (len x the signal), as with FFTReal
        void rfft() override {
            if (len == 0) return;
            if (p_fft_object_inv == nullptr) {
                p_fft_object_inv = cpp_kiss_fft_alloc(len, true, nullptr, nullptr);
                if (p_fft_object_inv == nullptr) return;
            }
            transform(p_fft_object_inv);
        };

        float magnitude(int idx) override {
            return sqrt(magnitudeFast(idx));
        }

        /// magnitude w/o sqrt
        float magnitudeFast(int idx) override {
            const float r = real(idx), i = imag(idx);
            return r * r + i * i;
        }

        bool isValid() override { return p_fft_object != nullptr; }

        bool isReverseFFT() override { return true; }

        /// the value: after rfft() len x the signal, as with FFTReal
        float getValue(int idx) override { return real(idx); }

        bool setBin(int pos, FFTBin &bin) { return FFTDriver::setBin(pos, bin); }

        /// Sets a bin of a real signal: the mirrored bin (len - pos) gets the conjugate, so bins
        /// 0..len/2 are enough for the inverse
        bool setBin(int pos, float real, float img) override {
            if (pos < 0 || pos >= len) return false;
            set(pos, real, img);
            const int mirror = (len - pos) % len;
            if (mirror != pos) set(mirror, real, -img);
            return true;
        }

        bool getBin(int pos, FFTBin &bin) override {
            if (pos < 0 || pos >= len) return false;
            bin.real = real(pos);
            bin.img = imag(pos);
            return true;
        }

        /// true when kissfft is built with fixed point numbers (FIXED_POINT: the default of its
        /// kiss_arduino_config.h is 16 bits)
        static constexpr bool isFixedPoint() { return !std::is_floating_point<kiss_fft_scalar>::value; }

        kiss_fft_cfg p_fft_object = nullptr;
        kiss_fft_cfg p_fft_object_inv = nullptr;
        Vector<kiss_fft_cpx> k_data{0};  // complex: the values, then the bins
        int len = 0;

    protected:
        // Fixed point: the current values (re, im) as floats: the input, and after a transform
        // its result, so that setters, getters and fft()/rfft() see the same data as with float.
        // k_data is only the integer buffer of the transform.
        Vector<float> stage{0};

        void set(int idx, float re, float im) {
            if (isFixedPoint()) {
                stage[2 * idx] = re;
                stage[2 * idx + 1] = im;
            } else {
                k_data[idx].r = (kiss_fft_scalar)re;
                k_data[idx].i = (kiss_fft_scalar)im;
            }
        }

        float real(int idx) { return isFixedPoint() ? stage[2 * idx] : (float)k_data[idx].r; }

        float imag(int idx) { return isFixedPoint() ? stage[2 * idx + 1] : (float)k_data[idx].i; }

        /// Runs the transform in place
        void transform(kiss_fft_cfg cfg) {
            if (!isFixedPoint()) {
                cpp_kiss_fft(cfg, k_data.data(), k_data.data());
                return;
            }
            // block floating point, as kissfft also divides by len in each direction:
            // the largest value to half of the range; the result is scaled back
            float peak = 0;
            for (int j = 0; j < 2 * len; j++) {
                const float v = fabsf(stage[j]);
                if (v > peak) peak = v;
            }
            const float target = sizeof(kiss_fft_scalar) < 4 ? 16384.0f : 1073741824.0f;
            const float gain = peak > 0 ? target / peak : 1.0f;
            for (int j = 0; j < len; j++) {
                k_data[j].r = toScalar(stage[2 * j] * gain);
                k_data[j].i = toScalar(stage[2 * j + 1] * gain);
            }
            cpp_kiss_fft(cfg, k_data.data(), k_data.data());
            const float out_scale = (float)len / gain;  // kissfft divided by len
            for (int j = 0; j < len; j++) {
                stage[2 * j] = out_scale * k_data[j].r;
                stage[2 * j + 1] = out_scale * k_data[j].i;
            }
        }

        static kiss_fft_scalar toScalar(float v) { return (kiss_fft_scalar)(v < 0 ? v - 0.5f : v + 0.5f); }
};
/**
 * @brief AudioFFT using FFTReal. The only specific functionality is the access to the dataArray
 * @ingroup fft-kiss
 * @author Phil Schatzmann
 * @copyright GPLv3
 */
class AudioKissFFT : public AudioFFTBase {
    public:
        AudioKissFFT():AudioFFTBase(new FFTDriverKissFFT()) {}

        /// Provides the complex array returned by the FFT  
        kiss_fft_cpx *dataArray() {
            return driverEx()->k_data.data();
        }

        FFTDriverKissFFT* driverEx() {
            return (FFTDriverKissFFT*)driver();
        }
};


}