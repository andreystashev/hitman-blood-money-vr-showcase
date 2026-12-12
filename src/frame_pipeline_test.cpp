#include "frame_copy.hpp"
#include "frame_metrics.hpp"
#include "frame_pacing.hpp"
#include "render_view.hpp"
#include "gameplay_frame_policy.hpp"
#include "same_frame_stereo.hpp"
#include "same_frame_timing.hpp"
#include <cassert>
#include <array>
#include <cstdio>
#include <vector>

void SameFrameStereoTests(){
    using namespace SameFrameStereo;
    {
        Cycle hatch;assert(hatch.Begin(true,true));hatch.OnCapture(0,true);
        assert(hatch.PresentNative()&&hatch.BetweenEyes()&&hatch.SafeSingleFallback());
        // A changed action can stop after the first present without replay.
        hatch.End();assert(hatch.nativePresents()==1&&!hatch.Complete());
        assert(hatch.Begin(true,true));hatch.OnCapture(0,true);
        assert(hatch.PresentNative()&&hatch.Repeat());hatch.OnCapture(1,true);
        assert(!hatch.PresentNative()&&hatch.Complete()&&hatch.nativePresents()==1);
        hatch.End();assert(hatch.Begin(true,true));hatch.OnCapture(0,true);
        assert(hatch.PresentNative()&&hatch.Repeat());hatch.OnCapture(2,false);
        assert(!hatch.PresentNative()&&hatch.SafePairFallback()&&!hatch.Complete());
        hatch.End();assert(hatch.Begin(true,true));hatch.OnCapture(0,true);
        assert(hatch.PresentNative());hatch.OnPresentResult(false);
        assert(!hatch.Repeat()&&!hatch.SafeSingleFallback());
    }
    {Cycle lost;assert(lost.Begin(true));lost.OnCapture(0,true);assert(!lost.PresentNative());lost.OnPresentResult(true);
        assert(lost.Repeat());lost.OnCapture(1,true);assert(lost.PresentNative()&&lost.Complete());
        lost.OnPresentResult(false);assert(lost.failed()&&lost.presentFailed()&&!lost.Complete()&&!lost.SafeSingleFallback());lost.End();}
    {
        // GPU fallback and CPU publication are alternative attempts within one
        // top-level Present, rather than two independent scene captures.
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,false,true);
        assert(!cycle.failed()&&!cycle.leftCaptured());cycle.OnCapture(0,true);
        assert(!cycle.PresentNative()&&cycle.Repeat());
        cycle.OnCapture(1,false,true);cycle.OnCapture(1,true);
        assert(cycle.PresentNative()&&cycle.Complete()&&!cycle.SafeSingleFallback());
    }
    {
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,true,true);
        assert(!cycle.PresentNative()&&cycle.Repeat());
        cycle.OnCapture(1,true,true);assert(cycle.PresentNative()&&cycle.Complete());
    }
    {
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,false,true);cycle.OnCapture(0,false);
        assert(cycle.failed()&&cycle.PresentNative()&&!cycle.Repeat()&&cycle.SafeSingleFallback());
        cycle.OnPresentResult(true);assert(cycle.SafeSingleFallback());
        cycle.OnPresentResult(false);assert(cycle.presentFailed()&&!cycle.SafeSingleFallback());
        cycle.Reset();assert(!cycle.presentFailed()&&!cycle.SafeSingleFallback());
    }
    // A missed right publication must not permanently disable a structurally
    // valid two-pass adapter. The caller still has to verify native render
    // counters and discard/reset this incomplete source pair before retrying.
    for(unsigned scenario=0;scenario<4;++scenario){
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,true);
        assert(!cycle.PresentNative()&&cycle.Repeat()&&!cycle.SafePairFallback());
        if(scenario==0)cycle.OnCapture(1,false); // Final CPU/GPU failure.
        if(scenario==1)cycle.OnCapture(1,false,true); // GPU busy without another source.
        if(scenario==2){cycle.OnCapture(1,false,true);cycle.OnCapture(1,false);} // CPU fallback also failed.
        // scenario 3 has no capture callback at all (readback/device failure).
        assert(cycle.PresentNative()&&!cycle.Complete()&&cycle.SafePairFallback()&&!cycle.SafeSingleFallback());
        cycle.OnPresentResult(true);assert(cycle.SafePairFallback());
        cycle.End();assert(!cycle.SafePairFallback());
    }
    {
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,true);assert(!cycle.PresentNative()&&cycle.Repeat());
        cycle.OnCapture(1,false);assert(cycle.PresentNative()&&cycle.SafePairFallback());
        cycle.OnPresentResult(false);assert(cycle.presentFailed()&&!cycle.SafePairFallback());
        cycle.Reset();assert(cycle.Begin(true));cycle.OnCapture(0,true);assert(!cycle.PresentNative()&&cycle.Repeat());
        assert(cycle.PresentNative()&&cycle.SafePairFallback());
        assert(cycle.PresentNative()&&!cycle.SafePairFallback()); // Extra top-level Present.
    }
    for(unsigned eye:{0u,2u}){
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,true);assert(!cycle.PresentNative()&&cycle.Repeat());
        cycle.OnCapture(eye,true);assert(!cycle.rightCaptured()&&cycle.failed());
        assert(cycle.PresentNative()&&!cycle.SafePairFallback()&&!cycle.Complete());
    }
    {
        Cycle cycle;
        assert(!cycle.active()&&cycle.phase()==Pass::Single&&cycle.PresentNative());
        assert(cycle.presentCalls()==0&&cycle.Begin(true)&&cycle.phase()==Pass::Left);
        cycle.OnCapture(0,true);
        assert(cycle.leftCaptured()&&!cycle.rightCaptured()&&!cycle.Repeat()); // No Present yet.
        assert(!cycle.PresentNative()&&cycle.skippedPresents()==1&&cycle.nativePresents()==0);
        assert(cycle.Repeat()&&cycle.phase()==Pass::Right&&!cycle.Repeat());
        cycle.OnCapture(1,true);assert(!cycle.Complete()); // The second eye still needs its native Present.
        assert(cycle.PresentNative()&&cycle.Complete()&&cycle.presentCalls()==2&&cycle.nativePresents()==1&&!cycle.SafePairFallback());
        cycle.End();assert(!cycle.active()&&cycle.Complete());
        cycle.OnCapture(0,false);assert(cycle.PresentNative()&&cycle.Complete()&&cycle.nativePresents()==1);
    }
    {
        Cycle cycle;assert(cycle.Begin(false)&&cycle.phase()==Pass::Single);
        cycle.OnCapture(0,true);cycle.OnCapture(1,true);cycle.OnCapture(2,true);
        assert(cycle.PresentNative()&&cycle.PresentNative());
        assert(cycle.nativePresents()==2&&!cycle.skippedPresents()&&!cycle.failed()&&!cycle.Repeat()&&!cycle.Complete()&&!cycle.SafeSingleFallback());
        cycle.End();assert(cycle.Begin(true)&&cycle.presentCalls()==0&&cycle.phase()==Pass::Left);
    }
    // A failed readback/publication, a mono frame, or the wrong scene eye must
    // retain the native single presentation and never trigger another render.
    for(unsigned scenario=0;scenario<3;++scenario){
        Cycle cycle;assert(cycle.Begin(true));
        cycle.OnCapture(scenario==1?2:scenario==2?1:0,scenario!=0);
        assert(!cycle.leftCaptured()&&cycle.PresentNative()&&!cycle.Repeat()&&!cycle.Complete());
        assert(cycle.skippedPresents()==0&&cycle.nativePresents()==1&&cycle.failed());
        assert(cycle.SafeSingleFallback());
    }
    {
        Cycle cycle;assert(cycle.Begin(true));
        assert(cycle.PresentNative()&&!cycle.Repeat()); // No capture callback.
        assert(cycle.SafeSingleFallback());
        cycle.OnCapture(0,true);assert(!cycle.Repeat()&&cycle.failed());
    }
    {
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,true);cycle.OnCapture(0,true);
        assert(cycle.leftCaptured()&&cycle.failed()&&cycle.PresentNative()&&!cycle.Repeat()&&!cycle.skippedPresents());
    }
    {
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,true);
        assert(!cycle.PresentNative());
        assert(cycle.PresentNative()); // More than one top-level Present in the first wrapper.
        assert(cycle.presentCalls()==2&&cycle.skippedPresents()==1&&cycle.nativePresents()==1&&cycle.failed()&&!cycle.Repeat()&&!cycle.SafeSingleFallback());
    }
    {
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,true);
        assert(!cycle.Begin(true)&&!cycle.Begin(false)&&cycle.active()&&cycle.leftCaptured()&&cycle.phase()==Pass::Left);
        assert(!cycle.PresentNative()&&cycle.Repeat());
        cycle.OnCapture(1,true);assert(cycle.PresentNative()&&cycle.Complete());
        assert(cycle.PresentNative()&&cycle.failed()&&!cycle.Complete()&&cycle.nativePresents()==2);
        cycle.Reset();assert(!cycle.active()&&cycle.phase()==Pass::Single&&!cycle.leftCaptured()&&!cycle.rightCaptured());
        assert(!cycle.failed()&&!cycle.presentCalls()&&!cycle.skippedPresents()&&!cycle.nativePresents()&&!cycle.Complete());
        assert(cycle.Begin(true)&&!cycle.Repeat());
    }
    for(unsigned scenario=0;scenario<4;++scenario){
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,true);assert(!cycle.PresentNative()&&cycle.Repeat());
        if(scenario<3)cycle.OnCapture(scenario==1?2:scenario==2?0:1,scenario!=0);
        assert(cycle.PresentNative()&&!cycle.Complete()&&cycle.skippedPresents()==1&&cycle.nativePresents()==1);
    }
    {
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,true);assert(!cycle.PresentNative()&&cycle.Repeat());
        cycle.OnCapture(1,true);cycle.OnCapture(1,true);assert(cycle.failed()&&cycle.PresentNative()&&!cycle.Complete()&&!cycle.SafePairFallback());
    }
}

int main(){
    SameFrameStereoTests();
    {
        using namespace SameFrameStereo;
        const RenderCounters before{28832,208105,24884673,8},left{28833,208112,24885315,8},
            missing{28833,208119,24885973,8},right{28834,208119,24885973,8};
        assert(CompleteNativePair(before,left,right)&&!CompleteNativePair(before,left,missing));
        ViewGapRecovery recovery;
        // Replay the exact logged missing-right-root transition. Neither
        // image is promoted as a complete pair; the next valid pair recovers.
        Cycle cycle;assert(cycle.Begin(true));cycle.OnCapture(0,true);assert(!cycle.PresentNative()&&cycle.Repeat());
        cycle.OnCapture(2,false);assert(cycle.PresentNative()&&cycle.SafePairFallback());
        assert(recovery.Retry(before,left,missing)&&recovery.consecutive()==1);
        cycle.End();assert(cycle.Begin(true));cycle.OnCapture(0,true);assert(!cycle.PresentNative()&&cycle.Repeat());
        cycle.OnCapture(1,true);assert(cycle.PresentNative()&&cycle.Complete());
        recovery.Complete();assert(!recovery.consecutive());
        // Bounded recovery never conceals persistent broken native reentry.
        for(unsigned n=0;n<8;++n)assert(recovery.Retry(before,left,missing));
        assert(!recovery.Retry(before,left,missing)&&recovery.consecutive()==8);
        recovery.Complete();
        const RenderCounters noCameraBefore{619,3982,2299908,8},noCameraLeft{620,3988,2300202,8},
            noCameraRight{620,3988,2300476,8};
        assert(!CompleteNativePair(noCameraBefore,noCameraLeft,noCameraRight)&&
            recovery.Retry(noCameraBefore,noCameraLeft,noCameraRight));
        recovery.Complete();
        for(unsigned scenario=0;scenario<5;++scenario){
            auto bad=missing;
            if(scenario==0)bad.views=7;
            if(scenario==1)bad.projections=left.projections-1;
            if(scenario==2)bad.draws=left.draws;
            if(scenario==3)bad.roots=left.roots-1;
            if(scenario==4)bad.roots=left.roots+1;
            assert(!recovery.Retry(before,left,bad)&&!recovery.consecutive());
        }
        assert(!recovery.Retry(before,before,missing));
    }
    {
        // The ordinary paired path can reuse classification after its valid
        // left capture. Other frames must classify again.
        SameFrameStereo::Cycle cycle;assert(!cycle.BetweenEyes());
        assert(cycle.Begin(true)&&!cycle.BetweenEyes());cycle.OnCapture(0,true);
        assert(!cycle.BetweenEyes()&&!cycle.PresentNative()&&cycle.BetweenEyes());
        assert(cycle.Repeat()&&!cycle.BetweenEyes());cycle.OnCapture(1,true);
        assert(cycle.PresentNative()&&cycle.Complete()&&!cycle.BetweenEyes());
        cycle.End();assert(!cycle.BetweenEyes());
        assert(cycle.Begin(true));cycle.OnCapture(0,false);assert(cycle.PresentNative()&&!cycle.BetweenEyes());
        cycle.End();assert(cycle.Begin(true));cycle.OnCapture(0,true);assert(!cycle.PresentNative());
        cycle.OnPresentResult(false);assert(!cycle.BetweenEyes());
    }
    {
        SameFrameTiming::StallWatch watch;
        assert(!watch.Observe(1,1000,1010,1011,1021,1022,1,true).outer);
        const auto stall=watch.Observe(2,1030,1041,1042,1500,1502,440,true);
        assert(stall.outer==2&&stall.gap==480&&stall.before==8&&stall.right==458&&
               stall.present==440&&stall.complete&&stall.skipped==0);
        const auto resumed=watch.Observe(6,2000,2010,2011,2021,2022,2,false);
        assert(resumed.gap==520&&resumed.before==498&&resumed.skipped==3&&!resumed.complete);
        assert(!watch.Observe(7,2030,2041,2042,2055,2056,2,true).outer);
        SameFrameTiming::Window window;auto summary=window.Describe();
        assert(!summary.pairs&&!summary.intervals&&!summary.cpuSamples);
        for(unsigned n=0;n<300;++n){
            const auto start=n*30000ull;
            assert(window.Observe(start,start+10000,start+10100,start+22000,start+23000,true,12000));
        }
        summary=window.Describe();
        assert(summary.pairs==256&&summary.intervals==256&&summary.cpuSamples==256&&summary.totalPairs==300);
        assert(summary.pair.medianUs==23000&&summary.left.medianUs==10000&&summary.right.medianUs==12900);
        assert(summary.between.p95Us==100&&summary.interval.medianUs==30000&&summary.cpu.medianUs==12000);
        assert(summary.totalWallUs==6900000&&summary.totalCpuUs==3600000&&summary.totalCpuSamples==300);
        // A discarded pair never calls Observe: the next successful pair
        // interval must include it, rather than hiding the delivery stutter.
        assert(window.Observe(302*30000ull,302*30000ull+10000,302*30000ull+10100,302*30000ull+22000,302*30000ull+23000));
        summary=window.Describe();assert(summary.interval.maxUs==90000&&summary.cpuSamples==256&&summary.totalPairs==301);
        for(unsigned n=303;n<559;++n)assert(window.Observe(n*30000ull,n*30000ull+10000,n*30000ull+10100,n*30000ull+22000,n*30000ull+23000));
        summary=window.Describe();assert(summary.interval.maxUs==30000);
        assert(!window.Observe(10,9,11,12,13));assert(!window.Describe().pairs);
        assert(!window.Observe(10,11,10,12,13)&&!window.Observe(10,11,12,11,13)&&!window.Observe(10,11,12,13,12));
        assert(window.Observe(100,101,102,103,104)&&window.Observe(50,51,52,53,54));
        assert(window.Describe().pairs==1&&!window.Describe().intervals);
        window.Reset();
        assert(window.Observe(0,10,11,20,21)&&window.Observe(30,40,41,55,56));
        summary=window.Describe();assert(summary.startInterval.medianUs==30&&summary.interval.medianUs==35);
        std::uint64_t us=999;
        assert(SameFrameTiming::CPUDelta({10,20,true},{25,35,true},us)&&us==3);
        assert(SameFrameTiming::CPUDelta({0,0,true},{0,0,true},us)&&us==0);
        assert(!SameFrameTiming::CPUDelta({10,20,true},{9,30,true},us));
        assert(!SameFrameTiming::CPUDelta({10,20,true},{30,19,true},us));
        assert(!SameFrameTiming::CPUDelta({}, {1,1,true},us));
    }
    assert(RenderView::PerspectivePlayerCamera(0x04000000));
    assert(!RenderView::PerspectivePlayerCamera(0));
    assert(!RenderView::PerspectivePlayerCamera(0x04000001));
    assert(!RenderView::PerspectivePlayerCamera(0x00800000));
    // More than 32 temporary spaces can carry the main view in one frame.
    // None may silently fall back to the native projection after its root
    // has already been transformed for the HMD.
    RenderView::SpaceSources sources;
    for(std::uintptr_t space=1;space<=96;++space)sources.Remember(space,1000,1);
    assert(sources.Size()==96);
    for(std::uintptr_t space=1;space<=96;++space)assert(sources.Camera(space,1)==1000);
    // Every native copy invalidates first, even a transition/off-scope copy
    // which is not subsequently registered as a tracked player view.
    assert(sources.Forget(40,1)&&!sources.Camera(40,1));
    assert(!sources.Forget(40,1));
    assert(sources.Camera(39,1)==1000&&sources.Camera(41,1)==1000);
    sources.Remember(40,2000,1);assert(sources.Camera(40,1)==2000);
    sources.Remember(40,3000,1);assert(sources.Camera(40,1)==3000&&sources.Size()==96);
    assert(!sources.Camera(40,2)); // Previous-eye identities expire at Present.
    sources.Remember(1,4000,2);assert(sources.Size()==1&&sources.Camera(1,2)==4000&&!sources.Camera(40,2));
    sources.Remember(0,5000,2);sources.Remember(2,0,2);assert(sources.Size()==1);
    sources.Remember(1,6000,0);assert(sources.Size()==1&&sources.Camera(1,0)==6000);
    // Native action lists use a flat HUD, but must not publish a failed action
    // camera as that HUD. Ordinary menus without an action still display.
    using Output=GameplayFramePolicy::Output;
    assert(GameplayFramePolicy::Choose(true,false,false,false,true,true)==Output::Flat);
    assert(GameplayFramePolicy::Choose(true,false,false,false,true,true,true)==Output::Drop);
    assert(GameplayFramePolicy::Choose(false,true,true,true,true,true)==Output::Drop);
    assert(GameplayFramePolicy::Choose(true,false,false,false,true,false)==Output::Flat);
    // CPU readback must be skipped only when the capture policy discards the
    // pixels. The sniper scope and offline stereo capture have their own paths.
    assert(!GameplayFramePolicy::NeedsReadback(Output::Drop,false,false));
    assert(GameplayFramePolicy::NeedsReadback(Output::Drop,true,false));
    assert(GameplayFramePolicy::NeedsReadback(Output::Drop,false,true));
    assert(GameplayFramePolicy::NeedsReadback(Output::Flat,false,false));
    assert(GameplayFramePolicy::NeedsReadback(Output::Stereo,false,false));
    // A reflected camera shares the player's root, while the body anchor moves
    // between culling and translucent passes. Only the player view is frozen.
    RenderView::Frame view;
    const float basis[9]{0,0,1,0,1,0,1,0,0},eye[3]{120,170,240};
    float outputBasis[9]{},outputEye[3]{};
    assert(RenderView::PlayerRoot(10,20,10,20));
    assert(RenderView::PlayerRoot(10,20,0,20)); // Direct render-entry root read.
    assert(!RenderView::PlayerRoot(10,20,11,20));
    assert(!RenderView::PlayerRoot(10,20,10,21));
    assert(!view.Read(10,20,outputBasis,outputEye));
    assert(view.Remember(10,20,basis,eye));
    const float changedAnchor[3]{125,160,250};
    assert(!view.Remember(10,20,basis,changedAnchor));
    assert(view.Read(10,20,outputBasis,outputEye));
    assert(std::memcmp(outputEye,eye,sizeof(eye))==0&&std::memcmp(outputBasis,basis,sizeof(basis))==0);
    assert(!view.Read(11,20,outputBasis,outputEye));
    view={}; // Present: the next eye must receive the new world anchor.
    assert(view.Remember(10,20,basis,changedAnchor)&&view.Read(10,20,outputBasis,outputEye));
    assert(outputEye[0]==125&&outputEye[1]==160&&outputEye[2]==250);
    // Odd widths, unaligned pointers, padded rows and undefined alpha.
    for(unsigned width:{1u,3u,17u,1920u})for(unsigned padding:{0u,1u,16u}){
        const unsigned height=3,stride=width*4+padding;
        std::vector<std::uint8_t> source(stride*height+1,0x5a),dest(width*height*4+2,0xcc);
        for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){
            auto* p=source.data()+1+y*stride+x*4;
            p[0]=std::uint8_t(x);p[1]=std::uint8_t(y);p[2]=0x7b;p[3]=std::uint8_t(x*17);
        }
        const auto before=source;
        for(bool opaque:{false,true}){
            assert(FrameCopy::BGRA(dest.data()+1,source.data()+1,width,height,stride,opaque));
            assert(source==before&&dest.front()==0xcc&&dest.back()==0xcc);
            for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){
                const auto* p=dest.data()+1+(y*width+x)*4;
                assert(p[0]==std::uint8_t(x)&&p[1]==std::uint8_t(y)&&p[2]==0x7b);
                assert(p[3]==(opaque?255:std::uint8_t(x*17)));
            }
        }
    }
    std::array<std::uint8_t,8> out{};
    assert(!FrameCopy::BGRA(nullptr,out.data(),1,1,4,true));
    assert(!FrameCopy::BGRA(out.data(),nullptr,1,1,4,true));
    assert(!FrameCopy::BGRA(out.data(),out.data(),0,1,4,true));
    assert(!FrameCopy::BGRA(out.data(),out.data(),2,1,7,true));
    assert(!FrameCopy::ValidLayout(1,2,std::numeric_limits<std::size_t>::max()));

    FrameMetrics::RateWindow hz;
    assert(hz.Hz(0)==0);
    for(unsigned ms=0;ms<1000;ms+=10)hz.Observe(ms);
    hz.Observe(1000,0);assert(hz.Hz(1000)==100);
    assert(hz.Hz(3000)==0);
    // Empty loops cannot be counted as new source frames.
    hz.Observe(3000,0);assert(hz.Hz(3000)==0);
    FrameMetrics::RateWindow rollover;
    const std::uint32_t origin=0xfffffff0u;
    for(unsigned ms=0;ms<1000;ms+=20)rollover.Observe(origin+ms);
    rollover.Observe(origin+1000,0);assert(rollover.Hz(origin+1000)==50);
    assert(FrameMetrics::TickGap(0xfffffff0u,10)==26);
    assert(FrameMetrics::TickGap(10,0xfffffff0u)==26);
    FramePacing::Window pacing;
    assert(pacing.Snapshot().intervals==0&&pacing.Snapshot().waits==0);
    pacing.Observe(0,100,200);
    assert(pacing.Snapshot().intervals==0&&pacing.Snapshot().wait.medianUs==100);
    // A 60 Hz Present limiter is visible independently of capture/CPU work.
    for(unsigned n=1;n<=300;++n)pacing.Observe(n*16667ull,n*16667ull+1000,n*16667ull+9000);
    auto timing=pacing.Snapshot();
    assert(timing.intervals==256&&timing.waits==256&&timing.interval.medianUs==16667&&timing.wait.p95Us==8000);
    // A stall must survive percentile reporting but retire from the ring.
    pacing.Observe(301*16667ull+100000,301*16667ull+101000,301*16667ull+109000);
    timing=pacing.Snapshot();assert(timing.interval.maxUs==116667&&timing.interval.p99Us==16667);
    for(unsigned n=302;n<=557;++n)pacing.Observe(n*16667ull+100000,n*16667ull+101000,n*16667ull+109000);
    assert(pacing.Snapshot().interval.maxUs==16667);
    // Reset/backward clocks and malformed calls cannot manufacture huge waits.
    pacing.Observe(10,20,30);assert(pacing.Snapshot().intervals==0&&pacing.Snapshot().waits==1);
    pacing.Observe(100,90,110);assert(pacing.Snapshot().intervals==0&&pacing.Snapshot().waits==0);
    pacing.Observe(100,110,105);assert(pacing.Snapshot().waits==0);
    std::puts("Same-frame stereo pass control, padded BGRA publication, source immutability, alpha, pacing and observed-rate tests passed.");
}
