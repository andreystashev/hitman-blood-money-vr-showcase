#include "hands_input.hpp"
#include "../../src/mod_features.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <new>

namespace HandsInput {
namespace {
constexpr uint32_t ButtonA = 0x1, ButtonB = 0x2, ButtonRightThumb = 0x4;
constexpr uint32_t ButtonX = 0x100, ButtonY = 0x200, ButtonLeftThumb = 0x400, ButtonMenu = 0x100000;
constexpr DWORD MaxAge = 100;
constexpr ULONG_PTR InjectionTag = 0x484D5652; // "HMVR", same value on x86/x64.
constexpr size_t Index(Action action) { return static_cast<size_t>(action); }
constexpr size_t Index(MenuAction action) { return static_cast<size_t>(action); }
constexpr Code MenuCodes[MenuActionCount]{0x148,0x150,0x14b,0x14d,0x1c,0x1,MouseLeft,0x39,MouseRight,0x32};
constexpr bool ValidCode(Code code) {
    return code == Disabled || (code > 0 && code <= 0x1ff && (code & 0xff) != 0) ||
        (code >= MouseLeft && code <= MouseMiddle);
}
bool FiniteRange(float value, float low, float high) {
    return std::isfinite(value) && value >= low && value <= high;
}
bool HandFresh(const Hands::Hand& hand, DWORD now,bool requirePose=true) {
    return hand.inputValid && (!requirePose||(hand.pose.orientationValid && hand.pose.positionValid)) &&
        now-hand.pose.tick <= MaxAge && FiniteRange(hand.trigger, 0, 1.05f) &&
        FiniteRange(hand.grip, 0, 1.05f) && FiniteRange(hand.stick[0], -1.05f, 1.05f) &&
        FiniteRange(hand.stick[1], -1.05f, 1.05f);
}
bool Neutral(const Hands::Hand& hand, const Config& config,bool gripAssigned) {
    return hand.trigger <= config.triggerRelease && (!gripAssigned||hand.grip <= config.gripRelease) &&
        std::fabs(hand.stick[0]) <= config.stickRelease &&
        std::fabs(hand.stick[1]) <= config.stickRelease &&
        !(hand.buttons & (ButtonA|ButtonB|ButtonRightThumb|ButtonX|ButtonY|ButtonLeftThumb|ButtonMenu));
}
bool Threshold(bool previous, float value, float press, float release) {
    return value >= (previous ? release : press);
}
float Axis(float value, float deadzone) {
    const float magnitude = std::fabs(value);
    if (magnitude <= deadzone) return 0;
    return std::copysign(std::min(1.0f, (magnitude-deadzone)/(1.0f-deadzone)), value);
}
Config Sanitized(Config config) {
    config.bindings[Index(Action::ReservedInventory)]=Disabled;
    config.bindings[Index(Action::ReservedHolster)]=Disabled;
    auto bound = [](float value, float fallback, float low, float high) {
        return std::isfinite(value) ? std::max(low,std::min(high,value)) : fallback;
    };
    config.stickPress = bound(config.stickPress,0.35f,0.1f,0.95f);
    config.stickRelease = bound(config.stickRelease,0.25f,0.05f,config.stickPress-0.01f);
    config.triggerPress = bound(config.triggerPress,0.65f,0.1f,0.95f);
    config.triggerRelease = bound(config.triggerRelease,0.45f,0.05f,config.triggerPress-0.01f);
    config.gripPress = bound(config.gripPress,0.7f,0.1f,0.95f);
    config.gripRelease = bound(config.gripRelease,0.5f,0.05f,config.gripPress-0.01f);
    config.turnDeadzone = bound(config.turnDeadzone,0.25f,0.05f,0.9f);
    config.turnCountsPerSecond = bound(config.turnCountsPerSecond,1100,0,6000);
    config.snapTurnCounts = std::max(0,std::min(2000,config.snapTurnCounts));
    config.pulseMs = std::max<DWORD>(30,std::min<DWORD>(250,config.pulseMs));
    config.menuCursorCountsPerSecond = bound(config.menuCursorCountsPerSecond,900,0,6000);
    config.menuRepeatDelayMs = std::max<DWORD>(200,std::min<DWORD>(1500,config.menuRepeatDelayMs));
    config.menuRepeatIntervalMs = std::max<DWORD>(100,std::min<DWORD>(600,config.menuRepeatIntervalMs));
    for (Code& code : config.bindings) if (!ValidCode(code)) code = Disabled;
    if(config.nativeActionMenu){config.bindings[Index(Action::Use)]=Disabled;config.bindings[Index(Action::Pickup)]=Disabled;}
    return config;
}
}

const char* ActionName(Action action) {
    static const char* names[] {"Forward","Backward","Left","Right","Fire","Reload",
        "Crouch","Sprint","Use","Pickup","Holster","Inventory", "Pause", "Throw"};
    return Index(action)<ActionCount ? names[Index(action)] : "Unknown";
}

bool ParseCode(const wchar_t* text, Code& out) {
    if (!text) return false;
    while (std::iswspace(*text)) ++text;
    wchar_t normalized[40]{}; size_t count=0;
    while (*text && count+1<sizeof(normalized)/sizeof(normalized[0]))
        normalized[count++]=static_cast<wchar_t>(std::towupper(*text++));
    if (*text) return false;
    while (count && std::iswspace(normalized[count-1])) normalized[--count]=0;
    if (!count) return false;
    if (!std::wcscmp(normalized,L"NONE") || !std::wcscmp(normalized,L"DISABLED")) {
        out=Disabled; return true;
    }
    struct Named {const wchar_t* name;Code code;};
    static constexpr Named names[] {{L"LMB",MouseLeft},{L"RMB",MouseRight},{L"MMB",MouseMiddle},
        {L"LSHIFT",0x2a},{L"RSHIFT",0x36},{L"LCTRL",0x1d},{L"RCTRL",0x11d},
        {L"LALT",0x38},{L"RALT",0x138},{L"SPACE",0x39},{L"ENTER",0x1c},
        {L"ESC",0x1},{L"TAB",0xf},{L"UP",0x148},{L"DOWN",0x150},
        {L"LEFT",0x14b},{L"RIGHT",0x14d}};
    for (const auto& named:names) if (!std::wcscmp(normalized,named.name)) {
        out=named.code; return true;
    }
    // Fixed physical US key positions, unaffected by the active RU layout.
    static constexpr Code letters[] {0x1e,0x30,0x2e,0x20,0x12,0x21,0x22,0x23,
        0x17,0x24,0x25,0x26,0x32,0x31,0x18,0x19,0x10,0x13,0x1f,0x14,
        0x16,0x2f,0x11,0x2d,0x15,0x2c};
    if (count==1 && normalized[0]>=L'A' && normalized[0]<=L'Z') {
        out=letters[normalized[0]-L'A']; return true;
    }
    if (count==1 && normalized[0]>=L'0' && normalized[0]<=L'9') {
        out=normalized[0]==L'0' ? 0xb : static_cast<Code>(normalized[0]-L'1'+2);
        return true;
    }
    wchar_t* end=nullptr; const unsigned long numeric=std::wcstoul(normalized,&end,0);
    if (end==normalized || *end || numeric>0xffff || !ValidCode(static_cast<Code>(numeric))) return false;
    out=static_cast<Code>(numeric); return true;
}

void LoadConfig(const wchar_t* iniPath, Config& out) {
    Config config{}; if (!iniPath || !*iniPath) { out=config; return; }
    const wchar_t* section=L"Input";
    auto integer=[&](const wchar_t* name,int fallback) {
        return static_cast<int>(GetPrivateProfileIntW(section,name,fallback,iniPath));
    };
    auto number=[&](const wchar_t* name,float fallback) {
        wchar_t text[64]{};GetPrivateProfileStringW(section,name,L"",text,64,iniPath);
        if (!*text) return fallback;
        wchar_t* end=nullptr; const float value=std::wcstof(text,&end);
        while (end && std::iswspace(*end)) ++end;
        return end && end!=text && !*end && std::isfinite(value) ? value:fallback;
    };
    config.enabled=integer(L"Enabled",1)!=0;
    config.leftTriggerFire=integer(L"LeftTriggerFire",0)!=0;
    config.gripOnlyPickup=integer(L"GripOnlyPickup",1)!=0;
    config.nativeActionMenu=integer(L"NativeActionMenu",1)!=0;
    config.sprintToggle=ModFeatures::LoadBeside(iniPath).sprintToggle;
    config.crouchToggle=ModFeatures::LoadBeside(iniPath).crouchToggle;
    config.stickPress=number(L"StickPress",config.stickPress);
    config.stickRelease=number(L"StickRelease",config.stickRelease);
    config.triggerPress=number(L"TriggerPress",config.triggerPress);
    config.triggerRelease=number(L"TriggerRelease",config.triggerRelease);
    config.gripPress=number(L"GripPress",config.gripPress);
    config.gripRelease=number(L"GripRelease",config.gripRelease);
    config.turnDeadzone=number(L"TurnDeadzone",config.turnDeadzone);
    config.turnCountsPerSecond=number(L"TurnCountsPerSecond",config.turnCountsPerSecond);
    config.turnVertical=integer(L"TurnVertical",config.turnVertical?1:0)!=0;
    config.snapTurn=integer(L"SnapTurn",0)!=0;
    config.nativeSnapTurn=ModFeatures::LoadBeside(iniPath).snapTurn;
    config.snapTurnCounts=integer(L"SnapTurnCounts",config.snapTurnCounts);
    config.pulseMs=static_cast<DWORD>(std::max(0,integer(L"PulseMilliseconds",config.pulseMs)));
    config.menuCursorCountsPerSecond=number(L"MenuCursorCountsPerSecond",config.menuCursorCountsPerSecond);
    config.menuRepeatDelayMs=static_cast<DWORD>(std::max(0,integer(L"MenuRepeatDelayMilliseconds",config.menuRepeatDelayMs)));
    config.menuRepeatIntervalMs=static_cast<DWORD>(std::max(0,integer(L"MenuRepeatMilliseconds",config.menuRepeatIntervalMs)));
    for (size_t i=0;i<ActionCount;++i) {
        if(i==Index(Action::ReservedHolster)||i==Index(Action::ReservedInventory))continue;
        wchar_t name[48]{},value[48]{};
        std::swprintf(name,48,L"Key%hs",ActionName(static_cast<Action>(i)));
        GetPrivateProfileStringW(section,name,L"",value,48,iniPath);
        Code code{};if (ParseCode(value,code)) config.bindings[i]=code;
    }
    if(!integer(L"NativeReloadButton",0))config.bindings[Index(Action::Reload)]=Disabled;
    out=Sanitized(config);
}

Engine::Engine(Sink& sink,const Config& config):sink_(sink),config_(Sanitized(config)) {
    for(size_t i=0;i<ActionCount;++i)outputCodes_[i]=config_.bindings[i];
    for(size_t i=0;i<MenuActionCount;++i)outputCodes_[ActionCount+i]=MenuCodes[i];
    for (const Code code:outputCodes_) {
        if (!code) continue;
        bool existing=false;for (size_t i=0;i<slotCount_;++i) existing|=slots_[i].code==code;
        if (!existing) slots_[slotCount_++].code=code;
    }
}
Engine::~Engine() { ReleaseAll(); }
bool Engine::Send(const Event& event) {
    if (!sink_.Emit(event)) {++stats_.failures;return false;}
    ++stats_.events;if(event.kind==Event::Kind::MouseMove)++stats_.mouseSteps;return true;
}
void Engine::SetOutputs(const bool desired[ActionCount],const bool menuDesired[MenuActionCount]) {
    for(size_t i=0;i<slotCount_;++i) {
        Slot& slot=slots_[i];bool want=false;
        for(size_t j=0;j<ActionCount;++j) if(outputCodes_[j]==slot.code)want|=desired[j];
        for(size_t j=0;j<MenuActionCount;++j) if(outputCodes_[ActionCount+j]==slot.code)want|=menuDesired[j];
        const bool physical=sink_.PhysicalDown(slot.code);
        if (want && !physical && (!slot.owned || slot.physical)) {
            if (Send({Event::Kind::Digital,slot.code,true,0,0}))slot.owned=true;
        } else if (!want && slot.owned) {
            if (physical) {slot.owned=false;++stats_.releasesPreservingPhysical;}
            else if(Send({Event::Kind::Digital,slot.code,false,0,0}))slot.owned=false;
        }
        slot.physical=physical;
    }
    for(size_t i=0;i<ActionCount;++i) stats_.held[i]=desired[i] && config_.bindings[i]!=Disabled;
    stats_.menuHeldMask=0;
    for(size_t i=0;i<MenuActionCount;++i)if(menuDesired[i])stats_.menuHeldMask|=1u<<i;
}
void Engine::ResetHand(int hand) {
    fireState_[hand]=false;
    fireArmed_[hand]=false;
    stats_.armed[hand]=false;
    for(size_t i=0;i<ActionCount;++i) {
        const bool left=i<=Index(Action::Right) || i==Index(Action::Sprint) ||
            i==Index(Action::Use) || i==Index(Action::Pickup) || i==Index(Action::Pause)||i==Index(Action::Throw);
        if(left==(hand==Hands::Left))actionState_[i]=false;
    }
    if(hand==Hands::Right) {
        crouchLatched_=crouchButtonDown_=false;mapFloorDirection_=0;
        listDirection_=0;listRepeatAt_=0;
        list_=List::None;listConfirmReady_=false;
        reloadPrevious_=reloadPulse_=false;
        snapReady_=false;turnRemainder_[0]=turnRemainder_[1]=bodyTurnRemainder_=bodyPitchRemainder_=0;
    }
    for(size_t i=0;i<2;++i) {
        menuPrevious_[hand][i]=false;menuPulseActive_[hand][i]=false;
    }
    if(hand==Hands::Left) {
        sprintLatched_=sprintButtonDown_=false;
        contextBlocked_[0]=contextBlocked_[1]=false;
        menuDirection_=menuPulseDirection_=-1;menuRepeatAt_=menuDirectionPulseEnd_=menuDirectionReleaseAt_=0;
        menuTapQueued_=false;
        for(size_t i=0;i<4;++i)menuState_[i]=false;
    } else menuState_[Index(MenuAction::Click)]=false;
}
void Engine::ReleaseAll() {
    sink_.Poll();
    const bool empty[ActionCount]{},emptyMenu[MenuActionCount]{};SetOutputs(empty,emptyMenu);
    ResetHand(Hands::Left);ResetHand(Hands::Right);hasTick_=false;
    for(bool& active:menuState_)active=false;
    stats_.menuActive=false;mode_=Mode::None;gestures_.Reset();pauseReady_=pausePrevious_=pausePulse_=false;
    nativeThrowPrevious_=false;throwStarted_=0;
}
void Engine::Tick(const Hands::TrackingFrame& frame,const Gates& gates,DWORD now) {
    sink_.Poll();
    const bool keepList=gates.inventory&&!gates.cutscene&&list_!=List::None;
    const Mode requested=gates.map?Mode::Map:keepList?Mode::Gameplay:gates.menu?Mode::Menu:
        gates.requiemWake?Mode::Requiem:gates.cutscene?Mode::Cutscene:gates.gameplay?Mode::Gameplay:Mode::Recovery;
    const bool available=config_.enabled && gates.enabled && gates.focused &&
        sink_.Ready() && frame.present && frame.mounted && now-frame.tick<=MaxAge &&
        (requested!=Mode::Gameplay||(frame.head.orientationValid&&now-frame.head.tick<=MaxAge));
    if(!available) {++stats_.gatedTicks;ReleaseAll();return;}
    // The same held trigger/button must never turn into a menu click on pause,
    // or become a shot/movement when the menu closes. Re-arm from neutral.
    if(mode_!=requested) {ReleaseAll();mode_=requested;}
    stats_.menuActive=mode_==Mode::Menu||mode_==Mode::Map;
    const DWORD delta=hasTick_ ? std::min<DWORD>(50,now-lastTick_) : 0;
    lastTick_=now;hasTick_=true;
    for(int hand=0;hand<2;++hand) {
        if(!HandFresh(frame.hands[hand],now,mode_==Mode::Gameplay)) {ResetHand(hand);continue;}
        if(!stats_.armed[hand]) {
            const bool neutral=mode_==Mode::Requiem?
                std::hypot(frame.hands[hand].stick[0],frame.hands[hand].stick[1])<=config_.stickRelease:
                Neutral(frame.hands[hand],config_,mode_==Mode::Gameplay&&hand==Hands::Right);
            if(neutral)stats_.armed[hand]=true;
        }
    }
    if(mode_==Mode::Map){TickMap(frame,now,delta,SystemPause(frame,now));return;}
    if(mode_==Mode::Menu) {TickMenu(frame,now,delta,SystemPause(frame,now));return;}
    if(mode_==Mode::Recovery) {
        const bool empty[ActionCount]{};bool back[MenuActionCount]{};
        back[Index(MenuAction::Back)]=SystemPause(frame,now);SetOutputs(empty,back);return;
    }
    if(mode_==Mode::Requiem) {
        bool desired[ActionCount]{};const bool emptyMenu[MenuActionCount]{};
        // A is consumed by the in-game native wake request. No synthetic
        // movement, Enter/Space, reload or fire may leak from this scene.
        desired[Index(Action::Pause)]=SystemPause(frame,now);
        SetOutputs(desired,emptyMenu);return;
    }
    if(mode_==Mode::Cutscene) {
        const bool empty[ActionCount]{};bool cinematic[MenuActionCount]{};
        cinematic[Index(MenuAction::Confirm)]=stats_.armed[Hands::Right]&&(frame.hands[Hands::Right].buttons&ButtonA);
        cinematic[Index(MenuAction::Skip)]=cinematic[Index(MenuAction::Confirm)]||
            (stats_.armed[Hands::Left]&&(frame.hands[Hands::Left].buttons&ButtonX));
        cinematic[Index(MenuAction::Back)]=(stats_.armed[Hands::Right]&&(frame.hands[Hands::Right].buttons&ButtonB))||
            SystemPause(frame,now);
        SetOutputs(empty,cinematic);return;
    }
    const auto gesture=gestures_.Tick((frame.hands[Hands::Left].buttons&ButtonLeftThumb)!=0,
        (frame.hands[Hands::Right].buttons&ButtonRightThumb)!=0,stats_.armed[0]&&stats_.armed[1],now);
    const bool pause=SystemPause(frame,now,gesture.options);
    if(pause) {
        // Escape must also work while our E/Space list owns the input.
        // Release the native selection key before pausing; held opening
        // buttons cannot immediately re-enter the invisible/stale list.
        list_=List::None;listConfirmReady_=false;
        contextBlocked_[0]=contextBlocked_[1]=true;
        bool desired[ActionCount]{};desired[Index(Action::Pause)]=true;
        const bool empty[MenuActionCount]{};SetOutputs(desired,empty);return;
    }
    const auto& left=frame.hands[Hands::Left];
    if(!(left.buttons&ButtonX))contextBlocked_[0]=false;
    if(!(left.buttons&ButtonY))contextBlocked_[1]=false;
    const List list=!stats_.armed[Hands::Left]?List::None:
        !config_.nativeActionMenu&&(left.buttons&ButtonX)&&!contextBlocked_[0]?List::Use:
        !config_.nativeActionMenu&&(!config_.gripOnlyPickup||gates.nativeContextPickup)&&(left.buttons&ButtonY)&&!contextBlocked_[1]?List::Pickup:List::None;
    if(TickList(frame,list,now,gates.physicalCrouch))return;
    const bool throwing=gates.nativeThrow&&stats_.armed[Hands::Left]&&
        Threshold(actionState_[Index(Action::Throw)],frame.hands[Hands::Left].trigger,config_.triggerPress,config_.triggerRelease);
    if(throwing&&!nativeThrowPrevious_)throwStarted_=now;
    if(!throwing&&nativeThrowPrevious_){fireArmed_[Hands::Right]=false;fireState_[Hands::Right]=false;}
    nativeThrowPrevious_=throwing;actionState_[Index(Action::Throw)]=throwing;
    for(int hand=0;hand<2;++hand){
        if(!(gates.fireAllowedMask&(1u<<hand)))fireArmed_[hand]=false;
        else if(frame.hands[hand].trigger<=config_.triggerRelease)fireArmed_[hand]=true;
        fireState_[hand]=fireArmed_[hand]&&stats_.armed[hand]&&(hand==Hands::Right||config_.leftTriggerFire)&&
            Threshold(fireState_[hand],frame.hands[hand].trigger,config_.triggerPress,config_.triggerRelease);
        if(gates.nativeThrow&&(hand==Hands::Left||!throwing||now-throwStarted_<70))fireState_[hand]=false;
    }
    actionState_[Index(Action::Fire)]=fireState_[0]||fireState_[1];
    actionState_[Index(Action::Crouch)]=gates.physicalCrouch;
    if(stats_.armed[Hands::Left]) {
        const auto& left=frame.hands[Hands::Left];
        auto move=[&](Action action,float value) {
            const auto i=Index(action);actionState_[i]=Threshold(actionState_[i],value,config_.stickPress,config_.stickRelease);
        };
        move(Action::Forward,left.stick[1]);move(Action::Backward,-left.stick[1]);
        move(Action::Left,-left.stick[0]);move(Action::Right,left.stick[0]);
        const bool sprintDown=(left.buttons&ButtonLeftThumb)!=0;
        const bool sprintAllowed=!(frame.hands[Hands::Right].buttons&ButtonRightThumb)&&!gates.walkOnly;
        if(gates.walkOnly)sprintLatched_=false;
        if(config_.sprintToggle&&sprintAllowed&&sprintDown&&!sprintButtonDown_)sprintLatched_=!sprintLatched_;
        sprintButtonDown_=sprintDown;
        actionState_[Index(Action::Sprint)]=sprintAllowed&&(config_.sprintToggle?sprintLatched_:sprintDown);
        actionState_[Index(Action::Use)]=false;
        actionState_[Index(Action::Pickup)]=false;
    }
    if(stats_.armed[Hands::Right]) {
        const auto& right=frame.hands[Hands::Right];
        const bool crouchDown=(right.buttons&ButtonB)!=0;
        if(config_.crouchToggle&&crouchDown&&!crouchButtonDown_)crouchLatched_=!crouchLatched_;
        crouchButtonDown_=crouchDown;
        const bool crouched=config_.crouchToggle?crouchLatched_:crouchDown;
        actionState_[Index(Action::Crouch)]=actionState_[Index(Action::Crouch)]||crouched;
        if(config_.crouchToggle&&crouched){sprintLatched_=false;actionState_[Index(Action::Sprint)]=false;}
        const bool reloadDown=(right.buttons&ButtonA)!=0;
        if(reloadDown&&!reloadPrevious_){reloadEnd_=now+config_.pulseMs;reloadPulse_=true;}
        if(reloadPulse_&&static_cast<int32_t>(now-reloadEnd_)>=0)reloadPulse_=false;
        actionState_[Index(Action::Reload)]=reloadPulse_;reloadPrevious_=reloadDown;
        if(config_.nativeSnapTurn) {
            // The native camera/hand anchor applies exact degree steps. Never
            // duplicate them with sensitivity-dependent mouse counts.
            snapReady_=false;turnRemainder_[0]=turnRemainder_[1]=0;
        } else if(config_.snapTurn) {
            if(std::fabs(right.stick[0])<=config_.stickRelease)snapReady_=true;
            if(snapReady_ && std::fabs(right.stick[0])>=0.7f && config_.snapTurnCounts) {
                const int counts=right.stick[0]>0 ? config_.snapTurnCounts:-config_.snapTurnCounts;
                Send({Event::Kind::MouseMove,0,false,counts,0});snapReady_=false;
            }
        } else if(delta) {
            const float axes[2]{Axis(right.stick[0],config_.turnDeadzone),
                config_.turnVertical ? -Axis(right.stick[1],config_.turnDeadzone):0};
            int counts[2]{};
            for(size_t i=0;i<2;++i) {
                if(!axes[i]) {turnRemainder_[i]=0;continue;}
                const float motion=axes[i]*config_.turnCountsPerSecond*delta/1000.0f+turnRemainder_[i];
                counts[i]=static_cast<int>(motion);turnRemainder_[i]=motion-counts[i];
            }
            if(counts[0]||counts[1])Send({Event::Kind::MouseMove,0,false,counts[0],counts[1]});
        }
        // Physical following also works with snap turning. Manual stick axes
        // take priority, and no HMD motion is ever sent to menus/action lists.
        if(gates.gameplay&&!gates.inventory&&delta) {
            auto motion=[&](float value,float& remainder,bool manual) {
                if(manual||!std::isfinite(value)||std::fabs(value)<=.001f){remainder=0;return 0;}
                const float amount=std::clamp(value,-2.5f,2.5f)*config_.turnCountsPerSecond*delta/1000.f+remainder;
                const int counts=static_cast<int>(amount);remainder=amount-counts;return counts;
            };
            const int x=motion(gates.bodyTurn,bodyTurnRemainder_,!config_.nativeSnapTurn&&std::fabs(right.stick[0])>.15f);
            const int y=motion(gates.bodyPitch,bodyPitchRemainder_,config_.turnVertical&&std::fabs(right.stick[1])>.15f);
            if(x||y)Send({Event::Kind::MouseMove,0,false,x,y});
        }else bodyTurnRemainder_=bodyPitchRemainder_=0;
    }
    actionState_[Index(Action::Pause)]=pause;
    const bool emptyMenu[MenuActionCount]{};SetOutputs(actionState_,emptyMenu);
}

bool Engine::SystemPause(const Hands::TrackingFrame& frame,DWORD now,bool options) {
    if(!HandFresh(frame.hands[Hands::Left],now,false)){pauseReady_=pausePrevious_=pausePulse_=false;return false;}
    const bool down=(frame.hands[Hands::Left].buttons&ButtonMenu)!=0;
    if(!down)pauseReady_=true;
    if((pauseReady_&&down&&!pausePrevious_)||options){pauseEnd_=now+config_.pulseMs;pausePulse_=true;}
    if(pausePulse_&&static_cast<int32_t>(now-pauseEnd_)>=0)pausePulse_=false;
    pausePrevious_=down;return pausePulse_;
}
bool Engine::TickList(const Hands::TrackingFrame& frame,List list,DWORD now,bool physicalCrouch) {
    if(list!=list_){list_=list;listDirection_=0;listRepeatAt_=0;listConfirmReady_=false;}
    if(list==List::None)return false;
    const auto& right=frame.hands[Hands::Right];
    const bool neutral=!(right.buttons&ButtonA)&&right.trigger<=config_.triggerRelease;
    if(stats_.armed[Hands::Right]&&neutral)listConfirmReady_=true;
    bool desired[ActionCount]{};
    const bool nativeConfirm=stats_.armed[Hands::Right]&&listConfirmReady_&&
        ((right.buttons&ButtonA)||right.trigger>=config_.triggerPress);
    if(nativeConfirm){
        // Glacier commits the highlighted action on release of E/Space.
        // Consume the opening button until release; a held X/Y cannot reopen.
        contextBlocked_[list==List::Use?0:1]=true;
        if(frame.hands[Hands::Left].buttons&ButtonX)contextBlocked_[0]=true;
        if(frame.hands[Hands::Left].buttons&ButtonY)contextBlocked_[1]=true;
        list_=List::None;listConfirmReady_=false;
    }else{
        const auto action=list==List::Use?Action::Use:Action::Pickup;
        desired[Index(action)]=true;
        if(stats_.armed[Hands::Right]){
            const float axis=right.stick[1];
            const float threshold=listDirection_?config_.stickRelease:.65f;
            const int direction=axis>threshold?1:axis<-threshold?-1:0;
            if(direction&&(direction!=listDirection_||static_cast<int32_t>(now-listRepeatAt_)>=0)){
                if(Send({Event::Kind::MouseWheel,0,false,0,direction*WHEEL_DELTA}))
                    listRepeatAt_=now+(direction!=listDirection_?config_.menuRepeatDelayMs:config_.menuRepeatIntervalMs);
            }
            listDirection_=direction;
        }
    }
    for(size_t i=0;i<ActionCount;++i)actionState_[i]=desired[i];
    actionState_[Index(Action::Crouch)]=physicalCrouch;
    fireState_[0]=fireState_[1]=fireArmed_[0]=fireArmed_[1]=false;
    nativeThrowPrevious_=false;throwStarted_=0;
    reloadPrevious_=(right.buttons&ButtonA)!=0;reloadPulse_=false;
    turnRemainder_[0]=turnRemainder_[1]=bodyTurnRemainder_=bodyPitchRemainder_=0;
    const bool empty[MenuActionCount]{};SetOutputs(actionState_,empty);return true;
}
void Engine::TickMap(const Hands::TrackingFrame& frame,DWORD now,DWORD delta,bool pause){
    bool desired[MenuActionCount]{},empty[ActionCount]{};
    desired[Index(MenuAction::MapClose)]=pause;
    if(stats_.armed[Hands::Right]){
        const auto& hand=frame.hands[Hands::Right];
        desired[Index(MenuAction::Click)]=(hand.buttons&ButtonA)!=0||hand.trigger>=config_.triggerPress;
        desired[Index(MenuAction::MapClose)]|=(hand.buttons&ButtonB)!=0;
        const int direction=hand.stick[1]>.65f?1:hand.stick[1]<-.65f?-1:0;
        if(direction&&(direction!=mapFloorDirection_||static_cast<int32_t>(now-mapFloorAt_)>=0)){
            Send({Event::Kind::MouseWheel,0,false,0,direction*WHEEL_DELTA});mapFloorAt_=now+config_.menuRepeatDelayMs;
        }
        mapFloorDirection_=direction;
    }
    if(stats_.armed[Hands::Left]){
        const auto& hand=frame.hands[Hands::Left];
        desired[Index(MenuAction::ZoomOut)]=(hand.buttons&ButtonX)!=0||hand.trigger>=config_.triggerPress;
        desired[Index(MenuAction::MapClose)]|=(hand.buttons&ButtonY)!=0;
        if(delta){const int x=int(Axis(hand.stick[0],config_.turnDeadzone)*config_.menuCursorCountsPerSecond*delta/1000.f);
            const int y=int(-Axis(hand.stick[1],config_.turnDeadzone)*config_.menuCursorCountsPerSecond*delta/1000.f);
            if(x||y)Send({Event::Kind::MouseMove,0,false,x,y});}
    }
    SetOutputs(empty,desired);
}
void Engine::TickMenu(const Hands::TrackingFrame& frame,DWORD now,DWORD delta,bool systemPause) {
    constexpr DWORD releaseMs=30;
    if(menuPulseDirection_>=0&&menuState_[menuPulseDirection_]&&static_cast<int32_t>(now-menuDirectionPulseEnd_)>=0)
        menuDirectionReleaseAt_=now+releaseMs;
    for(size_t i=0;i<4;++i)menuState_[i]=false;
    if(stats_.armed[Hands::Left]) {
        const auto& left=frame.hands[Hands::Left];
        const float x=left.stick[0],y=left.stick[1];
        int direction=-1;
        // Select one cardinal direction; a diagonal cannot skip both row and
        // column. Keep the old direction through the release dead zone.
        const float threshold=menuDirection_>=0?config_.stickRelease:config_.stickPress;
        if(std::max(std::fabs(x),std::fabs(y))>=threshold) {
            if(std::fabs(y)>=std::fabs(x))direction=y>=0?0:1;
            else direction=x>=0?3:2;
        }
        const DWORD navPulseMs=std::min(config_.pulseMs,config_.menuRepeatIntervalMs-releaseMs);
        const bool released=menuPulseDirection_<0||static_cast<int32_t>(now-menuDirectionReleaseAt_)>=0;
        const auto startPulse=[&](int key){
            menuPulseDirection_=key;menuDirectionPulseEnd_=now+navPulseMs;
            menuDirectionReleaseAt_=menuDirectionPulseEnd_+releaseMs;menuTapQueued_=false;
        };
        if(direction!=menuDirection_) {
            menuDirection_=direction;
            if(direction>=0) {
                if(direction==menuPulseDirection_&&!released)menuTapQueued_=true;
                else startPulse(direction);
                menuRepeatAt_=now+config_.menuRepeatDelayMs;
            }
        }
        // Returning to neutral stops autorepeat but must not truncate the key
        // pulse before the native menu can poll it. Leave a key-up interval
        // before delivering another tap in the same direction.
        if(released&&menuTapQueued_)startPulse(menuPulseDirection_);
        else if(released&&direction>=0&&static_cast<int32_t>(now-menuRepeatAt_)>=0) {
            startPulse(direction);
            // Do not catch up missed repetitions after a stall.
            menuRepeatAt_=now+config_.menuRepeatIntervalMs;
        }
        if(menuPulseDirection_>=0&&static_cast<int32_t>(now-menuDirectionPulseEnd_)<0)menuState_[menuPulseDirection_]=true;
    }
    for(size_t i=0;i<2;++i)menuState_[Index(MenuAction::Confirm)+i]=false;
    for(int hand=0;hand<2;++hand) {
        if(!stats_.armed[hand])continue;
        const auto& controller=frame.hands[hand];
        const uint32_t buttons[2]{hand==Hands::Right?ButtonA:ButtonX,hand==Hands::Right?ButtonB:ButtonY};
        for(size_t i=0;i<2;++i) {
            const bool down=(controller.buttons&buttons[i])!=0;
            if(down&&!menuPrevious_[hand][i]) {menuPulseEnd_[hand][i]=now+config_.pulseMs;menuPulseActive_[hand][i]=true;}
            if(menuPulseActive_[hand][i]&&static_cast<int32_t>(now-menuPulseEnd_[hand][i])>=0)menuPulseActive_[hand][i]=false;
            menuPrevious_[hand][i]=down;
            menuState_[Index(MenuAction::Confirm)+i]|=menuPulseActive_[hand][i];
        }
    }
    // Space advances result/newspaper screens that don't accept Enter. Keep it
    // on X rather than sending two confirmations into every ordinary menu.
    menuState_[Index(MenuAction::Skip)]=menuPulseActive_[Hands::Left][0];
    menuState_[Index(MenuAction::Confirm)]=menuPulseActive_[Hands::Right][0];
    menuState_[Index(MenuAction::Back)]|=systemPause;
    if(stats_.armed[Hands::Right]) {
        const auto& right=frame.hands[Hands::Right];
        auto& click=menuState_[Index(MenuAction::Click)];
        click=Threshold(click,right.trigger,config_.triggerPress,config_.triggerRelease);
        if(delta) {
            const float axes[2]{Axis(right.stick[0],config_.turnDeadzone),-Axis(right.stick[1],config_.turnDeadzone)};
            int counts[2]{};
            for(size_t i=0;i<2;++i) {
                if(!axes[i]) {turnRemainder_[i]=0;continue;}
                const float motion=axes[i]*config_.menuCursorCountsPerSecond*delta/1000.0f+turnRemainder_[i];
                counts[i]=static_cast<int>(motion);turnRemainder_[i]=motion-counts[i];
            }
            if(counts[0]||counts[1])Send({Event::Kind::MouseMove,0,false,counts[0],counts[1]});
        }
    }
    const bool empty[ActionCount]{};SetOutputs(empty,menuState_);
}

struct Win32Sink::Impl {
    static Impl* active;
    HHOOK keyboard=nullptr,mouse=nullptr;
    bool physical[MouseMiddle+1]{};
    DWORD error=0,thread=0,focusPid=0;
    static LRESULT CALLBACK KeyboardHook(int code,WPARAM message,LPARAM data) {
        if(code>=0 && active) {
            const auto* event=reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
            if(!(event->flags&LLKHF_INJECTED) && event->scanCode && event->scanCode<=0xff) {
                const Code key=static_cast<Code>(event->scanCode|((event->flags&LLKHF_EXTENDED)?0x100:0));
                if(message==WM_KEYDOWN||message==WM_SYSKEYDOWN)active->physical[key]=true;
                else if(message==WM_KEYUP||message==WM_SYSKEYUP)active->physical[key]=false;
            }
        }
        return CallNextHookEx(nullptr,code,message,data);
    }
    static LRESULT CALLBACK MouseHook(int code,WPARAM message,LPARAM data) {
        if(code>=0 && active) {
            const auto* event=reinterpret_cast<const MSLLHOOKSTRUCT*>(data);
            if(!(event->flags&LLMHF_INJECTED)) {
                switch(message) {
                case WM_LBUTTONDOWN:active->physical[MouseLeft]=true;break;
                case WM_LBUTTONUP:active->physical[MouseLeft]=false;break;
                case WM_RBUTTONDOWN:active->physical[MouseRight]=true;break;
                case WM_RBUTTONUP:active->physical[MouseRight]=false;break;
                case WM_MBUTTONDOWN:active->physical[MouseMiddle]=true;break;
                case WM_MBUTTONUP:active->physical[MouseMiddle]=false;break;
                default:break;
                }
            }
        }
        return CallNextHookEx(nullptr,code,message,data);
    }
};
Win32Sink::Impl* Win32Sink::Impl::active=nullptr;
Win32Sink::Win32Sink(DWORD focusPid):impl_(new(std::nothrow)Impl) {if(impl_)impl_->focusPid=focusPid;}
Win32Sink::~Win32Sink() {
    if(!impl_)return;
    if(impl_->keyboard)UnhookWindowsHookEx(impl_->keyboard);
    if(impl_->mouse)UnhookWindowsHookEx(impl_->mouse);
    if(Impl::active==impl_)Impl::active=nullptr;
    delete impl_;
}
bool Win32Sink::Initialize() {
    if(!impl_)return false;
    if(Ready())return impl_->thread==GetCurrentThreadId();
    if(Impl::active && Impl::active!=impl_) {impl_->error=ERROR_ALREADY_EXISTS;return false;}
    MSG message{};PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE);
    for(Code scan=1;scan<=0x1ff;++scan) {
        const UINT native=(scan&0xff)|((scan&0x100)?0xe000:0);
        const UINT vk=MapVirtualKeyW(native,MAPVK_VSC_TO_VK_EX);
        impl_->physical[scan]=vk && (GetAsyncKeyState(static_cast<int>(vk))&0x8000)!=0;
    }
    impl_->physical[MouseLeft]=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
    impl_->physical[MouseRight]=(GetAsyncKeyState(VK_RBUTTON)&0x8000)!=0;
    impl_->physical[MouseMiddle]=(GetAsyncKeyState(VK_MBUTTON)&0x8000)!=0;
    HMODULE module=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&Impl::KeyboardHook),&module)) {impl_->error=GetLastError();return false;}
    Impl::active=impl_;impl_->thread=GetCurrentThreadId();
    impl_->keyboard=SetWindowsHookExW(WH_KEYBOARD_LL,&Impl::KeyboardHook,module,0);
    if(impl_->keyboard)impl_->mouse=SetWindowsHookExW(WH_MOUSE_LL,&Impl::MouseHook,module,0);
    if(!impl_->keyboard||!impl_->mouse) {
        impl_->error=GetLastError();
        if(impl_->keyboard)UnhookWindowsHookEx(impl_->keyboard);
        if(impl_->mouse)UnhookWindowsHookEx(impl_->mouse);
        impl_->keyboard=impl_->mouse=nullptr;Impl::active=nullptr;return false;
    }
    impl_->error=0;return true;
}
bool Win32Sink::Ready() const {return impl_ && impl_->keyboard && impl_->mouse;}
void Win32Sink::Poll() {
    if(!Ready()||impl_->thread!=GetCurrentThreadId())return;
    MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {
        if(message.message==WM_QUIT)continue;
        TranslateMessage(&message);DispatchMessageW(&message);
    }
}
bool Win32Sink::PhysicalDown(Code code) const {
    return impl_ && code<=MouseMiddle && impl_->physical[code];
}
bool EncodeEvent(const Event& event,INPUT& input) {
    input={};
    if(event.kind==Event::Kind::MouseMove) {
        if(event.x<-2000||event.x>2000||event.y<-2000||event.y>2000)return false;
        input.type=INPUT_MOUSE;input.mi.dx=event.x;input.mi.dy=event.y;
        input.mi.dwFlags=MOUSEEVENTF_MOVE;input.mi.dwExtraInfo=InjectionTag;
    } else if(event.kind==Event::Kind::MouseWheel){
        if(event.x||!event.y||event.y<-120||event.y>120)return false;
        input.type=INPUT_MOUSE;input.mi.mouseData=static_cast<DWORD>(event.y);
        input.mi.dwFlags=MOUSEEVENTF_WHEEL;input.mi.dwExtraInfo=InjectionTag;
    } else if(event.code>=MouseLeft && event.code<=MouseMiddle) {
        const DWORD down[]{MOUSEEVENTF_LEFTDOWN,MOUSEEVENTF_RIGHTDOWN,MOUSEEVENTF_MIDDLEDOWN};
        const DWORD up[]{MOUSEEVENTF_LEFTUP,MOUSEEVENTF_RIGHTUP,MOUSEEVENTF_MIDDLEUP};
        input.type=INPUT_MOUSE;input.mi.dwFlags=event.down?down[event.code-MouseLeft]:up[event.code-MouseLeft];
        input.mi.dwExtraInfo=InjectionTag;
    } else {
        if(!event.code||!ValidCode(event.code))return false;
        input.type=INPUT_KEYBOARD;input.ki.wScan=event.code&0xff;
        input.ki.dwFlags=KEYEVENTF_SCANCODE|((event.code&0x100)?KEYEVENTF_EXTENDEDKEY:0)|
            (event.down?0:KEYEVENTF_KEYUP);input.ki.dwExtraInfo=InjectionTag;
    }
    return true;
}
bool Win32Sink::Emit(const Event& event) {
    if(!Ready()||impl_->thread!=GetCurrentThreadId())return false;
    // Recheck at the point of sending as focus can change after the engine's
    // gate. Key/button releases remain allowed to clear only our owned holds.
    if(event.kind!=Event::Kind::Digital || event.down) {
        DWORD focusedPid=0;GetWindowThreadProcessId(GetForegroundWindow(),&focusedPid);
        if(focusedPid!=impl_->focusPid) {impl_->error=ERROR_ACCESS_DENIED;return false;}
    }
    INPUT input{};
    if(!EncodeEvent(event,input)) {impl_->error=ERROR_INVALID_PARAMETER;return false;}
    SetLastError(0);if(SendInput(1,&input,sizeof(input))!=1) {impl_->error=GetLastError();return false;}
    impl_->error=0;return true;
}
DWORD Win32Sink::Error() const {return impl_?impl_->error:ERROR_NOT_ENOUGH_MEMORY;}

} // namespace HandsInput
