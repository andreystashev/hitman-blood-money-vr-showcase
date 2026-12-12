#pragma once
#include <cstdint>

// Native Post Filter has a single previous-image texture. With alternating
// stereo renders that texture belongs to the other eye, so its temporal blend
// creates a second faint contour. Bloom, colour grading and spatial blur have
// separate native passes and do not need to be disabled.
namespace PostFilterTemporal {
enum class View { World, NativeList, ContextList, Flat, Scope, Observation };
// Lists are drawn over the same alternating-eye world. Their presence does
// not give the native temporal texture a separate history for each eye.
template<class Frame> bool StereoScene(View view,const Frame& frame,std::uint32_t now){
    if(view!=View::World&&view!=View::NativeList&&view!=View::ContextList)return false;
    return frame.frozen&&frame.stereo&&!frame.debug&&frame.rootUsed&&frame.projectionUsed&&
        !frame.anchorFailed&&frame.pose.valid&&now-frame.pose.tick<=250;
}
using Active=bool (*)();
struct Stats {
    bool installed=false;
    std::uint64_t calls=0,suppressed=0,restored=0,rejected=0,failures=0;
};
bool Install(std::uintptr_t executable,Active active);
Stats Snapshot();
}
