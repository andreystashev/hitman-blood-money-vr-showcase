#pragma once
#include "MinHook.h"

// MinHook suspends the process threads once for a successful batch.
class NativeHookBatch {
    struct Hook {void* target=nullptr;void** original=nullptr;};
    Hook pending[16]{};
    unsigned count=0;
public:
    bool Add(void* target,void* detour,void** original){
        if(!target||count==16||MH_CreateHook(target,detour,original)!=MH_OK)return false;
        if(MH_QueueEnableHook(target)!=MH_OK){
            if(MH_RemoveHook(target)==MH_OK&&original)*original=nullptr;
            return false;
        }
        pending[count++]={target,original};
        return true;
    }
    bool Enable(){
        if(!count)return true;
        if(MH_ApplyQueued()!=MH_OK)return false;
        count=0;
        return true;
    }
    ~NativeHookBatch(){
        if(!count)return;
        // ApplyQueued can fail after enabling only part of a batch.
        for(unsigned i=0;i<count;++i)MH_QueueDisableHook(pending[i].target);
        MH_ApplyQueued();
        while(count){
            const auto& hook=pending[--count];
            if(MH_RemoveHook(hook.target)==MH_OK&&hook.original)*hook.original=nullptr;
        }
    }
    NativeHookBatch()=default;
    NativeHookBatch(const NativeHookBatch&)=delete;
    NativeHookBatch& operator=(const NativeHookBatch&)=delete;
};
