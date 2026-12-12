#pragma once
#include "gpu_shared9_ipc.hpp"

namespace SharedD3D9 {
// Game-side records. A successful StretchRect only queues work. Keep these
// records separate from the eyes the host can currently read.
struct Publications {
    struct Frame {
        VRIPC::EyeMetadata metadata{};
        unsigned epoch=0,mask=0;
        bool sameFrame=false;
        std::uint64_t confirmedLeft=0;
    };
    struct Selection {
        unsigned left=Slots,right=Slots;
    };
    Frame frames[Slots]{};
    unsigned kind=0;
    bool paired=false;
    std::uint64_t published=0;

    void Queue(unsigned slot,unsigned mask,const VRIPC::EyeMetadata& metadata,unsigned epoch,bool sameFrame) {
        if(kind!=metadata.poseValid||paired!=sameFrame){
            for(auto& frame:frames)frame={};
            kind=metadata.poseValid;paired=sameFrame;
        }
        frames[slot]={metadata,epoch,mask,sameFrame,0};
    }
    void Confirm(std::uint64_t left,std::uint64_t right) {
        if(!paired||!left||right!=left+1)return;
        for(auto& frame:frames)
            if(frame.mask==2&&frame.metadata.frameId==right)frame.confirmedLeft=left;
    }
    template<class Ready> Selection Latest(unsigned epoch,Ready ready) const {
        Selection selected;
        std::uint64_t newest=published;
        for(unsigned r=0;r<Slots;++r){
            const auto& right=frames[r];
            const auto id=right.metadata.frameId;
            if(right.epoch!=epoch||id<=newest||(right.mask!=2&&right.mask!=3)||!ready(r,id,epoch))continue;
            if(right.mask==3){selected={r,r};newest=id;continue;}
            const auto leftId=right.sameFrame?right.confirmedLeft:id-1;
            if(leftId<=published)continue;
            for(unsigned l=0;l<Slots;++l){
                const auto& left=frames[l];
                if(left.epoch==epoch&&left.mask==1&&left.metadata.frameId==leftId&&
                   left.metadata.width==right.metadata.width&&left.metadata.height==right.metadata.height&&ready(l,leftId,epoch)){
                    selected={l,r};newest=id;break;
                }
            }
        }
        return selected;
    }
};
}
