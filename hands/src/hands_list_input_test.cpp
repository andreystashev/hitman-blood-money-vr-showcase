#include "hands_input_fixture.hpp"
#include "../../src/inventory_grip.hpp"
using namespace HandsInputFixture;
using Kind=HandsInput::Event::Kind;
int Wheels(const MockSink& sink,int sign=0){
    int count=0;for(const auto& e:sink.events)if(e.kind==Kind::MouseWheel&&(!sign||e.y*sign>0))++count;return count;
}
void ContextLists(){
    for(unsigned button:{0x100u,0x200u}){
        const unsigned code=button==0x100?0x12:0x39;
        MockSink sink;HandsInput::Engine engine(sink);Arm(engine);
        auto f=Frame(110);f.hands[0].buttons=button;f.hands[0].stick[1]=1;f.hands[1].stick[1]=-1;
        engine.Tick(f,Active,110);
        auto gate=Menu;gate.inventory=true;gate.fireAllowedMask=0;gate.bodyTurn=1;
        f=Frame(120);f.hands[0].buttons=button;f.hands[1].stick[1]=-1;engine.Tick(f,gate,120);
        Check(sink.down[code]&&!engine.Status().menuActive&&Wheels(sink,-1)==1,"body action/item list stays held while native XML window opens");
        Check(!sink.down[0x11]&&!sink.down[0x13]&&!sink.down[HandsInput::MouseLeft],"context selection cannot walk, reload or shoot");
        f=Frame(130);f.hands[0].buttons=button;f.hands[1].buttons=1;engine.Tick(f,gate,130);
        Check(!sink.down[code]&&!sink.down[0x13],"A commits highlighted clothes/drag/item action by releasing its native key");
        f=Frame(140);f.hands[0].buttons=button;f.hands[1].buttons=1;engine.Tick(f,Active,140);
        Check(!sink.down[code]&&!sink.down[0x13],"held opening/confirmation buttons cannot reopen the list or reload");
        engine.Tick(Frame(150),Active,150);f=Frame(160);f.hands[0].buttons=button;engine.Tick(f,Active,160);
        Check(sink.DigitalCount(code,true)==2,"real X/Y release rearms the next native interaction");
        engine.Tick(Frame(170),Active,170);Check(!sink.down[code],"releasing X/Y also commits and closes the native list");
        for(const auto& e:sink.events)Check(e.kind!=Kind::MouseMove,"context menus receive no camera/cursor movement");
    }
}
void TriggerAndDeathTransitions(){
    MockSink sink;HandsInput::Engine engine(sink);Arm(engine);
    auto f=Frame(110);f.hands[1].trigger=1;engine.Tick(f,Active,110);
    f=Frame(120);f.hands[0].buttons=0x200;f.hands[1].trigger=1;engine.Tick(f,Active,120);
    Check(sink.down[0x39]&&!sink.down[HandsInput::MouseLeft],"held firing trigger cannot confirm a newly opened body item list");
    f=Frame(130);f.hands[0].buttons=0x200;engine.Tick(f,Active,130);
    f=Frame(140);f.hands[0].buttons=0x200;f.hands[1].trigger=1;engine.Tick(f,Active,140);
    Check(!sink.down[0x39]&&!sink.down[HandsInput::MouseLeft],"fresh right trigger confirms native selection without firing");
    engine.Tick(f,Active,145);Check(!sink.down[HandsInput::MouseLeft],"confirmation trigger cannot become a shot on menu close");
    engine.Tick(Frame(150),Active,150);f=Frame(160);f.hands[0].buttons=0x100;engine.Tick(f,Active,160);
    auto death=Menu;death.cutscene=true;
    engine.Tick(f,death,161);Check(engine.Status().menuActive&&!sink.down[0x12],"death screen revokes context ownership and takes priority over cinematic camera");
    engine.Tick(Frame(170),death,170);f=Frame(180);f.hands[0].stick[1]=-1;f.hands[1].buttons=1;engine.Tick(f,death,180);
    Check(sink.down[0x150]&&sink.down[0x1c]&&!sink.down[0x39],"death menu supports navigation and one deliberate Enter confirmation");
}
void EscapeOwnedLists(){
    for(unsigned button:{0x100u,0x200u}){
        MockSink sink;HandsInput::Engine engine(sink);Arm(engine);
        auto frame=Frame(110);frame.hands[0].buttons=button;engine.Tick(frame,Active,110);
        auto gate=Menu;gate.inventory=true;
        frame=Frame(120);frame.hands[0].buttons=button|0x100000;engine.Tick(frame,gate,120);
        Check(sink.down[1]&&!sink.down[0x12]&&!sink.down[0x39],"Menu escapes E/Space list and releases its native key");
    }
}
void CancelRetention(){
    InventoryGrip::Retention keep;const std::uint32_t saved[]{11,22},held[]{11,22};
    bool down[]{false,false};const bool valid[]{true,true};
    Check(keep.Apply(1,1,1,saved,held,down,valid)==3,"cancel retains both old items even when grips were released inside UI");
    Check(keep.Apply(1,1,1,saved,held,down,valid)==3,"cancel retention lasts until explicit squeeze");
    down[1]=true;Check(keep.Apply(1,1,1,saved,held,down,valid)==1,"squeezing right grip resumes normal ownership for that item");
    down[1]=false;Check(keep.Apply(1,1,1,saved,held,down,valid)==1,"subsequent right release may drop normally");
    Check(keep.Apply(1,2,1,saved,held,down,valid)==0,"old cancel receipt cannot reapply across generation changes");
    const std::uint32_t changed[]{11,33};Check(keep.Apply(1,2,2,saved,changed,down,valid)==1,"replacement item never inherits old retention");
}
void PhysicalPickupOnly(){
    MockSink sink;HandsInput::Config config;config.gripOnlyPickup=true;
    config.bindings[static_cast<unsigned>(HandsInput::Action::Reload)]=HandsInput::Disabled;
    HandsInput::Engine engine(sink,config);Arm(engine);
    auto f=Frame(110);f.hands[0].buttons=0x200;f.hands[1].buttons=1;engine.Tick(f,Active,110);
    Check(!sink.down[0x39]&&!sink.down[0x13],"Y never opens native pickup and A never injects native HUD/reload in physical mode");
    engine.Tick(Frame(200),Active,200);f=Frame(210);f.hands[0].buttons=0x100;engine.Tick(f,Active,210);
    Check(sink.down[0x12],"native Use remains available for doors and authored interactions");
    engine.Tick(Frame(300),Menu,300);f=Frame(310);f.hands[1].buttons=1;engine.Tick(f,Menu,310);
    Check(sink.down[0x1C],"A still confirms a real pause/menu entry");
}
void DirectNativeActions(){
    MockSink sink;HandsInput::Config config;config.nativeActionMenu=true;HandsInput::Engine engine(sink,config);Arm(engine);
    auto f=Frame(110);f.hands[0].buttons=0x100;f.hands[1].stick[1]=-1;engine.Tick(f,Active,110);
    Check(!sink.down[0x12]&&!engine.Status().held[static_cast<unsigned>(HandsInput::Action::Use)]&&Wheels(sink)==0,
        "native VR action menu cannot expand desktop E HUD even if raw X reaches the helper");
    engine.Tick(Frame(120),Active,120);f=Frame(130);f.hands[0].buttons=0x200;auto native=Active;native.nativeContextPickup=true;engine.Tick(f,native,130);
    Check(!sink.down[0x39]&&Wheels(sink)==0,"native VR actions never open the old item list through Space/Y");
    engine.Tick(Frame(140),Active,140);f=Frame(150);f.hands[1].buttons=4;engine.Tick(f,Active,150);engine.Tick(Frame(190),Active,190);
    Check(!sink.down[HandsInput::MouseRight],"direct native actions never open a second inventory");
}
int main(){DirectNativeActions();PhysicalPickupOnly();CancelRetention();ContextLists();TriggerAndDeathTransitions();EscapeOwnedLists();
    std::printf("Physical inventory and body context controls PASS (%d checks).\n",assertions);}
