#pragma once
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <filesystem>
#include <vector>

// Capture only the largest visible window belonging to the owned guest child.
// The caller must already have passed the offline Windows Sandbox guard.
namespace dfo115::guest_snapshot {
struct Window { DWORD pid; HWND hwnd{}; long long area{}; };
inline BOOL CALLBACK find(HWND h, LPARAM p){
    auto& w=*reinterpret_cast<Window*>(p);
    DWORD pid{};
    GetWindowThreadProcessId(h,&pid);
    RECT r{};
    if(pid==w.pid && IsWindowVisible(h) && GetClientRect(h,&r)){
        const auto area=static_cast<long long>(r.right-r.left)*(r.bottom-r.top);
        if(area>w.area && area<=16777216){w.hwnd=h;w.area=area;}
    }
    return TRUE;
}
inline bool capture(DWORD pid,const std::filesystem::path& path){
    Window w{pid};
    EnumWindows(find,reinterpret_cast<LPARAM>(&w));
    RECT r{};
    if(!w.hwnd || !GetClientRect(w.hwnd,&r))return false;
    POINT origin{};
    if(!ClientToScreen(w.hwnd,&origin))return false;
    const auto screen=GetDC(nullptr);
    if(!screen)return false;
    const auto dc=CreateCompatibleDC(screen);
    const auto bitmap=CreateCompatibleBitmap(screen,r.right,r.bottom);
    if(!dc || !bitmap){if(dc)DeleteDC(dc);if(bitmap)DeleteObject(bitmap);ReleaseDC(nullptr,screen);return false;}
    const auto old=SelectObject(dc,bitmap);
    const bool copied=BitBlt(dc,0,0,r.right,r.bottom,screen,origin.x,origin.y,SRCCOPY|CAPTUREBLT)!=FALSE;
    SelectObject(dc,old);
    DeleteDC(dc);
    ReleaseDC(nullptr,screen);
    bool saved=false;
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token{};
    if(copied && Gdiplus::GdiplusStartup(&token,&input,nullptr)==Gdiplus::Ok){
        {
            UINT count{},bytes{};
            if(Gdiplus::GetImageEncodersSize(&count,&bytes)==Gdiplus::Ok && bytes){
                std::vector<unsigned char> memory(bytes);
                auto* enc=reinterpret_cast<Gdiplus::ImageCodecInfo*>(memory.data());
                if(Gdiplus::GetImageEncoders(count,bytes,enc)==Gdiplus::Ok){
                    Gdiplus::Bitmap image(bitmap,nullptr);
                    for(UINT i=0;i<count;++i)if(std::wstring_view(enc[i].MimeType)==L"image/png"){
                        saved=image.Save(path.c_str(),&enc[i].Clsid,nullptr)==Gdiplus::Ok;
                        break;
                    }
                }
            }
        }
        Gdiplus::GdiplusShutdown(token);
    }
    DeleteObject(bitmap);
    return saved;
}
}
