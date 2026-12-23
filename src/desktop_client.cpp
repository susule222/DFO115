// Only the project's synthetic local QA profile, not a regular launcher.
// Invoked by the verified desktop runner with a pre-existing R40 test service.
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <fstream>
#include "native_launch_schema.hpp"
int wmain(int argc,wchar_t** argv){
 try{
  namespace fs=std::filesystem;
  const fs::path work=LR"(D:\DNF project\service\115US服务端\build\R57\run)";
  if(argc!=2||std::wstring_view(argv[1])!=L"--desktop-qa"||fs::current_path()!=work||fs::canonical(work)!=work)
   throw std::runtime_error("bad QA scope");
  std::ifstream receipt(work/L"ready.json");
  std::string status;
  if(!std::getline(receipt,status)||status.find(R"("running":true,"directory_port":31165,"game_port":31166})")==std::string::npos||
     fs::exists(work/L"desktop-stop.flag"))throw std::runtime_error("local test service not ready");
  const fs::path cwd=LR"(D:\DNF\client\115US\DFO115US)";
  const auto child=cwd/L"DFO.exe";
  if(fs::canonical(child)!=child)throw std::runtime_error("unexpected client redirection");
  auto args=dfo115::launch::synthetic_loopback(31165,L"9",L"2");
            const auto name=args.find(L"LAB_NO_ACCOUNT");args.replace(name,14,L"LAB115_ACCOUNT");
            const auto password=args.find(L"LAB_INVALID_AUTH");args.replace(password,16,L"Lab115-Only-Test-9");
  std::wstring command=L"\""+child.wstring()+L"\" "+args;
  STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
  const BOOL ok=CreateProcessW(child.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,cwd.c_str(),&si,&pi);
  const auto err=ok?ERROR_SUCCESS:GetLastError();
  SecureZeroMemory(command.data(),command.size()*sizeof(wchar_t));
  SecureZeroMemory(args.data(),args.size()*sizeof(wchar_t));
  if(!ok){std::cerr<<"client start error "<<err<<"\n";return 2;}
  std::cout<<pi.dwProcessId<<"\n";CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
  return 0;
 }catch(const std::exception&){std::cerr<<"desktop client precondition failed\n";return 1;}
}
