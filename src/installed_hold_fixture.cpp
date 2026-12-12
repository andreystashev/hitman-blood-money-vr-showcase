#include <windows.h>

// Installer smoke fixture only. Copied into a private test folder under a
// helper's name to check update/uninstall locks without starting the game.
int wmain(int argc,wchar_t** argv) {
    if(argc!=2)return 2;
    const HANDLE event=OpenEventW(SYNCHRONIZE,FALSE,argv[1]);
    if(!event)return 3;
    const DWORD result=WaitForSingleObject(event,45000);
    CloseHandle(event);
    return result==WAIT_OBJECT_0?0:4;
}
