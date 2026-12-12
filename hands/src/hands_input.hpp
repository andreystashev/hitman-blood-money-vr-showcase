#pragma once
#include "hands_tracking.hpp"
#include "../../src/controller_gestures.hpp"
#include <cstddef>
#include <cstdint>

// Controller controls feed the normal keyboard/mouse path. This does not
// change the weapon's native shot direction to the tracked controller ray.
namespace HandsInput {

using Code = uint16_t;
constexpr Code Disabled = 0;
constexpr Code MouseLeft = 0x201;
constexpr Code MouseRight = 0x202;
constexpr Code MouseMiddle = 0x203;
// Keyboard codes are hardware scan codes; bit 8 marks an E0 extended key.
enum class Action : uint8_t {
    Forward, Backward, Left, Right, Fire, Reload, Crouch, Sprint,
    Use, Pickup, ReservedHolster, ReservedInventory, Pause, Throw, Count // Keep the input IPC bit positions.
};
constexpr size_t ActionCount = static_cast<size_t>(Action::Count);
enum class MenuAction : uint8_t { Up, Down, Left, Right, Confirm, Back, Click, Skip, ZoomOut, MapClose, Count };
constexpr size_t MenuActionCount = static_cast<size_t>(MenuAction::Count);

struct Config {
    bool enabled = true;
    bool leftTriggerFire = false;
    bool gripOnlyPickup = false; // Standalone legacy encoder; launcher defaults to physical pickup.
    bool nativeActionMenu = false; // The in-process VR list owns X; never synthesize desktop E.
    bool sprintToggle = false;
    bool crouchToggle = false;
    float stickPress = 0.35f;
    float stickRelease = 0.25f;
    float triggerPress = 0.65f;
    float triggerRelease = 0.45f;
    float gripPress = 0.70f;
    float gripRelease = 0.50f;
    float turnDeadzone = 0.25f;
    float turnCountsPerSecond = 1100.0f;
    bool turnVertical = false;
    bool snapTurn = false;
    bool nativeSnapTurn = false; // Shared in-game angular reference owns horizontal turning.
    int snapTurnCounts = 400;
    DWORD pulseMs = 70;
    float menuCursorCountsPerSecond = 900.0f;
    DWORD menuRepeatDelayMs = 350;
    DWORD menuRepeatIntervalMs = 150;
    Code bindings[ActionCount] {
        0x11, 0x1f, 0x1e, 0x20, MouseLeft, 0x13, 0x1d, 0x2a,
        0x12, 0x39, Disabled, Disabled, 0x01, 0x22
    };
};

// [Input] section in hands.ini. Keys are documented by ActionName, e.g.
// KeyReload=R, KeySprint=LSHIFT, KeyFire=LMB. "NONE" disables a binding;
// numeric values are hardware scan codes (0x100 adds the E0 flag).
void LoadConfig(const wchar_t* iniPath, Config& out);
const char* ActionName(Action action);
bool ParseCode(const wchar_t* text, Code& out);

struct Gates {
    bool enabled = false;
    bool focused = false;
    bool gameplay = false;
    bool menu = false;
    bool cutscene = false;
    unsigned fireAllowedMask=3;
    bool inventory=false; // Keep a controller-owned native action/pickup list open.
    float bodyTurn=0; // Native horizontal follow command, separate from stick/menu input.
    float bodyPitch=0; // Native camera pitch for visibility; render pose stays HMD-owned.
    bool physicalCrouch=false; // Applied only after neutral arming, never encoded as a held Touch button.
    bool nativeThrow=false; // Left trigger holds G; right trigger confirms native LMB throw.
    bool requiemWake=false; // Native wake-button scene; suppress movement, fire and menu actions.
    bool walkOnly=false;
    bool nativeContextPickup=false; // Validated native Y action, including non-item mission commands.
    bool map=false;
};
struct Event {
    enum class Kind : uint8_t { Digital, MouseMove, MouseWheel } kind = Kind::Digital;
    Code code = Disabled;
    bool down = false;
    int x = 0, y = 0;
};
// Pure encoder used by the native sink and tests; does not send OS input.
bool EncodeEvent(const Event& event, INPUT& out);
class Sink {
public:
    virtual ~Sink() = default;
    virtual bool Ready() const = 0;
    virtual void Poll() {}
    virtual bool PhysicalDown(Code code) const = 0;
    virtual bool Emit(const Event& event) = 0;
};

struct Stats {
    unsigned long events = 0;
    unsigned long failures = 0;
    unsigned long gatedTicks = 0;
    unsigned long mouseSteps = 0;
    unsigned long releasesPreservingPhysical = 0;
    bool armed[2]{};
    bool held[ActionCount]{};
    bool menuActive = false;
    uint32_t menuHeldMask = 0;
};

// Own and tick on one worker thread. Releasing only changes controls that this
// engine pressed, and preserves a simultaneous physical keyboard/mouse hold.
class Engine {
public:
    Engine(Sink& sink, const Config& config = Config{});
    ~Engine();
    void Tick(const Hands::TrackingFrame& frame, const Gates& gates, DWORD now);
    void ReleaseAll();
    const Stats& Status() const { return stats_; }
private:
    struct Slot { Code code = 0; bool owned = false; bool physical = false; };
    Sink& sink_;
    Config config_;
    Stats stats_{};
    Slot slots_[ActionCount+MenuActionCount]{};
    size_t slotCount_ = 0;
    Code outputCodes_[ActionCount+MenuActionCount]{};
    bool actionState_[ActionCount]{};
    bool fireState_[2]{};
    bool fireArmed_[2]{};
    bool menuState_[MenuActionCount]{};
    bool menuPrevious_[2][2]{};
    bool menuPulseActive_[2][2]{};
    DWORD menuPulseEnd_[2][2]{};
    int menuDirection_ = -1, menuPulseDirection_ = -1;
    DWORD menuDirectionPulseEnd_ = 0, menuDirectionReleaseAt_ = 0, menuRepeatAt_ = 0;
    bool menuTapQueued_ = false;
    enum class Mode : uint8_t { None, Gameplay, Menu, Cutscene, Recovery, Requiem, Map };
    ControllerGestures::Engine gestures_;
    bool pauseReady_=false,pausePrevious_=false,pausePulse_=false;DWORD pauseEnd_=0;
    Mode mode_ = Mode::None;
    bool reloadPrevious_=false,reloadPulse_=false;
    DWORD reloadEnd_=0;
    DWORD lastTick_ = 0;
    bool hasTick_ = false;
    float turnRemainder_[2]{};
    float bodyTurnRemainder_=0,bodyPitchRemainder_=0;
    bool snapReady_ = false;
    bool sprintLatched_=false,sprintButtonDown_=false;
    bool crouchLatched_=false,crouchButtonDown_=false;
    int mapFloorDirection_=0;DWORD mapFloorAt_=0;
    enum class List : uint8_t { None, Use, Pickup };
    List list_=List::None;
    bool contextBlocked_[2]{},listConfirmReady_=false;
    bool nativeThrowPrevious_=false;DWORD throwStarted_=0;
    int listDirection_=0;DWORD listRepeatAt_=0;
    bool Send(const Event& event);
    void SetOutputs(const bool desired[ActionCount], const bool menuDesired[MenuActionCount]);
    void ResetHand(int hand);
    bool SystemPause(const Hands::TrackingFrame& frame,DWORD now,bool options=false);
    bool TickList(const Hands::TrackingFrame& frame,List list,DWORD now,bool physicalCrouch);
    void TickMap(const Hands::TrackingFrame& frame,DWORD now,DWORD delta,bool pause);
    void TickMenu(const Hands::TrackingFrame& frame, DWORD now, DWORD delta,bool systemPause);
};

// Installs passive low-level hooks on this worker thread solely to distinguish
// physical holds from our tagged synthetic events. Poll pumps this thread's
// message queue. Fail closed if hooks are unavailable; do not use from DllMain.
class Win32Sink : public Sink {
public:
    explicit Win32Sink(DWORD focusPid = GetCurrentProcessId());
    ~Win32Sink() override;
    bool Initialize();
    bool Ready() const override;
    void Poll() override;
    bool PhysicalDown(Code code) const override;
    bool Emit(const Event& event) override;
    DWORD Error() const;
private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace HandsInput
