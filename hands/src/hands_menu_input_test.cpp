#include "hands_input_fixture.hpp"
using namespace HandsInputFixture;
void UIWithoutPose(){
    MockSink sink;HandsInput::Engine engine(sink);
    auto f=Frame(100);f.head.orientationValid=f.head.positionValid=false;
    for(auto& h:f.hands){h.pose.positionValid=h.pose.orientationValid=false;h.grip=1;}
    engine.Tick(f,Menu,100);
    Check(engine.Status().armed[0]&&engine.Status().armed[1],"menu neutral arming ignores weapon grip and unavailable skeletal/HMD pose");
    f.tick=110;for(auto& h:f.hands)h.pose.tick=110;
    f.hands[0].stick[1]=-1;f.hands[1].buttons=1;engine.Tick(f,Menu,110);
    Check(sink.down[0x150]&&sink.down[0x1c]&&!sink.down[0x13],"fresh Touch input navigates a death/results menu without camera reference");
    f.tick=120;f.hands[0].pose.tick=f.hands[1].pose.tick=120;
    f.hands[1].buttons=0;f.hands[0].buttons=0x100;engine.Tick(f,Menu,120);
    Check(sink.down[0x39],"X provides native Space continuation for newspaper/results");
    f.tick=200;f.hands[0].pose.tick=f.hands[1].pose.tick=200;engine.Tick(f,Menu,200);
    Check(!sink.down[0x39]&&!sink.down[0x1c],"holding continue releases at timeout rather than skipping multiple screens");
    engine.Tick(f,Menu,301);Check(!sink.down[0x150]&&!sink.down[0x39],"stale input still releases all menu keys");
}
void RecoveryPause(){
    const HandsInput::Gates recovery{true,true,false,false,false};
    MockSink sink;HandsInput::Engine engine(sink);
    auto f=Frame(100);f.hands[0].stick[1]=1;f.hands[1].trigger=1;f.hands[1].buttons=1;
    f.head.orientationValid=false;engine.Tick(f,recovery,100);
    f=Frame(110);f.hands[0].stick[1]=1;f.hands[0].buttons=0x100000;f.hands[1].trigger=1;engine.Tick(f,recovery,110);
    Check(sink.down[0x1]&&!sink.down[0x11]&&!sink.down[0x13]&&!sink.down[HandsInput::MouseLeft],"Menu opens Escape independently of movement, held fire and camera/calibration gates");
    f=Frame(200);f.hands[0].buttons=0x100000;engine.Tick(f,recovery,200);Check(!sink.down[0x1],"system Menu is a bounded edge pulse");
    engine.Tick(f,Menu,201);Check(!sink.down[0x1],"held Menu cannot instantly close the screen it opened");
    engine.Tick(Frame(210),Menu,210);f=Frame(220);f.hands[0].buttons=0x100000;engine.Tick(f,Menu,220);
    Check(sink.down[0x1],"fresh Menu press returns from any native menu");
    auto lost=Menu;lost.focused=false;engine.Tick(f,lost,221);Check(!sink.down[0x1],"focus loss releases system Escape");
    engine.Tick(f,Menu,222);Check(!sink.down[0x1],"held system button cannot replay after focus recovery");
}
void MenuOverScriptedCamera(){
    MockSink sink;HandsInput::Engine engine(sink);auto mixed=Menu;mixed.cutscene=true;
    engine.Tick(Frame(100),mixed,100);auto f=Frame(110);f.hands[0].stick[0]=1;f.hands[1].buttons=1;
    engine.Tick(f,mixed,110);Check(sink.down[0x14d]&&sink.down[0x1c]&&!sink.down[0x39],"menu over death/cinematic camera has navigation instead of skip-only controls");
    auto movie=mixed;movie.menu=false;engine.Tick(Frame(120),movie,120);
    f=Frame(130);f.hands[1].buttons=1;engine.Tick(f,movie,130);
    Check(sink.down[0x1c]&&sink.down[0x39]&&!sink.down[0x14d],"movie A preserves native Enter/Space skip controls");
}
void QuickMenuNavigation(){
    MockSink sink;HandsInput::Engine engine(sink);
    const auto tick=[&](DWORD now,float y=0.f){
        auto f=Frame(now);f.hands[Hands::Left].stick[1]=y;engine.Tick(f,Menu,now);
    };
    constexpr auto down=0x150;
    tick(100);tick(110,-1);tick(121);
    Check(sink.down[down],"a one-sample stick flick stays pressed after returning to neutral");
    tick(145,-1);tick(156);
    Check(sink.DigitalCount(down,true)==1,"a second flick cannot merge into a held key");
    tick(180);
    Check(!sink.down[down],"native menu receives a key release between two quick flicks");
    tick(209);
    Check(!sink.down[down],"native key release has time to be sampled");
    tick(210);
    Check(sink.down[down]&&sink.DigitalCount(down,true)==2,"the second flick plays even after the stick returns to neutral");
    tick(280);tick(500);
    Check(!sink.down[down]&&sink.DigitalCount(down,true)==2,"neutral stick never starts another repeat");
    tick(510,-1);tick(521);tick(530,-1);tick(541);
    tick(650);
    Check(!sink.down[down],"a stalled input tick still sends key up before the queued tap");
    tick(680);
    Check(sink.down[down]&&sink.DigitalCount(down,true)==4,"queued input resumes after a real release gap");
}
void MapControls(){
    MockSink sink;HandsInput::Engine engine(sink);auto map=Menu;map.map=true;
    engine.Tick(Frame(100),map,100);auto f=Frame(120);f.hands[0].stick[0]=1;f.hands[1].stick[1]=1;
    engine.Tick(f,map,120);bool moved=false,wheel=false;
    for(const auto& e:sink.events){moved|=e.kind==HandsInput::Event::Kind::MouseMove;wheel|=e.kind==HandsInput::Event::Kind::MouseWheel;}
    Check(moved&&wheel&&!sink.down[0x11]&&!sink.down[0x148],"map sticks drive cursor and floors without gameplay or menu arrow leakage");
    f=Frame(140);f.hands[1].buttons=1;f.hands[0].buttons=0x100;engine.Tick(f,map,140);
    Check(sink.down[HandsInput::MouseLeft]&&sink.down[HandsInput::MouseRight]&&!sink.down[0x13],"map A/X zoom instead of reload");
    f=Frame(160);f.hands[1].buttons=2;engine.Tick(f,map,160);
    Check(sink.down[0x32]&&!sink.down[0x1d],"map B closes through native M without crouching");
    engine.Tick(f,Active,161);Check(!sink.down[0x32]&&!sink.down[0x1d],"map exit consumes held B before gameplay");
}
int main(){UIWithoutPose();RecoveryPause();MenuOverScriptedCamera();QuickMenuNavigation();MapControls();
    std::printf("Menu/results/death/recovery controller input PASS (%d checks).\n",assertions);}
