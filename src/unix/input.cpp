#include "input.hpp"

#include "indep/inc/CarDriver.hpp"
#include "indep/inc/EasterEggs.hpp"
#include "indep/inc/Flags.hpp"
#include "bware/inc/bWare.hpp"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <vector>

namespace hp2 {
namespace {
// Win32 virtual-key values. Saved settings and the action scanners use them.
constexpr std::uint16_t VkBack=0x08,VkTab=0x09,VkReturn=0x0d,VkShift=0x10,VkControl=0x11,VkMenu=0x12,
    VkEscape=0x1b,VkSpace=0x20,VkLShift=0xa0,VkRShift=0xa1,VkLControl=0xa2,VkRControl=0xa3,
    VkLMenu=0xa4,VkRMenu=0xa5,VkF4=0x73;

std::uint16_t VirtualKey(SDL_Scancode code) noexcept
{
    if(code>=SDL_SCANCODE_A && code<=SDL_SCANCODE_Z)return static_cast<std::uint16_t>('A'+(code-SDL_SCANCODE_A));
    if(code>=SDL_SCANCODE_1 && code<=SDL_SCANCODE_9)return static_cast<std::uint16_t>('1'+(code-SDL_SCANCODE_1));
    if(code>=SDL_SCANCODE_F1 && code<=SDL_SCANCODE_F12)return static_cast<std::uint16_t>(0x70+(code-SDL_SCANCODE_F1));
    if(code>=SDL_SCANCODE_KP_1 && code<=SDL_SCANCODE_KP_9)return static_cast<std::uint16_t>(0x61+(code-SDL_SCANCODE_KP_1));
    switch(code) {
    case SDL_SCANCODE_0:return '0';
    case SDL_SCANCODE_KP_0:return 0x60;
    case SDL_SCANCODE_RETURN:case SDL_SCANCODE_KP_ENTER:return VkReturn;
    case SDL_SCANCODE_ESCAPE:return VkEscape;
    case SDL_SCANCODE_BACKSPACE:return VkBack;
    case SDL_SCANCODE_TAB:return VkTab;
    case SDL_SCANCODE_SPACE:return VkSpace;
    case SDL_SCANCODE_PAGEUP:return 0x21;
    case SDL_SCANCODE_PAGEDOWN:return 0x22;
    case SDL_SCANCODE_END:return 0x23;
    case SDL_SCANCODE_HOME:return 0x24;
    case SDL_SCANCODE_LEFT:return 0x25;
    case SDL_SCANCODE_UP:return 0x26;
    case SDL_SCANCODE_RIGHT:return 0x27;
    case SDL_SCANCODE_DOWN:return 0x28;
    case SDL_SCANCODE_INSERT:return 0x2d;
    case SDL_SCANCODE_DELETE:return 0x2e;
    case SDL_SCANCODE_KP_MULTIPLY:return 0x6a;
    case SDL_SCANCODE_KP_PLUS:return 0x6b;
    case SDL_SCANCODE_KP_MINUS:return 0x6d;
    case SDL_SCANCODE_KP_PERIOD:return 0x6e;
    case SDL_SCANCODE_KP_DIVIDE:return 0x6f;
    case SDL_SCANCODE_LSHIFT:return VkLShift;
    case SDL_SCANCODE_RSHIFT:return VkRShift;
    case SDL_SCANCODE_LCTRL:return VkLControl;
    case SDL_SCANCODE_RCTRL:return VkRControl;
    case SDL_SCANCODE_LALT:return VkLMenu;
    case SDL_SCANCODE_RALT:return VkRMenu;
    case SDL_SCANCODE_SEMICOLON:return 0xba;
    case SDL_SCANCODE_EQUALS:return 0xbb;
    case SDL_SCANCODE_COMMA:return 0xbc;
    case SDL_SCANCODE_MINUS:return 0xbd;
    case SDL_SCANCODE_PERIOD:return 0xbe;
    case SDL_SCANCODE_SLASH:return 0xbf;
    case SDL_SCANCODE_GRAVE:return 0xc0;
    case SDL_SCANCODE_LEFTBRACKET:return 0xdb;
    case SDL_SCANCODE_BACKSLASH:return 0xdc;
    case SDL_SCANCODE_RIGHTBRACKET:return 0xdd;
    case SDL_SCANCODE_APOSTROPHE:return 0xde;
    default:return 0;
    }
}

struct Pad {
    SDL_GameController* controller{};
    SDL_JoystickID instance{-1};
    std::string key,name;
    bool playStation{};
};

platform::NativePadSample ReadPad(const Pad& pad)
{
    platform::Sdl2GamepadSnapshot snapshot;
    for(std::size_t index=0;index<snapshot.buttons.size();++index)
        snapshot.buttons[index]=SDL_GameControllerGetButton(pad.controller,static_cast<SDL_GameControllerButton>(index))?1:0;
    for(std::size_t index=0;index<snapshot.axes.size();++index)
        snapshot.axes[index]=SDL_GameControllerGetAxis(pad.controller,static_cast<SDL_GameControllerAxis>(index));
    snapshot.connected=true;
    auto sample=platform::ConvertSdl2Gamepad(snapshot);
    sample.instanceId=pad.instance;
    return sample;
}

bool SamePad(const platform::NativePadSample& a,const platform::NativePadSample& b) noexcept
{
    return a.connected==b.connected && a.instanceId==b.instanceId && a.buttons==b.buttons &&
        a.leftX==b.leftX && a.leftY==b.leftY && a.rightX==b.rightX && a.rightY==b.rightY &&
        a.leftTrigger==b.leftTrigger && a.rightTrigger==b.rightTrigger;
}

std::string PadKey(SDL_GameController* controller,int index)
{
    char guid[64]{};
    SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index),guid,sizeof(guid));
    std::string key=guid;
    if(const char* serial=SDL_GameControllerGetSerial(controller);serial && *serial)key+=std::string(":")+serial;
    return key;
}
}

struct UnixInputDevice::Storage {
    platform::NativeInputSettings settings;
    platform::NativeCheatTextInput cheatText;
    platform::NativeInputTimestamp timestamp{platform::NativeInputTimeline::Clock::now(),SDL_GetTicks64()};
    platform::NativeInputTimeline timeline;
    platform::NativeInputSnapshot prepared,previous;
    std::array<bool,256> physicalKeys{};
    std::vector<Pad> pads;
    std::array<platform::NativePadSample,2> sent{};
    std::array<std::int32_t,2> selectedIds{{-1,-1}};
    std::array<std::int32_t,2> journalIds{{-2,-2}};
    std::array<std::uint64_t,2> deliveredResetEpoch{};
    std::array<std::string,2> deviceNames;
    std::array<bool,2> playStation{},keyboardLast{{true,true}};
    std::array<std::pair<std::uint16_t,std::uint16_t>,2> rumble{};
    platform::NativePromptDevice prompt{platform::NativePromptDevice::Keyboard};
    std::uint16_t capturedKey{};
    std::int32_t capturePort{-1};
    bool menuInput{},pauseInput{},splitInput{},replayInput{},captureReady{},inputBlocked{},waitForRelease{},escapeEdge{};
    bool escapeStartedInGame{},focused{},seedKeys{},preparedStep{};
    std::exception_ptr failure;

    explicit Storage(const platform::NativeInputSettings& preferences):settings(preferences)
    {
        platform::ValidateNativeInputSettings(settings);
        if(SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER|SDL_INIT_EVENTS)!=0)
            platform::RecordSessionEvent("input.backends","SDL2 keyboard only; game controllers unavailable");
        else {
            for(int index=0;index<SDL_NumJoysticks();++index)OpenPad(index);
            platform::RecordSessionEvent("input.backends","SDL2 keyboard and game controllers");
        }
        focused=true;seedKeys=true;timeline.Focus(platform::NativeInputTimeline::Clock::now(),true);
    }
    ~Storage()
    {
        StopRumble();
        for(auto& pad:pads)SDL_GameControllerClose(pad.controller);
        SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    }

    void OpenPad(int index)
    {
        if(!SDL_IsGameController(index))return;
        auto* controller=SDL_GameControllerOpen(index);
        if(!controller)return;
        Pad pad;
        pad.controller=controller;
        pad.instance=SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller));
        if(std::any_of(pads.begin(),pads.end(),[&](const Pad& other) {return other.instance==pad.instance;})) {
            SDL_GameControllerClose(controller);return;
        }
        pad.key=PadKey(controller,index);
        const char* name=SDL_GameControllerName(controller);
        pad.name=name?name:"Game controller";
        switch(SDL_GameControllerGetType(controller)) {
        case SDL_CONTROLLER_TYPE_PS3:case SDL_CONTROLLER_TYPE_PS4:case SDL_CONTROLLER_TYPE_PS5:pad.playStation=true;break;
        default:break;
        }
        pads.push_back(std::move(pad));
    }
    void ClosePad(SDL_JoystickID instance)
    {
        const auto found=std::find_if(pads.begin(),pads.end(),[&](const Pad& pad) {return pad.instance==instance;});
        if(found==pads.end())return;
        SDL_GameControllerClose(found->controller);
        pads.erase(found);
    }
    std::vector<platform::NativeInputDeviceInfo> Enumerate() const
    {
        std::vector<platform::NativeInputDeviceInfo> result;
        for(std::size_t index=0;index<pads.size();++index) {
            const auto& pad=pads[index];
            platform::NativeInputDeviceInfo info;
            info.id=pad.key;info.name=pad.name;info.guid=pad.key;
            info.index=static_cast<std::int32_t>(index);info.instanceId=pad.instance;
            info.axes=6;info.buttons=15;info.standardized=true;info.playStation=pad.playStation;
            result.push_back(std::move(info));
        }
        return result;
    }
    const Pad* PadById(const std::string& key) const
    {
        const auto found=std::find_if(pads.begin(),pads.end(),[&](const Pad& pad) {return pad.key==key;});
        return found==pads.end()?nullptr:&*found;
    }
    void StopRumble() noexcept
    {
        for(auto& pad:pads)SDL_GameControllerRumble(pad.controller,0,0,0);
        rumble={};
    }
    void Focus(platform::NativeInputTimeline::Clock::time_point time,bool value)
    {
        if(value==focused)return;
        focused=value;timeline.Focus(time,value);physicalKeys.fill(false);
        seedKeys=value;
        if(!value) {cheatText.Cancel();StopRumble();}
    }
    void Key(platform::NativeInputTimeline::Clock::time_point time,std::uint16_t key,bool down,bool delivered=false)
    {
        if(key>=physicalKeys.size() || (!delivered && physicalKeys[key]==down))return;
        physicalKeys[key]=down;timeline.Keyboard(time,key,down);
    }
    void Modifiers()
    {
        physicalKeys[VkShift]=physicalKeys[VkLShift] || physicalKeys[VkRShift];
        physicalKeys[VkControl]=physicalKeys[VkLControl] || physicalKeys[VkRControl];
        physicalKeys[VkMenu]=physicalKeys[VkLMenu] || physicalKeys[VkRMenu];
    }
};

UnixInputDevice::UnixInputDevice(const platform::NativeInputSettings& settings)
    :storage_(std::make_unique<Storage>(settings)){}
UnixInputDevice::~UnixInputDevice()=default;

platform::NativeInputTimeline::Clock::time_point UnixInputDevice::EventTime(std::uint32_t milliseconds) const
{
    return storage_->timestamp.From32(milliseconds,SDL_GetTicks64());
}

bool UnixInputDevice::Focused() const noexcept {return storage_->focused;}

void UnixInputDevice::HandleEvent(const SDL_Event& event) noexcept
{
    auto& device=*storage_;
    try {
        if(device.failure)return;
        switch(event.type) {
        case SDL_WINDOWEVENT: {
            const auto now=platform::NativeInputTimeline::Clock::now();
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST)device.Focus(now,false);
            else if(event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED)device.Focus(now,true);
            break;
        }
        case SDL_KEYDOWN:case SDL_KEYUP: {
            const bool down=event.type==SDL_KEYDOWN;
            if(down && event.key.repeat)break;
            const auto key=VirtualKey(event.key.keysym.scancode);
            if(!key)break;
            const auto time=EventTime(event.key.timestamp);
            device.Key(time,key,down,true);
            device.Modifiers();
            if(!down && (key==VkLMenu || key==VkRMenu))device.cheatText.Cancel();
            if(down && (key==VkEscape || key==VkLControl || key==VkRControl || key==VkF4))device.cheatText.Cancel();
            break;
        }
        case SDL_TEXTINPUT: {
            const auto time=EventTime(event.text.timestamp);
            const bool alt=device.physicalKeys[VkMenu],control=device.physicalKeys[VkControl];
            for(const char* text=event.text.text;*text;) {
                // Decode UTF-8 by hand; the cheat decoder only accepts ASCII anyway.
                const auto lead=static_cast<unsigned char>(*text);
                std::uint32_t character=lead;
                int length=1;
                if(lead>=0xf0) {character=lead&0x07u;length=4;}
                else if(lead>=0xe0) {character=lead&0x0fu;length=3;}
                else if(lead>=0xc0) {character=lead&0x1fu;length=2;}
                for(int index=1;index<length && text[index];++index)
                    character=(character<<6)|(static_cast<unsigned char>(text[index])&0x3fu);
                text+=length;
                device.timeline.Character(time,character,alt,control);
                std::array<char,6> command{};
                (void)device.cheatText.Character(character,alt,control,device.focused,
                    frontend::easterEggs.active!=0,command);
            }
            break;
        }
        case SDL_CONTROLLERDEVICEADDED:device.OpenPad(event.cdevice.which);break;
        case SDL_CONTROLLERDEVICEREMOVED:device.ClosePad(event.cdevice.which);break;
        default:break;
        }
    } catch(...) {
        // Never unwind through the host's event loop; Poll rethrows.
        device.failure=std::current_exception();
    }
}

void UnixInputDevice::Poll(bool suppressEnter)
{
    using namespace platform;auto& device=*storage_;
    if(device.failure)std::rethrow_exception(device.failure);
    const auto now=NativeInputTimeline::Clock::now();
    const auto devices=device.Enumerate();
    for(std::int32_t port=0;port<2;++port) {
        const auto index=static_cast<std::size_t>(port);
        const auto selected=ResolveNativePlayerDevice(device.settings,devices,port);
        const Pad* pad=selected>=0?device.PadById(devices[static_cast<std::size_t>(selected)].id):nullptr;
        const auto sample=pad?ReadPad(*pad):NativePadSample{};
        device.deviceNames[index]=pad?pad->name:std::string{};
        device.playStation[index]=pad && pad->playStation;
        if(device.selectedIds[index]!=sample.instanceId || !SamePad(device.sent[index],sample)) {
            device.timeline.Controller(now,port,sample);
            device.sent[index]=sample;
        }
        device.selectedIds[index]=sample.instanceId;
    }
    if(device.seedKeys) {
        // Keys held before focus was acquired have no delivered press in this
        // window. Seed only at the present observation, never back-date them.
        int count=0;
        const auto* state=SDL_GetKeyboardState(&count);
        std::array<bool,256> held{};
        for(int scan=0;scan<count && state;++scan)
            if(state[scan]) {
                const auto key=VirtualKey(static_cast<SDL_Scancode>(scan));
                if(key && key<held.size())held[key]=true;
            }
        for(std::uint16_t key=1;key<255;++key)
            if(key!=VkShift && key!=VkControl && key!=VkMenu)
                device.Key(now,key,!(suppressEnter && key==VkReturn) && held[key],true);
        device.Modifiers();
        device.seedKeys=false;
    }
    if(!device.focused)device.physicalKeys.fill(false);
    std::array<bool,256> ignored{};
    device.cheatText.FilterKeyboard(ignored,device.physicalKeys[VkMenu],device.physicalKeys[VkControl],
        device.focused,frontend::easterEggs.active!=0);
}

void UnixInputDevice::BeginStep(platform::NativeInputTimeline::Clock::time_point boundary)
{
    using namespace platform;
    auto& device=*storage_;
    if(device.failure)std::rethrow_exception(device.failure);
    device.prepared=device.timeline.Sample(boundary,frontend::easterEggs.active!=0);device.preparedStep=true;
    std::uint16_t pressedKey=0;
    if(device.prepared.focused && !device.prepared.keyboardCaptured) {
        for(std::uint16_t key=1;key<255;++key) {
            if(key==VkShift || key==VkControl || key==VkMenu)continue;
            if(device.prepared.keys[key] && !device.previous.keys[key]) {pressedKey=key;break;}
        }
        for(std::size_t port=0;port<device.prepared.pads.size();++port) {
            const auto& pad=device.prepared.pads[port];
            const auto& old=device.previous.pads[port];
            NativeInputBinding change;
            const auto overrideThreshold=device.settings.profiles[port].triggerThreshold;
            const auto threshold=overrideThreshold<0?device.settings.triggerThreshold:overrideThreshold;
            if(pad.connected && (old.instanceId!=pad.instanceId ||
                (DetectNativeBinding(pad,old,change) && change.kind==NativeBindingKind::Button) ||
                (pad.buttons&~old.buttons) ||
                (pad.leftTrigger>threshold && old.leftTrigger<=threshold) ||
                (pad.rightTrigger>threshold && old.rightTrigger<=threshold) ||
                (std::abs(pad.leftX)>18000 && std::abs(old.leftX)<=18000) ||
                (std::abs(pad.leftY)>18000 && std::abs(old.leftY)<=18000))) {
                if(!device.menuInput)device.keyboardLast[port]=false;
                device.prompt=GamepadPromptDevice(static_cast<std::int32_t>(port));
            }
        }
        if(pressedKey) {
            device.prompt=NativePromptDevice::Keyboard;
            for(std::int32_t port=0;port<2;++port) {
                const auto& keys=NativeKeyboardBindings(device.settings,port);
                const auto& zones=device.settings.zoneKeys[static_cast<std::size_t>(port)];
                if(!device.menuInput && NativeKeyboardEnabled(device.settings,port,device.splitInput,device.prepared.pads[port].connected) &&
                    (std::find(keys.begin(),keys.begin()+18,pressedKey)!=keys.begin()+18 ||
                     std::find(zones.begin(),zones.end(),pressedKey)!=zones.end() ||
                     (port==0 && pressedKey==VkEscape)))device.keyboardLast[port]=true;
            }
        }
    }
    if(device.prompt!=NativePromptDevice::Keyboard &&
        !device.prepared.pads[0].connected && !device.prepared.pads[1].connected)
        device.prompt=NativePromptDevice::Keyboard;
    const bool escapeDown=device.prepared.keys[VkEscape];
    device.escapeEdge=escapeDown && !device.previous.keys[VkEscape];
    if(!escapeDown)device.escapeStartedInGame=false;
    else if(device.escapeEdge)device.escapeStartedInGame=(!device.menuInput && !device.pauseInput) || device.replayInput;
    if(device.waitForRelease) {
        const bool keyHeld=device.capturedKey && device.prepared.keys[device.capturedKey];
        if(!keyHeld) {
            device.waitForRelease=false;
            device.capturePort=-1;
        }
    }
    device.inputBlocked=device.capturePort>=0;
    if(device.capturePort>=0 && !device.waitForRelease) {
        const bool keysDown=std::any_of(device.prepared.keys.begin(),device.prepared.keys.end(),[](bool down){return down;});
        if(!device.captureReady)device.captureReady=!keysDown;
        else if(pressedKey && !device.capturedKey)device.capturedKey=pressedKey;
    }
    for(const auto& command:device.prepared.textCommands)
        (void)frontend::easterEggs.TryUnlockTextCode(command.data(),command.size());
    for(std::int32_t port=0;port<2;++port) {
        const auto index=static_cast<std::size_t>(port);
        if(device.deliveredResetEpoch[index]!=device.prepared.resetEpoch[index]) {
            joystickNotifyNativeInputReset(port);device.deliveredResetEpoch[index]=device.prepared.resetEpoch[index];
        }
    }
    device.previous.keys=device.prepared.keys;
    device.previous.pads=device.prepared.pads;
}

void UnixInputDevice::SetMenuInput(bool menu,bool pause,bool split) noexcept
{
    storage_->menuInput=menu;
    storage_->pauseInput=pause;
    storage_->splitInput=split;
}
void UnixInputDevice::SetReplayInput(bool enabled) noexcept {storage_->replayInput=enabled;}
void UnixInputDevice::SetSettings(const platform::NativeInputSettings& settings)
{
    platform::ValidateNativeInputSettings(settings);
    const bool updatePrompt=storage_->settings.promptStyle!=settings.promptStyle &&
        storage_->prompt!=platform::NativePromptDevice::Keyboard;
    // SDL keeps the last motor request. Disabling vibration or the device
    // must cancel it at once, even during a constant part of an envelope.
    for(std::size_t port=0;port<2;++port)
        if(!settings.vibration || settings.profiles[port].vibrationScale==0 ||
            !platform::NativeGamepadEnabled(settings,static_cast<int>(port)))
            SetRumble(static_cast<int32_t>(port),0,0);
    storage_->settings=settings;
    if(updatePrompt)storage_->prompt=GamepadPromptDevice(0);
}
void UnixInputDevice::UseKeyboardPrompts() noexcept {storage_->prompt=platform::NativePromptDevice::Keyboard;}
platform::NativePromptDevice UnixInputDevice::PromptDevice() const noexcept {return storage_->prompt;}
platform::NativePromptDevice UnixInputDevice::GamepadPromptDevice(std::int32_t port) const noexcept
{
    const auto style=storage_->settings.promptStyle;
    const bool playStation=port>=0 && port<2 && storage_->playStation[static_cast<std::size_t>(port)];
    return style==2 || (style==0 && playStation)?platform::NativePromptDevice::PlayStation:platform::NativePromptDevice::Xbox;
}
std::string UnixInputDevice::DeviceName(std::int32_t port) const
{return storage_->deviceNames.at(static_cast<std::size_t>(port));}
void UnixInputDevice::BeginBindingCapture(std::int32_t port) noexcept
{
    if(port>=0 && port<2) {
        storage_->capturePort=port;
        storage_->captureReady=false;
        storage_->waitForRelease=false;
        storage_->capturedKey=0;
    } else if(storage_->capturePort>=0)storage_->waitForRelease=true;
}
std::uint16_t UnixInputDevice::CapturedKey() const noexcept {return storage_->capturedKey;}

int32_t UnixInputDevice::ReadInput(int32_t port,JoystickControls& destination)
{
    if(port<0 || port>=2)return 0;
    using namespace platform;auto& device=*storage_;const auto index=static_cast<std::size_t>(port);
    if(!device.preparedStep)throw std::logic_error("Unix input read has no logical step boundary");
    const auto& pad=device.prepared.pads[index];
    if(device.journalIds[index]!=pad.instanceId) {
        device.journalIds[index]=pad.instanceId;char detail[128]{};
        std::snprintf(detail,sizeof(detail),"player=%d instance=%d connected=%d keyboard=%d transport=SDL2",
            port+1,pad.instanceId,pad.connected?1:0,NativeKeyboardEnabled(device.settings,port)?1:0);
        RecordSessionEvent("input.device",detail);
    }
    const std::array<bool,256> blocked{};
    const auto& rawKeys=device.prepared.keyboardCaptured?blocked:device.prepared.keys;
    const bool enabled=device.prepared.focused && !device.inputBlocked;
    const auto& settings=device.settings;
    const bool keyboard=NativeKeyboardEnabled(settings,port,device.splitInput,pad.connected);
    const auto other=static_cast<std::size_t>(1-port);
    const bool sharedKeyboard=device.splitInput && !device.menuInput && keyboard &&
        NativeKeyboardEnabled(settings,1-port,true,device.prepared.pads[other].connected);
    std::array<bool,256> seatKeys;
    if(sharedKeyboard) {seatKeys=rawKeys;FilterNativeSharedKeyboardKeys(settings,port,seatKeys);}
    const auto& keys=sharedKeyboard?seatKeys:rawKeys;
    // A single authored scanner configuration interprets a port. Pass only
    // the active driving device; menus remain shared.
    const bool keyboardDriving=!device.menuInput && keyboard &&
        (device.keyboardLast[index] || !pad.connected);
    auto state=device.menuInput?NativeMenuInputState(settings,port,pad,keys,enabled,device.splitInput && !device.replayInput):
        NativeInputState(settings,port,keyboardDriving?NativePadSample{}:pad,
            keyboardDriving?keys:blocked,enabled,true,device.splitInput);
    if(enabled && port==0 && keys[VkEscape] && device.escapeEdge) {
        const auto button=device.escapeStartedInGame?Ps2Button::Start:Ps2Button::Triangle;
        SetButton(state,button,true);
    }
    if(enabled && port==0 && device.replayInput && keys['C'])SetButton(state,Ps2Button::Triangle,true);
    if(!state.connected)return 0;
    destination=NativeScannerControls(state,keyboardDriving);
    if(keyboardDriving)destination.nativeKeyboardActions=NativeKeyboardActions(settings,port,keys,enabled);
    destination.nativeHostInput=1;
    destination.nativeMenuInput=device.menuInput;
    if(enabled && port==0 && !device.menuInput && applicationDebugToolsEnabled) {
        const auto button=[](Ps2Button value) {return static_cast<std::uint16_t>(1u<<static_cast<unsigned>(value));};
        const auto debug=NativeMenuInputState(settings,0,{},keys,true,false);
        destination.nativeDebugInput=1;
        destination.nativeDebugHeld=debug.held;
        std::copy(debug.sticks.begin(),debug.sticks.end(),destination.nativeDebugSticks);
        // Only an Esc that began as Pause may reach the debug Start handler.
        if(keys[VkEscape] && device.escapeStartedInGame)destination.nativeDebugHeld|=button(Ps2Button::Start);
        if(pad.connected && NativeGamepadEnabled(settings,0)) {
            static const NativeInputSettings defaultControls;
            const auto debugPad=pad.standardized?NativeInputState(defaultControls,0,pad,blocked,true):state;
            destination.nativeDebugHeld|=debugPad.held;
            std::copy(debugPad.sticks.begin(),debugPad.sticks.end(),destination.nativeDebugSticks);
        }
        if(!keys[VkEscape])destination.nativeDebugHeld|=state.held&button(Ps2Button::Start);
    }
    return 1;
}

void UnixInputDevice::SetRumble(int32_t port,uint8_t smallMotor,uint8_t large)
{
    if(port<0 || port>=2)throw std::out_of_range("Unix rumble port");
    auto& device=*storage_;const auto index=static_cast<std::size_t>(port);
    if(!platform::NativeGamepadEnabled(device.settings,port) && !(smallMotor==0 && large==0))return;
    std::uint16_t low{},high{};
    if(device.settings.vibration && device.focused) {
        const auto gain=static_cast<unsigned>(device.settings.profiles[index].vibrationScale);
        low=static_cast<std::uint16_t>(static_cast<unsigned>(large)*257u*gain/100u);
        high=static_cast<std::uint16_t>((smallMotor?65535u:0u)*gain/100u);
    }
    if(device.rumble[index]==std::make_pair(low,high))return;
    device.rumble[index]={low,high};
    if(device.selectedIds[index]<0)return;
    const auto found=std::find_if(device.pads.begin(),device.pads.end(),[&](const Pad& pad) {
        return pad.instance==device.selectedIds[index];});
    if(found!=device.pads.end())SDL_GameControllerRumble(found->controller,low,high,low||high?0xffffffffu:0u);
}
}
