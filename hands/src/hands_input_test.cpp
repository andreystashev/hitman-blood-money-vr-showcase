#include "hands_input_fixture.hpp"
#include "../../src/native_map_input.hpp"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <limits>
#include <vector>

namespace {
using namespace HandsInputFixture;
void CrouchToggle(){
    MockSink sink;HandsInput::Config c;c.crouchToggle=true;c.sprintToggle=true;HandsInput::Engine engine(sink,c);Arm(engine);
    auto f=Frame(110);f.hands[1].buttons=2;engine.Tick(f,Active,110);
    Check(sink.down[0x1d],"B starts toggled sneak");
    engine.Tick(Frame(120),Active,120);Check(sink.down[0x1d],"sneak survives B release");
    f=Frame(130);f.hands[0].buttons=0x400;engine.Tick(f,Active,130);Check(!sink.down[0x2a],"sneak cannot latch simultaneous sprint");
    f=Frame(140);f.hands[1].buttons=2;engine.Tick(f,Active,140);Check(!sink.down[0x1d],"second B stops sneak");
    engine.Tick(Frame(150),Active,150);f=Frame(160);f.hands[1].buttons=2;engine.Tick(f,Active,160);
    engine.Tick(f,Menu,161);Check(!sink.down[0x1d],"opening a menu clears sneak latch");
}
void SprintModes(){
    for(bool toggle:{false,true}){
        MockSink sink;HandsInput::Config c;c.sprintToggle=toggle;HandsInput::Engine engine(sink,c);Arm(engine);
        auto press=Frame(110);press.hands[0].buttons=0x400;engine.Tick(press,Active,110);
        Check(sink.down[0x2a],"stick click starts sprint");
        press=Frame(120);press.hands[0].buttons=0x400;engine.Tick(press,Active,120);
        Check(sink.down[0x2a],"holding click does not toggle repeatedly");
        engine.Tick(Frame(130),Active,130);Check(sink.down[0x2a]==toggle,"toggle persists after release; hold mode stops");
        press=Frame(140);press.hands[0].buttons=0x400;engine.Tick(press,Active,140);
        Check(sink.down[0x2a]!=toggle,"next press stops toggled sprint");
        engine.Tick(Frame(150),Active,150);
        press=Frame(160);press.hands[0].buttons=0x400;engine.Tick(press,Active,160);
        auto walk=Active;walk.walkOnly=true;engine.Tick(Frame(170),walk,170);
        Check(!sink.down[0x2a],"body/hostage walk-only cancels sprint latch");
        engine.Tick(Frame(180),Active,180);Check(!sink.down[0x2a],"releasing body does not resume sprint automatically");
        press=Frame(190);press.hands[0].buttons=0x400;press.hands[1].buttons=4;engine.Tick(press,Active,190);
        press=Frame(200);press.hands[0].buttons=0x400;engine.Tick(press,Active,200);
        Check(sink.down[0x2a]==!toggle,"releasing options chord cannot create a new toggle edge");
        auto focus=Active;focus.focused=false;engine.Tick(Frame(210),focus,210);
        engine.Tick(Frame(220),Active,220);Check(!sink.down[0x2a],"focus loss resets sprint latch");
    }
}

void RequiemControls(){
    MockSink sink;HandsInput::Engine engine(sink);auto gates=Active;
    gates.gameplay=false;gates.cutscene=true;gates.requiemWake=true;
    engine.Tick(Frame(100),gates,100);
    auto frame=Frame(110);frame.hands[0].stick[1]=1;frame.hands[1].stick[0]=1;
    frame.hands[1].trigger=1;frame.hands[1].buttons=3;frame.hands[1].grip=1;
    engine.Tick(frame,gates,110);
    Check(sink.events.empty(),"native wake button A emits no keyboard movement, reload, fire or cinematic skip");
    frame=Frame(120);frame.hands[1].buttons=1;engine.Tick(frame,gates,120);
    Check(sink.events.empty(),"A is reserved for the in-game wake request");
    gates.requiemWake=false;gates.cutscene=false;gates.gameplay=true;engine.Tick(frame,gates,130);
    Check(!sink.down[0x13]&&!sink.down[HandsInput::MouseLeft],"held wake A cannot become reload after getting up");
    engine.Tick(Frame(140),gates,140);frame=Frame(150);frame.hands[1].buttons=1;engine.Tick(frame,gates,150);
    Check(sink.down[0x13],"A reloads normally after a fresh release in gameplay");
}
void BasicControls() {
    MockSink sink;HandsInput::Engine engine(sink);Arm(engine);
    auto frame=Frame();frame.hands[1].trigger=0.9f;frame.hands[1].buttons=3;
    frame.hands[1].grip=0.9f;frame.hands[0].stick[0]=-0.9f;frame.hands[0].stick[1]=0.9f;
    frame.hands[0].buttons=0x400;engine.Tick(frame,Active,105);
    Check(sink.down[HandsInput::MouseLeft],"right trigger fires through LMB");
    Check(sink.down[0x13],"A reloads through R");Check(sink.down[0x1d],"B holds crouch");
    Check(sink.down[0x2a],"left thumb click holds sprint");
    Check(!sink.down[HandsInput::MouseRight],"right grip is reserved for physical item ownership");
    Check(sink.down[0x11]&&sink.down[0x1e]&&!sink.down[0x20],"left stick forward-left diagonal uses WASD");
    engine.Tick(Frame(110),Active,110);
    Check(!sink.down[HandsInput::MouseLeft]&&!sink.down[0x11],"releasing controls releases owned fire/walk");
    Check(sink.down[0x13],"reload stays pressed long enough for game polling");
    engine.Tick(Frame(176),Active,176);Check(!sink.down[0x13],"reload pulse ends at bounded timeout");
}
void NativeThrowControls(){
    MockSink sink;HandsInput::Config config{};config.leftTriggerFire=true;
    HandsInput::Engine engine(sink,config);Arm(engine);
    auto gates=Active;gates.nativeThrow=true;gates.fireAllowedMask=2;
    auto frame=Frame(110);frame.hands[0].trigger=1;frame.hands[1].trigger=1;
    engine.Tick(frame,gates,110);
    Check(sink.down[0x22]&&!sink.down[HandsInput::MouseLeft],"throw G precedes LMB; offhand trigger never fires during charge");
    frame=Frame(185);frame.hands[0].trigger=1;frame.hands[1].trigger=1;engine.Tick(frame,gates,185);
    Check(sink.down[0x22]&&sink.down[HandsInput::MouseLeft],"right trigger confirms charged native throw");
    frame=Frame(190);frame.hands[1].trigger=1;gates.nativeThrow=false;engine.Tick(frame,gates,190);
    Check(!sink.down[0x22]&&!sink.down[HandsInput::MouseLeft],"charge exit cannot become a shot with the same held trigger");
    frame=Frame(195);engine.Tick(frame,gates,195);frame=Frame(200);frame.hands[1].trigger=1;engine.Tick(frame,gates,200);
    Check(sink.down[HandsInput::MouseLeft],"real neutral rearms normal fire after throw");
    frame=Frame(210);frame.hands[0].trigger=1;gates.nativeThrow=true;engine.Tick(frame,gates,210);
    engine.Tick(frame,{true,false,true},211);
    Check(!sink.down[0x22]&&!sink.down[HandsInput::MouseLeft],"focus loss releases native throw/fire");
}
void HysteresisAndPulses() {
    MockSink sink;HandsInput::Engine engine(sink);Arm(engine);
    auto frame=Frame();frame.hands[1].trigger=0.64f;frame.hands[0].stick[1]=0.34f;
    engine.Tick(frame,Active,101);Check(sink.events.empty(),"subthreshold controls do not press");
    frame.hands[1].trigger=0.66f;frame.hands[0].stick[1]=0.36f;engine.Tick(frame,Active,102);
    frame.hands[1].trigger=0.5f;frame.hands[0].stick[1]=0.3f;engine.Tick(frame,Active,103);
    Check(sink.down[HandsInput::MouseLeft]&&sink.down[0x11],"hysteresis preserves control between thresholds");
    frame.hands[1].trigger=0.44f;frame.hands[0].stick[1]=0.24f;engine.Tick(frame,Active,104);
    Check(!sink.down[HandsInput::MouseLeft]&&!sink.down[0x11],"lower threshold releases");
    frame.hands[1].buttons=1;engine.Tick(frame,Active,105);
    engine.Tick(Frame(176),Active,176);frame=Frame(177);frame.hands[1].buttons=1;engine.Tick(frame,Active,177);
    Check(sink.DigitalCount(0x13,true)==2,"new A edge creates a fresh reload pulse");
    frame=Frame(300);frame.hands[1].buttons=1;engine.Tick(frame,Active,300);
    Check(!sink.down[0x13]&&!sink.down[0x17],"holding button cannot sustain or repeat tap actions");
}
void SafetyAndArming() {
    MockSink sink;HandsInput::Engine engine(sink);
    auto frame=Frame();frame.hands[1].trigger=1;frame.hands[0].stick[1]=1;
    engine.Tick(frame,Active,100);Check(sink.events.empty(),"initially held controls require neutral before enabling");
    Arm(engine,101);frame=Frame(102);frame.hands[1].trigger=1;frame.hands[0].stick[1]=1;
    engine.Tick(frame,Active,102);Check(sink.down[HandsInput::MouseLeft]&&sink.down[0x11],"neutral enables both hands");
    frame.hands[1].inputValid=false;engine.Tick(frame,Active,103);
    Check(!sink.down[HandsInput::MouseLeft]&&sink.down[0x11],"one lost hand releases only its controls");
    frame.hands[1].inputValid=true;engine.Tick(frame,Active,104);
    Check(!sink.down[HandsInput::MouseLeft],"tracking recovery cannot refire while trigger held");
    engine.Tick(frame,{true,false,true},105);Check(!sink.down[0x11],"focus loss releases held movement");
    engine.Tick(frame,Active,106);Check(sink.events.size()==4,"focus recovery waits for neutral");
    Arm(engine,107);frame=Frame(108);frame.hands[1].trigger=1;engine.Tick(frame,Active,108);
    engine.Tick(frame,{true,true,false},109);Check(!sink.down[HandsInput::MouseLeft],"menus/pause/cutscene gate releases fire");
    Arm(engine,110);frame=Frame(111);frame.hands[1].trigger=1;engine.Tick(frame,Active,111);
    frame.mounted=false;engine.Tick(frame,Active,112);Check(!sink.down[HandsInput::MouseLeft],"unmounted headset releases fire");
    Arm(engine,113);frame=Frame(114);frame.hands[1].trigger=1;engine.Tick(frame,Active,114);
    engine.Tick(frame,Active,215);Check(!sink.down[HandsInput::MouseLeft],"stale frame releases controls at 101 ms");
    Arm(engine,216);frame=Frame(217);frame.hands[1].trigger=std::numeric_limits<float>::quiet_NaN();
    engine.Tick(frame,Active,217);Check(!engine.Status().armed[1],"nonfinite input rejects and disarms that hand");
    Check(sink.polls>0,"worker pumps physical input hooks each tick");
}
void IndependentHandTriggers() {
    MockSink sink;HandsInput::Config config{};config.leftTriggerFire=true;
    HandsInput::Engine engine(sink,config);Arm(engine);
    auto frame=Frame(101);frame.hands[Hands::Left].trigger=.9f;
    engine.Tick(frame,Active,101);
    Check(sink.down[HandsInput::MouseLeft]&&sink.DigitalCount(HandsInput::MouseLeft,true)==1,
        "optional left trigger presses one native LMB");
    frame=Frame(102);frame.hands[0].trigger=.9f;frame.hands[1].trigger=.9f;engine.Tick(frame,Active,102);
    Check(sink.DigitalCount(HandsInput::MouseLeft,true)==1,"two held triggers share one LMB without duplicate press");
    frame=Frame(103);frame.hands[0].trigger=.9f;engine.Tick(frame,Active,103);
    Check(sink.down[HandsInput::MouseLeft]&&sink.DigitalCount(HandsInput::MouseLeft,false)==0,
        "releasing right trigger preserves left-trigger LMB hold");
    frame=Frame(104);frame.hands[0].trigger=.50f;engine.Tick(frame,Active,104);
    Check(sink.down[HandsInput::MouseLeft],"left trigger retains independent release hysteresis");
    frame=Frame(105);frame.hands[0].trigger=.40f;engine.Tick(frame,Active,105);
    Check(!sink.down[HandsInput::MouseLeft]&&sink.DigitalCount(HandsInput::MouseLeft,false)==1,
        "last released trigger emits exactly one native LMB release");
    frame=Frame(106);frame.hands[0].trigger=.9f;frame.hands[1].trigger=.9f;engine.Tick(frame,Active,106);
    frame=Frame(107);frame.hands[0].trigger=.9f;frame.hands[0].inputValid=false;frame.hands[1].trigger=.9f;
    engine.Tick(frame,Active,107);
    Check(sink.down[HandsInput::MouseLeft]&&!engine.Status().armed[0],"lost left tracking disarms only left while right keeps firing");
    frame=Frame(108);frame.hands[0].trigger=.9f;engine.Tick(frame,Active,108);
    Check(!sink.down[HandsInput::MouseLeft],"untracked/recovered-held left trigger cannot create phantom fire");
    frame=Frame(109);engine.Tick(frame,Active,109);
    frame=Frame(110);frame.hands[0].trigger=.9f;engine.Tick(frame,Active,110);
    Check(sink.down[HandsInput::MouseLeft],"left trigger re-arms only after neutral");
    engine.Tick(frame,Menu,111);
    Check(!sink.down[HandsInput::MouseLeft]&&engine.Status().menuActive,"left gameplay fire does not become a menu click on transition");
    engine.Tick(Frame(112),Menu,112);
    frame=Frame(113);frame.hands[0].trigger=.9f;engine.Tick(frame,Menu,113);
    Check(!sink.down[HandsInput::MouseLeft],"optional left fire does not alter right-trigger-only menu click");
    frame=Frame(114);frame.hands[0].trigger=.9f;frame.hands[1].trigger=.9f;engine.Tick(frame,Menu,114);
    Check(sink.down[HandsInput::MouseLeft],"right trigger still clicks the native menu");
    engine.Tick(frame,Active,115);
    Check(!sink.down[HandsInput::MouseLeft],"held menu click and held left trigger cannot fire when returning to gameplay");
    MockSink legacySink;HandsInput::Engine legacy(legacySink);Arm(legacy);
    frame=Frame(101);frame.hands[0].trigger=1;legacy.Tick(frame,Active,101);
    Check(!legacySink.down[HandsInput::MouseLeft],"default controls retain right-trigger fire only");
}
void AimSuppressionRequiresRealNeutral() {
    MockSink sink;HandsInput::Config config{};config.leftTriggerFire=true;
    HandsInput::Engine engine(sink,config);
    auto suppressed=Frame(100);
    for(auto& hand:suppressed.hands) {hand.trigger=1;hand.inputValid=false;}
    engine.Tick(suppressed,Active,100);
    Check(sink.events.empty()&&!engine.Status().armed[0]&&!engine.Status().armed[1],
        "aim/calibration not ready preserves actual held triggers while invalidating input");
    auto recovered=Frame(101);for(auto& hand:recovered.hands)hand.trigger=1;
    engine.Tick(recovered,Active,101);engine.Tick(Frame(102),Active,102);
    Check(sink.events.empty()&&engine.Status().armed[0]&&engine.Status().armed[1],
        "aim recovery with held triggers cannot fire; real release arms both controllers");
    auto pressed=Frame(103);pressed.hands[Hands::Right].trigger=1;
    engine.Tick(pressed,Active,103);
    Check(sink.down[HandsInput::MouseLeft]&&sink.DigitalCount(HandsInput::MouseLeft,true)==1,
        "intentional right trigger after release fires normally");
    suppressed=Frame(104);for(auto& hand:suppressed.hands) {hand.trigger=1;hand.inputValid=false;}
    engine.Tick(suppressed,Active,104);
    Check(!sink.down[HandsInput::MouseLeft]&&sink.DigitalCount(HandsInput::MouseLeft,false)==1,
        "aim readiness loss releases synthetic fire immediately without editing raw triggers");
    recovered=Frame(105);for(auto& hand:recovered.hands)hand.trigger=1;
    engine.Tick(recovered,Active,105);
    recovered=Frame(140);for(auto& hand:recovered.hands)hand.trigger=1;
    engine.Tick(recovered,Active,140);
    Check(!sink.down[HandsInput::MouseLeft]&&sink.DigitalCount(HandsInput::MouseLeft,true)==1&&
        !engine.Status().armed[0]&&!engine.Status().armed[1],
        "returning aim readiness never refires either continuously held physical trigger");
    engine.Tick(Frame(141),Active,141);
    pressed=Frame(142);pressed.hands[Hands::Left].trigger=1;engine.Tick(pressed,Active,142);
    Check(sink.down[HandsInput::MouseLeft]&&sink.DigitalCount(HandsInput::MouseLeft,true)==2,
        "intentional left trigger fires after actual neutral recovery");
}
void PhysicalOwnership() {
    MockSink sink;sink.physical[0x11]=true;HandsInput::Engine engine(sink);Arm(engine);
    auto frame=Frame();frame.hands[0].stick[1]=1;engine.Tick(frame,Active,101);
    Check(sink.events.empty(),"controller does not take ownership of physical W hold");
    engine.ReleaseAll();Check(sink.events.empty(),"disable does not release physical-only W hold");
    sink.physical[0x11]=false;Arm(engine,102);frame=Frame(103);frame.hands[0].stick[1]=1;engine.Tick(frame,Active,103);
    sink.physical[0x11]=true;engine.Tick(frame,Active,104);engine.ReleaseAll();
    Check(sink.DigitalCount(0x11,false)==0,"controller release preserves keyboard press acquired during movement");
    Check(engine.Status().releasesPreservingPhysical==1,"physical-preservation diagnostic recorded");
    sink.physical[0x11]=false;sink.down[0x11]=false;Arm(engine,105);frame=Frame(106);frame.hands[0].stick[1]=1;
    engine.Tick(frame,Active,106);sink.physical[0x11]=true;engine.Tick(frame,Active,107);
    sink.physical[0x11]=false;sink.down[0x11]=false;engine.Tick(frame,Active,108);
    Check(sink.down[0x11],"physical W release reasserts controller movement still held");
    engine.ReleaseAll();Check(!sink.down[0x11],"owned reassertion has matching release");
}
void FailuresAndDuplicateBindings() {
    MockSink sink;HandsInput::Config config{};config.bindings[static_cast<size_t>(HandsInput::Action::Fire)]=0x11;
    HandsInput::Engine engine(sink,config);Arm(engine);auto frame=Frame();
    frame.hands[0].stick[1]=1;frame.hands[1].trigger=1;sink.failNext=1;engine.Tick(frame,Active,101);
    Check(!sink.down[0x11]&&engine.Status().failures==1,"failed down is not owned and is reported");
    engine.Tick(frame,Active,102);Check(sink.DigitalCount(0x11,true)==1,"shared binding generates one down, retrying failure");
    frame.hands[1].trigger=0;engine.Tick(frame,Active,103);
    Check(sink.down[0x11],"releasing one shared binding preserves other action hold");
    sink.failNext=1;engine.ReleaseAll();Check(sink.down[0x11],"failed up retains ownership for retry");
    engine.ReleaseAll();Check(!sink.down[0x11],"next release retries failed up");
}
void TurnBoundsAndTiming() {
    MockSink sink;HandsInput::Config config{};config.turnCountsPerSecond=6000;config.turnVertical=true;
    HandsInput::Engine engine(sink,config);Arm(engine);auto frame=Frame(110);frame.hands[1].stick[0]=1;
    engine.Tick(frame,Active,110);Check(sink.events.back().x==60,"smooth turn uses elapsed time");
    frame=Frame(10110);frame.hands[1].stick[0]=1;engine.Tick(frame,Active,10110);
    Check(sink.events.back().x==300,"long stall clamps mouse catch-up to 50 ms");
    frame=Frame(10115);frame.hands[1].stick[1]=1;engine.Tick(frame,Active,10115);
    Check(sink.events.back().y==-30,"stick up sends native look-up mouse motion");
    MockSink snapSink;config.snapTurn=true;config.snapTurnCounts=400;
    HandsInput::Engine snap(snapSink,config);Arm(snap);frame=Frame();frame.hands[1].stick[0]=1;
    snap.Tick(frame,Active,101);snap.Tick(frame,Active,102);
    Check(snapSink.events.size()==1&&snapSink.events[0].x==400,"snap turn fires once until stick returns to centre");
    snap.Tick(Frame(103),Active,103);frame=Frame(104);frame.hands[1].stick[0]=-1;snap.Tick(frame,Active,104);
    Check(snapSink.events.size()==2&&snapSink.events[1].x==-400,"return to centre re-arms opposite snap");
    MockSink nativeSnapSink;config.nativeSnapTurn=true;
    HandsInput::Engine nativeSnap(nativeSnapSink,config);Arm(nativeSnap);frame=Frame(110);frame.hands[1].stick[0]=1;
    nativeSnap.Tick(frame,Active,110);nativeSnap.Tick(frame,Active,120);
    Check(nativeSnapSink.events.empty(),"shared angular snap never also emits legacy snap/smooth mouse counts");
    auto following=Active;following.bodyTurn=.5f;nativeSnap.Tick(Frame(130),following,130);
    Check(!nativeSnapSink.events.empty()&&nativeSnapSink.events.back().x>0,"native body follow remains active after a shared snap");
    MockSink wrapSink;HandsInput::Engine wrap(wrapSink);Arm(wrap,0xfffffff0);
    frame=Frame(0xfffffff8);frame.hands[1].trigger=1;wrap.Tick(frame,Active,5);
    Check(wrapSink.down[HandsInput::MouseLeft],"freshness subtraction handles DWORD tick rollover");
    MockSink aimSink;HandsInput::Engine aim(aimSink);Arm(aim);
    frame=Frame(110);frame.hands[1].stick[1]=1;aim.Tick(frame,Active,110);
    Check(aimSink.events.empty(),"default right stick cannot alter vertical weapon aim");
}
void MenuControlsAndRepeats() {
    MockSink sink;HandsInput::Config config{};config.menuCursorCountsPerSecond=2000;
    HandsInput::Engine engine(sink,config);engine.Tick(Frame(100),Menu,100);
    Check(engine.Status().menuActive&&engine.Status().armed[0]&&engine.Status().armed[1],
        "initial main menu arms from tracking without a gameplay/calibration gate");
    auto frame=Frame(101);frame.hands[0].stick[1]=1;frame.hands[1].buttons=1;
    frame.hands[1].trigger=1;frame.hands[1].stick[0]=1;frame.hands[1].stick[1]=1;
    engine.Tick(frame,Menu,101);
    Check(sink.down[0x148]&&sink.down[0x1c]&&sink.down[HandsInput::MouseLeft],
        "menu left stick navigates up, A confirms, trigger clicks");
    Check(!sink.down[0x11]&&!sink.down[0x13]&&!sink.down[0x1d]&&!sink.down[0x2a],
        "menu navigation never presses gameplay walk, reload, crouch, or sprint");
    Check(sink.events.back().kind==HandsInput::Event::Kind::Digital,
        "menu outputs are held safely after cursor movement");
    bool cursor=false;for(const auto& event:sink.events)if(event.kind==HandsInput::Event::Kind::MouseMove)
        cursor|=event.x>0&&event.y<0;
    Check(cursor,"menu right stick moves cursor on both axes even when gameplay vertical turn is disabled");
    frame=Frame(180);frame.hands[0].stick[1]=1;frame.hands[1].buttons=1;frame.hands[1].trigger=1;
    engine.Tick(frame,Menu,180);
    Check(!sink.down[0x148]&&!sink.down[0x1c]&&sink.down[HandsInput::MouseLeft],
        "navigation and confirm use bounded pulses; click can remain held for drag");
    frame=Frame(450);frame.hands[0].stick[1]=1;engine.Tick(frame,Menu,450);
    Check(sink.DigitalCount(0x148,true)==1,"held menu direction waits for initial repeat delay");
    frame=Frame(451);frame.hands[0].stick[1]=1;engine.Tick(frame,Menu,451);
    Check(sink.DigitalCount(0x148,true)==2&&sink.down[0x148],"held menu direction repeats after 350 ms");
    frame=Frame(522);frame.hands[0].stick[1]=1;engine.Tick(frame,Menu,522);
    Check(!sink.down[0x148],"repeated direction has a release gap for the native keyboard handler");
    frame=Frame(601);frame.hands[0].stick[1]=1;engine.Tick(frame,Menu,601);
    Check(sink.DigitalCount(0x148,true)==3,"subsequent repeats use bounded 150 ms interval");
    frame=Frame(610);frame.hands[0].stick[0]=1;frame.hands[0].stick[1]=0.9f;
    frame.hands[1].buttons=2;engine.Tick(frame,{true,true,true,true},610);
    Check(!sink.down[0x148]&&sink.down[0x14d]&&sink.down[0x1],
        "one dominant cardinal direction and B back; menu takes priority over overlapping gameplay gate");
    frame=Frame(680);frame.hands[0].buttons=0x300;engine.Tick(frame,Menu,680);
    Check(sink.down[0x39]&&sink.down[0x1]&&!sink.down[0x1c],"left X advances via Space and Y returns via Escape");
    engine.Tick(Frame(2000),Menu,2000);
    Check(engine.Status().menuHeldMask==0,"neutral menu releases every navigation/button/click output");
}
void MenuTransitionsAndSafety() {
    MockSink sink;HandsInput::Engine engine(sink);Arm(engine);
    auto frame=Frame(101);frame.hands[0].stick[1]=1;frame.hands[0].buttons=0x400;
    frame.hands[1].trigger=1;engine.Tick(frame,Active,101);
    engine.Tick(frame,Menu,102);
    Check(!sink.down[0x11]&&!sink.down[0x2a]&&!sink.down[HandsInput::MouseLeft]&&
        !sink.down[0x148]&&engine.Status().menuHeldMask==0,
        "entering menu releases gameplay and blocks held trigger/stick from menu actions");
    engine.Tick(frame,Menu,103);Check(!engine.Status().armed[0]&&!engine.Status().armed[1],
        "held controls cannot rearm on repeated menu frames");
    engine.Tick(Frame(104),Menu,104);frame=Frame(105);frame.hands[0].stick[1]=1;frame.hands[1].trigger=1;
    engine.Tick(frame,Menu,105);Check(sink.down[0x148]&&sink.down[HandsInput::MouseLeft],
        "neutral after menu transition restores intentional navigation and click");
    frame.hands[0].inputValid=false;engine.Tick(frame,Menu,106);
    Check(!sink.down[0x148]&&sink.down[HandsInput::MouseLeft],"lost left tracking releases arrows while right menu click survives");
    frame.hands[0].inputValid=true;engine.Tick(frame,Menu,107);
    Check(!sink.down[0x148],"left tracking recovery requires stick neutral before menu navigation");
    engine.Tick(frame,Active,108);
    Check(!sink.down[HandsInput::MouseLeft]&&!sink.down[0x11]&&!sink.down[0x148]&&!engine.Status().menuActive,
        "returning to gameplay releases menu and cannot fire a held click or walk a held navigation stick");
    engine.Tick(Frame(109),Menu,109);frame=Frame(110);frame.hands[1].buttons=1;frame.hands[1].trigger=1;
    engine.Tick(frame,Menu,110);engine.Tick(frame,{true,false,false,true},111);
    Check(!sink.down[0x1c]&&!sink.down[HandsInput::MouseLeft]&&engine.Status().menuHeldMask==0,
        "menu focus loss immediately releases confirm and click");
    engine.Tick(frame,Menu,112);Check(!engine.Status().armed[1],"menu focus recovery requires neutral buttons/trigger");
    engine.Tick(Frame(113),Menu,113);frame=Frame(114);frame.hands[1].trigger=1;engine.Tick(frame,Menu,114);
    frame.mounted=false;engine.Tick(frame,Menu,115);Check(!sink.down[HandsInput::MouseLeft],
        "unmounted headset cannot retain a menu click");
    engine.Tick(Frame(116),Menu,116);frame=Frame(117);frame.hands[0].stick[0]=-1;engine.Tick(frame,Menu,117);
    engine.Tick(frame,Menu,218);Check(!sink.down[0x14b]&&!engine.Status().menuActive,
        "stale menu data releases arrows and menu state after 100 ms");
    MockSink physical;physical.physical[0x148]=true;HandsInput::Engine preserve(physical);
    preserve.Tick(Frame(100),Menu,100);frame=Frame(101);frame.hands[0].stick[1]=1;preserve.Tick(frame,Menu,101);
    preserve.Tick(frame,Active,102);Check(physical.DigitalCount(0x148,false)==0,
        "menu transition preserves a physical arrow key held by the user");
}
void ParserAndNativeEncoding() {
    HandsInput::Code code=123;
    Check(HandsInput::ParseCode(L"  r  ",code)&&code==0x13,"physical R scan independent of layout");
    Check(HandsInput::ParseCode(L"RCTRL",code)&&code==0x11d,"extended ctrl binding");
    Check(HandsInput::ParseCode(L"NONE",code)&&code==0,"disabled binding parses");
    Check(HandsInput::ParseCode(L"0x148",code)&&code==0x148,"numeric extended scan parses");
    Check(!HandsInput::ParseCode(L"garbage",code)&&!HandsInput::ParseCode(L"0x100",code),"invalid binding rejected");
    INPUT native{};
    Check(HandsInput::EncodeEvent({HandsInput::Event::Kind::Digital,0x13,true,0,0},native)&&
        native.type==INPUT_KEYBOARD&&native.ki.wScan==0x13&&native.ki.wVk==0&&
        native.ki.dwFlags==KEYEVENTF_SCANCODE,"native keyboard backend emits hardware scan down");
    const ULONG_PTR tag=native.ki.dwExtraInfo;
    Check(HandsInput::EncodeEvent({HandsInput::Event::Kind::Digital,0x11d,false,0,0},native)&&
        native.ki.dwFlags==(KEYEVENTF_SCANCODE|KEYEVENTF_KEYUP|KEYEVENTF_EXTENDEDKEY)&&
        native.ki.wScan==0x1d&&native.ki.dwExtraInfo==tag,"extended key release tagged consistently");
    Check(HandsInput::EncodeEvent({HandsInput::Event::Kind::Digital,HandsInput::MouseLeft,false,0,0},native)&&
        native.type==INPUT_MOUSE&&native.mi.dwFlags==MOUSEEVENTF_LEFTUP&&native.mi.dwExtraInfo==tag,"fire release uses native mouse input");
    Check(!HandsInput::EncodeEvent({HandsInput::Event::Kind::MouseMove,0,false,2001,0},native),"native turn backend rejects out-of-bound motion");
    wchar_t folder[MAX_PATH]{},path[MAX_PATH]{};GetTempPathW(MAX_PATH,folder);GetTempFileNameW(folder,L"hmi",0,path);
    const char contents[]="[Input]\nEnabled=1\nLeftTriggerFire=1\nKeyFire=NONE\nKeyHolster=RMB\nKeyInventory=P\nKeyReload=Q\nKeyForward=UP\nStickPress=0.60\nStickRelease=0.90\nTurnCountsPerSecond=99999\nSnapTurn=1\nPulseMilliseconds=1\n";
    HANDLE file=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    DWORD written=0;Check(file!=INVALID_HANDLE_VALUE&&WriteFile(file,contents,sizeof(contents)-1,&written,nullptr),"config fixture written");
    CloseHandle(file);HandsInput::Config config{};HandsInput::LoadConfig(path,config);DeleteFileW(path);
    Check(config.bindings[4]==0&&config.bindings[5]==0&&config.bindings[0]==0x148&&config.gripOnlyPickup,"VR defaults reserve A and disable button pickup even with legacy mappings in INI");
    Check(config.nativeActionMenu&&config.bindings[static_cast<unsigned>(HandsInput::Action::Use)]==HandsInput::Disabled&&
        config.bindings[static_cast<unsigned>(HandsInput::Action::Pickup)]==HandsInput::Disabled,
        "VR defaults route X to the direct native menu instead of the desktop E interface");
    Check(config.leftTriggerFire,"optional two-hand trigger routing loads from INI");
    Check(config.bindings[static_cast<unsigned>(HandsInput::Action::ReservedHolster)]==HandsInput::Disabled&&
        config.bindings[static_cast<unsigned>(HandsInput::Action::ReservedInventory)]==HandsInput::Disabled,
        "old holster and inventory options are ignored when loading INIs");
    wchar_t settingsFolder[MAX_PATH]{},settingsFile[MAX_PATH]{},handsFile[MAX_PATH]{};
    swprintf(settingsFolder,MAX_PATH,L"%ls.d",path);Check(CreateDirectoryW(settingsFolder,nullptr)!=FALSE,"isolated mod settings folder");
    swprintf(settingsFile,MAX_PATH,L"%ls\\mod.ini",settingsFolder);swprintf(handsFile,MAX_PATH,L"%ls\\hands.ini",settingsFolder);
    HandsInput::Config modes;HandsInput::LoadConfig(handsFile,modes);Check(modes.sprintToggle,"VR sprint defaults to toggle");
    WritePrivateProfileStringW(L"Controls",L"SprintToggle",L"0",settingsFile);
    HandsInput::LoadConfig(handsFile,modes);Check(!modes.sprintToggle,"mod.ini can select hold-to-sprint");
    DeleteFileW(settingsFile);RemoveDirectoryW(settingsFolder);
    Check(config.stickRelease<config.stickPress&&config.turnCountsPerSecond==6000&&
        config.pulseMs==30&&config.snapTurn,"INI values bounded with valid hysteresis");
    Check(!config.turnVertical&&config.menuCursorCountsPerSecond==900&&
        config.menuRepeatDelayMs==350&&config.menuRepeatIntervalMs==150,"menu defaults and gameplay vertical aim default load consistently");
}
}
void PauseAndCutscene(){
    MockSink sink;HandsInput::Engine engine(sink);Arm(engine);
    auto frame=Frame(965);frame.hands[Hands::Left].buttons=0x100000;engine.Tick(frame,Active,965);
    Check(sink.down[0x1]&&!sink.down[0x39],"Touch Menu pauses without replacing Y pickup");
    const HandsInput::Gates cinematic{true,true,false,false,true};
    engine.Tick(Frame(970),cinematic,970);
    frame=Frame(980);frame.hands[Hands::Right].buttons=1;frame.hands[Hands::Right].trigger=1;
    frame.hands[Hands::Left].stick[1]=1;engine.Tick(frame,cinematic,980);
    Check(sink.down[0x1c]&&sink.down[0x39]&&!sink.down[HandsInput::MouseLeft]&&!sink.down[0x11],"cinematic A sends Enter/Space while fire and movement remain blocked");
    frame=Frame(990);frame.hands[Hands::Right].buttons=2;engine.Tick(frame,cinematic,990);
    Check(sink.down[0x1]&&!sink.down[0x1c],"cinematic B sends Escape without gameplay crouch");
    engine.ReleaseAll();Check(!sink.down[0x1],"cinematic command releases on focus loss");
}

void RetiredInventoryBindings(){
    MockSink sink;HandsInput::Config config;
    config.bindings[static_cast<unsigned>(HandsInput::Action::ReservedInventory)]=0x19;
    config.bindings[static_cast<unsigned>(HandsInput::Action::ReservedHolster)]=HandsInput::MouseRight;
    HandsInput::Engine engine(sink,config);Arm(engine);
    auto frame=Frame(110);frame.hands[1].buttons=4;frame.hands[1].grip=1;engine.Tick(frame,Active,110);
    engine.Tick(Frame(155),Active,155);
    Check(!sink.DigitalCount(0x19,true)&&!sink.DigitalCount(HandsInput::MouseRight,true),
        "old inventory and holster remaps cannot open the desktop carousel");
    frame=Frame(175);frame.hands[1].buttons=4;engine.Tick(frame,Active,175);
    frame=Frame(825);frame.hands[1].buttons=4;engine.Tick(frame,Active,825);
    engine.Tick(Frame(835),Active,835);
    Check(!sink.DigitalCount(HandsInput::MouseRight,true),"long right-stick press cannot open the carousel");
    auto both=Frame(850);both.hands[Hands::Left].buttons=0x400;both.hands[Hands::Right].buttons=4;
    engine.Tick(both,Active,850);
    both=Frame(1500);both.hands[Hands::Left].buttons=0x400;both.hands[Hands::Right].buttons=4;
    engine.Tick(both,Active,1500);
    Check(sink.down[0x1]&&!sink.down[HandsInput::MouseRight],"two-stick options chord pauses without opening a second menu");
}

int main() {
    {NativeMapInput::Pulse pulse;unsigned presses=0,releases=0;
     const auto emit=[&](bool down){down?++presses:++releases;return true;};
     pulse.Tick(true,true,100,emit);pulse.Tick(false,true,120,emit);Check(presses==1&&!releases,"map key remains down across a native input sample");
     pulse.Tick(false,true,180,emit);Check(releases==1&&!pulse.down,"map press releases independently of a changing GUI mode");
     pulse.Tick(true,false,190,emit);Check(presses==1,"an unfocused map request is discarded");
     pulse.Tick(true,true,200,emit);pulse.Tick(false,false,210,emit);Check(presses==2&&releases==2,"focus loss releases only the owned map press");}
    {
        MockSink sink;HandsInput::Config config;config.gripOnlyPickup=true;HandsInput::Engine engine(sink,config);Arm(engine);
        auto frame=Frame(110);frame.hands[0].buttons=0x200;engine.Tick(frame,Active,110);
        Check(!sink.down[0x39],"physical pickup mode still blocks arbitrary Y item pickup");
        engine.Tick(Frame(120),Active,120);auto native=Active;native.nativeContextPickup=true;
        frame=Frame(130);frame.hands[0].buttons=0x200;engine.Tick(frame,native,130);
        Check(sink.down[0x39],"validated native Y command opens its stock list in physical pickup mode");
        engine.Tick(Frame(140),Active,140);Check(!sink.down[0x39],"Y release clears the native key");
    }
      SprintModes();CrouchToggle();
    {
        MockSink sink;HandsInput::Engine engine(sink);auto seated=Active;seated.physicalCrouch=true;
        engine.Tick(Frame(100),seated,100);
        Check(engine.Status().armed[Hands::Right]&&sink.down[0x1d],"seated startup arms from actual neutral Touch input and applies physical crouch");
        seated.focused=false;engine.Tick(Frame(120),seated,120);Check(!sink.down[0x1d],"seated focus loss releases native crouch");
        seated.focused=true;engine.Tick(Frame(140),seated,140);
        Check(engine.Status().armed[Hands::Right]&&sink.down[0x1d],"seated return does not deadlock neutral arming on a synthetic B button");
        seated.physicalCrouch=false;engine.Tick(Frame(160),seated,160);Check(!sink.down[0x1d],"standing releases only physical crouch");
        seated.physicalCrouch=true;auto lost=Frame(180);lost.hands[Hands::Right].inputValid=false;
        engine.Tick(lost,seated,180);Check(sink.down[0x1d],"physical HMD crouch does not require the right controller");
        seated.physicalCrouch=false;engine.Tick(lost,seated,200);Check(!sink.down[0x1d],"physical standing releases crouch with an untracked right hand");
    }
    for(bool snap:{false,true}) {
        MockSink sink;HandsInput::Config config{};config.snapTurn=snap;HandsInput::Engine engine(sink,config);
        auto gates=Active;gates.bodyTurn=.5f;
        auto held=Frame(100);held.hands[1].trigger=1;engine.Tick(held,gates,100);
        engine.Tick(held,gates,110);Check(sink.events.empty(),"body turn cannot bypass neutral arming");
        Arm(engine,120);engine.Tick(Frame(140),gates,140);
        Check(!sink.events.empty()&&sink.events.back().kind==HandsInput::Event::Kind::MouseMove&&
            sink.events.back().x>0&&sink.events.back().y==0,"HMD follow sends horizontal native turn with smooth or snap stick configuration");
        gates.bodyPitch=-.5f;engine.Tick(Frame(150),gates,150);
        Check(sink.events.back().kind==HandsInput::Event::Kind::MouseMove&&sink.events.back().y<0,
            "native visibility camera follows HMD pitch independently of vertical stick configuration");
        const auto count=sink.events.size();gates.focused=false;engine.Tick(Frame(160),gates,160);
        Check(sink.events.size()==count,"focus loss stops HMD follow");
        gates.focused=true;gates.cutscene=true;engine.Tick(Frame(180),gates,180);engine.Tick(Frame(200),gates,200);
        Check(sink.events.size()==count,"scripted camera never receives body follow input");
        gates.cutscene=false;gates.menu=true;gates.gameplay=false;engine.Tick(Frame(220),gates,220);engine.Tick(Frame(240),gates,240);
        Check(sink.events.size()==count,"HMD follow cannot move menu cursor");
    }
    {
        MockSink sink;HandsInput::Engine engine(sink);Arm(engine);
        auto frame=Frame(101);frame.hands[0].grip=1;frame.hands[0].buttons=0x100;frame.hands[1].stick[1]=1;
        const HandsInput::Gates noAim{true,true,true,false,false,0};engine.Tick(frame,noAim,101);
        bool scrolled=false;for(const auto& event:sink.events)scrolled|=event.kind==HandsInput::Event::Kind::MouseWheel;
        Check(sink.down[0x12]&&scrolled,
            "action list and scroll remain available while firearm aiming is blocked");
        engine.Tick(Frame(102),noAim,102);frame=Frame(103);frame.hands[1].trigger=1;engine.Tick(frame,Active,103);
        Check(!sink.down[HandsInput::MouseLeft],"restored aim cannot fire a trigger held through the blocked state");
        engine.Tick(Frame(104),Active,104);frame=Frame(105);frame.hands[1].trigger=1;engine.Tick(frame,Active,105);
        Check(sink.down[HandsInput::MouseLeft],"real trigger release rearms fire independently of other controller actions");
        INPUT wheel{};Check(HandsInput::EncodeEvent({HandsInput::Event::Kind::MouseWheel,0,false,0,-120},wheel)&&
            wheel.mi.dwFlags==MOUSEEVENTF_WHEEL&&static_cast<int>(wheel.mi.mouseData)==-120,"action/inventory scroll encodes a native signed mouse wheel event");
    }
    RequiemControls();NativeThrowControls();BasicControls();HysteresisAndPulses();SafetyAndArming();IndependentHandTriggers();AimSuppressionRequiresRealNeutral();PhysicalOwnership();
    FailuresAndDuplicateBindings();TurnBoundsAndTiming();MenuControlsAndRepeats();MenuTransitionsAndSafety();ParserAndNativeEncoding();PauseAndCutscene();RetiredInventoryBindings();
    std::printf("Hands Touch input tests PASS (%d assertions; no OS input emitted).\n",assertions);return 0;
}
