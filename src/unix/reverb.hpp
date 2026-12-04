#pragma once

#include <cstddef>
#include <vector>

namespace hp2::posix {

// Stereo room reverb for the two retained effect buses. It follows the
// parameters the Windows backend gives XAudio2's reverb (delays, decay, room
// filter) and, like it, approximates the SPU2 effect rather than reproducing it.
// Input and output are interleaved stereo floats; the output is 100% wet.
class Reverb {
public:
    struct Parameters {
        float reflectionsDelayMs{5.0f};
        float reverbDelayMs{5.0f};
        float decaySeconds{1.0f};
        float roomFilterHz{5000.0f};
    };

    void Configure(unsigned sampleRate,const Parameters& parameters);
    void Reset() noexcept;
    void Process(const float* input,float* output,std::size_t frames) noexcept;

private:
    struct Delay {
        std::vector<float> data;
        std::size_t position{};
        void Resize(std::size_t frames) {data.assign(frames?frames:1,0.0f);position=0;}
        void Clear() noexcept {data.assign(data.size(),0.0f);position=0;}
        // Sample written n frames ago, n in [1,size].
        float Tap(std::size_t n) const noexcept
        {
            const auto size=data.size();
            return data[(position+size-(n<=size?n:size))%size];
        }
        void Push(float value) noexcept {data[position]=value;if(++position==data.size())position=0;}
    };
    struct Comb {
        Delay line;
        float feedback{},store{};
    };
    struct Tap {
        std::size_t delay;
        float gain;
        std::size_t source,destination;
    };
    static constexpr std::size_t combCount=8,allpassCount=4;

    unsigned sampleRate_{};
    float damping_{};
    std::vector<Tap> taps_;
    Delay early_[2],predelay_;
    Comb combs_[2][combCount];
    Delay allpass_[2][allpassCount];
};

}
