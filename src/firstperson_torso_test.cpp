#include "firstperson_torso.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <map>
#include <limits>

int main() {
    using namespace FirstPersonTorso;
    const Bounds root{{-65,0,-22},{65,182,16}};
    const Bounds torso{{-23,82,-17},{23,161,15}};
    assert(IsTorso(torso,root));
    assert(IsArmPart({{-57,102,-8},{57,148,13}}));
    assert(!IsArmPart(torso)&&!IsArmPart({{-18,0,-21},{18,105,12}}));
    assert(!IsTorso({{-10,151,-16},{10,182,8}},root)); // Head.
    assert(!IsTorso({{-5,168,-12},{5,172,-10}},root)); // Eyes/accessory.
    assert(IsTorso({{-42,82,-17},{57,162,13}},root)); // Jacket with upper sleeves.
    assert(!IsTorso({{-57,89,-11},{65,129,13}},root)); // Forearms.
    assert(!IsTorso({{-18,0,-21},{18,88,12}},root)); // Native FPS legs already exist.
    assert(!IsTorso({{-18,0,-21},{18,105,12}},root)); // High-waisted pants, not a torso.
    assert(IsLegs({{-18,0,-21},{18,105,12}},root));
    assert(IsLegs({{-18,0,-21},{-8,20,12}},root)); // Separate boot.
    assert(!IsLegs(torso,root));
    assert(!IsLegs({{-57,102,-8},{57,148,13}},root)); // FPS arms remain visible.
    assert(IsHeadOrNeck({{-10,151,-16},{10,182,8}},root,182));
    assert(IsHeadOrNeck({{-13,130,-11},{17,155,8}},root,155)); // Separate collar.
    assert(!IsHeadOrNeck({{-57,102,-8},{57,169,13}},root,148)); // Sleeve tips are lateral.
    assert(!HideHeadOrNeck(true,IsHeadOrNeck(torso,root,161))); // Chest is drawn by the native depth pass.
    assert(HideHeadOrNeck(true,true));
    assert(!HideHeadOrNeck(false,true)); // The mirror keeps chest, collar and head.
    assert(CollarDropMeters(0)==0&&CollarDropMeters(.5f)==0);
    assert(CollarDropMeters(-.65f)>.04f&&std::fabs(CollarDropMeters(-1)-.063f)<.0001f);
    assert(ViewMask(1,true,false,true,true)==0x81);
    assert(ViewMask(1,true,false,false,true)==1);
    assert(ViewMask(0x80,false,true,false,true)==0); // FPS legs hidden.
    assert(ViewMask(0x81,false,true,false,true)==1);
    assert(ViewMask(0x80,false,true,true,true)==0x80); // Standing restores native legs.
    assert(ViewMask(0x80,false,false,false,true)==0x80); // Arms unaffected.
    assert(ViewMask(0x80,false,true,false,false)==0x80); // Opt-out retains native visibility.
    const float forward[]{1,0,0};
    const float ahead[]{1,0,0, 0,1,0, 0,0,-1};
    const float rifleView[]{.883f,-.469f,0, .469f,.883f,0, 0,0,-1};
    const float overShoulder[]{0,-.1f,1, 0,1,0, 1,0,0};
    const float downOverChest[]{.30f,-.95f,0, .95f,.30f,0, 0,0,-1};
    const float downAcrossChest[]{.08f,-.95f,.30f, 0,1,0, .97f,0,-.26f};
    const float downBehind[]{-.30f,-.95f,0, -.95f,.30f,0, 0,0,1};
    const float straightDown[]{0,-1,0, 1,0,0, 0,0,-1};
    const float straightDownBack[]{0,-1,0, -1,0,0, 0,0,1};
    assert(TorsoOccludesView(ahead,forward)&&TorsoOccludesView(rifleView,forward));
    assert(!TorsoOccludesView(downOverChest,forward));
    assert(!TorsoOccludesView(downAcrossChest,forward)&&!TorsoOccludesView(straightDown,forward));
    assert(TorsoOccludesView(overShoulder,forward)&&TorsoOccludesView(downBehind,forward));
    assert(TorsoOccludesView(straightDownBack,forward));
    assert(!IsTorso({{-23,82,-17},{23,182,15}},root)); // Combined torso/head: fail closed.
    Bounds invalid=torso;invalid.high[1]=std::numeric_limits<float>::quiet_NaN();
    assert(!IsTorso(invalid,root));

    std::map<std::uintptr_t,unsigned char> memory;
    const auto put=[&](std::uintptr_t a,const auto& v){
        const auto* b=reinterpret_cast<const unsigned char*>(&v);
        for(unsigned j=0;j<sizeof(v);++j)memory[a+j]=b[j];
    };
    const auto read=[&](std::uintptr_t a,auto& v){
        auto* b=reinterpret_cast<unsigned char*>(&v);
        for(unsigned j=0;j<sizeof(v);++j){auto it=memory.find(a+j);if(it==memory.end())return false;b[j]=it->second;}
        return true;
    };
    // A different costume may assign the shoulder to a different native
    // bone and pack it into a different row of a one-sided sleeve palette.
    const std::uintptr_t model=0x200000,bind=0x202000,lookup=0x203000,parents=0x204000;
    const std::uintptr_t groups=0x205000,mesh=0x206000;
    put(model+4,std::uint32_t(bind));put(model+0xc,std::uint32_t(lookup));
    put(model+0x10,std::uint32_t(parents));put(model+0x1fc,std::uint32_t(40));
    const std::uint8_t joints[]{8,9,10,0,0,0,14,15,16};
    put(lookup+15,joints);
    const float length[]{27,0,0},origin[]{0,0,0};
    put(bind+9*28+16,length);
    std::uint8_t parentTable[40]{};
    parentTable[22]=parentTable[30]=8;
    put(parents,parentTable);
    put(bind+22*28+16,origin);put(bind+30*28+16,origin);
    struct WeightedVertex {float position[3],weight[3];std::uint8_t rows[4],unused[24];};
    const auto outfit=[&](unsigned helper,unsigned helperSlot){
        std::uint32_t groupRows[]{12,96,12,108,12,helper*12};
        if(helperSlot==0)std::swap(groupRows[1],groupRows[5]);
        put(groups,groupRows);
        const auto shoulderRow=std::uint8_t(helperSlot*3),upperRow=std::uint8_t(helperSlot==0?6:0);
        for(unsigned i=0;i<4;++i){
            const WeightedVertex opening{{18.f+i,140.f+i,1},{.5f,.5f,0},{shoulderRow,upperRow,0,0},{}};
            const WeightedVertex cuff{{50.f+i,112.f+i,1},{1,0,0},{3,0,0,0},{}};
            put(mesh+i*sizeof(opening),opening);put(mesh+(i+4)*sizeof(cuff),cuff);
        }
        const auto asset=FirstPersonSleeveAsset::Inspect(mesh,8,groups,3,model,read);
        assert(asset.Valid()&&asset.side[0].row==shoulderRow&&asset.side[0].weight==.5f&&!asset.side[1].Valid());
    };
    outfit(22,2);outfit(30,0);
    // Reject a helper that also drives the cuff.
    put(mesh+4*sizeof(WeightedVertex)+24,std::uint8_t(0));
    assert(!FirstPersonSleeveAsset::Inspect(mesh,8,groups,3,model,read).Valid());
    const std::uint8_t torsoJoints[]{4,5,6};
    put(lookup+3,torsoJoints);
    parentTable[5]=4;parentTable[6]=5;
    put(parents,parentTable);put(bind+5*28+16,length);
    const std::uint32_t collarGroups[]{24,60,12,48};
    put(groups,collarGroups);
    for(unsigned i=0;i<8;++i) {
        const WeightedVertex body{{-.5f*i,112.f+4*i,1},{1,0,0},{6,0,0,0},{}};
        put(mesh+i*sizeof(body),body);
    }
    for(unsigned i=8;i<12;++i) {
        const WeightedVertex neckline{{-.5f*i,144.f+float(i-8),1},{.8f,.2f,0},{0,3,0,0},{}};
        put(mesh+i*sizeof(neckline),neckline);
    }
    const auto collar=FirstPersonSleeveAsset::InspectCollar(mesh,12,groups,2,model,read);
    assert(collar.Valid()&&collar.spine==6&&collar.collar[0]==0&&collar.collar[1]==3);
    // In this palette the vertex skinning alone distinguishes the
    // centered upper neckline from another head-weighted piece.
    put(mesh+8*sizeof(WeightedVertex),28.f);
    assert(!FirstPersonSleeveAsset::InspectCollar(mesh,12,groups,2,model,read).Valid());
    const std::uintptr_t skin=0x100000,descriptors=0x110000,parts=0x120000;
    put(skin+2,std::uint16_t(7));put(skin+0x14,std::uint32_t(3));
    put(skin+0x18,std::uint32_t(parts|0x80000000));put(skin+0x20,root);
    for(unsigned i=0;i<4;++i) {
        const std::uint32_t part=0x130000+i*0x100,descriptor=0x140000+i*0x100;
        const std::uint32_t offsets=0x150000+i*0x100,vertices=0x160000+i*0x100,blob=0x170000+i*0x100;
        const std::uint8_t mask=i>=2?0x80:1;
        put(parts+i*4,std::uint32_t(part|0x80000000));put(descriptors+i*4,descriptor);
        const std::uint32_t object=0x180000+i*0x100,info=0x190000+i*0x100;
        put(descriptor,object);put(object+4,info);put(info+8,std::uint32_t(part|0x80000000));
        put(part+2,std::uint16_t(8));put(part+0xe,mask);put(descriptor+0xc,mask);
        put(part+0x28,std::uint32_t(offsets|0x80000000));put(offsets,std::uint32_t(vertices|0x80000000));
        put(vertices,std::uint32_t(2));put(vertices+4,std::uint32_t(blob|0x80000000));
        const Bounds b=i==3?Bounds{{-18,0,-21},{18,105,12}}:
            (i==2?Bounds{{-57,102,-8},{57,148,13}}:(i?Bounds{{-10,151,-16},{10,182,8}}:torso));
        put(blob,b.low);put(blob+52,b.high);
    }
    put(skin+0x14,std::uint32_t(18)); // Render parts differ from stale root skin.
    const auto saved=memory;
    Selection result;Sources sources;
    const auto build=[&](unsigned count=4){
        return ReadSources(0,descriptors,static_cast<std::uint16_t>(count),sources,read)&&
            Build(0,skin,descriptors,static_cast<std::uint16_t>(count),sources,result,read);
    };
    assert(build());
    assert(result.torso[0]&&!result.torso[1]&&!result.torso[2]);
    assert(result.arms[2]&&!result.arms[0]&&!result.arms[3]);
    assert(result.bodyTorso&&!result.bodyLegs); // The legs use the FPS-only part in this outfit.
    assert(result.legs[3]&&!result.legs[0]&&!result.legs[1]&&!result.legs[2]);
    assert(!result.headOrNeck[0]&&result.headOrNeck[1]&&!result.headOrNeck[2]&&!result.headOrNeck[3]);
    assert(!result.torso[3]);
    assert(memory==saved);
    const auto signature=sources.signature;
    // A disguise is deeper/wider than the original skin's unchanged bounds.
    // Its current draw parts, not the actor's old root, define the envelope.
    const Bounds disguise{{-42,82,-26},{57,162,25}};
    put(0x170000,disguise.low);put(0x170000+52,disguise.high);
    assert(!IsTorso(disguise,root)); // Reproduces the stale-root rejection.
    assert(build()&&result.torso[0]&&!result.torso[1]&&!result.torso[2]&&!result.torso[3]);
    assert(result.legs[3]);
    const Bounds narrowJacketWithSleeves{{-31,88,-17},{38,157,13}};
    assert(IsArmPart(narrowJacketWithSleeves)&&IsTorso(narrowJacketWithSleeves,root));
    put(0x170000,narrowJacketWithSleeves.low);put(0x170000+52,narrowJacketWithSleeves.high);
    assert(build()&&result.torso[0]&&!result.arms[0]&&result.arms[2]);
    memory=saved;
    // Costume changes in-place, same array/count: resource identity invalidates cache.
    put(0x190000+8,std::uint32_t(0x80130100));
    assert(build()&&sources.signature!=signature&&!result.torso[0]);
    memory=saved;
    put(descriptors,std::uint32_t(0x140100));put(descriptors+4,std::uint32_t(0x140000));
    assert(build()&&!result.torso[0]&&result.torso[1]); // Renderer order is independent.
    memory=saved;put(0x140100+0xc,std::uint8_t(0x80));
    assert(build()&&!result.torso[0]&&!result.torso[1]); // Foreign head cannot establish the envelope.
    memory=saved;memory.erase(0x170000);
    assert(build()&&!result.torso[0]); // Unreadable vertex resource never enabled.
    memory=saved;memory.erase(0x170100);
    assert(build()&&!result.torso[0]); // Without the head, no shoulder-height envelope.
    memory=saved;
    const Bounds combined{{-23,82,-17},{23,182,15}};
    const float forehead[3]{0,181,-12};
    put(0x170000,combined.low);put(0x170000+52,combined.high);
    put(0x160000,std::uint32_t(3));
    put(0x170000+104,forehead);
    put(0x130000+0xe,std::uint8_t(0x81));put(0x140000+0xc,std::uint8_t(0x81));
    assert(build()&&!result.torso[0]&&result.headOrNeck[0]); // A combined FPS body/head is explicitly hidden.
    memory=saved;
    put(0x130000+0xe,std::uint8_t(0x80));put(0x140000+0xc,std::uint8_t(0x80));
    assert(build()&&result.torso[0]&&!result.torso[2]); // FPS-only chest is recognized without misclassifying arms.
    memory=saved;
    assert(!build(0)&&!build(PartLimit+1));
    assert(ReadSources(0,descriptors,81,sources,read,true)&&Build(0,skin,descriptors,81,sources,result,read)&&
           result.torso[0]&&result.headOrNeck[1]&&result.arms[2]&&result.legs[3]);
    const float shieldView[]{0,-.54f,.84f},shieldForward[]{0,0,1};
    assert(TorsoOccludesView(shieldView,shieldForward,true,true)&&
           !TorsoOccludesView(shieldView,shieldForward,true,false));
    assert(VisibleStanding(0,true)&&VisibleStanding(-.19f,true));
    assert(!VisibleStanding(-.21f,true)&&!VisibleStanding(0,false));
    assert(!VisibleStanding(std::numeric_limits<float>::quiet_NaN(),true));
    assert(HideCaptivePart(0x80,false,false)); // Missing snapshot cannot flash the entire agent.
    assert(!HideCaptivePart(1,true,true)&&HideCaptivePart(0x80,true,false));
    assert(!HideCaptivePart(0x80,true,true));
    assert(!HideHostagePart(1,true,false,false)); // Native torso, limbs and clothes stay visible.
    assert(!HideHostagePart(0x81,true,false,false)); // A shared native primitive is still drawn once.
    assert(!HideHostagePart(0x80,true,false,false,0,0,true));
    assert(HideHostagePart(0x80,true,false,false)); // No duplicate FPS arms over the console body.
    assert(HideHostagePart(1,true,true,false)); // Head and neck cannot cover the eye.
    assert(HideHostagePart(1,true,false,true)); // Chest follows the same look-down clearance guard.
    assert(HideHostagePart(1,false,false,false)); // Do not flash an unclassified head during a mesh swap.
    assert(!HideHostagePart(0x80,true,false,false,1,2)); // Missing sleeve during chest occlusion.
    assert(HideHostagePart(0x80,true,false,false,1,1)); // Body already draws this arm.
    assert(HideHostagePart(0x80,true,false,false,3,1)); // A shared first-person draw would duplicate the body arm.
    assert(!HideHostagePart(0x80,true,false,false,1,0)); // Use the missing sleeve even with a visible chest.
    const Bounds bareHand{{-53,112,-4},{-44,123,4}},withSleeve{{-53,112,-4},{-27,151,4}};
    assert(ArmBands(bareHand,182,1,true)==0&&ArmBands(bareHand,182,1,false)==1);
    assert(ArmBands(withSleeve,182,1,true)==1&&ArmBands(withSleeve,182,1,false)==1);
    assert(!HideHostagePart(0x80,true,false,false,1,1,false,1,0,1));
    assert(HideHostagePart(1,true,false,false,1,1,false,0,0,1));
    assert(!HideHostagePart(1,true,false,false,1,1,false,1,1,1));
    // The M05 suit has console sleeves and separate first-person sleeves and gloves.
    // Select one whole arm layer while the chest opens and closes independently.
    assert(HideHostagePart(1,true,false,false,3,3,false,3,3,0,true,true));
    assert(!HideHostagePart(0x80,true,false,false,3,3,false,3,3,0,true,true));
    assert(!HideHostagePart(0x80,true,false,false,1,3,false,0,3,0,true,true));
    assert(!HideHostagePart(0x80,true,false,false,2,3,false,0,3,0,true,true));
    assert(!HideHostagePart(1,true,false,false,0,3,false,0,3,0,true,false));
    assert(HideHostagePart(1,true,false,true,0,3,false,0,3,0,true,false));
    assert(!result.fpsArmLayer); // Incomplete resources retain verified body pieces.
    assert(KeepTrackedArm(0x80,true,true,true,true,false,false));
    assert(!KeepTrackedArm(1,true,true,true,true,false,false));
    assert(!KeepTrackedArm(0x80,false,true,true,true,false,false));
    assert(!KeepTrackedArm(0x80,true,false,true,true,false,false));
    assert(!KeepTrackedArm(0x80,true,true,false,true,false,false));
    assert(!KeepTrackedArm(0x80,true,true,true,true,true,false));
    assert(!KeepTrackedArm(0x80,true,true,true,true,false,true));
    StandingReference reference;
    reference.Calibrate(1.30f,true);
    assert(reference.Visible(1.30f,true)); // Standing below the fixed 1.70 camera origin.
    assert(reference.Visible(1.15f,true)&&!reference.Visible(1.05f,true));
    reference.Calibrate(1.95f,true);
    assert(reference.Visible(1.95f,true)&&!reference.Visible(1.70f,true));
    reference.Calibrate(1.55f,true); // Recenter refreshes the independent reference.
    assert(reference.Visible(1.55f,true)&&!reference.Visible(1.55f,false));
    reference.Calibrate(std::numeric_limits<float>::quiet_NaN(),true);
    assert(!reference.Visible(1.55f,true));
    std::puts("First-person torso: active costume resources, visible chest, head/neck filtering, mirror and limb preservation, crouch guard and immutable data PASS");
}
