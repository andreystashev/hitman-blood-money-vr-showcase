#include "vr_context_ui_draw.cpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>
namespace {
unsigned captionCalls=0;
std::uint32_t captionItem=0;
}
void NativeWristHud::DrawWheelCaption(IDirect3DDevice9*,std::uint32_t,std::uint32_t ref,float x,float y){
    assert(std::isfinite(x)&&std::isfinite(y));
    ++captionCalls;
    captionItem=ref;
}
namespace {
float eye=0;
float carrierEyeY=0;
bool ProjectPoint(const float* p,float* n,void*){if(p[0]<=1)return false;n[0]=.5f-(p[2]-eye)/(2*p[0]);n[1]=.5f-(p[1]-carrierEyeY)/(2*p[0]);n[2]=0;return true;}
void Check(bool value,const char* name){if(!value){std::fprintf(stderr,"FAIL %s\n",name);std::exit(1);}}
std::uintptr_t fixtureItem=0,packedFixture=0;
std::uintptr_t __cdecl ResolveFixture(std::uint32_t ref){return ref==44?packedFixture:ref>=41&&ref<=43?fixtureItem:0;}
struct Assets {
    std::vector<unsigned char> exe=std::vector<unsigned char>(0x4C3E08+19*4);
    unsigned char item[0x148]{},locator[0x70]{},header[0x40]{},primitive[3][0x40]{},renderer[0x20]{},pool[4+3*0x44]{};
    unsigned char materials[0x20b4]{},material[2][0x60]{},binderList[2][12]{},renderState[0x70]{},diffuseColor[0x1C]{};
    std::uintptr_t binders[2]{};
    char stateName[48]="RenderState",colorName[48]="v4DiffuseColor";
    float tint[4]{1.f,.60f,1.f,1.f};
    std::uint32_t table[3]{3,10,17},sub[3][4]{{4,4,0,5},{4,11,0,5},{4,18,0,5}},parts[3]{1,8,15};
    std::uint32_t property[2]{0,13},skeleton[3]{2,0,14};
    NativeInventoryMesh::Detail::Matrix bind[2]{
        NativeInventoryMesh::Detail::Identity,{0,0,1,-1,0,0,0,1,0,12,5,1}
    };
    struct NativeVertex {float x,y,z;std::uint32_t normal,color;float u,v;unsigned tangent=0,binormal=0,other=0;};
    NativeVertex vertices[4]{{-4,-3,0,0x7f7f00,0xffffffff,0,1},{4,-3,0,0x7f7f00,0xffffffff,1,1},
        {-4,3,0,0x7f7f00,0xffffffff,0,0},{4,3,0,0x7f7f00,0xffffffff,1,0}};
    NativeVertex slide[4]{{-4,3,0,0x7f7f00,0xff404040,0,1},{14,3,0,0x7f7f00,0xff404040,1,1},
        {-4,6,0,0x7f7f00,0xff404040,0,0},{14,6,0,0x7f7f00,0xff404040,1,0}};
    NativeVertex decal[4]{};
    std::uint16_t indices[8]{1,6,0,1,2,2,1,3};
    IDirect3DTexture9* texture[2]{};

    template<class T> static void Put(void* memory,unsigned offset,T value){std::memcpy(static_cast<unsigned char*>(memory)+offset,&value,sizeof(value));}
    template<class T> static std::uintptr_t Address(T* ptr){return reinterpret_cast<std::uintptr_t>(ptr);}
    void Init(IDirect3DDevice9* device){
        fixtureItem=Address(item);Put(item,4,Address(locator));Put(locator,0x60,fixtureItem);Put(locator,0x68,6u);
        Put(header,2,std::uint16_t(7));Put(header,0xC,1u);Put(header,0x10,12u);Put(header,0x14,3u);Put(header,0x18,7u);
        for(unsigned i=0;i<3;++i){
            Put(primitive[i],2,std::uint16_t(8));Put(primitive[i],4,std::uint16_t(i==2?2:1));
            Put(primitive[i],0xC,std::uint8_t(2));Put(primitive[i],0xE,std::uint8_t(1));
            Put(primitive[i],0x12,std::uint16_t(i==2?1:0));
            Put(primitive[i],0x28,2u+7u*i);Put(primitive[i],0x3C,i==1?1u:0u);
        }
        std::copy(std::begin(vertices),std::end(vertices),std::begin(decal));
        for(auto& point:decal)point.z=-.25f;
        const std::uintptr_t handles[]{0,Address(primitive[0]),Address(&table[0]),Address(sub[0]),Address(vertices),Address(indices),
            Address(header),Address(parts),Address(primitive[1]),Address(&table[1]),Address(sub[1]),Address(slide),
            Address(property),Address(skeleton),Address(bind),Address(primitive[2]),Address(&table[2]),Address(sub[2]),Address(decal)};
        std::memcpy(exe.data()+0x4C3E08,handles,sizeof(handles));
        Put(exe.data(),0x4ACA30,Address(renderer));Put(renderer,0x14,Address(pool));
        Put(renderer,0x1C,Address(materials));
        for(unsigned i=0;i<2;++i){
            Put(materials,0x20AC+4*i,Address(material[i]));
            Put(material[i],0x58,std::uint16_t(i));Put(material[i],0x14,Address(binderList[i]));
            Put(binderList[i],4,1u);Put(binderList[i],8,Address(&binders[i]));
        }
        binders[0]=Address(diffuseColor);binders[1]=Address(renderState);
        Put(diffuseColor,4,Address(colorName));Put(diffuseColor,0x10,Address(tint));Put(diffuseColor,0x14,4u);
        Put(renderState,4,Address(stateName));
        Put(renderState,8,5u);Put(renderState,0x10,1u);Put(renderState,0x14,5u);Put(renderState,0x18,6u);
        Put(renderState,0x1C,0u);Put(renderState,0x20,1.f);Put(renderState,0x24,1u);Put(renderState,0x28,127u);
        for(unsigned i=0;i<2;++i){
            const unsigned slot=4+0x44*(i+1);
            Check(SUCCEEDED(device->CreateTexture(4,4,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture[i],nullptr)),"native color texture");
            D3DLOCKED_RECT lock{};Check(SUCCEEDED(texture[i]->LockRect(0,&lock,nullptr,0)),"native color texture lock");
            const DWORD color=i?0x4000ff00:0x00f45a13;
            for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x)reinterpret_cast<DWORD*>(static_cast<char*>(lock.pBits)+y*lock.Pitch)[x]=color;
            texture[i]->UnlockRect(0);
            Put(pool,slot,std::uint16_t(4));Put(pool,slot+2,std::uint16_t(4));
            Put(pool,slot+0x40,std::uint16_t(i+1));Put(pool,slot+0x2c,Address(texture[i]));
        }
    }
    ~Assets(){for(auto* value:texture)if(value)value->Release();}
};
}
int main(){
    using namespace VRContextUI;using namespace VRContextUIDraw;
    HWND window=CreateWindowW(L"STATIC",L"VR UI fixture",WS_POPUP,0,0,512,512,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);Check(window!=nullptr,"window");
    auto* api=Direct3DCreate9(D3D_SDK_VERSION);Check(api!=nullptr,"D3D9");
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.hDeviceWindow=window;pp.BackBufferWidth=512;pp.BackBufferHeight=512;pp.BackBufferFormat=D3DFMT_X8R8G8B8;
    IDirect3DDevice9* device=nullptr;Check(SUCCEEDED(api->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&device)),"device");
    IDirect3DSurface9 *target=nullptr,*copy=nullptr;device->GetRenderTarget(0,&target);Check(SUCCEEDED(device->CreateOffscreenPlainSurface(512,512,D3DFMT_X8R8G8B8,D3DPOOL_SYSTEMMEM,&copy,nullptr)),"readback surface");
    Frame f{};f.reveal=VRContextUILogic::Info;f.enabled=f.vitalsValid=1;f.health=.73f;f.alarm=.42f;f.item[0].type=2;f.item[0].ammo=12;f.item[0].reserve=48;lstrcpyW(f.item[0].name,L"Silverballer");f.item[1].type=6;f.item[1].ammo=30;f.item[1].reserve=90;lstrcpyW(f.item[1].name,L"M4");f.wrist[0].valid=1;f.wrist[0].position[0]=50;
    const float wrist[9]{-1,0,0,0,0,1,0,1,0};std::memcpy(f.wrist[0].basis,wrist,sizeof(wrist));
    const float view[9]{1,0,0,0,1,0,0,0,-1},head[3]{};
    auto render=[&](unsigned now,const Ring* ring=nullptr){D3DVIEWPORT9 all{0,0,512,512,0,1};device->SetViewport(&all);device->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0);f.tick=1000;
        device->SetRenderState(D3DRS_FOGENABLE,TRUE);device->SetRenderState(D3DRS_COLORWRITEENABLE,7);
        D3DVIEWPORT9 before{10,12,300,310,0,1};device->SetViewport(&before);
        Render(device,target,ProjectPoint,nullptr,view,head,f,now,0,ring);
        DWORD fog=0,color=0;device->GetRenderState(D3DRS_FOGENABLE,&fog);device->GetRenderState(D3DRS_COLORWRITEENABLE,&color);D3DVIEWPORT9 after{};device->GetViewport(&after);
        Check(fog&&color==7&&!std::memcmp(&before,&after,sizeof(before)),"restore native D3D state and viewport");
        Check(SUCCEEDED(device->GetRenderTargetData(target,copy)),"readback");D3DLOCKED_RECT lock{};Check(SUCCEEDED(copy->LockRect(&lock,nullptr,D3DLOCK_READONLY)),"lock");
        std::vector<DWORD> result(512*512);for(int y=0;y<512;++y)std::memcpy(result.data()+y*512,static_cast<const char*>(lock.pBits)+y*lock.Pitch,512*4);copy->UnlockRect();return result;
    };
    f.inventoryOpen=1;
    const auto hiddenInventory=render(1000);for(auto p:hiddenInventory)Check(!(p&0xffffff),"inventory has no extra dashboard");
    f.inventoryOpen=0;
    float actionPoint[3]{},leftPoint[3]{},rightPoint[3]{};
    Check(VRContextUILogic::WristActionAnchor(f.wrist[0],view,100,actionPoint)&&actionPoint[0]==f.wrist[0].position[0],
        "both forms of Y are anchored to the left wrist");
    eye=-3.2f;Check(ProjectPoint(actionPoint,leftPoint,nullptr),"left eye sees action anchor");
    eye=3.2f;Check(ProjectPoint(actionPoint,rightPoint,nullptr)&&leftPoint[0]!=rightPoint[0]&&
        leftPoint[1]==rightPoint[1],"both eyes project the same world anchor");eye=0;
    const auto noLegacyHealth=render(1000);
    for(auto pixel:noLegacyHealth)Check(!(pixel&0xffffff),"legacy health card no longer draws at the wrist");
    f.reveal=0;
    f.wrist[1]=f.wrist[0];f.wrist[0].position[2]=24;f.wrist[1].position[2]=-24;
    f.hint.ref=81;f.hint.primary=Action::PickupWeapon;f.hint.key[0]=Key::Grip;f.hint.nativeOwner=2;
    f.hint.position[0]=50;f.hint.position[2]=21;lstrcpyW(f.hint.caption[0],L"Silverballer");
    Hint reload{};reload.ref=80;reload.primary=Action::ReloadRight;reload.key[0]=Key::A;reload.nativeOwner=2;
    auto prompt=VRContextUILogic::NearbyPrompt(f,reload);
    Check(prompt.hint==&f.hint&&prompt.hand==1,"pickup uses the eligible hand and wins over an idle reload reminder");
    f.nativeHint.ref=23;f.nativeHint.primary=Action::Hide;f.nativeHint.nativeCommand=58;
    f.nativeHint.key[0]=Key::Y;lstrcpyW(f.nativeHint.caption[0],L"DROP BODY OVER RAILING");
    prompt=VRContextUILogic::NearbyPrompt(f,reload);
    Check(prompt.hint==&f.nativeHint&&prompt.hand==0,"native body action belongs to the left Y even with a right-hand Grip target");
    f.menu.open=1;f.reveal=VRContextUILogic::Actions|VRContextUILogic::Info;
    Check(!VRContextUILogic::NearbyPrompt(f,reload).hint,"expanded actions suppress any separate compact hint");
    f.menu={};f.reveal=0;
    f.nativeHint={};f.hint={};reload.primary=Action::RackSlide;reload.nativeOwner=1;reload.key[0]=Key::Grip;
    Check(VRContextUILogic::NearbyPrompt(f,reload).hand==0,"rack instruction follows the loading hand");
    f.hint.ref=81;f.hint.primary=Action::PickupWeapon;f.hint.key[0]=Key::Grip;f.hint.nativeOwner=2;
    f.pouch.valid=1;f.sidePouch[0].valid=1;f.weaponAmmo[0].valid=1;
    const auto noLegacyLabels=render(1000);for(auto px:noLegacyLabels)Check(!(px&0xffffff),"no custom gameplay hint, pocket or ammo card");
    unsigned lit=0;
    f.wireValid=1;f.wire[0][0]=f.wire[1][0]=70;f.wire[0][2]=-15;f.wire[1][2]=15;
    const auto wire=render(1000);lit=0;for(auto p:wire)lit+=(p&0xffffff)!=0;
    Check(lit>10,"fiber wire spans the actual two hand endpoints in the real D3D fixture");
    f.wire[0][2]=-150;f.wire[1][2]=-65;
    const auto edgeWire=render(1000);lit=0;for(auto p:edgeWire)lit+=(p&0xffffff)!=0;
    Check(lit>10,"wire remains visible with one handle outside the viewport");
    f.wire[0][0]=f.wire[1][0]=10;f.wire[0][2]=-10;f.wire[1][2]=10;
    const auto closeWire=render(1000);lit=0;for(auto p:closeWire)lit+=(p&0xffffff)!=0;
    Check(lit>30,"close stretched wire has a continuous screen ribbon instead of rejected world quad corners");
    f.wireValid=0;
    f.hint={};f.nativeHint={};f.pouch.valid=0;f.menu.open=1;f.menu.serial=1;f.menu.total=f.menu.count=3;
    lstrcpyW(f.menu.caption[0],L"\u041e\u0422\u041a\u0420\u042b\u0422\u042c \u0414\u0412\u0415\u0420\u042c");
    lstrcpyW(f.menu.caption[1],L"FERMER LA BO\u00ceTE");
    lstrcpyW(f.menu.caption[2],L"CANCEL");
    f.hint.ref=81;f.hint.primary=Action::Open;f.hint.key[0]=Key::Y;f.hint.position[0]=55;
    const auto withoutNative=render(1120);
    for(auto p:withoutNative)Check(!(p&0xffffff),"no custom list or preview is drawn while Y waits for the native menu");
    f.wrist[0].valid=0;
    const auto missingHand=render(1120);
    for(auto p:missingHand)Check(!(p&0xffffff),"the old menu stays gone when tracking drops");
    f.wrist[0].valid=1;

    // Draw from Camera's frame snapshot, including the native-list-only gate.
    auto bridgeFrame=f;bridgeFrame.tick=GetTickCount();
    device->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0);
    const auto before=Snapshot();
    Draw(device,target,ProjectPoint,nullptr,view,head,bridgeFrame,true,0,0,
         NativeWristHud::Menu|NativeWristHud::LeftWeaponAmmo|NativeWristHud::RightWeaponAmmo);
    const auto after=Snapshot();
    Check(after.frames==before.frames+1&&after.nativeMenus==before.nativeMenus+1,
          "owned Y menu is counted through the native-list Draw bridge");
    Check(after.weaponAmmo[0]==before.weaponAmmo[0]+1&&after.weaponAmmo[1]==before.weaponAmmo[1]+1,
          "independent stock ammo readouts are counted for both hands");
    Check(SUCCEEDED(device->GetRenderTargetData(target,copy)),"action bridge readback");
    D3DLOCKED_RECT bridgePixels{};
    Check(SUCCEEDED(copy->LockRect(&bridgePixels,nullptr,D3DLOCK_READONLY)),"action bridge pixels");
    for(unsigned y=0;y<512;++y)for(unsigned x=0;x<512;++x)
        Check(!(reinterpret_cast<const DWORD*>(static_cast<const char*>(bridgePixels.pBits)+y*bridgePixels.Pitch)[x]&0xffffff),
              "the overlay doesn't paint a second action menu");
    copy->UnlockRect();
    bridgeFrame.reveal=0;
    bridgeFrame.menu={};const auto noMenu=Snapshot().frames;
    Draw(device,target,ProjectPoint,nullptr,view,head,bridgeFrame,true,0,0,0);
    Check(Snapshot().frames==noMenu,"native list gate still excludes ordinary gameplay hints");
    bridgeFrame.reveal=VRContextUILogic::Info;
    Draw(device,target,ProjectPoint,nullptr,view,head,bridgeFrame,true,0,0,0);
    Check(Snapshot().frames==noMenu+1,"Y information passes the bridge without a pickup menu");
    f.menu={};f.hint={};eye=0;
    f.inventoryOpen=1;const auto hintsBefore=Snapshot().hints;const auto closePda=render(1000);
    for(auto p:closePda)Check(!(p&0xffffff),"inventory remains free of the hand HUD and dashboard");
    Check(Snapshot().hints==hintsBefore,"inventory suppresses world action labels");

    f.inventoryOpen=0;f.reveal=VRContextUILogic::Actions;f.menu.open=1;
    Ring quick{};quick.frame.open=1;quick.frame.count=quick.frame.total=3;
    Assets assets;assets.Init(device);quick.source={Assets::Address(assets.exe.data()),1,ResolveFixture};
    NativeInventoryMesh::Model assembled;
    Check(NativeInventoryMesh::Read(quick.source,fixtureItem,true,ReadAssetBytes,assembled)&&assembled.parts.size()==3,
          "load the rigid components and decal of the native gun");
    Check(assembled.size[0]==18&&assembled.size[1]==9&&assembled.size[2]==.25f&&
          assembled.parts[0].vertices[2].position[1]==assembled.parts[1].vertices[0].position[1],
          "rigid mesh components meet at the authored seam without applying the bind transform twice");
    Check(assembled.parts[1].vertices[0].color==0xff404040,"mesh keeps the game vertex tint");
    Check(assembled.parts[0].indices==std::vector<std::uint16_t>{0,1,2,2,1,3},
          "native list retains each triangle and its authored winding");
    std::uint16_t separate[]{1,6,0,1,2,3,4,5};std::vector<std::uint16_t> triangles;
    NativeInventoryMesh::Detail::Inspect<decltype(&ReadAssetBytes)> layout{quick.source.exe,ReadAssetBytes};
    Check(layout.Indices(Assets::Address(separate),6,true,triangles)&&triangles==std::vector<std::uint16_t>{0,1,2,3,4,5},
          "two disjoint triangles do not form a strip between weapon parts");
    unsigned char modifier[0x14]{};
    Assets::Put(assets.item,0x6C,fixtureItem);Assets::Put(assets.item,0x84,Assets::Address(modifier));
    Assets::Put(modifier,4,2u);Assets::Put(modifier,0x10,std::uint16_t(2));
    NativeInventoryMesh::Model withoutHidden;
    Check(NativeInventoryMesh::Read(quick.source,fixtureItem,true,ReadAssetBytes,withoutHidden)&&withoutHidden.parts.size()==2&&withoutHidden.size[0]==8,
          "rigid parts hidden by the native bone modifier are omitted");
    Assets::Put(modifier,4,0u);
    unsigned char packed[0x148]{},child[0x70]{},locators[16]{},locatorPoolRoot[16]{},caseTable[28]{},caseBlock[20]{};
    packedFixture=Assets::Address(packed);
    Assets::Put(assets.item,0x8C,Assets::Address(caseTable));Assets::Put(assets.item,0x3C,Assets::Address(child));
    Assets::Put(packed,4,Assets::Address(child));
    Assets::Put(child,0,NativeInventoryMesh::Detail::Identity);
    Assets::Put(child,0x24,80.f);Assets::Put(child,0x50,Assets::Address(assets.locator));
    Assets::Put(child,0x60,packedFixture);Assets::Put(child,0x68,6u);
    Assets::Put(assets.exe.data(),NativeInventoryMesh::Detail::LocatorPoolRva,Assets::Address(locatorPoolRoot));
    Assets::Put(locatorPoolRoot,0xC,Assets::Address(locators));Assets::Put(locators,4,0x70u);
    Assets::Put(locators,8,1u);Assets::Put(locators,0xC,Assets::Address(child));
    Assets::Put(caseTable,4,Assets::Address(caseBlock));Assets::Put(caseTable,8,Assets::Address(caseBlock));
    for(unsigned offset:{0xCu,0x10u,0x14u,0x18u})Assets::Put(caseTable,offset,1u);
    Assets::Put(caseBlock,8,1u);Assets::Put(caseBlock,0x10,44u);
    NativeInventoryMesh::Model withPacking,shell;
    Check(NativeInventoryMesh::Read(quick.source,fixtureItem,false,ReadAssetBytes,withPacking)&&
          NativeInventoryMesh::Read(quick.source,fixtureItem,false,ReadAssetBytes,shell,false,true)&&
          withPacking.parts.size()==2*shell.parts.size()&&shell.parts.size()==3,
          "case wheel art excludes the exact packed model even while it is attached to the shell");
    Assets::Put(caseBlock,8,2u);
    Check(!NativeInventoryMesh::Read(quick.source,fixtureItem,false,ReadAssetBytes,shell,false,true),
          "unverified case contents do not fall back to unfiltered art");
    Assets::Put(assets.item,0x8C,0u);Assets::Put(assets.item,0x3C,0u);packedFixture=0;
    Check(PreviewWidth(3,true)<PreviewWidth(18,true)&&PreviewWidth(120,true)<=.094f,
          "a small prop stays smaller than a pistol and a rifle fits the ring");
    for(unsigned i=0;i<3;++i)quick.frame.entries[i].ref=41+i;
    quick.frame.entries[0].type=2;quick.frame.entries[0].flags=VRInventoryUI::Firearm;
    quick.frame.entries[1].type=0x28;quick.frame.entries[1].flags=VRInventoryUI::Melee;
    quick.frame.entries[2].type=ItemPolicy::Bomb;
    lstrcpyW(quick.frame.entries[0].name,L"Silverballer");
    VRWristRing::Wrist ringWrist{{-.18f,-.117f,.493f},{1,0,0,0,0,-1,0,1,0}};quick.wrist=ringWrist;
    for(unsigned i=0;i<3;++i)render(1000,&quick);
    const auto centerX=[](const std::vector<DWORD>& pixels){
        unsigned count=0;float x=0;
        for(unsigned i=0;i<pixels.size();++i)if(pixels[i]&0xffffff){x+=float(i%512);++count;}
        Check(count>100&&count<7000,"only the compact 3D wheel and item name are drawn over gameplay");
        return x/count;
    };
    const auto oldRing=Snapshot();
    const auto captionsBefore=captionCalls;
    eye=-3.2f;const auto quickLeft=render(1000,&quick);
    eye=3.2f;const auto quickRight=render(1000,&quick);
    Check(std::fabs(centerX(quickLeft)-centerX(quickRight))>20,"the miniature ring has physical stereo disparity");
    quick.wrist.position[0]+=.11f;const auto quickMoved=render(1000,&quick);
    Check(std::fabs(centerX(quickMoved)-centerX(quickRight))>35,"the closed world view can track the moved wrist");
    const auto newRing=Snapshot();
    Check(newRing.ringFrames==oldRing.ringFrames+3&&newRing.ringModels==oldRing.ringModels+9&&newRing.ringTextured==oldRing.ringTextured+9&&
          newRing.inventoryDraws==oldRing.inventoryDraws,"ring draws without requesting the modal inventory");
    Check(captionCalls==captionsBefore+3&&captionItem==41,"both eyes request the same native caption even without a native OSD pass");
    const auto orange=[](DWORD p){return (p>>16&255)>145&&(p>>8&255)*4<(p>>16&255)&&(p&255)<40;};
    Check(std::count_if(quickLeft.begin(),quickLeft.end(),orange)>100,"opaque geometry uses native material tint even with zero texture alpha");
    const auto darkOrange=[](DWORD p){const auto r=(p>>16)&255;return r>35&&r<68&&(p>>8&255)*4<r&&(p&255)<20;};
    Check(std::count_if(quickLeft.begin(),quickLeft.end(),darkOrange)>100,"native vertex tint keeps the adjoining dark surface dark");
    const auto green=[](DWORD p){return (p>>8&255)>(p>>16&255)+25&&(p>>8&255)>(p&255)+25;};
    Check(std::none_of(quickLeft.begin(),quickLeft.end(),green),"geometry under the authored alpha cutoff never leaks into the preview");
    f.tick=quick.frame.tick=GetTickCount();
    Draw(device,target,ProjectPoint,nullptr,view,head,f,false,1024,0,0);
    Draw(device,target,ProjectPoint,nullptr,view,head,f,false,1024,1,0,&quick.frame,&ringWrist,&quick.source);
    Check(Snapshot().ringFrames==newRing.ringFrames,"opening waits until both eyes can see the same ring");
    Draw(device,target,ProjectPoint,nullptr,view,head,f,false,1025,0,0,&quick.frame,&ringWrist,&quick.source);
    Draw(device,target,ProjectPoint,nullptr,view,head,f,false,1025,1,0);
    Check(Snapshot().ringFrames==newRing.ringFrames+2,"closing leaves the last stereoscopic ring pair complete");
    const auto fillCutout=[&](DWORD color){
        D3DLOCKED_RECT covered{};
        Check(SUCCEEDED(assets.texture[1]->LockRect(0,&covered,nullptr,0)),"lock the cutout texture");
        for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x)
            reinterpret_cast<DWORD*>(static_cast<char*>(covered.pBits)+y*covered.Pitch)[x]=color;
        assets.texture[1]->UnlockRect(0);
    };
    fillCutout(0xc800ff00);
    const auto cutoutPixels=render(1000,&quick);
    fillCutout(0xff00ff00);
    Check(std::count_if(cutoutPixels.begin(),cutoutPixels.end(),green)>100&&cutoutPixels==render(1000,&quick),
        "pixels above the native cutoff fully cover the gun even when the material also advertises blending");
    const float trackingOrigin[3]{},trackingWrist[]{-.07f,-.117f,-.493f};
    const float identity[]{1,0,0,0,1,0,0,0,1},roll[]{0,-1,0,1,0,0,0,0,1};
    VRWristRing::TrackedWrist(trackingOrigin,identity,trackingWrist,roll,quick.wrist);
    const auto rolled=quick.wrist.At(VRWristRing::Hover);
    Check(std::fabs(rolled.x-trackingWrist[0])<.0001f&&std::fabs(rolled.y-trackingWrist[1]-VRWristRing::Hover.y)<.0001f,
          "hover stays on the palmar side after controller roll");
    Check(render(1000,&quick)!=cutoutPixels,"the whole native preview follows wrist rotation");
    ResetRingDevice();copy->Release();target->Release();device->Release();api->Release();DestroyWindow(window);
    std::puts("VR UI GPU: native-only action menu, wrist prompt routing and D3D state restoration PASS");
}
