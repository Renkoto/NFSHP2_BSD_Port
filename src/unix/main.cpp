// SDL2 + Vulkan host for Unix-like systems (FreeBSD first, Linux as a bonus).
// Audio goes through src/unix/audio.cpp (sndio), input through src/unix/input.cpp.
#include "audio.hpp"
#include "profile.hpp"
#include "input.hpp"

#include "indep/inc/Ecstasy.hpp"
#include "indep/inc/Flags.hpp"
#include "indep/inc/Fred.hpp"
#include "indep/inc/Timer.hpp"
#ifdef HP2_UNIX_LAUNCHER
#include "launcher.hpp"
#endif
#include "bware/inc/bFile.hpp"
#include "bware/inc/bWare.hpp"

#include <SDL.h>
#include <SDL_vulkan.h>

#include <unistd.h>
#if defined(__FreeBSD__) || defined(__DragonFly__)
#include <sys/types.h>
#include <sys/sysctl.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <limits>
#include <utility>
#include <vector>

namespace hp2 {

#ifdef HP2_ENABLE_OPENGL
void* CreateOpenGLContext(SDL_Window* window);
void DestroyOpenGLContext(void* context);
void MakeOpenGLCurrent(void* window,void* context);
void SwapOpenGLBuffers(void* window);
void* GetOpenGLProcAddress(const char* name);
void GetOpenGLDrawableSize(void* window,int* width,int* height);
void SetOpenGLSwapInterval(void* window,int interval);
#endif

namespace {
namespace fs=std::filesystem;

std::FILE* sessionLog=nullptr;

void WriteSessionEvent(const char* event,const char* detail) noexcept
{
    if(!sessionLog)return;
    std::fprintf(sessionLog,"%s %s\n",event?event:"",detail?detail:"");
    std::fflush(sessionLog);
}

struct SessionLog {
    explicit SessionLog(const fs::path& directory)
    {
        std::error_code ignored;
        fs::create_directories(directory,ignored);
        sessionLog=std::fopen((directory/"NFSHP2_session.log").c_str(),"w");
        platform::BindSessionSink(WriteSessionEvent);
    }
    ~SessionLog()
    {
        platform::BindSessionSink(nullptr);
        if(sessionLog)std::fclose(sessionLog);
        sessionLog=nullptr;
    }
    SessionLog(const SessionLog&)=delete;
    SessionLog& operator=(const SessionLog&)=delete;
};

struct MenuPointer {
    struct Sample {
        SDL_Point point;
        bool pressed{},held{},released{};
    };
    std::optional<SDL_Point> press,release,motion;
    SDL_Point dragPoint{};
    bool captured{};

    void Press(SDL_Point point,bool capture) noexcept
    {
        press=point;release.reset();motion.reset();
        dragPoint=point;captured=capture;
    }
    void Move(SDL_Point point) noexcept
    {
        motion=point;
        if(captured)dragPoint=point;
    }
    void Release(SDL_Point point) noexcept
    {
        if(!captured)return;
        captured=false;release=point;motion.reset();
    }
    std::optional<Sample> Take() noexcept
    {
        if(const auto point=std::exchange(press,std::nullopt)) {
            if(release && release->x==point->x && release->y==point->y)release.reset();
            return Sample{*point,true,captured || release.has_value(),false};
        }
        if(const auto point=std::exchange(release,std::nullopt))return Sample{*point,false,false,true};
        if(const auto point=std::exchange(motion,std::nullopt))return Sample{*point,false,captured,false};
        return std::nullopt;
    }
};

std::size_t FreeMemory()
{
#if defined(__FreeBSD__) || defined(__DragonFly__)
    unsigned int pageSize=0,freePages=0,inactivePages=0;
    std::size_t size=sizeof(pageSize);
    if(sysctlbyname("hw.pagesize",&pageSize,&size,nullptr,0)!=0 || !pageSize)
        throw std::runtime_error("Could not read hw.pagesize");
    size=sizeof(freePages);
    if(sysctlbyname("vm.stats.vm.v_free_count",&freePages,&size,nullptr,0)!=0)
        throw std::runtime_error("Could not read vm.stats.vm.v_free_count");
    size=sizeof(inactivePages);
    if(sysctlbyname("vm.stats.vm.v_inactive_count",&inactivePages,&size,nullptr,0)!=0)inactivePages=0;
    return static_cast<std::size_t>(freePages+inactivePages)*pageSize;
#elif defined(__linux__)
    std::ifstream meminfo("/proc/meminfo");
    std::string key;unsigned long long value=0;
    std::string line;
    unsigned long long memAvailable=0,memFree=0,buffers=0,cached=0;
    bool haveAvailable=false,haveFree=false;
    while(std::getline(meminfo,line)) {
        std::istringstream fields(line);
        if(!(fields>>key>>value))continue;
        if(key=="MemAvailable:"){memAvailable=value;haveAvailable=true;}
        else if(key=="MemFree:"){memFree=value;haveFree=true;}
        else if(key=="Buffers:"){buffers=value;}
        else if(key=="Cached:"){cached=value;}
    }
    if(haveAvailable)
        return static_cast<std::size_t>(std::min<unsigned long long>(memAvailable*1024ull,
            std::numeric_limits<std::size_t>::max()));
    if(haveFree)
        return static_cast<std::size_t>(std::min<unsigned long long>((memFree+buffers+cached)*1024ull,
            std::numeric_limits<std::size_t>::max()));
    throw std::runtime_error("MemAvailable is missing from /proc/meminfo");
#else
    const long pages=sysconf(_SC_PHYS_PAGES),size=sysconf(_SC_PAGESIZE);
    if(pages<=0 || size<=0)throw std::runtime_error("Physical memory size is unavailable");
    return static_cast<std::size_t>(pages)*static_cast<std::size_t>(size)/2;
#endif
}

class UnixApplicationHost final:public NativeApplicationHost {
public:
    UnixApplicationHost(const NativePcSettings& settings,const fs::path& pcFile)
        :width_(static_cast<std::uint32_t>(settings.width)),height_(static_cast<std::uint32_t>(settings.height)),
        monitorDevice_(settings.monitorDevice),pcSettings_(settings),pcFile_(pcFile)
    {
        Require(SDL_InitSubSystem(SDL_INIT_VIDEO|SDL_INIT_EVENTS|SDL_INIT_GAMECONTROLLER)==0,SDL_GetError());
        sdlReady_=true;

        // Resolve the requested backend. "auto" prefers Vulkan and falls back
        // to OpenGL on device-creation failure. A single-backend build always
        // uses its compiled backend regardless of the request.
        [[maybe_unused]] bool wantVulkan=true;
#if defined(HP2_ENABLE_OPENGL) && defined(HP2_ENABLE_VULKAN)
        if(settings.renderer=="gl")wantVulkan=false;
#elif defined(HP2_ENABLE_OPENGL)
        wantVulkan=false; // OpenGL-only build
#endif
        // "auto" keeps Vulkan first when both are built.
        [[maybe_unused]] const bool vulkanForced=settings.renderer=="vulkan";

        auto setupAndCreateGraphics=[&](bool vulkan) {
#ifdef HP2_ENABLE_OPENGL
            const Uint32 windowFlags=vulkan ?
                (SDL_WINDOW_VULKAN|SDL_WINDOW_ALLOW_HIGHDPI|SDL_WINDOW_HIDDEN) :
                (SDL_WINDOW_OPENGL|SDL_WINDOW_ALLOW_HIGHDPI|SDL_WINDOW_HIDDEN);
#else
            const Uint32 windowFlags=SDL_WINDOW_VULKAN|SDL_WINDOW_ALLOW_HIGHDPI|SDL_WINDOW_HIDDEN;
#endif
            window_=SDL_CreateWindow("Need for Speed Hot Pursuit 2",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,
                settings.width,settings.height,windowFlags);
            Require(window_!=nullptr,SDL_GetError());
            presentationLimit_.SetLimit(settings.frameLimit);
            presentationLimit_.Reset(FrameTime());
            graphicsIsVulkan_=vulkan;
            graphics_=CreateGraphics(settings);
            ApplyDisplaySettings(settings.width,settings.height,settings.fullscreen,settings.vsync);
            input_=std::make_unique<UnixInputDevice>(settings.input);
            RefreshClientSize();
            SDL_ShowWindow(window_);
            SDL_RaiseWindow(window_);
        };

        [[maybe_unused]] bool triedVulkan=false;
        try {
#ifdef HP2_ENABLE_VULKAN
            if(wantVulkan) {
                triedVulkan=true;
                setupAndCreateGraphics(true);
            } else
#endif
#ifdef HP2_ENABLE_OPENGL
            {
                setupAndCreateGraphics(false);
            }
#else
            {
                throw std::runtime_error("No graphics backend compiled");
            }
#endif
        } catch(...) {
#ifdef HP2_ENABLE_VULKAN
#ifdef HP2_ENABLE_OPENGL
            // Auto mode only: Vulkan failed (no loader, no usable device),
            // so recreate the window with OpenGL flags and retry. A forced
            // Vulkan request propagates the error instead.
            if(!vulkanForced && triedVulkan) {
                graphics_.reset();
                if(window_) {SDL_DestroyWindow(window_);window_=nullptr;}
                glContext_=nullptr;
                try {
                    setupAndCreateGraphics(false);
                } catch(...) {
                    Close();throw;
                }
            } else
#endif
#endif
            {
                Close();throw;
            }
        }
    }
    ~UnixApplicationHost() override {Close();}

    void RecordSessionEvent(const char* event,const char* detail) noexcept override {WriteSessionEvent(event,detail);}
    void BindPresentationClock(const GameTime& clock)
    {
        Require(!presentationClock_,"Display clock is already bound");
        presentationClock_=&clock;PublishRefreshTiming();
    }
    void BindFullscreenToggle(std::function<void()> action) {fullscreenToggle_=std::move(action);}

    bool PollEvents() override
    {
        bool wasMinimized=false;
        for(;;) {
            SDL_Event event;
            while(SDL_PollEvent(&event))HandleEvent(event);
            if(quit_)return false;
            if(!(SDL_GetWindowFlags(window_)&SDL_WINDOW_MINIMIZED))break;
            wasMinimized=true;
            if(!SDL_WaitEvent(&event))throw std::runtime_error(SDL_GetError());
            HandleEvent(event);
            if(quit_)return false;
        }
        if(wasMinimized) {++presentationTimingEpoch_;presentationLimit_.Reset(FrameTime());}
        input_->Poll(fullscreenKeyConsumed_);
        RefreshMenuCursor();
        RefreshClientSize();
        if(fullscreenTogglePending_ && fullscreenToggle_) {
            fullscreenTogglePending_=false;
            fullscreenToggle_();
        }
        if(graphics_)graphics_->CollectCompletedSunDepth();
        PublishRefreshTiming();
        return true;
    }
    std::uint64_t PresentationTimingEpoch() const noexcept override {return presentationTimingEpoch_;}
    bool PresentationDue(NativeFrameTiming::Clock::time_point now) const noexcept override
    {return presentationLimit_.Due(now);}
    NativeFrameTiming::Clock::time_point PresentationDeadline() const noexcept override
    {return presentationLimit_.Deadline();}
    void WaitUntil(NativeFrameTiming::Clock::time_point deadline) override
    {
        // Sleep most of the interval, then yield through the last stretch.
        constexpr auto margin=std::chrono::microseconds(500);
        for(;;) {
            const auto remaining=deadline-FrameTime();
            if(remaining<=NativeFrameTiming::Clock::duration::zero())return;
            if(remaining>margin)std::this_thread::sleep_for(std::min<NativeFrameTiming::Clock::duration>(
                remaining-margin,std::chrono::milliseconds(1000)));
            else std::this_thread::yield();
        }
    }
    void BeginInputStep(NativeFrameTiming::Clock::time_point boundary) override {input_->BeginStep(boundary);}
    int32_t ReadInput(int32_t port,JoystickControls& destination) override {return input_->ReadInput(port,destination);}
    void SetMenuInput(bool menu,bool pause,bool split) noexcept override {input_->SetMenuInput(menu,pause,split);}
    void SetReplayInput(bool enabled) noexcept override {replayInput_=enabled;input_->SetReplayInput(enabled);}
    bool MenuPointerHeld() const noexcept override
    {return replayInput_?(SDL_GetMouseState(nullptr,nullptr)&SDL_BUTTON_LMASK)!=0:menuPointerHeld_;}
    void SetMenuPointer(bool enabled) noexcept override
    {
        if(menuPointerEnabled_==enabled)return;
        menuPointerEnabled_=enabled;
        if(!enabled) {
            if(menuPointer_.captured)SDL_CaptureMouse(SDL_FALSE);
            menuPointer_={};menuPointerHeld_=false;
            pointerMoved_=false;pointerClick_=false;wheelDelta_=0;lastMouseUse_=0;
        }
        RefreshMenuCursor();
    }
    std::pair<int,int> MenuMonitorSize() const noexcept override
    {
        SDL_Rect bounds{};
        if(SDL_GetDisplayBounds(DisplayIndex(),&bounds)!=0)return {16384,16384};
        return {bounds.w,bounds.h};
    }
    bool ReadMenuPointer(float& x,float& y,bool& click,int& wheel) noexcept override
    {
        wheel=std::exchange(wheelDelta_,0);
        if(!menuPointerEnabled_ || !clientWidth_ || !clientHeight_)return false;
        const auto sample=replayInput_?std::nullopt:menuPointer_.Take();
        const bool released=sample && sample->released;
        if(!input_->Focused() && !released)return false;
        SDL_Point point{};
        if(sample) {
            point=sample->point;click=sample->pressed;menuPointerHeld_=sample->held;
        } else {
            click=replayInput_ && std::exchange(pointerClick_,false);
            const bool moved=replayInput_ && std::exchange(pointerMoved_,false);
            if(!moved && !click && !wheel && !(replayInput_ && MenuPointerHeld()))return false;
            int cursorX=0,cursorY=0;
            SDL_GetMouseState(&cursorX,&cursorY);
            point=ToDrawable(cursorX,cursorY);
        }
        const auto width=static_cast<float>(clientWidth_),height=static_cast<float>(clientHeight_);
        const auto [canvasWidth,canvasHeight]=LogicalCanvas();
        const float logicalWidth=static_cast<float>(canvasWidth);
        const float logicalHeight=static_cast<float>(canvasHeight);
        const float scale=std::min(width/logicalWidth,height/logicalHeight);
        const std::array<float,4> presentation{{(width-logicalWidth*scale)*0.5f,(height-logicalHeight*scale)*0.5f,
            logicalWidth*scale,logicalHeight*scale}};
        const auto viewport=racePresentation_?presentation:
            ecstasyNativeUiViewport(EcstasyUiPlacement::CenteredCanvas,presentation);
        const bool outside=point.x<viewport[0] || point.y<viewport[1] ||
            point.x>=viewport[0]+viewport[2] || point.y>=viewport[1]+viewport[3];
        if(outside && (click || replayInput_ || !(menuPointerHeld_ || released)))return false;
        x=std::clamp((static_cast<float>(point.x)-viewport[0])*640.0f/viewport[2],0.0f,640.0f);
        y=std::clamp((static_cast<float>(point.y)-viewport[1])*480.0f/viewport[3],0.0f,480.0f);
        input_->UseKeyboardPrompts();
        return true;
    }
    platform::NativePromptDevice PromptDevice() const noexcept override {return input_->PromptDevice();}
    platform::NativePromptDevice GamepadPromptDevice(std::int32_t port) const noexcept override
    {return input_->GamepadPromptDevice(port);}
    const NativePcSettings* PcSettings() const noexcept override {return &pcSettings_;}
    void PreviewMasterVolume(std::optional<std::int32_t> gain) noexcept override {previewMasterVolume_=gain;}
    bool SavePcSettings(const NativePcSettings& settings,std::string& error) override
    {
        const auto previous=pcSettings_;
        const bool rebuild=previous.antialiasing!=settings.antialiasing ||
            previous.textureFilter!=settings.textureFilter || previous.anisotropy!=settings.anisotropy;
        const bool display=previous.width!=settings.width || previous.height!=settings.height ||
            previous.fullscreenSize!=settings.fullscreenSize ||
            previous.fullscreen!=settings.fullscreen || previous.vsync!=settings.vsync;
        const bool resize=previous.raceAspect!=settings.raceAspect || previous.renderScale!=settings.renderScale;
        try {validateNativePcSettings(settings);}
        catch(const std::exception& failure) {error=failure.what();return false;}
        const auto apply=[&](const NativePcSettings& requested) {
            pcSettings_=requested;
            if(rebuild)graphics_.reset();
            if(display)ApplyDisplaySettings(requested.width,requested.height,requested.fullscreen,requested.vsync);
            if(rebuild) {
                // A new device starts without the render extent and logical canvas.
                graphics_=CreateGraphics(requested);
                graphics_->ConfigurePresentation(requested.vsync);
                ResizeRenderTargets();
            } else if(resize)ResizeRenderTargets();
            input_->SetSettings(requested.input);
            presentationLimit_.SetLimit(requested.frameLimit);
            graphics_->SetSharpScaling(requested.sharpScaling);
            configureNativeRenderSettings(requested.render);
            applicationShowFrameRate=requested.showFps;
        };
        try {
            apply(settings);
            saveNativePcSettings(pcFile_,settings);
            return true;
        } catch(const std::exception& failure) {
            error=failure.what();
            apply(previous);
            return false;
        }
    }
    std::string InputDeviceName(std::int32_t port) const override {return input_->DeviceName(port);}
    void BeginBindingCapture(std::int32_t port) noexcept override {input_->BeginBindingCapture(port);}
    std::uint16_t CapturedKey() const noexcept override {return input_->CapturedKey();}
    void SetMenuTextInput(bool enabled) noexcept override
    {
        if(enabled==menuTextInput_)return;
        menuTextInput_=enabled;menuTextLength_=0;
        if(enabled)SDL_StartTextInput();else SDL_StopTextInput();
    }
    std::string TakeMenuTextInput() override
    {
        const auto length=std::exchange(menuTextLength_,std::size_t{});
        return std::string(menuText_.data(),length);
    }
    void SetRumble(int32_t port,uint8_t smallMotor,uint8_t large) override {input_->SetRumble(port,smallMotor,large);}
    void SubmitFrame(EcstasyFrame& frame) override
    {
        const auto started=FrameTime();
        graphics_->Render(frame);
        presentationLimit_.Presented(started);
        PublishRefreshTiming();
    }
    bool TrySubmitPreparedFrame() override
    {
        if(!graphics_ || !graphics_->CanRenderPrepared())return false;
        const auto started=FrameTime();
        if(!graphics_->RenderPrepared())return false;
        presentationLimit_.Presented(started);
        PublishRefreshTiming();
        return true;
    }
    void InvalidatePreparedFrame() noexcept override
    {
        if(graphics_)graphics_->InvalidatePrepared();
    }
    bool ReadRenderStatistics(EcstasyVulkanFrameStatistics& result) const noexcept override
    {
        if(!graphics_)return false;
        // Both backends publish an EcstasyVulkanFrameStatistics (the GL device
        // fills the CPU and GL_TIME_ELAPSED fields); the HUD frame rates need it.
        const auto* base=graphics_->LastFrameStatistics();
        if(!base)return false;
        result=*static_cast<const EcstasyVulkanFrameStatistics*>(base);
        return true;
    }
    WorldAudioResult OpenAudio(bSound& sound) override
    {
        const auto result=audio_.Open(sound);char detail[160]{};
        std::snprintf(detail,sizeof(detail),"operation=open result=%d route=%s",static_cast<int>(result),
#ifdef HP2_AUDIO_OPENAL
            "openal"
#elif defined(HP2_AUDIO_SNDIO)
            "sndio"
#else
            "null"
#endif
            );
        RecordSessionEvent("audio.device",detail);
        if(result!=WORLD_AUDIO_OK && !audio_.Error().empty())RecordSessionEvent("audio.error",audio_.Error().c_str());
        return result;
    }
    WorldAudioResult PumpAudio(bSound&) override
    {
        const auto gain=previewMasterVolume_.value_or(pcSettings_.masterVolume);
        if(actualMasterVolume_!=gain) {
            audio_.SetMasterGain(static_cast<float>(gain)/100.0f);
            actualMasterVolume_=gain;
        }
        const auto result=audio_.Pump();
        if(result!=audioPumpResult_) {
            audioPumpResult_=result;char detail[128]{};
            std::snprintf(detail,sizeof(detail),"operation=pump result=%d",static_cast<int>(result));
            RecordSessionEvent("audio.device",detail);
        }
        return result;
    }
    WorldAudioResult CloseAudio(bSound&) override
    {
        const auto result=audio_.Close();char detail[128]{};
        std::snprintf(detail,sizeof(detail),"operation=close result=%d",static_cast<int>(result));
        RecordSessionEvent("audio.device",detail);
        return result;
    }
    int Width() const override {return LogicalCanvas().first;}
    int Height() const override {return LogicalCanvas().second;}
    std::vector<std::pair<int,int>> MenuDisplayModes() const override
    {
        std::set<std::pair<int,int>> modes;
        const int count=SDL_GetNumDisplayModes(DisplayIndex());
        for(int index=0;index<count;++index) {
            SDL_DisplayMode mode{};
            if(SDL_GetDisplayMode(DisplayIndex(),index,&mode)==0 && mode.w>=320 && mode.h>=240)
                modes.emplace(mode.w,mode.h);
        }
        return {modes.begin(),modes.end()};
    }
    void SetRacePresentation(bool racing) override
    {
        if(racePresentation_==racing)return;
        racePresentation_=racing;
        ResizeRenderTargets();
    }
    std::size_t AvailableMemory() const override {return FreeMemory();}
    void ApplyDisplaySettings(int width,int height,bool fullscreen,bool vsync) override
    {
        Require(width>=320 && height>=240 && width<=16384 && height<=16384,"Invalid native display resolution");
        const auto fullSize=fullscreen?pcSettings_.fullscreenSize:std::pair<int,int>{};
        const std::array<int,6> request{{width,height,fullscreen?1:0,vsync?1:0,fullSize.first,fullSize.second}};
        if(appliedDisplayRequest_ && *appliedDisplayRequest_==request)return;
        const int display=DisplayIndex();
        if(fullscreen) {
            if(fullSize.first) {
                SDL_DisplayMode wanted{},closest{};
                wanted.w=fullSize.first;wanted.h=fullSize.second;
                Require(SDL_GetClosestDisplayMode(display,&wanted,&closest)!=nullptr &&
                    closest.w==fullSize.first && closest.h==fullSize.second,
                    "The selected monitor does not support the requested fullscreen resolution");
                Require(SDL_SetWindowDisplayMode(window_,&closest)==0,SDL_GetError());
                Require(SDL_SetWindowFullscreen(window_,SDL_WINDOW_FULLSCREEN)==0,SDL_GetError());
            } else {
                Require(SDL_SetWindowFullscreen(window_,SDL_WINDOW_FULLSCREEN_DESKTOP)==0,SDL_GetError());
            }
        } else {
            Require(SDL_SetWindowFullscreen(window_,0)==0,SDL_GetError());
            SDL_SetWindowSize(window_,width,height);
            SDL_SetWindowPosition(window_,SDL_WINDOWPOS_CENTERED_DISPLAY(display),SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        }
        if(!appliedDisplayRequest_) {
            const char* name=SDL_GetDisplayName(display);
            RecordSessionEvent("renderer.monitor",name?name:"unknown");
        }
        SDL_PumpEvents();
        RefreshClientSize();
        width_=clientWidth_;height_=clientHeight_;
        if(graphics_) {
            graphics_->ConfigurePresentation(vsync);
            ResizeRenderTargets();
        }
        appliedDisplayRequest_=request;
    }

private:
    int DisplayIndex() const noexcept
    {
        const int count=SDL_GetNumVideoDisplays();
        if(!monitorDevice_.empty())
            for(int index=0;index<count;++index) {
                const char* name=SDL_GetDisplayName(index);
                if(name && monitorDevice_==name)return index;
            }
        if(window_) {
            const int current=SDL_GetWindowDisplayIndex(window_);
            if(current>=0)return current;
        }
        return 0;
    }
    SDL_Point ToDrawable(int x,int y) const noexcept
    {
        int windowWidth=0,windowHeight=0;
        SDL_GetWindowSize(window_,&windowWidth,&windowHeight);
        if(windowWidth<=0 || windowHeight<=0)return {x,y};
        return {static_cast<int>(static_cast<std::int64_t>(x)*clientWidth_/windowWidth),
            static_cast<int>(static_cast<std::int64_t>(y)*clientHeight_/windowHeight)};
    }
    static bool CreateSurface(void* context,void* instance,std::uint64_t* surface)
    {
#ifdef HP2_ENABLE_VULKAN
        VkSurfaceKHR handle{};
        if(!SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(context),reinterpret_cast<VkInstance>(instance),&handle))
            return false;
        std::memcpy(surface,&handle,sizeof(handle)<sizeof(*surface)?sizeof(handle):sizeof(*surface));
        return true;
#else
        (void)context;(void)instance;(void)surface;
        return false;
#endif
    }
    std::unique_ptr<EcstasyDevice> CreateGraphics(const NativePcSettings& settings)
    {
        if(graphicsIsVulkan_) {
#ifdef HP2_ENABLE_VULKAN
            EcstasyVulkanOptions options;
            const auto [width,height]=LogicalCanvas();
            options.width=RenderExtent(width,height);options.height=RenderExtent(height,height);
            options.logicalWidth=static_cast<std::uint32_t>(width);options.logicalHeight=static_cast<std::uint32_t>(height);
            unsigned int count=0;
            Require(SDL_Vulkan_GetInstanceExtensions(window_,&count,nullptr)==SDL_TRUE,SDL_GetError());
            std::vector<const char*> extensions(count);
            Require(SDL_Vulkan_GetInstanceExtensions(window_,&count,extensions.data())==SDL_TRUE,SDL_GetError());
            for(const auto* extension:extensions)options.instanceExtensions.emplace_back(extension);
            options.nativeWindow=window_;options.createSurface=CreateSurface;options.surfaceContext=window_;
            options.vsync=settings.vsync;options.fixedRenderExtent=true;
            options.textureFilter=static_cast<EcstasyTextureFilter>(settings.textureFilter);
            options.antialiasing=static_cast<EcstasyAntialiasing>(settings.antialiasing);
            options.anisotropy=static_cast<std::uint32_t>(settings.anisotropy);
            options.adapterId=settings.videoAdapter;
            auto result=std::make_unique<EcstasyVulkanDevice>(options);
            result->SetSharpScaling(settings.sharpScaling);
            return result;
#else
            throw std::runtime_error("Vulkan backend not compiled");
#endif
        } else {
#ifdef HP2_ENABLE_OPENGL
            // OpenGL backend: create context, then device. A rebuilt device
            // must not leave the previous context alive.
            if(glContext_) {DestroyOpenGLContext(glContext_);glContext_=nullptr;}
            void* glContext=CreateOpenGLContext(window_);
            EcstasyOpenGLOptions options;
            options.nativeWindow=window_;
            options.context=glContext;
            options.makeCurrent=MakeOpenGLCurrent;
            options.swapBuffers=SwapOpenGLBuffers;
            options.setSwapInterval=SetOpenGLSwapInterval;
            options.getDrawableSize=GetOpenGLDrawableSize;
            options.getProcAddress=GetOpenGLProcAddress;
            options.destroyContext=DestroyOpenGLContext;
            options.vsync=settings.vsync;
            options.textureFilter=static_cast<EcstasyTextureFilter>(settings.textureFilter);
            options.antialiasing=static_cast<EcstasyAntialiasing>(settings.antialiasing);
            options.sharpScaling=settings.sharpScaling;
            options.anisotropy=static_cast<std::uint32_t>(settings.anisotropy);
            auto result=std::make_unique<EcstasyOpenGLDevice>(options);
            // Store context for later cleanup.
            glContext_=glContext;
            return result;
#else
            throw std::runtime_error("OpenGL backend not compiled");
#endif
        }
    }
    std::pair<int,int> LogicalCanvas() const noexcept
    {
        return nativeFitAspect({static_cast<int>(width_),static_cast<int>(height_)},
            racePresentation_?pcSettings_.raceAspect:std::pair<int,int>{});
    }
    void ResizeRenderTargets()
    {
        if(!graphics_)return;
        const auto [width,height]=LogicalCanvas();
        graphics_->Resize(RenderExtent(width,height),RenderExtent(height,height));
        graphics_->SetLogicalSize(static_cast<std::uint32_t>(width),static_cast<std::uint32_t>(height));
    }
    std::uint32_t RenderExtent(int dimension,int logicalHeight) const noexcept
    {
        if(!pcSettings_.renderScale)return static_cast<std::uint32_t>(dimension);
        const auto pixels=static_cast<std::uint64_t>(dimension)*448u*static_cast<unsigned>(pcSettings_.renderScale)/
            static_cast<unsigned>(logicalHeight);
        return static_cast<std::uint32_t>(std::clamp(pixels,std::uint64_t{1},std::uint64_t{16384}));
    }
    void RefreshClientSize()
    {
        int width=0,height=0;
        if(graphicsIsVulkan_) {
            SDL_Vulkan_GetDrawableSize(window_,&width,&height);
        } else {
            SDL_GL_GetDrawableSize(window_,&width,&height);
        }
        clientWidth_=static_cast<std::uint32_t>(std::max(0,width));
        clientHeight_=static_cast<std::uint32_t>(std::max(0,height));
    }
    void PublishRefreshTiming()
    {
        Require(presentationClock_,"Display clock has no live GameTime owner");
        const auto now=std::chrono::duration_cast<std::chrono::nanoseconds>(
            NativeFrameTiming::Clock::now().time_since_epoch()).count();
        Require(now>=0,"Monotonic clock is unavailable");
        const auto elapsed=refreshClock_.Observe(static_cast<std::uint64_t>(now),1000000000ull,
            gameTimeGetVideoMode(presentationClock_));
        for(std::uint64_t index=0;index<elapsed;++index) {
            graphicsNotifyPresentationComplete();platformNotifyVideoBlank();
        }
    }
    bool MenuCursorVisible() const noexcept
    {
        return menuPointerEnabled_ && lastMouseUse_ && SDL_GetTicks64()-lastMouseUse_<3000u &&
            (!input_ || input_->PromptDevice()==platform::NativePromptDevice::Keyboard);
    }
    void RefreshMenuCursor() noexcept
    {
        const bool visible=MenuCursorVisible();
        if(cursorVisible_==visible)return;
        cursorVisible_=visible;
        SDL_ShowCursor(visible?SDL_ENABLE:SDL_DISABLE);
    }
    void OnMouseUse() noexcept
    {
        lastMouseUse_=SDL_GetTicks64();
        input_->UseKeyboardPrompts();
        RefreshMenuCursor();
    }
    void PushMenuText(char value) noexcept
    {
        if(menuTextLength_<menuText_.size()) {
            menuText_[menuTextLength_++]=value;
            input_->UseKeyboardPrompts();
        }
    }
    // Alt+Enter toggles fullscreen and is withheld from the game input.
    bool HandleFullscreenShortcut(const SDL_KeyboardEvent& key) noexcept
    {
        if(key.keysym.scancode!=SDL_SCANCODE_RETURN && key.keysym.scancode!=SDL_SCANCODE_KP_ENTER)return false;
        if(key.type==SDL_KEYUP) {
            const bool consumed=fullscreenKeyConsumed_;
            fullscreenKeyConsumed_=false;
            return consumed;
        }
        if(key.repeat)return fullscreenKeyConsumed_;
        fullscreenKeyConsumed_=(key.keysym.mod&KMOD_ALT)!=0 && (key.keysym.mod&KMOD_CTRL)==0 && input_->Focused();
        if(fullscreenKeyConsumed_)fullscreenTogglePending_=!fullscreenTogglePending_;
        return fullscreenKeyConsumed_;
    }
    void HandleEvent(const SDL_Event& event) noexcept
    {
        switch(event.type) {
        case SDL_QUIT:quit_=true;return;
        case SDL_WINDOWEVENT:
            if(event.window.event==SDL_WINDOWEVENT_CLOSE)quit_=true;
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST && menuPointer_.captured) {
                menuPointer_.Release(menuPointer_.dragPoint);SDL_CaptureMouse(SDL_FALSE);
            }
            break;
        case SDL_KEYDOWN:case SDL_KEYUP:
            if(HandleFullscreenShortcut(event.key))return;
            if(event.type==SDL_KEYDOWN) {
                if(!event.key.repeat) {lastMouseUse_=0;RefreshMenuCursor();}
                if(menuTextInput_) {
                    char edit{};
                    switch(event.key.keysym.scancode) {
                    case SDL_SCANCODE_LEFT:edit=static_cast<char>(NativeMenuTextKey::Left);break;
                    case SDL_SCANCODE_RIGHT:edit=static_cast<char>(NativeMenuTextKey::Right);break;
                    case SDL_SCANCODE_HOME:edit=static_cast<char>(NativeMenuTextKey::Home);break;
                    case SDL_SCANCODE_END:edit=static_cast<char>(NativeMenuTextKey::End);break;
                    case SDL_SCANCODE_DELETE:edit=static_cast<char>(NativeMenuTextKey::Delete);break;
                    case SDL_SCANCODE_BACKSPACE:edit=8;break;
                    case SDL_SCANCODE_RETURN:case SDL_SCANCODE_KP_ENTER:edit=13;break;
                    case SDL_SCANCODE_ESCAPE:if(!event.key.repeat)edit=27;break;
                    default:break;
                    }
                    if(edit)PushMenuText(edit);
                    return;
                }
            }
            break;
        case SDL_TEXTINPUT:
            if(menuTextInput_) {
                for(const char* text=event.text.text;*text;++text) {
                    const auto value=static_cast<unsigned char>(*text);
                    if(value>=32 && value<=126)PushMenuText(static_cast<char>(value));
                }
                return;
            }
            break;
        case SDL_MOUSEMOTION:
            if(menuPointerEnabled_) {
                const auto point=ToDrawable(event.motion.x,event.motion.y);
                if(replayInput_)pointerMoved_=true;else menuPointer_.Move(point);
                if(lastMouseSeen_)OnMouseUse();
                lastMouseSeen_=true;
            }
            return;
        case SDL_MOUSEBUTTONDOWN:
            if(event.button.button==SDL_BUTTON_LEFT && menuPointerEnabled_) {
                OnMouseUse();
                if(replayInput_)pointerClick_=true;
                else {
                    const bool captured=SDL_CaptureMouse(SDL_TRUE)==0;
                    menuPointer_.Press(ToDrawable(event.button.x,event.button.y),captured);
                }
            }
            return;
        case SDL_MOUSEBUTTONUP:
            if(event.button.button==SDL_BUTTON_LEFT && menuPointer_.captured) {
                menuPointer_.Release(ToDrawable(event.button.x,event.button.y));
                SDL_CaptureMouse(SDL_FALSE);
            }
            return;
        case SDL_MOUSEWHEEL:
            if(menuPointerEnabled_) {
                OnMouseUse();
                wheelDelta_=std::clamp(wheelDelta_+event.wheel.y,-10,10);
            }
            return;
        default:break;
        }
        input_->HandleEvent(event);
    }
    void Close() noexcept
    {
        // Destroy the device while its OpenGL context is still current;
        // glDelete* calls need a live context.
        graphics_.reset();input_.reset();
#ifdef HP2_ENABLE_OPENGL
        if(glContext_) {DestroyOpenGLContext(glContext_);glContext_=nullptr;}
#endif
        if(menuTextInput_)SDL_StopTextInput();
        if(window_) {SDL_DestroyWindow(window_);window_=nullptr;}
        if(sdlReady_) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO|SDL_INIT_EVENTS|SDL_INIT_GAMECONTROLLER);
            sdlReady_=false;
        }
    }

    SDL_Window* window_{};
    bool sdlReady_{},quit_{};
    std::uint32_t width_{},height_{};
    std::uint32_t clientWidth_{},clientHeight_{};
    std::string monitorDevice_;
    NativePresentationClock presentationLimit_;
    std::uint64_t lastMouseUse_{};
    bool lastMouseSeen_{};
    bool menuPointerEnabled_{},pointerMoved_{},pointerClick_{},cursorVisible_{},replayInput_{};
    MenuPointer menuPointer_;
    bool menuPointerHeld_{};
    int wheelDelta_{},actualMasterVolume_{-1};
    std::optional<std::int32_t> previewMasterVolume_;
    bool menuTextInput_{};
    std::array<char,64> menuText_{};
    std::size_t menuTextLength_{};
    std::uint64_t presentationTimingEpoch_{};
    const GameTime* presentationClock_{};
    NativeRefreshClock refreshClock_;
    std::function<void()> fullscreenToggle_;
    bool fullscreenKeyConsumed_{},fullscreenTogglePending_{};
    std::optional<std::array<int,6>> appliedDisplayRequest_;
    std::unique_ptr<UnixInputDevice> input_;
    posix::AudioDevice audio_;
    bool racePresentation_{};
    NativePcSettings pcSettings_;
    fs::path pcFile_;
    std::unique_ptr<EcstasyDevice> graphics_;
    bool graphicsIsVulkan_{true};
    [[maybe_unused]] void* glContext_{};
    WorldAudioResult audioPumpResult_{WORLD_AUDIO_OK};
};

void ChooseProfileDirectory(NativeProcessLaunch& launch,const fs::path& executable)
{
    if(launch.profileSpecified)return;
    launch.profileDirectory=ChooseProfile(executable.parent_path());
    if(!launch.configurationSpecified)launch.configuration=launch.profileDirectory/NativeTrackOverrideFilename;
}

void PrintUsage()
{
    std::puts("Usage: NFSHP2 [options]\n"
        "  --data <directory>       extracted game directory (GLOBAL/...)\n"
        "  --zzdata [ZZDATA.BIN]    original archive; ZDIR.BIN must be beside it\n"
        "  --profile <directory>    saves, settings.ini and logs (default: ~/.local/share/NFSHP2;\n"
        "                           portable mode: Saves beside the executable)\n"
        "  --config <file>          track override file\n"
        "  --width <n> --height <n> window size\n"
        "  --fullscreen | --windowed\n"
        "  --vsync | --no-vsync\n"
        "  --renderer auto|vulkan|gl\n"
        "  --filter authored|bilinear|trilinear|anisotropic\n"
        "  --aa off|msaa2|msaa4|msaa8|smaa2|smaa4\n"
        "  --anisotropy 2|4|8|16\n"
        "  --show-fps | --hide-fps\n"
        "  --skip-movies | --play-movies\n"
        "  --debug | --no-debug, --unlock-all | --no-unlock-all\n"
        "  --configure              open the launcher, then exit without starting the game\n"
        "  --no-configurator        start the game without showing the launcher\n"
        "Settings live in settings.ini inside the profile directory.");
}

std::unique_ptr<GameResources> OpenGameData(const NativeProcessLaunch& launch)
{
    const auto loose=[&](const fs::path& root) {
        for(const auto* name:{"GLOBALB.LZC","GLOBALB.BUN"})
            if(fs::is_regular_file(root/"GLOBAL"/name))return true;
        return false;
    };
    const auto mode=launch.archiveData?GameResourceSource::ArchiveData:
        loose(launch.dataSource)?GameResourceSource::LooseDirectory:GameResourceSource::Auto;
    auto files=std::make_unique<GameResources>(launch.dataSource,mode);
    Require(files->TryOpenPhysical("GLOBAL/GLOBALB.LZC") || files->TryOpenPhysical("GLOBAL/GLOBALB.BUN"),
        "The selected source has no NFSHP2 global resources");
    return files;
}

int Run(int argc,char** argv)
{
    std::unique_ptr<SessionLog> session;
    try {
        const auto executable=nativeExecutablePath();
        std::vector<fs::path> arguments;
        for(int index=1;index<argc;++index)arguments.emplace_back(argv[index]);
        auto launch=resolveNativeProcessLaunch(executable,fs::current_path(),arguments);
        if(launch.showHelp) {PrintUsage();return 0;}
        ChooseProfileDirectory(launch,executable);
        session=std::make_unique<SessionLog>(launch.profileDirectory);
        WriteSessionEvent("launch.executable",executable.c_str());
        WriteSessionEvent("launch.saves",launch.profileDirectory.c_str());
        migrateNativeLaunchFiles(launch,executable);
        auto pcFile=launch.profileDirectory/NativeSettingsFilename;
        NativePcSettings settings=loadNativePcSettings(pcFile);
        bool launcherShown=false;
#ifdef HP2_UNIX_LAUNCHER
        if(!launch.skipConfigurator) {
            if(settings.antialiasing==NativeAntialiasing::Fxaa)settings.antialiasing=NativeAntialiasing::Off;
            if(const auto start=RunLauncher(settings,launch,pcFile)) {
                if(!*start)return 0;
                launcherShown=true;
                pcFile=launch.profileDirectory/NativeSettingsFilename;
            }
        }
#endif
        applyNativeProcessOverrides(settings,launch);
        if(settings.antialiasing==NativeAntialiasing::Fxaa)settings.antialiasing=NativeAntialiasing::Off;
        if(launch.configureOnly && !launcherShown) {
            if(!fs::exists(pcFile))saveNativePcSettings(pcFile,settings);
            std::printf("Settings file: %s\n",pcFile.c_str());
            return 0;
        }
        auto files=OpenGameData(launch);
        WriteSessionEvent("launch.resources",launch.dataSource.c_str());
        if(!fs::exists(pcFile))saveNativePcSettings(pcFile,settings);
        applicationConfigureTesting(settings.debugTools,settings.unlockAll);
        applicationShowFrameRate=settings.showFps;
        applicationNativeGameplay=settings.gameplay;
        configureNativeRenderSettings(settings.render);
        UnixApplicationHost host(settings,pcFile);
        ApplicationRuntime application(*files,host,launch.profileDirectory,
            launch.profileSpecified?fs::path{}:executable.parent_path());
        try {
            host.BindPresentationClock(application.Clock());
            application.Initialize(launch.configuration);
            applicationConfigureTesting(settings.debugTools,settings.unlockAll);
            applicationShowFrameRate=settings.showFps;
            applicationLaunchOptions.skipMovies=settings.skipMovies?1:0;
            application.SetDisplayOptions(settings.width,settings.height,settings.fullscreen,settings.vsync);
            host.BindFullscreenToggle([&] {
                const auto display=application.Frontend().nativeDisplay;
                const bool fullscreen=!display.fullscreen;
                auto saved=*host.PcSettings();
                saved.fullscreen=fullscreen;
                std::string error;
                if(host.SavePcSettings(saved,error))
                    application.SetDisplayOptions(display.width,display.height,fullscreen,display.vsync);
                else WriteSessionEvent("display.mode_save_failed",error.c_str());
            });
            while(application.Tick()) {}
            application.Shutdown();
        } catch(...) {
            const auto primary=std::current_exception();
            try {application.Shutdown();}
            catch(const std::exception& error) {WriteSessionEvent("session.failure.cleanup",error.what());}
            catch(...) {WriteSessionEvent("session.failure.cleanup","non-standard exception");}
            std::rethrow_exception(primary);
        }
        WriteSessionEvent("session.end","normal");
        return 0;
    } catch(const std::exception& error) {
        WriteSessionEvent("session.failure.primary",error.what());
        std::fprintf(stderr,"NFSHP2: %s\n",error.what());
        return 1;
    } catch(...) {
        WriteSessionEvent("session.failure.primary","non-standard exception");
        std::fputs("NFSHP2: unknown failure\n",stderr);
        return 1;
    }
}
}
}

int main(int argc,char** argv)
{
    return hp2::Run(argc,argv);
}
