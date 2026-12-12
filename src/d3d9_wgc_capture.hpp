#pragma once
#include "wgc_frame_ipc.hpp"

struct IDirect3DDevice9;
struct IDirect3DSurface9;
struct IDirect3DSwapChain9;

namespace BloodMoneyWgc {
struct ProducerStats {
    std::uint64_t submitted=0,failed=0,fallbacks=0;
    bool active=false;
    Fault fault=Fault::Inactive;
    HRESULT result=S_OK;
};
using Present=std::int32_t (*)(IDirect3DSwapChain9*);
void Stage(IDirect3DDevice9* device,IDirect3DSurface9* back,unsigned eye);
bool Selected();
void Metadata(unsigned eye,const VRIPC::EyeMetadata& metadata);
bool Finish(bool complete,Present present);
void Idle();
void Reset();
ProducerStats ProducerSnapshot();
HWND GameWindow();
}
