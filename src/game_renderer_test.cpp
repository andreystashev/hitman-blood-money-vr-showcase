#include "game_renderer.hpp"
#include <cassert>
#include <cstdio>

namespace {
void Write(const std::wstring& path,const std::string& bytes){
    LauncherSettings::Detail::Handle file(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr));assert(file);
    DWORD count=0;assert(WriteFile(file.value,bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr)&&count==bytes.size());
}
}
int main(){
    wchar_t executable[32768]{},temporary[MAX_PATH]{},unique[MAX_PATH]{};assert(GetModuleFileNameW(nullptr,executable,32768));
    const auto assets=LauncherConnection::Detail::Parent(executable);
    assert(GetTempPathW(MAX_PATH,temporary)&&GetTempFileNameW(temporary,L"bdr",0,unique)&&DeleteFileW(unique)&&CreateDirectoryW(unique,nullptr));
    const std::wstring package=unique,game=package+L"\\game\\",bundle=package+L"\\renderer-dxvk-x86";
    assert(CreateDirectoryW(game.c_str(),nullptr)&&CreateDirectoryW(bundle.c_str(),nullptr));
    const auto on12=package+L"\\renderer-d3d9on12-x86",on12Source=on12+L"\\d3d9.dll";
    assert(CreateDirectoryW(on12.c_str(),nullptr));
    assert(CopyFileW((assets+L"on12-test-d3d9.dll").c_str(),on12Source.c_str(),TRUE));
    const auto source=bundle+L"\\d3d9.dll",license=bundle+L"\\LICENSE",target=game+L"d3d9.dll",receipt=game+L".bloodmoney-vr-dxvk-owner",ini=package+L"\\launcher.ini";
    assert(CopyFileW((assets+L"dxvk-test-d3d9.dll").c_str(),source.c_str(),TRUE));
    assert(CopyFileW((assets+L"dxvk-test-LICENSE").c_str(),license.c_str(),TRUE));
    const auto config=game+L"dxvk.conf";
    using Kind=GameRenderer::Kind;std::wstring error;auto renderer=Kind::DXVK;
    assert(GameRenderer::Selection(package,renderer,error)&&renderer==Kind::Original);
    Write(ini,"[Launcher]\nRenderer=DXVK\n");assert(GameRenderer::Selection(package,renderer,error)&&renderer==Kind::DXVK);
    Write(ini,"[Launcher]\nRenderer=Unknown\n");assert(!GameRenderer::Selection(package,renderer,error));
    Write(ini,"[Launcher]\nRenderer=DXVK\nRenderer=Original\n");assert(!GameRenderer::Selection(package,renderer,error));
    Write(ini,"[Launcher]\nRenderer=Original\n");assert(GameRenderer::Selection(package,renderer,error)&&renderer==Kind::Original);
    Write(ini,"[Launcher]\nRenderer=Original (WGC)\n");assert(GameRenderer::Selection(package,renderer,error)&&renderer==Kind::OriginalWgc);
    const auto gameIni=game+L"HitmanBloodMoney.ini";
    const std::string exclusive="StartUpperPos 0,0\r\n\tWindow 0 # comment\r\nAnisotropy 16\r\n";
    auto windowed=exclusive;windowed[windowed.find("0 # comment")]='1';
    std::string gameConfig;
    Write(gameIni,exclusive);
    {
        GameRenderer::WindowedStartup startup;
        assert(startup.Prepare(game));
        assert(LauncherConnection::Detail::Read(gameIni,gameConfig,error)&&gameConfig==windowed);
    }
    assert(LauncherConnection::Detail::Read(gameIni,gameConfig,error)&&gameConfig==exclusive);
    Write(gameIni,"Window 0\nWindow 1\n");
    {
        GameRenderer::WindowedStartup startup;
        assert(!startup.Prepare(game));
        assert(LauncherConnection::Detail::Read(gameIni,gameConfig,error)&&gameConfig=="Window 0\nWindow 1\n");
    }
    assert(DeleteFileW(gameIni.c_str()));
    Write(ini,"[Launcher]\nRenderer=D3D9On12\n");assert(GameRenderer::Selection(package,renderer,error)&&renderer==Kind::D3D9On12);
    assert(GameRenderer::Bundle(package,error,Kind::D3D9On12));
    assert(GameRenderer::Bundle(package,error));
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::Original,error)&&!GameRenderer::Exists(target));
    Write(target,"Foreign ReShade fixture");
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::Original,error));
    assert(!GameRenderer::Switch(package,game,kSupportedSha256,Kind::OriginalWgc,error)&&!GameRenderer::Exists(receipt));
    assert(!GameRenderer::Switch(package,game,kSupportedSha256,Kind::DXVK,error)&&!GameRenderer::Exists(receipt));
    assert(DeleteFileW(target.c_str()));
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::DXVK,error)&&GameRenderer::Hash(target,GameRenderer::DllSha256));
    std::string configBytes;
    assert(LauncherConnection::Detail::Read(config,configBytes,error)&&configBytes==GameRenderer::DxvkProfile);
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::D3D9On12,error)&&GameRenderer::Hash(target,RendererIdentity::On12DllSha256));
    assert(!GameRenderer::Exists(config));
    Write(config,"# User configuration\ndxvk.trackPipelineLifetime = True\n");
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::DXVK,error));
    assert(LauncherConnection::Detail::Read(config,configBytes,error)&&configBytes=="# User configuration\ndxvk.trackPipelineLifetime = True\n");
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::D3D9On12,error));
    assert(LauncherConnection::Detail::Read(config,configBytes,error)&&configBytes=="# User configuration\ndxvk.trackPipelineLifetime = True\n");
    assert(DeleteFileW(config.c_str()));
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::OriginalWgc,error)&&!GameRenderer::Exists(target));
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::D3D9On12,error));
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::DXVK,error)&&GameRenderer::Hash(target,GameRenderer::DllSha256));
    auto alternate=game;for(auto& c:alternate)c=c==L'\\'?L'/':std::towupper(c);
    assert(GameRenderer::Switch(package,alternate,kSupportedSha256,Kind::DXVK,error));
    assert(GameRenderer::Receipt(game,kSupportedSha256)==GameRenderer::Receipt(game+L".\\",kSupportedSha256));
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::DXVK,error));
    assert(!GameRenderer::Switch(package,game,GameProfile::Profiles[1].sha256,Kind::Original,error)&&GameRenderer::Exists(target));
    {
        LauncherSettings::Detail::Handle locked(CreateFileW(target.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));assert(locked);
        assert(!GameRenderer::Switch(package,game,kSupportedSha256,Kind::Original,error)&&GameRenderer::Exists(target));
        assert(!GameRenderer::Switch(package,game,kSupportedSha256,Kind::D3D9On12,error)&&GameRenderer::Hash(target,GameRenderer::DllSha256));
    }
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::Original,error)&&!GameRenderer::Exists(target));
    assert(GameRenderer::Switch(package,game,kSupportedSha256,Kind::DXVK,error));
    Write(target,"Foreign replacement after installation");
    assert(!GameRenderer::Switch(package,game,kSupportedSha256,Kind::Original,error)&&!GameRenderer::Hash(target,GameRenderer::DllSha256));
    assert(DeleteFileW(target.c_str()));
    Write(receipt,"damaged receipt");assert(!GameRenderer::Switch(package,game,kSupportedSha256,Kind::DXVK,error)&&!GameRenderer::Exists(target));
    assert(DeleteFileW(receipt.c_str())&&DeleteFileW(config.c_str()));
    Write(source,"tampered package DLL");assert(!GameRenderer::Switch(package,game,kSupportedSha256,Kind::DXVK,error)&&!GameRenderer::Exists(target)&&!GameRenderer::Exists(receipt));
    assert(DeleteFileW(source.c_str())&&DeleteFileW(license.c_str())&&DeleteFileW(ini.c_str())&&DeleteFileW(on12Source.c_str()));
    assert(RemoveDirectoryW(game.c_str())&&RemoveDirectoryW(bundle.c_str())&&RemoveDirectoryW(on12.c_str())&&RemoveDirectoryW(package.c_str()));
    std::puts("DXVK renderer selection, pinned x86 bundle, original absence, reversible switch, foreign DLL protection, receipt and locked-file tests passed; no game launched.");
}
