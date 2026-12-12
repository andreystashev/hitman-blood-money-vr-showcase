#include "pickup_outline_native.cpp"
#include <array>
#include <cassert>
#include <cstdio>

namespace {
PickupOutlineNative::CacheKey key{1,7,0x1000,0x2000,true};
PickupOutlineBridge::Frame offered;
unsigned polls=0;
bool provided=true;
PickupOutlineNative::CacheKey Key(){return key;}
bool Poll(PickupOutlineBridge::Frame& output){
    ++polls;output=offered;return provided;
}
std::uint32_t Source(void* instance){
    return PickupOutlineNative::MatchSource(instance,PickupOutlineNative::Selection());
}
struct Object {
    std::array<std::uint32_t,2> object{};
    std::array<std::uint32_t,25> locator{};
    std::array<std::uint32_t,4> instance{};
    Object(){
        object[1]=Address(locator.data());locator[0x60/4]=Address(object.data());
        instance[2]=Address(locator.data());
    }
    static std::uint32_t Address(void* p){return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p));}
};
void Select(Object* item){
    offered={};offered.tick=GetTickCount();offered.enabled=1;
    if(item){offered.items[0].ref=47;offered.items[0].object=Object::Address(item->object.data());}
}
std::uint32_t heldObject=0;
std::uint32_t ReadHeld(){return heldObject;}
struct BatchCall {void* const* first;unsigned count;std::uint32_t selected;bool heldMesh;};
BatchCall batchCalls[4]{};
unsigned batchCallCount=0;
void __thiscall RecordBatch(void*,void*,void* const* instances,unsigned count,void*){
    assert(batchCallCount<4);
    const auto selected=PickupOutlineNative::object;
    batchCalls[batchCallCount++]={instances,count,selected,PickupOutlineNative::indexCapture!=nullptr};
    if(selected){
        const auto* frame=PickupOutlineNative::selection;
        assert(count==1&&frame&&frame->items[0].object==selected);
    }else assert(!PickupOutlineNative::selection);
}
}
int main(){
    static_assert(sizeof(void*)==4,"Actual native draw-source regression is x86.");
    using namespace PickupOutlineNative;
    PickupOutline::reader=Poll;readCacheKey=Key;
    Object weapon,other,attachment;
    {
        const auto before=scopes.load();
        const auto scopedInstance=reinterpret_cast<std::uintptr_t>(other.instance.data());
        for(unsigned i=0;i<260;++i){
            Scope unselected(0,scopedInstance);
            assert(drawInstance==scopedInstance&&!object&&!selection);
        }
        assert(!drawInstance&&scopes.load()==before+256);
        FlushScopes();
        assert(scopes.load()==before+260);
    }
    attachment.locator[0x50/4]=Object::Address(weapon.locator.data());
    {
        SnapshotCache cache;
        CacheKey scope{1,7,0x1000,0x2000,true};
        bool selected=false;
        unsigned reads=0,clockReads=0,tick=1000;
        const auto read=[&](PickupOutlineBridge::Frame& frame){
            ++reads;frame.enabled=1;frame.tick=1000;frame.items[0].ref=selected?47:0;return true;
        };
        const auto clock=[&]{++clockReads;return tick;};
        for(unsigned mesh=0;mesh<300;++mesh)assert(!cache.Get(scope,read,clock));
        assert(reads==1&&clockReads==0);
        ++scope.generation;selected=true;
        assert(cache.Get(scope,read,clock));
        tick+=101;assert(!cache.Get(scope,read,clock));
        scope.eligible=false;assert(!cache.Get(scope,read,clock));
        assert(reads==2&&clockReads==2);
    }
    Select(&weapon);
    {
        unsigned blocks=0,words=0;
        bool allowBlocks=true;
        const auto read=[&](std::uintptr_t address,auto& value){
            if constexpr(std::is_same_v<std::remove_reference_t<decltype(value)>,LocatorLink>){
                ++blocks;return allowBlocks&&ReadNative(address,value);
            }else {++words;return ReadNative(address,value);}
        };
        const auto instance=Object::Address(attachment.instance.data());
        const std::uint32_t targets[]{offered.items[0].object,0};
        assert(Match(instance,targets,read)==targets[0]&&blocks==2&&words==2);
        allowBlocks=false;blocks=words=0;
        assert(Match(instance,targets,read)==targets[0]&&blocks==2&&words==5);
    }
    // Dense visible bodies/background still enter the native draw hook. Their
    // rejection must not repeatedly call the Hands/Reload bridge providers.
    // Each eye retains its current view; Source caches selected IDs only.
    for(unsigned eye=0;eye<2;++eye){
        for(unsigned mesh=0;mesh<300;++mesh)assert(!Source(other.instance.data()));
        assert(Source(weapon.instance.data())==Object::Address(weapon.object.data()));
        assert(Source(attachment.instance.data())==Object::Address(weapon.object.data()));
    }
    assert(polls==1);
    // A new selection from tracking during a native draw cannot invalidate
    // its already matched mesh or redirect its outline to another object.
    WithDrawSource(weapon.instance.data(),[&]{
        const auto selected=Object::Address(weapon.object.data());
        assert(object==selected&&selection&&selection->items[0].object==selected);
        Select(&other);assert(!Source(other.instance.data()));
        assert(selection->items[0].object==selected);
    });
    assert(!object&&!selection&&polls==1);
    // An object hierarchy can change during one render: recheck its parent
    // chain rather than caching native object ownership by instance address.
    attachment.locator[0x50/4]=0;assert(!Source(attachment.instance.data()));assert(polls==1);
    // A new render frame observes a new grip candidate, without retaining the
    // prior selected object even if both instances use the same model.
    Select(&other);++key.generation;
    assert(Source(other.instance.data())==Object::Address(other.object.data()));
    assert(!Source(weapon.instance.data())&&polls==2);
    // Empty/failed snapshots are the common case near a pile of bodies. Cache
    // those too, then allow the next actual frame to discover a candidate.
    Select(nullptr);++key.generation;
    for(unsigned mesh=0;mesh<300;++mesh)assert(!Source(other.instance.data()));
    assert(polls==3);
    Select(&weapon);++key.generation;provided=false;
    for(unsigned mesh=0;mesh<300;++mesh)assert(!Source(weapon.instance.data()));
    assert(polls==4);
    provided=true;++key.generation;assert(Source(weapon.instance.data()));assert(polls==5);
    // Same generation during a paused Present: all three identities must
    // independently invalidate. Do not reuse scene/actor/recenter selections.
    Select(&other);++key.scene;assert(Source(other.instance.data())&&polls==6);
    Select(&weapon);++key.player;assert(Source(weapon.instance.data())&&polls==7);
    Select(&other);++key.reference;assert(Source(other.instance.data())&&polls==8);
    key.eligible=false;
    for(unsigned mesh=0;mesh<300;++mesh)assert(!Source(other.instance.data()));
    assert(polls==8);
    Select(&weapon);key.eligible=true;assert(Source(weapon.instance.data())&&polls==9);
    // Preserve the original 100 ms freshness requirement even if generation
    // stalls; a later provider update is consumed at the next frame boundary.
    ++key.generation;offered.tick=GetTickCount()-101;
    assert(!Source(weapon.instance.data())&&polls==10);
    offered.tick=GetTickCount();assert(!Source(weapon.instance.data())&&polls==10);
    ++key.generation;assert(Source(weapon.instance.data())&&polls==11);
    // Invalid shared-contract metadata must never expose a native target.
    ++key.generation;offered.version=PickupOutlineBridge::Version+1;
    assert(!Source(weapon.instance.data())&&polls==12);
    ++key.generation;offered.version=PickupOutlineBridge::Version;offered.bytes=0;
    assert(!Source(weapon.instance.data())&&polls==13);
    // A shared render batch must isolate the chosen weapon and its selected
    // attachment while leaving the remaining ranges grouped.
    Select(&weapon);++key.generation;
    attachment.locator[0x50/4]=Object::Address(weapon.locator.data());
    void* instances[]{other.instance.data(),other.instance.data(),attachment.instance.data(),
        weapon.instance.data(),other.instance.data()};
    originalBatch=RecordBatch;
    Batch(nullptr,nullptr,nullptr,instances,5,nullptr);
    const auto selected=Object::Address(weapon.object.data());
    assert(batchCallCount==4&&batchCalls[0].first==instances&&batchCalls[0].count==2&&!batchCalls[0].selected);
    assert(batchCalls[1].first==instances+2&&batchCalls[1].count==1&&batchCalls[1].selected==selected);
    assert(batchCalls[2].first==instances+3&&batchCalls[2].count==1&&batchCalls[2].selected==selected);
    assert(batchCalls[3].first==instances+4&&batchCalls[3].count==1&&!batchCalls[3].selected&&polls==14);
    assert(!object&&!selection);
    Select(nullptr);++key.generation;batchCallCount=0;
    Batch(nullptr,nullptr,nullptr,instances,5,nullptr);
    assert(batchCallCount==1&&batchCalls[0].count==5&&!batchCalls[0].selected&&polls==15);
    // A scene item with no selected outline still rebases the root mesh and
    // the exact transforms of nested meshes, even across a shared material.
    Object detail;
    detail.locator[0x50/4]=Object::Address(attachment.locator.data());
    void* carried[]{weapon.instance.data(),attachment.instance.data(),detail.instance.data(),other.instance.data()};
    heldObject=selected;readHeldPack=ReadHeld;batchCallCount=0;
    Batch(nullptr,nullptr,nullptr,carried,4,nullptr);
    assert(batchCallCount==4&&polls==15&&!indexCapture);
    for(unsigned i=0;i<4;++i)assert(batchCalls[i].first==carried+i&&batchCalls[i].count==1&&batchCalls[i].heldMesh==(i<3));
    readHeldPack=nullptr;
    PickupOutline::reader=nullptr;assert(!Source(weapon.instance.data()));
    std::puts("Native outline draw-source: one provider poll per frame, dense unselected meshes, current ownership, negative cache, identity/UI invalidation and stale contract rejection PASS");
}
