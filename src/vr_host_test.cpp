#define wmain HostEntryPoint
#include "vr_host.cpp"
#undef wmain
#include <cassert>
#include <limits>
#include <memory>
#include "vr_ipc_fixture.hpp"
#include "gpu_frame_meta_test.hpp"

int main() {
    MetaGPUFixture::Run(false);MetaGPUFixture::Run(true);
    {
        CapturedEye pair[2];std::uint64_t barrier=0;
        auto put=[&](unsigned eye,std::uint64_t id,DWORD tick,unsigned kind=VRIPC::kSceneFrame){
            auto& source=pair[eye];source.sequence+=2;source.metadata={};
            source.metadata.width=1920;source.metadata.height=1080;source.metadata.frameId=id;
            source.metadata.tick=tick;source.metadata.poseValid=kind;
        };
        auto choose=[&](DWORD now=100){return ChooseFrames(pair,now,barrier,true);};
        put(0,11,90);put(1,12,100);assert(choose().scene&&!choose().pendingScenePair);
        put(0,13,100);pair[0].metadata.headPosition[0]=1;
        auto decision=choose();assert(decision.pendingScenePair&&!decision.scene&&!decision.canDisplay);
        // Compatibility switch retains the latest-eye baseline for comparison.
        assert(ChooseFrames(pair,100,barrier,false).scene);
        put(1,14,100);assert(choose().scene&&!choose().pendingScenePair);
        put(0,15,100);put(1,15,100);assert(choose().pendingScenePair);
        put(1,18,100);assert(choose().scene); // Dropped captures consume IDs.
        put(0,19,90);put(1,22,100);pair[0].metadata.sensorTime=3;pair[1].metadata.sensorTime=3.09;
        assert(choose().scene); // Bounded pose latch expiration is valid.
        put(0,23,100,VRIPC::kScopeFrame);assert(choose().scope&&barrier==23);
        put(0,24,100);assert(!choose().canDisplay); // Old pre-scope right eye.
        put(1,25,100);assert(choose().scene);
        put(0,26,100,VRIPC::kContextFrame);assert(choose().context&&barrier==26);
        put(0,27,100);assert(!choose().canDisplay);
        put(1,28,100);assert(choose().scene);
        put(0,29,100,VRIPC::kUiFrame);assert(choose().canDisplay&&!choose().pendingScenePair&&barrier==29);
        put(0,30,100);put(1,31,100);pair[1].metadata.width=2560;
        assert(!choose().scene&&!choose().pendingScenePair); // Resize is still gated.
        put(1,31,100);assert(choose().scene);
        assert(!choose(351).canDisplay); // Stalls cannot form fresh pairs.
        put(0,32,0xfffffff0u);put(1,33,10);assert(choose(10).scene);
        const auto base=ScenePair::Stamp+100;
        put(0,base,100);put(1,base+3,100);
        assert(ChooseFrames(pair,100,barrier,false).pendingScenePair);
        put(0,base+2,100);
        assert(ChooseFrames(pair,100,barrier,false).scene);
        assert(ChooseFrames(pair,100,barrier,false,false).pendingScenePair);
        put(0,base+4,100,VRIPC::kUiFrame);
        assert(ChooseFrames(pair,100,barrier,false).canDisplay);
        put(0,base+2,100);
        assert(!ChooseFrames(pair,100,barrier,false).scene);
        pair[1].omittedMono=true;assert(!choose(10).canDisplay);
    }
    {
        VRIPCFixture monoFixture;CapturedEye mono[2];bool changed[2]{};std::uint64_t barrier=0;
        auto put=[&](unsigned side,unsigned kind,std::uint64_t id,LONG sequence,unsigned color){
            auto* slot=monoFixture.Eye(side,16u*16*4);slot->metadata={};slot->metadata.width=slot->metadata.height=16;
            slot->metadata.stride=64;slot->metadata.tick=100;slot->metadata.frameId=id;slot->metadata.poseValid=kind;
            slot->metadata.headOrientation[3]=1;for(auto& f:slot->metadata.fov)f=1;
            slot->sequence=sequence;std::memset(slot->pixels,color,1024);
        };
        auto read=[&](){ReadEyes(*monoFixture.shared,mono,0,changed);};
        auto choose=[&](){return ChooseFrames(mono,100,barrier);};
        put(0,VRIPC::kSceneFrame,1,2,11);put(1,VRIPC::kSceneFrame,2,2,22);read();assert(choose().scene);
        assert(StableSceneRead(*monoFixture.shared,mono));
        // Both per-eye reads may be individually valid while the pair crosses
        // two publications. A final seqlock check prevents old-left/new-right.
        put(0,VRIPC::kSceneFrame,3,4,33);put(1,VRIPC::kSceneFrame,4,4,44);
        assert(ReadEye(monoFixture.shared->eyes[1],mono[1],0));
        assert(!StableSceneRead(*monoFixture.shared,mono));
        auto crossed=ChooseFrames(mono,100,barrier,true,StableSceneRead(*monoFixture.shared,mono));
        assert(crossed.pendingScenePair&&!crossed.canDisplay);
        read();assert(StableSceneRead(*monoFixture.shared,mono)&&ChooseFrames(mono,100,barrier,true).scene);
        monoFixture.shared->eyes[0].sequence=5;assert(!StableSceneRead(*monoFixture.shared,mono)); // Writer in progress.
        monoFixture.shared->eyes[0].sequence=4;monoFixture.shared->eyes[0].transportEpoch=1;
        assert(!StableSceneRead(*monoFixture.shared,mono));
        monoFixture.shared->eyes[0].transportEpoch=0;
        // Restore the fixture's original scene for its scope/mono transitions.
        put(0,VRIPC::kSceneFrame,1,2,11);put(1,VRIPC::kSceneFrame,2,2,22);mono[0]={};mono[1]={};read();
        put(1,VRIPC::kScopeFrame,3,4,33);read();assert(choose().scope&&choose().monoEye==1);
        // A committed right-source scope can have the same sequence as the
        // next left-source scope/menu. Matching counters cannot retain its pixels.
        CapturedEye committed;committed.uploaded=true;committed.uploadedSequence=4;committed.uploadedFrameId=3;
        assert(committed.HasUploaded(mono[1]));
        put(0,VRIPC::kUiFrame,4,4,44);put(1,VRIPC::kUiFrame,4,6,44);read();
        assert(!committed.HasUploaded(mono[0]));
        committed.uploadedFrameId=4;assert(committed.HasUploaded(mono[0]));
        committed.uploaded=false;assert(!committed.HasUploaded(mono[0]));
        assert(changed[0]&&!changed[1]&&mono[1].omittedMono&&mono[1].pixels.front()==33);
        assert(mono[1].duplicateMonoReads==1&&mono[1].duplicateMonoBytes==1024);
        assert(choose().canDisplay&&!choose().scope&&choose().monoEye==0);read();assert(mono[1].duplicateMonoReads==1);
        put(0,VRIPC::kSceneFrame,5,6,55);monoFixture.shared->eyes[1].sequence=7;read();assert(!choose().canDisplay);
        put(1,VRIPC::kSceneFrame,6,8,66);read();assert(choose().scene&&mono[1].pixels.back()==66);
        for(auto kind:{VRIPC::kUiFrame,VRIPC::kContextFrame,VRIPC::kScopeFrame}){
            const auto before=mono[1].duplicateMonoReads;put(0,kind,10+kind,10+kind*2,77);put(1,kind,10+kind,20+kind*2,77);read();
            assert(mono[1].duplicateMonoReads==before+1&&choose().canDisplay&&choose().monoEye==0);
            read();assert(mono[1].duplicateMonoReads==before+1);
        }
        // Independent right-only mono input and recorded pixel slots retain
        // their old protocol; only a proven duplicate can be omitted.
        put(1,VRIPC::kContextFrame,40,40,88);read();assert(!mono[1].omittedMono&&choose().monoEye==1);
        put(0,VRIPC::kContextFrame,40,42,88);read();assert(mono[1].omittedMono);
        put(0,VRIPC::kSceneFrame,41,44,99);read();assert(!mono[1].omittedMono&&choose().monoEye==1);
    }
    // Exercise the real shared-memory reader: one changed frame is counted
    // once; an unfinished producer write cannot replace the last valid pixels.
    VRIPCFixture fixture;auto* shared=fixture.Eye(0,1024);
    CapturedEye readEye;
    shared->metadata.width=16;shared->metadata.height=16;shared->metadata.stride=64;
    shared->metadata.poseValid=VRIPC::kUiFrame;shared->metadata.tick=GetTickCount();
    shared->metadata.frameId=7;shared->sequence=2;
    std::memset(shared->pixels,0x7f,1024);
    assert(ReadEye(*shared,readEye,shared->metadata.tick));
    assert(readEye.readCalls==1&&readEye.pixels.size()==1024&&readEye.pixels[1023]==0x7f);
    assert(!ReadEye(*shared,readEye,shared->metadata.tick)&&readEye.readCalls==1);
    shared->sequence=3;shared->pixels[0]=0;
    assert(!ReadEye(*shared,readEye,0)&&readEye.pixels[0]==0x7f);
    shared->sequence=4;
    assert(ReadEye(*shared,readEye,0)&&readEye.pixels[0]==0&&readEye.readCalls==2);
    // The consumer view exists before the producer commits a native 4K frame.
    shared=fixture.Eye(0,3840u*2160*4);
    shared->metadata.width=3840;shared->metadata.height=2160;shared->metadata.stride=3840*4;
    shared->metadata.frameId=8;shared->sequence=6;
    std::memset(shared->pixels,0x39,3840u*2160*4);
    assert(ReadEye(*shared,readEye,0)&&readEye.pixels.size()==3840u*2160*4&&readEye.pixels.back()==0x39);
    // GPU-only slots need not commit any CPU pixel storage. Never read them
    // without a compatible consumer, even when dimensions are otherwise valid.
    VRIPCFixture gpuOnly;auto& gpuEye=gpuOnly.shared->eyes[0];
    gpuEye.sequence=2;gpuEye.transport=VRIPC::kGPU;gpuEye.transportEpoch=1;
    gpuEye.metadata=shared->metadata;CapturedEye rejected;
    assert(!ReadEye(gpuEye,rejected,0)&&!rejected.sequence&&rejected.pixels.empty());
    // A CPU/GPU epoch transition can reuse the same seqlock value.
    shared->transportEpoch=1;std::memset(shared->pixels,0x47,3840u*2160*4);
    assert(ReadEye(*shared,readEye,0)&&readEye.transportEpoch==1&&readEye.pixels.back()==0x47);
    CapturedEye oldUpload;oldUpload.uploaded=true;oldUpload.uploadedSequence=readEye.sequence;
    oldUpload.uploadedFrameId=readEye.metadata.frameId;
    assert(!oldUpload.HasUploaded(readEye));oldUpload.uploadedTransportEpoch=1;assert(oldUpload.HasUploaded(readEye));

    VRIPC::EyeMetadata metadata{};
    metadata.width=1280;metadata.height=720;metadata.stride=5120;
    metadata.frameId=1;metadata.poseValid=VRIPC::kUiFrame;
    metadata.sensorTime=std::numeric_limits<double>::quiet_NaN();
    metadata.headOrientation[0]=std::numeric_limits<float>::quiet_NaN();
    assert(ValidMetadata(metadata));
    metadata.poseValid=VRIPC::kContextFrame;assert(ValidMetadata(metadata));
    metadata.poseValid=VRIPC::kScopeFrame;
    assert(!ValidMetadata(metadata));
    metadata.sensorTime=0;metadata.headOrientation[0]=0;metadata.headOrientation[3]=1;
    for(auto& tangent:metadata.fov)tangent=1;
    assert(ValidMetadata(metadata));
    metadata.poseValid=VRIPC::kSceneFrame;assert(ValidMetadata(metadata));
    metadata.poseValid=99;assert(!ValidMetadata(metadata));
    metadata.poseValid=VRIPC::kScopeFrame;
    metadata.fov[2]=std::numeric_limits<float>::infinity();assert(!ValidMetadata(metadata));
    metadata.fov[2]=1;metadata.stride=metadata.width*3;assert(!ValidMetadata(metadata));

    const ovrFovPort nativeFov[2]={{1.1f,1.3f,1.6f,0.8f},{1.2f,1.0f,0.9f,1.4f}};
    const auto symmetric=SymmetricScopeFov(nativeFov);
    assert(symmetric.LeftTan==1.6f&&symmetric.RightTan==1.6f);
    assert(symmetric.UpTan==1.3f&&symmetric.DownTan==1.3f);

    const ovrFovPort squareFov{1,1,1,1};
    auto viewport=ScopeViewport(1728,1080,squareFov);
    assert(viewport.Size.w==1080&&viewport.Size.h==1080&&viewport.Pos.x==324&&viewport.Pos.y==0);
    viewport=ScopeViewport(1080,1728,squareFov);
    assert(viewport.Size.w==1080&&viewport.Size.h==1080&&viewport.Pos.x==0&&viewport.Pos.y==324);
    const ovrFovPort wideFov{1,1,1.5f,1.5f};
    viewport=ScopeViewport(1500,1000,wideFov);
    assert(viewport.Size.w==1500&&viewport.Size.h==1000&&viewport.Pos.x==0&&viewport.Pos.y==0);
    viewport=ScopeViewport(1728,1080,symmetric);
    // Equal pixel diameters should produce equal tangent-space diameters for
    // a round optic, allowing at most one pixel of integer crop rounding.
    const double horizontalPerPixel=2.0*symmetric.LeftTan/viewport.Size.w;
    const double verticalPerPixel=2.0*symmetric.UpTan/viewport.Size.h;
    assert(std::fabs(horizontalPerPixel/verticalPerPixel-1)<1.0/viewport.Size.w);
    assert(std::abs(viewport.Pos.x*2+viewport.Size.w-1728)<=1);
    assert(std::abs(viewport.Pos.y*2+viewport.Size.h-1080)<=1);
    const ovrFovPort narrowFov{1,1,0.1f,0.1f};
    viewport=ScopeViewport(1,1,narrowFov);
    assert(viewport.Size.w==1&&viewport.Size.h==1&&viewport.Pos.x==0&&viewport.Pos.y==0);
    viewport=ScopeViewport(1,1,wideFov);
    assert(viewport.Size.w==1&&viewport.Size.h==1);
    viewport=ScopeViewport(0,1080,squareFov);assert(viewport.Size.w==0&&viewport.Size.h==1080);
    const ovrFovPort invalidFov{0,0,1,1};
    viewport=ScopeViewport(1728,1080,invalidFov);assert(viewport.Size.w==1728&&viewport.Size.h==1080);

    ContextMenuConfig context;
    viewport=ContextViewport(1920,1080,context);
    assert(viewport.Pos.x==0&&viewport.Pos.y==0&&viewport.Size.w==1920&&viewport.Size.h==1080);
    context.left=100;context.top=200;context.right=450;context.bottom=600;
    viewport=ContextViewport(1920,1080,context);
    assert(viewport.Pos.x==192&&viewport.Pos.y==216&&viewport.Size.w==672&&viewport.Size.h==432);
    viewport=ContextViewport(17,19,context);
    assert(viewport.Pos.x==1&&viewport.Pos.y==3&&viewport.Size.w==7&&viewport.Size.h==9);
    context.left=500; // Reversed crop cannot silently remove the selected entry.
    viewport=ContextViewport(1920,1080,context);assert(viewport.Size.w==1920&&viewport.Pos.x==0);
    context.left=0;context.bottom=-1;
    viewport=ContextViewport(1920,1080,context);assert(viewport.Size.h==1080);
    context.top=std::numeric_limits<int>::max();context.bottom=std::numeric_limits<int>::min();
    viewport=ContextViewport(1920,1080,context);assert(viewport.Size.h==1080);

    ovrTrackingState tracking{};ovrPosef handPanel{};
    tracking.HeadPose.ThePose.Orientation.w=tracking.HandPoses[0].ThePose.Orientation.w=1;
    tracking.HeadPose.ThePose.Position={0,1.7f,0};tracking.HandPoses[0].ThePose.Position={-.3f,1.2f,-.5f};
    assert(!ContextPose(tracking,.4f,handPanel));
    tracking.StatusFlags=tracking.HandStatusFlags[0]=ovrStatus_OrientationTracked|ovrStatus_PositionTracked;
    assert(ContextPose(tracking,.4f,handPanel));
    assert(std::fabs(handPanel.Position.x+.3f)<1e-5f&&std::fabs(handPanel.Position.y-1.44f)<1e-5f&&
        std::fabs(handPanel.Position.z+.5f)<1e-5f&&handPanel.Orientation.w==1);
    tracking.HandPoses[0].ThePose.Orientation={0,0,1,0}; // Rolled wrist cannot invert menu text.
    assert(ContextPose(tracking,.4f,handPanel)&&handPanel.Orientation.w==1);
    tracking.HandPoses[0].ThePose.Position.z=.5f;assert(!ContextPose(tracking,.4f,handPanel));
    tracking.HandPoses[0].ThePose.Position.z=-.5f;tracking.HandStatusFlags[0]=ovrStatus_OrientationTracked;
    assert(!ContextPose(tracking,.4f,handPanel));
    tracking.HandStatusFlags[0]=tracking.StatusFlags;tracking.HeadPose.ThePose.Position.x=std::numeric_limits<float>::quiet_NaN();
    assert(!ContextPose(tracking,.4f,handPanel));

    CapturedEye eyes[2]{};
    std::uint64_t barrier=0;
    auto put=[&](unsigned eye,unsigned mode,std::uint64_t frameId,DWORD tick=100){
        eyes[eye].sequence+=2;eyes[eye].metadata.width=640;eyes[eye].metadata.height=480;
        eyes[eye].metadata.poseValid=mode;eyes[eye].metadata.frameId=frameId;eyes[eye].metadata.tick=tick;
    };
    auto decision=ChooseFrames(eyes,100,barrier);
    assert(!decision.canDisplay&&!decision.scene&&!decision.scope);
    put(0,VRIPC::kSceneFrame,9);put(1,VRIPC::kSceneFrame,10);
    decision=ChooseFrames(eyes,100,barrier);assert(decision.scene&&!decision.scope);
    put(0,VRIPC::kScopeFrame,11);
    decision=ChooseFrames(eyes,100,barrier);
    assert(decision.canDisplay&&decision.scope&&!decision.scene&&decision.monoEye==0&&barrier==11);
    assert(std::strcmp(decision.mode,"scope")==0); // One new scope frame is sufficient.
    put(1,VRIPC::kScopeFrame,12);
    decision=ChooseFrames(eyes,100,barrier);assert(decision.scope&&decision.monoEye==1&&barrier==12);
    put(0,VRIPC::kUiFrame,13);
    decision=ChooseFrames(eyes,100,barrier);
    assert(decision.canDisplay&&!decision.scope&&decision.monoEye==0&&std::strcmp(decision.mode,"ui")==0);
    put(1,VRIPC::kScopeFrame,14);
    decision=ChooseFrames(eyes,100,barrier);
    assert(decision.scope&&decision.monoEye==1&&barrier==14); // Older menu cannot cover new scope.
    put(0,VRIPC::kSceneFrame,15);
    decision=ChooseFrames(eyes,100,barrier);assert(!decision.scene&&decision.scope);
    put(1,VRIPC::kSceneFrame,16);
    decision=ChooseFrames(eyes,100,barrier);assert(decision.scene&&!decision.scope);

    // The host may miss one intermediate mode publication. A remembered scope
    // frame still bars the second pre-scope scene slot from a returning stereo pair.
    put(0,VRIPC::kScopeFrame,17);
    decision=ChooseFrames(eyes,100,barrier);assert(decision.scope&&barrier==17);
    put(0,VRIPC::kSceneFrame,18);
    decision=ChooseFrames(eyes,100,barrier);assert(!decision.scene&&!decision.canDisplay);
    put(1,VRIPC::kSceneFrame,19);
    decision=ChooseFrames(eyes,100,barrier);assert(decision.scene);

    put(0,VRIPC::kScopeFrame,20);put(1,VRIPC::kScopeFrame,20);
    decision=ChooseFrames(eyes,1100,barrier);assert(decision.scope); // Still fresh at 1000ms.
    decision=ChooseFrames(eyes,1101,barrier);
    assert(!decision.scope&&decision.canDisplay&&std::strcmp(decision.mode,"stale")==0);
    put(0,VRIPC::kUiFrame,21,1101);
    decision=ChooseFrames(eyes,1101,barrier);
    assert(!decision.scope&&std::strcmp(decision.mode,"ui")==0);
    put(0,VRIPC::kScopeFrame,22,0xFFFFFFF0u);put(1,VRIPC::kScopeFrame,22,0xFFFFFFF0u);
    decision=ChooseFrames(eyes,10,barrier);assert(decision.scope); // DWORD tick wrap remains fresh.
    put(0,VRIPC::kContextFrame,23,10);
    decision=ChooseFrames(eyes,10,barrier);assert(decision.context&&!decision.scope&&!decision.scene&&barrier==23);
    assert(std::strcmp(decision.mode,"context")==0);
    decision=ChooseFrames(eyes,261,barrier);assert(!decision.context&&std::strcmp(decision.mode,"ui")==0);
    put(1,VRIPC::kUiFrame,24,261);
    decision=ChooseFrames(eyes,261,barrier);assert(!decision.context&&decision.monoEye==1); // Pause overrides old hand list.
    put(0,VRIPC::kSceneFrame,25,300);put(1,VRIPC::kSceneFrame,26,400);
    decision=ChooseFrames(eyes,400,barrier);assert(decision.scene); // Conservative low-FPS tolerance.
    put(1,VRIPC::kSceneFrame,27,401);
    decision=ChooseFrames(eyes,401,barrier);
    assert(!decision.scene&&!decision.canDisplay); // Hold committed eye layer; no quad jump.
    put(0,VRIPC::kSceneFrame,28,410);
    decision=ChooseFrames(eyes,410,barrier);assert(decision.scene); // Recovers once both eyes update.
    decision=ChooseFrames(eyes,652,barrier);assert(!decision.scene&&!decision.canDisplay); // Both stopped: retain tracked layer.
    put(0,VRIPC::kSceneFrame,29,0xFFFFFFF0u);put(1,VRIPC::kSceneFrame,30,10);
    decision=ChooseFrames(eyes,10,barrier);assert(decision.scene);

    // Resolution switches arrive one alternating eye at a time. Retain the
    // committed layer until both source images have matching dimensions;
    // never upload a new-sized eye beside an old-sized image or menu slot.
    put(0,VRIPC::kSceneFrame,31,100);put(1,VRIPC::kSceneFrame,32,110);
    eyes[0].metadata.width=1280;eyes[0].metadata.height=720;
    decision=ChooseFrames(eyes,110,barrier);assert(!decision.scene&&!decision.canDisplay);
    eyes[1].metadata.width=1280;eyes[1].metadata.height=720;
    decision=ChooseFrames(eyes,110,barrier);assert(decision.scene);
    put(0,VRIPC::kUiFrame,33,120);
    eyes[0].metadata.width=1920;eyes[0].metadata.height=1080;
    decision=ChooseFrames(eyes,120,barrier);
    assert(decision.canDisplay&&!decision.scene&&decision.monoEye==0&&std::strcmp(decision.mode,"ui")==0);
    put(0,VRIPC::kSceneFrame,34,130);
    eyes[0].metadata.width=1728;eyes[0].metadata.height=1080;
    decision=ChooseFrames(eyes,130,barrier);assert(!decision.canDisplay&&!decision.scene);
    put(1,VRIPC::kSceneFrame,35,140);
    eyes[1].metadata.width=1728;eyes[1].metadata.height=1080;
    decision=ChooseFrames(eyes,140,barrier);assert(decision.scene);
    // The same guard covers a move from wide to portrait/small backbuffers.
    put(0,VRIPC::kSceneFrame,36,150);
    eyes[0].metadata.width=607;eyes[0].metadata.height=1080;
    decision=ChooseFrames(eyes,150,barrier);assert(!decision.canDisplay&&!decision.scene);
    put(1,VRIPC::kSceneFrame,37,160);
    eyes[1].metadata.width=607;eyes[1].metadata.height=1080;
    decision=ChooseFrames(eyes,160,barrier);assert(decision.scene);

    // Exercise the actual compositor layer assembly without a GPU/runtime.
    // A cropped hand list must never leak into inventory, pause or fallback.
    static ovrTrackingState menuTracking{};
    menuTracking.StatusFlags=menuTracking.HandStatusFlags[0]=ovrStatus_OrientationTracked|ovrStatus_PositionTracked;
    menuTracking.HeadPose.ThePose.Orientation.w=menuTracking.HandPoses[0].ThePose.Orientation.w=1;
    menuTracking.HeadPose.ThePose.Position={0,1.7f,0};menuTracking.HandPoses[0].ThePose.Position={-.3f,1.2f,-.5f};
    MetaRenderer renderer;
    renderer.width=1920;renderer.height=1080;
    renderer.contextMenu={true,.8f,100,200,450,600};
    renderer.getTracking=+[](ovrSession,double,ovrBool){return menuTracking;};
    renderer.getDisplayTime=+[](ovrSession,long long){return 1.0;};
    renderer.submit=+[](ovrSession,long long,const ovrViewScaleDesc* scale,const ovrLayerHeader* const* layers,unsigned count)->ovrResult{
        assert(scale&&scale->HmdSpaceToWorldScaleInMeters==1&&count==1&&layers[0]->Type==ovrLayerType_Quad);
        return ovrSuccess;
    };
    assert(renderer.Submit(0,true,0,true)&&renderer.contextAnchored);
    assert(!(renderer.quad.Header.Flags&ovrLayerFlag_HeadLocked)&&renderer.quad.Viewport.Pos.x==192&&
        renderer.quad.Viewport.Size.w==672&&std::fabs(renderer.quad.QuadSize.x-.8f)<1e-5f);
    menuTracking.HandStatusFlags[0]=0;
    assert(renderer.Submit(0,true,0,true)&&!renderer.contextAnchored);
    assert((renderer.quad.Header.Flags&ovrLayerFlag_HeadLocked)&&renderer.quad.Viewport.Pos.x==0&&
        renderer.quad.Viewport.Size.w==1920&&renderer.quad.QuadSize.x==renderer.panelWidth);
    menuTracking.HandStatusFlags[0]=menuTracking.StatusFlags;
    assert(renderer.Submit(0,true,0,false)&&!renderer.contextAnchored);
    assert(renderer.quad.Viewport.Size.w==1920&&(renderer.quad.Header.Flags&ovrLayerFlag_HeadLocked));
    // A missed alternating-eye deadline must re-submit the committed tracked
    // layer with its original poses/FOV, never manufacture a head-locked quad.
    renderer.layer.Header.Type=ovrLayerType_EyeFov;renderer.lastSceneSampleTime=3.75;
    renderer.layer.RenderPose[0].Orientation.w=renderer.layer.RenderPose[1].Orientation.w=1;
    renderer.layer.RenderPose[0].Position={-.0315f,1.7f,0};renderer.layer.RenderPose[1].Position={.0315f,1.7f,0};
    renderer.layer.Fov[0].LeftTan=1.1f;renderer.layer.Fov[1].RightTan=1.2f;
    renderer.submit=+[](ovrSession,long long,const ovrViewScaleDesc* scale,const ovrLayerHeader* const* layers,unsigned count)->ovrResult{
        assert(!scale&&count==1&&layers[0]->Type==ovrLayerType_EyeFov);
        const auto& layer=*reinterpret_cast<const ovrLayerEyeFov*>(layers[0]);
        assert(layer.SensorSampleTime==3.75&&layer.RenderPose[0].Position.x==-.0315f&&layer.RenderPose[1].Position.x==.0315f);
        assert(layer.Fov[0].LeftTan==1.1f&&layer.Fov[1].RightTan==1.2f);return ovrSuccess;
    };
    assert(!renderer.CanHoldScene()&&!renderer.HoldScene());
    renderer.SetRenderMode("scene");
    assert(!renderer.CanHoldScene()); // Merely selecting a mode commits no image.
    assert(renderer.Submit(3.75)&&renderer.CanHoldScene());
    for(unsigned stalled=0;stalled<3;++stalled)assert(renderer.HoldScene());
    assert(std::strcmp(renderer.renderMode,"scene_hold")==0);
    {
        // A source transport transition clears CapturedEye::uploaded but does
        // not destroy the committed compositor swapchains. Keep the tracked
        // scene, including its poses and sample time, through that transition.
        VRIPCFixture epoch;CapturedEye cached[2];bool changed[2]{};std::uint64_t special=0;
        cached[0].uploaded=cached[1].uploaded=true;
        auto put=[&](unsigned eye,std::uint64_t id){
            auto* slot=epoch.Eye(eye,16u*16*4);slot->metadata={};slot->metadata.width=slot->metadata.height=16;
            slot->metadata.stride=64;slot->metadata.tick=100;slot->metadata.frameId=id;
            slot->metadata.poseValid=VRIPC::kSceneFrame;slot->metadata.headOrientation[3]=1;
            for(auto& f:slot->metadata.fov)f=1;
            slot->transportEpoch=1;slot->sequence=2;std::memset(slot->pixels,0x44,1024);
        };
        epoch.shared->eyes[0].transportEpoch=epoch.shared->eyes[1].transportEpoch=1;
        put(0,51);ReadEyes(*epoch.shared,cached,0,changed);
        assert(!cached[0].uploaded&&!cached[1].uploaded&&changed[0]&&!changed[1]);
        auto decision=ChooseFrames(cached,100,special,true,StableSceneRead(*epoch.shared,cached));
        assert(!decision.canDisplay&&renderer.CanHoldScene());
        // A previously used UI texture must never win the fallback selection.
        renderer.quad.ColorTexture=reinterpret_cast<ovrTextureSwapChain>(std::uintptr_t(1));
        assert(renderer.HoldScene(true)&&renderer.CanHoldScene());
        assert(renderer.layer.SensorSampleTime==3.75&&renderer.layer.RenderPose[0].Position.x==-.0315f);
        put(1,52);ReadEyes(*epoch.shared,cached,0,changed);
        decision=ChooseFrames(cached,100,special,true,StableSceneRead(*epoch.shared,cached));
        assert(decision.scene&&!decision.pendingScenePair);
        // Scope and menus invalidate a committed scene independently of source
        // caches; returning to scene needs a real successful submission.
        for(const char* mode:{"scope","ui","context","stale","waiting"}){
            renderer.SetRenderMode(mode);assert(!renderer.CanHoldScene()&&!renderer.HoldScene());
            renderer.SetRenderMode("scene");assert(!renderer.CanHoldScene());
            assert(renderer.Submit(3.75)&&renderer.CanHoldScene());
        }
        renderer.CloseChains();assert(!renderer.CanHoldScene()&&!renderer.HoldScene());
    }
    std::puts("Scope/UI/context/scene IPC, automatic resolution transitions, tracked menu placement, crop and coherent-pair tests passed.");
    return 0;
}
