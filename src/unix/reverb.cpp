#include "reverb.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace hp2::posix {
namespace {
// Freeverb delay lengths at 44.1 kHz; the right channel is offset for width.
constexpr std::array<std::size_t,8> combLengths{{1116,1188,1277,1356,1422,1491,1557,1617}};
constexpr std::array<std::size_t,4> allpassLengths{{556,441,341,225}};
constexpr std::size_t stereoSpread=23;
constexpr float inputGain=0.05f;
constexpr float allpassFeedback=0.5f;
constexpr double pi=3.14159265358979323846;

std::size_t Frames(unsigned sampleRate,double milliseconds)
{
    return std::max<std::size_t>(1,static_cast<std::size_t>(milliseconds*sampleRate/1000.0+0.5));
}
}

void Reverb::Configure(unsigned sampleRate,const Parameters& parameters)
{
    sampleRate_=sampleRate;
    const double scale=static_cast<double>(sampleRate)/44100.0;
    const double decay=std::max(0.1,static_cast<double>(parameters.decaySeconds));
    damping_=static_cast<float>(std::exp(-2.0*pi*std::max(100.0,static_cast<double>(parameters.roomFilterHz))/sampleRate));
    for(std::size_t channel=0;channel<2;++channel) {
        for(std::size_t i=0;i<combCount;++i) {
            auto& comb=combs_[channel][i];
            const auto length=std::max<std::size_t>(1,static_cast<std::size_t>(
                (combLengths[i]+(channel?stereoSpread:0))*scale+0.5));
            comb.line.Resize(length);
            // Gain that drops the loop by 60 dB over the requested decay time.
            comb.feedback=static_cast<float>(std::pow(10.0,-3.0*length/(sampleRate*decay)));
            comb.store=0.0f;
        }
        for(std::size_t i=0;i<allpassCount;++i)
            allpass_[channel][i].Resize(std::max<std::size_t>(1,static_cast<std::size_t>(
                (allpassLengths[i]+(channel?stereoSpread:0))*scale+0.5)));
        early_[channel].Resize(Frames(sampleRate,parameters.reflectionsDelayMs+40.0));
    }
    const double first=parameters.reflectionsDelayMs;
    const std::array<std::array<double,2>,6> offsets{{{0.0,0.8},{3.1,0.6},{7.3,0.5},{11.7,0.4},{17.9,0.3},{23.3,0.25}}};
    taps_.clear();
    for(std::size_t i=0;i<offsets.size();++i)
        taps_.push_back({Frames(sampleRate,first+offsets[i][0]),static_cast<float>(offsets[i][1]),i&1,i&1});
    predelay_.Resize(Frames(sampleRate,parameters.reflectionsDelayMs+parameters.reverbDelayMs)+1);
}

void Reverb::Reset() noexcept
{
    for(auto& line:early_)line.Clear();
    predelay_.Clear();
    for(auto& channel:combs_)for(auto& comb:channel) {comb.line.Clear();comb.store=0.0f;}
    for(auto& channel:allpass_)for(auto& line:channel)line.Clear();
}

void Reverb::Process(const float* input,float* output,std::size_t frames) noexcept
{
    if(!sampleRate_) {std::fill(output,output+frames*2,0.0f);return;}
    for(std::size_t frame=0;frame<frames;++frame) {
        const float in[2]{input[2*frame],input[2*frame+1]};
        early_[0].Push(in[0]);early_[1].Push(in[1]);
        float wet[2]{};
        for(const auto& tap:taps_)wet[tap.destination]+=early_[tap.source].Tap(tap.delay)*tap.gain;
        predelay_.Push((in[0]+in[1])*0.5f*inputGain);
        const float feed=predelay_.Tap(predelay_.data.size());
        for(std::size_t channel=0;channel<2;++channel) {
            float late=0.0f;
            for(auto& comb:combs_[channel]) {
                const float out=comb.line.Tap(comb.line.data.size());
                comb.store=out*(1.0f-damping_)+comb.store*damping_;
                // Flush denormals that would otherwise slow the tail.
                if(std::fabs(comb.store)<1e-20f)comb.store=0.0f;
                comb.line.Push(feed+comb.store*comb.feedback);
                late+=out;
            }
            for(auto& line:allpass_[channel]) {
                const float buffered=line.Tap(line.data.size());
                line.Push(late+buffered*allpassFeedback);
                late=buffered-late;
            }
            wet[channel]+=late;
        }
        output[2*frame]=wet[0];output[2*frame+1]=wet[1];
    }
}

}
