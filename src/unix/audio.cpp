#include "audio.hpp"
#include "src/NativeAsyncWorker.hpp"

#include "bsound/include/NativeEnvelope.hpp"

#ifdef HP2_AUDIO_OPENAL
#include <AL/alc.h>
#include <AL/al.h>
#endif
#ifdef HP2_AUDIO_SNDIO
#include <poll.h>
#include <sndio.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <type_traits>
#include <future>
#include <optional>
#include <memory>
#include <vector>

namespace hp2::posix {
namespace {
using namespace hp2::audio;
constexpr unsigned requestedSampleRate=48000;
constexpr std::size_t framesPerBuffer=1024;
constexpr std::size_t bufferBytes=framesPerBuffer*2*sizeof(int16_t);

template<class T> bool ready(const std::future<T>& result)
{
    return result.valid() && result.wait_for(std::chrono::seconds(0))==std::future_status::ready;
}

struct AudioFailure {
    WorldAudioResult result;
    std::string detail;
};

void check(WorldAudioResult result,const char* detail)
{
    if(result!=WORLD_AUDIO_OK)throw AudioFailure{result,detail};
}

struct Voice {
    WorldAudioVoiceRef sample{};
    const WorldAudioBank* bank{};
    uint64_t sequence{};
    NativeVoiceMix mix;
    NativeEnvelope envelope{};
    std::deque<std::shared_ptr<const PcmWave>> chunks;
    std::shared_ptr<NativeJukeboxStream> music;
    std::future<NativeJukeboxStream::Chunk> musicRead;
    bool musicFinished{};
    const WorldAudioStreamSource* movie{};
    Ps2AdpcmHistory movieHistory{};
    double cursor{};
    uint32_t pitch{};
    bool opened{},playing{},paused{},loop{};

    void Append(PcmWave pcm)
    {
        if(pcm.channels!=mix.channels || !pcm.sampleRate || pcm.samples.empty() ||
            pcm.samples.size()%pcm.channels)
            throw AudioFailure{WORLD_AUDIO_RESOURCE_FAILURE,"Invalid decoded stream PCM"};
        chunks.push_back(std::make_shared<PcmWave>(std::move(pcm)));
    }

    bool Streaming() const noexcept {return movie || (music && (!musicFinished || musicRead.valid()));}

    void RefillMusic(NativeAsyncWorker& worker)
    {
        if(ready(musicRead)) {
            auto next=musicRead.get();musicFinished=next.last;
            Append(std::move(next.pcm));
        }
        if(chunks.size()<2 && music && !musicFinished && !musicRead.valid()) {
            // Only the worker accesses the stream's predictor/file cursor.
            // A stopped/reused voice cannot destroy an in-flight stream.
            musicRead=worker.Submit([stream=music] {return stream->Read();});
        }
    }

    void RefillMovie()
    {
        if(movie && chunks.size()<2) {
            PcmWave pcm;
            if(ReadMoviePcmChunk(*movie,movieHistory,pcm))Append(std::move(pcm));
        }
    }

    void Mix(std::array<float,framesPerBuffer*2>& output,unsigned sampleRate)
    {
        if(!playing || paused)return;
        const bool constantEnvelope=envelope.State()==NativeEnvelope::Phase::Sustain || envelope.Silent();
        const float constantGain=envelope.Gain();
        std::size_t frame=0;
        while(frame<framesPerBuffer && !chunks.empty()) {
            const auto& pcm=*chunks.front();
            const auto count=pcm.samples.size()/pcm.channels;
            const auto end=loop && pcm.loopEndFrame>pcm.loopStartFrame?
                std::min<std::size_t>(pcm.loopEndFrame,count):count;
            if(cursor>=end) {
                if(loop) {
                    const auto start=pcm.loopStartFrame<end?pcm.loopStartFrame:0;
                    cursor=start+std::fmod(cursor-start,static_cast<double>(end-start));
                } else {cursor-=end;chunks.pop_front();continue;}
            }
            // Rate, channel layout and loop bounds are fixed for this chunk.
            // Keep interpolation and gain arithmetic identical to the scalar
            // mixer while removing invariant divisions/branches per sample.
            const double step=static_cast<double>(pitch?pitch:pcm.sampleRate)/sampleRate;
            const auto render=[&](auto channels) {
                constexpr std::size_t channelCount=decltype(channels)::value;
                while(frame<framesPerBuffer && cursor<end) {
                    const auto index=static_cast<std::size_t>(cursor);
                    const auto next=std::min(index+1,end-1);
                    const auto fraction=static_cast<float>(cursor-index);
                    if(!constantEnvelope)envelope.AdvanceFrames(1);
                    const auto gain=constantEnvelope ? constantGain:envelope.Gain();
                    for(std::size_t channel=0;channel<channelCount;++channel) {
                        const float a=pcm.samples[index*channelCount+channel];
                        const float b=pcm.samples[next*channelCount+channel];
                        const auto value=(a+(b-a)*fraction)*gain;
                        output[2*frame]+=value*mix.output[channel][0];
                        output[2*frame+1]+=value*mix.output[channel][1];
                    }
                    cursor+=step;++frame;
                }
            };
            if(pcm.channels==1)render(std::integral_constant<std::size_t,1>{});
            else render(std::integral_constant<std::size_t,2>{});
        }
        if(constantEnvelope)envelope.AdvanceFrames(frame);
    }
};

// Device output. Write() never blocks: it returns the number of bytes the
// device accepted, which is zero while its buffer is full.
class Sink {
public:
    virtual ~Sink()=default;
    virtual unsigned Rate() const noexcept=0;
    virtual std::size_t Write(const void* data,std::size_t bytes)=0;
};

#ifdef HP2_AUDIO_OPENAL
class OpenALSink final : public Sink {
public:
    static constexpr int numBuffers = 4;
    static constexpr std::size_t bufferBytes = framesPerBuffer * 2 * sizeof(int16_t);

    static void checkAlError(ALCdevice* dev, const char* op)
    {
        ALenum err = alGetError();
        if (err != AL_NO_ERROR) {
            char detail[128]{};
            std::snprintf(detail, sizeof(detail), "OpenAL error 0x%x after %s", static_cast<unsigned>(err), op);
            throw AudioFailure{WORLD_AUDIO_BACKEND_FAILURE, detail};
        }
        ALCenum alerr = alcGetError(dev);
        if (alerr != ALC_NO_ERROR) {
            char detail[128]{};
            std::snprintf(detail, sizeof(detail), "OpenAL device error 0x%x after %s", static_cast<unsigned>(alerr), op);
            throw AudioFailure{WORLD_AUDIO_BACKEND_FAILURE, detail};
        }
    }

    OpenALSink()
    {
        device_ = alcOpenDevice(nullptr);
        if (!device_) throw AudioFailure{WORLD_AUDIO_BACKEND_FAILURE, "alcOpenDevice failed; is OpenAL available?"};
        context_ = alcCreateContext(device_, nullptr);
        if (!context_) {
            if (device_) alcCloseDevice(device_);
            device_ = nullptr;
            throw AudioFailure{WORLD_AUDIO_BACKEND_FAILURE, "alcCreateContext failed"};
        }
        if (!alcMakeContextCurrent(context_)) {
            alcDestroyContext(context_);
            context_ = nullptr;
            if (device_) alcCloseDevice(device_);
            device_ = nullptr;
            throw AudioFailure{WORLD_AUDIO_BACKEND_FAILURE, "alcMakeContextCurrent failed"};
        }
        alGenSources(1, &source_);checkAlError(device_, "alGenSources");
        alGenBuffers(static_cast<ALsizei>(buffers_.size()), buffers_.data());checkAlError(device_, "alGenBuffers");
        for (ALuint buf : buffers_) {
            alBufferData(buf, AL_FORMAT_STEREO16, silentBuffer_.data(),
                static_cast<ALsizei>(silentBuffer_.size() * sizeof(int16_t)), requestedSampleRate);checkAlError(device_, "alBufferData");
            alSourceQueueBuffers(source_, 1, &buf);checkAlError(device_, "alSourceQueueBuffers");
            // Buffer is queued in the source, not available for reuse yet.
        }
        alSourcePlay(source_);checkAlError(device_, "alSourcePlay");
        alSourcef(source_, AL_GAIN, 1.0f);checkAlError(device_, "alSourcef AL_GAIN");
        alListenerf(AL_GAIN, 1.0f);checkAlError(device_, "alListenerf AL_GAIN");
        rate_ = requestedSampleRate;
    }
    ~OpenALSink() override
    {
        if (source_) {
            alSourceStop(source_);
            alDeleteSources(1, &source_);
        }
        if (!buffers_.empty()) alDeleteBuffers(static_cast<ALsizei>(buffers_.size()), buffers_.data());
        if (context_) {
            alcMakeContextCurrent(nullptr);
            alcDestroyContext(context_);
        }
        if (device_) alcCloseDevice(device_);
    }
    unsigned Rate() const noexcept override { return rate_; }
    std::size_t Write(const void* data, std::size_t bytes) override
    {
        // OpenAL contexts are per-thread; make ours current on the output thread.
        if (context_)alcMakeContextCurrent(context_);
        // Recycle finished buffers so they can be refilled.
        ALint processed = 0;
        alGetSourcei(source_, AL_BUFFERS_PROCESSED, &processed);
        while (processed-- > 0) {
            ALuint buf = 0;
            alSourceUnqueueBuffers(source_, 1, &buf);checkAlError(device_, "alSourceUnqueueBuffers");
            availableBuffers_.push_back(buf);
        }
        // Queue the mixed PCM into available OpenAL buffers.
        std::size_t offset = 0;
        while (offset < bytes && !availableBuffers_.empty()) {
            ALuint buf = availableBuffers_.front();
            availableBuffers_.pop_front();
            const std::size_t chunk = std::min(bytes - offset, bufferBytes);
            alBufferData(buf, AL_FORMAT_STEREO16,
                static_cast<const ALbyte*>(data) + offset, static_cast<ALsizei>(chunk), rate_);checkAlError(device_, "alBufferData");
            alSourceQueueBuffers(source_, 1, &buf);checkAlError(device_, "alSourceQueueBuffers");
            offset += chunk;
        }
        // Keep the source playing if it has stalled.
        ALint state = 0;
        alGetSourcei(source_, AL_SOURCE_STATE, &state);checkAlError(device_, "alGetSourcei AL_SOURCE_STATE");
        if (state != AL_PLAYING) alSourcePlay(source_);checkAlError(device_, "alSourcePlay restart");
        return offset;
    }
private:
    ALCdevice* device_{};
    ALCcontext* context_{};
    ALuint source_{};
    std::array<ALuint, numBuffers> buffers_{};
    std::deque<ALuint> availableBuffers_;
    unsigned rate_{};
    std::array<int16_t, framesPerBuffer * 2> silentBuffer_{};
};
std::unique_ptr<Sink> OpenSink() { return std::make_unique<OpenALSink>(); }
#elif defined(HP2_AUDIO_SNDIO)
class SndioSink final:public Sink {
public:
    SndioSink()
    {
        handle_=sio_open(SIO_DEVANY,SIO_PLAY,1);
        if(!handle_)throw AudioFailure{WORLD_AUDIO_BACKEND_FAILURE,"sio_open failed; is sndiod running?"};
        sio_par parameters;
        sio_initpar(&parameters);
        parameters.bits=16;parameters.bps=2;parameters.sig=1;parameters.le=SIO_LE_NATIVE;
        parameters.pchan=2;parameters.rate=requestedSampleRate;
        // Two mixed blocks of device latency; the mixer keeps up to two more queued.
        parameters.round=framesPerBuffer/2;parameters.appbufsz=framesPerBuffer*2;
        if(!sio_setpar(handle_,&parameters) || !sio_getpar(handle_,&parameters))Fail("sndio rejected the PCM parameters");
        if(parameters.bits!=16 || parameters.bps!=2 || !parameters.sig || parameters.le!=SIO_LE_NATIVE ||
            parameters.pchan!=2 || !parameters.rate)
            Fail("sndio did not provide 16-bit native-endian stereo PCM");
        rate_=parameters.rate;
        descriptors_.resize(static_cast<std::size_t>(sio_nfds(handle_)));
        if(!sio_start(handle_))Fail("sio_start failed");
    }
    ~SndioSink() override
    {
        if(handle_) {
            sio_stop(handle_);
            sio_close(handle_);
        }
    }
    unsigned Rate() const noexcept override {return rate_;}
    std::size_t Write(const void* data,std::size_t bytes) override
    {
        // Documented non-blocking protocol: poll, let the library consume the
        // server's position/xrun messages, then write only when it is ready.
        const int count=sio_pollfd(handle_,descriptors_.data(),POLLOUT);
        if(count>0)(void)::poll(descriptors_.data(),static_cast<nfds_t>(count),0);
        const int events=sio_revents(handle_,descriptors_.data());
        if(sio_eof(handle_) || (events&POLLHUP))
            throw AudioFailure{WORLD_AUDIO_BACKEND_FAILURE,"sndio connection was lost"};
        if(!(events&POLLOUT))return 0;
        return sio_write(handle_,data,bytes);
    }
private:
    [[noreturn]] void Fail(const char* detail)
    {
        sio_close(handle_);handle_=nullptr;
        throw AudioFailure{WORLD_AUDIO_BACKEND_FAILURE,detail};
    }
    sio_hdl* handle_{};
    unsigned rate_{};
    std::vector<pollfd> descriptors_;
};
std::unique_ptr<Sink> OpenSink() {return std::make_unique<SndioSink>();}
#else
// Silent clock-paced output for hosts without a sound server and for tests.
class NullSink final:public Sink {
public:
    unsigned Rate() const noexcept override {return requestedSampleRate;}
    std::size_t Write(const void*,std::size_t bytes) override
    {
        const auto now=std::chrono::steady_clock::now();
        if(started_) {
            credit_+=std::chrono::duration<double>(now-last_).count()*requestedSampleRate*4.0;
            credit_=std::min(credit_,static_cast<double>(framesPerBuffer*2*4));
        }
        started_=true;last_=now;
        const auto accepted=std::min(bytes,static_cast<std::size_t>(std::max(0.0,credit_)));
        credit_-=static_cast<double>(accepted);
        if(!bytes)return 0;
        if(!accepted && credit_<=0.0 && !primed_) {primed_=true;credit_=static_cast<double>(framesPerBuffer*4);}
        return accepted;
    }
private:
    std::chrono::steady_clock::time_point last_{};
    double credit_{};
    bool started_{},primed_{};
};
std::unique_ptr<Sink> OpenSink() {return std::make_unique<NullSink>();}
#endif

}

struct AudioDevice::State {
    explicit State(bSound& sound):library(sound),queue(*sound.Driver()) {}
    ~State() {StopOutput();decoder.Stop();}

    std::optional<PcmWave> DecodeStream(const WorldAudioRequest& operation)
    {
        auto found=streamDecodes.find(operation.sequence);
        if(found==streamDecodes.end()) {
            const auto source=CaptureStreamDecodeRange(operation);
            found=streamDecodes.emplace(operation.sequence,decoder.Submit([source] {
                return DecodeStreamRangeSnapshot(source);
            })).first;
        }
        if(!ready(found->second))return std::nullopt;
        auto result=found->second.get();streamDecodes.erase(found);
        return result;
    }

    std::optional<NativeJukeboxStart> OpenMusic(const WorldAudioRequest& operation)
    {
        auto found=musicDecodes.find(operation.sequence);
        if(found==musicDecodes.end()) {
            const auto source=CaptureStreamDecodeRange(operation);
            found=musicDecodes.emplace(operation.sequence,decoder.Submit([source] {
                return PrepareJukeboxStream(source);
            })).first;
        }
        if(!ready(found->second))return std::nullopt;
        auto result=found->second.get();musicDecodes.erase(found);
        return result;
    }

    void StartOutput()
    {
        if(sink)return;
        sink=OpenSink();
        sampleRate=sink->Rate();
        initialized=true;
        outputStop=false;
        outputFailed=false;
        outputThread=std::thread([this] {OutputLoop();});
    }

    void StopOutput() noexcept
    {
        outputStop=true;
        if(outputThread.joinable())outputThread.join();
        std::lock_guard<std::recursive_mutex> lock(mutex);
        sink.reset();
        initialized=false;
    }

    // Output runs on its own thread so a stalled logical update, a display
    // reconfiguration or a slow frame cannot drain the device. It only reads
    // the mixed block, so the mixer state stays serialized by mutex.
    void OutputLoop()
    {
        std::array<float,framesPerBuffer*2> mix{};
        std::array<int16_t,framesPerBuffer*2> block{};
        std::size_t offset=bufferBytes;
        for(;;) {
            if(outputStop.load(std::memory_order_relaxed))return;
            if(offset>=bufferBytes) {
                {
                    std::lock_guard<std::recursive_mutex> lock(mutex);
                    if(outputFailed)return;
                    for(auto& voice:voices) {
                        voice.RefillMovie();
                        voice.RefillMusic(decoder);
                    }
                    mix.fill(0.0f);
                    for(auto& voice:voices)
                        if(voice.playing && !voice.paused && !voice.chunks.empty())
                            voice.Mix(mix,sampleRate);
                    const float gain=masterGain;
                    for(std::size_t i=0;i<mix.size();++i)
                        block[i]=static_cast<int16_t>(std::clamp(mix[i]*gain,-32768.0f,32767.0f));
                }
                offset=0;
            }
            std::size_t accepted=0;
            try {
                accepted=sink->Write(reinterpret_cast<const unsigned char*>(block.data())+offset,bufferBytes-offset);
            } catch(const AudioFailure& failure) {
                FailOutput(failure.detail);return;
            } catch(const std::exception& failure) {
                FailOutput(failure.what());return;
            }
            if(accepted)offset+=accepted;
            else std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }

    void FailOutput(std::string detail)
    {
        std::lock_guard<std::recursive_mutex> lock(mutex);
        if(!outputFailed) {outputFailed=true;outputError=std::move(detail);}
    }

    Voice* Find(const WorldAudioRequest& operation)
    {
        for(auto& voice:voices)
            if(voice.sample.instance==operation.instance && voice.sample.generation==operation.instanceGeneration)
                return &voice;
        return nullptr;
    }

    Voice& RequireVoice(const WorldAudioRequest& operation)
    {
        auto* voice=Find(operation);
        if(!voice)throw AudioFailure{WORLD_AUDIO_STALE_REFERENCE,"Audio command lost its voice"};
        return *voice;
    }

    Voice& Allocate(const WorldAudioRequest& operation,uint16_t channels)
    {
        const auto id=operation.reservedVoiceId;
        if(!operation.instance || (channels!=1 && channels!=2) ||
            operation.reservedVoiceChannels!=channels || id+channels>voices.size())
            throw AudioFailure{WORLD_AUDIO_INVALID_BINDING,"Invalid native audio channel reservation"};
        auto& voice=voices[id];
        for(std::size_t other=0;other<voices.size();++other) {
            const auto& held=voices[other];
            if(!held.sample.instance)continue;
            if(other==id && held.sample.instance==operation.instance &&
                held.sample.generation==operation.instanceGeneration)continue;
            if(other<id+channels && id<other+held.mix.channels)
                throw AudioFailure{WORLD_AUDIO_STALE_REFERENCE,"native audio channels still have a previous owner"};
        }
        check(library.Voices().Assign(operation,id),"Assign native audio voice");
        voice=Voice{};
        voice.sample={operation.instance,operation.instanceGeneration};
        voice.sequence=operation.sequence;
        voice.bank=operation.bank;
        voice.envelope=NativeEnvelope(CaptureVoiceEnvelope(operation));
        voice.mix.Initialize(channels,!operation.instance->sampleType,0x3FFF,0,mode);
        return voice;
    }

    void Observe(const WorldAudioRequest& operation)
    {
        bVoiceStatusSnapshot snapshot{};
        for(std::size_t i=0;i<voices.size();++i) {
            auto& voice=voices[i];
            voice.RefillMovie();
            snapshot[i]={voice.sample,voice.sequence,voice.playing && (!voice.chunks.empty() || voice.Streaming()),
                voice.opened && !voice.chunks.empty(),voice.mix.channels};
        }
        check(library.Voices().CompleteUpdate(operation,snapshot),"Observe native audio voices");
        for(std::size_t i=0;i<voices.size();++i) {
            const auto& voice=voices[i];
            auto* sample=voice.sample.instance;
            if(snapshot[i].prebuffered && sample && sample->occupied && !sample->retiring &&
                sample->generation==voice.sample.generation && !sample->prebuffered &&
                sample->playSequence==voice.sequence)
                check(sample->sampleType==1?worldAudioSpeechEvent(&queue,voice.sample,voice.sequence,4):
                    worldAudioStreamEvent(&queue,voice.sample,voice.sequence,4),"Notify native stream readiness");
        }
    }

    NativeAudioApply Apply(const WorldAudioRequest& operation)
    {
        if(operation.instance && operation.instance->retiring && operation.kind!=WORLD_AUDIO_STOP) {
            streamDecodes.erase(operation.sequence);musicDecodes.erase(operation.sequence);
            return NativeAudioApply::Cancelled;
        }
        switch(operation.kind) {
        case WORLD_AUDIO_INITIALIZE_DEVICE:
            StartOutput();
            break;
        case WORLD_AUDIO_LOAD_REGION:
            if(!operation.bank || !banks.try_emplace(operation.bank,*operation.bank).second)
                throw AudioFailure{WORLD_AUDIO_INVALID_BINDING,"Invalid native audio bank load"};
            check(library.CompleteRegion(operation,true),"Complete native audio bank load");
            break;
        case WORLD_AUDIO_UNLOAD_BANK:
            for(auto& voice:voices) {
                if(voice.sample.instance && voice.bank==operation.bank) {
                    library.Voices().ReleaseSample(voice.sample);
                    voice=Voice{};
                }
            }
            if(banks.erase(operation.bank)!=1)
                throw AudioFailure{WORLD_AUDIO_STALE_REFERENCE,"native audio bank was already unloaded"};
            break;
        case WORLD_AUDIO_DRIVER_UPDATE:
            Observe(operation);
            break;
        case WORLD_AUDIO_PRIME:
            Allocate(operation,operation.reservedVoiceChannels);
            break;
        case WORLD_AUDIO_PLAY: {
            Voice* voice=Find(operation);
            if(!operation.instance)
                throw AudioFailure{WORLD_AUDIO_INVALID_BINDING,"PLAY has no retained sample"};
            if(!operation.instance->sampleType) {
                const auto bank=banks.find(operation.bank);
                if(bank==banks.end() || !operation.cue || operation.cue->metadataSize!=52)
                    throw AudioFailure{WORLD_AUDIO_RESOURCE_FAILURE,"PLAY has no resident audio bank cue"};
                const auto base=reinterpret_cast<uintptr_t>(operation.bank->metadata);
                const auto address=reinterpret_cast<uintptr_t>(operation.cue->metadata);
                if(!base || address<base || address-base>operation.bank->metadataSize ||
                    operation.bank->metadataSize-(address-base)<52)
                    throw AudioFailure{WORLD_AUDIO_RESOURCE_FAILURE,"PLAY has invalid resident cue metadata"};
                auto pcm=bank->second.Acquire(address-base);
                voice=&Allocate(operation,pcm->channels);
                voice->chunks.push_back(std::move(pcm));
                voice->loop=GetLoop(operation.cue->metadata[0x21])!=0;
            } else if(!voice || !voice->opened) {
                throw AudioFailure{WORLD_AUDIO_INVALID_BINDING,"PLAY has no buffered native stream"};
            }
            check(library.Voices().Assign(operation,operation.reservedVoiceId),"Start native audio voice");
            voice->mix.Initialize(voice->mix.channels,!operation.instance->sampleType,
                operation.sampleVolume,operation.samplePan,mode);
            voice->pitch=operation.samplePitch;
            voice->sequence=operation.sequence;
            voice->envelope.KeyOn(0);
            voice->playing=true;
            voice->paused=false;
            break;
        }
        case WORLD_AUDIO_OPEN_STREAM: {
            const auto* source=operation.streamSource;
            if(!source || !operation.instance)
                throw AudioFailure{WORLD_AUDIO_INVALID_BINDING,"OPEN has no retained native stream"};
            if(source->movie) {
                auto* voice=Find(operation);
                if(!voice || voice->movie!=source) {
                    voice=&Allocate(operation,2);
                    voice->movie=source;
                }
                voice->RefillMovie();
                if(voice->chunks.empty())return NativeAudioApply::Blocked;
                voice->opened=true;
                voice->sequence=operation.sequence;
            } else if(operation.instance->completionKind==WORLD_AUDIO_COMPLETION_JUKEBOX) {
                auto decoded=OpenMusic(operation);
                if(!decoded)return NativeAudioApply::Blocked;
                auto stream=std::move(*decoded);
                auto& voice=Allocate(operation,stream.first.pcm.channels);
                voice.music=std::move(stream.stream);
                voice.musicFinished=stream.first.last;
                voice.Append(std::move(stream.first.pcm));
                voice.opened=true;
            } else {
                auto decoded=DecodeStream(operation);
                if(!decoded)return NativeAudioApply::Blocked;
                auto pcm=std::move(*decoded);
                auto& voice=Allocate(operation,pcm.channels);
                voice.Append(std::move(pcm));
                voice.opened=true;
            }
            break;
        }
        case WORLD_AUDIO_APPEND_CHAIN:
        case WORLD_AUDIO_OPEN_CHAIN: {
            auto decoded=DecodeStream(operation);
            if(!decoded)return NativeAudioApply::Blocked;
            auto pcm=std::move(*decoded);
            auto* voice=Find(operation);
            if(!voice) {
                if(operation.kind==WORLD_AUDIO_APPEND_CHAIN)
                    throw AudioFailure{WORLD_AUDIO_STALE_REFERENCE,"native speech append has no primed voice"};
                voice=&Allocate(operation,pcm.channels);
            }
            if(voice->chunks.empty())voice->cursor=0;
            if(voice->chunks.size()>=64)
                throw AudioFailure{WORLD_AUDIO_CAPACITY,"native speech chain exceeds PCM buffer capacity"};
            voice->Append(std::move(pcm));
            if(operation.kind==WORLD_AUDIO_OPEN_CHAIN) {
                check(library.Voices().Assign(operation,operation.reservedVoiceId),"Open native speech chain");
                voice->opened=true;
                voice->sequence=operation.sequence;
            }
            break;
        }
        case WORLD_AUDIO_STOP: {
            auto* voice=Find(operation);
            if(voice) {
                voice->playing=voice->paused=voice->opened=voice->loop=false;
                voice->chunks.clear();
                voice->movie=nullptr;
                voice->movieHistory={};
                voice->music.reset();
                voice->musicRead={};voice->musicFinished=false;
                voice->cursor=0;
                if(operation.releaseDeviceVoice)*voice=Voice{};
            }
            check(library.Voices().CompleteStop(operation),"Stop native audio voice");
            break;
        }
        case WORLD_AUDIO_SET_SAMPLE_VOLUME:
            RequireVoice(operation).mix.SetVolume(operation.sampleVolume,mode);
            break;
        case WORLD_AUDIO_SET_PITCH_OFFSET:
            RequireVoice(operation).pitch=operation.samplePitch;
            break;
        case WORLD_AUDIO_SET_CONTROL_CODE:
            RequireVoice(operation).mix.SetAzimuth(operation.controlCode,mode);
            break;
        case WORLD_AUDIO_SET_PAUSED:
            RequireVoice(operation).paused=operation.parameterValue!=0.0f;
            break;
        case WORLD_AUDIO_SET_MUTED:
            RequireVoice(operation).mix.Mute(operation.muted!=0,operation.instance->savedMuteVolume,mode);
            break;
        case WORLD_AUDIO_SET_AUDIO_MODE:
            if(operation.audioMode<0 || operation.audioMode>2)
                throw AudioFailure{WORLD_AUDIO_INVALID_BINDING,"Invalid native audio mode"};
            mode=static_cast<uint8_t>(operation.audioMode+1);
            for(auto& voice:voices)if(voice.sample.instance)voice.mix.SetMode(mode);
            break;
        case WORLD_AUDIO_SET_REGION_PATH:
        case WORLD_AUDIO_SET_CHANNEL_VOLUME:
        case WORLD_AUDIO_FADE_VOLUME:
            // The engine owns these publications and emits actual per-voice changes.
            break;
        case WORLD_AUDIO_SET_CORE_EFFECT_VOLUME:
        case WORLD_AUDIO_SET_CORE_EFFECT_PAN:
        case WORLD_AUDIO_SET_CORE_EFFECT_ATTRIBUTE:
        case WORLD_AUDIO_SET_CORE_EFFECT_ENABLED:
            // This first backend mixes the dry outputs. The reverb buses
            // do not affect the retained dry voice gain or sample timing.
            break;
        default:
            throw AudioFailure{WORLD_AUDIO_BACKEND_FAILURE,"Unsupported native audio request"};
        }
        return NativeAudioApply::Applied;
    }

    bSound& library;
    WorldAudioRequestQueue& queue;
    NativeAudioCommandPump commands;
    std::map<const WorldAudioBank*,NativeSoundBankCache> banks;
    std::array<Voice,48> voices{};
    std::unique_ptr<Sink> sink;
    unsigned sampleRate{requestedSampleRate};
    float masterGain{1.0f};
    uint8_t mode{2};
    bool initialized{};
    std::recursive_mutex mutex;
    std::thread outputThread;
    std::atomic<bool> outputStop{false};
    std::string outputError;
    bool outputFailed{};
    std::map<std::uint64_t,std::future<PcmWave>> streamDecodes;
    std::map<std::uint64_t,std::future<NativeJukeboxStart>> musicDecodes;
    NativeAsyncWorker decoder;
};

AudioDevice::AudioDevice()=default;
AudioDevice::~AudioDevice()=default;

WorldAudioResult AudioDevice::Open(bSound& sound)
{
    if(state_ || !sound.Driver())return WORLD_AUDIO_INVALID_BINDING;
    error_.clear();
    state_=std::make_unique<State>(sound);
    const auto result=Pump();
    if(result!=WORLD_AUDIO_OK)Close();
    return result;
}

WorldAudioResult AudioDevice::Pump()
{
    if(!state_)return WORLD_AUDIO_INVALID_BINDING;
    try {
        check(state_->commands.Pump(state_->queue,256,[this](const auto& request) {
            std::lock_guard<std::recursive_mutex> lock(state_->mutex);
            return state_->Apply(request);
        }),"Pump retained native audio commands");
        std::lock_guard<std::recursive_mutex> lock(state_->mutex);
        if(state_->outputFailed)
            throw AudioFailure{WORLD_AUDIO_BACKEND_FAILURE,state_->outputError};
        if(!state_->initialized)
            throw AudioFailure{WORLD_AUDIO_INVALID_BINDING,"Missing native audio initialize request"};
        return WORLD_AUDIO_OK;
    } catch(const AudioFailure& failure) {
        error_=failure.detail;
        if(const auto& request=state_->commands.Current())
            error_+=" [request "+std::to_string(request->kind)+", sequence "+std::to_string(request->sequence)+"]";
        return failure.result;
    } catch(const std::exception& failure) {
        error_=failure.what();
        return WORLD_AUDIO_RESOURCE_FAILURE;
    }
}

void AudioDevice::SetMasterGain(float gain) noexcept
{
    if(!state_)return;
    std::lock_guard<std::recursive_mutex> lock(state_->mutex);
    state_->masterGain=std::clamp(gain,0.0f,1.0f);
}

WorldAudioResult AudioDevice::Close()
{
    if(!state_)return WORLD_AUDIO_INVALID_BINDING;
    auto& sound=state_->library;
    state_->StopOutput();
    state_->decoder.Stop();
    for(const auto& voice:state_->voices)if(voice.sample.instance)sound.Voices().ReleaseSample(voice.sample);
    state_.reset();
    return sound.CancelDeviceRequestsAfterClose();
}
}
