#pragma once
#include <windows.h>
namespace ReloadConfiguration {
struct Settings {bool magazines=false,automatics=false,parts=false;};
// GetPrivateProfileIntW accepts ANSI and UTF-16LE. A UTF-8 BOM before
// [Reload] silently hides that section, turning every opt-in feature off.
inline bool Load(const wchar_t* path,Settings& out){
    out={};HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    unsigned char prefix[3]{};DWORD bytes=0;const bool read=ReadFile(file,prefix,3,&bytes,nullptr)!=FALSE;CloseHandle(file);
    if(!read||(bytes==3&&prefix[0]==0xEF&&prefix[1]==0xBB&&prefix[2]==0xBF))return false;
    Settings s;s.magazines=GetPrivateProfileIntW(L"Reload",L"NativeMagazines",0,path)!=0;
    s.automatics=GetPrivateProfileIntW(L"Reload",L"NativeAutomaticMagazines",0,path)!=0;
    s.parts=s.magazines&&GetPrivateProfileIntW(L"Reload",L"NativeWeaponParts",0,path)!=0;
    out=s;return true;
}
}
