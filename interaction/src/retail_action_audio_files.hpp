#pragma once
#include <windows.h>
#include <string>
#include "retail_action_audio.hpp"

namespace RetailActionAudio {
inline bool Load(const char* name,ReloadWave::Clip& clip){
    clip={};
    wchar_t exe[32768]{};const auto count=GetModuleFileNameW(nullptr,exe,32768);
    if(!count||count>=32768)return false;
    std::wstring base(exe,count);const auto slash=base.find_last_of(L"/\\");if(slash==std::wstring::npos)return false;
    base.resize(slash+1);base+=L"Scenes\\hideout\\hideout_main";
    HANDLE header=CreateFileW((base+L".WHD").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(header==INVALID_HANDLE_VALUE)return false;
    LARGE_INTEGER size{};std::vector<std::uint8_t> bytes;DWORD read=0;
    bool ok=GetFileSizeEx(header,&size)&&size.QuadPart>0&&size.QuadPart<=16*1024*1024;
    if(ok){bytes.resize(std::size_t(size.QuadPart));ok=ReadFile(header,bytes.data(),DWORD(bytes.size()),&read,nullptr)&&read==bytes.size();}
    CloseHandle(header);if(!ok)return false;
    HANDLE archive=CreateFileW((base+L".WAV").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(archive==INVALID_HANDLE_VALUE)return false;
    RetailActionAudio::Record record;
    ok=GetFileSizeEx(archive,&size)&&size.QuadPart>0&&RetailActionAudio::Find(bytes.data(),bytes.size(),name,size.QuadPart,record);
    if(ok){
        size.QuadPart=record.offset;bytes.resize(record.bytes);
        ok=SetFilePointerEx(archive,size,nullptr,FILE_BEGIN)&&ReadFile(archive,bytes.data(),record.bytes,&read,nullptr)&&read==record.bytes&&
            RetailActionAudio::Decode(record,bytes.data(),bytes.size(),clip);
    }
    CloseHandle(archive);return ok;
}
}
