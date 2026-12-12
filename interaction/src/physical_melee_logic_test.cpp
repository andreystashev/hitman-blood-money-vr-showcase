#include "physical_melee_logic.hpp"
#include "melee_stun_logic.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace PhysicalMeleeLogic;
struct World final:Adapter {
 unsigned casts=0,hits=0;Impact last{};bool wall=false,miss=false,refuse=false;
 Contact Cast(unsigned,V,V to)override{++casts;return {!miss,.5f,wall?0u:7u,0,Region::Head,to};}
 bool Apply(const Impact& impact)override{last=impact;if(refuse)return false;++hits;return true;}
};
Frame Initial(){Frame f;f.player=1;f.generation=1;f.calibration=1;f.gameFrame=1;f.tick=1000;f.allowed=true;
 f.hands[1].ref=9;f.hands[1].type=0xC9;f.hands[1].valid=f.hands[1].gripping=true;f.hands[1].tick=f.tick;f.hands[1].count=1;return f;}
Outcome Move(Engine& e,Adapter& w,Frame& f,V tracking,V world,unsigned ms=20){++f.gameFrame;f.tick+=ms;f.hands[1].tick=f.tick;
 f.hands[1].tracking[0]=f.hands[1].tracking[0]+tracking;f.hands[1].world[0]=f.hands[1].world[0]+world;return e.Tick(f,w);}
void BluntIntent(){
 for(const auto type:{FistType,6}){
  Engine engine;World world;auto frame=Initial();auto& hand=frame.hands[1];
  hand.type=type;hand.ref=type==FistType?FistRef(1):9;engine.Tick(frame,world);
  const auto move=[&](float wrist,float relative,float rendered){
   hand.wrist.x+=wrist;hand.wristFromHead.x+=relative;
   return Move(engine,world,frame,{rendered,0,0},{rendered,0,0});
  };
  for(unsigned i=0;i<4;++i)move(0,0,.055f);
  assert(world.casts==0); // A target or corrected render pose enters the stationary hand.
  move(.07f,0,.07f);move(.07f,0,.07f);
  assert(world.casts==0); // Head and hand translate together.
  move(.13f,.13f,.13f);move(0,0,0);
  assert(world.casts==0); // One pose jump cannot arm a hit.
  assert(!move(.039f,.039f,.039f).hits&&move(.055f,.055f,.055f).hits==1);
  for(unsigned i=0;i<15;++i)move(0,0,0);
  for(unsigned i=0;i<4;++i)assert(!move(-.05f,-.05f,-.05f).hits);
  for(unsigned i=0;i<5;++i)move(0,0,0);
  assert(!move(.039f,.039f,.039f).hits&&move(.055f,.055f,.055f).hits==1&&world.hits==2);
 }
}
void VerticalStroke(){
 for(float sign:{-1.f,1.f})for(int type:{FistType,7}){
  struct Target final:Adapter {
   float plane=0;unsigned hits=0;Impact last{};
   Contact Cast(unsigned,V from,V to)override{
    if((from.y-plane)*(to.y-plane)>0||from.y==to.y)return {};
    const float fraction=(plane-from.y)/(to.y-from.y);
    return {true,fraction,7,0,Region::Head,from+(to-from)*fraction};
   }
   bool Apply(const Impact& impact)override{last=impact;++hits;return true;}
  } target;
  target.plane=sign*.05f;
  Engine engine;auto frame=Initial();auto& hand=frame.hands[1];
  hand.type=type;engine.Tick(frame,target);
  const auto step=[&](float motion,float relative){
   hand.wrist.y+=motion*sign;
   hand.wristFromHead.y+=relative*sign;
   return Move(engine,target,frame,{0,motion*sign,0},{0,motion*sign,0});
  };
  const auto strike=[&]{
   assert(!step(.04f,.024f).hits);
   const auto early=step(.018f,.014f).hits;
   assert(early==(type==FistType?0u:1u));
   assert(step(.014f,.012f).hits==(type==FistType?1u:0u));
  };
  strike();
  assert(target.last.velocity.y*sign>0&&target.hits==1);
  hand.valid=false;step(0,0); // A dropped mesh sample must not arm the return.
  hand.valid=true;
  for(unsigned i=0;i<4;++i)assert(!step(-.018f,-.018f).hits);
  for(unsigned i=0;i<12;++i)step(0,0);
  strike();assert(target.hits==2);
 }
}
void FirearmTipStroke(){
 struct MuzzleTarget final:Adapter {
  unsigned hits=0;
  Contact Cast(unsigned,V from,V to)override{
   // Only the far end of the gun crosses the NPC.
   return {from.z>.70f&&to.z>.70f&&from.y>-.105f&&to.y<=-.105f,.5f,7,0,Region::Torso,to};
  }
  bool Apply(const Impact& impact)override{assert(impact.contact.point.z>.70f);++hits;return true;}
 } target;
 Engine engine;auto frame=Initial();auto& hand=frame.hands[1];
 hand.type=7;hand.count=2;hand.wristOriented=true;
 const auto rotate=[&](float angle,V wrist){
  const float sine=std::sin(angle),cosine=std::cos(angle);
  hand.wristAxes[0]={1,0,0};
  hand.wristAxes[1]={0,cosine,sine};
  hand.wristAxes[2]={0,-sine,cosine};
  hand.wrist=wrist;
  hand.tracking[0]=hand.world[0]=wrist+hand.wristAxes[2]*.80f;
  hand.tracking[1]=hand.world[1]=wrist-hand.wristAxes[2]*.12f;
  return Move(engine,target,frame,{},{});
 };
 rotate(0,{});
 for(unsigned i=1;i<=8;++i)assert(!rotate(0,{i*.02f,0,0}).hits); // Walking up behind an NPC.
 for(unsigned i=1;i<=7;++i)assert(!rotate(i*.02f,{.16f,0,0}).hits); // A small aiming turn is too slow.
 rotate(0,{.16f,0,0});rotate(0,{.16f,0,0});
 assert(!rotate(.10f,{.16f,0,0}).hits);
 assert(rotate(.20f,{.16f,0,0}).hits==1);
 assert(!rotate(.09f,{.16f,0,0}).hits&&!rotate(0,{.16f,0,0}).hits&&target.hits==1);
}
void QuickWeaponJab(){
 for(int type:{7,96,0x7C,0x11C,0xD8,0xD9}){
  Engine engine;World world;auto frame=Initial();auto& hand=frame.hands[1];hand.type=type;
  engine.Tick(frame,world);
  const auto move=[&](V delta,unsigned ms){hand.wrist=hand.wrist+delta;hand.wristFromHead=hand.wristFromHead+delta;
   return Move(engine,world,frame,delta,delta,ms);};
  assert(!move({0,0,.023f},10).hits); // Fast adjustment with very little travel.
  move({},20);
  assert(move({0,0,.065f},16).hits==1);
  assert(!move({0,0,-.065f},16).hits&&world.hits==1);
 }
}
void SweptWeaponSpan(){
 struct SpanTarget final:Adapter {
  bool blocked=true;unsigned hits=0;
  Contact Cast(unsigned,V a,V b)override{
   if(std::fabs(a.z-b.z)<.05f)return {blocked,.1f,0,0,Region::Unknown,b};
   if(a.z<.42f&&b.z>.42f)return {true,.5f,7,0,Region::Torso,(a+b)*.5f};
   return {};
  }
  bool Apply(const Impact&)override{++hits;return true;}
 } target;
 Engine engine;auto frame=Initial();auto& hand=frame.hands[1];hand.type=7;
 hand.count=StrikePoints({0,0,.55f},{.02f,.02f,.5f},{},hand.world,.015f,true);
 for(unsigned i=0;i<hand.count;++i)hand.tracking[i]=hand.world[i];
 engine.Tick(frame,target);
 const auto swing=[&](V move,unsigned ms){
  hand.wrist=hand.wrist+move;hand.wristFromHead=hand.wristFromHead+move;
  for(unsigned i=1;i<hand.count;++i){hand.tracking[i]=hand.tracking[i]+move;hand.world[i]=hand.world[i]+move;}
  return Move(engine,target,frame,move,move,ms);
 };
 assert(swing({.055f,0,0},20).hits==1);
 for(unsigned i=0;i<10;++i)assert(!swing({-.031f,0,0},20).hits);
 assert(swing({0,.055f,0},20).hits==1&&target.hits==2);
}
int main(){
 {
  using namespace MeleeStunLogic;
  const Scene scene{1,2,3};const Actor actor{9,10,11};Accumulation body,head;
  const auto first=body.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f);
  assert(first.percent>25&&first.percent<35&&!first.knockout&&first.faceCover);
  Accumulation punches;
  assert(punches.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f).faceCover);
  assert(!punches.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f).faceCover);
  Accumulation noKnockout;
  const auto disabled=noKnockout.Hit(scene,actor,Family::Fist,Region::Head,3,4.2f,false,false);
  assert(disabled.accepted&&disabled.faceCover&&!disabled.knockout&&disabled.percent==0);
  Accumulation light,fromBehind,heavy;
  for(unsigned i=0;i<3;++i)light.Throw(scene,actor,Region::Torso,2.f,4.2f,false,false);
  const auto face=light.Throw(scene,actor,Region::Face,4.f,4.2f,false,false);
  assert(face.accepted&&face.faceCover&&!face.knockout&&face.percent>=50.f);
  assert(light.Throw(scene,actor,Region::Head,2.f,4.2f,false,false).knockout);
  assert(fromBehind.Throw(scene,actor,Region::Head,2.f,4.2f,false,true).knockout);
  assert(heavy.Throw(scene,actor,Region::Face,2.f,4.2f,true,false).knockout);
  for(int type:{0x25,0x27,0x2E,0x30,0x31,0x32,0x37,0x38,0x39,0x3B,0xBB,0xCA,0x11D,0x139,0x13A,0x13B,0x13D,0x13E})
   assert(ItemPolicy::LargeMelee(type)&&ItemPolicy::ShoulderItem(type,false,false,0));
  for(int type:{0x28,0x29,0x2A,0x2B,0xC9,0xD8,0xD9})
   assert(!ItemPolicy::ShoulderItem(type,false,false,0));
  for(int type:{0x7C,0x11C,0xD8,0xD9})
   assert(Weapon(type)==Family::GunButt&&Damage(Config{},Weapon(type),Region::Head,{4,0,0})>0);
  Accumulation external;external.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f);
  external.Observe(scene,[](Actor){return 2u;});external.Observe(scene,[](Actor){return 1u;});
  assert(external.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f).percent==first.percent); // Native KO/revival clears partial progress too.
  unsigned bodyHits=1,headHits=0;bool bodyOut=false,headOut=false;
  while(!bodyOut&&bodyHits<10){++bodyHits;bodyOut=body.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f).knockout;}
  while(!headOut&&headHits<10){++headHits;headOut=head.Hit(scene,actor,Family::Fist,Region::Head,3,4.2f).knockout;}
  assert(bodyOut&&headOut&&bodyHits==4&&headHits==2);
  for(const auto family:{Family::Fist,Family::GunButt})for(const auto region:{Region::Torso,Region::Head}){
   Accumulation meter;const auto firstHit=meter.Hit(scene,actor,family,region,12,4.2f);
   if(region==Region::Head){
    assert(firstHit.faceCover&&!firstHit.knockout&&firstHit.percent==50);
    assert(meter.Hit(scene,actor,family,region,2,4.2f).knockout);
    Accumulation rear;
    const auto surprise=rear.Hit(scene,actor,family,region,2,4.2f,true);
    assert(surprise.knockout&&!surprise.faceCover);
    continue;
   }
   assert(!firstHit.knockout);
   unsigned hits=1;bool out=false;while(!out&&hits<12){++hits;out=meter.Hit(scene,actor,family,region,1.8f,4.2f).knockout;}
   assert(out&&hits>1&&hits<=6);
  }
  for(const float hp:{.25f,1.f,1.1f,3.f,100.f})for(const float speed:{1.5f,3.f,12.f}){
   const auto chip=ChipDamage(hp,speed);assert(chip>=0&&chip<=3&&hp-chip>0);
   if(hp<=1)assert(chip==0);else assert(hp-chip>=1);
  }
  assert(ChipDamage(100,3)>1&&ChipDamage(100,3)<3&&ChipDamage(100,13)==0);
  body.Requested(actor,100);assert(!body.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f).accepted);
  body.Observe(scene,[](Actor){return 1u;});assert(!body.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f).accepted);
  body.Observe(scene,[](Actor){return 2u;});assert(body.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f).percent==first.percent); // Revived actor starts a new bout.
  Accumulation overdue;unsigned fallbacks=0;
  for(unsigned i=0;i<4;++i)overdue.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f);
  overdue.Requested(actor,100);overdue.CompleteOverdue(3099,[&](Actor){++fallbacks;return true;});assert(!fallbacks&&overdue.Pending()==1);
  overdue.CompleteOverdue(3100,[&](Actor){++fallbacks;return true;});overdue.CompleteOverdue(9000,[&](Actor){++fallbacks;return true;});
  assert(fallbacks==1&&!overdue.Pending());
  Accumulation delayed;for(unsigned i=0;i<4;++i)delayed.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f);
  delayed.Requested(actor,100);delayed.Observe(scene,[](Actor){return 2u;});
  delayed.CompleteOverdue(4000,[&](Actor){++fallbacks;return true;});assert(fallbacks==1&&!delayed.Pending());
  ActiveClock active;active.Sample(100,true);
  for(unsigned tick=200;tick<=2100;tick+=100)active.Sample(tick,true);
  assert(active.Now()==2000);active.Sample(2200,false);active.Sample(30000,false);active.Sample(30100,true);
  assert(active.Now()==2000); // Pausing does not spend the native animation's remaining time.
  active.Sample(50000,true);assert(active.Now()==2000); // No Tick callbacks while the game is suspended.
  for(unsigned tick=50100;tick<=51000;tick+=100)active.Sample(tick,true);
  assert(active.Now()==3000);
  const auto fresh=[&](Scene current,Actor target){return body.Hit(current,target,Family::Fist,Region::Torso,3,4.2f).percent;};
  assert(fresh(scene,{9,12,11})==first.percent); // REF reused by another object.
  assert(fresh(scene,{9,12,13})==first.percent); // Same object address, new native model.
  assert(fresh({1,2,4},{9,12,13})==first.percent); // Reloaded mission, same addresses.
  assert(fresh({1,3,4},{9,12,13})==first.percent); // Scene root changed.
  assert(fresh({2,3,4},{9,12,13})==first.percent); // Player replaced.
  Accumulation bounded;bounded.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f);
  for(unsigned i=0;i<128;++i)bounded.Hit(scene,{20+i,30+i,40+i},Family::Fist,Region::Torso,3,4.2f);
  assert(bounded.Hit(scene,actor,Family::Fist,Region::Torso,3,4.2f).percent==first.percent); // Deterministic LRU eviction.
  assert(!bounded.Hit({},actor,Family::Fist,Region::Torso,3,4.2f).knockout);
  assert(Points(Family::Blade,Region::Head,3,4.2f)==0&&Points(Family::Fist,Region::Unknown,3,4.2f)==0);
 }
 BluntIntent();VerticalStroke();FirearmTipStroke();QuickWeaponJab();SweptWeaponSpan();
 Config c;const float strong=Damage(c,Family::Hammer,Region::Head,{0,-4,0});
 const float weak=Damage(c,Family::Hammer,Region::Arm,{1.2f,0,0});
 assert(strong>weak*15&&strong>Damage(c,Family::Hammer,Region::Head,{4,0,0}));
 assert(Damage(c,Family::Blade,Region::Head,{0,-4,0})>Damage(c,Family::Blade,Region::Leg,{0,-4,0}));
 assert(Damage(c,Family::Blade,Region::Arm,{.2f,0,0})==0);
 assert(Damage(c,Family::Hammer,Region::Head,{std::numeric_limits<float>::quiet_NaN(),0,0})==0);
 assert(Damage(c,Family::Hammer,Region::Head,{20,0,0})==0);
 assert(Damage(c,Family::Hammer,Region::Unknown,{4,0,0})==0);
 assert(Weapon(0x25)==Family::Bat&&Weapon(0xEB)==Family::Blade&&Weapon(0x13C)==Family::Hammer);
 assert(Weapon(6)==Family::GunButt&&Weapon(0x26)==Family::None&&Weapon(0x2F)==Family::None);
 assert(Damage(c,Family::Fist,Region::Head,{5,0,0})==2);
 assert(Damage(c,Family::GunButt,Region::Head,{5,0,0})==3);
 for(int type:{61,92,96,105,106,107,108,114,195,292}){
  assert(Weapon(type)==Family::GunButt&&!ItemPolicy::NativeImpactThrow(8,type));
  assert(Damage(c,Weapon(type),Region::Head,{5,0,0})==3);
 }
 V butt[MaxPoints]{};assert(StrikePoints({0,0,.2f},{.03f,.02f,.25f},{0,0,0},butt,0,true)==MaxPoints);
 assert(butt[0].z<0&&butt[MaxPoints-5].z>.4f);
 assert(StrikePoints({0,0,.25f},{.028f,.12f,.50f},{0,-.27f,0},butt,.015f,true)==MaxPoints);
 assert(butt[0].z<=-.265f&&butt[MaxPoints-5].z>=.765f); // Full barrel and stock despite the low grip.
 assert(BodyPart(0x0102)==Region::Head&&BodyPart(8)==Region::Arm&&BodyPart(7)==Region::Hand);
 V points[MaxPoints]{};const unsigned n=StrikePoints({0,0,.2f},{.03f,.02f,.25f},{0,0,0},points,0);
 assert(n>2&&n<=MaxPoints);for(unsigned i=0;i<n;++i)assert(points[i].z>=.2f&&points[i].z<=.45f);
 assert(StrikePoints({0,0,.2f},{.03f,.02f,.25f},{0,0,.5f},points,0)>2&&points[0].z<.2f);
 assert(StrikePoints({0,0,.2f},{.03f,.02f,.25f},{0,0,0},points,.015f)==MaxPoints);
 for(unsigned i=0;i<MaxPoints;++i)assert(std::fabs(points[i].x)<=.0451f&&points[i].z<=.4651f);
 assert(StrikePoints({.1f,.2f,0},{.1f,.2f,.01f},{0,0,0},points,0)==MaxPoints);
 assert(std::fabs(points[MaxPoints-5].x-.2f)<.0001f&&std::fabs(points[MaxPoints-5].y-.4f)<.0001f);
 assert(Damage(c,Family::Blade,Region::Arm,{6,0,0})<8&&Damage(c,Family::Blade,Region::Torso,{3,0,0})<6);
 assert(Damage(c,Family::Blade,Region::Head,{2,0,0})<10);
 assert(!StrikePoints({}, {}, {},points));
 {Engine e;World w;auto f=Initial();e.Tick(f,w);
  assert(!Move(e,w,f,{.04f,0,0},{.04f,0,0}).hits);
  assert(Move(e,w,f,{.04f,0,0},{.04f,0,0}).hits==1);assert(w.hits==1&&w.last.weapon==9);
  for(unsigned i=0;i<6;++i)Move(e,w,f,{.04f,0,0},{.04f,0,0});assert(w.hits==1);
  for(unsigned i=0;i<14;++i)Move(e,w,f,{},{});
  Move(e,w,f,{-.04f,0,0},{-.04f,0,0});Move(e,w,f,{-.04f,0,0},{-.04f,0,0});assert(w.hits==2);
  const unsigned count=w.hits;e.Tick(f,w);assert(w.hits==count);}
 {Engine e;World w;auto f=Initial();e.Tick(f,w);
  for(unsigned i=0;i<8;++i)Move(e,w,f,{}, {.08f,0,0});assert(w.casts==0);
  Move(e,w,f,{1,0,0},{1,0,0});assert(!w.hits);
  f.allowed=false;e.Tick(f,w);f.allowed=true;Move(e,w,f,{.1f,0,0},{.1f,0,0});assert(!w.hits);
  ++f.calibration;Move(e,w,f,{.1f,0,0},{.1f,0,0});assert(!w.hits);
  ++f.generation;Move(e,w,f,{.1f,0,0},{.1f,0,0});assert(!w.hits);
  f.hands[1].gripping=false;Move(e,w,f,{.1f,0,0},{.1f,0,0});assert(!w.hits);}
 {Engine e;World w;auto f=Initial();w.wall=true;e.Tick(f,w);
  auto r=Move(e,w,f,{.1f,0,0},{.1f,0,0});assert(r.blocked==1&&w.hits==0);
  w.wall=false;Move(e,w,f,{.1f,0,0},{.1f,0,0});assert(!w.hits);}
 {Engine e;World w;auto f=Initial();e.Tick(f,w);w.miss=true;
  Move(e,w,f,{.1f,0,0},{.1f,0,0});assert(!w.hits);
  w.miss=false;w.refuse=true;auto r=Move(e,w,f,{.1f,0,0},{.1f,0,0});assert(!w.hits&&r.rejected);
  w.refuse=false;Move(e,w,f,{.1f,0,0},{.1f,0,0});assert(!w.hits);}
 {Engine e;World w;auto f=Initial();f.hands[0]=f.hands[1];f.hands[0].ref=10;e.Tick(f,w);
  ++f.gameFrame;f.tick+=30;for(auto& h:f.hands){h.tick=f.tick;h.world[0].x=h.tracking[0].x=.1f;}
  assert(e.Tick(f,w).hits==2&&w.hits==2);}
 {Engine e;World w;auto f=Initial();f.hands[0]=f.hands[1];e.Tick(f,w);
  ++f.gameFrame;f.tick+=30;for(auto& h:f.hands){h.tick=f.tick;h.world[0].x=h.tracking[0].x=.1f;}
  assert(e.Tick(f,w).hits==1&&w.hits==1);}
 {struct Thin final:Adapter {
   unsigned hits=0;Contact Cast(unsigned,V from,V to)override{return {from.x<.04f&&to.x>=.04f,.5f,7,0,Region::Arm,{.04f,0,0}};}
   bool Apply(const Impact&)override{++hits;return true;}
  } thin;Engine e;auto f=Initial();e.Tick(f,thin);
  for(unsigned i=0;i<3;++i){++f.gameFrame;f.tick+=20;auto& hand=f.hands[1];hand.tick=f.tick;hand.tracking[0].x=hand.world[0].x=.025f*(i+1);e.Tick(f,thin);}
  assert(thin.hits==1);}
 {Engine e;World w;auto f=Initial();e.Tick(f,w);Move(e,w,f,{.1f,0,0},{.1f,0,0});
  for(unsigned i=0;i<6;++i)Move(e,w,f,{.04f,0,0},{.04f,0,0});assert(w.hits==1);
  for(unsigned i=0;i<5;++i)Move(e,w,f,{-.04f,0,0},{-.04f,0,0});assert(w.hits==2);}
 std::puts("Physical melee: swing intent, contact, damage, no walking hits, rearm, blockers and invalidation PASS");
}
