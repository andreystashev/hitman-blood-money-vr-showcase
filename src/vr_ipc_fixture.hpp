#pragma once
// Private reserved section for host/IPC tests. Never materialize the maximum
// wire capacity on the heap just to exercise a small captured image.
#include "vr_ipc.hpp"
#include <cassert>
struct VRIPCFixture {
    HANDLE handle=nullptr;
    VRIPC::SharedFrames* shared=nullptr;
    std::size_t committed[2]{};
    VRIPCFixture(){assert(VRIPC::CreateMapping(nullptr,GetCurrentProcessId(),handle,shared));}
    ~VRIPCFixture(){if(shared)UnmapViewOfFile(shared);if(handle)CloseHandle(handle);}
    VRIPCFixture(const VRIPCFixture&)=delete;
    VRIPCFixture& operator=(const VRIPCFixture&)=delete;
    VRIPC::EyeFrame* Eye(unsigned side,std::size_t bytes){
        assert(side<2&&VRIPC::CommitEyePixels(shared->eyes[side],bytes,committed[side]));
        return &shared->eyes[side];
    }
};
