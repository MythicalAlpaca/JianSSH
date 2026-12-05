#include "jianssh/app/workspace_controller.hpp"
#include "jianssh/ui/motion.hpp"
#include <SDL.h>
#include "jianssh/ui/surface.hpp"
#ifndef _WIN32
#include "app_icon.hpp"
#endif
#include "jianssh_version.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <memory>

namespace {
using Clock=std::chrono::steady_clock;
constexpr char kVersion[]=JIANSSH_VERSION_STRING;
constexpr char kWindowTitle[]="JianSSH " JIANSSH_VERSION_STRING " · 从容连接";
void print_version(){
#ifdef _WIN32
 constexpr char platform[]="Windows";
#else
 constexpr char platform[]="Linux";
#endif
 std::printf("JianSSH %s（%s 桌面版）\n",kVersion,platform);
}
std::filesystem::path config_path(){
 if(auto* p=std::getenv("XDG_CONFIG_HOME");p&&*p)return std::filesystem::path(p)/"JianSSH/jianssh.db";
#ifdef _WIN32
 if(auto* a=std::getenv("APPDATA");a&&*a)return std::filesystem::path(a)/"JianSSH/jianssh.db";
 if(auto* u=std::getenv("USERPROFILE");u&&*u)return std::filesystem::path(u)/"AppData/Roaming/JianSSH/jianssh.db";
 throw std::runtime_error("需要 APPDATA 或 USERPROFILE 环境变量");
#else
 auto* h=std::getenv("HOME");if(!h||!*h)throw std::runtime_error("需要 HOME 或 XDG_CONFIG_HOME 环境变量");
 return std::filesystem::path(h)/".config/JianSSH/jianssh.db";
#endif
}
}
int run_application(int argc,char**argv){
    int smoke_ms=0;bool reduced=false;std::string capture,metrics;std::filesystem::path database;
    int win_w=1280,win_h=800;
    jianssh::app::ThemeMode theme=jianssh::app::ThemeMode::System;
    for(int i=1;i<argc;++i){std::string a=argv[i];
    if(a=="--version"){print_version();return 0;}
    if(a=="--help"){
     print_version();
     std::puts("用法：\n"
               "  JianSSH --version  显示版本后退出\n"
               "  JianSSH --help     显示用法后退出\n"
               "  JianSSH [--smoke-ms 毫秒] [--screenshot 文件.bmp] [--metrics 文件] [--data-dir 目录] [--reduced-motion] [--theme system|dark|light] [--window 宽x高]");
     return 0;
    }
    if(a=="--reduced-motion")reduced=true;
    else if(a=="--window"&&i+1<argc){std::string v=argv[++i];int w=0,h=0;
     if(std::sscanf(v.c_str(),"%dx%d",&w,&h)!=2||w<300||h<200||w>8192||h>8192){std::fprintf(stderr,"窗口尺寸必须为 宽x高，且范围在 300x200..8192x8192 之间\n");return 1;}
     win_w=w;win_h=h;}
    else if(a=="--theme"&&i+1<argc){std::string v=argv[++i];
     if(v=="dark")theme=jianssh::app::ThemeMode::Dark;
     else if(v=="light")theme=jianssh::app::ThemeMode::Light;
     else if(v=="system")theme=jianssh::app::ThemeMode::System;
     else {std::fprintf(stderr,"主题必须是 system、dark 或 light\n");return 1;}}
    else if((a=="--smoke-ms"||a=="--screenshot"||a=="--metrics"||a=="--data-dir")&&i+1<argc){std::string v=argv[++i];if(a=="--smoke-ms")smoke_ms=std::stoi(v);else if(a=="--screenshot")capture=v;else if(a=="--metrics")metrics=v;else database=std::filesystem::path(v)/"jianssh.db";}
    }
 if(database.empty())database=config_path();
 if(smoke_ms<0||smoke_ms>3600000)throw std::invalid_argument("冒烟运行时长必须在 0..3600000 毫秒之间");
 const auto boot=Clock::now();
 const bool timing=std::getenv("JIANSSH_TIMING")!=nullptr;
 auto mark=[&](const char* phase){if(timing)std::fprintf(stderr,"启动耗时 %-12s %.1f ms\n",phase,std::chrono::duration<double,std::milli>(Clock::now()-boot).count());};
  using namespace jianssh::ui;
  static constexpr Font regular{Typeface::Regular, 15.5f};
  static constexpr Font heading{Typeface::Heading, 24.f};
  static constexpr Font mono{Typeface::Mono, 15.5f};
  const WorkspaceFonts fonts{&regular, &heading, &mono};
  SDL_SetHint(SDL_HINT_IME_SHOW_UI,"1");
#ifdef _WIN32
  SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS,"permonitorv2");
  SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON,"1");
  SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL,"1");
#endif
  if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER)!=0) {
      std::fprintf(stderr,"SDL 初始化失败：%s\n",SDL_GetError());
      return 1;
  }
  struct SdlCleanup { ~SdlCleanup() { SDL_Quit(); } } sdl_cleanup;
  mark("SDL");
  std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
      SDL_CreateWindow(kWindowTitle, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                       win_w, win_h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI), SDL_DestroyWindow);
  if(!window) { std::fprintf(stderr,"窗口创建失败：%s\n",SDL_GetError()); return 1; }
  SDL_SetWindowMinimumSize(window.get(),300,200);
#ifndef _WIN32
  if(auto* icon=SDL_CreateRGBSurfaceWithFormatFrom((void*)app_icon_rgba,app_icon_width,app_icon_height,32,app_icon_width*4,SDL_PIXELFORMAT_RGBA32)) {
      SDL_SetWindowIcon(window.get(),icon);
      SDL_FreeSurface(icon);
  }
#endif
  mark("窗口");
  Surface surface(window.get());
  bool running=true;
  unsigned frames=0,waits=0;
  double frame_ms_total=0, slowest_frame_ms=0, first_frame_ms=0, startup_ms=0;
  const auto start=Clock::now();
  int result=0;
 try{
  jianssh::app::WorkspaceController controller(database);auto cb=controller.callbacks();auto setting=controller.model().settings;setting.reduced_motion=reduced;setting.theme=theme;cb.setting(setting);
  mark("控制器");
   jianssh::ui::Workspace workspace(kVersion);
  // Follow the display refresh rate so animations are paced at the panel's
  // native cadence instead of a fixed 60 Hz timer; clamp runaway drivers.
  int refresh_hz=60;
  const int display=SDL_GetWindowDisplayIndex(window.get());
  if(SDL_DisplayMode mode{};SDL_GetCurrentDisplayMode(display>=0?display:0,&mode)==0&&mode.refresh_rate>=50)refresh_hz=std::clamp(mode.refresh_rate,50,240);
  const auto refresh_interval=std::chrono::nanoseconds(1'000'000'000LL/refresh_hz);
  jianssh::ui::FrameScheduler scheduler(refresh_interval);
  bool force_now=false;
  while(running){
    const auto now=Clock::now();
    if(smoke_ms>0&&now-start>=std::chrono::milliseconds(smoke_ms)) {
     if(!capture.empty()&&(!frames||!surface.screenshot(capture.c_str())))result=1;
     break;
    }
   controller.tick();
   const auto flags=SDL_GetWindowFlags(window.get());
   const bool visible=!(flags&(SDL_WINDOW_MINIMIZED|SDL_WINDOW_HIDDEN));
   if(visible&&(force_now||surface.input_pending()||scheduler.time_until_frame(now).count()==0)){
    if(frames==0)mark("首帧前");
     int width, height;
#ifdef _WIN32
     SDL_GetWindowSizeInPixels(window.get(), &width, &height);
#else
     SDL_GetWindowSize(window.get(), &width, &height);
#endif
      surface.begin(width, height, !workspace.terminal_input_active());
      if(!frames)mark("绘制目标");
      workspace.draw(controller.model(), controller.callbacks(), fonts);
      if(!frames)mark("首帧布局");
     if (!surface.present(window.get())) {
      std::fprintf(stderr,"SOUI 图像显示失败：%s\n",SDL_GetError());
      result=1;
      break;
     }
     const auto presented=Clock::now();
     const double frame_ms=std::chrono::duration<double,std::milli>(presented-now).count();
     frame_ms_total+=frame_ms;
     slowest_frame_ms=std::max(slowest_frame_ms,frame_ms);
      if(!frames){
       first_frame_ms=frame_ms;
       startup_ms=std::chrono::duration<double,std::milli>(presented-boot).count();
      }
     ++frames;
     if (!capture.empty() && smoke_ms>0 && now-start>=std::chrono::milliseconds(smoke_ms-100)) {
      if (!surface.screenshot(capture.c_str())) result=1;
      capture.clear();
     }
     scheduler.did_render(now);
    if(frames==1)mark("首帧完成");
   }
   force_now=false;
   // Hidden windows still service the controller without drawing off-screen frames.
   int timeout=visible?static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(scheduler.time_until_frame(Clock::now())).count()):250;
   if(controller.has_pending_output()||(visible&&surface.input_pending()))timeout=std::min(timeout,1);
   if(smoke_ms>0)timeout=std::min(timeout,50);
   SDL_Event e;++waits;
   if(SDL_WaitEventTimeout(&e,timeout)){
    do{surface.event(e);if(e.type==SDL_QUIT||(e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_CLOSE))running=false;force_now=true;}while(SDL_PollEvent(&e));
   }
  }
  controller.begin_shutdown();
  const auto shutdown_deadline=Clock::now()+std::chrono::seconds(10);
  while(!controller.shutdown_complete()&&Clock::now()<shutdown_deadline){controller.tick();SDL_Delay(5);}
  if(!controller.shutdown_complete()){std::fprintf(stderr,"存储在 10 秒内未完成关闭，请检查数据库状态\n");result=1;}
  const auto elapsed=std::chrono::duration<double>(Clock::now()-start).count();
  std::fprintf(stdout,"JianSSH 桌面驱动=%s 帧数=%u 等待=%u 用时=%.3f 秒\n",SDL_GetCurrentVideoDriver(),frames,waits,elapsed);
  if(!metrics.empty()){
   std::ofstream out(metrics);
   out<<"{\"driver\":\""<<SDL_GetCurrentVideoDriver()<<"\",\"renderer\":\""<<surface.renderer_name()
      <<"\",\"frames\":"<<frames<<",\"waits\":"<<waits<<",\"elapsed_seconds\":"<<elapsed
       <<",\"startup_ms\":"<<startup_ms<<",\"first_frame_ms\":"<<first_frame_ms<<",\"mean_frame_ms\":"<<(frames?frame_ms_total/frames:0)
      <<",\"mean_followup_frame_ms\":"<<(frames>1?(frame_ms_total-first_frame_ms)/(frames-1):0)
      <<",\"max_frame_ms\":"<<slowest_frame_ms
      <<",\"reduced_motion\":"<<(controller.model().settings.reduced_motion?"true":"false")
      <<",\"theme\":\""<<(theme==jianssh::app::ThemeMode::Dark?"dark":theme==jianssh::app::ThemeMode::Light?"light":"system")<<"\"}\n";
  }
 }catch(const std::exception& e){std::fprintf(stderr,"JianSSH 错误：%s\n",e.what());result=1;}
 return result;
}

int main(int argc,char**argv){try{return run_application(argc,argv);}catch(const std::exception& e){
 std::fprintf(stderr,"JianSSH 错误：%s\n",e.what());
#if defined(_WIN32) && !defined(SDL_MAIN_HANDLED)
 SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"JianSSH",e.what(),nullptr);
#endif
 return 1;}}
