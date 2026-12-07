// SDL2 settings launcher for the Unix host. It edits the same NativePcSettings
// as the Win32 launcher (indep/src/Config.cpp) with a small set of widgets
// drawn through SDL_Renderer and SDL_ttf, so it adds no toolkit dependency.

#include "src/unix/launcher.hpp"

#include "src/unix/profile.hpp"

#include "indep/inc/Ecstasy.hpp"

#include <SDL.h>
#include <SDL_ttf.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace fs=std::filesystem;

namespace hp2 {
namespace {

struct Rgb {Uint8 r,g,b;};
constexpr Rgb kWindow{240,240,240},kPanel{250,250,250},kField{255,255,255},kBorder{122,122,122},
    kText{0,0,0},kMuted{131,131,131},kHot{229,241,251},kAccent{0,120,215},kError{176,0,0};

constexpr int kWidth=800,kHeight=560;
constexpr int kRowHeight=22,kPopupRows=10;

enum class Kind {Label,Check,Radio,Combo,Edit,Button,Path};

enum Id:int {
    Monitor=100,Renderer,Adapter,Resolution,Fullscreen,SkipMovies,
    Filter,Antialiasing,Anisotropy,DrawDistance,MirrorDistance,OriginalGraphics,
    RenderScale,AspectRatio,Scaling,Detail,Reflections,Brightness,Contrast,Gamma,
    Debug,Unlock,RacerNitro,TrafficVehicles,DisableCatchUp,CockpitView,
    RestoreCutTraffic,RandomNfsOpponents,StrongerOpponents,RestoredCarContent,OpenProfile,
    ProfileDefault,ProfilePortable,ProfilePath,
    Status,Save,Defaults,Cancel,Play
};

struct Control {
    Kind kind{};
    int id{},page{-1};
    SDL_Rect box{};
    std::string text;
    bool checked{},enabled{true},editable{},defaultButton{};
    std::vector<std::string> items;
    int selected{-1};
    std::size_t caret{};
};

std::string Number(double value)
{
    std::ostringstream stream;stream.imbue(std::locale::classic());stream.precision(4);stream<<value;return stream.str();
}

std::string DistanceNumber(float value)
{
    std::ostringstream stream;stream.imbue(std::locale::classic());
    stream.precision(std::numeric_limits<float>::max_digits10);stream<<value;return stream.str();
}

std::string AspectLabel(std::pair<int,int> ratio)
{
    if(!ratio.first)return "Automatic";
    return std::to_string(ratio.first)+":"+std::to_string(ratio.second);
}

// Looks for a regular sans font beside the executable and in the usual
// font directories of FreeBSD and Linux.
fs::path FindFont()
{
    static constexpr const char* names[]={"DejaVuSans.ttf","NotoSans-Regular.ttf","LiberationSans-Regular.ttf",
        "FreeSans.ttf","Arimo-Regular.ttf","Ubuntu-R.ttf","Roboto-Regular.ttf"};
    std::vector<fs::path> roots;
    if(const char* font=std::getenv("HP2_FONT");font && *font && fs::is_regular_file(font))return font;
    roots.push_back(fs::path(SDL_GetBasePath()?SDL_GetBasePath():"."));
    roots.emplace_back("/usr/local/share/fonts");
    roots.emplace_back("/usr/share/fonts");
    if(const char* home=std::getenv("HOME");home && *home) {
        roots.push_back(fs::path(home)/".local"/"share"/"fonts");
        roots.push_back(fs::path(home)/".fonts");
    }
    for(const auto* name:names)
        for(const auto& root:roots) {
            std::error_code error;
            if(!fs::is_directory(root,error))continue;
            for(fs::recursive_directory_iterator it(root,fs::directory_options::skip_permission_denied,error),end;
                !error && it!=end;it.increment(error))
                if(it->path().filename()==name)return it->path();
        }
    return {};
}

std::string PercentEncode(const std::string& text)
{
    std::string result;
    for(const unsigned char c:text) {
        if(std::isalnum(c) || c=='/' || c=='-' || c=='_' || c=='.' || c=='~')result.push_back(static_cast<char>(c));
        else {
            static constexpr char digits[]="0123456789ABCDEF";
            result.push_back('%');result.push_back(digits[c>>4]);result.push_back(digits[c&15]);
        }
    }
    return result;
}

class Launcher final {
public:
    Launcher(NativePcSettings& settings,NativeProcessLaunch& launch,fs::path file)
        :settings_(settings),draft_(settings),launch_(launch),file_(std::move(file)),
        executableDirectory_(nativeExecutablePath().parent_path()) {}
    ~Launcher() {Close();}
    Launcher(const Launcher&)=delete;
    Launcher& operator=(const Launcher&)=delete;

    bool Run()
    {
        Open();
        CreateControls();
        Load();
        // Show the window only once it has content, so no blank or
        // half-built window is visible while it is being set up.
        Render();dirty_=false;
        SDL_ShowWindow(window_);
        SDL_RaiseWindow(window_);
        SDL_StartTextInput();
        while(!done_) {
            if(dirty_) {Render();dirty_=false;}
            SDL_Event event;
            if(!SDL_WaitEventTimeout(&event,500)) {
                if(Editing()) {caretOn_=!caretOn_;dirty_=true;}
                continue;
            }
            do Handle(event); while(!done_ && SDL_PollEvent(&event));
        }
        return startGame_;
    }

private:
    // ----- window and fonts -----
    void Open()
    {
        if(!SDL_WasInit(SDL_INIT_VIDEO)) {
            if(SDL_InitSubSystem(SDL_INIT_VIDEO)!=0)throw std::runtime_error(SDL_GetError());
            ownsVideo_=true;
        }
        const auto fontPath=FindFont();
        if(fontPath.empty())throw std::runtime_error("no usable font found (install DejaVu or Noto Sans, or set HP2_FONT)");
        if(TTF_Init()!=0)throw std::runtime_error(TTF_GetError());
        ttf_=true;

        EnumerateMonitors();
        int display=0;
        for(std::size_t i=0;i<monitorKeys_.size();++i)
            if(!monitorKeys_[i].empty() && monitorKeys_[i]==draft_.monitorDevice)display=static_cast<int>(i)-1;
        display=std::max(display,0);

        double zoom=1.0;
        SDL_Rect usable{};
        if(SDL_GetDisplayUsableBounds(display,&usable)==0 && usable.w>0 && usable.h>0)
            zoom=std::min(1.0,std::min((usable.w-24.0)/kWidth,(usable.h-48.0)/kHeight));
        zoom=std::max(zoom,0.5);
        window_=SDL_CreateWindow("NFSHP2 - Launcher",SDL_WINDOWPOS_CENTERED_DISPLAY(display),
            SDL_WINDOWPOS_CENTERED_DISPLAY(display),static_cast<int>(kWidth*zoom),static_cast<int>(kHeight*zoom),
            SDL_WINDOW_HIDDEN|SDL_WINDOW_ALLOW_HIGHDPI);
        if(!window_)throw std::runtime_error(SDL_GetError());
        renderer_=SDL_CreateRenderer(window_,-1,SDL_RENDERER_SOFTWARE);
        if(!renderer_)throw std::runtime_error(SDL_GetError());
        int outputWidth=0,outputHeight=0,windowWidth=0,windowHeight=0;
        SDL_GetRendererOutputSize(renderer_,&outputWidth,&outputHeight);
        SDL_GetWindowSize(window_,&windowWidth,&windowHeight);
        pixelScale_=std::max(0.5,static_cast<double>(outputWidth)/kWidth);
        toLogical_=windowWidth>0?static_cast<double>(outputWidth)/windowWidth/pixelScale_:1.0;
        SDL_RenderSetScale(renderer_,static_cast<float>(pixelScale_),static_cast<float>(pixelScale_));
        font_=TTF_OpenFont(fontPath.c_str(),std::max(8,static_cast<int>(std::lround(15*pixelScale_))));
        headingFont_=TTF_OpenFont(fontPath.c_str(),std::max(10,static_cast<int>(std::lround(24*pixelScale_))));
        if(!font_ || !headingFont_)throw std::runtime_error(TTF_GetError());
        TTF_SetFontStyle(headingFont_,TTF_STYLE_BOLD);
    }
    void Close()
    {
        for(auto& entry:textures_)SDL_DestroyTexture(entry.second.texture);
        textures_.clear();
        if(font_)TTF_CloseFont(font_);
        if(headingFont_)TTF_CloseFont(headingFont_);
        font_=headingFont_=nullptr;
        if(renderer_)SDL_DestroyRenderer(renderer_);
        if(window_)SDL_DestroyWindow(window_);
        renderer_=nullptr;window_=nullptr;
        if(ttf_)TTF_Quit();
        ttf_=false;
        if(ownsVideo_)SDL_QuitSubSystem(SDL_INIT_VIDEO);
        ownsVideo_=false;
    }

    // ----- text -----
    struct Cached {SDL_Texture* texture{};int width{},height{};};
    const Cached& Text(const std::string& text,Rgb color,bool heading)
    {
        const auto key=std::string(heading?"H":"N")+char(color.r)+char(color.g)+char(color.b)+text;
        auto found=textures_.find(key);
        if(found!=textures_.end())return found->second;
        Cached entry;
        if(!text.empty()) {
            SDL_Surface* surface=TTF_RenderUTF8_Blended(heading?headingFont_:font_,text.c_str(),SDL_Color{color.r,color.g,color.b,255});
            if(surface) {
                entry.texture=SDL_CreateTextureFromSurface(renderer_,surface);
                entry.width=surface->w;entry.height=surface->h;
                SDL_FreeSurface(surface);
            }
        }
        return textures_.emplace(key,entry).first->second;
    }
    int TextWidth(const std::string& text,bool heading=false)
    {
        return static_cast<int>(std::lround(Text(text,kText,heading).width/pixelScale_));
    }
    // Draws text vertically centred in [y,y+height); `limit` clips the width.
    void DrawText(const std::string& text,int x,int y,int height,Rgb color,int limit=0,bool heading=false)
    {
        const auto& entry=Text(text,color,heading);
        if(!entry.texture)return;
        const int width=static_cast<int>(std::lround(entry.width/pixelScale_));
        const int drawn=std::min(width,limit>0?limit:width);
        const int tall=static_cast<int>(std::lround(entry.height/pixelScale_));
        SDL_Rect source{0,0,static_cast<int>(std::lround(drawn*pixelScale_)),entry.height};
        SDL_Rect target{x,y+(height-tall)/2,drawn,tall};
        SDL_RenderCopy(renderer_,entry.texture,&source,&target);
    }
    std::string Ellipsize(const std::string& text,int limit)
    {
        if(TextWidth(text)<=limit)return text;
        std::string result=text;
        while(result.size()>1) {
            result.pop_back();
            while(!result.empty() && (static_cast<unsigned char>(result.back())&0xC0)==0x80)result.pop_back();
            if(TextWidth(result+"...")<=limit)break;
        }
        return result+"...";
    }

    // ----- controls -----
    Control& Add(Kind kind,int id,int page,int x,int y,int width,int height,std::string text="")
    {
        Control control;
        control.kind=kind;control.id=id;control.page=page;control.box={x,y,width,height};control.text=std::move(text);
        controls_.push_back(std::move(control));
        return controls_.back();
    }
    Control& C(int id)
    {
        for(auto& control:controls_)if(control.id==id)return control;
        throw std::logic_error("Unknown launcher control");
    }
    void Label(int page,int x,int y,int width,const std::string& text) {Add(Kind::Label,0,page,x,y,width,25,text);}
    void Combo(int page,int id,int x,int y,int width,std::vector<std::string> items,bool editable=false)
    {
        auto& control=Add(Kind::Combo,id,page,x,y,width,25);
        control.items=std::move(items);control.editable=editable;
    }
    void Check(int page,int id,int x,int y,int width,const std::string& text) {Add(Kind::Check,id,page,x,y,width,24,text);}
    void Field(int page,int id,int x,int y,int width) {Add(Kind::Edit,id,page,x,y,width,25);}
    void Radio(int page,int id,int x,int y,int width,const std::string& text) {Add(Kind::Radio,id,page,x,y,width,24,text);}
    void PushButton(int page,int id,int x,int y,int width,const std::string& text)
    {
        Add(Kind::Button,id,page,x,y,width,28,text);
    }

    void CreateControls()
    {
        const bool vulkan=VulkanCompiled(),opengl=OpenGLCompiled();
        // Display
        int y=123;
        Label(0,40,y,180,"Monitor");Combo(0,Monitor,230,y,518,{});y+=40;
        if(vulkan) {Label(0,40,y,180,"Video adapter");Combo(0,Adapter,230,y,518,{});y+=40;}
        Label(0,40,y,180,"Resolution");Combo(0,Resolution,230,y,518,{});y+=40;
        if(vulkan || opengl) {
            Label(0,40,y,180,"Renderer");
            rendererKeys_.clear();
            std::vector<std::string> names;
            if(vulkan && opengl) {rendererKeys_.push_back("auto");names.push_back("Automatic (Vulkan, then OpenGL)");}
            if(vulkan) {rendererKeys_.push_back("vulkan");names.push_back("Vulkan");}
            if(opengl) {rendererKeys_.push_back("gl");names.push_back("OpenGL");}
            Combo(0,Renderer,230,y,518,names);y+=44;
        }
        Check(0,Fullscreen,230,y,248,"Fullscreen");Check(0,SkipMovies,500,y,248,"Skip intro movies");
        // Graphics
        Label(1,38,118,174,"Render Scale");
        Combo(1,RenderScale,220,118,158,{"Native","1x","2x","3x","4x","5x","6x","7x","8x"});
        Label(1,405,118,164,"Race Aspect Ratio");Combo(1,AspectRatio,576,118,172,{},true);
        Label(1,38,159,174,"Scaling");Combo(1,Scaling,220,159,158,{"Smooth","Sharp"});
        Label(1,405,159,164,"Antialiasing");
        Combo(1,Antialiasing,576,159,172,{"Off","MSAA 2x","MSAA 4x","MSAA 8x","SMAA 2x","SMAA 4x"});
        Label(1,38,200,174,"Texture Filtering");
        Combo(1,Filter,220,200,158,{"Original","Bilinear","Trilinear","Anisotropic"});
        Label(1,405,200,164,"Anisotropic Filtering");Combo(1,Anisotropy,576,200,172,{"2x","4x","8x","16x"});
        Label(1,38,241,174,"Draw Distance (x)");Field(1,DrawDistance,220,241,158);
        Label(1,405,241,164,"Mirror Distance (x)");Field(1,MirrorDistance,576,241,172);
        Label(1,38,282,174,"Level of Detail");Combo(1,Detail,220,282,158,{"Original","Maximum"});
        Label(1,405,282,164,"Reflections");Combo(1,Reflections,576,282,172,{"Original","Advanced","High"});
        Label(1,38,323,174,"Brightness");Field(1,Brightness,220,323,158);
        Label(1,405,323,164,"Contrast (%)");Field(1,Contrast,576,323,172);
        Label(1,38,364,174,"Gamma");Field(1,Gamma,220,364,158);
        PushButton(1,OriginalGraphics,505,433,243,"Original graphics preset");
        // Advanced
        Check(2,Debug,40,123,342,"Enable debug menu and debug cameras");
        Check(2,Unlock,400,123,348,"Unlock obtainable cars, tracks and events");
        Check(2,RacerNitro,40,163,342,"Enable player nitro in ordinary races");
        Check(2,RandomNfsOpponents,400,163,348,"Include NFS Edition in random rivals");
        Check(2,TrafficVehicles,40,203,342,"Allow driving traffic vehicles");
        Check(2,RestoreCutTraffic,400,203,348,"Restore unused traffic vehicles");
        Check(2,DisableCatchUp,40,243,342,"Disable Catch Up in all race modes");
        Check(2,CockpitView,400,243,348,"Cockpit view for supported cars");
        Check(2,StrongerOpponents,40,283,342,"More challenging opponents");
        Check(2,RestoredCarContent,400,283,348,"Restored cars and paints (player / AI)");
        Label(2,40,316,565,"Saves and settings");
        Radio(2,ProfileDefault,40,342,342,"Default (user data directory)");
        Radio(2,ProfilePortable,400,342,348,"Portable (beside the game)");
        Add(Kind::Path,ProfilePath,2,40,382,560,24,launch_.profileDirectory.string());
        PushButton(2,OpenProfile,616,377,132,"Open folder");
        // Footer
        Add(Kind::Label,Status,-1,24,489,748,30);
        PushButton(-1,Defaults,22,522,139,"Defaults");
        PushButton(-1,Save,432,522,108,"Save");
        PushButton(-1,Cancel,550,522,100,"Cancel");
        PushButton(-1,Play,660,522,118,launch_.configureOnly?"Done":"Play");
        C(Play).defaultButton=true;
    }

    static bool VulkanCompiled()
    {
#ifdef HP2_ENABLE_VULKAN
        return true;
#else
        return false;
#endif
    }
    static bool OpenGLCompiled()
    {
#ifdef HP2_ENABLE_OPENGL
        return true;
#else
        return false;
#endif
    }

    // ----- data -----
    void EnumerateMonitors()
    {
        monitorKeys_.assign(1,{});
        monitorNames_.assign(1,"Primary monitor (automatic)");
        const int count=std::max(0,SDL_GetNumVideoDisplays());
        for(int index=0;index<count;++index) {
            const char* name=SDL_GetDisplayName(index);
            monitorKeys_.push_back(name?name:"");
            std::string label=name?name:"Display "+std::to_string(index+1);
            const auto same=std::count_if(monitorKeys_.begin()+1,monitorKeys_.end(),[&](const auto& key){return key==monitorKeys_.back();});
            if(same>1)label+=" ("+std::to_string(same)+")";
            monitorNames_.push_back(label);
        }
        if(!draft_.monitorDevice.empty() &&
            std::find(monitorKeys_.begin(),monitorKeys_.end(),draft_.monitorDevice)==monitorKeys_.end()) {
            monitorKeys_.push_back(draft_.monitorDevice);
            monitorNames_.push_back("Unavailable saved monitor - "+draft_.monitorDevice);
        }
    }
    int MonitorIndex() const
    {
        const auto& selected=monitorKeys_[static_cast<std::size_t>(std::max(0,controlsConst(Monitor).selected))];
        const int count=SDL_GetNumVideoDisplays();
        for(int index=0;index<count;++index) {
            const char* name=SDL_GetDisplayName(index);
            if(!selected.empty() && name && selected==name)return index;
        }
        return 0;
    }
    const Control& controlsConst(int id) const
    {
        for(const auto& control:controls_)if(control.id==id)return control;
        throw std::logic_error("Unknown launcher control");
    }
    void RefreshMonitors()
    {
        auto& combo=C(Monitor);
        combo.items=monitorNames_;
        const auto found=std::find(monitorKeys_.begin(),monitorKeys_.end(),draft_.monitorDevice);
        combo.selected=found==monitorKeys_.end()?0:static_cast<int>(found-monitorKeys_.begin());
        RefreshResolutions(true);
    }
    void RefreshResolutions(bool initial)
    {
        std::pair<int,int> preferred{draft_.width,draft_.height};
        const int display=MonitorIndex();
        SDL_DisplayMode desktop{};
        const bool haveDesktop=SDL_GetDesktopDisplayMode(display,&desktop)==0;
        if(initial) {
            if(draft_.fullscreen) {
                preferred=draft_.fullscreenSize;
                if(!preferred.first && haveDesktop)preferred={desktop.w,desktop.h};
            }
        } else {
            auto& current=C(Resolution);
            if(current.selected>=0 && static_cast<std::size_t>(current.selected)<resolutionModes_.size())
                preferred=resolutionModes_[static_cast<std::size_t>(current.selected)];
        }
        resolutionModes_.clear();
        const int modes=std::max(0,SDL_GetNumDisplayModes(display));
        for(int index=0;index<modes;++index) {
            SDL_DisplayMode mode{};
            if(SDL_GetDisplayMode(display,index,&mode)!=0 || mode.w<320 || mode.h<240)continue;
            const std::pair<int,int> size{mode.w,mode.h};
            if(std::find(resolutionModes_.begin(),resolutionModes_.end(),size)==resolutionModes_.end())
                resolutionModes_.push_back(size);
        }
        if(resolutionModes_.empty() && haveDesktop)resolutionModes_.emplace_back(std::max(320,desktop.w),std::max(240,desktop.h));
        if(resolutionModes_.empty())resolutionModes_.emplace_back(1280,720);
        std::sort(resolutionModes_.begin(),resolutionModes_.end(),[](const auto& a,const auto& b) {
            return std::tuple(a.first*a.second,a.first)<std::tuple(b.first*b.second,b.first);
        });
        auto& combo=C(Resolution);
        combo.items.clear();
        for(const auto& [width,height]:resolutionModes_)combo.items.push_back(std::to_string(width)+" x "+std::to_string(height));
        const auto current=std::find(resolutionModes_.begin(),resolutionModes_.end(),preferred);
        combo.selected=static_cast<int>((current==resolutionModes_.end()?resolutionModes_.end()-1:current)-resolutionModes_.begin());
        auto& aspect=C(AspectRatio);
        aspect.items.clear();
        for(const auto& ratio:nativeAspectChoices(resolutionModes_))aspect.items.push_back(AspectLabel(ratio));
    }
    void RefreshAdapters()
    {
#ifdef HP2_ENABLE_VULKAN
        auto& combo=C(Adapter);
        combo.items.assign(1,"Automatic (prefer discrete graphics)");
        adapterKeys_.assign(1,{});
        int chosen=draft_.videoAdapter.empty()?0:-1;
        std::vector<EcstasyVulkanAdapter> adapters;
        try {adapters=ecstasyVulkanAdapters();}
        catch(const std::exception& error) {SetStatus(std::string("Vulkan adapter discovery failed. ")+error.what(),true);}
        for(const auto& adapter:adapters) {
            auto label=adapter.name;
            if(std::count_if(adapters.begin(),adapters.end(),[&](const auto& item){return item.name==adapter.name;})>1)
                label+=" ("+adapter.id.substr(0,8)+")";
            combo.items.push_back(label);adapterKeys_.push_back(adapter.id);
            if(adapter.id==draft_.videoAdapter)chosen=static_cast<int>(adapterKeys_.size())-1;
        }
        if(chosen<0) {
            combo.items.push_back("Unavailable saved adapter");adapterKeys_.push_back(draft_.videoAdapter);
            chosen=static_cast<int>(adapterKeys_.size())-1;
        }
        combo.selected=chosen;
#endif
    }
    void SetCheck(int id,bool value) {C(id).checked=value;}
    void Select(int id,int value) {C(id).selected=value;}
    void SetField(int id,const std::string& value) {auto& control=C(id);control.text=value;control.caret=value.size();}
    void LoadGraphics()
    {
        Select(Filter,static_cast<int>(draft_.textureFilter));
        const auto aa=static_cast<int>(draft_.antialiasing);Select(Antialiasing,aa<2?0:aa-1);
        Select(Anisotropy,draft_.anisotropy==2?0:draft_.anisotropy==4?1:draft_.anisotropy==8?2:3);
        Select(RenderScale,draft_.renderScale);SetField(AspectRatio,AspectLabel(draft_.raceAspect));
        Select(Scaling,draft_.sharpScaling?1:0);
        Select(Detail,draft_.render.maximumDetail?1:0);Select(Reflections,draft_.render.reflections);
        SetField(Brightness,std::to_string(draft_.render.brightness));SetField(Contrast,std::to_string(draft_.render.contrast));
        SetField(Gamma,Number(draft_.render.gamma/100.0));
        SetField(DrawDistance,DistanceNumber(draft_.render.drawDistanceScale));
        SetField(MirrorDistance,DistanceNumber(draft_.render.mirrorDistanceScale));
        UpdateEnabled();
    }
    void Load()
    {
        RefreshMonitors();
        if(VulkanCompiled())RefreshAdapters();
        if(OpenGLCompiled() || VulkanCompiled()) {
            auto found=std::find(rendererKeys_.begin(),rendererKeys_.end(),draft_.renderer);
            Select(Renderer,found==rendererKeys_.end()?0:static_cast<int>(found-rendererKeys_.begin()));
        }
        SetCheck(Fullscreen,draft_.fullscreen);SetCheck(SkipMovies,draft_.skipMovies);
        LoadGraphics();
        SetCheck(Debug,draft_.debugTools);SetCheck(Unlock,draft_.unlockAll);
        SetCheck(RacerNitro,draft_.gameplay.racerNitro);SetCheck(TrafficVehicles,draft_.gameplay.trafficVehicles);
        SetCheck(StrongerOpponents,draft_.gameplay.strongerOpponents);
        SetCheck(RestoredCarContent,draft_.gameplay.restoredCarContent);
        SetCheck(DisableCatchUp,draft_.gameplay.disableCatchUp);SetCheck(CockpitView,draft_.gameplay.cockpitView);
        SetCheck(RestoreCutTraffic,draft_.gameplay.restoreCutTraffic);
        SetCheck(RandomNfsOpponents,draft_.gameplay.randomNfsEditionOpponents);
        std::error_code error;
        portable_=fs::weakly_canonical(launch_.profileDirectory,error)==
            fs::weakly_canonical(executableDirectory_/"Saves",error);
        SetCheck(ProfileDefault,!portable_);SetCheck(ProfilePortable,portable_);
        C(ProfileDefault).enabled=C(ProfilePortable).enabled=!launch_.profileSpecified;
        UpdateEnabled();
    }
    void UpdateEnabled()
    {
        C(Anisotropy).enabled=C(Filter).selected==static_cast<int>(NativeTextureFilter::Anisotropic);
        if(VulkanCompiled()) {
            const auto& keys=rendererKeys_;
            const bool glOnly=!keys.empty() && keys[static_cast<std::size_t>(std::max(0,C(Renderer).selected))]=="gl";
            C(Adapter).enabled=!glOnly;
        }
    }
    double Numeric(int id,const char* name,double minimum,double maximum)
    {
        auto value=C(id).text;std::replace(value.begin(),value.end(),',','.');
        std::istringstream stream(value);stream.imbue(std::locale::classic());double number{};char extra{};
        if(!(stream>>number) || stream>>extra || !std::isfinite(number) || number<minimum || number>maximum)
            throw std::invalid_argument(std::string(name)+" must be between "+Number(minimum)+" and "+Number(maximum));
        return number;
    }
    int WholeNumber(int id,const char* name,int minimum,int maximum)
    {
        const auto number=Numeric(id,name,minimum,maximum);
        if(std::floor(number)!=number)throw std::invalid_argument(std::string(name)+" must be a whole number");
        return static_cast<int>(number);
    }
    NativePcSettings ReadControls()
    {
        auto result=draft_;
        const auto resolution=C(Resolution).selected;
        if(resolution<0 || static_cast<std::size_t>(resolution)>=resolutionModes_.size())throw std::invalid_argument("Select a resolution");
        std::tie(result.width,result.height)=resolutionModes_[static_cast<std::size_t>(resolution)];
        result.fullscreenSize=resolutionModes_[static_cast<std::size_t>(resolution)];
        const auto monitor=C(Monitor).selected;
        if(monitor<0 || static_cast<std::size_t>(monitor)>=monitorKeys_.size())throw std::invalid_argument("Select a monitor");
        result.monitorDevice=monitorKeys_[static_cast<std::size_t>(monitor)];
        if(VulkanCompiled()) {
            const auto adapter=C(Adapter).selected;
            if(adapter<0 || static_cast<std::size_t>(adapter)>=adapterKeys_.size())throw std::invalid_argument("Select a video adapter");
            result.videoAdapter=adapterKeys_[static_cast<std::size_t>(adapter)];
        }
        if(!rendererKeys_.empty()) {
            const auto renderer=C(Renderer).selected;
            if(renderer<0 || static_cast<std::size_t>(renderer)>=rendererKeys_.size())throw std::invalid_argument("Select a renderer");
            result.renderer=rendererKeys_[static_cast<std::size_t>(renderer)];
        }
        result.fullscreen=C(Fullscreen).checked;result.skipMovies=C(SkipMovies).checked;
        const auto filter=C(Filter).selected,aa=C(Antialiasing).selected,af=C(Anisotropy).selected;
        if(filter<0 || filter>3 || aa<0 || aa>5 || af<0 || af>3)
            throw std::invalid_argument("Select supported graphics options");
        result.textureFilter=static_cast<NativeTextureFilter>(filter);
        result.antialiasing=static_cast<NativeAntialiasing>(aa==0?0:aa+1);
        result.anisotropy=2<<af;
        result.render.drawDistanceScale=static_cast<float>(Numeric(DrawDistance,"World draw distance",1,4));
        result.render.mirrorDistanceScale=static_cast<float>(Numeric(MirrorDistance,"Rear mirror distance",0.5,4));
        result.renderScale=C(RenderScale).selected;result.raceAspect={};
        if(C(AspectRatio).text!="Automatic") {
            std::istringstream aspect(C(AspectRatio).text);char colon{},extra{};
            if(!(aspect>>result.raceAspect.first>>colon>>result.raceAspect.second) || colon!=':' || aspect>>extra ||
                result.raceAspect.first<=0 || result.raceAspect.second<=0)
                throw std::invalid_argument("Enter an aspect ratio such as 21:9, or select Automatic");
        }
        result.sharpScaling=C(Scaling).selected==1;result.render.maximumDetail=C(Detail).selected==1;
        result.render.reflections=C(Reflections).selected;
        result.render.brightness=WholeNumber(Brightness,"Brightness",-50,50);
        result.render.contrast=WholeNumber(Contrast,"Contrast",50,150);
        result.render.gamma=static_cast<int>(std::lround(Numeric(Gamma,"Gamma",0.5,2.0)*100.0));
        result.debugTools=C(Debug).checked;result.unlockAll=C(Unlock).checked;
        result.gameplay.racerNitro=C(RacerNitro).checked;result.gameplay.trafficVehicles=C(TrafficVehicles).checked;
        result.gameplay.strongerOpponents=C(StrongerOpponents).checked;
        result.gameplay.restoredCarContent=C(RestoredCarContent).checked;
        result.gameplay.disableCatchUp=C(DisableCatchUp).checked;result.gameplay.cockpitView=C(CockpitView).checked;
        result.gameplay.restoreCutTraffic=C(RestoreCutTraffic).checked;
        result.gameplay.randomNfsEditionOpponents=C(RandomNfsOpponents).checked;
        validateNativePcSettings(result);
        return result;
    }
    void SetStatus(const std::string& text,bool error=false)
    {
        auto& status=C(Status);status.text=text;status.checked=error;dirty_=true;
    }

    // ----- actions -----
    void Activate(Control& control)
    {
        try {
            switch(control.id) {
            case Cancel:done_=true;break;
            case Defaults: {
                NativePcSettings defaults;
                defaults.masterVolume=draft_.masterVolume;defaults.frameLimit=draft_.frameLimit;
                defaults.vsync=draft_.vsync;defaults.showFps=draft_.showFps;defaults.input=draft_.input;
                draft_=std::move(defaults);
                Load();SetStatus("Defaults selected. Press Save or Play to save them.");
                break;
            }
            case OriginalGraphics:
                draft_.textureFilter=NativeTextureFilter::Authored;draft_.antialiasing=NativeAntialiasing::Off;
                draft_.anisotropy=16;draft_.render=NativeRenderSettings{};
                draft_.renderScale=0;draft_.raceAspect={};draft_.sharpScaling=false;
                LoadGraphics();
                SetStatus("Original graphics preset selected. Press Save or Play to keep it.");
                break;
            case OpenProfile: {
                // The folder selected by the radios, which may not be saved yet.
                const fs::path folder=C(ProfilePath).text;
                fs::create_directories(folder);
                const auto url="file://"+PercentEncode(fs::absolute(folder).string());
                if(SDL_OpenURL(url.c_str())!=0)throw std::runtime_error("Could not open the profile folder");
                break;
            }
            case Save:
            case Play: {
                const auto chosen=ReadControls();
                const bool wantPortable=C(ProfilePortable).checked;
                if(!launch_.profileSpecified && wantPortable!=portable_) {
                    const auto target=SelectProfile(executableDirectory_,wantPortable,launch_.profileDirectory);
                    launch_.profileDirectory=target;
                    if(!launch_.configurationSpecified)launch_.configuration=target/NativeTrackOverrideFilename;
                    file_=target/NativeSettingsFilename;portable_=wantPortable;
                    C(ProfilePath).text=target.string();
                }
                saveNativePcSettings(file_,chosen);settings_=chosen;draft_=chosen;
                SetStatus("Settings saved.");
                if(control.id==Play) {startGame_=!launch_.configureOnly;done_=true;}
                break;
            }
            default:break;
            }
        } catch(const std::exception& error) {
            SetStatus(error.what(),true);
        }
        dirty_=true;
    }
    // The two profile locations are mutually exclusive.
    void Choose(Control& control)
    {
        if(!control.enabled)return;
        const bool portable=control.id==ProfilePortable;
        C(ProfileDefault).checked=!portable;C(ProfilePortable).checked=portable;
        focus_=static_cast<int>(&control-controls_.data());
        const auto target=portable?executableDirectory_/"Saves":UserDataDirectory();
        C(ProfilePath).text=target.empty()?std::string("(unavailable)"):target.string();
        dirty_=true;
    }
    void Changed(int id)
    {
        if(id==Monitor)RefreshResolutions(false);
        if(id==Filter || id==Renderer)UpdateEnabled();
        dirty_=true;
    }

    // ----- layout and input -----
    bool Visible(const Control& control) const {return control.page<0 || control.page==page_;}
    static bool Inside(const SDL_Rect& box,int x,int y) {return x>=box.x && y>=box.y && x<box.x+box.w && y<box.y+box.h;}
    bool Focusable(const Control& control) const
    {
        return Visible(control) && control.enabled && control.kind!=Kind::Label && control.kind!=Kind::Path;
    }
    bool Editing() const
    {
        return focus_>=0 && !popup_ && (controls_[static_cast<std::size_t>(focus_)].kind==Kind::Edit ||
            (controls_[static_cast<std::size_t>(focus_)].kind==Kind::Combo && controls_[static_cast<std::size_t>(focus_)].editable));
    }
    void MoveFocus(int step)
    {
        const int count=static_cast<int>(controls_.size());
        int index=focus_;
        for(int tried=0;tried<count;++tried) {
            index=((index<0?(step>0?-1:0):index)+step+count)%count;
            if(Focusable(controls_[static_cast<std::size_t>(index)])) {focus_=index;break;}
        }
        popup_=false;caretOn_=true;dirty_=true;
    }
    void SetPage(int page)
    {
        if(page<0 || page>2 || page==page_)return;
        page_=page;popup_=false;
        if(focus_>=0 && !Focusable(controls_[static_cast<std::size_t>(focus_)]))focus_=-1;
        SetStatus("");
    }
    SDL_Rect PopupBox(const Control& control) const
    {
        const int rows=std::min<int>(kPopupRows,static_cast<int>(control.items.size()));
        SDL_Rect box{control.box.x,control.box.y+control.box.h,control.box.w,rows*kRowHeight+2};
        if(box.y+box.h>kHeight-4)box.y=control.box.y-box.h;
        return box;
    }
    void OpenPopup(int index)
    {
        auto& control=controls_[static_cast<std::size_t>(index)];
        if(control.items.empty())return;
        focus_=index;popup_=true;
        hover_=std::max(0,control.selected);
        scroll_=std::clamp(hover_-kPopupRows/2,0,std::max(0,static_cast<int>(control.items.size())-kPopupRows));
        dirty_=true;
    }
    void ChooseItem(int index)
    {
        auto& control=controls_[static_cast<std::size_t>(focus_)];
        if(index>=0 && static_cast<std::size_t>(index)<control.items.size()) {
            control.selected=index;
            if(control.editable) {control.text=control.items[static_cast<std::size_t>(index)];control.caret=control.text.size();}
            Changed(control.id);
        }
        popup_=false;dirty_=true;
    }
    void Handle(const SDL_Event& event)
    {
        switch(event.type) {
        case SDL_QUIT:done_=true;break;
        case SDL_WINDOWEVENT:
            if(event.window.event==SDL_WINDOWEVENT_CLOSE)done_=true;
            else dirty_=true;
            break;
        case SDL_MOUSEMOTION:{
            const int x=static_cast<int>(event.motion.x*toLogical_),y=static_cast<int>(event.motion.y*toLogical_);
            if(popup_) {
                const auto box=PopupBox(controls_[static_cast<std::size_t>(focus_)]);
                if(Inside(box,x,y)) {hover_=scroll_+(y-box.y-1)/kRowHeight;dirty_=true;}
            }
            const int previous=hot_;hot_=-1;
            for(std::size_t i=0;i<controls_.size();++i)
                if(Focusable(controls_[i]) && Inside(controls_[i].box,x,y))hot_=static_cast<int>(i);
            if(previous!=hot_)dirty_=true;
            break;
        }
        case SDL_MOUSEWHEEL:
            if(popup_) {
                const auto& control=controls_[static_cast<std::size_t>(focus_)];
                scroll_=std::clamp(scroll_-event.wheel.y,0,std::max(0,static_cast<int>(control.items.size())-kPopupRows));
                dirty_=true;
            }
            break;
        case SDL_MOUSEBUTTONDOWN:
            if(event.button.button==SDL_BUTTON_LEFT)Click(static_cast<int>(event.button.x*toLogical_),
                static_cast<int>(event.button.y*toLogical_));
            break;
        case SDL_TEXTINPUT:
            if(Editing()) {
                auto& control=controls_[static_cast<std::size_t>(focus_)];
                if(control.text.size()+strlen(event.text.text)<=64) {
                    control.text.insert(control.caret,event.text.text);control.caret+=strlen(event.text.text);
                    caretOn_=true;dirty_=true;
                }
            }
            break;
        case SDL_KEYDOWN:Key(event.key.keysym);break;
        default:break;
        }
    }
    void Click(int x,int y)
    {
        if(popup_) {
            const auto box=PopupBox(controls_[static_cast<std::size_t>(focus_)]);
            if(Inside(box,x,y))ChooseItem(scroll_+(y-box.y-1)/kRowHeight);
            else popup_=false;
            dirty_=true;
            return;
        }
        for(int i=0;i<3;++i)
            if(Inside(TabBox(i),x,y)) {SetPage(i);return;}
        for(std::size_t i=0;i<controls_.size();++i) {
            auto& control=controls_[i];
            if(!Focusable(control) || !Inside(control.box,x,y))continue;
            focus_=static_cast<int>(i);caretOn_=true;dirty_=true;
            switch(control.kind) {
            case Kind::Check:control.checked=!control.checked;break;
            case Kind::Radio:Choose(control);break;
            case Kind::Button:Activate(control);break;
            case Kind::Combo:
                if(!control.editable || x>=control.box.x+control.box.w-22)OpenPopup(static_cast<int>(i));
                else control.caret=control.text.size();
                break;
            case Kind::Edit:control.caret=control.text.size();break;
            default:break;
            }
            return;
        }
        focus_=-1;dirty_=true;
    }
    void Key(const SDL_Keysym& key)
    {
        const bool shift=(key.mod&KMOD_SHIFT)!=0,control=(key.mod&KMOD_CTRL)!=0;
        dirty_=true;caretOn_=true;
        if(key.sym==SDLK_ESCAPE) {
            if(popup_)popup_=false;
            else done_=true;
            return;
        }
        if(control && (key.sym==SDLK_PAGEDOWN || key.sym==SDLK_TAB) && !shift) {SetPage((page_+1)%3);return;}
        if(control && (key.sym==SDLK_PAGEUP || (key.sym==SDLK_TAB && shift))) {SetPage((page_+2)%3);return;}
        if(key.sym==SDLK_TAB) {MoveFocus(shift?-1:1);return;}
        if(popup_) {
            const auto& combo=controls_[static_cast<std::size_t>(focus_)];
            const int last=static_cast<int>(combo.items.size())-1;
            if(key.sym==SDLK_DOWN)hover_=std::min(last,hover_+1);
            else if(key.sym==SDLK_UP)hover_=std::max(0,hover_-1);
            else if(key.sym==SDLK_HOME)hover_=0;
            else if(key.sym==SDLK_END)hover_=last;
            else if(key.sym==SDLK_RETURN || key.sym==SDLK_KP_ENTER || key.sym==SDLK_SPACE) {ChooseItem(hover_);return;}
            if(hover_<scroll_)scroll_=hover_;
            if(hover_>=scroll_+kPopupRows)scroll_=hover_-kPopupRows+1;
            return;
        }
        Control* focused=focus_>=0?&controls_[static_cast<std::size_t>(focus_)]:nullptr;
        if(focused && (focused->kind==Kind::Edit || (focused->kind==Kind::Combo && focused->editable))) {
            auto& text=focused->text;auto& caret=focused->caret;
            const auto previousBoundary=[&](std::size_t from) {
                while(from>0) {--from;if((static_cast<unsigned char>(text[from])&0xC0)!=0x80)break;}
                return from;
            };
            const auto nextBoundary=[&](std::size_t from) {
                while(from<text.size()) {++from;if(from>=text.size() || (static_cast<unsigned char>(text[from])&0xC0)!=0x80)break;}
                return from;
            };
            if(key.sym==SDLK_BACKSPACE && caret>0) {const auto start=previousBoundary(caret);text.erase(start,caret-start);caret=start;return;}
            if(key.sym==SDLK_DELETE && caret<text.size()) {text.erase(caret,nextBoundary(caret)-caret);return;}
            if(key.sym==SDLK_LEFT) {caret=previousBoundary(caret);return;}
            if(key.sym==SDLK_RIGHT) {caret=nextBoundary(caret);return;}
            if(key.sym==SDLK_HOME) {caret=0;return;}
            if(key.sym==SDLK_END) {caret=text.size();return;}
            if(control && key.sym==SDLK_v) {
                if(char* clip=SDL_GetClipboardText()) {
                    std::string pasted(clip);SDL_free(clip);
                    pasted.erase(std::remove_if(pasted.begin(),pasted.end(),[](char c){return c=='\n' || c=='\r';}),pasted.end());
                    if(text.size()+pasted.size()<=64) {text.insert(caret,pasted);caret+=pasted.size();}
                }
                return;
            }
            if(focused->kind==Kind::Combo && key.sym==SDLK_DOWN && (key.mod&KMOD_ALT)) {OpenPopup(focus_);return;}
            // Enter confirms the field; it must not start the game.
            if(key.sym==SDLK_RETURN || key.sym==SDLK_KP_ENTER)return;
        } else if(focused && focused->kind==Kind::Combo) {
            if(key.sym==SDLK_DOWN && (key.mod&KMOD_ALT)) {OpenPopup(focus_);return;}
            const int count=static_cast<int>(focused->items.size());
            const int before=focused->selected;
            if(key.sym==SDLK_DOWN || key.sym==SDLK_RIGHT)focused->selected=std::min(count-1,focused->selected+1);
            else if(key.sym==SDLK_UP || key.sym==SDLK_LEFT)focused->selected=std::max(0,focused->selected-1);
            else if(key.sym==SDLK_SPACE) {OpenPopup(focus_);return;}
            if(focused->selected!=before) {Changed(focused->id);return;}
        } else if(focused && focused->kind==Kind::Check && key.sym==SDLK_SPACE) {
            focused->checked=!focused->checked;return;
        } else if(focused && focused->kind==Kind::Radio &&
            (key.sym==SDLK_SPACE || key.sym==SDLK_LEFT || key.sym==SDLK_RIGHT || key.sym==SDLK_UP || key.sym==SDLK_DOWN)) {
            Choose(key.sym==SDLK_SPACE?*focused:C(focused->id==ProfileDefault?ProfilePortable:ProfileDefault));return;
        } else if(focused && focused->kind==Kind::Button && (key.sym==SDLK_SPACE || key.sym==SDLK_RETURN || key.sym==SDLK_KP_ENTER)) {
            Activate(*focused);return;
        }
        if(key.sym==SDLK_RETURN || key.sym==SDLK_KP_ENTER)Activate(C(Play));
    }

    // ----- drawing -----
    SDL_Rect TabBox(int index)
    {
        int x=18;
        for(int i=0;i<index;++i)x+=TextWidth(kTabs[i])+22;
        const int width=TextWidth(kTabs[index])+20;
        return index==page_?SDL_Rect{x-2,65,width+4,28}:SDL_Rect{x,67,width,26};
    }
    void Color(Rgb color) {SDL_SetRenderDrawColor(renderer_,color.r,color.g,color.b,255);}
    void Fill(const SDL_Rect& box,Rgb color) {Color(color);SDL_RenderFillRect(renderer_,&box);}
    void Frame(const SDL_Rect& box,Rgb color) {Color(color);SDL_RenderDrawRect(renderer_,&box);}
    void Arrow(const SDL_Rect& box,Rgb color)
    {
        const int cx=box.x+box.w-12,cy=box.y+box.h/2;
        Color(color);
        for(int i=0;i<4;++i)SDL_RenderDrawLine(renderer_,cx-3+i,cy-1+i,cx+3-i,cy-1+i);
    }
    void Render()
    {
        Fill({0,0,kWidth,kHeight},kWindow);
        DrawText("Need for Speed Hot Pursuit 2",22,14,34,kText,0,true);
        // Tabs and page panel
        const SDL_Rect panel{18,91,764,393};
        Fill(panel,kPanel);Frame(panel,kBorder);
        for(int i=0;i<3;++i) {
            const auto box=TabBox(i);
            Fill(box,i==page_?kPanel:kWindow);Frame(box,kBorder);
            DrawText(kTabs[i],box.x+10,box.y,box.h,kText);
            if(i==page_) {Color(kPanel);SDL_RenderDrawLine(renderer_,box.x+1,box.y+box.h-1,box.x+box.w-2,box.y+box.h-1);}
        }
        for(std::size_t i=0;i<controls_.size();++i)if(Visible(controls_[i]))DrawControl(i);
        if(popup_)DrawPopup();
        SDL_RenderPresent(renderer_);
    }
    void DrawControl(std::size_t index)
    {
        const auto& control=controls_[index];
        const bool focused=static_cast<int>(index)==focus_,hot=static_cast<int>(index)==hot_;
        const Rgb ink=control.enabled?kText:kMuted;
        const auto& box=control.box;
        switch(control.kind) {
        case Kind::Label:
            DrawText(control.text,box.x,box.y,box.h,control.id==Status && control.checked?kError:kText,box.w);
            break;
        case Kind::Path:
            DrawText(Ellipsize(control.text,box.w),box.x,box.y,box.h,kText,box.w);
            break;
        case Kind::Check: {
            const SDL_Rect square{box.x,box.y+4,16,16};
            Fill(square,control.enabled?kField:kWindow);Frame(square,hot?kAccent:kBorder);
            if(control.checked) {
                Color(ink);
                for(int t=0;t<2;++t) {
                    SDL_RenderDrawLine(renderer_,square.x+3,square.y+8+t,square.x+6,square.y+11+t);
                    SDL_RenderDrawLine(renderer_,square.x+6,square.y+11+t,square.x+12,square.y+4+t);
                }
            }
            DrawText(control.text,box.x+24,box.y,box.h,ink,box.w-24);
            if(focused) {const SDL_Rect ring{box.x+20,box.y+1,std::min(box.w-20,TextWidth(control.text)+8),box.h-2};Frame(ring,kAccent);}
            break;
        }
        case Kind::Radio: {
            const int cx=box.x+8,cy=box.y+12;
            Color(control.enabled?kField:kWindow);
            for(int dy=-8;dy<=8;++dy)for(int dx=-8;dx<=8;++dx)
                if(dx*dx+dy*dy<=64)SDL_RenderDrawPoint(renderer_,cx+dx,cy+dy);
            Color(hot?kAccent:kBorder);
            for(int dy=-8;dy<=8;++dy)for(int dx=-8;dx<=8;++dx) {
                const int d=dx*dx+dy*dy;
                if(d<=64 && d>=42)SDL_RenderDrawPoint(renderer_,cx+dx,cy+dy);
            }
            if(control.checked) {
                Color(ink);
                for(int dy=-4;dy<=4;++dy)for(int dx=-4;dx<=4;++dx)
                    if(dx*dx+dy*dy<=16)SDL_RenderDrawPoint(renderer_,cx+dx,cy+dy);
            }
            DrawText(control.text,box.x+24,box.y,box.h,ink,box.w-24);
            if(focused) {const SDL_Rect ring{box.x+20,box.y+1,std::min(box.w-20,TextWidth(control.text)+8),box.h-2};Frame(ring,kAccent);}
            break;
        }
        case Kind::Combo:
        case Kind::Edit: {
            Fill(box,control.enabled?kField:kWindow);
            Frame(box,focused||hot?kAccent:kBorder);
            std::string shown=control.text;
            if(control.kind==Kind::Combo && !control.editable)
                shown=control.selected>=0 && static_cast<std::size_t>(control.selected)<control.items.size()?
                    control.items[static_cast<std::size_t>(control.selected)]:"";
            const int limit=box.w-10-(control.kind==Kind::Combo?18:0);
            DrawText(shown,box.x+6,box.y,box.h,ink,limit);
            if(control.kind==Kind::Combo)Arrow(box,ink);
            if(focused && !popup_ && caretOn_ && (control.kind==Kind::Edit || control.editable)) {
                const int x=box.x+6+TextWidth(shown.substr(0,control.caret));
                Color(kText);SDL_RenderDrawLine(renderer_,x,box.y+4,x,box.y+box.h-5);
            }
            break;
        }
        case Kind::Button: {
            const bool primary=control.defaultButton;
            Fill(box,hot?kHot:kWindow);Frame(box,hot||focused||primary?kAccent:kBorder);
            const int width=TextWidth(control.text);
            DrawText(control.text,box.x+(box.w-width)/2,box.y,box.h,kText);
            if(focused) {const SDL_Rect ring{box.x+3,box.y+3,box.w-6,box.h-6};Frame(ring,kAccent);}
            break;
        }
        }
    }
    void DrawPopup()
    {
        const auto& control=controls_[static_cast<std::size_t>(focus_)];
        const auto box=PopupBox(control);
        Fill(box,kField);Frame(box,kBorder);
        const int rows=std::min<int>(kPopupRows,static_cast<int>(control.items.size()));
        for(int row=0;row<rows;++row) {
            const int item=scroll_+row;
            if(item>=static_cast<int>(control.items.size()))break;
            const SDL_Rect line{box.x+1,box.y+1+row*kRowHeight,box.w-2,kRowHeight};
            const bool hovered=item==hover_;
            if(hovered)Fill(line,kAccent);
            DrawText(control.items[static_cast<std::size_t>(item)],line.x+6,line.y,line.h,hovered?Rgb{255,255,255}:kText,line.w-12);
        }
        if(static_cast<int>(control.items.size())>kPopupRows) {
            const int total=static_cast<int>(control.items.size());
            const int track=box.h-4;
            const int thumb=std::max(12,track*kPopupRows/total);
            const int top=box.y+2+(track-thumb)*scroll_/std::max(1,total-kPopupRows);
            Fill({box.x+box.w-6,top,4,thumb},kBorder);
        }
    }

    static constexpr std::array<const char*,3> kTabs{"Display","Graphics","Advanced Settings"};

    NativePcSettings& settings_;
    NativePcSettings draft_;
    NativeProcessLaunch& launch_;
    fs::path file_,executableDirectory_;
    bool portable_{};
    SDL_Window* window_{};
    SDL_Renderer* renderer_{};
    TTF_Font* font_{};
    TTF_Font* headingFont_{};
    bool ownsVideo_{},ttf_{};
    double pixelScale_{1.0},toLogical_{1.0};
    std::map<std::string,Cached> textures_;
    std::vector<Control> controls_;
    std::vector<std::string> monitorKeys_,monitorNames_,adapterKeys_,rendererKeys_;
    std::vector<std::pair<int,int>> resolutionModes_;
    int page_{},focus_{-1},hot_{-1},hover_{},scroll_{};
    bool popup_{},dirty_{true},caretOn_{true},done_{},startGame_{};
};

}

std::optional<bool> RunLauncher(NativePcSettings& settings,NativeProcessLaunch& launch,
    const fs::path& file)
{
    try {
        Launcher launcher(settings,launch,file);
        return launcher.Run();
    } catch(const std::exception& error) {
        std::fprintf(stderr,"NFSHP2: launcher unavailable: %s\n",error.what());
        return std::nullopt;
    }
}

}
