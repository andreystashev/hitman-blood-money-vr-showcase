#include "audio_hint.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

int main(){
    using namespace AudioHint;
    const DWORD game=GetCurrentProcessId();wchar_t executable[32768]{};
    assert(GetModuleFileNameW(nullptr,executable,32768));
    Writer writer;assert(writer.Open(game,1));
    assert(Compatible(*writer.shared,game)&&writer.shared->bytes==288);
    Reader reader;std::wstring endpoint=L"old value";
    writer.Publish(L"headset-endpoint");
    assert(reader.Read(game,1,executable,endpoint)&&endpoint==L"headset-endpoint");
    // A failed contender, even in the same process, must not clear the owner.
    Writer contender;assert(!contender.Open(game,2));contender.Close();
    assert(reader.Read(game,1,executable,endpoint)&&endpoint==L"headset-endpoint");
    assert(!reader.Read(game,2,executable,endpoint)&&endpoint.empty());
    // Producer identity is checked even when a caller reuses the same Reader.
    assert(!reader.Read(game,1,std::wstring(executable)+L"-impostor",endpoint));
    assert(reader.Read(game,1,executable,endpoint)&&endpoint==L"headset-endpoint");
    Reader impostor;assert(!impostor.Read(game,1,std::wstring(executable)+L"-impostor",endpoint));
    writer.shared->tick=GetTickCount()-6000;assert(!reader.Read(game,1,executable,endpoint));
    writer.Publish(L"fresh");assert(reader.Read(game,1,executable,endpoint)&&endpoint==L"fresh");
    const LONG coherent=writer.shared->sequence;
    writer.shared->sequence=coherent|1;assert(!reader.Read(game,1,executable,endpoint));writer.shared->sequence=coherent;
    writer.shared->endpoint[127]=L'x';assert(!reader.Read(game,1,executable,endpoint));writer.shared->endpoint[127]=0;
    writer.Publish(std::wstring(500,L'a'));assert(reader.Read(game,1,executable,endpoint)&&endpoint.size()==127);
    // Layout, game identity and version mismatches must close the reader view.
    auto value=writer.shared->bytes;writer.shared->bytes=value+4;assert(!reader.Read(game,1,executable,endpoint));writer.shared->bytes=value;
    value=writer.shared->version;writer.shared->version=value+1;assert(!reader.Read(game,1,executable,endpoint));writer.shared->version=value;
    value=writer.shared->magic;writer.shared->magic=0;assert(!reader.Read(game,1,executable,endpoint));writer.shared->magic=value;
    writer.shared->gamePid=game+1;assert(!reader.Read(game,1,executable,endpoint));writer.shared->gamePid=game;
    writer.Publish(L"before close");assert(reader.Read(game,1,executable,endpoint));
    writer.Close();assert(!reader.Read(game,1,executable,endpoint)&&endpoint.empty());
    // A reader keeping the mapping alive permits an orderly new host claim.
    assert(writer.Open(game,2));writer.Publish(L"replacement");
    assert(reader.Read(game,2,executable,endpoint)&&endpoint==L"replacement");
    reader.Close();impostor.Close();writer.Close();

    // Refusing an incompatible existing mapping is strictly read-only, even
    // if its producer happens to contain our PID. Close must not publish into it.
    wchar_t name[100]{};Name(name,game);HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name);
    assert(mapping&&GetLastError()!=ERROR_ALREADY_EXISTS);
    auto* shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));assert(shared);
    std::memset(shared,0,sizeof(*shared));shared->producer=LONG(game);shared->sequence=22;shared->endpoint[0]=L'X';
    assert(!contender.Open(game,1));contender.Close();
    assert(shared->producer==LONG(game)&&shared->sequence==22&&shared->endpoint[0]==L'X');
    shared->magic=Magic;shared->version=Version;shared->bytes=sizeof(Shared);shared->gamePid=game;shared->producer=0;
    assert(writer.Open(game,1));writer.Publish(L"recovered valid mapping");
    assert(reader.Read(game,1,executable,endpoint)&&endpoint==L"recovered valid mapping");
    writer.Close();reader.Close();UnmapViewOfFile(shared);CloseHandle(mapping);
    std::puts("Audio hint IPC: x86/x64 layout, fresh/coherent reads, ownership, producer identity, mismatch refusal and close PASS.");
}
