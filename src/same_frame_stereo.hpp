#pragma once

// A single render-only experiment inside one outer native frame. This policy
// never calls the game, advances simulation, or owns captured image resources.
namespace SameFrameStereo {
struct RenderCounters {unsigned long long roots=0,projections=0,draws=0;unsigned views=0;};
inline bool FreshDraw(const RenderCounters& before,const RenderCounters& after){
    return before.views&&after.views==before.views&&after.projections>before.projections&&after.draws>before.draws;
}
inline bool CompleteNativePair(const RenderCounters& before,const RenderCounters& left,const RenderCounters& right){
    return FreshDraw(before,left)&&left.roots>before.roots&&FreshDraw(left,right)&&right.roots>left.roots;
}
// The second pass can issue scene draws without traversing the tracked
// camera root and projection. Strict capture rejects those pixels. Retry
// only after actual native draws, and only if the Present path stayed valid.
class ViewGapRecovery {
    unsigned consecutive_=0;
public:
    bool Retry(const RenderCounters& before,const RenderCounters& left,const RenderCounters& right){
        if(consecutive_>=8||!FreshDraw(before,left)||left.roots<=before.roots||
           right.views!=left.views||right.draws<=left.draws||right.projections<left.projections||
           right.roots!=left.roots)return false;
        ++consecutive_;return true;
    }
    void Complete(){consecutive_=0;}
    unsigned consecutive()const{return consecutive_;}
};
enum class Pass {Single,Left,Right};
class Cycle {
    Pass pass_=Pass::Single;
    bool active_=false,left_=false,right_=false,failed_=false,presentFailed_=false,invalidAccepted_=false,retainLeftPresent_=false;
    unsigned presents_=0,skipped_=0,native_=0;
public:
    bool Begin(bool requested,bool retainLeftPresent=false){
        // A nested renderer must not reset the owner's accepted left image or
        // arm another suppressed Present. The native adapter can simply bypass.
        if(active_)return false;
        Reset();active_=true;pass_=requested?Pass::Left:Pass::Single;retainLeftPresent_=retainLeftPresent;return true;
    }
    void End(){active_=false;}
    void Reset(){*this=Cycle{};}
    void OnCapture(unsigned eye,bool accepted,bool provisional=false){
        if(!active_||pass_==Pass::Single)return;
        // A rejected GPU transport may request the ordinary CPU readback in
        // the same Present. Only its final outcome can veto this eye.
        if(!accepted&&provisional)return;
        const unsigned expected=pass_==Pass::Left?0:1;
        auto& captured=pass_==Pass::Left?left_:right_;
        // eye >= 2 denotes mono/non-scene output. An incomplete, unexpected
        // or duplicate callback cannot authorize rendering another native eye.
        if(!accepted){failed_=true;return;}
        if(eye!=expected||captured){invalidAccepted_=true;failed_=true;return;}
        captured=true;
    }
    bool PresentNative(){
        if(!active_)return true;
        ++presents_;
        if(pass_==Pass::Left&&!failed_&&left_&&presents_==1){
            if(retainLeftPresent_){++native_;return true;}
            ++skipped_;return false;
        }
        // An action can end in the first draw. Keep its desktop present so
        // the caller can cancel replay without losing that update.
        if(pass_==Pass::Right&&retainLeftPresent_&&presents_==2&&native_==1){
            if(!right_)failed_=true;
            ++skipped_;return false;
        }
        ++native_;
        if(pass_==Pass::Left||(pass_==Pass::Right&&(!right_||presents_!=2||native_!=1)))failed_=true;
        return true;
    }
    bool BetweenEyes()const{
        return active_&&pass_==Pass::Left&&!failed_&&left_&&presents_==1&&
            (retainLeftPresent_?native_==1&&skipped_==0:native_==0&&skipped_==1);
    }
    bool Repeat(){
        if(!BetweenEyes())return false;
        pass_=Pass::Right;return true;
    }
    void OnPresentResult(bool succeeded){if(active_&&!succeeded){presentFailed_=true;failed_=true;}}
    bool SafeSingleFallback()const{
        // Nothing was suppressed or repeated: an incomplete/mono source took
        // the game's original single-frame path. A later frame may retry.
        return pass_==Pass::Left&&presents_==1&&skipped_==0&&native_==1&&!presentFailed_;
    }
    bool SafePairFallback()const{
        // Both native passes ran, but the expected right source image was not
        // published (for example a busy GPU slot). It may be safe for the
        // adapter to discard this incomplete pair and retry the next update.
        // An accepted wrong/duplicate image or failed native Present is not a
        // transport miss and must never take this recovery path.
        return active_&&pass_==Pass::Right&&!right_&&presents_==2&&skipped_==1&&native_==1&&!presentFailed_&&!invalidAccepted_;
    }
    bool Complete()const{
        return pass_==Pass::Right&&!failed_&&left_&&right_&&presents_==2&&skipped_==1&&native_==1;
    }
    Pass phase()const{return pass_;}
    bool active()const{return active_;}
    bool leftCaptured()const{return left_;}
    bool rightCaptured()const{return right_;}
    bool failed()const{return failed_;}
    bool presentFailed()const{return presentFailed_;}
    unsigned presentCalls()const{return presents_;}
    unsigned skippedPresents()const{return skipped_;}
    unsigned nativePresents()const{return native_;}
};
}
