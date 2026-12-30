#include "contour/ui.hpp"
#include "contour/dns_provider_mark.hpp"
#include "contour/route_check_scope.hpp"
#include "contour/profile_list_view.hpp"
#include "contour/source_selection.hpp"
#include "contour/dns_region.hpp"
#include "contour/runtime_intent.hpp"
#include "contour/platform.hpp"
#include "contour/ip_lookup_win.hpp"
#include "contour/lan_win.hpp"
#include "contour/network_scope_win.hpp"
#include "contour/router_win.hpp"
#include "contour/router_profiles_win.hpp"
#include "contour/lan_services_win.hpp"
#include "contour/radio_win.hpp"
#include "contour/radio_survey.hpp"
#include "contour/radio_kml_win.hpp"
#include "contour/dish_catalog.hpp"
#include "contour/dish_sensor_win.hpp"
#include "contour/dish_download_win.hpp"
#include "contour/wifi_survey.hpp"
#include "contour/dav_win.hpp"
#include "contour/rfb_win.hpp"
#include "contour/snmp.hpp"
#include "contour/ssh_win.hpp"
#include "contour/ftp_win.hpp"
#include "contour/smb_win.hpp"
#include "contour/mqtt_win.hpp"
#include "contour/telnet_win.hpp"
#include "contour/dlna_win.hpp"
#include "contour/onvif_win.hpp"
#include "contour/camera_player_win.hpp"
#include "contour/rdp_win.hpp"
#include "contour/batch.hpp"
#include "contour/store.hpp"
#include "contour/import.hpp"
#include "contour/media_win.hpp"
#include "contour/iptv.hpp"
#include "contour/stream_probe.hpp"
#include "contour/epg_win.hpp"
#include "contour/seo_win.hpp"
#include "contour/search_metrics_win.hpp"
#include "contour/site_watch_win.hpp"
#include "contour/speed_win.hpp"
#include <ctime>
#include <cwchar>
#include <charconv>
#include <cctype>
#include "contour/protected_settings.hpp"
#include "contour/dashboard_layout.hpp"
#include "contour/workflow.hpp"
#include "contour/gateway_win.hpp"
#include "contour/browser_win.hpp"
#include "contour/browser_history_win.hpp"
#include "contour/component_audit_win.hpp"
#include "contour_component_pins.hpp"
#include "contour/route_host_win.hpp"
#include "contour/tunnel_run_win.hpp"
#include "contour/route_monitor_win.hpp"
#include "optional_dpi_win.hpp"
#include "contour/qr_scan_win.hpp"
#include "contour/qr_camera_supervisor_win.hpp"
#include "contour/qr_camera_ui_state.hpp"
#include "contour/media_mask.hpp"
#include "contour/dbip_win.hpp"
#include "contour/tunnel_request.hpp"
#include "contour/profiles_win.hpp"
#include "contour/subscription_win.hpp"
#include "contour/profile_scan_win.hpp"
#include "native_os_win.hpp"
#include "contour/dns_health.hpp"
#include "contour/dns_availability.hpp"
#include "contour/scanner_rating_win.hpp"
#include "sha256_bytes_win.hpp"
#include "contour/routing_cards_win.hpp"
#include "contour/process_routes_win.hpp"
#include <cmath>
#include <limits>
#include <cstring>
#include <cstdio>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dlgs.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <psapi.h>
#include <ole2.h>
#include <uiautomation.h>
#include <oleacc.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string_view>
#include <set>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>
namespace contour {
namespace {
constexpr UINT progress_message=WM_APP+10,done_message=WM_APP+11,tray_message=WM_APP+12,focus_message=WM_APP+13,connection_message=WM_APP+14,media_message=WM_APP+20,subscription_message=WM_APP+21,scan_message=WM_APP+22,source_message=WM_APP+23,dns_message=WM_APP+24,dpi_scan_message=WM_APP+25,browser_message=WM_APP+26,tv_message=WM_APP+27,watch_message=WM_APP+28,wifi_message=WM_APP+29,vnc_message=WM_APP+30,mqtt_message=WM_APP+31,console_message=WM_APP+32,camera_video_message=WM_APP+33,radio_message=WM_APP+35,gateway_health_message=WM_APP+36,qr_message=WM_APP+37,dbip_message=WM_APP+38,recovery_message=WM_APP+39,component_audit_message=WM_APP+40,scanner_rating_message=WM_APP+41,network_scope_message=WM_APP+42,router_prepare_message=WM_APP+43,route_check_message=WM_APP+44,qr_refresh_message=WM_APP+45;
constexpr UINT_PTR rdp_timer=49,component_timer=50,dns_observation_timer=51,dns_scope_edit_timer=52,route_restore_wait_timer=53,route_resume_timer=54,app_socket_timer=55,network_scope_timer=56,task_activity_timer=57,qr_camera_timer=58,camera_video_timer=59;
constexpr UINT_PTR media_timer=20,progress_timer=21,gateway_timer=22,dpi_timer=23,tor_timer=24,i2p_timer=25,route_timer=26,browser_timer=27,watch_timer=28,restore_timer=29,smart_dns_timer=39;
constexpr int tray_open=9101,tray_stop=9102,tray_exit=9103,tray_route_stop=9104;
constexpr int contour_icon=101;
const UINT taskbar_created=RegisterWindowMessageW(L"TaskbarCreated");
const UINT show_existing_message=RegisterWindowMessageW(L"ContourScopePro.ShowExisting.v1");
constexpr int target_id=10,code_id=11,marker_id=12,extra_id=13,consent_id=14;
ID2D1Factory* factory=nullptr;
IDWriteFactory* writer=nullptr;
template<class T>void release(T*& p){if(p){p->Release();p=nullptr;}}
D2D1_COLOR_F color(unsigned rgb){return D2D1::ColorF(rgb);}
struct Palette {unsigned bg=0x24292e,panel=0x2b3035,border=0x464d54,text=0xe9eced,muted=0xaab3bb,accent=0x7fc7c8,accentText=0x24292e,selected=0x35464a,sidebar=0x202429,footer=0x30363b;bool high_contrast=false;};
struct Skin {
    ID2D1HwndRenderTarget* target=nullptr;
    ID2D1SolidColorBrush* brush=nullptr;
    IDWriteTextFormat* format=nullptr;
    Palette palette;
    float font=15,zoom=1,detail_font=13;
    bool bold=false,button=false,card=false,draw_text=true,tile=false,active_tab=false,hero=false,navigation=false;
    int nav_icon=-1;float nav_scale=1.f,nav_center=16.f,nav_text_x=30.f;
    std::wstring subtitle,visual_text;
    int service_mark=-1;int provider_mark=-1;bool provider_inline=false;
    bool brand=false,flat=false,toggle_switch=false,checkbox=false,choice_check=false,hover=false,ellipsize=false,left_align=false,primary_fill=false,large_switch=false,switch_right=false,pill=false,check_button=false,strong_outline=false,accent_icon=false,caption_control=false,caption_close=false;
    IDWriteTextFormat* detail_format=nullptr;
    bool row_text_center=false;
    ~Skin(){release(brush);release(target);release(format);release(detail_format);}
    void paint_nav_icon(float cy){
        if(nav_icon<0)return;
        const float x=nav_center,y=cy;brush->SetColor(color(active_tab||accent_icon?palette.accent:palette.muted));if(nav_scale!=1.f)target->SetTransform(D2D1::Matrix3x2F::Scale(nav_scale,nav_scale,D2D1::Point2F(x,y)));
        auto ln=[&](float a,float b,float c,float d){target->DrawLine(D2D1::Point2F(x+a,y+b),D2D1::Point2F(x+c,y+d),brush,1.5f);};
        auto circle=[&](float a,float b,float r){target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x+a,y+b),r,r),brush,1.45f);};
        auto ellipse=[&](float a,float b,float rx,float ry){target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x+a,y+b),rx,ry),brush,1.4f);};
        auto rect=[&](float a,float b,float c,float d){target->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x+a,y+b,x+c,y+d),1.5f,1.5f),brush,1.4f);};
        switch(nav_icon){
        case 0:circle(0,0,7);ln(0,1,4,-3);ln(-4,4,4,4);break;
        case 1:ln(-8,-4,0,-8);ln(0,-8,8,-4);ln(-5,0,0,-3);ln(0,-3,5,0);circle(0,4,1.25f);break;
        case 2:circle(0,-6,2.4f);circle(-7,5,2.4f);circle(7,5,2.4f);ln(0,-3,0,1);ln(0,1,-7,1);ln(0,1,7,1);ln(-7,1,-7,2.5f);ln(7,1,7,2.5f);break;
        case 3:circle(0,0,7.4f);ellipse(0,0,3.4f,7.4f);ln(-7.2f,0,7.2f,0);break;
        case 4:ln(-7,-6,0,-8);ln(0,-8,7,-6);ln(7,-6,6,2);ln(6,2,0,8);ln(0,8,-6,2);ln(-6,2,-7,-6);ln(-3,0,-1,2);ln(-1,2,3,-2);break;
        case 5:ln(-8,0,-4,0);ln(-4,0,-2,-7);ln(-2,-7,1,6);ln(1,6,3,-2);ln(3,-2,8,-2);break;
        case 6:rect(-2,-8,2,-4);rect(-8,4,-4,8);rect(4,4,8,8);ln(0,-4,0,0);ln(-6,0,6,0);ln(-6,0,-6,4);ln(6,0,6,4);break;
        case 7:rect(-8,-7,8,7);ln(-8,-3,8,-3);circle(-5,-5,0.65f);break;
        case 8:ln(-7,7,2,-2);ln(-5,8,4,-1);ln(2,-2,1,-6);ln(1,-6,5,-8);ln(5,-8,4,-3);ln(4,-3,8,-4);ln(8,-4,6,0);ln(6,0,4,-1);break;
        case 9:for(float dy:{-5.f,0.f,5.f}){circle(-6,dy,1.0f);ln(-2,dy,8,dy);}break;
        case 10:ellipse(0,-6,7,3);ln(-7,-6,-7,6);ln(7,-6,7,6);ellipse(0,0,7,3);ellipse(0,6,7,3);break;
        case 11:circle(0,0,5.5f);circle(0,0,2);ln(-8,0,-5.5f,0);ln(8,0,5.5f,0);ln(0,-8,0,-5.5f);ln(0,8,0,5.5f);break;
        case 12:ln(-7,7,-6,2);ln(-6,2,4,-8);ln(4,-8,8,-4);ln(8,-4,-2,6);ln(-2,6,-7,7);ln(1,-5,5,-1);break;
        case 13:ln(-6,7,-6,1);ln(-2,7,-2,-3);ln(2,7,2,-7);ln(6,7,6,-9);break;
        case 14:ln(-7,-5,7,-5);ln(-4,-5,-3,-8);ln(-3,-8,3,-8);ln(3,-8,4,-5);rect(-5,-4,5,8);ln(-2,-2,-2,5);ln(2,-2,2,5);break;
        case 15:ln(-7,0,7,0);ln(2,-5,7,0);ln(7,0,2,5);break;
        case 16:rect(-5,-1,5,7);ellipse(0,-1,3,4);circle(0,3,1);break;
        case 17:ln(-7,6,7,6);ln(0,-7,0,3);ln(-4,-1,0,3);ln(0,3,4,-1);break;
        case 18:ln(-7,6,7,6);ln(0,3,0,-7);ln(-4,-3,0,-7);ln(0,-7,4,-3);break;
        case 19:ln(-7,0,7,0);ln(0,-7,0,7);break;
        case 20:ln(1,-8,-6,1);ln(-6,1,-1,1);ln(-1,1,-3,8);ln(-3,8,7,-2);ln(7,-2,2,-2);ln(2,-2,1,-8);break;
        case 21:circle(0,0,8);ln(-4,0,-1,3);ln(-1,3,5,-4);break;
        case 22:rect(-8,-8,-1,-1);rect(1,-8,8,-1);rect(-8,1,-1,8);rect(1,1,8,8);break;
        case 23:circle(0,0,8);ln(0,-5,0,2);circle(0,5,.8f);break;
        default:break;
        }
        if(nav_scale!=1.f)target->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    // Original, illustrative provider-family symbols, not third-party brand artwork.
    // Shapes remain distinct in monochrome and use the current accessible palette.
    static void paint_provider_mark_on(ID2D1RenderTarget* target,ID2D1SolidColorBrush* brush,const Palette& palette,int provider_mark,float cx,float cy,float diameter){
        if(provider_mark<0||diameter<4)return;const float k=diameter/24.f;
        auto p=[&](float x,float y){return D2D1::Point2F(cx+x*k,cy+y*k);};
        auto lin=[&](float a,float b,float c,float d){target->DrawLine(p(a,b),p(c,d),brush,1.65f*k);};
        auto ring=[&](float x,float y,float r){target->DrawEllipse(D2D1::Ellipse(p(x,y),r*k,r*k),brush,1.55f*k);};
        auto dot=[&](float x,float y,float r){target->FillEllipse(D2D1::Ellipse(p(x,y),r*k,r*k),brush);};
        auto path=[&](std::initializer_list<D2D1_POINT_2F> points,bool closed=false){ID2D1PathGeometry* g=nullptr;ID2D1GeometrySink* sink=nullptr;if(SUCCEEDED(factory->CreatePathGeometry(&g))&&SUCCEEDED(g->Open(&sink))){auto it=points.begin();if(it!=points.end()){sink->BeginFigure(*it++,D2D1_FIGURE_BEGIN_HOLLOW);for(;it!=points.end();++it)sink->AddLine(*it);sink->EndFigure(closed?D2D1_FIGURE_END_CLOSED:D2D1_FIGURE_END_OPEN);}if(SUCCEEDED(sink->Close()))target->DrawGeometry(g,brush,1.65f*k);}release(sink);release(g);};
        const std::array<unsigned,11> dark_marks={0x63e0d2,0x65dcdf,0x9fbfff,0xff9f99,0xa0e77e,0xc6a5ff,0xffd17b,0x7ee7af,0x92c9ff,0xf3b6ee,0xffbd8a};
        const std::array<unsigned,11> light_marks={0x176b64,0x006e76,0x345c9e,0xb53646,0x38751b,0x6e47a5,0x956003,0x196d45,0x315f9b,0x933e85,0x975118};
        const auto index=static_cast<std::size_t>(provider_mark);const unsigned bg=palette.panel;const unsigned luminance=299*((bg>>16)&255)+587*((bg>>8)&255)+114*(bg&255);const bool light=luminance>128000;
        const unsigned accent=palette.high_contrast?palette.text:index<dark_marks.size()?(light?light_marks[index]:dark_marks[index]):palette.accent;
        brush->SetColor(color(palette.panel));target->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx-11*k,cy-11*k,cx+11*k,cy+11*k),5*k,5*k),brush);
        brush->SetColor(color(palette.high_contrast?palette.text:palette.border));target->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx-11*k,cy-11*k,cx+11*k,cy+11*k),5*k,5*k),brush,1*k);
        brush->SetColor(color(accent));
        using M=DnsProviderMark;switch(static_cast<M>(provider_mark)){
        case M::ai: // central processor and four neural terminals
            path({p(-4,-4),p(4,-4),p(4,4),p(-4,4)},true);dot(0,0,1.7f);
            for(int i:{-1,1}){lin(i*4,0,i*8,0);dot(i*8,0,1.5f);lin(0,i*4,0,i*8);dot(0,i*8,1.5f);}break;
        case M::geohide: // masked globe
            ring(0,0,7.5f);target->DrawEllipse(D2D1::Ellipse(p(0,0),3.2f*k,7.5f*k),brush,1.4f*k);lin(-7,0,7,0);brush->SetColor(color(palette.text));path({p(-8,5),p(0,-3),p(8,5)});break;
        case M::comss: // shield with a security check
            path({p(-7,-6),p(0,-9),p(7,-6),p(6,3),p(0,8),p(-6,3)},true);path({p(-4,0),p(-1,3),p(4,-3)});break;
        case M::xbox: // game-controller silhouette, no proprietary X artwork
            path({p(-8,4),p(-7,-4),p(-3,-6),p(3,-6),p(7,-4),p(8,4),p(6,7),p(2,3),p(-2,3),p(-6,7)},true);lin(-6,-1,-2,-1);lin(-4,-3,-4,1);dot(4,-2,1.1f);dot(6,0,1.1f);break;
        case M::malw: // interlocking network links
            ring(-3,0,4.7f);ring(3,0,4.7f);brush->SetColor(color(palette.text));lin(-2,-4,2,-4);lin(-2,4,2,4);break;
        case M::bezmezhau: // infinity and boundary-free arrows
            path({p(-8,0),p(-5,-4),p(-2,-4),p(5,4),p(8,0),p(5,-4),p(2,-4),p(-5,4),p(-8,0)});break;
        case M::geodema: // map locator
            path({p(0,8),p(-6,0),p(-6,-4),p(-3,-7),p(3,-7),p(6,-4),p(6,0),p(0,8)},true);ring(0,-3,2.5f);break;
        case M::webshift: // two offset route arrows
            path({p(-9,-3),p(7,-3),p(3,-7)});lin(7,-3,3,1);path({p(9,4),p(-7,4),p(-3,8)});lin(-7,4,-3,0);break;
        case M::magic: // four-point spark and smaller satellite
            path({p(0,-9),p(2,-2),p(9,0),p(2,2),p(0,9),p(-2,2),p(-9,0),p(-2,-2)},true);brush->SetColor(color(palette.text));dot(7,-7,1.4f);break;
        case M::dagami: // nested angular gemstone
            path({p(0,-9),p(8,-2),p(0,9),p(-8,-2)},true);path({p(-8,-2),p(8,-2),p(0,2),p(-8,-2)});lin(0,2,0,9);break;
        default: // neutral resolver/network infrastructure
            for(float y:{-5.f,1.f,7.f}){lin(-6,y,6,y);dot(-6,y,1.3f);dot(6,y,1.3f);}lin(0,-8,0,8);break;
        }
    }
    void paint_provider_mark(float cx,float cy,float diameter){paint_provider_mark_on(target,brush,palette,provider_mark,cx,cy,diameter);}
    void paint(HWND hwnd) {
        PAINTSTRUCT ps;BeginPaint(hwnd,&ps);RECT rc{};GetClientRect(hwnd,&rc);
        auto dpi=static_cast<float>(window_dpi_compatible(hwnd))*zoom;
        if(!target && rc.right>0&&rc.bottom>0) {
            auto properties=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,D2D1::PixelFormat(),dpi,dpi);
            auto result=factory->CreateHwndRenderTarget(properties,D2D1::HwndRenderTargetProperties(hwnd,D2D1::SizeU(static_cast<UINT>(rc.right),static_cast<UINT>(rc.bottom))),&target);
            if(FAILED(result)){properties.type=D2D1_RENDER_TARGET_TYPE_SOFTWARE;factory->CreateHwndRenderTarget(properties,D2D1::HwndRenderTargetProperties(hwnd,D2D1::SizeU(static_cast<UINT>(rc.right),static_cast<UINT>(rc.bottom))),&target);}
            if(target)target->CreateSolidColorBrush(color(palette.text),&brush);
        }
        if(target&&brush) {
            target->BeginDraw();target->Clear(color(palette.bg));
            auto size=target->GetSize();auto bounds=D2D1::RectF(1,1,size.width-1,size.height-1);
            if(brand){
                const auto cx=size.width*.5f,cy=size.height*.5f;
                brush->SetColor(color(palette.accent));
                const float scale=std::min(size.width,size.height)/40.f;auto matrix=D2D1::Matrix3x2F::Scale(scale,scale,D2D1::Point2F(cx,cy))*D2D1::Matrix3x2F::Rotation(-34.f,D2D1::Point2F(cx,cy));
                target->SetTransform(matrix);
                target->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx-18,cy-9,cx+3,cy+3),6,6),brush,3.2f);
                target->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx-3,cy-3,cx+18,cy+9),6,6),brush,3.2f);
                target->SetTransform(D2D1::Matrix3x2F::Identity());
            }
            if(service_mark>=0){
                const auto cx=size.width*.5f,cy=size.height*.5f;const float r=std::min(cx,cy)-2;
                auto point=[&](float x,float y){return D2D1::Point2F(cx+x,cy+y);};
                auto polygon=[&](std::initializer_list<D2D1_POINT_2F> vertices){ID2D1PathGeometry* path=nullptr;ID2D1GeometrySink* sink=nullptr;if(SUCCEEDED(factory->CreatePathGeometry(&path))&&SUCCEEDED(path->Open(&sink))){auto it=vertices.begin();if(it!=vertices.end()){sink->BeginFigure(*it++,D2D1_FIGURE_BEGIN_FILLED);for(;it!=vertices.end();++it)sink->AddLine(*it);sink->EndFigure(D2D1_FIGURE_END_CLOSED);}if(SUCCEEDED(sink->Close()))target->FillGeometry(path,brush);}release(sink);release(path);};
                if(service_mark==0){
                    brush->SetColor(color(0x11191e));target->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx-r,cy-r,cx+r,cy+r),r*.25f,r*.25f),brush);
                    brush->SetColor(color(0xffffff));ID2D1PathGeometry* path=nullptr;ID2D1GeometrySink* sink=nullptr;
                    if(SUCCEEDED(factory->CreatePathGeometry(&path))&&SUCCEEDED(path->Open(&sink))){
                        sink->BeginFigure(point(-r*.26f,r*.18f),D2D1_FIGURE_BEGIN_HOLLOW);
                        sink->AddLine(point(-r*.26f,-r*.42f));
                        sink->AddBezier(D2D1::BezierSegment(point(-r*.26f,-r*.91f),point(r*.28f,-r*.96f),point(r*.48f,-r*.59f)));
                        sink->AddBezier(D2D1::BezierSegment(point(r*.61f,-r*.33f),point(r*.43f,-r*.12f),point(r*.14f,r*.04f)));
                        sink->AddLine(point(-r*.16f,r*.21f));sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        if(SUCCEEDED(sink->Close()))for(int i=0;i<6;++i){target->SetTransform(D2D1::Matrix3x2F::Rotation(i*60.f,point(0,0)));target->DrawGeometry(path,brush,std::max(1.35f,r*.10f));}
                        target->SetTransform(D2D1::Matrix3x2F::Identity());
                    }release(sink);release(path);
                }else if(service_mark==1){
                    brush->SetColor(color(0x11191e));target->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx-r,cy-r,cx+r,cy+r),r*.25f,r*.25f),brush);brush->SetColor(D2D1::ColorF(0xe58b58));for(int i=0;i<12;++i){float a=i*.5235988f+.06f;float radius=r*(i%3==0?.91f:i%3==1?.77f:.84f);target->DrawLine(point(std::cos(a)*r*.12f,std::sin(a)*r*.12f),point(std::cos(a)*radius,std::sin(a)*radius),brush,std::max(1.5f,r*.15f));}
                }else if(service_mark==2){
                    brush->SetColor(D2D1::ColorF(0xed252b));target->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx-r,cy-r*.72f,cx+r,cy+r*.72f),4,4),brush);
                    brush->SetColor(D2D1::ColorF(0xffffff));polygon({point(-r*.22f,-r*.39f),point(r*.44f,0),point(-r*.22f,r*.39f)});
                }else if(service_mark==3){
                    brush->SetColor(D2D1::ColorF(0x12191f));target->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx-r,cy-r,cx+r,cy+r),4,4),brush);
                    brush->SetColor(D2D1::ColorF(0xf4f6f7));target->DrawLine(point(-r*.42f,r*.55f),point(-r*.42f,-r*.55f),brush,2);target->DrawLine(point(-r*.42f,-r*.55f),point(r*.38f,-r*.55f),brush,2);target->DrawLine(point(r*.38f,-r*.55f),point(r*.38f,0),brush,2);target->DrawLine(point(r*.38f,0),point(-r*.42f,0),brush,2);target->DrawLine(point(0,0),point(r*.48f,r*.55f),brush,2);brush->SetColor(D2D1::ColorF(0xee2e37));target->FillEllipse(D2D1::Ellipse(point(r*.65f,-r*.66f),2.4f,2.4f),brush);
                }else if(service_mark==4){
                    brush->SetColor(D2D1::ColorF(0x279ad5));target->FillEllipse(D2D1::Ellipse(point(0,0),r,r),brush);brush->SetColor(D2D1::ColorF(0xffffff));polygon({point(-r*.65f,-r*.01f),point(r*.65f,-r*.53f),point(r*.34f,r*.56f),point(-r*.06f,r*.19f),point(-r*.22f,r*.37f),point(-r*.18f,r*.09f)});brush->SetColor(D2D1::ColorF(0x279ad5));target->DrawLine(point(-r*.12f,r*.13f),point(r*.43f,-r*.34f),brush,std::max(1.f,r*.07f));
                }else if(service_mark==6){brush->SetColor(color(0x174b9a));target->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx-r,cy-r*.65f,cx+r,cy+r*.65f),2,2),brush);brush->SetColor(color(0xffd44c));for(int i=0;i<12;++i){const float a=i*.5235988f;target->FillEllipse(D2D1::Ellipse(point(std::cos(a)*r*.42f,std::sin(a)*r*.42f),std::max(.55f,r*.07f),std::max(.55f,r*.07f)),brush);}}
                else if(service_mark==7){brush->SetColor(color(0xffffff));target->FillRectangle(D2D1::RectF(cx-r,cy-r*.65f,cx+r,cy+r*.65f),brush);brush->SetColor(color(0xc73945));for(int i=0;i<7;++i){const float yy=cy-r*.65f+r*.2f*i;target->FillRectangle(D2D1::RectF(cx-r,yy,cx+r,yy+r*.10f),brush);}brush->SetColor(color(0x244a84));target->FillRectangle(D2D1::RectF(cx-r,cy-r*.65f,cx-r*.05f,cy+r*.06f),brush);}
                else{brush->SetColor(color(palette.accent));target->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx-r*.76f,cy-r*.76f,cx+r*.76f,cy+r*.76f),4,4),brush,1.5f);target->DrawLine(point(-r*.4f,0),point(r*.4f,0),brush,1.5f);target->DrawLine(point(0,-r*.4f),point(0,r*.4f),brush,1.5f);}
            }
            if((button||card)&&!toggle_switch&&!check_button&&!choice_check&&(!flat||active_tab||GetFocus()==hwnd||((caption_control||navigation)&&hover))) {
                brush->SetColor(color(caption_close&&hover?0xc42b1c:button?(primary_fill&&IsWindowEnabled(hwnd)?palette.accent:(active_tab||(hover&&!navigation)?palette.selected:palette.panel)):palette.panel));
                const float radius=caption_control?0.f:pill?size.height*.5f:button?5.f:7.f;target->FillRoundedRectangle(D2D1::RoundedRect(bounds,radius,radius),brush);
                brush->SetColor(color(GetFocus()==hwnd||active_tab||(!navigation&&hover)?palette.accent:(navigation&&hover)||strong_outline?palette.muted:palette.border));
                if(strong_outline&&!active_tab&&!hover&&GetFocus()!=hwnd)brush->SetOpacity(.80f);
                target->DrawRoundedRectangle(D2D1::RoundedRect(bounds,radius,radius),brush,GetFocus()==hwnd?2.f:strong_outline?1.35f:1.f);brush->SetOpacity(1.f);
            }
            if(check_button){const float cx=size.width*.5f,cy=size.height*.5f,half=std::min(11.f,std::min(cx,cy)-2);auto rect=D2D1::RoundedRect(D2D1::RectF(cx-half,cy-half,cx+half,cy+half),4,4);brush->SetColor(color(active_tab?palette.accent:palette.muted));if(active_tab){target->FillRoundedRectangle(rect,brush);brush->SetColor(color(palette.accentText));target->DrawLine(D2D1::Point2F(cx-half*.5f,cy),D2D1::Point2F(cx-half*.1f,cy+half*.4f),brush,2);target->DrawLine(D2D1::Point2F(cx-half*.1f,cy+half*.4f),D2D1::Point2F(cx+half*.55f,cy-half*.45f),brush,2);}else target->DrawRoundedRectangle(rect,brush,1.5f);if(GetFocus()==hwnd){brush->SetColor(color(palette.accent));target->DrawRoundedRectangle(D2D1::RoundedRect(bounds,4,4),brush,1);}}
            if(checkbox||choice_check){
                const float cy=size.height*.5f;const bool checked=choice_check?active_tab:SendMessageW(hwnd,BM_GETCHECK,0,0)==BST_CHECKED;
                brush->SetColor(color(checked?palette.accent:palette.border));target->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(4,cy-7,18,cy+7),2,2),brush,1.5f);
                if(checked){target->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(4,cy-7,18,cy+7),2,2),brush);brush->SetColor(color(palette.accentText));target->DrawLine(D2D1::Point2F(7,cy),D2D1::Point2F(10,cy+3),brush,1.65f);target->DrawLine(D2D1::Point2F(10,cy+3),D2D1::Point2F(15,cy-3),brush,1.65f);}
                if(choice_check&&GetFocus()==hwnd){brush->SetColor(color(palette.accent));target->DrawRoundedRectangle(D2D1::RoundedRect(bounds,4,4),brush,1);}
            }
            if(toggle_switch){
                const float cy=size.height*.5f,sw=large_switch?66.f:34.f,sh=large_switch?32.f:18.f,sx=switch_right?std::max(8.f,size.width-sw-10.f):8.f;
                brush->SetColor(color(active_tab?palette.accent:palette.border));
                target->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sx,cy-sh*.5f,sx+sw,cy+sh*.5f),sh*.5f,sh*.5f),brush);
                brush->SetColor(color(active_tab?palette.accentText:palette.muted));
                target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(active_tab?sx+sw-sh*.5f:sx+sh*.5f,cy),large_switch?12.f:6.f,large_switch?12.f:6.f),brush);
                if(GetFocus()==hwnd){brush->SetColor(color(palette.accent));target->DrawRoundedRectangle(D2D1::RoundedRect(bounds,5,5),brush,1);}
            }
            if(hero&&size.width>=420.0f) {
                const auto cx=size.width-65.0f,cy=size.height*0.49f;
                brush->SetColor(color(palette.border));brush->SetOpacity(0.65f);
                for(float r=21;r<76;r+=12)target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx,cy),r,r),brush,1);
                brush->SetColor(color(palette.accent));brush->SetOpacity(0.65f);
                target->DrawLine(D2D1::Point2F(cx-64,cy+35),D2D1::Point2F(cx-23,cy+12),brush,1.3f);
                target->DrawLine(D2D1::Point2F(cx-23,cy+12),D2D1::Point2F(cx+3,cy+19),brush,1.3f);
                target->DrawLine(D2D1::Point2F(cx+3,cy+19),D2D1::Point2F(cx+18,cy-16),brush,1.3f);
                target->DrawLine(D2D1::Point2F(cx+18,cy-16),D2D1::Point2F(cx+52,cy-34),brush,1.3f);
                for(auto point:{D2D1::Point2F(cx-23,cy+12),D2D1::Point2F(cx+3,cy+19),D2D1::Point2F(cx+18,cy-16)})
                    target->FillEllipse(D2D1::Ellipse(point,2.1f,2.1f),brush);
                brush->SetOpacity(1.0f);
            }
            if(provider_mark>=0)paint_provider_mark(provider_inline?nav_center:size.width*.5f,size.height*.5f,provider_inline?std::min(28.f,size.height-4):std::min(size.width,size.height)-2);
            if(draw_text&&!brand&&!check_button&&service_mark<0) {
                if(!format) {
                    writer->CreateTextFormat(L"Segoe UI",nullptr,bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,font,L"ru-RU",&format);
                    if(format){format->SetWordWrapping(navigation||ellipsize||pill?DWRITE_WORD_WRAPPING_NO_WRAP:DWRITE_WORD_WRAPPING_WRAP);if(navigation||ellipsize){DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};IDWriteInlineObject* sign=nullptr;if(SUCCEEDED(writer->CreateEllipsisTrimmingSign(format,&sign)))format->SetTrimming(&trim,sign);release(sign);}format->SetParagraphAlignment((button&&!tile)||checkbox||pill||row_text_center?DWRITE_PARAGRAPH_ALIGNMENT_CENTER:DWRITE_PARAGRAPH_ALIGNMENT_NEAR);format->SetTextAlignment((button&&!tile&&!navigation&&!toggle_switch&&!left_align)||pill?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_LEADING);}
                }
                if(navigation)paint_nav_icon(size.height*0.5f);
                int n=GetWindowTextLengthW(hwnd);std::wstring text(static_cast<std::size_t>(n)+1,0);GetWindowTextW(hwnd,text.data(),n+1);
                if(!visual_text.empty()){text=visual_text;n=static_cast<int>(text.size());}
                brush->SetColor(color(IsWindowEnabled(hwnd)?(primary_fill?palette.accentText:palette.text):palette.muted));
                if(tile) {
                    // Center the entire measured title/subtitle stack, rather than centering
                    // two independently guessed rectangles. Keep a clipped budget for long text.
                    const float x=navigation?nav_text_x+2.f:15.f, max_x=std::max(x+1.f,size.width-8.f),width=max_x-x,pad=5.f,gap=subtitle.empty()?0.f:3.f,available=std::max(1.f,size.height-2*pad);
                    IDWriteTextLayout* title_layout=nullptr;IDWriteTextLayout* detail_layout=nullptr;
                    if(format)writer->CreateTextLayout(text.data(),static_cast<UINT32>(n),format,width,available,&title_layout);
                    if(!subtitle.empty()){
                        if(!detail_format)writer->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,detail_font,L"ru-RU",&detail_format);
                        if(detail_format)writer->CreateTextLayout(subtitle.data(),static_cast<UINT32>(subtitle.size()),detail_format,width,available,&detail_layout);
                    }
                    DWRITE_TEXT_METRICS title_metrics{},detail_metrics{};if(title_layout){title_layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);title_layout->GetMetrics(&title_metrics);}if(detail_layout){detail_layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);detail_layout->GetMetrics(&detail_metrics);}
                    auto line_heights=[](IDWriteTextLayout* layout){std::vector<DWRITE_LINE_METRICS> lines;if(!layout)return lines;UINT32 count=0;layout->GetLineMetrics(nullptr,0,&count);if(count&&count<=4096){lines.resize(count);if(FAILED(layout->GetLineMetrics(lines.data(),count,&count)))lines.clear();else lines.resize(count);}return lines;};
                    const auto title_lines=line_heights(title_layout),detail_lines=line_heights(detail_layout);
                    auto complete_lines=[](const std::vector<DWRITE_LINE_METRICS>& lines,float measured,float limit){if(measured<=limit)return measured;float height=0;for(const auto& line:lines){if(height+line.height>limit+.01f)break;height+=line.height;}return height>0?height:std::min(measured,limit);};
                    const float detail_min=detail_lines.empty()?0.f:detail_lines.front().height;
                    const float title_budget=complete_lines(title_lines,title_metrics.height,std::max(0.f,available-gap-detail_min));
                    const float detail_budget=complete_lines(detail_lines,detail_metrics.height,std::max(0.f,available-title_budget-gap));
                    const float top=pad+std::max(0.f,(available-title_budget-gap-detail_budget)*.5f);
                    auto draw_layout=[&](IDWriteTextLayout* layout,float y,float h){if(!layout||h<=0)return;target->PushAxisAlignedClip(D2D1::RectF(x,y,max_x,y+h),D2D1_ANTIALIAS_MODE_ALIASED);target->DrawTextLayout(D2D1::Point2F(x,y),layout,brush,D2D1_DRAW_TEXT_OPTIONS_CLIP);target->PopAxisAlignedClip();};
                    draw_layout(title_layout,top,title_budget);brush->SetColor(color(palette.muted));draw_layout(detail_layout,top+title_budget+gap,detail_budget);release(title_layout);release(detail_layout);
                } else if(format){const float inset=(button||pill)?1.f:0.f;const auto rect=D2D1::RectF(toggle_switch?(switch_right?8.f:(large_switch?85.0f:49.0f)):(checkbox||choice_check)?24.0f:navigation?nav_text_x:(button?8.0f:pill?5.f:0),inset,size.width-(switch_right?(large_switch?82.f:48.f):(button||pill?5.0f:0)),std::max(inset,size.height-inset));
                    if(row_text_center&&!button&&!checkbox&&!pill&&rect.right>rect.left&&rect.bottom>rect.top){IDWriteTextLayout* layout=nullptr;if(SUCCEEDED(writer->CreateTextLayout(text.data(),static_cast<UINT32>(n),format,rect.right-rect.left,rect.bottom-rect.top,&layout))&&layout){DWRITE_TEXT_METRICS metrics{};layout->GetMetrics(&metrics);if(metrics.height>rect.bottom-rect.top)layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);target->DrawTextLayout(D2D1::Point2F(rect.left,rect.top),layout,brush,D2D1_DRAW_TEXT_OPTIONS_CLIP);release(layout);}else target->DrawText(text.data(),static_cast<UINT32>(n),format,rect,brush,D2D1_DRAW_TEXT_OPTIONS_CLIP);}else target->DrawText(text.data(),static_cast<UINT32>(n),format,rect,brush,D2D1_DRAW_TEXT_OPTIONS_CLIP);}
            }
            auto result=target->EndDraw();
            if(result==D2DERR_RECREATE_TARGET){release(brush);release(target);InvalidateRect(hwnd,nullptr,FALSE);}
        }
        EndPaint(hwnd,&ps);
    }
};
LRESULT CALLBACK skin_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    auto* s=reinterpret_cast<Skin*>(data);
    switch(msg) {
    case WM_PAINT:s->paint(hwnd);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_SIZE:if(s->target)s->target->Resize(D2D1::SizeU(LOWORD(lp),HIWORD(lp)));InvalidateRect(hwnd,nullptr,FALSE);break;
    case WM_SETFOCUS:if(s->button)automation_focus(hwnd);PostMessageW(GetParent(hwnd),focus_message,reinterpret_cast<WPARAM>(hwnd),0);[[fallthrough]];
    case WM_KILLFOCUS:case WM_ENABLE:InvalidateRect(hwnd,nullptr,FALSE);break;
    case WM_MOUSEMOVE:if(s->button&&!s->hover){s->hover=true;TRACKMOUSEEVENT event{sizeof(TRACKMOUSEEVENT),TME_LEAVE,hwnd,0};TrackMouseEvent(&event);InvalidateRect(hwnd,nullptr,FALSE);}break;
    case WM_MOUSELEAVE:if(s->hover){s->hover=false;InvalidateRect(hwnd,nullptr,FALSE);}break;
    case BM_SETCHECK:if(s->checkbox){auto result=DefSubclassProc(hwnd,msg,wp,lp);InvalidateRect(hwnd,nullptr,FALSE);return result;}break;
    case WM_GETOBJECT:if(s->button&&static_cast<LONG>(lp)==UiaRootObjectId)return automation_object(hwnd,wp,lp);break;
    case WM_NCDESTROY:{RemovePropW(hwnd,L"Contour.DnsProviderMark");RemovePropW(hwnd,L"Contour.RowCenter");RemovePropW(hwnd,L"Contour.RowStack");RemovePropW(hwnd,automation_tag_name);auto result=DefSubclassProc(hwnd,msg,wp,lp);RemoveWindowSubclass(hwnd,skin_proc,1);delete s;return result;}
    }
    return DefSubclassProc(hwnd,msg,wp,lp);
}
struct RootState {std::string page,filter="Все",group;std::vector<std::string> back;std::map<std::string,std::map<int,std::string>> inputs;std::size_t history_page=0,report_page=0,project_page=0;int report_line=0;bool technical=false;int scroll=0;std::int64_t selected=0,selected_project=0;std::map<std::string,bool> consents;};
struct App {
    HINSTANCE instance{};
    HWND hwnd{},viewport{},input{};
    HFONT input_font{};
    std::unique_ptr<NativeConsole> console;std::atomic<bool> console_posted=false;bool console_tls=true;ConsoleKind console_kind=ConsoleKind::telnet;ConsoleState::Phase console_rendered=ConsoleState::Phase::off;
    std::unique_ptr<NativeMqtt> mqtt;std::atomic<bool> mqtt_posted=false;bool mqtt_tls=true;MqttState::Phase mqtt_rendered=MqttState::Phase::off;
    HWND vnc_surface{};std::unique_ptr<NativeRfb> vnc;bool vnc_visible=false;float vnc_y=0,vnc_height=0;RfbPhase vnc_rendered_phase=RfbPhase::off;bool vnc_rendered_frame=false;wchar_t vnc_high=0;std::map<WPARAM,std::uint32_t> vnc_pressed_keys;
    HWND media_surface{};std::unique_ptr<NativeMedia> media;float media_y=0,media_height=0;bool media_visible=false,seek_drag=false;
    std::vector<TvChannel> tv_channels;bool tv_loaded=false,tv_loading=false,tv_storage_failed=false,tv_guide_loading=false,guide_storage_failed=false;
    std::size_t tv_page=0,guide_channel_index=SIZE_MAX,record_page=0;std::filesystem::path record_directory;bool record_directory_loaded=false;std::string tv_udpxy;bool tv_udpxy_loaded=false;std::string tv_feedback,guide_feedback,guide_channel_id,guide_channel_name;Guide tv_guide;std::string guide_source;std::optional<GuideCache> tv_guide_ready;std::optional<Playlist> tv_ready;std::string tv_error;std::jthread tv_worker;std::string media_title,record_source,record_title;
    std::mutex radio_mutex;MobileRadioSnapshot radio_data;std::map<std::array<std::uint8_t,16>,std::vector<std::optional<unsigned>>> radio_series;std::string radio_note;bool radio_started=false,radio_busy=false,radio_meter=false;std::atomic_bool radio_discard=false;
    std::vector<SurveySample> survey_rows;std::vector<CellTower> survey_towers;RadioMapProjection survey_projection;std::string survey_note,survey_selection;bool survey_neighbors=false,survey_visible=false,survey_drag=false;HWND survey_surface{};float survey_y=0,survey_height=0;double survey_zoom=1,survey_pan_x=0,survey_pan_y=0;POINT survey_pointer{};bool survey_moved=false;
    std::mutex dish_mutex;DishCatalog dish_catalog;DishSensorSnapshot dish_sensor;std::string dish_note,dish_filter,dish_selected,dish_selected_tuning;bool dish_busy=false,dish_read=false,dish_show_catalog=false,dish_cache_loaded=false,dish_packages=false;std::size_t dish_page=0;std::string dish_access="Все",dish_kind="Все";std::optional<std::string> dish_cache_pending;
    std::optional<decltype(dish_angles(0.,0.,0.))> dish_geometry;std::optional<std::pair<double,double>> dish_visible_site;std::set<std::string> dish_favorites;bool dish_favorites_loaded=false,dish_favorites_only=false;
    WifiSnapshot wifi_data;std::vector<WifiSignal> wifi_samples;std::mutex wifi_mutex;bool wifi_started=false,wifi_busy=false,wifi_meter=false;
    std::mutex dav_mutex;std::shared_ptr<DavClient> dav_client;std::vector<DavEntry> dav_entries;std::string dav_directory,dav_note;bool dav_busy=false;std::size_t dav_page=0;
    std::mutex snmp_mutex;SnmpScan snmp_result;bool snmp_busy=false;std::size_t snmp_page=0;
    std::mutex ssh_mutex;std::shared_ptr<SshClient> ssh_client;SshHostKey ssh_observed;SftpList ssh_files;std::string ssh_note,ssh_output;std::filesystem::path ssh_key_file;bool ssh_busy=false,ssh_file_mode=false;std::size_t ssh_page=0;
    HWND rdp_surface{};std::unique_ptr<NativeRdp> rdp_client;bool rdp_visible=false;float rdp_y=0,rdp_h=0;unsigned rdp_width=1024,rdp_height=768;RdpState rdp_state;std::string rdp_draft_host,rdp_draft_port="3389",rdp_draft_user;
    HWND camera_surface{};std::unique_ptr<NativeCameraPlayer> camera_player;bool camera_video_visible=false;float camera_video_y=0,camera_video_h=0;
    std::mutex camera_mutex;std::shared_ptr<OnvifClient> camera_client;std::optional<OnvifDevice> camera_device;std::string camera_uri,camera_selected_profile,camera_note;std::uint64_t camera_selection_generation=0,camera_view_epoch=0;bool camera_busy=false;std::atomic<bool> camera_discard=false;std::size_t camera_page=0;
    std::mutex dlna_mutex;std::optional<DlnaDevice> dlna_device;DlnaPage dlna_page;std::vector<SsdpAnnouncement> dlna_found;std::vector<std::pair<std::string,std::string>> dlna_path;std::vector<unsigned> dlna_offsets{0};std::string dlna_note;bool dlna_busy=false;std::size_t dlna_visual_page=0,dlna_found_page=0;
    std::mutex smb_mutex;std::shared_ptr<SmbClient> smb_client;SmbListing smb_listing;std::string smb_note;bool smb_busy=false;std::atomic_bool smb_discard=false;std::size_t smb_page=0;
    std::mutex ftp_mutex;std::shared_ptr<FtpClient> ftp_client;FtpListing ftp_listing;std::string ftp_note;FtpSecurity ftp_security=FtpSecurity::explicit_tls;bool ftp_busy=false;std::size_t ftp_page=0;int wifi_filter=0;std::size_t wifi_page=0;
    HWND browser_surface{};std::unique_ptr<NativeBrowser> browser;BrowserMode browser_mode=BrowserMode::web;bool browser_visible=false,browser_start_pending=false,browser_address_dirty=false,browser_syncing_address=false;float browser_y=0,browser_height=0,browser_width=0;std::string browser_pending_address,browser_ledger_feedback,browser_bookmark_feedback;std::uint64_t browser_last_sequence=0;
    Palette palette;
    NativeGateway gateway;GatewayPhase gateway_phase=GatewayPhase::off;std::jthread gateway_health_worker;std::mutex gateway_health_mutex;std::optional<std::pair<std::uint64_t,ProfileHealth>> gateway_health_result;bool gateway_health_busy=false,gateway_health_auto=false;std::uint64_t gateway_generation=0;ULONGLONG gateway_health_due=0;std::string gateway_health_note;std::string gateway_pool_primary;std::vector<std::string> gateway_pool_reserves;bool gateway_pool_loaded=false;std::size_t gateway_pool_count=0,gateway_pool_page=0;unsigned gateway_pool_rotation=0;bool gateway_pool_score=false;std::string gateway_pool_filter;
    struct DbipUiResult {std::string note;std::vector<std::pair<DbIpKind,DbIpRow>> rows;};
    bool dbip_busy=false;std::mutex dbip_mutex;std::string dbip_progress,dbip_note,dbip_results_page,dbip_pending_page;DbipUiResult dbip_pending;std::vector<std::pair<DbIpKind,DbIpRow>> dbip_rows;std::optional<DbIpSearch> dbip_last_search;DbIpKind dbip_last_kind=DbIpKind::city;
    std::optional<MediaMaskPlan> mask_plan;MediaMaskResult mask_result,mask_pending;std::string mask_note;bool mask_busy=false,mask_discard=false;
    QrScanResult qr_result,qr_pending_result;std::string qr_note,qr_pending_note;bool qr_busy=false,qr_discard=false;std::jthread qr_worker;std::uint64_t qr_result_generation=0;
    QrUiCaptureGate qr_camera_gate;std::optional<QrHostSession> qr_camera_session;std::uint64_t qr_camera_ticket=0;bool qr_camera_listing=false;std::vector<QrCameraDevice> qr_camera_devices;std::optional<std::size_t> qr_camera_selected;std::size_t qr_camera_page=0;std::optional<QrCameraFrame> qr_camera_preview;std::string qr_camera_note;
    NativeDpi dpi_core;GatewayPhase dpi_phase=GatewayPhase::off;NativeSmartDnsGateway smart_dns_core;SmartDnsGatewayPhase smart_dns_phase=SmartDnsGatewayPhase::off;std::string smart_dns_provider,smart_dns_provider_id,smart_dns_gateway_feedback;RuntimeIntent intent;
    DpiStrategy dpi_strategy=DpiStrategy::split1;std::optional<DpiOptions> dpi_custom;DpiOptions dpi_running;std::string dpi_apply_feedback;bool dpi_constructor=false;std::string dpi_service="YouTube";int dpi_section=0;std::vector<std::pair<std::string,std::string>> dpi_events;std::string dpi_last_event;
    std::jthread dpi_worker;std::mutex dpi_mutex;std::atomic_bool dpi_done{false};bool dpi_scanning=false;
    enum class DpiJobKind {none,draft,search,active};DpiJobKind dpi_job=DpiJobKind::none;std::stop_token dpi_job_ticket;std::string dpi_job_service;
    struct DpiResult {DpiStrategy strategy;bool passed=false;std::int64_t latency=0;std::string description;bool full=false,control_ok=false;unsigned target_ok=0,target_total=0,content_ok=0,content_total=0,transport_ok=0,transport_total=0,rounds_total=1,rounds_passed=0;ProfileServiceReceipt receipt;};
    struct DpiActiveObservation {DpiResult result;std::shared_ptr<GatewayProbeBinding> binding; // observation handle only; supervisor retains sole process/job ownership
        std::string network,when;std::uint64_t route=0;};
    std::map<std::string,DpiActiveObservation> dpi_active_observations;std::chrono::steady_clock::time_point dpi_active_checked{};
    bool dpi_auto_select=false;std::uint64_t dpi_scan_epoch=0;std::string dpi_scan_network,dpi_baseline_note;std::optional<DpiStrategy> dpi_auto_candidate;
    std::vector<DpiResult> dpi_results;std::string dpi_feedback;HWND native_dpi_list=nullptr;std::optional<DpiStrategy> native_dpi_draft;std::vector<DpiStrategy> native_dpi_ids;std::vector<std::array<std::wstring,5>> native_dpi_rows;
    NativeTor tor_core;TorPhase tor_phase=TorPhase::off;int tor_progress=0;
    NativeI2p i2p_core;GatewayPhase i2p_phase=GatewayPhase::off;
    struct RoutePoolDisplay {std::string name;std::vector<std::string> labels;};
    std::map<std::string,RoutePoolDisplay> route_pool_display;std::string route_pool_shape;
    std::map<std::string,std::string> route_traffic_names;std::string route_traffic_shape;std::size_t route_traffic_page=0;
    struct SocketDisplay{std::string path;std::vector<std::string> cards;};NativeAppSocketMonitor app_socket_monitor;std::vector<SocketDisplay> app_socket_groups;std::vector<std::string> app_socket_paths;std::size_t app_socket_page=0,app_socket_domain_only=0;bool app_socket_scope_failed=false;
    NativeRouteHost route_host;NativeRouteMonitor route_monitor;RouteHostPhase route_phase=RouteHostPhase::off;std::string route_last_event,route_header_count="0 / 0",route_header_dns;std::vector<std::pair<std::string,std::string>> route_events;
    RouteRestoreCoordinator route_restore_wait,route_resume_wait;std::uint64_t route_restore_generation=0,route_resume_generation=0;bool route_sleep_seen=false,route_sleep_was_ready=false,route_sleep_was_waiting=false,route_resume_auto=false;std::string route_restore_note,route_restore_config,route_sleep_config,route_active_config_identity,route_active_physical_identity;
    std::atomic_uint64_t route_epoch{0};
    std::string network_receipt_session=std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64())+"-"+utc_now();
    NetworkScopeSnapshot network_scope_ui;std::atomic_uint64_t network_scope_generation{0};std::string network_last_observed;bool network_seen=false;std::uint64_t network_scope_epoch=0;bool network_scope_busy=false;std::mutex network_scope_mutex;std::optional<std::pair<std::uint64_t,NetworkScopeSnapshot>> network_scope_pending;std::jthread network_scope_worker;bool route_pending=false,route_attempted=false,route_stop_requested=false,route_recovery_required=false,route_need_dpi=false,route_need_tor=false,route_need_i2p=false,route_started_dpi=false,route_started_tor=false,route_started_i2p=false;
    std::string route_fallback="direct",route_default_profile,route_dns="auto",route_feedback,route_recovery_note;std::jthread route_recovery_worker;std::mutex route_recovery_mutex;Json route_recovery_result=Json::object();std::string route_recovery_error;bool route_recovery_busy=false,legacy_accept_requested=false;std::string legacy_accept_digest;
    bool route_dns_via_default=true;
    std::jthread dns_worker;std::mutex dns_mutex;std::atomic_bool dns_done{false};bool dns_running=false,dns_registry_running=false,dns_access_running=false;
    enum class DnsJobKind {none,registry,availability,single,gateway,matrix,custom};DnsJobKind dns_job=DnsJobKind::none;std::stop_token dns_job_ticket;std::set<std::string> dns_job_region_keys;
    struct DnsAvailabilityRun{std::string network;std::uint64_t epoch=0;std::vector<DnsAvailabilityProvider> providers;bool controlled=false;};std::optional<DnsAvailabilityRun> dns_availability_pending;
    struct DnsPeerRegion{std::string endpoint,network;std::uint64_t route=0,generation=0;DnsRegion region;};std::map<std::string,DnsPeerRegion> dns_peer_regions;
    std::mutex dns_observation_mutex;DnsObservationClock dns_observation_clock;std::uint64_t dns_ui_observed_generation=0;
    std::vector<HWND> dns_comparison_measurements;DnsObservationStamp dns_matrix_stamp,dns_single_stamp;bool dns_matrix_complete=false,dns_single_complete=false;
    std::string custom_dns_edit_id,custom_dns_transport="doh",custom_dns_feedback,custom_dns_test_endpoint,custom_dns_test_transport,custom_dns_test_text;DnsObservationStamp custom_dns_test_stamp;bool custom_dns_test_complete=false,custom_dns_running=false;
    std::string dns_single_domain;std::map<std::string,std::string> dns_single_endpoints;
    std::map<std::string,std::pair<DnsHealth,DnsHealth>> dns_results;std::map<std::string,std::string> dns_access_results;std::string dns_service="ChatGPT",dns_transport="doh",dns_feedback;
    int dns_section=1;std::set<std::string> dns_matrix_services{"ChatGPT"};std::vector<DnsMatrixRow> dns_matrix_rows;std::vector<std::pair<std::string,ProfileHealth>> smart_dns_gateway_rows;std::size_t dns_matrix_total=0,dns_matrix_finished=0;std::string dns_matrix_scope,dns_matrix_open,dns_selected_id,dns_selected_transport="doh";bool dns_selection_loaded=false;
    std::string blocking_service;std::int64_t blocking_report_id=0,blocking_active_report_id=0;bool blocking_trace_enabled=true,blocking_reference_enabled=false;
    bool ip_bgp_enabled=false;
    std::string profile_feedback;
    RoutingCard card_draft;std::string card_feedback;std::vector<RunningExecutable> process_choices;std::vector<InstalledBrowser> browser_choices;
    std::filesystem::path directory;
    std::unique_ptr<Store> store;
    std::string storage_error,theme="dark",data_export_feedback;
    double zoom=.90;bool close_to_tray=true,creating_caption=false,tray_restore_maximized=false;
    int root=0,next_id=500,content_height=0;
    bool rebuilding=false,running=false,exiting=false,tray_registered=false,tray_v4=false;std::uint64_t report_generation=0;
    ULONGLONG last_tray_activation=0;int rendered_root=0;std::string rendered_page;
    std::array<RootState,4> roots;
    std::vector<HWND> widgets,backdrops;std::map<int,HWND> persistent_shell;std::vector<std::pair<HWND,RECT>> persistent_shell_geometry;HWND full_text_tooltips=nullptr;std::map<HWND,std::wstring> tooltip_texts;
    std::map<int,std::function<void()>> actions;
    std::vector<Report> history;
    std::mutex live_mutex;
    Report live;
    std::optional<BatchOutcome> live_batch;
    std::optional<AndroidImportPlan> import_plan;
    std::jthread worker,connection_worker,subscription_worker,scan_worker,source_worker;
    struct SourceRow { std::string uri,name; GatewayProfile profile; std::optional<ProfileHealth> health; std::string pinned_uri; std::optional<ProxyExitObservation> exit;std::string source_id,measured_at,previous_state;long long previous_https_ms=0;std::vector<std::string> source_ids;std::optional<Fact> icmp;std::string rating_id; };
    std::mutex source_mutex; std::vector<SourceRow> source_rows;std::uint64_t source_rows_revision=0;ULONGLONG source_view_last_render=0; std::set<std::string> source_selected; std::map<std::string,std::string> source_reports;Json source_states=Json::object();std::string source_fetched_at;std::atomic_bool source_paused=false;
    std::atomic<bool> source_done=false,source_fetch_cancelled=false; bool source_running=false,source_cache_loaded=false,source_exit_running=false,source_scan_after_fetch=false;int source_performance=1;bool source_catalog_first=true;std::size_t sources_catalog_page=0; std::string source_feedback,source_filter="Все",source_country;int source_anonymity=-1; std::size_t source_page=0;
    struct ScannerHistoryCache {ScannerRatingScope scope;std::filesystem::path dir;ScannerRatingMap ratings;bool loaded=false,busy=false,error=false;std::uint64_t generation=0;std::jthread worker;std::mutex mutex;struct Pending{std::uint64_t generation;ScannerRatingMap ratings;bool cancelled=false,failed=false;};std::optional<Pending> pending;};ScannerHistoryCache scan_history_cache,source_history_cache;int scan_rating_mode=0,source_rating_mode=0;ULONGLONG scanner_network_checked=0;std::uint64_t scanner_network_epoch=0;std::string scanner_ui_network;
    struct ScanRow {std::size_t index{};GatewayProfile profile;std::optional<ProfileHealth> health;std::optional<ProxyExitObservation> exit;std::string rating_id;};
    std::mutex scan_mutex;std::vector<ScanRow> scan_rows;std::atomic<bool> scan_done=false;bool scan_running=false,scan_exit_running=false;std::string scan_feedback,scan_country,scan_control_note,scan_filter_protocol,scan_target_key;int scan_target_code=0,scan_anonymity=-1,scan_filter_health=0;
    bool subscription_running=false;
    std::optional<SubscriptionPlan> subscription_ready;
    std::string subscription_error,subscription_feedback;
    std::mutex connection_mutex;
    std::string connection="Определение сети…";
    bool progress_pending=false;
    std::atomic<bool> done=false;
    std::string preview_text;
    Skin background,viewport_background;
    App(HINSTANCE h,std::filesystem::path d):instance(h),directory(std::move(d)) {
        open_store();
        if(store){history=store->reports();try{roots[3].selected_project=std::stoll(store->get("selected-project","0"));}catch(...){}theme=store->get("theme","dark");close_to_tray=store->get("close-to-tray-v1","1")!="0";try{auto saved_zoom=store->get("zoom");zoom=saved_zoom.empty()?.90:std::stod(saved_zoom);if(saved_zoom.empty()&&!store->readonly())store->set("zoom","0.900000");}catch(...){zoom=.90;}tray_restore_maximized=store->get("placement-maximized-v1","0")=="1";}
        if(store)try{source_performance=std::clamp(std::stoi(store->get("source-performance-v1","1")),0,2);}catch(...){}
        if(store)try{auto selected=Json::parse(store->get("source-selection-v1","[]"));if(selected.is_array()&&selected.size()<=128)for(const auto& item:selected)if(item.is_string()&&item.get<std::string>().size()<=80)source_selected.insert(item.get<std::string>());}catch(...){}
        if(store)dpi_auto_select=store->get("dpi-auto-select-v1","0")=="1";
        if(store)try{auto raw=std::stoi(store->get("dpi-strategy-v1","0"));for(const auto& [strategy,name]:dpi_strategies())if(static_cast<int>(strategy)==raw)dpi_strategy=strategy;}catch(...){}
        if(store)try{auto raw=store->get("dpi-options-v2");if(!raw.empty()){auto j=Json::parse(raw);if(j.value("custom",false)){dpi_custom=dpi_options_from_json(j);}else{auto n=j.value("preset",0);for(const auto& [strategy,name]:dpi_strategies())if(static_cast<int>(strategy)==n)dpi_strategy=strategy;}}}catch(...){dpi_apply_feedback="Сохранённый конструктор недействителен; выбран обычный профиль.";}

        if(store){load_runtime_intent();route_recovery_required=store->get("system-route-pending-v1","0")=="1";if(route_recovery_required){auto saved=store->get("system-route-last-diagnostic-v1");if(!saved.empty())try{auto diagnostic=Json::parse(saved);route_feedback=diagnostic.value("detail","");}catch(...){}route_recovery_note=store->get("system-route-recovery-v1").empty()?"Старый журнал не содержит точного исходного снимка. Снять блокировку автоматически нельзя; выполните проверку только чтением.":"Будет проверено фактическое восстановление исходных маршрутов, DNS и WFP.";}route_fallback=store->get("route-fallback-v1","direct");if(route_fallback!="direct"&&route_fallback!="block"&&route_fallback!="server")route_fallback="direct";route_default_profile=store->get("route-default-profile-v1","");route_dns=store->get("route-common-dns-v1","auto");if(route_dns!="cloudflare"&&route_dns!="google"&&route_dns!="system"&&route_dns!="auto")route_dns="auto";if(route_dns=="system"&&route_fallback!="direct")route_dns="auto";route_dns_via_default=store->get("route-dns-via-default-v1","1")=="1";}
        if(!std::isfinite(zoom))zoom=.90;zoom=std::clamp(zoom,0.80,1.15);refresh_caption_capability();
    }
    void load_runtime_intent(){
        intent={};if(!store)return;
        try{auto value=Json::parse(store->get("runtime-intent-v1","{}"));if(value.is_object()){intent.dpi=value.value("dpi",false);intent.routing=value.value("routing",false);intent.restore=value.value("restore",true);}}catch(...){intent={};}
    }
    void save_runtime_intent(){
        if(!store||store->readonly())throw std::runtime_error("Настройки недоступны для записи");
        store->set("runtime-intent-v1",Json({{"dpi",intent.dpi},{"routing",intent.routing},{"restore",intent.restore}}).dump());
    }
    void start_local_dpi(bool manual){
        if(route_busy()&&route_need_dpi){dpi_apply_feedback="Сначала остановите маршрутизацию, использующую DPI.";if(manual)build();return;}
        if(manual){intent.user_dpi(true);save_runtime_intent();}
        dpi_running=dpi_selected_options();dpi_core.start(bundled_dpi(),dpi_running);dpi_phase=dpi_core.poll();record_dpi_event(dpi_status());
        if(dpi_phase==GatewayPhase::starting||dpi_phase==GatewayPhase::listening)SetTimer(hwnd,dpi_timer,350,nullptr);
        tray();if(manual)build();
    }
    void stop_local_dpi(){
        if(route_busy()&&route_need_dpi){MessageBoxW(hwnd,L"Сначала отключите маршрутизацию, которая использует локальный шлюз.",L"Контур",MB_OK);return;}
        intent.user_dpi(false);bool saved=true;try{save_runtime_intent();}catch(...){saved=false;}dpi_core.stop();dpi_phase=GatewayPhase::off;record_dpi_event(dpi_status());KillTimer(hwnd,dpi_timer);tray();build();
        if(!saved)MessageBoxW(hwnd,L"Шлюз остановлен, но сохранение выключенного состояния не удалось. Проверьте настройки перед следующим запуском.",L"Контур",MB_ICONWARNING);
    }
    void route_restore_update(std::string note){
        if(route_restore_note==note)return;route_restore_note=std::move(note);route_events.emplace_back(utc_now(),route_restore_note);if(route_events.size()>48)route_events.erase(route_events.begin());tray();
        if(IsWindowVisible(hwnd)&&(root==0||(root==1&&(state().page=="tool:keys"||state().page=="route-monitor"||state().page=="route-settings"))))build();
    }
    void cancel_route_waits(){
        route_restore_wait.cancel();route_resume_wait.cancel();route_resume_auto=false;route_sleep_was_ready=route_sleep_was_waiting=false;route_restore_config.clear();route_sleep_config.clear();KillTimer(hwnd,route_restore_wait_timer);KillTimer(hwnd,route_resume_timer);
    }
    std::string route_restore_config_identity(){
        try{if(!store)return {};std::string raw;auto append=[&](const std::string& value){raw+=std::to_string(value.size())+":"+value+";";};
            for(const char* key:{"routing-cards-dpapi-v1","gateway-profiles-dpapi-v1","custom-dns-profiles-v1","dpi-options-v2","dpi-strategy-v1"})append(store->get(key));
            append(route_fallback);append(route_default_profile);append(route_dns);append(route_dns_via_default?"1":"0");
            auto cards=routing_cards(*store);if(std::any_of(cards.begin(),cards.end(),[](const auto& c){return c.enabled&&c.mode==CardMode::smart_dns;})){auto registry=read_registry(L"dns-registry.json");for(const auto& card:cards)if(card.enabled&&card.mode==CardMode::smart_dns){auto endpoint=std::string{};for(const auto& row:registry.at("providers"))if(row.value("id","")==card.provider_id){endpoint=row.at("protocols").value(card.dns_transport,"");break;}if(endpoint.empty())return {};append(card.provider_id);append(card.dns_transport);append(endpoint);}}
            return scanner_scope_digest(raw);
        }catch(...){return {};}
    }
    void schedule_route_restore(const std::string& reason){
        if(exiting||!store||store->readonly()||!intent.start_routing(false)||route_recovery_required||route_busy())return;
        route_restore_config=route_restore_config_identity();if(route_restore_config.empty()){route_restore_update("Автовосстановление: конфигурация недоступна. Включите вручную.");return;}route_restore_generation=route_restore_wait.begin(GetTickCount64());SetTimer(hwnd,route_restore_wait_timer,1500,nullptr);route_restore_update(reason);
    }
    bool route_restore_prerequisites(){
        if(running||scan_running||source_running||scan_exit_running||source_exit_running||smart_dns_busy()||dns_running)return false;
        try{auto cards=routing_cards(*store);return std::any_of(cards.begin(),cards.end(),[](const auto& c){return c.enabled;})&&(route_fallback!="server"||!route_default_profile.empty());}catch(...){return false;}
    }
    void tick_route_restore(){
        if(!route_restore_wait.pending()){KillTimer(hwnd,route_restore_wait_timer);return;}
        if(exiting||!store||store->readonly()||!intent.start_routing(false)||route_recovery_required||route_busy()){route_restore_wait.cancel();KillTimer(hwnd,route_restore_wait_timer);route_restore_update("Автовосстановление отменено или заблокировано.");return;}
        if(route_restore_config.empty()||route_restore_config_identity()!=route_restore_config){route_restore_wait.cancel();KillTimer(hwnd,route_restore_wait_timer);route_restore_update("Конфигурация изменилась. Включите маршрутизацию вручную.");return;}
        const bool eligible=route_restore_prerequisites();auto observed=read_physical_route_network();
        switch(route_restore_wait.observe(route_restore_generation,GetTickCount64(),observed,eligible)){
        case RouteRestoreDecision::start_once:
            KillTimer(hwnd,route_restore_wait_timer);route_restore_update("Физическая сеть подтверждена дважды. Один запрос запуска; требуется UAC.");start_route(true);return;
        case RouteRestoreDecision::expired:KillTimer(hwnd,route_restore_wait_timer);route_restore_update("Ожидание сети/карточек истекло. Включите вручную.");return;
        case RouteRestoreDecision::stabilizing:route_restore_update("Автовосстановление: повторная проверка физической сети.");return;
        case RouteRestoreDecision::waiting:route_restore_update(!eligible?"Автовосстановление ожидает включённых карточек или завершения задачи.":observed.other_route?"Автовосстановление ожидает освобождения другого маршрута.":"Автовосстановление ожидает физическую сеть.");return;
        default:return;
        }
    }
    void route_power_suspend(){
        if(route_sleep_seen)return;route_sleep_seen=true;++route_epoch;route_sleep_was_ready=route_phase==RouteHostPhase::ready&&!route_stop_requested&&!route_recovery_required;route_sleep_was_waiting=route_restore_wait.pending();route_sleep_config=route_sleep_was_ready?route_active_config_identity:route_restore_config;
        route_restore_wait.cancel();KillTimer(hwnd,route_restore_wait_timer);route_resume_wait.cancel();KillTimer(hwnd,route_resume_timer);route_resume_auto=false;
    }
    void route_power_resume(){
        if(!route_sleep_seen)return;route_sleep_seen=false;++route_epoch;
        const bool had_route=std::exchange(route_sleep_was_ready,false),was_waiting=std::exchange(route_sleep_was_waiting,false);
        if(!had_route){if(was_waiting&&!route_sleep_config.empty()&&route_sleep_config==route_restore_config_identity()&&intent.start_routing(false)&&!route_recovery_required&&!route_busy()&&!route_stop_requested)schedule_route_restore("После сна: ожидание физической сети.");else route_restore_update(route_busy()?"После сна: начатая операция маршрутизации продолжается; автоматический повтор не запущен.":"После сна: маршрутизация выключена; автоматический запуск не запрошен.");return;}
        route_resume_auto=intent.start_routing(false)&&!route_stop_requested;route_resume_generation=route_resume_wait.begin(GetTickCount64(),30000);SetTimer(hwnd,route_resume_timer,1500,nullptr);route_restore_update("После сна: проверка действующего туннеля без изменения сети.");
    }
    void tick_route_resume(){
        if(!route_resume_wait.pending()){KillTimer(hwnd,route_resume_timer);return;}
        if(exiting||route_stop_requested||route_recovery_required||route_recovery_busy){route_resume_wait.cancel();route_resume_auto=false;KillTimer(hwnd,route_resume_timer);route_restore_update("После сна: восстановление требует подтверждения; автоматического запуска нет.");return;}
        const auto phase=route_host.phase();
        if(phase==RouteHostPhase::ready&&route_phase==RouteHostPhase::ready&&!route_pending){
            const auto guid=route_host.adapter_guid();auto adapter=read_route_adapter(guid);auto observed=guid.empty()?PhysicalRouteObservation{}:read_physical_route_network(guid);
            const bool eligible=adapter&&adapter->link_up&&route_resume_same_physical(route_active_physical_identity,observed);const auto decision=route_resume_wait.observe(route_resume_generation,GetTickCount64(),observed,eligible);
            if(decision==RouteRestoreDecision::start_once){KillTimer(hwnd,route_resume_timer);route_resume_auto=false;route_restore_update("После сна: существующий туннель и текущая сеть подтверждены; повторный запуск не нужен.");}
            else if(decision==RouteRestoreDecision::expired){KillTimer(hwnd,route_resume_timer);route_resume_auto=false;route_restore_update("После сна: текущее состояние не подтверждено. Проверьте журнал; автоматического запуска нет.");}
            return;
        }
        if(!route_busy()&&!route_attempted&&(phase==RouteHostPhase::off||phase==RouteHostPhase::error)){
            route_resume_wait.cancel();KillTimer(hwnd,route_resume_timer);const auto allow=std::exchange(route_resume_auto,false);
            if(allow&&route_host.rollback_confirmed()&&!route_recovery_required&&intent.start_routing(false)&&!route_sleep_config.empty()&&route_sleep_config==route_restore_config_identity())schedule_route_restore("После сна: прежний туннель остановлен, ожидается исходная сеть.");
            else route_restore_update("После сна: туннель не активен. Повторный запуск только вручную.");return;
        }
        if(route_resume_wait.observe(route_resume_generation,GetTickCount64(),{},false)==RouteRestoreDecision::expired){KillTimer(hwnd,route_resume_timer);route_resume_auto=false;route_restore_update("После сна: ожидание host завершено; автоматического запуска нет.");}
    }
    void restore_runtime(){
        KillTimer(hwnd,restore_timer);if(exiting||!store||store->readonly())return;
        if(intent.start_dpi()&&dpi_phase==GatewayPhase::off)try{start_local_dpi(false);}catch(...){dpi_phase=GatewayPhase::error;}
        if(route_recovery_required){if(store&&!store->get("system-route-recovery-v1").empty())begin_route_recovery(false);}else if(intent.start_routing(false)&&!route_busy())schedule_route_restore("Автовосстановление: ожидание физической сети.");
    }
    std::wstring current_startup_command() const{
        std::wstring path(32768,L'\0');auto n=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));if(!n||n>=path.size())throw std::runtime_error("Не определён путь приложения");path.resize(n);
        return startup_command(path,std::filesystem::absolute(directory).wstring());
    }
    std::wstring registered_startup() const{
        DWORD bytes=0;const wchar_t* key=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";const wchar_t* value=L"ContourScopePro";
        auto rc=RegGetValueW(HKEY_CURRENT_USER,key,value,RRF_RT_REG_SZ,nullptr,nullptr,&bytes);
        if(rc==ERROR_FILE_NOT_FOUND||rc==ERROR_PATH_NOT_FOUND)return {};if(rc!=ERROR_SUCCESS||bytes>32768||bytes<sizeof(wchar_t))throw std::runtime_error("Не удалось прочитать автозапуск");
        std::wstring result(bytes/sizeof(wchar_t),L'\0');if(RegGetValueW(HKEY_CURRENT_USER,key,value,RRF_RT_REG_SZ,nullptr,result.data(),&bytes)!=ERROR_SUCCESS)throw std::runtime_error("Не удалось прочитать автозапуск");
        while(!result.empty()&&result.back()==L'\0')result.pop_back();return result;
    }
    void toggle_windows_startup(){
        if(!store||store->readonly())throw std::runtime_error("Настройки недоступны");
        auto command=current_startup_command(),existing=registered_startup();bool remove=existing==command;
        if(!remove&&!existing.empty()&&MessageBoxW(hwnd,L"В автозапуске указана другая копия Контура. Заменить её этой копией?",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        HKEY key=nullptr;auto rc=RegCreateKeyExW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr);
        if(rc!=ERROR_SUCCESS)throw std::runtime_error("Не удалось записать автозапуск Windows");
        rc=remove?RegDeleteValueW(key,L"ContourScopePro"):RegSetValueExW(key,L"ContourScopePro",0,REG_SZ,reinterpret_cast<const BYTE*>(command.c_str()),static_cast<DWORD>((command.size()+1)*sizeof(wchar_t)));RegCloseKey(key);
        if(rc!=ERROR_SUCCESS||registered_startup()!=(remove?L"":command))throw std::runtime_error("Автозапуск Windows не подтверждён");
    }
    void open_store() {
        invalidate_scanner_history(false);invalidate_scanner_history(true);
        store.reset();storage_error.clear();
        try{store=std::make_unique<Store>(directory);}
        catch(const std::exception& e) {
            storage_error=e.what();
            try{store=std::make_unique<Store>(directory,true);}catch(...){}
        }
    }
    ~App(){if(router_prepare_worker.joinable()){router_prepare_worker.request_stop();router_prepare_worker.join();}if(network_scope_worker.joinable()){network_scope_worker.request_stop();network_scope_worker.join();}for(auto* cache:{&scan_history_cache,&source_history_cache})if(cache->worker.joinable()){cache->worker.request_stop();cache->worker.join();}if(component_worker.joinable()){component_worker.request_stop();component_worker.join();}if(route_check_worker.joinable()){route_check_worker.request_stop();route_check_worker.join();}if(route_recovery_worker.joinable()){route_recovery_worker.request_stop();route_recovery_worker.join();}smart_dns_core.request_stop();mask_leave();qr_leave();if(qr_worker.joinable())qr_worker.join();clear_qr_result(qr_pending_result);if(gateway_health_worker.joinable()){gateway_health_worker.request_stop();gateway_health_worker.join();}if(watch_worker.joinable()){watch_worker.request_stop();watch_worker.join();}if(tv_worker.joinable()){tv_worker.request_stop();tv_worker.join();}if(browser)browser->close();route_monitor.select({});route_host.wait_stop();if(dpi_worker.joinable()){dpi_worker.request_stop();dpi_worker.join();}if(dns_worker.joinable()){dns_worker.request_stop();dns_worker.join();}smart_dns_core.stop();tor_core.stop();i2p_core.stop();dpi_core.stop();if(source_worker.joinable()){source_worker.request_stop();source_worker.join();}if(scan_worker.joinable()){scan_worker.request_stop();scan_worker.join();}if(subscription_worker.joinable()){subscription_worker.request_stop();subscription_worker.join();}if(connection_worker.joinable()){connection_worker.request_stop();connection_worker.join();}if(worker.joinable()){worker.request_stop();worker.join();}clear_mask_hits(mask_pending);if(input_font)DeleteObject(input_font);}
    RootState& state(){return roots[static_cast<std::size_t>(root)];}
    std::map<int,std::string>& values(){return state().inputs[state().page];}
    bool& ownership_confirmed(){return state().consents[state().page];}
    float factor()const{return static_cast<float>(window_dpi_compatible(hwnd))/96.0f*static_cast<float>(zoom);}
    int px(float dip)const{return static_cast<int>(dip*factor()+0.5f);}
    // The standard nonclient frame is the sole title bar. No owner caption or undocumented fallback.
    void refresh_caption_capability(){}
    bool custom_caption_enabled()const{return false;}
    float caption_logical()const{return 0.f;}
    int caption_pixels()const{return 0;}
    void colors() {
        palette={};bool light=theme=="light";
        if(theme=="system"){DWORD value=0,size=sizeof(value);if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&value,&size)==ERROR_SUCCESS)light=value!=0;}
        if(light)palette={0xf7f8fa,0xffffff,0xc9ced4,0x272e35,0x58636d,0x007d85,0xffffff,0xdbe9ef,0xe9ebee,0xeef0f3};
        HIGHCONTRASTW contrast{sizeof(contrast),0,nullptr};
        if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0)&&(contrast.dwFlags&HCF_HIGHCONTRASTON)) {
            auto rgb=[](COLORREF c){return (static_cast<unsigned>(GetRValue(c))<<16)|(static_cast<unsigned>(GetGValue(c))<<8)|GetBValue(c);};
            palette.bg=palette.panel=rgb(GetSysColor(COLOR_WINDOW));palette.text=palette.muted=rgb(GetSysColor(COLOR_WINDOWTEXT));
            palette.selected=palette.sidebar=palette.footer=palette.bg;palette.accent=palette.border=rgb(GetSysColor(COLOR_WINDOWTEXT));palette.accentText=palette.bg;palette.high_contrast=true;
        }
        background.palette=palette;background.draw_text=false;background.zoom=static_cast<float>(zoom);
        release(background.brush);release(background.target);viewport_background.palette=palette;viewport_background.draw_text=false;viewport_background.zoom=static_cast<float>(zoom);release(viewport_background.brush);release(viewport_background.target);if(viewport)InvalidateRect(viewport,nullptr,FALSE);
        // Keep the operating system's standard caption and accent, including old Windows/high contrast.
        // No custom nonclient painting or undocumented DWM attribute is required.


    }
    void capture() {
        if(rebuilding||!viewport)return;
        auto& rendered=roots[static_cast<std::size_t>(rendered_root)];
        for(int id:{target_id,code_id,marker_id,extra_id,25120,25121,25122,25123,25124,25125,25126,25127,25128,25132})if(auto edit=GetDlgItem(viewport,id)) {
            if(((rendered_page=="gateway"||rendered_page=="route-server-add")&&id==target_id)||rendered_page=="gateway-import"||rendered_page=="stream-check"||(rendered_page=="media-mask"&&id==target_id)||((rendered_page=="tool:channels"||rendered_page=="media")&&id==target_id))continue;
            int n=GetWindowTextLengthW(edit);std::wstring value(static_cast<std::size_t>(n)+1,0);GetWindowTextW(edit,value.data(),n+1);value.resize(n);
            rendered.inputs[rendered_page][id]=utf8(value);
        }
        if(auto report=GetDlgItem(viewport,400))rendered.report_line=static_cast<int>(SendMessageW(report,EM_GETFIRSTVISIBLELINE,0,0));
        if(auto c=GetDlgItem(viewport,consent_id))rendered.consents[rendered_page]=SendMessageW(c,BM_GETCHECK,0,0)==BST_CHECKED;
    }
    std::string value(int id){capture();return values()[id];}
    HWND widget(const wchar_t* type,const std::string& text,int id,float x,float y,float w,float h,DWORD style=0,HWND parent=nullptr) {
        if(!parent)parent=viewport;
        const bool stable=(parent==viewport&&(id>=25694&&id<=25710||id==5382||id==25720||id==25730||id==25740||id==25750))||(parent==hwnd&&(id==100||id==101||id==102||id==103||(id>=181&&id<=187)||id==190||(id>=25680&&id<=25691)||id==227));
        if(stable){auto found=persistent_shell.find(id);if(found!=persistent_shell.end()&&IsWindow(found->second)){auto ctl=found->second;DWORD_PTR old=0;if(GetWindowSubclass(ctl,skin_proc,1,&old)){RemoveWindowSubclass(ctl,skin_proc,1);delete reinterpret_cast<Skin*>(old);}SetWindowTextW(ctl,wide(text).c_str());if(parent==hwnd)persistent_shell_geometry.push_back({ctl,{px(x),px(y),px(w),px(h)}});else SetWindowPos(ctl,nullptr,px(x),px(y-state().scroll),px(w),px(h),SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);widgets.push_back(ctl);return ctl;}}
        auto window=CreateWindowExW(0,type,wide(text).c_str(),WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS|style,px(x),px(y-(parent==viewport?state().scroll:0)+(parent==hwnd&&!creating_caption?caption_logical():0.f)),px(w),px(h),parent,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
        if(!window)throw std::runtime_error("Cannot create Windows control");
        if(stable)persistent_shell[id]=window;widgets.push_back(window);return window;
    }
    void flush_persistent_shell_geometry(){
        if(persistent_shell_geometry.empty())return;
        constexpr UINT flags=SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW;
        auto transaction=BeginDeferWindowPos(static_cast<int>(persistent_shell_geometry.size()));bool done=false;
        if(transaction){for(const auto& [ctl,r]:persistent_shell_geometry){transaction=DeferWindowPos(transaction,ctl,nullptr,r.left,r.top,r.right,r.bottom,flags);if(!transaction)break;}if(transaction)done=EndDeferWindowPos(transaction)!=FALSE;}
        if(!done)for(const auto& [ctl,r]:persistent_shell_geometry)SetWindowPos(ctl,nullptr,r.left,r.top,r.right,r.bottom,flags);
        persistent_shell_geometry.clear();
    }
    void skin(HWND control,float font,bool bold,bool button,bool card,unsigned bg,unsigned text) {
        auto* s=new Skin;s->palette=palette;s->palette.bg=bg;s->palette.text=text;s->font=font;s->bold=bold;s->button=button;s->card=card;s->zoom=static_cast<float>(zoom);
        SetWindowSubclass(control,skin_proc,1,reinterpret_cast<DWORD_PTR>(s));
    }
    bool reference_density()const{RECT r{};return viewport&&GetClientRect(viewport,&r)&&r.right/factor()>=1100.f&&r.bottom/factor()>=570.f;}
    static float row_center(float y,float height,float item){return y+(height-item)*.5f;}
    static float row_stack(float y,float height,float first,float second,float gap){return row_center(y,height,first+gap+second);}
    HWND label(const std::string& text,float x,float y,float w,float h,float size=15,bool bold=false,bool panel=false,unsigned tint=0) {
        if(reference_density()&&w>=55&&h>=20)size=std::min(size*1.22f,std::max(size,h*.78f));
        auto c=widget(L"STATIC",text,next_id++,x,y,w,h);
        skin(c,size,bold,false,false,panel?palette.panel:palette.bg,tint?tint:palette.text);
        // Short one/two-line labels are cell values, not paragraphs. Longer explanatory blocks retain top alignment.
        if(h<=34.f&&text.find('\n')==std::string::npos){DWORD_PTR d=0;if(GetWindowSubclass(c,skin_proc,1,&d))reinterpret_cast<Skin*>(d)->row_text_center=true;}return c;
    }
    void panel(float x,float y,float w,float h,bool hero=false) {
        auto c=widget(L"STATIC","",next_id++,x,y,w,h);skin(c,15,false,false,true,palette.bg,palette.text);
        DWORD_PTR data=0;if(hero&&GetWindowSubclass(c,skin_proc,1,&data))reinterpret_cast<Skin*>(data)->hero=true;
        backdrops.push_back(c);
    }
    HWND button(const std::string& text,float x,float y,float w,float h,std::function<void()> action,bool primary=false,HWND parent=nullptr,int fixed_id=0) {
        int id=fixed_id?fixed_id:next_id++;auto c=widget(L"BUTTON",text,id,x,y,w,h,WS_TABSTOP|BS_PUSHBUTTON,parent);
        auto pal=palette;
        auto* s=new Skin;s->palette=pal;s->font=(!parent&&reference_density()&&w>=70&&h>=26)?17.f:15.f;s->bold=primary;s->button=true;s->active_tab=primary;s->zoom=static_cast<float>(zoom);
        SetWindowSubclass(c,skin_proc,1,reinterpret_cast<DWORD_PTR>(s));actions[id]=std::move(action);return c;
    }
    HWND dense_button(const std::string& name,const std::string& visual,float x,float y,float w,float h,std::function<void()> action,bool primary=false,int id=0,float font=13){
        auto ctl=button(name,x,y,w,h,std::move(action),primary,nullptr,id);
        DWORD_PTR data=0;if(GetWindowSubclass(ctl,skin_proc,1,&data)){auto* style=reinterpret_cast<Skin*>(data);style->font=reference_density()&&w>=70&&h>=26?std::min(font*1.25f,std::max(font,h*.67f)):font;style->visual_text=wide(visual);}
        return ctl;
    }
    void full_tooltip(HWND ctl,const std::string& full){
        if(!ctl||full.empty())return;
        if(!full_text_tooltips){full_text_tooltips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,hwnd,nullptr,instance,nullptr);if(full_text_tooltips)SendMessageW(full_text_tooltips,TTM_SETMAXTIPWIDTH,0,480);}
        if(!full_text_tooltips)return;auto [it,inserted]=tooltip_texts.emplace(ctl,wide(full));if(!inserted)return;
        TOOLINFOW info{};info.cbSize=sizeof(info);info.uFlags=TTF_IDISHWND|TTF_SUBCLASS;info.hwnd=GetParent(ctl);info.uId=reinterpret_cast<UINT_PTR>(ctl);info.lpszText=it->second.data();SendMessageW(full_text_tooltips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&info));
    }
    void update_full_tooltip(HWND control,const std::string& value){
        if(!control)return;if(full_text_tooltips&&tooltip_texts.contains(control)){TOOLINFOW info{};info.cbSize=sizeof(info);info.uFlags=TTF_IDISHWND;info.hwnd=GetParent(control);info.uId=reinterpret_cast<UINT_PTR>(control);SendMessageW(full_text_tooltips,TTM_DELTOOLW,0,reinterpret_cast<LPARAM>(&info));tooltip_texts.erase(control);}full_tooltip(control,value);
    }
    void fit_text(HWND ctl,const std::string& full){DWORD_PTR d=0;if(GetWindowSubclass(ctl,skin_proc,1,&d))reinterpret_cast<Skin*>(d)->ellipsize=true;full_tooltip(ctl,full);}
    void reference_selection_panel(float x,float y,float w,float h,bool selected){
        if(!selected){panel(x,y,w,h);return;}
        auto ctl=widget(L"STATIC","",next_id++,x,y,w,h);skin(ctl,13,false,false,true,palette.bg,palette.text);backdrops.push_back(ctl);DWORD_PTR d=0;if(GetWindowSubclass(ctl,skin_proc,1,&d)){auto* st=reinterpret_cast<Skin*>(d);st->active_tab=true;}
    }
    HWND domain_chip(const std::string& text,float x,float y,float w,float h){
        auto ctl=label(text,x,y,w,h,12,false,true);DWORD_PTR data=0;if(GetWindowSubclass(ctl,skin_proc,1,&data)){auto* st=reinterpret_cast<Skin*>(data);st->card=true;st->pill=true;st->font=reference_density()?15.f:12.f;if(palette.bg<0x808080){st->palette.panel=0x203039;st->palette.border=0x3b535e;}}
        fit_text(ctl,text);return ctl;
    }
    void icon_visual(HWND ctl,int icon,bool icon_only=false){DWORD_PTR d=0;if(GetWindowSubclass(ctl,skin_proc,1,&d)){auto* st=reinterpret_cast<Skin*>(d);st->navigation=true;st->nav_icon=icon;if(reference_density()){if(st->button)st->strong_outline=true;if(!icon_only){st->nav_scale=1.3f;st->nav_center=19.f;st->nav_text_x=36.f;}else{st->nav_scale=1.2f;st->nav_center=15.f;}}if(icon_only)st->visual_text=L" ";}}
    void tab_visual(HWND ctl,const std::string& title,int icon,float width,float font){
        DWORD_PTR data=0;if(!GetWindowSubclass(ctl,skin_proc,1,&data))return;auto* st=reinterpret_cast<Skin*>(data);
        st->strong_outline=true;st->font=font;st->ellipsize=true;const auto chars=wide(title).size();
        // Compact tabs retain the whole readable label; include meaningful native glyph only with measured room.
        if(icon>=0&&width>=125.f&&width>=36.f+static_cast<float>(chars)*font*.68f){st->navigation=true;st->nav_icon=icon;st->nav_center=17.f;st->nav_text_x=34.f;st->nav_scale=font>=15.f?1.25f:1.f;}
        full_tooltip(ctl,title);
    }
    float readable_font(const std::string& value,float width,float desired,float floor=11.f)const{
        const auto chars=std::max<std::size_t>(1,wide(value).size());const float scale=reference_density()?1.22f:1.f;
        return std::clamp((width-4.f)/(static_cast<float>(chars)*.64f*scale),floor,desired);
    }
    HWND provider_glyph(const std::string& id,const std::string& name,float x,float y,float size){
        auto ctl=label("",x,y,size,size,12,false,true);DWORD_PTR d=0;
        if(GetWindowSubclass(ctl,skin_proc,1,&d)){auto* st=reinterpret_cast<Skin*>(d);st->provider_mark=static_cast<int>(dns_provider_mark(id));st->draw_text=false;}
        SetPropW(ctl,L"Contour.DnsProviderMark",reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(dns_provider_mark(id))+1));
        full_tooltip(ctl,name+" · условная пиктограмма сервиса");return ctl;
    }
    void provider_inline_visual(HWND ctl,const std::string& id){
        DWORD_PTR d=0;if(GetWindowSubclass(ctl,skin_proc,1,&d)){auto* st=reinterpret_cast<Skin*>(d);st->provider_mark=static_cast<int>(dns_provider_mark(id));st->provider_inline=true;st->navigation=true;st->nav_icon=-1;st->nav_center=22.f;st->nav_text_x=42.f;}
    }
    HWND service_glyph(const std::string& name,float x,float y,float size){
        int icon=name=="ChatGPT"?0:name=="Claude"?1:name=="YouTube"?2:name=="RuTube"?3:name=="Telegram"?4:5;
        auto ctl=widget(L"STATIC","",next_id++,x,y,size,size);skin(ctl,13,false,false,false,palette.panel,palette.accent);DWORD_PTR data=0;if(GetWindowSubclass(ctl,skin_proc,1,&data))reinterpret_cast<Skin*>(data)->service_mark=icon;return ctl;
    }
    void switch_visual(HWND ctl,const std::string& caption,bool state_on){
        DWORD_PTR data=0;if(GetWindowSubclass(ctl,skin_proc,1,&data)){auto* st=reinterpret_cast<Skin*>(data);st->toggle_switch=true;st->visual_text=wide(caption);st->active_tab=state_on;st->font=reference_density()?18.f:13.f;st->large_switch=reference_density();st->palette.bg=palette.panel;st->flat=true;}
    }
    HWND section_heading(const std::string& name,float x,float y,float w,int id=0){
        auto ctl=label(name,x,y,w,24,16,true,true);if(id)SetWindowLongPtrW(ctl,GWLP_ID,id);
        if(w>=150){int icon=7;if(name.find("DNS")!=std::string::npos)icon=3;else if(name.find("Стратег")!=std::string::npos||name.find("шлюз")!=std::string::npos||name.find("SOCKS")!=std::string::npos)icon=4;else if(name.find("Журнал")!=std::string::npos||name.find("Задач")!=std::string::npos)icon=9;else if(name.find("Маршрут")!=std::string::npos||name.find("Соединение")!=std::string::npos)icon=2;else if(name.find("трафик")!=std::string::npos||name.find("Задержка")!=std::string::npos)icon=5;else if(name.find("Проект")!=std::string::npos||name.find("Разделы")!=std::string::npos)icon=10;else if(name.find("сервер")!=std::string::npos)icon=1;else if(name.find("устройств")!=std::string::npos||name.find("Устройств")!=std::string::npos)icon=6;else if(name.find("действия")!=std::string::npos)icon=8;
            DWORD_PTR data=0;if(GetWindowSubclass(ctl,skin_proc,1,&data)){auto* st=reinterpret_cast<Skin*>(data);st->navigation=true;st->nav_icon=icon;st->active_tab=true;st->font=reference_density()?19.f:15.f;if(reference_density()){st->nav_scale=1.3f;st->nav_center=19.f;st->nav_text_x=36.f;}}}
        return ctl;
    }
    void line(float x,float y,float w,float h,unsigned rgb) {
        if(w<1||h<1)return;
        auto c=widget(L"STATIC","",next_id++,x,y,w,h);
        auto* skin=new Skin;skin->palette=palette;skin->palette.bg=rgb;skin->draw_text=false;
        skin->zoom=static_cast<float>(zoom);
        SetWindowSubclass(c,skin_proc,1,reinterpret_cast<DWORD_PTR>(skin));
    }
    HWND tile(const std::string& title,const std::string& detail,float x,float y,float w,float h,std::function<void()> action,bool active=false,int fixed_id=0,int icon=-1) {
        const int id=fixed_id?fixed_id:next_id++;
        auto ctl=widget(L"BUTTON",title,id,x,y,w,h,WS_TABSTOP|BS_PUSHBUTTON);
        auto* skin=new Skin;skin->palette=palette;skin->font=15;skin->bold=true;
        skin->button=skin->tile=true;skin->active_tab=active;skin->subtitle=wide(detail);if(icon>=0){skin->navigation=true;skin->nav_icon=icon;skin->font=reference_density()?16.f:12.f;skin->detail_font=reference_density()?15.f:13.f;if(reference_density()){skin->nav_scale=1.6f;skin->nav_center=21.f;skin->nav_text_x=43.f;skin->strong_outline=true;skin->accent_icon=true;}}skin->zoom=static_cast<float>(zoom);
        SetWindowSubclass(ctl,skin_proc,1,reinterpret_cast<DWORD_PTR>(skin));actions[id]=std::move(action);return ctl;
    }
    void chips(std::initializer_list<const char*> names,float width,float y,bool backup_action=false) {
        const bool right=backup_action&&width>=730;
        const float span=right?width-174:width;
        const float cw=std::min(dashboard::cell(span,static_cast<int>(names.size()),8),146.0f);
        float x=0;
        for(const auto name:names) {
            std::string value=name;
            button(value,x,y,cw,34,[this,value]{capture();state().filter=value;state().scroll=0;build();},state().filter==value);
            x+=cw+8;
        }
        if(right)button("Резервная копия",width-158,y,158,34,[&]{backup();});
    }
    HWND edit(int id,const std::string& hint,float x,float y,float w,float h,bool multi=false,const std::string& preset={}) {
        if(!values().contains(id))values()[id]=preset;
        auto c=widget(L"EDIT",values()[id],id,x,y,w,h,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|(multi?ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL:0));
        SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(c,EM_SETLIMITTEXT,multi?65536:4096,0);
        SendMessageW(c,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(wide(hint).c_str()));if(id==target_id)input=c;return c;
    }
    void report_box(const std::string& text,float x,float y,float w,float h) {
        auto c=widget(L"EDIT",text,400,x,y,w,h,WS_TABSTOP|WS_BORDER|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY|WS_VSCROLL);
        SetWindowSubclass(c,edit_scroll_proc,19,reinterpret_cast<DWORD_PTR>(this));SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(c,EM_LINESCROLL,0,state().report_line);
    }
    void push(std::string page) {capture();if(page=="probe"){auto target=values()[target_id];if(target.starts_with("http://")||target.starts_with("https://"))state().inputs[page][target_id]=target;}state().back.push_back(state().page);state().page=std::move(page);state().scroll=0;build();}
    void back(){capture();if(!state().back.empty()){state().page=state().back.back();state().back.pop_back();}else state().page.clear();state().scroll=0;build();}
    void navigate(int tab){capture();root=tab;build();}
    void open_section(const std::string& tool){capture();if(tool=="smartdns"){dns_section=1;dns_catalog_page=0;}if(tool=="dpi")dpi_section=0;root=1;state().back.clear();state().page=tool_page(tool);state().scroll=0;build();}
    bool scanner_context=false;
    bool scanner_workspace_page(const std::string& page)const{return page=="profile-scan"||page=="route-servers"||page=="routing-sources"||(page=="route-monitor"&&scanner_context);}
    bool routing_workspace_page(const std::string& page)const{
        return page=="tool:keys"||page=="profile-scan"||page=="route-servers"||page=="routing-sources"||page=="route-monitor"||page=="route-settings"||page=="gateway"||page=="route-traffic"||page=="route-app-sockets";
    }
    void switch_routing_workspace(std::string page){
        capture();const bool previous_scanner=root==1&&scanner_workspace_page(state().page);scanner_context=page=="profile-scan"||page=="route-servers"||page=="routing-sources"||(page=="route-monitor"&&previous_scanner);root=1;state().page=std::move(page);state().scroll=0;build();
    }
    bool diagnostic_report_context(){if(root!=1||state().page!="report")return false;const auto r=selected_report();return r&&r->title=="Диагностика блокировок";}
    bool router_report_context(){if(root!=1||state().page!="report")return false;const auto r=selected_report();return r&&(r->title=="Роутер · RouterOS"||r->title=="Роутер · OpenWrt");}
    std::string section_title() {
        if(diagnostic_report_context())return "Диагностика сети";if(router_report_context())return "Роутеры";
        if(root==1&&state().page=="settings")return "Настройки";
        if(root==1&&scanner_workspace_page(state().page))return "Сканер серверов";
        if(root==1&&(state().page=="tool:smartdns"||state().page=="dns-custom"||state().page=="dns-catalog-assign"))return "Smart DNS";
        if(root==1&&state().page=="tool:dpi")return "Локальный шлюз · ByeDPI";
        if(root==1&&state().page=="tool:blocking")return "Диагностика сети";
        if(root==1&&state().page=="tool:devices")return "Моя сеть";
        if(root==1&&(state().page=="tool:anon"||state().page=="browser"||state().page=="browser-bookmarks"))return "Браузер и приватные сети";
        if(root==1&&(routing_workspace_page(state().page)||state().page.starts_with("card-")))return "Маршрутизация";
        if(root==1&&state().page.starts_with("tool:")){const auto id=state().page.substr(5);for(const auto& t:tools())if(t.id==id)return t.title;}
        return std::array<std::string,4>{"Обзор сети","Инструменты","Задачи","Данные и проекты"}[root];
    }
    std::string section_description(){
        if(diagnostic_report_context())return "Результат диагностики · DNS, TCP, TLS и HTTP";if(router_report_context())return "Локальный снимок · только чтение HTTPS";
        if(root==0)return "Соединение, измеренные счётчики и правила сервисов";
        if(root==2)return "Текущие задачи, результаты и история проверок";
        if(root==3)return "Локальное хранилище, проекты и отчёты";
        const auto page=state().page;
        if(page=="settings")return "Интерфейс, запуск, сеть и компоненты";
        if(page=="profile-scan")return "Проверка сохранённых профилей и источников";
        if(page=="routing-sources")return "Каталог источников · загрузка и проверка выбранных кандидатов";
        if(page=="route-servers")return "Сохранённые профили серверов и результаты проверок";
        if(page=="route-monitor"&&scanner_context)return "Мониторинг текущих маршрутов и подключений";
        if(page=="route-app-sockets")return "Пассивные подключения выбранных EXE · без привязки к туннелю";
        if(routing_workspace_page(page)||page.starts_with("card-"))return "Приложения и домены · Smart DNS, DPI, серверы и прямой выход";
        if(page=="tool:smartdns")return "Подбор DNS и назначение провайдеров отдельным сервисам";
        if(page=="dns-custom")return "Свои защищённые DNS-профили · создание, проверка и назначение";
        if(page=="dns-catalog-assign")return "Назначение выбранного DNS отдельной карточке маршрутизации";
        if(page=="tool:dpi")return "Локальный SOCKS5, стратегии и подтверждённые проверки";
        if(page=="tool:blocking")return "Проверка DNS, TCP, TLS и HTTP на текущем маршруте";
        if(page=="tool:devices")return "Адаптеры, устройства и сервисы локальной сети";
        if(page=="browser-bookmarks")return "Закладки обычных веб-страниц · сохранены только вручную";
        if(page=="tool:anon"||page=="browser")return "Встроенный веб-браузер и собственные локальные шлюзы";
        return "Сетевые инструменты и диагностика";
    }
    Report snapshot(){std::lock_guard lock(live_mutex);return live;}
    void persist(Report& r) {
        if(store&&!store->readonly())try{store->save(r);}catch(const std::exception& e){storage_error=e.what();}
        if(!r.id)r.id=history.empty()?1:history.front().id+1;
        auto p=std::find_if(history.begin(),history.end(),[&](const auto& h){return h.id==r.id;});
        if(p==history.end())history.insert(history.begin(),r);else *p=r;
    }
        void checkpoint_batch() {
        BatchOutcome copy;
        {std::lock_guard lock(live_mutex);if(!live_batch)return;copy=*live_batch;}
        if(!store||store->readonly())return;
        try {store->save_batch(copy.aggregate,copy.children);history=store->reports();}
        catch(const std::exception& e){storage_error=e.what();}
    }
    void start_batch() {
        capture();if(running)throw std::runtime_error("Stop the current task first");
        if(!ownership_confirmed())throw std::runtime_error("Confirm ownership of all loopback targets");
        if(!store||store->readonly())throw std::runtime_error("Batch history requires a writable data directory");
        auto plan=BatchPlan::parse_loopback(values()[target_id],SiteRule::parse(values()[code_id],values()[marker_id]));
        if(worker.joinable())worker.join();
        Report initial;initial.title="Пакетная проверка";initial.target="batch://loopback";initial.started=utc_now();initial.state=TaskState::running;initial.units_total=plan.targets.size();
        store->save(initial);history.insert(history.begin(),initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch=BatchOutcome{initial,{}};}
        ++report_generation;running=true;done=false;const auto id=initial.id;
        worker=std::jthread([this,plan,id](std::stop_token stop) {
            auto update=[this,id](const BatchOutcome& progress) {
                auto copy=progress;copy.aggregate.id=id;for(auto& child:copy.children)child.parent_id=id;
                {std::lock_guard lock(live_mutex);live=copy.aggregate;live_batch=std::move(copy);}
                PostMessageW(hwnd,progress_message,0,0);
            };
            auto probe=[](const Url& target,const SiteRule& rule,std::stop_token token,int remaining) {
                ProbeOptions options;options.target=target;options.rule=rule;options.timeout_ms=std::clamp(remaining,100,3000);options.total_timeout_ms=std::min(remaining,20000);
                return diagnose(options,token);
            };
            auto result=run_batch(plan,probe,stop,update);result.aggregate.id=id;for(auto& child:result.children)child.parent_id=id;
            {std::lock_guard lock(live_mutex);live=result.aggregate;live_batch=std::move(result);}
            done=true;PostMessageW(hwnd,done_message,0,0);
        });
        root=2;state().selected=id;state().page.clear();state().filter="Все";state().scroll=0;build();tray();
    }
    float batch_form(float w) {
        label("Локальная пакетная проверка",0,8,w,36,22,true);
        label("До 32 HTTP(S) URL, по одному в строке. Только числовые 127.0.0.0/8 и [::1]. Один запрос одновременно, общий бюджет 90 с. Дубликаты объединяются до запуска.",0,52,w,78,15,false,false,palette.muted);
        edit(target_id,"http://127.0.0.1:8080/health",0,140,w,150,true);
        label("Код 2xx и буквальная метка — общие для пакета, необязательно",0,306,w,42);
        edit(code_id,"200",0,354,140,40);edit(marker_id,"Метка тела",156,354,w-156,40);
        auto consent=widget(L"BUTTON","Все цели принадлежат моему локальному стенду",consent_id,0,410,w,42,BS_AUTOCHECKBOX|WS_TABSTOP|BS_NOTIFY);
        SendMessageW(consent,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(consent,BM_SETCHECK,ownership_confirmed()?BST_CHECKED:BST_UNCHECKED,0);
        button("Начать пакет",0,468,240,44,[&]{start_batch();},true,nullptr,111);
        return 536;
    }
    void apply_import() {
        if(!import_plan)throw std::runtime_error("Prepare the import preview first");
        if(!store||store->readonly())throw std::runtime_error("Choose a writable data directory");
        auto question=L"Добавить проекты: "+std::to_wstring(import_plan->projects.size())+L"; исторические HTTP-записи: "+std::to_wstring(import_plan->reports.size())+L"? Существующие данные сохраняются. Профили и сеть не запускаются.";
        if(MessageBoxW(hwnd,question.c_str(),L"Состав импорта Android v14",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        auto result=store->import_android(*import_plan);import_plan.reset();history=store->reports();
        preview_text="Импорт завершён транзакцией.\r\nПроектов добавлено: "+std::to_string(result.projects_added)+"\r\nИсторических записей добавлено: "+std::to_string(result.reports_added)+"\r\nПовторов пропущено: "+std::to_string(result.duplicates)+"\r\nПрофили, ключи, маршруты, настройки, заметки и тела страниц не переносились.";
        build();
    }
    void delete_selected_report() {
        auto report=selected_report();if(!report||!store)return;
        if(MessageBoxW(hwnd,L"Удалить выбранный отчёт и его пакетные подотчёты? Активные задачи защищены.",L"Выборочная очистка",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        if(!store->clear_report(report->id))throw std::runtime_error("The report or its parent is active, or the report is already absent");
        history=store->reports();back();
    }

    void start(bool local,bool blocking=false) {
        capture();
        if(running){MessageBoxW(hwnd,L"Дождитесь текущей задачи или остановите её.",L"Контур",MB_OK);return;}
        if(blocking&&route_busy()&&route_phase!=RouteHostPhase::ready){MessageBoxW(hwnd,L"Дождитесь завершения переключения маршрута.",L"Контур",MB_OK);return;}
        ProbeOptions options;options.blocking=blocking;options.trace_network=blocking&&blocking_trace_enabled;
        {std::lock_guard lock(connection_mutex);options.route_context=(route_phase==RouteHostPhase::ready?"Системный маршрут Контур включён":"Текущий маршрут Windows; HTTP-прокси отключён")+std::string(" · ")+connection+" · на момент начала";}
        if(blocking){options.total_timeout_ms=45000;options.body_limit=64*1024;}
        if(!local) {
            if(!ownership_confirmed()){MessageBoxW(hwnd,blocking?L"Подтвердите, что проверяете общедоступный или разрешённый ресурс.":L"Подтвердите, что цель принадлежит вам или разрешена владельцем.",L"Подтверждение цели",MB_ICONINFORMATION);return;}
            const auto target=parse_quick_target(values()[target_id]);
            if(target.kind!=QuickKind::http)throw std::invalid_argument("Для проверки сайта укажите URL. Для IP можно написать http:// или https://.");
            options.target=Url::parse(target.value);options.rule=blocking?SiteRule{}:SiteRule::parse(values()[code_id],values()[marker_id]);
            const auto& host=options.target.host;if(host=="onion"||host=="i2p"||host.ends_with(".onion")||host.ends_with(".i2p"))throw std::invalid_argument("Приватные домены проверяются только во встроенном Tor / I2P, без обычного DNS");
        }
        if(worker.joinable())worker.join();
        Report initial;initial.title=local?"Локальная диагностика":blocking?"Диагностика блокировок":"Проверка сайта";initial.target=local?"local://adapters":redact_url(options.target.string());initial.route=options.route_context;
        initial.started=utc_now();initial.state=TaskState::running;persist(initial);if(blocking){blocking_report_id=initial.id;blocking_active_report_id=initial.id;}
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}
        ++report_generation;running=true;done=false;const auto id=initial.id;const bool reference_dns=blocking&&blocking_reference_enabled;
        worker=std::jthread([this,local,options,id,reference_dns](std::stop_token stop) {
            auto update=[this](const Fact& f){{std::lock_guard lock(live_mutex);live.facts.push_back(f);}PostMessageW(hwnd,progress_message,0,0);};
            auto result=local?diagnose_local(stop,update):diagnose(options,stop,update);result.id=id;
            if(reference_dns&&!stop.stop_requested()&&public_source_hostname(options.target.host)){
                auto endpoint=Url::parse("https://cloudflare-dns.com/dns-query");
                for(auto type:std::array<std::uint16_t,2>{1,28}){
                    if(stop.stop_requested())break;DnsHealth h;
                    try{h=probe_doh(endpoint,options.target.host,type,stop);}catch(const std::exception& e){h.detail=e.what();}
                    Fact f{"DNS Reference",h.state==DnsHealthState::answered?"answered":h.state==DnsHealthState::cancelled?"cancelled":"observed",std::string(type==1?"A: ":"AAAA: ")+dns_result_text(h)+" · Cloudflare DoH; текущая сеть",h.latency_ms};
                    result.facts.push_back(f);update(f);
                }
                if(stop.stop_requested()){result.state=TaskState::cancelled;result.result="Cancelled by user";}
                for(auto& f:result.facts)if(f.stage=="Assessment")f.detail=blocking_conclusion(result);
                result.finished=utc_now();
            }else if(reference_dns&&!stop.stop_requested()){
                Fact f{"DNS Reference","not_applicable","Сравнение DoH применимо к публичному доменному имени",0};result.facts.push_back(f);update(f);
            }
            {std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });
        if(blocking){root=1;show_report(id);}else{root=2;state().selected=id;state().page.clear();state().filter="Все";state().scroll=0;build();}tray();
    }
    void finish() {
        if(!running||!done)return;
        if(worker.joinable())worker.join();finish_dbip_result();finish_mask_result();wifi_busy=false;wifi_meter=false;radio_busy=false;radio_meter=false;dish_busy=false;finish_dish_cache();if(radio_discard.exchange(false))radio_leave();dav_busy=false;snmp_busy=false;ssh_busy=false;ftp_busy=false;smb_busy=false;if(smb_discard.exchange(false))smb_leave();dlna_busy=false;camera_busy=false;if(camera_discard.exchange(false)){clear_camera();std::lock_guard lock(live_mutex);if(live.target=="local://camera"){live.state=TaskState::cancelled;live.result="onvif_cancelled";live.facts={{"ONVIF","error","Результат отозван при закрытии страницы или окна",0}};}}
        if(live_batch)checkpoint_batch();else{auto r=snapshot();persist(r);if(r.target=="local://adapters")refresh_connection();if(router_saved_result_id&&r.id==router_saved_result_id){
            if(r.state==TaskState::cancelled)router_prepare_status="Чтение сохранённого профиля остановлено. См. локальную историю.";
            else if(r.state==TaskState::completed&&r.result=="router_read")router_prepare_status="Снимок сохранённого профиля получен · №"+std::to_string(r.id)+".";
            else if(r.state==TaskState::completed&&r.result=="router_partial")router_prepare_status="Снимок сохранённого профиля неполный · №"+std::to_string(r.id)+".";
            else router_prepare_status="Снимок сохранённого профиля не получен. См. локальную историю.";
            router_saved_result_id=0;
        }}blocking_active_report_id=0;running=false;tray();build();
    }
    void cancel(){if(watch_busy&&watch_worker.joinable()){watch_cancel_requested=true;watch_worker.request_stop();}if(running)worker.request_stop();if(source_running)source_worker.request_stop();if(scan_running)scan_worker.request_stop();if(subscription_running)subscription_worker.request_stop();}
    bool cancel_report(const TaskRunIdentity& requested){
        if(!running||!worker.joinable())return false;const auto live_report=snapshot();
        return stop_matching_job({TaskWorkKind::report,std::to_string(live_report.id),report_generation},requested,worker.get_stop_source());
    }
    std::function<void()> report_cancel_action(std::optional<std::int64_t> expected={}){
        const auto id=expected.value_or(running?snapshot().id:0);const TaskRunIdentity identity{TaskWorkKind::report,std::to_string(id),report_generation};
        return [this,identity]{(void)cancel_report(identity);};
    }
    void prepare_task_replay(std::int64_t id,const std::string& started,const std::string& title,const std::string& target){
        if(running||!store)throw std::runtime_error("Сначала дождитесь завершения текущей задачи");
        auto saved=store->report(id);if(!saved||saved->started!=started||saved->title!=title||saved->target!=target)throw std::runtime_error("Запись задачи изменилась");const auto plan=task_replay(*saved);
        if(plan.kind==TaskReplayKind::local){start(true);return;}
        if(plan.kind==TaskReplayKind::unsupported)throw std::runtime_error("Этот тип задачи нельзя безопасно повторить из истории");
        capture();root=1;state().page=plan.kind==TaskReplayKind::blocking?"tool:blocking":"probe";state().back.clear();state().scroll=0;
        auto& input=state().inputs[state().page];input.clear();input[target_id]=plan.origin;state().consents[state().page]=false;
        if(plan.kind==TaskReplayKind::blocking){blocking_report_id=0;blocking_service.clear();blocking_reference_enabled=false;}
        build();
    }
    std::function<void()> replay_task_action(const Report& report){return [this,id=report.id,started=report.started,title=report.title,target=report.target]{prepare_task_replay(id,started,title,target);};}

    void show_report(std::int64_t id){state().selected=id;state().technical=false;state().report_line=0;push("report");}
    std::optional<Report> selected_report() {
        if(running){auto s=snapshot();if(s.id==state().selected)return s;}
        auto it=std::find_if(history.begin(),history.end(),[&](const auto& r){return r.id==state().selected;});
        if(it!=history.end())return *it;if(store)return store->report(state().selected);return {};
    }
    static UINT_PTR CALLBACK project_save_hook(HWND hook,UINT msg,WPARAM,LPARAM data){
        if(msg==WM_NOTIFY&&data){auto* notification=reinterpret_cast<OFNOTIFYW*>(data);if(notification->hdr.code==CDN_INITDONE){auto dialog=GetParent(hook);if(dialog){
            // Standard Explorer-style common dialog, fully initialized by Windows.
            SetPropW(dialog,L"Contour.ProjectSaveDialog",reinterpret_cast<HANDLE>(1));
            if(auto edit=GetDlgItem(dialog,edt1))SetPropW(edit,L"Contour.ProjectSaveName",reinterpret_cast<HANDLE>(1));
            if(auto combo=GetDlgItem(dialog,cmb13))EnumChildWindows(combo,[](HWND child,LPARAM){wchar_t cls[64]{};GetClassNameW(child,cls,64);if(std::wstring(cls)==L"Edit"){SetPropW(child,L"Contour.ProjectSaveName",reinterpret_cast<HANDLE>(1));return FALSE;}return TRUE;},0);
        }}}
        if(msg==WM_NCDESTROY){if(auto dialog=GetParent(hook)){RemovePropW(dialog,L"Contour.ProjectSaveDialog");EnumChildWindows(dialog,[](HWND child,LPARAM){RemovePropW(child,L"Contour.ProjectSaveName");return TRUE;},0);}}
        return 0;
    }
    std::filesystem::path file_dialog(bool save,const wchar_t* filter,const wchar_t* extension,const wchar_t* title=nullptr,bool project_save=false) {
        std::vector<wchar_t> file(32768);OPENFILENAMEW ofn{sizeof(ofn)};ofn.hwndOwner=hwnd;ofn.lpstrFilter=filter;ofn.lpstrFile=file.data();ofn.nMaxFile=static_cast<DWORD>(file.size());
        std::error_code ec;auto initial=directory.wstring();if(!initial.empty()&&std::filesystem::is_directory(directory,ec)&&!ec)ofn.lpstrInitialDir=initial.c_str();
        ofn.lpstrDefExt=extension;ofn.lpstrTitle=title;ofn.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);if(project_save&&save){ofn.Flags|=OFN_ENABLEHOOK;ofn.lpfnHook=project_save_hook;}
        if(save?GetSaveFileNameW(&ofn):GetOpenFileNameW(&ofn))return file.data();
        if(auto error=CommDlgExtendedError())throw std::runtime_error("Ошибка системного окна выбора файла · код "+std::to_string(error));
        return {};
    }
    void export_html() {
        auto report=selected_report();if(!report)return;
        auto path=file_dialog(true,L"HTML report\0*.html\0\0",L"html");if(path.empty())return;
        auto temporary=path;temporary+=L".contour.tmp";
        if(std::filesystem::exists(temporary))throw std::runtime_error("Temporary export path already exists");
        {std::ofstream f(temporary,std::ios::binary);auto bytes=report_html(*report);f.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));if(!f)throw std::runtime_error("Export write failed");}
        if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){std::filesystem::remove(temporary);throw std::runtime_error("Cannot publish export");}
        MessageBoxW(hwnd,L"HTML сохранён без активного кода. Путь и параметры URL, контекст адаптера/DNS скрыты. Origin цели сохраняется.",L"Экспорт",MB_OK);
    }
    void choose_directory() {
        if(running||tv_loading||source_running||scan_running||dns_running||route_busy()||gateway_phase==GatewayPhase::starting||gateway_phase==GatewayPhase::listening||smart_dns_busy()||dpi_phase==GatewayPhase::starting||dpi_phase==GatewayPhase::listening||tor_phase==TorPhase::starting||tor_phase==TorPhase::bootstrapping||tor_phase==TorPhase::ready||i2p_phase==GatewayPhase::starting||i2p_phase==GatewayPhase::listening)throw std::runtime_error("Перед сменой рабочего каталога остановите запущенные сетевые модули и задачи.");
        IFileOpenDialog* dialog=nullptr;
        if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))throw std::runtime_error("Folder dialog unavailable");
        dialog->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);
        if(SUCCEEDED(dialog->Show(hwnd))) {
            IShellItem* item=nullptr;
            if(SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR path=nullptr;
                if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))) {cancel_route_waits();route_restore_note.clear();directory=path;CoTaskMemFree(path);{std::lock_guard lock(dns_mutex);dns_results.clear();dns_access_results.clear();dns_peer_regions.clear();dns_matrix_rows.clear();dns_matrix_scope.clear();dns_matrix_open.clear();dns_matrix_total=dns_matrix_finished=0;dns_single_endpoints.clear();dns_single_domain.clear();dns_single_complete=dns_matrix_complete=custom_dns_test_complete=false;custom_dns_test_text.clear();custom_dns_test_endpoint.clear();custom_dns_test_transport.clear();dns_feedback.clear();}dns_selection_loaded=false;dns_selected_id.clear();dns_selected_transport=dns_transport="doh";custom_dns_edit_id.clear();custom_dns_transport="doh";custom_dns_feedback.clear();roots[1].inputs["dns-custom"].clear();{std::lock_guard lock(scan_mutex);scan_rows.clear();scan_control_note.clear();scan_target_key.clear();}{std::lock_guard lock(source_mutex);source_rows.clear();++source_rows_revision;source_states=Json::object();source_reports.clear();source_fetched_at.clear();source_cache_loaded=false;}open_store();load_runtime_intent();tv_loaded=false;tv_udpxy_loaded=false;tv_udpxy.clear();record_directory_loaded=false;record_directory.clear();record_page=0;guide_channel_index=SIZE_MAX;tv_storage_failed=guide_storage_failed=false;tv_channels.clear();tv_guide={};tv_feedback.clear();guide_feedback.clear();if(!guide_source.empty())SecureZeroMemory(guide_source.data(),guide_source.size());guide_source.clear();if(store)history=store->reports();}
                item->Release();
            }
        }
        dialog->Release();build();
    }
    void backup() {
        if(!store)throw std::runtime_error("Choose a writable data directory first");
        auto path=file_dialog(true,L"SQLite snapshot\0*.sqlite3\0\0",L"sqlite3");if(path.empty())return;
        if(MessageBoxW(hwnd,L"Полная копия SQLite содержит проекты, историю и локальные настройки, в том числе защищённые DPAPI записи. Не передавайте её третьим лицам. Создать копию?",L"Состав резервной копии",MB_YESNO|MB_ICONINFORMATION)!=IDYES)return;
        store->backup(path);MessageBoxW(hwnd,L"Транзакционная копия базы создана.",L"Контур",MB_OK);
    }
    void import_preview() {
        auto path=file_dialog(false,L"Android backup v14\0*.json\0\0",L"json");if(path.empty())return;
        if(std::filesystem::file_size(path)>64u*1024u*1024u)throw std::runtime_error("Backup limit: 64 MiB");
        std::ifstream file(path,std::ios::binary);std::string bytes((std::istreambuf_iterator<char>(file)),{});
        if(!file.eof()&&file.fail())throw std::runtime_error("Cannot read backup");
        import_plan.reset();const auto preview=preview_android_backup(bytes);std::ostringstream text;text<<"Android v14\r\n";
        for(auto& [name,count]:preview.sections)text<<name<<": "<<count<<"\r\n";
        try {
            import_plan=prepare_android_import(preview);
            text<<"\r\nГотовы к добавлению: "<<import_plan->projects.size()<<" проектов и "<<import_plan->reports.size()<<" исторических HTTP-записей.\r\n";
            for(auto& warning:import_plan->warnings)text<<warning<<"\r\n";
        }catch(const std::exception& e){text<<"\r\nИмпорт заблокирован: "<<e.what()<<"\r\n";}
        text<<"\r\nДо подтверждения ничего не изменяется.";
        preview_text=text.str();push("import");
    }
    void refresh_connection() {
        if(connection_worker.joinable())connection_worker.join();
        const auto window=hwnd;
        connection_worker=std::jthread([this,window](std::stop_token stop){
            std::string label;
            try{label=local_connection_label();}catch(...){label="Сведения недоступны";}
            if(stop.stop_requested())return;
            {std::lock_guard lock(connection_mutex);connection=std::move(label);}
            PostMessageW(window,connection_message,0,0);
        });
    }
    void input_open() {
        const auto target=parse_quick_target(value(target_id));
        if(target.kind==QuickKind::http){push("probe");values()[target_id]=target.value;
            rebuilding=true;if(auto field=GetDlgItem(viewport,target_id))SetWindowTextW(field,wide(target.value).c_str());rebuilding=false;
            ownership_confirmed()=false;
            if(auto consent=GetDlgItem(viewport,consent_id))SendMessageW(consent,BM_SETCHECK,BST_UNCHECKED,0);
        } else if(target.kind==QuickKind::profile){
            // Erase the source input before push() captures the displayed text again.
            if(input)SetWindowTextW(input,L"");
            values()[target_id].clear();import_plan.reset();
            preview_text="Ссылка распознана, но схемы подключения в этой сборке не поддерживаются. Содержимое ссылки удалено из формы.";
            push("import");
        } else {
            root=1;state().inputs["tool:subnets"][target_id]=target.value;push("tool:subnets");
        }
    }
    void calculate_subnet() {
        auto text=value(target_id);Report r;r.title="Калькулятор подсетей";r.target="local://subnet";r.started=utc_now();r.finished=r.started;r.state=TaskState::completed;r.result="calculated";
        std::ostringstream s;
        if(text.find(':')!=std::string::npos) {
            auto n=Subnet6::parse(text);s<<"Network: "<<Subnet6::text(n.network)<<"/"<<n.prefix<<"\r\nLast: "<<Subnet6::text(n.last)<<"\r\nAddresses: "<<n.count();
        }else {
            auto n=Subnet4::parse(text);s<<"Network: "<<n.cidr()<<"\r\nMask: "<<Subnet4::text(n.mask())<<"\r\nBroadcast: "<<Subnet4::text(n.broadcast())
                <<"\r\nFirst: "<<Subnet4::text(n.first())<<"\r\nLast: "<<Subnet4::text(n.last())<<"\r\nUsable: "<<n.usable();
            std::vector<std::pair<std::string,int>> needs;std::istringstream lines(values()[extra_id]);std::string line;
            while(std::getline(lines,line,';')){if(trim(line).empty())continue;auto equal=line.find('=');if(equal==std::string::npos)throw std::invalid_argument("VLSM format: name=20;other=8");
                std::size_t consumed=0;int count=std::stoi(trim(line.substr(equal+1)),&consumed);if(consumed!=trim(line.substr(equal+1)).size())throw std::invalid_argument("Invalid VLSM count");needs.emplace_back(trim(line.substr(0,equal)),count);}
            for(auto& a:vlsm(n,needs))s<<"\r\n"<<a.name<<": "<<(a.network?a.network->cidr():"does not fit");
        }
        r.facts.push_back({"Subnet","calculated",s.str(),0});persist(r);show_report(r.id);
    }
    double dish_number(int id){auto v=value(id);std::replace(v.begin(),v.end(),',','.');std::size_t n=0;double x=std::stod(v,&n);if(n!=v.size()||!std::isfinite(x))throw std::invalid_argument("Введите корректные координаты в градусах");return x;}
    std::pair<double,double> dish_site(){auto lat=dish_number(target_id),lon=dish_number(code_id);(void)dish_angles(lat,lon,0);return {lat,lon};}
    auto dish_input_angles(){auto [lat,lon]=dish_site();return dish_angles(lat,lon,dish_number(marker_id));}
    static std::string dish_key(const DishEntry& row){return Json::array({row.name,row.orbital,row.channel,row.provider,row.tuning,row.access,row.kind}).dump();}
    void load_dish_favorites(){
        if(dish_favorites_loaded)return;dish_favorites_loaded=true;if(!store)return;
        try{auto raw=store->get("dish-favorites-v1");if(raw.empty())return;if(raw.size()>2*1024*1024)throw std::runtime_error("Список избранного слишком большой");auto j=Json::parse(raw);if(!j.is_array()||j.size()>1000)throw std::runtime_error("Неверное избранное");std::set<std::string> next;for(const auto& item:j){if(!item.is_string())throw std::runtime_error("Неверный элемент");auto key=item.get<std::string>();if(key.size()>8192)throw std::runtime_error("Неверный ключ");next.insert(std::move(key));}dish_favorites=std::move(next);}
        catch(...){std::lock_guard lock(dish_mutex);dish_note="Избранное недоступно; сохранённые данные не изменены.";}
    }
    void toggle_dish_favorite(std::string key){
        if(!store||store->readonly()){MessageBoxW(hwnd,L"Хранилище избранного недоступно.",L"Контур",MB_OK);return;}
        auto next=dish_favorites;if(!next.erase(key)){if(next.size()>=1000)throw std::runtime_error("Предел избранного — 1000 записей");next.insert(std::move(key));}
        auto encoded=Json(next).dump();if(encoded.size()>2*1024*1024)throw std::runtime_error("Список избранного слишком большой");
        store->set("dish-favorites-v1",encoded);dish_favorites=std::move(next);build();
    }

    static std::string dish_degrees(std::optional<double> value){
        if(!value)return "нет данных";char s[48]{};std::snprintf(s,sizeof(s),"%.2f°",*value);return s;
    }
    void calculate_dish(){
        dish_geometry=dish_input_angles();if(dish_visible_site)dish_visible_site=dish_site();build();
    }
    void dish_report(){
        if(!dish_geometry)return;const auto& a=*dish_geometry;Report r;r.title="Спутниковая антенна";r.target="local://dish";r.started=utc_now();r.finished=r.started;r.state=TaskState::completed;r.result="calculated";
        r.facts.push_back({"WGS84","calculated","Азимут: "+dish_degrees(a.azimuth)+"\r\nУгол места: "+dish_degrees(a.elevation)+"\r\nСкос: "+dish_degrees(a.skew)+"\r\nДальность: "+std::to_string(a.range_km)+" км\r\n"+(a.elevation<0?"Ниже горизонта":"Геометрический расчёт; радиосигнал не измерялся"),0});
        persist(r);show_report(r.id);
    }
    void finish_dish_cache(){
        std::optional<std::string> pending;
        {std::lock_guard lock(dish_mutex);pending=std::move(dish_cache_pending);dish_cache_pending.reset();}
        if(!pending)return;
        try{if(!store||store->readonly())throw std::runtime_error("недоступно");store->set("dish-catalog-v1",*pending);}
        catch(...){std::lock_guard lock(dish_mutex);dish_note+=" · кэш не сохранён, до выхода из приложения";}
    }
    void load_dish_cache(){
        if(dish_cache_loaded)return;dish_cache_loaded=true;
        try{if(!store)return;auto raw=store->get("dish-catalog-v1");if(raw.empty())return;if(raw.size()>8*1024*1024+2||raw.find('\0')!=std::string::npos||(!raw.starts_with("X\n")&&!raw.starts_with("T\n")))throw std::runtime_error("Неверный кэш");
            auto parsed=raw[0]=='X'?parse_dish_xml(std::string_view(raw).substr(2)):parse_dish_text(std::string_view(raw).substr(2));std::lock_guard lock(dish_mutex);dish_note="Локальный кэш: "+std::to_string(parsed.rows.size())+" записей";dish_catalog=std::move(parsed);dish_show_catalog=true;}
        catch(...){std::lock_guard lock(dish_mutex);dish_note="Сохранённый каталог недоступен. Старый файл не изменён.";}
    }
    void import_dish(){
        if(dish_busy)return;capture();auto path=file_dialog(false,L"DVB CSV / satellites.xml / lamedb\0*.csv;*.xml;lamedb;*.lamedb;*.txt\0Все файлы\0*.*\0\0",nullptr);if(path.empty())return;
        try{
            std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Не удалось открыть выбранный файл");
            constexpr std::size_t limit=8*1024*1024;std::string bytes(limit+1,'\0');in.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));auto count=in.gcount();if(!count||count>static_cast<std::streamsize>(limit)||in.bad())throw std::runtime_error("Файл пуст или больше 8 МБ");bytes.resize(static_cast<std::size_t>(count));
            bool xml=_wcsicmp(path.extension().c_str(),L".xml")==0;auto decoded=xml?parse_dish_xml(bytes):parse_dish_text(bytes);if(bytes.find('\0')!=std::string::npos)throw std::runtime_error("Каталог должен быть текстовым UTF-8");
            {std::lock_guard lock(dish_mutex);dish_note="Импорт: "+std::to_string(decoded.rows.size())+" записей · пропущено "+std::to_string(decoded.skipped);dish_catalog=std::move(decoded);dish_cache_pending=std::string(xml?"X\n":"T\n")+bytes;}
            finish_dish_cache();dish_packages=false;dish_page=0;dish_show_catalog=true;dish_filter.clear();values()[extra_id].clear();if(auto field=GetDlgItem(viewport,extra_id))SetWindowTextW(field,L"");build();
        }catch(const std::exception& e){ {std::lock_guard lock(dish_mutex);dish_note=std::string("Импорт не выполнен: ")+e.what();}build();}
    }
    void start_dish_job(bool catalogue){
        if(!wifi_idle()){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}capture();
        if(worker.joinable())worker.join();
        Report initial;initial.title=catalogue?"DVB: обновление справочника":"Спутник: датчики Windows";initial.target=catalogue?"local://dish-catalog":"local://dish-sensors";initial.route=catalogue?"Прямой HTTPS к открытому справочнику":"Локальный WinRT";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}
        dish_busy=true;++report_generation;running=true;done=false;
        if(catalogue){dish_show_catalog=true;dish_packages=false;dish_page=0;dish_filter.clear();values()[extra_id].clear();if(auto field=GetDlgItem(viewport,extra_id))SetWindowTextW(field,L"");}
        worker=std::jthread([this,catalogue,initial](std::stop_token stop){
            auto r=initial;
            try{
                if(catalogue){std::string raw;auto result=download_dish_catalog(stop,&raw);if(!stop.stop_requested()){std::lock_guard lock(dish_mutex);dish_note="Обновлено: "+std::to_string(result.rows.size())+" записей · пропущено "+std::to_string(result.skipped);r.facts.push_back({"DVB","received",dish_note,0});dish_catalog=std::move(result);dish_cache_pending="T\n"+std::move(raw);}}
                else{auto result=read_dish_sensors();if(!stop.stop_requested()){std::lock_guard lock(dish_mutex);dish_note.clear();dish_sensor=std::move(result);dish_read=true;}}
                r.state=stop.stop_requested()?TaskState::cancelled:TaskState::completed;r.result=stop.stop_requested()?"cancelled":"completed";
            }catch(const std::exception& e){std::lock_guard lock(dish_mutex);dish_note=stop.stop_requested()?"Отменено":std::string("Не выполнено: ")+e.what();r.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;r.result=dish_note;}
            r.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(r);}done=true;PostMessageW(hwnd,done_message,0,0);
        });build();tray();
    }
    static LRESULT CALLBACK dish_diagram_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
        auto* app=reinterpret_cast<App*>(data);
        if(msg==WM_PAINT||msg==WM_PRINTCLIENT){
            PAINTSTRUCT ps{};HDC dc=msg==WM_PAINT?BeginPaint(hwnd,&ps):reinterpret_cast<HDC>(wp);RECT r{};GetClientRect(hwnd,&r);
            auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};
            auto bg=CreateSolidBrush(rgb(app->palette.panel));FillRect(dc,&r,bg);DeleteObject(bg);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,rgb(app->palette.text));
            int cx=r.right/4,cy=r.bottom/2,sz=static_cast<int>(std::max(8L,std::min(r.right/5,r.bottom/2-20)));
            auto grid=CreatePen(PS_SOLID,1,rgb(app->palette.muted));auto prev=SelectObject(dc,grid);auto brush=SelectObject(dc,GetStockObject(NULL_BRUSH));Ellipse(dc,cx-sz,cy-sz,cx+sz,cy+sz);
            TextOutW(dc,cx-4,cy-sz-16,L"С",1);TextOutW(dc,cx-4,cy+sz+1,L"Ю",1);TextOutW(dc,cx+sz+2,cy-7,L"В",1);TextOutW(dc,cx-sz-14,cy-7,L"З",1);
            int ex=3*r.right/4,ey=r.bottom/2;MoveToEx(dc,ex-sz,ey,nullptr);LineTo(dc,ex+sz,ey);MoveToEx(dc,ex,ey-sz,nullptr);LineTo(dc,ex,ey+sz);
            SelectObject(dc,prev);SelectObject(dc,brush);DeleteObject(grid);
            if(app->dish_geometry){
                auto a=*app->dish_geometry;auto pen=CreatePen(PS_SOLID,3,rgb(app->palette.accent));auto previous=SelectObject(dc,pen);
                if(a.azimuth){double theta=*a.azimuth*3.14159265358979323846/180;MoveToEx(dc,cx,cy,nullptr);LineTo(dc,cx+static_cast<int>(std::sin(theta)*sz),cy-static_cast<int>(std::cos(theta)*sz));}
                double e=a.elevation*3.14159265358979323846/180;MoveToEx(dc,ex,ey,nullptr);LineTo(dc,ex+static_cast<int>(std::cos(e)*sz),ey-static_cast<int>(std::sin(e)*sz));
                SelectObject(dc,previous);DeleteObject(pen);
            }
            if(msg==WM_PAINT)EndPaint(hwnd,&ps);return 0;
        }
        if(msg==WM_ERASEBKGND)return 1;if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,dish_diagram_proc,6);return DefSubclassProc(hwnd,msg,wp,lp);
    }
    float dish_view(float w){
        load_dish_cache();load_dish_favorites();float y=8;auto half=(w-10)/2;label("Спутниковая антенна",0,y,w,38,23,true);y+=44;
        label("Калькулятор направления WGS84 и справочник DVB. Координаты вводятся вручную; это не измерение уровня сигнала.",0,y,w,60,14,false,false,palette.muted);y+=66;
        label("Широта · долгота / градусы",0,y,w,25,14,true);y+=28;
        edit(target_id,"Широта −90…90",0,y,half,40);edit(code_id,"Долгота −180…180",half+10,y,half,40);y+=47;
        edit(marker_id,"Орбитальная позиция −180…180",0,y,w,40);y+=47;
        if(!dish_selected.empty()){label(dish_selected+(dish_selected_tuning.empty()?"":" · "+dish_selected_tuning),0,y,w,46,13,false,false,palette.muted);y+=51;}
        button("Рассчитать",0,y,w,40,[&]{calculate_dish();},true,nullptr,4640);y+=48;
        if(dish_geometry){const auto& a=*dish_geometry;auto result=label("Азимут "+dish_degrees(a.azimuth)+" · угол места "+dish_degrees(a.elevation)+" · скос "+dish_degrees(a.skew)+(a.elevation<0?" · ниже горизонта":""),0,y,w,62,15,true);SetWindowLongPtrW(result,GWLP_ID,4641);y+=68;
            auto canvas=widget(L"STATIC","Расчётное направление",4642,0,y,w,154,SS_NOTIFY);SetWindowSubclass(canvas,dish_diagram_proc,6,reinterpret_cast<DWORD_PTR>(this));y+=160;
            button("Сохранить расчёт",0,y,w,36,[&]{capture();dish_geometry=dish_input_angles();dish_report();},false);y+=44;}
        DishSensorSnapshot sensor;bool read=false;std::string note;std::size_t catalog_count=0;std::vector<DishEntry> rows;
        {std::lock_guard lock(dish_mutex);sensor=dish_sensor;read=dish_read;note=dish_note;catalog_count=dish_catalog.rows.size();if(dish_show_catalog)rows=dish_catalog.rows;}
        button("Проверить датчики",0,y,w,38,[&]{start_dish_job(false);},false,nullptr,4643);y+=46;
        if(read){auto a=label("Снимок датчиков Windows · "+std::string(sensor.compass_present?"компас найден":"компас недоступен")+" · "+(sensor.inclinometer_present?"инклинометр найден":"инклинометр недоступен")+"\r\nИстинный север: "+dish_degrees(sensor.true_heading)+" · магнитный: "+dish_degrees(sensor.magnetic_heading)+"\r\nНаклон "+dish_degrees(sensor.pitch)+" · крен "+dish_degrees(sensor.roll)+" · поворот "+dish_degrees(sensor.yaw),0,y,w,106,14);SetWindowLongPtrW(a,GWLP_ID,4644);y+=110;label(sensor.note,0,y,w,62,12,false,false,palette.muted);y+=66;}
        label("Каталог спутников и каналов",0,y,w,32,19,true);y+=36;
        button("Импорт DVB",0,y,half,40,[&]{import_dish();},false,nullptr,4645);button("Обновить OpenATV",half+10,y,half,40,[&]{start_dish_job(true);},false,nullptr,4646);y+=48;
        if(dish_busy){button("Отменить задачу",0,y,w,38,report_cancel_action());y+=46;}else if(catalog_count){button("Очистить локальный каталог",0,y,w,34,[&]{if(MessageBoxW(hwnd,L"Очистить локальный каталог? Исходный файл не изменится.",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;if(store&&store->readonly()){MessageBoxW(hwnd,L"Хранилище открыто только для чтения.",L"Контур",MB_OK);return;}if(store)store->set("dish-catalog-v1","");{std::lock_guard lock(dish_mutex);dish_catalog={};dish_note="Каталог очищен";}dish_show_catalog=false;dish_packages=false;dish_page=0;dish_selected.clear();dish_selected_tuning.clear();build();});y+=41;}
        if(!note.empty()){auto status=label(note,0,y,w,57,14,false,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,4647);y+=63;}
        auto third=(w-12)/3;button("Спутники",0,y,third,38,[&]{capture();dish_show_catalog=false;dish_packages=false;dish_page=0;build();},!dish_show_catalog);button("Пакеты",third+6,y,third,38,[&]{capture();dish_show_catalog=true;dish_packages=true;dish_page=0;build();},dish_show_catalog&&dish_packages);button("Каналы · "+std::to_string(catalog_count),2*(third+6),y,third,38,[&]{capture();dish_show_catalog=true;dish_packages=false;dish_page=0;build();},dish_show_catalog&&!dish_packages);y+=46;
        if(dish_show_catalog){for(int i=0;i<3;++i){std::string mode=i==0?"Все":i==1?"FTA":"CA";button(mode,i*(third+6),y,third,32,[this,mode]{dish_access=mode;dish_page=0;build();},dish_access==mode);}y+=39;
            for(int i=0;i<3;++i){std::string mode=i==0?"Все":i==1?"ТВ":"Радио";button(mode,i*(third+6),y,third,32,[this,mode]{dish_kind=mode;dish_page=0;build();},dish_kind==mode);}y+=39;
        }
        button(dish_favorites_only?"★ Избранные":"☆ Все записи",0,y,half,32,[&]{dish_favorites_only=!dish_favorites_only;dish_page=0;build();},dish_favorites_only,nullptr,4653);
        button(dish_visible_site?"Над горизонтом ✓":"Все направления",half+10,y,half,32,[&]{if(dish_visible_site)dish_visible_site.reset();else dish_visible_site=dish_site();dish_page=0;build();},dish_visible_site.has_value(),nullptr,4654);y+=40;
        if(dish_visible_site){auto [lat,lon]=*dish_visible_site;label("Горизонт для точки "+std::to_string(lat)+", "+std::to_string(lon)+" · нажмите «Рассчитать» после изменений.",0,y,w,42,12,false,false,palette.muted);y+=46;}
        edit(extra_id,"Спутник / канал / частота / провайдер",0,y,w-86,38);button("Найти",w-78,y,78,38,[&]{dish_filter=trim(value(extra_id));dish_page=0;build();},false,nullptr,4648);y+=45;
        if(!dish_show_catalog)rows=bundled_dish_slots().rows;else rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const auto& v){return (dish_access!="Все"&&v.access!=dish_access)||(dish_kind!="Все"&&v.kind!=dish_kind)||(dish_packages&&v.provider.empty());}),rows.end());
        auto fold=[](std::wstring v){if(!v.empty())CharLowerBuffW(v.data(),static_cast<DWORD>(v.size()));return v;};auto q=fold(wide(dish_filter));
        if(!q.empty())rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const auto& v){return fold(wide(v.name+" "+orbital_label(v.orbital)+" "+v.channel+" "+v.provider+" "+v.tuning+" "+v.access+" "+v.kind)).find(q)==std::wstring::npos;}),rows.end());
        if(dish_packages){std::set<std::pair<double,std::string>> seen;std::vector<DishEntry> packages;for(const auto& v:rows)if(seen.emplace(v.orbital,v.provider).second)packages.push_back({v.provider,v.orbital,"",v.provider});rows=std::move(packages);}
        if(dish_visible_site){auto [lat,lon]=*dish_visible_site;rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const auto& v){return dish_angles(lat,lon,v.orbital).elevation<=0;}),rows.end());}
        if(dish_favorites_only)rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const auto& v){return !dish_favorites.contains(dish_key(v));}),rows.end());
        auto pages=std::max<std::size_t>(1,(rows.size()+9)/10);dish_page=std::min(dish_page,pages-1);
        auto count=label("Записей: "+std::to_string(rows.size())+" · страница "+std::to_string(dish_page+1)+"/"+std::to_string(pages),0,y,w,30,13,true);SetWindowLongPtrW(count,GWLP_ID,4649);y+=36;
        for(std::size_t i=dish_page*10;i<std::min(rows.size(),(dish_page+1)*10);++i){auto& row=rows[i];auto detail=orbital_label(row.orbital)+(row.provider.empty()?"":" · "+row.provider)+(row.tuning.empty()?"":" · "+row.tuning)+(row.kind.empty()?"":" · "+row.kind)+(row.access.empty()?"":" · "+row.access+" (каталог)");
            tile(row.channel.empty()?row.name:row.channel,detail,0,y,w-46,78,[this,orbital=row.orbital,title=row.channel.empty()?row.name:row.channel,tuning=row.tuning]{capture();auto value=std::to_string(orbital);values()[marker_id]=value;if(auto field=GetDlgItem(viewport,marker_id))SetWindowTextW(field,wide(value).c_str());dish_selected=title;dish_selected_tuning=tuning;dish_geometry.reset();state().scroll=0;build();});auto key=dish_key(row);button(dish_favorites.contains(key)?"★":"☆",w-40,y,40,78,[this,key]{toggle_dish_favorite(key);},dish_favorites.contains(key),nullptr,4660+static_cast<int>(i%10));y+=84;}
        if(rows.empty()){label("Нет подходящих записей. Импортируйте каталог или измените поиск.",0,y,w,44,14);y+=50;}
        if(dish_page>0)button("Назад",0,y,half,36,[&]{--dish_page;build();});if(dish_page+1<pages)button("Далее",half+10,y,half,36,[&]{++dish_page;build();});y+=44;
        label("Имена, FTA/CA и позиции — сведения каталога, не подтверждение приёма. Камера, RF-измерения и калибровка антенны в Windows не заявлены.",0,y,w,75,12,false,false,palette.muted);return y+84;
    }
    static LRESULT CALLBACK media_proc(HWND surface,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
        auto* app=reinterpret_cast<App*>(data);
        if(msg==WM_PAINT){PAINTSTRUCT paint{};auto dc=BeginPaint(surface,&paint);FillRect(dc,&paint.rcPaint,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));EndPaint(surface,&paint);if(app->media)app->media->repaint();return 0;}
        if(msg==WM_SIZE&&app->media)app->media->repaint();
        if(msg==WM_ERASEBKGND)return 1;
        return DefSubclassProc(surface,msg,wp,lp);
    }
    void refresh_media() {
        if(!media)return;media->poll();const auto& m=media->state();
        if(m.ticking())SetTimer(hwnd,media_timer,250,nullptr);else KillTimer(hwnd,media_timer);
        if(!media_visible)return;
        auto status=media_phase_name(m.phase)+(m.error.empty()?"":" · "+m.error);
        if(m.has_video)status+=m.first_frame?" · первый кадр: событие получено":" · первый кадр ещё не подтверждён";
        if(auto c=GetDlgItem(viewport,220)){SetWindowTextW(c,wide(status).c_str());InvalidateRect(c,nullptr,FALSE);}
        auto time=[](double seconds){auto n=static_cast<unsigned long long>(std::isfinite(seconds)?std::clamp(seconds,0.0,359999999.0):0);char text[40]{};std::snprintf(text,sizeof(text),"%02llu:%02llu:%02llu",n/3600,n/60%60,n%60);return std::string(text);};
        if(auto c=GetDlgItem(viewport,221)){SetWindowTextW(c,wide(time(m.position)+(m.remote&&m.duration<=0?" · поток / длина неизвестна":" / "+time(m.duration))).c_str());InvalidateRect(c,nullptr,FALSE);}
        if(auto c=GetDlgItem(viewport,222)){EnableWindow(c,m.playable()&&m.duration>0);if(!seek_drag)SendMessageW(c,TBM_SETPOS,TRUE,m.duration>0?static_cast<LPARAM>(m.position/m.duration*1000):0);}
        for(int id:{211,212,214})if(auto c=GetDlgItem(viewport,id))EnableWindow(c,id==211?m.playable():id==212?(m.ticking()&&m.phase!=MediaPhase::opening):m.phase!=MediaPhase::empty&&m.phase!=MediaPhase::closed);
    }
    void open_media() {
        auto path=file_dialog(false,L"Локальные медиа WAV, MP3, MP4, TS\0*.wav;*.mp3;*.mp4;*.ts\0\0",nullptr);if(path.empty())return;
        seek_drag=false;media_title.clear();media->open(path);refresh_media();InvalidateRect(media_surface,nullptr,FALSE);
    }
    void media_report() {
        if(!media)return;media->poll();auto m=media->state();Report r;r.title=m.remote?"Сетевое медиа":"Локальное медиа";r.target=m.remote?"stream://redacted":"local://media";r.started=r.finished=utc_now();r.state=TaskState::completed;r.result="media_observation";
        r.facts.push_back({"Media Foundation","observed",media_phase_name(m.phase)+"; position="+std::to_string(m.position)+"; duration="+std::to_string(m.duration)+"; audio="+(m.has_audio?"yes":"no")+"; video="+(m.has_video?"yes":"no")+"; native_first_frame="+(m.first_frame?"yes":"no")+(m.error.empty()?"":"; "+m.error),0});
        persist(r);show_report(r.id);
    }
    float media_view(float w) {
        media_visible=true;
        if(!media_surface){media_surface=CreateWindowExW(0,L"STATIC",L"Область локального видео",WS_CHILD|SS_NOTIFY,0,0,1,1,viewport,reinterpret_cast<HMENU>(225),instance,nullptr);if(!media_surface)throw std::runtime_error("Video surface unavailable");SetWindowSubclass(media_surface,media_proc,2,reinterpret_cast<DWORD_PTR>(this));media=std::make_unique<NativeMedia>(hwnd,media_message,media_surface);}
        label(media_title.empty()?"Плеер":media_title,0,8,w,36,24,true);
        label("WAV, MP3, MP4, TS и HTTP(S) · системные кодеки Windows. Откройте источник, затем нажмите воспроизведение. Ссылки и пути не входят в отчёт.",0,52,w,64,15,false,false,palette.muted);
        button("Выбрать локальный файл",0,126,w,42,[&]{open_media();build();},true,nullptr,210);
        auto status=label("Источник не выбран",0,180,w,44);SetWindowLongPtrW(status,GWLP_ID,220);
        media_y=232;media_height=std::clamp(w*9/16,180.0f,320.0f);float y=media_y+media_height+12;
        auto clock=label("00:00:00 / 00:00:00",0,y,w,26);SetWindowLongPtrW(clock,GWLP_ID,221);y+=32;
        auto seek=widget(TRACKBAR_CLASSW,"Позиция воспроизведения",222,0,y,w,32,WS_TABSTOP|TBS_HORZ);SendMessageW(seek,TBM_SETRANGE,TRUE,MAKELPARAM(0,1000));y+=42;
        button("Воспроизвести",0,y,(w-24)/3,42,[&]{media->play();refresh_media();},true,nullptr,211);
        button("Пауза",(w-24)/3+12,y,(w-24)/3,42,[&]{media->pause();refresh_media();},false,nullptr,212);
        button("Закрыть",2*((w-24)/3+12),y,(w-24)/3,42,[&]{media->close();refresh_media();},false,nullptr,213);y+=54;
        label("Громкость плеера",0,y,190,32);auto volume=widget(TRACKBAR_CLASSW,"Громкость плеера",223,200,y,w-200,32,WS_TABSTOP|TBS_HORZ);SendMessageW(volume,TBM_SETRANGE,TRUE,MAKELPARAM(0,100));SendMessageW(volume,TBM_SETPOS,TRUE,static_cast<LPARAM>(media->state().volume*100));y+=50;
        button("Сохранить показания без пути",0,y,w,42,[&]{media_report();},false,nullptr,214);
        return y+62;
    }
    void save_tv(Playlist next){
        if(!store||store->readonly()||tv_storage_failed)throw std::runtime_error("Защищённое хранилище недоступно. Старый список не изменён.");
        write_protected_setting(*store,"iptv-channels-v1",channel_list_json(next.channels));
        tv_channels=std::move(next.channels);tv_page=0;guide_channel_index=SIZE_MAX;
        tv_feedback="Импортировано: "+std::to_string(tv_channels.size())+" · пропущено: "+std::to_string(next.skipped);
    }
    void load_tv(){
        if(tv_loaded)return;tv_loaded=true;
        try{if(!store)throw std::runtime_error("Хранилище недоступно");tv_channels=channel_list_from_json(read_protected_setting(*store,"iptv-channels-v1"));}
        catch(...){tv_storage_failed=true;tv_feedback="Не удалось открыть защищённый список; данные не изменены.";}
        try{if(!store)throw std::runtime_error("Хранилище недоступно");auto guide=load_guide_cache(*store);guide_source=std::move(guide.source_url);tv_guide=std::move(guide.guide);if(!guide.updated_at.empty())guide_feedback="EPG: "+std::to_string(tv_guide.programs.size())+" передач · "+guide.updated_at;}
        catch(...){guide_storage_failed=true;guide_feedback="Не удалось открыть защищённую программу; данные сохранены без изменений.";}
    }
    bool confirm_tv_replace(){
        if(tv_loading||tv_storage_failed||!store||store->readonly())return false;
        return tv_channels.empty()||MessageBoxW(hwnd,L"Заменить сохранённый список каналов? Текущий список останется до успешного импорта.",L"Контур",MB_YESNO|MB_ICONQUESTION)==IDYES;
    }
    void import_tv_file(){
        if(!confirm_tv_replace())return;
        auto path=file_dialog(false,L"Список IPTV M3U\0*.m3u;*.m3u8\0\0",nullptr);if(path.empty())return;
        try{
            std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Не удалось открыть файл");
            std::string body(1024*1024+1,'\0');in.read(body.data(),static_cast<std::streamsize>(body.size()));auto n=in.gcount();
            if(in.bad()||n<0||n>1024*1024)throw std::runtime_error("Файл не читается или превышает 1 МБ");
            body.resize(static_cast<std::size_t>(n));save_tv(parse_m3u(body));
        }catch(const std::exception& e){tv_feedback=e.what();}build();
    }
    bool confirm_guide_replace(){
        if(tv_loading||guide_storage_failed||!store||store->readonly())return false;
        return tv_guide.programs.empty()||MessageBoxW(hwnd,L"Обновить программу передач? Предыдущая останется до успешного чтения и сохранения.",L"Контур",MB_YESNO|MB_ICONQUESTION)==IDYES;
    }
    void save_tv_guide(GuideCache next){
        if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно");
        save_guide_cache(*store,next);
        if(!guide_source.empty())SecureZeroMemory(guide_source.data(),guide_source.size());
        guide_source=std::move(next.source_url);tv_guide=std::move(next.guide);
        guide_feedback="EPG: "+std::to_string(tv_guide.programs.size())+" передач · "+next.updated_at+" · пропущено: "+std::to_string(tv_guide.skipped);
    }
    void import_tv_guide(){
        if(!confirm_guide_replace())return;
        auto path=file_dialog(false,L"Программа XMLTV\0*.xml;*.xmltv\0\0",nullptr);if(path.empty())return;
        try{std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Не удалось открыть XMLTV");
            std::string body(4*1024*1024+1,'\0');in.read(body.data(),static_cast<std::streamsize>(body.size()));auto n=in.gcount();
            if(in.bad()||n<0||n>4*1024*1024)throw std::runtime_error("XMLTV: не более 4 МБ");body.resize(static_cast<std::size_t>(n));
            save_tv_guide({parse_xmltv(body),{},utc_now()});
        }catch(const std::exception& e){guide_feedback=e.what();}build();
    }
    void start_guide_download(bool repeat=false){
        if(!confirm_guide_replace())return;
        auto raw=repeat?guide_source:take_gateway_input();
        try{if(raw.empty()||!Url::parse(raw).secure()||raw.find('#')!=std::string::npos)throw std::invalid_argument("HTTPS");}
        catch(...){guide_feedback="Введите конечную HTTPS-ссылку XMLTV";build();return;}
        if(tv_worker.joinable())tv_worker.join();tv_loading=tv_guide_loading=true;tv_guide_ready.reset();tv_error.clear();guide_feedback="Загрузка и проверка XMLTV…";
        tv_worker=std::jthread([this,raw=std::move(raw),window=hwnd](std::stop_token stop) mutable {
            try{auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(init))throw std::runtime_error("COM XMLTV недоступен");struct ComScope{~ComScope(){CoUninitialize();}} com;
                auto body=download_xmltv_body(raw,stop);if(stop.stop_requested())throw std::runtime_error("Загрузка отменена");tv_guide_ready=GuideCache{parse_xmltv(body),raw,utc_now()};}
            catch(const std::exception& e){tv_error=e.what();}
            if(!raw.empty())SecureZeroMemory(raw.data(),raw.size());PostMessageW(window,tv_message,0,0);
        });build();
    }
    void start_tv_download(){
        if(!confirm_tv_replace())return;
        auto raw=take_gateway_input();try{if(!Url::parse(raw).secure()||raw.find('#')!=std::string::npos)throw std::invalid_argument("HTTPS");}catch(...){tv_feedback="Введите конечную HTTPS-ссылку списка";build();return;}
        if(tv_worker.joinable())tv_worker.join();tv_loading=true;tv_guide_loading=false;tv_ready.reset();tv_error.clear();tv_feedback="Загрузка списка…";
        tv_worker=std::jthread([this,raw=std::move(raw),window=hwnd](std::stop_token stop) mutable {
            try{tv_ready=download_iptv_playlist(raw,stop);}catch(const std::exception& e){tv_error=e.what();}
            if(!raw.empty())SecureZeroMemory(raw.data(),raw.size());PostMessageW(window,tv_message,0,0);
        });build();
    }
    void finish_tv_download(){
        if(tv_worker.joinable())tv_worker.join();tv_loading=false;
        auto& feedback=tv_guide_loading?guide_feedback:tv_feedback;
        try{if(tv_worker.get_stop_token().stop_requested())feedback="Загрузка отменена";else if(tv_guide_loading&&tv_guide_ready)save_tv_guide(std::move(*tv_guide_ready));else if(!tv_guide_loading&&tv_ready)save_tv(std::move(*tv_ready));else feedback=tv_error.empty()?"Загрузка не завершена":tv_error;}
        catch(const std::exception& e){feedback=e.what();}
        tv_guide_loading=false;tv_guide_ready.reset();tv_ready.reset();tv_error.clear();if(root==1&&state().page=="tool:channels")build();
    }
    void open_tv_url(std::string source,std::string title){
        auto uri=tv_http_source(source);
        if(!Url::parse(uri).secure()&&MessageBoxW(hwnd,L"Этот источник использует незашифрованный HTTP. Открыть выбранный канал?",L"Контур",MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        media_title=std::move(title);push("media");if(media){media->open_url(uri);refresh_media();InvalidateRect(media_surface,nullptr,FALSE);}
        if(!source.empty())SecureZeroMemory(source.data(),source.size());if(!uri.empty())SecureZeroMemory(uri.data(),uri.size());
    }
    void start_stream_probe(std::string source,std::string title={}){
        if(running||watch_busy||source_running||scan_running||subscription_running||dpi_scanning||dns_running||tv_loading||route_recovery_required||(route_busy()&&route_phase!=RouteHostPhase::ready)){MessageBoxW(hwnd,L"Дождитесь текущих сетевых задач и переключения маршрута.",L"Контур",MB_OK);return;}
        load_tv_udpxy();if(is_tv_multicast(source)&&tv_udpxy.empty()){push("tv-multicast");values()[target_id]=source;build();return;}
        auto uri=Url::parse(tv_http_source(source));if(!uri.secure()&&MessageBoxW(hwnd,L"HTTP не защищён TLS. Выполнить ограниченную проверку выбранного потока?",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        if(worker.joinable())worker.join();std::string route;{std::lock_guard lock(connection_mutex);route=(route_phase==RouteHostPhase::ready?"Системный маршрут Контур включён":"Текущий маршрут Windows")+std::string(" · ")+connection;}
        Report initial;initial.title=title.starts_with("Архив ·")?"Проверка архива":"Проверка медиапотока";initial.target=redact_url(uri.string());initial.route=route;initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}++report_generation;running=true;done=false;
        worker=std::jthread([this,uri=std::move(uri),title=std::move(title),route=std::move(route),initial](std::stop_token stop) mutable {
            Report result=initial;
            try{
                auto sample=probe_stream(uri,route,stop);result.finished=utc_now();result.state=sample.state==StreamProbeState::cancelled?TaskState::cancelled:
                    (sample.state==StreamProbeState::sample||sample.state==StreamProbeState::manifest||sample.state==StreamProbeState::encrypted||sample.state==StreamProbeState::auth||sample.state==StreamProbeState::denied)?TaskState::completed:TaskState::failed;
                if(sample.state==StreamProbeState::sample)result.result="stream_sample";else if(sample.state==StreamProbeState::manifest)result.result="stream_manifest";else if(sample.state==StreamProbeState::encrypted)result.result="stream_encrypted";else if(sample.state==StreamProbeState::auth||sample.state==StreamProbeState::denied)result.result="stream_denied";else result.result="stream_unavailable";
                const auto good=sample.state==StreamProbeState::sample?"ok":sample.state==StreamProbeState::manifest||sample.state==StreamProbeState::encrypted?"warning":"error";
                result.facts.push_back({"Результат",good,stream_probe_state_name(sample.state)+": "+sample.detail,sample.start_ms});
                if(!title.empty())result.facts.push_back({"Канал","info",title,0});
                if(sample.http_code)result.facts.push_back({"HTTP","info",std::to_string(sample.http_code)+" · заголовки первого ответа",sample.headers_ms});
                if(!sample.container.empty())result.facts.push_back({"Контейнер","info",sample.container,0});
                if(!sample.mime.empty())result.facts.push_back({"Тип HTTP","info",sample.mime,0});
                if(!sample.video.empty())result.facts.push_back({"Видео","info",sample.video,0});
                if(!sample.audio.empty())result.facts.push_back({"Аудио","info",sample.audio,0});
                if(!sample.resolution.empty())result.facts.push_back({"Заявленное разрешение","info",sample.resolution,0});
                if(!sample.service.empty())result.facts.push_back({"Служба MPEG-TS","info",sample.service,0});
                if(sample.variants)result.facts.push_back({"Качество","info",std::to_string(sample.variants)+" вариантов; "+std::to_string(sample.bitrate_kbps)+" кбит/с заявлено",0});
                if(sample.segments)result.facts.push_back({"Плейлист","info",std::string(sample.live?"Прямой эфир":"Запись")+" · "+std::to_string(sample.segments)+" сегментов",0});
                if(sample.bytes)result.facts.push_back({"Выборка","info",std::to_string(sample.bytes)+" Б"+(sample.speed_kbps?" · "+std::to_string(sample.speed_kbps)+" кбит/с по выборке":""),sample.read_ms});
                if(sample.encrypted)result.facts.push_back({"Защита","warning","В манифесте заявлены зашифрованные материалы. Ключи не загружались.",0});
                if(sample.slow)result.facts.push_back({"Скорость","warning","Медленная диагностика или скорость выборки ниже заявленного битрейта; не измерение декодирования.",0});
                for(const auto& step:sample.steps)result.facts.push_back({"Шаг","info",step,0});
            }catch(const std::exception& e){result.finished=utc_now();result.state=TaskState::failed;result.result="stream_unavailable";result.facts.push_back({"Результат","error",e.what(),0});}
            if(!uri.path.empty())SecureZeroMemory(uri.path.data(),uri.path.size());
            {std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });root=1;show_report(initial.id);tray();
        if(!source.empty())SecureZeroMemory(source.data(),source.size());
    }
    void select_record(std::string source,std::string title){
        auto checked=tv_http_source(source);
        if(!record_source.empty())SecureZeroMemory(record_source.data(),record_source.size());
        record_source=std::move(checked);record_title=std::move(title);push("tv-record");
        if(!source.empty())SecureZeroMemory(source.data(),source.size());
    }
    void start_record(unsigned seconds,std::uint64_t limit){
        if(running||watch_busy||source_running||scan_running||subscription_running||dpi_scanning||dns_running||tv_loading||route_recovery_required||(route_busy()&&route_phase!=RouteHostPhase::ready)){MessageBoxW(hwnd,L"Дождитесь завершения сетевых задач.",L"Контур",MB_OK);return;}
        auto uri=Url::parse(validate_stream_url(record_source));auto path=file_dialog(true,L"MPEG-TS, новый файл\0*.ts\0\0",L"ts");if(path.empty())return;
        if(std::filesystem::exists(path))throw std::invalid_argument("Выберите другое имя. Перезапись запрещена.");
        auto confirmation=L"Записать выбранный незашифрованный поток?\nИспользуйте только источник, запись которого вам разрешена.\nДлительность до "+std::to_wstring(seconds/60)+L" мин, объём до "+std::to_wstring(limit/(1024*1024))+L" МБ."+(!uri.secure()?L"\nHTTP не защищён TLS.":L"");
        if(MessageBoxW(hwnd,confirmation.c_str(),L"Контур · Запись",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        record_directory=path.parent_path();record_page=0;remember_record_directory();
        if(worker.joinable())worker.join();
        std::string route;{std::lock_guard lock(connection_mutex);route=(route_phase==RouteHostPhase::ready?"Системный маршрут Контур включён":"Текущий маршрут Windows")+std::string(" · ")+connection;}
        Report initial;initial.title="Запись телевидения";initial.target=redact_url(uri.string());initial.route=route;initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}++report_generation;running=true;done=false;
        worker=std::jthread([this,uri=std::move(uri),path=std::move(path),title=record_title,seconds,limit,initial](std::stop_token stop) mutable {
            Report result=initial;
            try{
                auto r=record_stream(uri,path,seconds,limit,stop);result.finished=utc_now();
                result.state=r.state==RecordingState::saved?TaskState::completed:r.state==RecordingState::stopped?TaskState::cancelled:TaskState::failed;
                result.result=r.state==RecordingState::saved?"record_saved":r.state==RecordingState::stopped?"record_stopped":r.state==RecordingState::partial?"record_partial":"record_failed";
                result.facts.push_back({"Запись",r.state==RecordingState::saved?"ok":r.state==RecordingState::failed?"error":"warning",r.detail,r.elapsed_ms});
                if(!title.empty())result.facts.push_back({"Канал","info",title,0});
                if(!r.file.empty())result.facts.push_back({"Файл в выбранной папке","info",utf8(r.file.filename().wstring()),0});
                if(r.bytes)result.facts.push_back({"Данные","info",std::to_string(r.bytes)+" Б · только MPEG-TS"+(r.hls?" · HLS-сегментов "+std::to_string(r.segments):""),0});
            }catch(const std::exception& e){result.finished=utc_now();result.state=TaskState::failed;result.result="record_failed";result.facts.push_back({"Запись","error",e.what(),0});}
            if(!uri.path.empty())SecureZeroMemory(uri.path.data(),uri.path.size());
            {std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });root=1;show_report(initial.id);tray();
        if(!record_source.empty())SecureZeroMemory(record_source.data(),record_source.size());record_source.clear();
    }
    float record_view(float w){
        label("Запись · "+record_title,0,8,w,40,21,true);
        label("MPEG-TS по HTTP(S) или незашифрованный HLS-TS. Без перекодирования, ключей и переходов на другой CDN. Файл не перезаписывается.",0,52,w,84,14,false,false,palette.muted);
        label("Выберите предел записи и новый файл. Остановка доступна в отчёте задачи. При сетевом сбое сохраняется отдельный .partial.ts.",0,144,w,65,14);
        if(record_source.empty()){label("Выберите канал повторно.",0,218,w,32);return 265;}
        button("1 мин · 128 МБ",0,218,w,40,[&]{start_record(60,128ull*1024*1024);},true);
        button("5 мин · 512 МБ",0,266,w,40,[&]{start_record(300,512ull*1024*1024);});
        button("15 мин · 1 ГБ",0,314,w,40,[&]{start_record(900,1024ull*1024*1024);});
        return 375;
    }
    static bool is_tv_multicast(const std::string& source){auto scheme=trim(source).substr(0,6);for(auto& c:scheme)if(c>='A'&&c<='Z')c+=char('a'-'A');return scheme=="udp://"||scheme=="rtp://";}
    void load_tv_udpxy(){
        if(tv_udpxy_loaded)return;tv_udpxy_loaded=true;
        try{if(store){auto j=read_protected_setting(*store,"iptv-udpxy-v1");if(j.is_object()&&!j.value("url",std::string{}).empty())tv_udpxy=validate_udpxy(j.at("url").get<std::string>());}}catch(...){}
    }
    bool udpxy_onlink(const std::string& url){
        auto ip=Url::parse(url).host;if((Subnet4::ip(ip)>>24)==127)return true;
        for(const auto& scope:local_lan_scopes())if(lan_scope_contains(scope,ip))return true;return false;
    }
    std::string tv_http_source(const std::string& source){
        load_tv_udpxy();
        if(is_tv_multicast(source)){
            if(tv_udpxy.empty())throw std::invalid_argument("Откройте «Сетевое ТВ / udpxy» и задайте местный шлюз для воспроизведения или записи multicast.");
            if(!udpxy_onlink(tv_udpxy))throw std::invalid_argument("udpxy больше не находится в текущей локальной сети");
        }
        return playback_url(source,tv_udpxy);
    }
    void start_multicast(const LanScope& scope,bool range,bool rtp){
        capture();if(running||scan_running||source_running||watch_busy||dns_running||dpi_scanning||tv_loading||route_recovery_required||(route_busy()&&route_phase!=RouteHostPhase::ready)){MessageBoxW(hwnd,L"Дождитесь завершения текущих задач.",L"Контур",MB_OK);return;}
        std::vector<MulticastEndpoint> groups;
        if(range){const auto port_text=trim(values()[code_id]);unsigned port=0;auto [end,ec]=std::from_chars(port_text.data(),port_text.data()+port_text.size(),port);if(ec!=std::errc{}||end!=port_text.data()+port_text.size()||port<1024||port>65535)throw std::invalid_argument("Укажите порт 1024–65535");groups=multicast_range(values()[target_id],static_cast<unsigned short>(port),rtp);}
        else groups.push_back(parse_multicast_url(values()[target_id]));
        auto confirm=wide("Проверить "+std::to_string(groups.size())+" multicast-групп в вашей локальной сети через "+scope.name+"? Только IGMP членство и приём, без отправки UDP-данных.");
        if(MessageBoxW(hwnd,confirm.c_str(),L"Контур · Сетевое ТВ",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        if(worker.joinable())worker.join();
        Report initial;initial.title="Локальное multicast IPTV";initial.target=groups.front().string();initial.route="Физический интерфейс "+scope.name;initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}++report_generation;running=true;done=false;
        worker=std::jthread([this,scope,groups=std::move(groups),initial](std::stop_token stop){
            auto update=[this](const Fact& fact){{std::lock_guard lock(live_mutex);live.facts.push_back(fact);}PostMessageW(hwnd,progress_message,0,0);};
            auto result=diagnose_multicast(scope,groups,initial.route,stop,update);result.id=initial.id;
            {std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });root=1;show_report(initial.id);tray();
    }
    float multicast_view(float w){
        load_tv_udpxy();label("Сетевое телевидение",0,8,w,40,23,true);
        label("UDP/RTP multicast. Локальный udpxy нужен для встроенного плеера и записи. Прямой приём диагностируется на выбранном физическом интерфейсе.",0,52,w,74,14,false,false,palette.muted);
        label(tv_udpxy.empty()?"Шлюз не настроен":"Шлюз: "+tv_udpxy,0,134,w,32,15,true);
        edit(marker_id,"http://192.168.1.1:4022",0,172,w,38);
        const auto half=(w-10)/2;
        button("Сохранить udpxy",0,218,half,36,[&]{capture();auto base=validate_udpxy(values()[marker_id]);if(!udpxy_onlink(base))throw std::invalid_argument("Выберите шлюз на текущем локальном сегменте");if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно");write_protected_setting(*store,"iptv-udpxy-v1",Json{{"url",base}});tv_udpxy=base;build();},true);
        button("Отключить шлюз",half+10,218,half,36,[&]{if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно");write_protected_setting(*store,"iptv-udpxy-v1",Json{{"url",""}});tv_udpxy.clear();build();});
        label("Адрес группы или диапазон 239/8 до /27",0,264,w,36,14,true);
        edit(target_id,"udp://@239.1.2.3:5000 или 239.1.2.0/29",0,304,w,38);
        edit(code_id,"Порт диапазона (например 5000)",0,350,w,36);
        label("Выберите интерфейс. Диапазон проверяется последовательно; тайм-аут не означает блокировку.",0,395,w,50,14,false,false,palette.muted);float y=452;
        for(const auto& scope:local_lan_scopes()){
            label(scope.name+" · "+scope.source,0,y,w,32,14,true);y+=36;
            const auto third=(w-12)/3;
            button("Одна группа",0,y,third,36,[this,scope]{start_multicast(scope,false,false);},true);
            button("Маска UDP",third+6,y,third,36,[this,scope]{start_multicast(scope,true,false);});
            button("Маска RTP",2*(third+6),y,third,36,[this,scope]{start_multicast(scope,true,true);});y+=46;
        }
        return y+16;
    }
    static void clear_mask_plan(std::optional<MediaMaskPlan>& plan){if(plan){for(auto& u:plan->candidates)if(!u.path.empty())SecureZeroMemory(u.path.data(),u.path.size());plan.reset();}}
    static void clear_mask_hits(MediaMaskResult& result){for(auto& hit:result.hits)if(!hit.url.path.empty())SecureZeroMemory(hit.url.path.data(),hit.url.path.size());result={};}
    void mask_leave(){if(mask_busy){mask_discard=true;if(worker.joinable())worker.request_stop();}clear_mask_plan(mask_plan);clear_mask_hits(mask_result);mask_note.clear();}
    std::vector<std::string> mask_values(std::string text){
        std::vector<std::string> values;std::size_t p=0;while(p<=text.size()){auto e=text.find_first_of(",;\n",p);values.push_back(trim(text.substr(p,e==std::string::npos?std::string::npos:e-p)));if(values.size()>32)throw std::invalid_argument("До 32 вариантов");if(e==std::string::npos)break;p=e+1;}return values;
    }
    void make_mask(){
        if(mask_busy)return;auto pattern=take_gateway_input(target_id);clear_mask_plan(mask_plan);clear_mask_hits(mask_result);
        try{
            MediaMaskOptions options;auto range=trim(value(code_id));if(!range.empty()){auto dash=range.find('-');if(dash==std::string::npos)throw std::invalid_argument("Диапазон: 1-10");
                auto read=[](std::string text){unsigned n=0;auto [p,e]=std::from_chars(text.data(),text.data()+text.size(),n);if(e!=std::errc{}||p!=text.data()+text.size()||n>1000000)throw std::invalid_argument("Проверьте числовой диапазон");return n;};options.first=read(trim(range.substr(0,dash)));options.last=read(trim(range.substr(dash+1)));}
            auto wild=trim(value(marker_id));if(!wild.empty())options.wildcards=mask_values(wild);
            auto names=trim(value(extra_id));if(!names.empty())options.channel_names=mask_values(names);
            else{load_tv();for(const auto& channel:tv_channels){if(options.channel_names.size()>=32)break;if(!channel.name.empty()&&std::find(options.channel_names.begin(),options.channel_names.end(),channel.name)==options.channel_names.end())options.channel_names.push_back(channel.name);}}
            mask_plan=parse_media_mask(pattern,options);mask_note="Подготовлено: "+std::to_string(mask_plan->candidates.size())+" вариантов. Сервер: "+mask_plan->origin+". Запросы не отправлены.";
        }catch(const std::exception& e){mask_note=e.what();}
        if(!pattern.empty())SecureZeroMemory(pattern.data(),pattern.size());build();
    }
    void start_mask_scan(){
        capture();if(mask_busy||!mask_plan||!ownership_confirmed())return;
        if(running||watch_busy||source_running||scan_running||subscription_running||dpi_scanning||dns_running||tv_loading||route_recovery_required||(route_busy()&&route_phase!=RouteHostPhase::ready)){MessageBoxW(hwnd,L"Дождитесь текущей сетевой задачи.",L"Контур",MB_OK);return;}
        if(mask_plan->origin.starts_with("http://")&&MessageBoxW(hwnd,L"Проверить варианты по HTTP без TLS? Только один выбранный сервер.",L"Контур",MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        if(worker.joinable())worker.join();clear_mask_hits(mask_result);clear_mask_hits(mask_pending);
        auto plan=std::move(*mask_plan);mask_plan.reset();std::string route;{std::lock_guard lock(connection_mutex);route=(route_phase==RouteHostPhase::ready?"Системный маршрут Контур включён":"Текущий маршрут Windows")+std::string(" · ")+connection;}
        Report initial;initial.title="Поиск потоков по маске";initial.target=plan.origin;initial.route=route;initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}mask_busy=true;mask_discard=false;++report_generation;running=true;done=false;mask_note="Проверяются варианты одного сервера…";
        worker=std::jthread([this,plan=std::move(plan),route,initial](std::stop_token stop) mutable {
            auto report=initial;try{
                mask_pending=scan_media_mask(plan,route,stop);report.state=mask_pending.cancelled?TaskState::cancelled:TaskState::completed;report.result=mask_pending.limited?"mask_limited":mask_pending.hits.empty()?"mask_no_sample":"mask_samples";
                report.facts.push_back({"Проверено","info",std::to_string(mask_pending.checked)+"/"+std::to_string(mask_pending.requested)});
                report.facts.push_back({"Подтверждённая медиавыборка","info",std::to_string(mask_pending.hits.size())});
                report.facts.push_back({"Только манифест","info",std::to_string(mask_pending.manifest_only)});
                report.facts.push_back({"Остальные ответы","info",std::to_string(mask_pending.unavailable)});
                if(mask_pending.limited)report.facts.push_back({"Лимит","warning","Остановлено по времени или ответу 429/503."});
            }catch(...){report.state=TaskState::failed;report.result="mask_error";report.facts.push_back({"Поиск","error","Проверка не завершилась"});}
            for(auto& uri:plan.candidates)if(!uri.path.empty())SecureZeroMemory(uri.path.data(),uri.path.size());
            report.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(report);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    void finish_mask_result(){
        if(!mask_busy)return;mask_busy=false;
        if(mask_discard||state().page!="media-mask"||!IsWindowVisible(hwnd)){clear_mask_hits(mask_pending);mask_note.clear();}
        else{clear_mask_hits(mask_result);mask_result=std::move(mask_pending);mask_note="Проверено: "+std::to_string(mask_result.checked)+"/"+std::to_string(mask_result.requested)+" · подтверждено: "+std::to_string(mask_result.hits.size())+" · только манифест: "+std::to_string(mask_result.manifest_only);if(mask_result.limited)mask_note+=" · лимит/429/503";if(mask_result.cancelled)mask_note+=" · отменено";}
        mask_discard=false;
    }
    float media_mask_view(float w){
        label("Поиск по маске потока",0,8,w,36,22,true);
        label("Один разрешённый HTTP(S) сервер, до 32 вариантов пути. %d{1-10}, %02d, (live|vod), (.*), channel_name. Адрес, порт и query не перебираются.",0,50,w,96,14,false,false,palette.muted);
        auto field=widget(L"EDIT","",target_id,0,153,w,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD);
        SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(field,EM_SETLIMITTEXT,2048,0);
        SendMessageW(field,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"https://мой-сервер/live/%02d{1-10}.ts"));
        label("Диапазон %d",0,202,w,26,14,true);edit(code_id,"1-10",0,231,w,36,false,"1-10");
        label("Варианты (.*), через запятую",0,277,w,27,14,true);edit(marker_id,"live,stream,hls",0,307,w,36);
        label("Названия каналов (из своего списка, если пусто)",0,354,w,37,14,true);edit(extra_id,"News HD, Матч ТВ",0,395,w,36);
        auto consent=widget(L"BUTTON","Мне разрешено проверять этот сервер",consent_id,0,442,w,34,BS_AUTOCHECKBOX|WS_TABSTOP|BS_NOTIFY);
        SendMessageW(consent,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(consent,BM_SETCHECK,ownership_confirmed()?BST_CHECKED:BST_UNCHECKED,0);
        if(mask_busy)button("Остановить поиск",0,485,w,40,[&]{worker.request_stop();},true);
        else{button("Подготовить варианты",0,485,w,40,[&]{make_mask();},true,nullptr,4930);if(mask_plan)button("Проверить варианты",0,535,w,40,[&]{capture();if(!ownership_confirmed()){MessageBoxW(hwnd,L"Подтвердите право проверки сервера.",L"Контур",MB_OK);return;}start_mask_scan();},true,nullptr,4931);}
        auto status=label(mask_note.empty()?"Подготовка маски не отправляет запросы.":mask_note,0,586,w,85,14,true,false,palette.accent);SetWindowLongPtrW(status,GWLP_ID,4932);
        float y=682;for(std::size_t n=0;n<mask_result.hits.size();++n){const auto& hit=mask_result.hits[n];
            label("Поток "+std::to_string(n+1)+" · "+hit.sample.container+" · "+std::to_string(hit.sample.start_ms)+" мс",0,y,w,36,15,true);y+=42;
            button("Смотреть",0,y,(w-8)/2,38,[&,n]{if(n<mask_result.hits.size())open_tv_url(mask_result.hits[n].url.string(),"Найденный поток");});
            button("Записать",(w+8)/2,y,(w-8)/2,38,[&,n]{if(n<mask_result.hits.size())select_record(mask_result.hits[n].url.string(),"Найденный поток");});y+=46;
            button("Добавить в мои каналы",0,y,w,36,[&,n]{if(n>=mask_result.hits.size())return;load_tv();auto url=mask_result.hits[n].url.string();
                if(std::any_of(tv_channels.begin(),tv_channels.end(),[&](const auto& c){return c.url==url;})){mask_note="Поток уже сохранён";build();return;}
                if(tv_channels.size()>=4096)throw std::runtime_error("Список каналов заполнен");
                if(MessageBoxW(hwnd,L"Добавить подтверждённый поток к вашим каналам? Ссылка сохранится защищённо.",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
                auto next=tv_channels;next.push_back({"Найденный поток "+std::to_string(n+1),"Поиск по маске","",std::move(url),"","",0});save_tv({std::move(next),0});mask_note="Поток добавлен к вашим каналам";build();
            });y+=46;}
        return y+12;
    }
    float stream_check_view(float w){
        label("Проверка потоков",0,8,w,36,22,true);
        label("Проверка HTTP(S), HLS и MPEG-TS: код ответа, задержка и ограниченная медиавыборка. Не гарантирует декодирование кадров или звук.",0,52,w,82,14,false,false,palette.muted);
        auto field=widget(L"EDIT","",target_id,0,145,w,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD);
        SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(field,EM_SETLIMITTEXT,4096,0);
        SendMessageW(field,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"HTTP(S) или адрес локального UDP/RTP потока"));
        button("Проверить поток",0,195,w,42,[&]{start_stream_probe(take_gateway_input());},true,nullptr,4924);
        button("Из списка каналов",0,247,w,38,[&]{push("tool:channels");});
        label("Адрес запрашивается только после явного действия. Секретные параметры ссылки не включаются в историю.",0,297,w,70,13,false,false,palette.muted);return 379;
    }
    float channels_view(float w){
        load_tv();
        label("Телевидение",0,8,w,34,24,true);
        label("Ваши IPTV-списки и сетевые потоки. Импорт не запускает каналы. Адреса хранятся под DPAPI, без экспорта.",0,49,w,54,14,false,false,palette.muted);
        const float half=(w-10)/2;
        button("Локальный плеер",0,112,half,40,[&]{media_title.clear();push("media");},true);
        button("Импорт M3U из файла",half+10,112,half,40,[&]{import_tv_file();},false,nullptr,291);
        auto field=widget(L"EDIT","",target_id,0,164,w,36,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD);
        SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(field,EM_SETLIMITTEXT,4096,0);
        SendMessageW(field,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"HTTPS списка / XMLTV, HTTP(S) потока"));
        if(tv_loading)button("Отменить загрузку",0,210,w,38,[&]{tv_worker.request_stop();},true);
        else{
            const float third=(w-18)/4;button("Загрузить список",0,210,third,38,[&]{start_tv_download();},false,nullptr,292);
            button("Открыть поток",third+6,210,third,38,[&]{open_tv_url(take_gateway_input(),"Сетевой поток");},true,nullptr,293);
            button("Проверить",2*(third+6),210,third,38,[&]{start_stream_probe(take_gateway_input());});
            button("Запись",3*(third+6),210,third,38,[&]{select_record(take_gateway_input(),"Сетевой поток");});
        }
        label(tv_feedback.empty()?"Список: "+std::to_string(tv_channels.size())+" каналов":tv_feedback,0,258,w,54,14,false,false,palette.muted);
        edit(code_id,"Канал, группа или маска (*, ?)",0,322,dashboard::edit_width(w),38);
        button("Найти",w-128,322,128,38,[&]{capture();tv_page=0;build();});
        auto fold=[](std::string s){auto ws=wide(s);if(!ws.empty())CharLowerBuffW(ws.data(),static_cast<DWORD>(ws.size()));return utf8(ws);};
        auto query=fold(values()[code_id]);std::vector<std::size_t> filtered;
        for(std::size_t i=0;i<tv_channels.size();++i)if(query.empty()||(query.find_first_of("*?")!=std::string::npos?(channel_mask_matches(query,tv_channels[i].name)||channel_mask_matches(query,tv_channels[i].group)):fold(tv_channels[i].name+" "+tv_channels[i].group).find(query)!=std::string::npos))filtered.push_back(i);
        constexpr std::size_t per=12;auto pages=std::max<std::size_t>(1,(filtered.size()+per-1)/per);tv_page=std::min(tv_page,pages-1);
        button("Импорт XMLTV",0,370,half,36,[&]{import_tv_guide();},false,nullptr,295);
        button("Загрузить EPG HTTPS",half+10,370,half,36,[&]{start_guide_download();});
        float epg_y=414;if(!tv_guide.programs.empty()&&!guide_storage_failed){if(!guide_source.empty())button("Обновить EPG",0,epg_y,half,36,[&]{start_guide_download(true);});button("Очистить EPG",guide_source.empty()?0:half+10,epg_y,guide_source.empty()?w:half,36,[&]{if(!tv_loading&&MessageBoxW(hwnd,L"Удалить сохранённую программу передач и ссылку EPG?",L"Контур",MB_YESNO|MB_ICONQUESTION)==IDYES){save_tv_guide({Guide{},std::string{},utc_now()});build();}});epg_y+=42;}
        label(guide_feedback.empty()?"EPG: текущие передачи по tvg-id, сохраняется на диске":guide_feedback,0,epg_y,w,49,13,false,false,palette.muted);epg_y+=56;
        button("Мои записи",0,epg_y,half,36,[&]{push("tv-recordings");});button("Сетевое ТВ / udpxy",half+10,epg_y,half,36,[&]{push("tv-multicast");});epg_y+=42;
        label("Каналы: "+std::to_string(filtered.size())+" · "+std::to_string(tv_page+1)+"/"+std::to_string(pages),0,epg_y,w,26,15,true);
        float y=epg_y+32;const auto now=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        for(std::size_t i=tv_page*per;i<std::min(filtered.size(),(tv_page+1)*per);++i){auto index=filtered[i];const auto& c=tv_channels[index];auto current=current_program(tv_guide.programs,c.id,now);auto detail=c.group+(current?" · Сейчас: "+current->title:"");const bool has_archive=supports_archive(c);const bool has_guide=(!c.id.empty()&&!tv_guide.programs.empty())||has_archive;tile(c.name,detail,0,y,has_guide?w-224:w-144,60,[this,index]{if(index<tv_channels.size())open_tv_url(tv_channels[index].url,tv_channels[index].name);});button("Проверка",has_guide?w-216:w-136,y,78,60,[this,index]{if(index<tv_channels.size())start_stream_probe(tv_channels[index].url,tv_channels[index].name);});button("Запись",has_guide?w-132:w-54,y,54,60,[this,index]{if(index<tv_channels.size())select_record(tv_channels[index].url,tv_channels[index].name);});if(has_guide)button(has_archive?"Архив":"EPG",w-72,y,72,60,[this,index]{if(index<tv_channels.size()){guide_channel_index=index;guide_channel_id=tv_channels[index].id;guide_channel_name=tv_channels[index].name;push("tv-guide");}});y+=68;}
        if(filtered.empty()){label("Нет каналов. Добавьте свой M3U-список.",0,y,w,42);y+=48;}
        if(tv_page>0)button("Назад",0,y,half,36,[&]{--tv_page;build();});
        if(tv_page+1<pages)button("Далее",half+10,y,half,36,[&]{++tv_page;build();});y+=46;
        if(!tv_channels.empty()&&!tv_loading&&!tv_storage_failed)button("Очистить список",0,y,w,36,[&]{if(MessageBoxW(hwnd,L"Удалить сохранённый список IPTV?",L"Контур",MB_YESNO|MB_ICONQUESTION)==IDYES){save_tv(Playlist{});build();}});
        return y+56;
    }
    void remember_record_directory(){
        record_directory_loaded=true;
        try{if(store&&!store->readonly()&&local_record_directory())write_protected_setting(*store,"iptv-record-folder-v1",Json{{"path",utf8(record_directory.wstring())}});}catch(...){}
    }
    void load_record_directory(){
        if(record_directory_loaded)return;record_directory_loaded=true;
        try{if(store){auto saved=read_protected_setting(*store,"iptv-record-folder-v1");if(saved.is_object())record_directory=wide(saved.at("path").get<std::string>());}}catch(...){}
    }
    void choose_record_directory(){
        IFileOpenDialog* dialog=nullptr;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))throw std::runtime_error("Диалог папки недоступен");
        dialog->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);
        if(SUCCEEDED(dialog->Show(hwnd))){IShellItem* item=nullptr;if(SUCCEEDED(dialog->GetResult(&item))){
            PWSTR path=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){record_directory=path;record_page=0;CoTaskMemFree(path);remember_record_directory();}item->Release();}}
        dialog->Release();build();
    }
    bool local_record_directory()const{
        auto root=record_directory.root_path();
        if(root.empty())return false;auto kind=GetDriveTypeW(root.c_str());auto attrs=GetFileAttributesW(record_directory.c_str());
        return (kind==DRIVE_FIXED||kind==DRIVE_REMOVABLE)&&attrs!=INVALID_FILE_ATTRIBUTES&&(attrs&FILE_ATTRIBUTE_DIRECTORY)&&!(attrs&FILE_ATTRIBUTE_REPARSE_POINT);
    }
    float recordings_view(float w){
        load_record_directory();
        label("Мои записи",0,8,w,36,23,true);
        label("Папка, выбранная вами. Временные .recording не показываются. Файлы .partial.ts — запись с подтверждённым обрывом.",0,50,w,60,14,false,false,palette.muted);
        button("Выбрать папку записей",0,118,w,40,[&]{choose_record_directory();},true);
        if(!local_record_directory()){label("Выберите папку на локальном или съёмном диске.",0,166,w,50);return 228;}
        struct Entry{std::filesystem::path path;std::filesystem::file_time_type time;std::uintmax_t size;};
        std::vector<Entry> items;std::error_code ec;std::size_t scanned=0;
        for(std::filesystem::directory_iterator it(record_directory,ec),end;!ec&&it!=end&&scanned<2000;it.increment(ec),++scanned){
            auto path=it->path();auto attr=GetFileAttributesW(path.c_str());if(attr==INVALID_FILE_ATTRIBUTES||(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))continue;
            auto ext=path.extension().wstring();for(auto& c:ext)if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';if(ext!=L".ts")continue;
            std::error_code err;auto size=it->file_size(err);if(err)continue;auto time=it->last_write_time(err);if(err)continue;items.push_back({path,time,size});
        }
        std::sort(items.begin(),items.end(),[](const auto& a,const auto& b){return a.time>b.time;});
        auto pages=std::max<std::size_t>(1,(items.size()+11)/12);record_page=std::min(record_page,pages-1);
        label("Файлов TS: "+std::to_string(items.size())+" · "+std::to_string(record_page+1)+"/"+std::to_string(pages)+(scanned>=2000?" · первые 2000 элементов":""),0,166,w,42,14);
        float y=214;
        for(std::size_t i=record_page*12;i<std::min(items.size(),(record_page+1)*12);++i){
            auto entry=items[i];auto name=utf8(entry.path.filename().wstring());std::string detail=std::to_string(entry.size/1024)+" КБ"+(name.ends_with(".partial.ts")?" · неполная":"");
            tile(name,detail,0,y,w-88,60,[this,path=entry.path,name]{media_title=name;push("media");if(media){media->open(path);refresh_media();InvalidateRect(media_surface,nullptr,FALSE);}});
            button("Удалить",w-80,y,80,60,[this,path=entry.path]{
                if(running){MessageBoxW(hwnd,L"Сначала завершите текущую запись или проверку.",L"Контур",MB_OK);return;}
                auto attr=GetFileAttributesW(path.c_str());if(attr==INVALID_FILE_ATTRIBUTES||(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return;
                auto q=L"Удалить этот локальный файл без корзины?\n"+path.filename().wstring();
                if(MessageBoxW(hwnd,q.c_str(),L"Контур",MB_YESNO|MB_ICONWARNING)==IDYES){if(!DeleteFileW(path.c_str()))MessageBoxW(hwnd,L"Файл занят или не может быть удалён.",L"Контур",MB_OK);build();}
            });y+=68;
        }
        if(items.empty()){label("В этой папке нет записей TS.",0,y,w,40);y+=48;}
        if(record_page>0)button("Назад",0,y,(w-10)/2,36,[&]{--record_page;build();});
        if(record_page+1<pages)button("Далее",(w+10)/2,y,(w-10)/2,36,[&]{++record_page;build();});
        return y+55;
    }
    void archive_action(std::size_t index,std::int64_t start,std::int64_t end,std::string title,bool play){
        if(index>=tv_channels.size())return;const auto now=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        auto url=archive_url(tv_channels[index],start,end,now);
        if(!url){MessageBoxW(hwnd,L"Архив не описан, срок истёк или шаблон небезопасен.",L"Контур",MB_OK);return;}
        if(play)open_tv_url(*url,"Архив · "+title);else start_stream_probe(*url,"Архив · "+title);
        SecureZeroMemory(url->data(),url->size());
    }
    float channel_guide_view(float w){
        label("Программа · "+guide_channel_name,0,8,w,40,21,true);
        label("Сохранённая XMLTV · местное время Windows",0,52,w,38,13,false,false,palette.muted);
        auto stamp=[](std::int64_t value){std::time_t t=static_cast<std::time_t>(value);std::tm local{};char buffer[32]{};if(localtime_s(&local,&t)!=0||!std::strftime(buffer,sizeof(buffer),"%d.%m %H:%M",&local))return std::string("—");return std::string(buffer);};
        const auto now=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        std::vector<const TvProgram*> rows;for(const auto& p:tv_guide.programs)if(p.channel==guide_channel_id)rows.push_back(&p);
        std::stable_sort(rows.begin(),rows.end(),[](const auto* a,const auto* b){return a->start<b->start;});
        float y=100;
        if(guide_channel_index<tv_channels.size()&&tv_channels[guide_channel_index].id==guide_channel_id&&tv_channels[guide_channel_index].name==guide_channel_name&&supports_archive(tv_channels[guide_channel_index])){
            const auto index=guide_channel_index;const auto& c=tv_channels[index];
            label("Архив"+(c.catchup_days?" · до "+std::to_string(c.catchup_days)+" суток":" · срок не указан"),0,y,w,30,17,true);y+=36;
            const auto* last=last_past_program(tv_guide.programs,c.id,now);auto start=last?last->start:now-3900;auto end=last?last->end:now-3600;auto title=last?last->title:std::string("Час назад (контрольное окно)");
            if(!archive_url(c,start,end,now)){start=now-3900;end=now-3600;title="Час назад (контрольное окно)";}
            button("Проверить архив",0,y,w,36,[this,index,start,end,title]{archive_action(index,start,end,title,false);},true);y+=42;
            unsigned archive_count=0;for(auto it=rows.rbegin();it!=rows.rend()&&archive_count<20;++it){auto* p=*it;if(!archive_url(c,p->start,p->end,now))continue;
                auto begin=p->start,finish=p->end;auto name=p->title;tile(name,stamp(begin)+" – "+stamp(finish),0,y,w-164,60,[this,index,begin,finish,name]{archive_action(index,begin,finish,name,true);});
                button("Проверка",w-156,y,76,60,[this,index,begin,finish,name]{archive_action(index,begin,finish,name,false);});
                button("Смотреть",w-76,y,76,60,[this,index,begin,finish,name]{archive_action(index,begin,finish,name,true);});y+=68;++archive_count;
            }
            if(!archive_count){label("Нет прошедших передач в EPG. Можно проверить или открыть контрольное окно.",0,y,w,52,14,false,false,palette.muted);y+=58;
                button("Открыть окно архива",0,y,w,36,[this,index,start,end,title]{archive_action(index,start,end,title,true);});y+=44;}
            label("Эфир и предстоящие передачи",0,y,w,30,17,true);y+=36;
        }
        auto next=std::find_if(rows.begin(),rows.end(),[&](const auto* p){return p->end>now;});
        if(next==rows.end()&&!rows.empty()){label("Актуальных передач нет. Обновите EPG; показаны последние сохранённые.",0,y,w,52,14,false,false,palette.muted);y+=60;next=rows.size()>20?rows.end()-20:rows.begin();}
        std::size_t count=0;for(;next!=rows.end()&&count<50;++next,++count){auto* p=*next;bool live=p->start<=now&&now<p->end;panel(0,y,w,64);
            label((live?"Сейчас · ":"")+stamp(p->start)+" – "+stamp(p->end),10,y+5,w-20,23,13,true,true,live?palette.accent:palette.muted);label(p->title,10,y+28,w-20,30,16,true,true);y+=70;}
        if(rows.empty()){label("В программе нет записей с идентификатором этого канала.",0,y,w,56,14);y+=64;}
        return y+12;
    }
    bool reference_body(float w)const{RECT area{};return w>=1100&&viewport&&GetClientRect(viewport,&area)&&area.bottom/factor()>=570.f;}
    bool tall_reference_body()const{RECT area{};return viewport&&GetClientRect(viewport,&area)&&area.bottom/factor()>=725.f;}
    float overview(float w) {
        const bool wide=w>=730;const int columns=wide?4:2;const float cell=dashboard::cell(w,columns,8);
        auto sample=route_monitor.snapshot();
        std::vector<RoutingCard> cards;try{if(store)cards=routing_cards(*store);}catch(...){}
        const auto count=std::count_if(cards.begin(),cards.end(),[](const auto& c){return c.enabled;});
        const std::array<std::string,4> titles={"↓  Приём","↑  Передача","Задержка",route_phase==RouteHostPhase::ready?"Активные маршруты":"Правила настроены"};
        const std::array<std::string,4> facts={sample.active&&sample.rx_per_sec?traffic_bytes(*sample.rx_per_sec,true):"—",sample.active&&sample.tx_per_sec?traffic_bytes(*sample.tx_per_sec,true):"—","Не измерена",std::to_string(count)+" / "+std::to_string(cards.size())};
        for(int i=0;i<4;++i){const auto x=(i%columns)*(cell+8),y=6+(i/columns)*76.f;
            panel(x,y,cell,69);const bool large=reference_body(w);const float inset=large?51.f:11.f;
            if(large){auto glyph=label(" ",x+10,y+16,36,37,12,false,true,palette.accent);icon_visual(glyph,i<2?(i==0?17:18):i==2?0:2,true);if(DWORD_PTR d=0;GetWindowSubclass(glyph,skin_proc,1,&d)){auto* st=reinterpret_cast<Skin*>(d);st->nav_center=18;st->nav_scale=1.7f;st->accent_icon=true;}}
            auto tt=label(titles[i],x+inset,y+7,cell-inset-11,22,large?14.f:13.f,true,true,palette.muted);if(i==3)SetWindowLongPtrW(tt,GWLP_ID,25202);if(!large&&cell>=160)icon_visual(tt,i<2?(i==0?17:18):i==2?0:2);
            auto metric=label(facts[i],x+inset,y+31,cell-inset-11,33,large?(i<2?26.f:20.f):(i<2?20.f:17.f),true,true,(i<2&&facts[i]=="—")||i==2?palette.muted:palette.accent);
            if(i<2)SetWindowLongPtrW(metric,GWLP_ID,5350+i);
        }
        float y=wide?84.f:160.f;
        const auto layout=dashboard::split(w,0.58f,320,290);
        const float graphw=layout.first,routew=layout.two?layout.second:w,routex=layout.two?layout.second_x:0;
        const float rowh=reference_body(w)?48.f:36.f,gh=reference_body(w)?365.f:wide?267.f:225.f,routey=layout.two?y:y+gh+9;
        const auto shown=std::min<std::size_t>(cards.size(),4);
        const float rh=std::max(gh,56+static_cast<float>(shown)*rowh);
        panel(0,y,graphw,gh);section_heading("⌁  Сетевой трафик",12,y+10,graphw-24);
        label(sample.active?"Счётчики Wintun · текущий сеанс":sample.points.empty()?"Нет измерений в текущем сеансе":"Последний снимок",12,y+36,graphw-24,24,12,false,true,palette.muted);
        auto graph=widget(L"STATIC","График измеренных счётчиков туннеля",5352,12,y+62,graphw-24,gh-78,SS_NOTIFY);SetWindowSubclass(graph,route_meter_proc,7,reinterpret_cast<DWORD_PTR>(this));
        panel(routex,routey,routew,rh);section_heading("Маршрутизация сервисов",routex+12,routey+10,routew-24,5381);
        if(cards.empty())label("Нет сохранённых правил",routex+12,routey+45,routew-24,48,14,false,true,palette.muted);
        for(std::size_t i=0;i<shown;++i){const auto& c=cards[i];const float row=routey+42+i*rowh;const auto name_w=routew*.39f;
            label(c.enabled?"✓":"□",routex+8,row+3,16,24,12,true,true,c.enabled?palette.accent:palette.muted);service_glyph(c.name,routex+25,row+2,24);label(c.name,routex+52,row+3,name_w-52,26,13,true,true,c.enabled?palette.text:palette.muted);
            std::string route=mode_label(c.mode);if(c.mode==CardMode::smart_dns)route+=" · "+selected_dns_label(c.provider_id)+" · "+dns_transport_name(c.dns_transport);if(c.mode==CardMode::server)route+=" · "+selected_server_label(c.profile_id);
            auto control=dense_button("Настроить правило "+c.name,route+" ▾",routex+name_w,row,routew-name_w-11,reference_body(w)?36.f:29.f,[this,c]{if(!route_busy()){open_section("keys");edit_card(c);}},false,0,12);if(reference_body(w))icon_visual(control,c.mode==CardMode::smart_dns?3:c.mode==CardMode::dpi?4:c.mode==CardMode::direct?15:c.mode==CardMode::blocked?16:2);fit_text(control,route);EnableWindow(control,!route_busy());
        }
        dense_button("Настроить",cards.size()>shown?"Все правила ("+std::to_string(cards.size())+")":"Настроить правила",routex+12,routey+rh-35,routew-24,28,[&]{open_section("keys");},true);
        y=layout.two?y+std::max(rh,gh)+9:routey+rh+9;
        const float bh=reference_body(w)?205.f:166.f,part=wide?dashboard::cell(w,3,8):dashboard::cell(w,2,8);
        panel(0,y,part,bh);section_heading("Соединение",12,y+9,part-24);
        {std::lock_guard lock(connection_mutex);auto status=label((reference_body(w)?"Сеть: ":"")+connection,12,y+39,part-24,28,14,true,true);SetWindowLongPtrW(status,GWLP_ID,226);}
        label((reference_body(w)?"Маршрут: ":"")+route_status_text(),12,y+71,part-24,40,13,false,true,palette.accent);
        label("DNS: "+route_dns_label(),12,y+117,part-24,40,12,false,true,palette.muted);
        if(reference_body(w)){line(12,y+68,part-24,1,palette.border);line(12,y+114,part-24,1,palette.border);label("Статус маршрута относится к текущему сеансу",12,y+162,part-24,32,11,false,true,palette.muted);}
        panel(part+8,y,part,bh);section_heading("Локальный шлюз",part+20,y+9,part-24);
        label((reference_body(w)?"Статус: ":"")+dpi_status(),part+20,y+39,part-24,reference_body(w)?43.f:82.f,13,true,true);
        if(reference_body(w)){line(part+20,y+84,part-24,1,palette.border);const auto profile="Выбран: "+dpi_selected_name()+" · "+dpi_running_text();fit_text(label(profile,part+20,y+91,part-24,31,13,false,true,palette.muted),profile);}auto gateway_setup=dense_button("Локальный шлюз","Настроить шлюз",part+20,y+(reference_body(w)?135.f:125.f),part-24,reference_body(w)?43.f:29.f,[&]{open_section("dpi");});if(reference_body(w))icon_visual(gateway_setup,4);
        const float quickx=wide?2*(part+8):0,quicky=wide?y:y+bh+9,quickw=wide?part:w;
        panel(quickx,quicky,quickw,bh);section_heading("Быстрые действия",quickx+12,quicky+9,quickw-24);
        const auto qw=(quickw-30)/2;
        const float qh=reference_body(w)?53.f:35.f, qrow=quicky+40+qh+7;
        auto ping=dense_button("Пинг","Пинг",quickx+10,quicky+40,qw,qh,[&]{open_section("blocking");});
        auto dns=dense_button("DNS","DNS",quickx+16+qw,quicky+40,qw,qh,[&]{open_section("smartdns");});
        auto trace=dense_button("Трассировка","Трассировка",quickx+10,qrow,qw,qh,[&]{open_section("blocking");});
        auto speed=dense_button("Тест скорости","Тест скорости",quickx+16+qw,qrow,qw,qh,[&]{open_section("speed");});
        if(reference_body(w)){icon_visual(ping,0);icon_visual(dns,3);icon_visual(trace,5);icon_visual(speed,13);}
        y=quicky+bh+10;
        // Retain all original entry points below the approved main dashboard.
        if(w>=280){edit(target_id,"Сайт, IP, сеть или ссылка",0,y,w-177,35);button("QR",w-168,y,50,35,[&]{push("qr-scan");},false,nullptr,4920);button("Открыть",w-110,y,110,35,[&]{input_open();},true);y+=43;}
        else{edit(target_id,"Сайт, IP, сеть или ссылка",0,y,w,35);y+=40;button("QR",0,y,(w-8)/2,35,[&]{push("qr-scan");},false,nullptr,4920);button("Открыть",(w+8)/2,y,(w-8)/2,35,[&]{input_open();},true);y+=42;}
        const std::array<std::pair<const char*,const char*>,4> shortcuts={{{"Проверить сайт","audit"},{"Моя сеть","devices"},{"Найти блокировку","blocking"},{"Телевидение","channels"}}};
        const int n=wide?4:2;const float cw=dashboard::cell(w,n,8);
        for(int i=0;i<4;++i){auto item=shortcuts[i];dense_button(item.first,item.first,(i%n)*(cw+8),y+(i/n)*36,cw,32,[this,id=std::string(item.second)]{open_section(id);});}
        y+=(wide?36:72);dense_button("Локальная диагностика","Локальная диагностика",0,y,std::min(w,234.f),32,[&]{start(true);});return y+42;
    }
    float tools_dashboard(float w){
        edit(target_id,"Поиск инструмента",0,6,w*.42f,34);dense_button("Найти","Найти",w*.43f,6,w*.12f,34,[&]{capture();state().scroll=0;build();});
        const char* filters[]={"Все","Сеть","Анализ","Защита и доступ","ТВ"};const float fw=(w*.44f-16)/5;for(int i=0;i<5;++i){auto f=std::string(filters[i]);dense_button(f,i==3?"Доступ":i==4?"Медиа":f,w*.56f+i*(fw+4),6,fw,34,[this,f]{capture();state().filter=f;state().scroll=0;build();},f==state().filter,0,11);}
        struct Item{const char* title;const char* page;const char* detail="Открыть инструмент";int icon=8;};
        struct Column{const char* title;const char* detail;std::vector<Item> entries;};
        const std::vector<Column> groups={
            {"IP и подсети","Провайдеры, адреса, подсети",{{"IP / ASN / RDAP / BGP","tool:ipsearch","Адрес, ASN и маршруты",3},{"Калькулятор подсетей","tool:subnets","CIDR и маски",10},{"DB-IP","dbip","Локальная база IP",10},{"Мой IP","tool:myip","Внешний адрес",3}}},
            {"Сеть","Проверка соединений и сети",{{"Ping / Traceroute","tool:blocking","Проверка маршрута",5},{"DNS","tool:smartdns","DNS и HTTPS",3},{"Порты","tool:scanner","TCP-проверка",2},{"Тест скорости","tool:speed","Измерение передачи",0},{"Моя сеть","tool:devices","Устройства и LAN",6}}},
            {"Подключения","Сетевые клиенты",{{"SSH / SFTP","ssh","Удалённый терминал",7},{"FTP / FTPS","ftp","Передача файлов",18},{"WebDAV","webdav","Файлы по HTTP",10},{"RDP / VNC","rdp","Удалённый экран",7},{"SNMP / MQTT","tool:connections","Сетевые клиенты",6},{"SMB3","smb","Общие папки",10}}},
            {"Сайты и SEO","Аудит и мониторинг",{{"Аудит сайта","probe","HTTP и содержимое",7},{"Sitemap и ссылки","seo","Структура сайта",2},{"Мониторинг сайтов","site-monitor","Доступность сайтов",5},{"Метрики поиска","search-metrics","Данные поиска",13}}},
            {"Телевидение и медиа","IPTV, спутники, камеры",{{"IPTV","tool:channels","Каналы и потоки",7},{"EPG","tv-guide","Программа передач",9},{"Спутники","tool:satellite","Частоты и антенны",3},{"RTSP / ONVIF","onvif","Сетевые камеры",7},{"Локальный плеер","media","Локальное медиа",7}}}
        };
        const bool full=reference_body(w);const float step=full?77.f:64.f;const float col=dashboard::cell(w,5,8);float maxh=0;for(const auto& group:groups)maxh=std::max(maxh,112+static_cast<float>(group.entries.size())*step);
        for(std::size_t i=0;i<groups.size();++i){const auto& g=groups[i];const float x=i*(col+8),y=49;panel(x,y,col,maxh);
            const std::string group=i==1?"Моя сеть":i==4?"Телевидение":g.title;
            auto title=dense_button(group,i==4&&col<178?"ТВ и медиа":g.title,x+8,y+8,col-16,42,[this,group,i]{if(i==2){push("tool:connections");return;}state().group=group;push("group");},false,i==0?5395:i==4?5396:0,14);
            DWORD_PTR data=0;if(GetWindowSubclass(title,skin_proc,1,&data)){auto* st=reinterpret_cast<Skin*>(data);st->navigation=true;st->nav_icon=static_cast<int>(i==0?10:i==1?6:i==2?2:i==3?7:8);st->active_tab=true;st->flat=true;st->font=full?15.f:12.f;if(full){st->nav_scale=1.55f;st->nav_center=21.f;st->nav_text_x=41.f;}}
            label(g.detail,x+9,y+49,col-18,45,12,false,true,palette.muted);float ry=y+99;for(const auto& e:g.entries){const std::string name=e.title;tile(name=="Моя сеть"?"Устройства локальной сети":name,e.detail,x+8,ry,col-16,step-6,[this,page=std::string(e.page)]{push(page);},false,0,e.icon);ry+=step;}}
        float y=49+maxh+9;label("Остальные инструменты доступны через поиск и категории.",0,y,w,34,12,false,false,palette.muted);return y+42;
    }
    float tool_catalog(float w) {
        if(w>=730&&values()[target_id].empty()&&state().filter=="Все")return tools_dashboard(w);
        edit(target_id,"Найти инструмент: сайт, DNS, камера…",0,8,dashboard::edit_width(w),40);
        button("Найти",w-128,8,128,40,[&]{capture();state().scroll=0;build();});
        chips({"Все","Анализ","Сеть","Защита и доступ","ТВ"},w,60);
        float y=131;auto query=values()[target_id];
        auto fold=[](std::string value){auto ws=wide(value);if(!ws.empty())CharLowerBuffW(ws.data(),static_cast<DWORD>(ws.size()));return utf8(ws);};
        auto q=fold(query);bool any=false;std::size_t group_index=0;
        label(q.empty()?"Основные разделы":"Результаты поиска",0,101,w,26,18,true);
        struct Group {const char* title;const char* detail;};
        const Group groups[]={{"Сайты и SEO","Аудит, статус и скорость ответа"},{"IP и подсети","Провайдер, адреса и расчёт подсетей"},{"Моя сеть","Устройства, скорость, роутеры и камеры"},{"Защита и доступ","Маршруты, Smart DNS и проверка блокировок"},{"Телевидение","Локальное медиа, спутники и IPTV"}};
        const auto layout=dashboard::split(w,0.5f,288,288);
        for(const auto& item:groups) {
            const std::string group=item.title;std::vector<const Tool*> matches;
            for(auto& t:tools())if(t.group==group&&(state().filter=="Все"||t.category==state().filter)&&(q.empty()||fold(t.title+" "+t.group+" "+t.reason).find(q)!=std::string::npos))matches.push_back(&t);
            if(matches.empty())continue;
            any=true;
            if(q.empty()&&w>=1000){
                const float col=(w-4*8)/5,x=static_cast<float>(group_index)*(col+8);
                const float gh=std::max(210.f,96+static_cast<float>(matches.size())*50.f);
                panel(x,131,col,gh);
                button(group,x+8,138,col-16,35,[this,group]{state().group=group;push("group");},true);
                label(item.detail,x+8,177,col-16,45,12,false,true,palette.muted);
                float gy=225;for(const auto* t:matches){const auto id=t->id;button(t->title,x+8,gy,col-16,43,[this,id]{push(tool_page(id));});gy+=50;}
                ++group_index;y=std::max(y,131+gh+10);
            }else if(q.empty()) {
                const bool right=layout.two&&group_index%2==1;
                const float gy=131+static_cast<float>(layout.two?group_index/2:group_index)*81;
                tile(group,item.detail,right?layout.second_x:0,gy,right?layout.second:layout.first,70,[this,group]{state().group=group;push("group");});
                ++group_index;y=gy+81;
            }else for(auto* t:matches){const auto id=t->id;tile(t->title,tool_state_label(t->state),0,y,w,62,[this,id]{push(tool_page(id));});y+=72;}
        }
        if(!any){label("По этому запросу инструментов нет.",0,y,w,48);y+=54;}
        label("Инструмент открывается в этом же окне.",0,y,w,25,13,false,false,palette.muted);
        return y+32;
    }
    float tool_group(float w) {
        float y=8;label(state().group,0,y,w,32,22,true);y+=44;
        for(auto& t:tools())if(t.group==state().group) {
            auto id=t.id;button(t.title+" · "+tool_state_label(t.state),0,y,w,48,[this,id]{push(tool_page(id));});y+=52;
            const float reason_height=w<330?86.f:66.f;label(t.reason,12,y,w-24,reason_height,14,false,false,palette.muted);y+=reason_height+8;
        }
        return y;
    }
    float probe_form(float w) {
        const auto cols=dashboard::split(w,0.65f,345,246);
        panel(0,8,cols.first,303);
        label("Проверить сайт",16,20,cols.first-32,32,23,true,true);
        label("Адрес",16,61,cols.first-32,22,14,true,true);
        edit(target_id,"example.com или https://ваш-сайт/",16,88,cols.first-32,38);
        const auto x=dashboard::cell(cols.first-32,2,12);
        label("Код 2xx (необязательно)",16,140,x,27,13,false,true);
        label("Метка (необязательно)",28+x,140,x,27,13,false,true);
        edit(code_id,"Например 200",16,170,x,37);
        edit(marker_id,"Текст страницы",28+x,170,x,37);
        auto consent=widget(L"BUTTON","Мне разрешено проверять этот сайт",consent_id,16,215,cols.first-32,32,BS_AUTOCHECKBOX|WS_TABSTOP|BS_NOTIFY);
        SendMessageW(consent,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);
        SendMessageW(consent,BM_SETCHECK,ownership_confirmed()?BST_CHECKED:BST_UNCHECKED,0);
        button("Начать проверку",16,257,205,38,[&]{start(false);},true,nullptr,110);
        const float sx=cols.second_x, sy=cols.two?8.f:323.f;
        panel(sx,sy,cols.second,148);
        label("Что проверяется",sx+15,sy+12,cols.second-30,26,17,true,true);
        label("DNS → TCP → TLS → HTTP",sx+15,sy+48,cols.second-30,25,14,true,true,palette.accent);
        label("Текущий маршрут Windows. HTTP 403 или 429 сами по себе не доказывают блокировку.",sx+15,sy+88,cols.second-30,51,13,false,true,palette.muted);
        return (cols.two?311:471)+12;
    }

    std::vector<std::string> blocking_domains(const std::string& service){
        auto domains=service_domains(service);if(!domains.empty())return domains;
        if(service=="Telegram")return {"telegram.org","t.me","web.telegram.org"};
        if(service=="Discord")return {"discord.com","discord.gg","cdn.discordapp.com"};
        if(service=="Signal")return {"signal.org","chat.signal.org"};
        return {};
    }
    void blocking_target(const std::string& host){
        blocking_report_id=0;auto url="https://"+host;values()[target_id]=url;if(auto field=GetDlgItem(viewport,target_id))SetWindowTextW(field,wide(url).c_str());build();
    }
    void blocking_tab(const std::string& page){capture();state().page=page;state().back.clear();state().scroll=0;build();}
    void blocking_tabs(float w){
        const float third=(w-12)/3;
        button("Проверка",0,48,third,34,[&]{blocking_tab("tool:blocking");},state().page=="tool:blocking");
        button("Результаты",third+6,48,third,34,[&]{blocking_tab("blocking-results");},state().page=="blocking-results");
        button("Справка",2*(third+6),48,third,34,[&]{blocking_tab("blocking-help");},state().page=="blocking-help");
    }
    std::optional<Report> blocking_latest_report(){
        if(blocking_report_id&&running){auto r=snapshot();if(r.id==blocking_report_id&&r.title=="Диагностика блокировок")return r;}
        if(blocking_report_id)for(const auto& r:history)if(r.id==blocking_report_id&&r.title=="Диагностика блокировок")return r;
        return {};
    }
    void blocking_set_trace(bool enabled){if(running||blocking_trace_enabled==enabled)return;blocking_trace_enabled=enabled;blocking_report_id=0;build();}
    void blocking_toggle_reference(){if(running)return;blocking_reference_enabled=!blocking_reference_enabled;blocking_report_id=0;build();}
    float blocking_modes(float y,float w){
        const auto third=dashboard::cell(w,3,6);
        auto quick=dense_button(blocking_trace_enabled?"Быстрая диагностика":"Быстрая диагностика (выбрана)","Быстрая",0,y,third,31,[&]{blocking_set_trace(false);},!blocking_trace_enabled,25260);
        auto full=dense_button(blocking_trace_enabled?"Полная диагностика с ICMP (выбрана)":"Полная диагностика с ICMP","Полная + ICMP",third+6,y,third,31,[&]{blocking_set_trace(true);},blocking_trace_enabled,25261);
        auto reference=dense_button(blocking_reference_enabled?"Сравнить DNS с Cloudflare: да":"Сравнить DNS с Cloudflare: нет",blocking_reference_enabled?"✓ Сравнить DNS":"○ Сравнить DNS",2*(third+6),y,third,31,[&]{blocking_toggle_reference();},blocking_reference_enabled,25262);
        for(auto ctl:{quick,full,reference})EnableWindow(ctl,!running);
        return y+40;
    }
    float diagnostic_timing_panel(const std::optional<Report>& report,float x,float y,float w,bool current,std::int64_t common_peak=0){
        const auto timings=diagnostic_timings(report.value_or(Report{}));std::int64_t peak=common_peak;for(const auto& row:timings)if(row.samples)peak=std::max(peak,row.elapsed_ms);
        panel(x,y,w,208);section_heading("Длительность измеренных этапов",x+10,y+6,w-20);
        const auto scope=report?std::string("Измерение ")+report->started+" · "+report->target:"Нет измерений";
        auto title=label(scope,x+10,y+35,w-20,21,12,false,true,palette.muted);if(current){SetWindowLongPtrW(title,GWLP_ID,25269);DWORD_PTR style=0;if(GetWindowSubclass(title,skin_proc,1,&style))reinterpret_cast<Skin*>(style)->ellipsize=true;}else fit_text(title,scope);
        const float names=w*.43f,barw=w*.29f;
        for(int n=0;n<5;++n){const auto& row=timings[n];const auto yy=y+60+n*25;
            auto name=label(row.label,x+10,yy,names-12,22,readable_font(row.label,names-12,12.f),false,true,palette.muted);fit_text(name,row.label);
            line(x+names,yy+7,barw,7,palette.border);
            if(row.samples&&peak>0&&row.elapsed_ms>0){const float extent=std::max(1.f,barw*static_cast<float>(row.elapsed_ms)/static_cast<float>(peak));auto bar=widget(L"STATIC","",current?25280+n:next_id++,x+names,yy+7,extent,7);auto* style=new Skin;style->palette=palette;style->palette.bg=row.failed?(palette.bg>=0x808080?0x8a5a00:0xf1be58):palette.accent;style->draw_text=false;style->zoom=static_cast<float>(zoom);SetWindowSubclass(bar,skin_proc,1,reinterpret_cast<DWORD_PTR>(style));}
            const auto text=row.samples?std::to_string(row.elapsed_ms)+" мс"+(row.samples>1?" · "+std::to_string(row.samples)+" этапа":"")+(row.failed?" · ошибка":""):"—";
            auto value=label(text,x+names+barw+7,yy,w-names-barw-17,22,readable_font(text,w-names-barw-17,12.f),true,true,row.samples?palette.text:palette.muted);if(current){SetWindowLongPtrW(value,GWLP_ID,25270+n);DWORD_PTR style=0;if(GetWindowSubclass(value,skin_proc,1,&style))reinterpret_cast<Skin*>(style)->ellipsize=true;}else fit_text(value,text);
        }
        const std::string scope_note=(common_peak>0?"Общая шкала двух измерений; ":"Шкала по самому долгому этапу; ")+std::string("HTTPS send включает запрос, не отдельный TLS handshake.");
        auto note=label(scope_note,x+10,y+185,w-20,20,11,false,true,palette.muted);fit_text(note,scope_note);
        return y+216;
    }
    float blocking_dashboard(float w){
        const bool full=reference_body(w);const auto third=(w-12)/3;float y=6;
        tab_visual(dense_button("Проверка","Проверка",0,y,third,30,[&]{blocking_tab("tool:blocking");},true),"Проверка",5,third,full?15.f:13.f);
        tab_visual(dense_button("Результаты","Результаты",third+6,y,third,30,[&]{blocking_tab("blocking-results");}),"Результаты",13,third,full?15.f:13.f);
        tab_visual(dense_button("Справка","Справка",2*(third+6),y,third,30,[&]{blocking_tab("blocking-help");}),"Справка",9,third,full?15.f:13.f);
        y+=39;panel(0,y,w,87);label("Цель (домен или IP)",12,y+7,w*.50f-12,21,12,true,true,palette.muted);
        edit(target_id,"https://example.com",12,y+29,w*.53f-12,32);
        auto check=dense_button("Проверить ресурс","▶ Запустить",w*.55f,y+29,w*.23f-5,32,[&]{start(false,true);},true);EnableWindow(check,!running);
        auto stop=dense_button("Остановить","■ Стоп",w*.79f,y+29,w*.21f-12,32,report_cancel_action(blocking_active_report_id),false,25263);EnableWindow(stop,running&&blocking_active_report_id&&snapshot().id==blocking_active_report_id);
        auto consent=widget(L"BUTTON","Проверяю публичный или разрешённый ресурс",consent_id,12,y+61,w-24,24,BS_AUTOCHECKBOX|WS_TABSTOP|BS_NOTIFY);SendMessageW(consent,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(consent,BM_SETCHECK,ownership_confirmed()?BST_CHECKED:BST_UNCHECKED,0);skin(consent,12,false,false,false,palette.panel,palette.text);DWORD_PTR check_style=0;if(GetWindowSubclass(consent,skin_proc,1,&check_style))reinterpret_cast<Skin*>(check_style)->checkbox=true;y+=96;
        const std::array<std::string,10> services={"ChatGPT","Claude","Gemini","Grok","Copilot","YouTube","RuTube","Telegram","Discord","Signal"};
        const float sw=dashboard::cell(w,5,6);for(int i=0;i<10;++i){auto svc=services[i];dense_button(svc,svc,(i%5)*(sw+6),y+(i/5)*32,sw,28,[this,svc]{blocking_service=svc;auto domains=blocking_domains(svc);if(!domains.empty())blocking_target(domains.front());},blocking_service==svc);}y+=69;
        if(!blocking_service.empty()){const auto domains=blocking_domains(blocking_service);const float dw=dashboard::cell(w,3,6);int j=0;for(const auto& host:domains){dense_button(host,host,(j%3)*(dw+6),y+(j/3)*31,dw,27,[this,host]{blocking_target(host);},false,0,12);++j;}y+=((j+2)/3)*31+3;}
        const auto half=(w-8)/2;
        y=blocking_modes(y,w);const auto latest=blocking_latest_report();
        const std::array<std::string,4> stages={"DNS","TCP","TLS","HTTP"};const float cw=dashboard::cell(w,4,8);
        for(int i=0;i<4;++i){const auto x=i*(cw+8);panel(x,y,cw,full?170.f:112.f);
            if(full){auto glyph=label(" ",x+11,y+8,37,37,12,false,true,palette.accent);icon_visual(glyph,i==0?3:i==1?2:i==2?4:7,true);if(DWORD_PTR d=0;GetWindowSubclass(glyph,skin_proc,1,&d)){auto* st=reinterpret_cast<Skin*>(d);st->nav_center=18.f;st->nav_scale=1.5f;st->accent_icon=true;}auto title=label(stages[i],x+55,y+11,cw-67,32,19,true,true);if(i==0)SetWindowLongPtrW(title,GWLP_ID,5389);}else section_heading(stages[i],x+10,y+7,cw-20,i==0?5389:0);
            std::string detail="Нет измерений",kind="Не проверено";unsigned tint=palette.muted;
            if(latest)for(const auto& f:latest->facts)if(f.stage==stages[i]){detail=f.detail;
                if(f.state=="ok"){kind=i==0?"✓ Имя разрешено":i==1?"✓ TCP установлен":i==2?"✓ TLS установлен":"✓ Проверено";tint=palette.accent;}
                else if(f.state=="not_applicable")kind="○ Не требуется";
                else if(f.state=="response"){kind=latest->result=="success"?"✓ HTTP 2xx":"! HTTP-ответ получен";tint=latest->result=="success"?palette.accent:(palette.bg>=0x808080?0x8a5a00:0xf1be58);}
                else if(f.state=="timeout"){kind="! Тайм-аут";tint=palette.bg>=0x808080?0x8a5a00:0xf1be58;}
                else if(f.state=="error"){kind="! Ошибка этапа";tint=palette.bg>=0x808080?0x8a5a00:0xf1be58;}
                else kind="Результат: "+f.state;break;}
            SetWindowLongPtrW(label(kind,x+10,y+(full?47.f:34.f),cw-20,full?32.f:25.f,full?14.f:12.f,true,true,tint),GWLP_ID,5420+i*2);auto facts=label(detail,x+10,y+(full?82.f:60.f),cw-20,full?83.f:49.f,12,false,true,palette.muted);SetWindowLongPtrW(facts,GWLP_ID,5421+i*2);full_tooltip(facts,detail);}y+=full?179.f:121.f;
        panel(0,y,half,full?190.f:132.f);section_heading("Маршрут (Traceroute)",12,y+8,half-24,5390);std::vector<std::string> hops;if(latest)for(const auto& f:latest->facts)if(f.stage=="Trace"||f.stage=="Traceroute")hops.push_back(f.detail+((f.state=="hop"||f.state=="reached")?" · "+std::to_string(f.elapsed_ms)+" мс":""));std::string route,all_hops;const std::size_t limit=full?4:2;for(std::size_t i=0;i<hops.size();++i){if(i<limit)route+=(route.empty()?"":"\r\n")+hops[i];all_hops+=(all_hops.empty()?"":"\r\n")+hops[i];}if(hops.size()>limit)route+="\r\n+"+std::to_string(hops.size()-limit)+" переходов в отчёте";if(route.empty())route="Нет измерений";auto trace_ctl=label(route,12,y+38,half-24,full?144.f:84.f,12,false,true,palette.muted);SetWindowLongPtrW(trace_ctl,GWLP_ID,5428);full_tooltip(trace_ctl,all_hops.empty()?route:all_hops);
        panel(half+8,y,half,full?190.f:132.f);section_heading("Задержка (Ping)",half+20,y+8,half-24);std::string ping="Нет измерений";std::optional<std::int64_t> latency;if(latest)for(const auto& f:latest->facts)if(f.stage=="Ping"){ping=f.detail;if(f.state=="ok")latency=f.elapsed_ms;break;}auto ping_ctl=label(ping,half+20,y+38,half-24,full?71.f:84.f,12,false,true,palette.muted);SetWindowLongPtrW(ping_ctl,GWLP_ID,5429);if(full){label(latency?std::to_string(*latency)+" мс":"—",half+20,y+104,half*.40f,46,27,true,true,latency?palette.accent:palette.muted);label(latency?"Минимум из двух реальных ICMP проб":"Суммарный результат проверки",half+half*.43f,y+108,half*.55f-12,62,13,false,true,palette.muted);}y+=full?199.f:141.f;
        panel(0,y,w,57);SetWindowLongPtrW(label(latest?blocking_conclusion(*latest):"Выполните проверку DNS → TCP → TLS → HTTP. Результат относится к текущей сети.",12,y+8,w-24,48,13,true,true,palette.muted),GWLP_ID,5419);y+=65;return diagnostic_timing_panel(latest,0,y,w,true);
    }
    float blocking_view(float w){
        if(w>=730)return blocking_dashboard(w);
        label("Диагностика блокировок",0,8,w,34,22,true);blocking_tabs(w);
        float y=94;
        label("Ресурс или домен",0,y,w,28,15,true);y+=33;
        edit(target_id,"https://example.com",0,y,w,38);y+=47;
        const float third=(w-12)/3;int i=0;
        for(std::string svc:{"ChatGPT","Claude","Gemini","Grok","Copilot","YouTube","RuTube","Telegram","Discord","Signal"}){
            button(svc,(i%3)*(third+6),y+(i/3)*38,third,32,[this,svc]{blocking_service=svc;auto domains=blocking_domains(svc);if(!domains.empty())blocking_target(domains.front());},blocking_service==svc);++i;
        }y+=((i+2)/3)*38+6;
        if(!blocking_service.empty()){
            label("Домены "+blocking_service+" (выберите отдельно)",0,y,w,27,13,true);y+=32;
            const float half=(w-8)/2;int n=0;
            for(const auto& host:blocking_domains(blocking_service)){button(host,(n%2)*(half+8),y+(n/2)*36,half,32,[this,host]{blocking_target(host);});++n;}y+=((n+1)/2)*36+6;
        }
        label(route_phase==RouteHostPhase::ready?"Маршрутизация включена: проверяется текущий путь":"Проверяется текущий маршрут Windows",0,y,w,40,14,true,false,palette.accent);y+=45;
        y=blocking_modes(y,w);
        label("При включении домен запрашивается у Cloudflare по HTTPS из текущей сети.",0,y,w,43,12,false,false,palette.muted);y+=49;
        auto consent=widget(L"BUTTON","Проверяю публичный или разрешённый ресурс",consent_id,0,y,w,36,BS_AUTOCHECKBOX|WS_TABSTOP|BS_NOTIFY);
        SendMessageW(consent,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(consent,BM_SETCHECK,ownership_confirmed()?BST_CHECKED:BST_UNCHECKED,0);y+=44;
        const auto half=(w-8)/2;auto go=button("Проверить ресурс",0,y,half,42,[&]{start(false,true);},true);EnableWindow(go,!running);auto stop=button("Остановить",half+8,y,half,42,report_cancel_action(blocking_active_report_id),false,nullptr,25263);EnableWindow(stop,running&&blocking_active_report_id&&snapshot().id==blocking_active_report_id);y+=51;
        const auto latest=blocking_latest_report();SetWindowLongPtrW(label(latest?blocking_conclusion(*latest):"Выполните проверку DNS → TCP → TLS → HTTP. Результат относится к текущей сети.",0,y,w,85,13,false,false,palette.muted),GWLP_ID,5419);y+=94;return diagnostic_timing_panel(latest,0,y,w,true);
    }
    float blocking_results_view(float w){
        label("Диагностика блокировок",0,8,w,34,22,true);blocking_tabs(w);float y=96;
        std::vector<Report> items;for(const auto& r:history)if(r.title=="Диагностика блокировок"&&r.state!=TaskState::running){items.push_back(r);if(items.size()>=8)break;}
        if(items.empty()){label("Пока нет сохранённых измерений. Выберите ресурс и нажмите «Проверить».",0,y,w,76,15);return y+90;}
        bool comparison_shown=false;if(items.size()>1){
            auto prior=std::find_if(items.begin()+1,items.end(),[&](const auto& r){return r.target==items[0].target;});
            if(prior!=items.end()){
                comparison_shown=true;label("Два измерения совпадающего сохранённого адреса",0,y,w,34,15,true);y+=39;
                std::int64_t common_peak=0;for(const auto& r:std::array<Report,2>{items.front(),*prior})for(const auto& t:diagnostic_timings(r))if(t.samples)common_peak=std::max(common_peak,t.elapsed_ms);
                for(const auto& r:std::array<Report,2>{items.front(),*prior}){
                    panel(0,y,w,130);label(r.started+" · "+task_result_title(r),10,y+7,w-20,30,14,true,true);
                    label(r.route+" · "+r.interface_name,10,y+39,w-20,36,12,false,true,palette.muted);
                    label(blocking_conclusion(r),10,y+77,w-20,48,12,false,true,palette.muted);y+=140;y=diagnostic_timing_panel(r,0,y,w,false,common_peak);
                }
                label("Пути и параметры URL скрыты; совпадение сохранённого адреса не доказывает одинаковую страницу. Отличие времени или маршрута не доказывает намеренную фильтрацию.",0,y,w,58,13,false,false,palette.muted);y+=67;
            }
        }
        if(!comparison_shown)y=diagnostic_timing_panel(items.front(),0,y,w,false);
        label("История измерений",0,y,w,29,17,true);y+=35;
        for(const auto& r:items){tile(r.target,task_result_title(r)+" · "+r.started,0,y,w,68,[this,id=r.id]{show_report(id);});y+=76;}
        return y+12;
    }
    float blocking_help_view(float w){
        label("Диагностика блокировок",0,8,w,34,22,true);blocking_tabs(w);float y=95;
        const std::pair<const char*,const char*> notes[]={
            {"DNS","Имя не превращается в IP. Причина может быть в резолвере, ошибке имени или фильтрации DNS."},
            {"TCP","Адрес получен, но соединение с портом не установилось. Возможны ошибка маршрута, фильтрация порта или неработающий сервер."},
            {"TLS / SNI","Если TCP проходит, а HTTPS не отправляется, возможны TLS-ошибка, SNI-фильтрация, DPI или отказ сервера. Проверка сертификата не отключается."},
            {"HTTP","403/451 — получен отказ, 429 — лимит запросов, 5xx — ошибка сервера или посредника. Это не прямое доказательство блокировки провайдером."},
            {"Пинг и трассировка","ICMP показывает ответившие переходы. Маршрутизатор может молчать, но пропускать HTTPS. Маршрут TCP может отличаться от ICMP."},
            {"Сравнение сетей","Проверьте один и тот же адрес по Wi‑Fi и другому подключению или вручную смените маршрут. Сохранённые результаты доступны во вкладке «Результаты»."}
        };
        for(auto& [title,body]:notes){panel(0,y,w,110);label(title,12,y+7,w-24,27,17,true,true);label(body,12,y+38,w-24,67,14,false,true,palette.muted);y+=120;}
        return y+10;
    }

    std::vector<SiteWatch> watches;bool watches_loaded=false,watches_bad=false,watch_busy=false,watch_cancel_requested=false,watch_return_tasks=false;std::uint64_t watch_generation=0,watch_version_counter=0,watch_edit_version=0;std::map<std::string,std::uint64_t> watch_versions;
    std::jthread watch_worker;std::optional<WatchSample> watch_result;std::optional<SiteWatch> watch_inflight;
    std::string watch_feedback,watch_selected,watch_edit_old;int watch_edit_interval=720;bool watch_edit_content=false;
    void load_watches(){
        if(watches_loaded)return;watches_loaded=true;
        try{if(store)watches=site_watches_from_json(read_protected_setting(*store,"site-watches-v1"));for(const auto& item:watches)watch_versions.emplace(item.target,++watch_version_counter);}
        catch(...){watches_bad=true;watch_feedback="Не удалось открыть защищённый список; проверки не запускаются, данные сохранены.";}
    }
    std::uint64_t watch_version(const std::string& target)const{auto it=watch_versions.find(target);return it==watch_versions.end()?0:it->second;}
    void save_watches(std::vector<SiteWatch> next,const std::string& force_version={}){
        if(!store||store->readonly()||watches_bad)throw std::runtime_error("Защищённое хранилище наблюдения недоступно");
        std::map<std::string,std::uint64_t> versions;auto counter=watch_version_counter;
        for(const auto& item:next){const auto prior=std::find_if(watches.begin(),watches.end(),[&](const auto& x){return x.target==item.target;});const auto version=watch_version(item.target);
            versions.emplace(item.target,prior!=watches.end()&&version&&item.target!=force_version&&same_watch_configuration(*prior,item)?version:++counter);}
        write_protected_setting(*store,"site-watches-v1",site_watches_json(next));watches=std::move(next);watch_versions=std::move(versions);watch_version_counter=counter;
    }
    std::optional<std::size_t> watch_index(const std::string& target)const{for(std::size_t j=0;j<watches.size();++j)if(watches[j].target==target)return j;return {};}
    static std::string watch_time_string(std::int64_t value){
        if(!value)return "Ещё не проверен";std::time_t stamp=static_cast<std::time_t>(value);std::tm tm{};if(gmtime_s(&tm,&stamp))return "Время не определено";char buf[48]{};std::strftime(buf,sizeof buf,"%d.%m.%Y %H:%M UTC",&tm);return buf;
    }
    void watch_alert(const SiteWatch& watch,const WatchSample& sample,const std::vector<WatchNotice>& notices){
        if(notices.empty()||exiting)return;auto host=Url::parse(watch.target).host;std::string body=host+": ";bool warning=false;
        for(auto notice:notices){if(body.back()!=' ')body+="; ";
            switch(notice){case WatchNotice::unavailable:body+=watch_status_label(sample.verdict);warning=true;break;case WatchNotice::recovered:body+="снова доступен";break;
            case WatchNotice::certificate:body+="сертификат: "+std::to_string(sample.cert_days.value_or(0))+" дн.";warning=true;break;case WatchNotice::content_changed:body+="статический текст изменился";break;}
        }
        if(!tray_registered)tray();if(!tray_registered)return;
        NOTIFYICONDATAW data{sizeof(data)};data.hWnd=hwnd;data.uID=1;data.uFlags=NIF_INFO;data.dwInfoFlags=warning?NIIF_WARNING:NIIF_INFO;
        wcsncpy_s(data.szInfoTitle,L"Контур · мониторинг",_TRUNCATE);auto text=wide(body);wcsncpy_s(data.szInfo,text.c_str(),_TRUNCATE);Shell_NotifyIconW(NIM_MODIFY,&data);
    }
    bool start_watch(std::size_t index,bool manual){
        load_watches();if(exiting||watches_bad||!store||store->readonly()||watch_busy||running||route_recovery_required||(route_busy()&&route_phase!=RouteHostPhase::ready)||index>=watches.size()||(!manual&&!watches[index].enabled))return false;
        if(watch_worker.joinable())watch_worker.join();auto next=watches;next[index].last_attempt=watch_now();save_watches(std::move(next));
        watch_inflight=watches[index];watch_result.reset();watch_cancel_requested=false;++watch_generation;watch_busy=true;watch_feedback="Проверка выполняется";
        watch_worker=std::jthread([this,selected=*watch_inflight](std::stop_token stop){watch_result=probe_site_watch(selected,stop);PostMessageW(hwnd,watch_message,0,0);});
        tray();return true;
    }
    void watch_tick(){
        load_watches();if(watches_bad||watches.empty()||watch_busy||running||!store||store->readonly()||route_recovery_required||(route_busy()&&route_phase!=RouteHostPhase::ready))return;
        try{auto due=next_site_watch(watches,watch_now());if(due&&start_watch(*due,false)&&((root==1&&(state().page=="site-monitor"||state().page=="watch-detail"))||(root==2&&state().page.empty()&&state().filter=="Расписание")))build();}
        catch(const std::exception& e){watch_feedback=e.what();watches_bad=true;}
    }
    void finish_watch(){
        if(watch_worker.joinable())watch_worker.join();watch_busy=false;
        try{
            if(watch_result&&watch_inflight&&!watch_cancel_requested){
                auto index=watch_index(watch_inflight->target);
                if(index&&watches[*index].enabled==watch_inflight->enabled&&watches[*index].rule.expected_code==watch_inflight->rule.expected_code&&watches[*index].rule.marker==watch_inflight->rule.marker&&watches[*index].watch_content==watch_inflight->watch_content&&watches[*index].last_attempt==watch_inflight->last_attempt){
                    auto next=watches;auto notices=record_watch_sample(next[*index],*watch_result);save_watches(std::move(next));watch_alert(watches[*index],*watch_result,notices);watch_feedback="Проверка записана";
                }
            }else watch_feedback="Проверка остановлена";
        }catch(const std::exception& e){watch_feedback=e.what();watches_bad=true;}
        watch_result.reset();watch_inflight.reset();watch_cancel_requested=false;tray();if((root==1&&(state().page=="site-monitor"||state().page=="watch-detail"))||(root==2&&state().page.empty()&&state().filter=="Расписание"))build();
    }
    void edit_watch(std::string target={},bool return_tasks=false){
        load_watches();if(watches_bad||!store||store->readonly())throw std::runtime_error("Защищённое хранилище недоступно");
        watch_return_tasks=return_tasks;watch_edit_old=target;watch_edit_version=watch_version(target);watch_edit_interval=720;watch_edit_content=false;
        auto& input=roots[1].inputs["watch-editor"];input.clear();roots[1].consents["watch-editor"]=false;
        if(auto index=watch_index(target)){auto& w=watches[*index];input[target_id]=w.target;input[code_id]=w.rule.expected_code?std::to_string(*w.rule.expected_code):"";input[marker_id]=w.rule.marker;watch_edit_interval=w.interval_minutes;watch_edit_content=w.watch_content;}
        push("watch-editor");
    }
    void apply_watch(){
        capture();if(!ownership_confirmed())throw std::runtime_error("Подтвердите разрешение владельца сайта на периодические проверки");
        if(!watch_edit_old.empty()&&(!watch_edit_version||watch_version(watch_edit_old)!=watch_edit_version))throw std::runtime_error("Настройка этого сайта изменилась. Откройте редактор заново.");
        auto target=validate_watch_target(values()[target_id]);auto rule=SiteRule::parse(values()[code_id],values()[marker_id]);
        if(auto existing=watch_index(target);existing&&target!=watch_edit_old)throw std::runtime_error("Этот сайт уже в наблюдении");
        auto next=watches;SiteWatch item;if(auto index=watch_index(watch_edit_old)){item=watches[*index];next.erase(next.begin()+*index);if(item.target!=target){item.history.clear();item.last_cert_alert_day=-1;}item.reset_baseline=true;}else item.enabled=true;
        item.target=target;item.rule=rule;item.interval_minutes=watch_edit_interval;item.watch_content=watch_edit_content;item.last_attempt=0;item.last_content_hash.clear();
        next.push_back(std::move(item));save_watches(std::move(next),target);if(watch_busy&&watch_inflight&&watch_inflight->target==watch_edit_old&&watch_worker.joinable()){watch_cancel_requested=true;watch_worker.request_stop();}
        watch_feedback="Наблюдение сохранено";if(watch_return_tasks){root=2;state().page.clear();state().filter="Расписание";watch_return_tasks=false;}else state().page="site-monitor";state().back.clear();state().scroll=0;build();watch_tick();
    }
    void toggle_watch(const std::string& target,std::uint64_t version){
        if(!version||watch_version(target)!=version)return;auto index=watch_index(target);if(!index)return;auto next=watches;next[*index].enabled=!next[*index].enabled;if(next[*index].enabled)next[*index].last_attempt=0;
        const bool paused=!next[*index].enabled;save_watches(std::move(next));if(paused&&watch_busy&&watch_inflight&&watch_inflight->target==target&&watch_worker.joinable()){watch_cancel_requested=true;watch_worker.request_stop();}
        build();if(!paused)watch_tick();
    }
    void delete_watch(const std::string& target,std::uint64_t version){
        if(!version||watch_version(target)!=version)return;
        if(MessageBoxW(hwnd,L"Удалить наблюдение и локальную историю этого сайта?",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        if(watch_version(target)!=version)throw std::runtime_error("Настройка сайта изменилась во время подтверждения.");auto index=watch_index(target);if(!index)return;auto next=watches;next.erase(next.begin()+*index);save_watches(std::move(next));
        if(watch_busy&&watch_inflight&&watch_inflight->target==target&&watch_worker.joinable()){watch_cancel_requested=true;watch_worker.request_stop();}
        state().page="site-monitor";state().back.clear();state().scroll=0;build();
    }
    bool cancel_watch_exact(const TaskRunIdentity& requested){
        if(!watch_busy||!watch_inflight||!watch_worker.joinable())return false;
        if(!stop_matching_job({TaskWorkKind::watch,watch_inflight->target,watch_generation},requested,watch_worker.get_stop_source()))return false;
        watch_cancel_requested=true;watch_feedback="Остановка выбранного наблюдения";build();return true;
    }
    void task_watch_editor(const std::string& target={},std::uint64_t version=0){
        if(!target.empty()&&(!version||watch_version(target)!=version))return;capture();root=1;state().page="site-monitor";state().back.clear();state().scroll=0;edit_watch(target,true);
    }
    void task_watch_start(const std::string& target,std::uint64_t revision){
        if(!revision||revision!=watch_version(target))return;auto index=watch_index(target);if(!index)return;
        if(!start_watch(*index,true))watch_feedback="Запуск не выполнен: другая задача, восстановление сети или недоступное хранилище";build();
    }
    void task_watch_toggle(const std::string& target,std::uint64_t revision){toggle_watch(target,revision);}
    float tasks_schedule_view(float w){
        load_watches();float y=6;const auto half=(w-8)/2;
        dense_button("Журнал задач","Журнал задач",0,y,half,33,[&]{state().filter="Все";state().scroll=0;build();},false,25292);
        auto add=dense_button("Добавить расписание сайта","Добавить расписание",half+8,y,half,33,[&]{task_watch_editor();},true,25291);EnableWindow(add,store&&!store->readonly()&&!watches_bad);y+=45;
        label("Расписание сайтов · действует в открытом Контуре или в трее",0,y,w,40,17,true);y+=45;
        label(watches_bad?"Защищённый список недоступен; задания не запускаются.":"Периодические проверки только явно разрешённых сайтов. После обычного выхода таймер не работает.",0,y,w,51,13,false,false,palette.muted);y+=58;
        if(!watch_feedback.empty()){label(watch_feedback,0,y,w,35,13,false,false,palette.muted);y+=42;}
        if(watches.empty()){label("Нет добавленных расписаний.",0,y,w,45,14,false,false,palette.muted);return y+55;}
        const bool two=w>=660;const auto now=watch_now();
        for(std::size_t n=0;n<watches.size();++n){const auto& site=watches[n];const auto target=site.target;const auto revision=watch_version(target);const bool active=watch_busy&&watch_inflight&&watch_inflight->target==target;const float h=two?143.f:180.f;
            panel(0,y,w,h);const auto name=redact_url(target);auto title=label(name,10,y+6,w-20,24,14,true,true);fit_text(title,name);
            std::string next="Пауза";if(site.enabled){const auto delta=now-site.last_attempt;next=!site.last_attempt||delta>=site.interval_minutes*60LL||delta< -86400?"Ожидает запуска":watch_time_string(site.last_attempt+site.interval_minutes*60LL);}
            const auto status=active?(watch_cancel_requested?"Остановка":"В работе"):!site.enabled?"Пауза":site.history.empty()?"Ещё не проверен":watch_status_label(site.history.front().verdict);
            label(status+" · "+std::to_string(site.interval_minutes)+" мин · следующий: "+next,10,y+34,w-20,28,12,false,true,active?palette.accent:palette.muted);
            label("Последняя попытка: "+watch_time_string(site.last_attempt),10,y+64,w-20,25,12,false,true,palette.muted);
            const int base=25300+static_cast<int>(n)*4;const float bw=dashboard::cell(w-20,two?4:2,6);const float by=y+96;
            auto run=dense_button("Проверить сайт сейчас","Проверить",10,by,bw,31,[this,target,revision]{task_watch_start(target,revision);},true,base);EnableWindow(run,!watch_busy&&!running&&store&&!store->readonly()&&!route_recovery_required);
            auto toggle=dense_button(site.enabled?"Приостановить расписание":"Возобновить расписание",site.enabled?"Пауза":"Возобновить",10+bw+6,by,bw,31,[this,target,revision]{task_watch_toggle(target,revision);},site.enabled,base+1);EnableWindow(toggle,store&&!store->readonly());
            const TaskRunIdentity identity{TaskWorkKind::watch,target,watch_generation};auto stop=dense_button("Отменить эту проверку","Стоп",two?10+2*(bw+6):10,two?by:by+37,bw,31,[this,identity]{(void)cancel_watch_exact(identity);},false,base+2);EnableWindow(stop,active&&!watch_cancel_requested);
            auto edit=dense_button("Настроить расписание","Настроить",two?10+3*(bw+6):10+bw+6,two?by:by+37,bw,31,[this,target,revision]{task_watch_editor(target,revision);},false,base+3);EnableWindow(edit,store&&!store->readonly());y+=h+8;
        }return y+6;
    }
    float site_monitor_view(float w){
        load_watches();label("Наблюдение за сайтами",0,8,w,36,22,true);
        label("Проверка доступности, HTTP-кода, метки, срока TLS и изменения статического текста. Таймер действует, пока Контур открыт или находится в трее. После обычного выхода не работает.",0,53,w,105,14,false,false,palette.muted);
        if(!watch_feedback.empty())label(watch_feedback,0,163,w,34,14,false,false,palette.accent);
        button("Добавить сайт",0,207,w,42,[&]{edit_watch();},true);
        float y=262;if(watches.empty()){label("Нет сайтов в наблюдении",0,y,w,30,15);return y+46;}
        for(const auto& site:watches){
            const auto status=site.history.empty()?"Ещё не проверен":watch_status_label(site.history.front().verdict);
            const auto prefix=site.enabled?"Включено":"Пауза";
            tile(site.target,std::string(prefix)+" · "+status+" · "+std::to_string(site.interval_minutes)+" мин",0,y,w,70,[this,target=site.target]{watch_selected=target;push("watch-detail");});y+=80;
        }return y+10;
    }
    float watch_editor_view(float w){
        label(watch_edit_old.empty()?"Новое наблюдение":"Настройка наблюдения",0,8,w,36,22,true);
        edit(target_id,"https://example.com/health",0,58,w,40);
        label("HTTP-код 2xx (пусто — любой 2xx)",0,111,w,26,14,true);edit(code_id,"200",0,142,w,38);
        label("Буквальная метка в теле (необязательно)",0,192,w,26,14,true);edit(marker_id,"Например: ready",0,223,w,38);
        label("Интервал проверки",0,277,w,26,15,true);float y=308;const float half=(w-10)/2;const int options[]={15,60,360,720,1440};const char* names[]={"15 минут","1 час","6 часов","12 часов","Сутки"};
        for(int j=0;j<5;++j){int n=options[j];button(names[j],(j%2)*(half+10),y+(j/2)*47,half,38,[this,n]{watch_edit_interval=n;build();},watch_edit_interval==n);}y+=151;
        button(watch_edit_content?"Изменение текста: ВКЛ":"Изменение текста: ВЫКЛ",0,y,w,38,[&]{watch_edit_content=!watch_edit_content;build();},watch_edit_content);y+=48;
        auto consent=widget(L"BUTTON","Мне разрешены периодические проверки этого сайта",consent_id,0,y,w,46,BS_AUTOCHECKBOX|WS_TABSTOP|BS_NOTIFY);SendMessageW(consent,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(consent,BM_SETCHECK,ownership_confirmed()?BST_CHECKED:BST_UNCHECKED,0);y+=55;
        label("Адрес и метка хранятся локально под DPAPI. Не вводите пароли или секреты. Без cookies, авторизации и внешних перенаправлений.",0,y,w,65,13,false,false,palette.muted);y+=73;
        button(watch_edit_old.empty()?"Добавить и включить":"Сохранить",0,y,w,42,[&]{apply_watch();},true);return y+58;
    }
    float watch_detail_view(float w){
        auto index=watch_index(watch_selected);if(!index){label("Наблюдение удалено",0,8,w,34,18,true);return 60;}const auto& s=watches[*index];
        label("Состояние сайта",0,8,w,35,22,true);label(s.target,0,52,w,42,15,true,false,palette.accent);
        label(s.enabled?"Наблюдение включено":"На паузе",0,99,w,30,15,true);label("Последняя попытка · "+watch_time_string(s.last_attempt),0,135,w,38,13,false,false,palette.muted);
        const float half=(w-10)/2;
        button(s.enabled?"Приостановить":"Возобновить",0,181,half,38,[this,target=s.target,revision=watch_version(s.target)]{task_watch_toggle(target,revision);},s.enabled);
        button("Настроить",half+10,181,half,38,[this,target=s.target,version=watch_version(s.target)]{if(version&&watch_version(target)==version)edit_watch(target);});
        button("Проверить сейчас",0,229,half,38,[this,target=s.target,revision=watch_version(s.target)]{task_watch_start(target,revision);},true);
        button("Удалить наблюдение",half+10,229,half,38,[this,target=s.target,version=watch_version(s.target)]{delete_watch(target,version);});
        if(watch_busy&&watch_inflight&&watch_inflight->target==s.target){const TaskRunIdentity identity{TaskWorkKind::watch,s.target,watch_generation};auto stop=button("Остановить проверку",0,277,w,38,[this,identity]{(void)cancel_watch_exact(identity);});EnableWindow(stop,!watch_cancel_requested);}
        float y=327;label("История · последние "+std::to_string(s.history.size())+" проверок",0,y,w,30,15,true);y+=37;
        for(const auto& sample:s.history){
            auto detail=(sample.http_code?"HTTP "+std::to_string(sample.http_code):"HTTP не подтверждён")+" · "+std::to_string(sample.elapsed_ms)+" мс";
            if(sample.expected_code)detail+=" · ожидался "+std::to_string(*sample.expected_code);
            if(sample.cert_days)detail+=" · TLS "+std::to_string(*sample.cert_days)+" дн.";
            if(!sample.content_hash.empty())detail+=" · текст проверен";
            panel(0,y,w,91);label(watch_status_label(sample.verdict)+" · "+watch_time_string(sample.time),10,y+8,w-20,32,14,true);label(detail+" · "+sample.detail,10,y+42,w-20,45,13,false,false,palette.muted);y+=100;
        }return y+10;
    }
    SearchMetricKind metrics_kind=SearchMetricKind::pagespeed_mobile;
    std::string metric_key()const{
        if(metrics_kind==SearchMetricKind::search_console)return "seo-gsc-token-v1";
        if(metrics_kind==SearchMetricKind::yandex)return "seo-yandex-token-v1";
        return "seo-pagespeed-key-v1";
    }
    struct MetricSecret{std::string value;~MetricSecret(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}};
    std::string take_metric_input(){
        auto c=GetDlgItem(viewport,296);if(!c)return {};
        auto n=GetWindowTextLengthW(c);std::wstring s(static_cast<std::size_t>(n)+1,0);GetWindowTextW(c,s.data(),n+1);s.resize(n);SetWindowTextW(c,L"");
        auto out=utf8(s);if(!s.empty())SecureZeroMemory(s.data(),s.size()*sizeof(wchar_t));return out;
    }
    void save_metric_secret(){
        if(!store||store->readonly())throw std::runtime_error("Защищённое хранилище недоступно");
        MetricSecret secret{take_metric_input()};if(secret.value.empty())throw std::invalid_argument("Введите новый ключ или токен");
        validate_metric_secret(metrics_kind,secret.value);
        auto data=Json(secret.value);
        try{write_protected_setting(*store,metric_key(),data);}catch(...){auto& s=data.get_ref<std::string&>();SecureZeroMemory(s.data(),s.size());throw;}
        auto& s=data.get_ref<std::string&>();SecureZeroMemory(s.data(),s.size());build();
    }
    void forget_metric_secret(){if(!store||store->readonly())return;if(MessageBoxW(hwnd,L"Удалить сохранённый ключ только для выбранного сервиса?",L"Контур",MB_YESNO|MB_ICONQUESTION)==IDYES){store->set(metric_key(),"");build();}}
    void start_search_metrics(){
        capture();if(running){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(route_busy()&&route_phase!=RouteHostPhase::ready){MessageBoxW(hwnd,L"Дождитесь завершения переключения маршрута.",L"Контур",MB_OK);return;}
        const auto kind=metrics_kind;auto target=validate_metric_target(kind,values()[target_id]);MetricSecret secret{take_metric_input()};
        if(secret.value.empty()&&store&&!store->get(metric_key()).empty()){
            auto data=read_protected_setting(*store,metric_key());if(!data.is_string())throw std::runtime_error("Не удалось прочитать защищённый ключ");
            auto& s=data.get_ref<std::string&>();secret.value=s;if(!s.empty())SecureZeroMemory(s.data(),s.size());
        }
        validate_metric_secret(kind,secret.value);
        if(worker.joinable())worker.join();
        std::string route;{std::lock_guard lock(connection_mutex);route=(route_phase==RouteHostPhase::ready?"Системный маршрут Контур включён":"Текущий маршрут Windows")+std::string(" · ")+connection;}
        Report initial;initial.title=metric_kind_name(kind);initial.target=target.starts_with("sc-domain:")?target:redact_url(target);initial.route=route;initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}++report_generation;running=true;done=false;auto id=initial.id;
        worker=std::jthread([this,kind,target=std::move(target),key=std::move(secret.value),route=std::move(route),id](std::stop_token stop) mutable {
            MetricSecret scoped{std::move(key)};auto update=[this](const Fact& f){{std::lock_guard lock(live_mutex);live.facts.push_back(f);}PostMessageW(hwnd,progress_message,0,0);};
            auto result=query_search_metrics(kind,target,scoped.value,route,native_metrics_request,stop,update);result.id=id;{std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });root=1;show_report(id);tray();
    }
    float search_metrics_view(float w){
        label("Метрики сайта",0,8,w,36,24,true);
        const float half=(w-10)/2;
        button("PageSpeed · смартфон",0,55,half,39,[&]{metrics_kind=SearchMetricKind::pagespeed_mobile;build();},metrics_kind==SearchMetricKind::pagespeed_mobile);
        button("PageSpeed · ПК",half+10,55,half,39,[&]{metrics_kind=SearchMetricKind::pagespeed_desktop;build();},metrics_kind==SearchMetricKind::pagespeed_desktop);
        button("Search Console",0,104,half,39,[&]{metrics_kind=SearchMetricKind::search_console;build();},metrics_kind==SearchMetricKind::search_console);
        button("Вебмастер · ИКС",half+10,104,half,39,[&]{metrics_kind=SearchMetricKind::yandex;build();},metrics_kind==SearchMetricKind::yandex);
        auto hint=metrics_kind==SearchMetricKind::search_console?"https://example.com/ или sc-domain:example.com":"https://example.com/";
        edit(target_id,hint,0,159,w,40);
        const bool psi=metrics_kind==SearchMetricKind::pagespeed_mobile||metrics_kind==SearchMetricKind::pagespeed_desktop;
        label(psi?"API-ключ Google (необязательно)":"OAuth-токен с правами чтения",0,214,w,28,15,true);
        auto field=widget(L"EDIT","",296,0,250,w,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD);SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(field,EM_SETLIMITTEXT,4096,0);
        bool saved=store&&!store->get(metric_key()).empty();
        auto key_status=label(saved?"Сохранён защищённо, не отображается":"Не сохранён · можно использовать разово",0,295,w,30,14,false,false,palette.muted);SetWindowLongPtrW(key_status,GWLP_ID,297);
        button("Сохранить ключ",0,333,half,38,[&]{save_metric_secret();});
        if(saved)button("Забыть ключ",half+10,333,half,38,[&]{forget_metric_secret();});
        std::string description=psi?"По нажатию URL передаётся Google для удалённого Lighthouse-аудита. Без ключа может действовать лимит. CrUX и лабораторные данные выводятся отдельно.":metrics_kind==SearchMetricKind::search_console?"Только подтверждённое свойство Google Search Console. Итоговые метрики Web за 28 дней; доступ на чтение.":"Только указанный подтверждённый HTTP/HTTPS-сайт Яндекс Вебмастера. Значения ИКС и индексации возвращает официальный API.";
        label(description,0,385,w,100,14,false,false,palette.muted);
        label("Ключ отправляется только выбранному официальному HTTPS API. DPAPI CurrentUser; в отчёт не попадает.",0,489,w,66,13,false,false,palette.muted);
        button("Запросить метрики",0,567,w,44,[&]{start_search_metrics();},true);
        float y=626;label("Последние запросы",0,y,w,26,16,true);y+=35;unsigned n=0;for(const auto& r:history)if(r.title==metric_kind_name(metrics_kind)&&r.state!=TaskState::running){tile(r.target,task_result_title(r)+" · "+r.started,0,y,w,65,[this,id=r.id]{show_report(id);});y+=73;if(++n==5)break;}return y+12;
    }
    void start_seo(){
        capture();if(running){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(route_busy()&&route_phase!=RouteHostPhase::ready){MessageBoxW(hwnd,L"Дождитесь завершения переключения маршрута.",L"Контур",MB_OK);return;}
        if(!ownership_confirmed()){MessageBoxW(hwnd,L"Подтвердите, что владелец разрешил обход сайта.",L"Контур",MB_ICONINFORMATION);return;}
        SeoCrawlOptions options;options.root=Url::parse(values()[target_id]);
        auto parse_number=[](const std::string& value,unsigned lo,unsigned hi){auto s=trim(value);if(s.empty()||s.size()>3||!std::all_of(s.begin(),s.end(),[](char c){return c>='0'&&c<='9';}))throw std::invalid_argument("Укажите допустимое число");auto n=static_cast<unsigned>(std::stoul(s));if(n<lo||n>hi)throw std::invalid_argument("Число вне допустимого диапазона");return n;};
        options.max_pages=parse_number(values()[code_id],1,100);options.max_depth=parse_number(values()[marker_id],0,5);
        if(options.root.path.find('?')!=std::string::npos||options.root.path.find('%')!=std::string::npos||!same_origin_link(options.root,options.root.string()))throw std::invalid_argument("Укажите HTTP(S) без query или кодированных путей");
        ownership_confirmed()=false;if(auto c=GetDlgItem(viewport,consent_id))SendMessageW(c,BM_SETCHECK,BST_UNCHECKED,0);
        if(worker.joinable())worker.join();{std::lock_guard lock(connection_mutex);options.route_context=(route_phase==RouteHostPhase::ready?"Системный маршрут Контур включён":"Текущий маршрут Windows")+std::string(" · ")+connection;}
        Report initial;initial.title="SEO · обход сайта";initial.target=redact_url(options.root.string());initial.route=options.route_context;initial.started=utc_now();initial.state=TaskState::running;initial.units_total=options.max_pages;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}++report_generation;running=true;done=false;auto id=initial.id;
        worker=std::jthread([this,options=std::move(options),id](std::stop_token stop){
            auto update=[this](const Fact& f){{std::lock_guard lock(live_mutex);live.facts.push_back(f);}PostMessageW(hwnd,progress_message,0,0);};
            auto result=crawl_site(options,stop,update);result.id=id;{std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });root=1;show_report(id);tray();
    }
    float seo_view(float w){
        label("SEO · аудит и обход",0,8,w,36,24,true);
        label("Проверка HTML без JavaScript, robots.txt, Title, Description, canonical, H1/H2, изображения, ссылки и дубли.",0,53,w,64,14,false,false,palette.muted);
        edit(target_id,"https://мой-сайт.ru/",0,126,w,40);
        label("Лимит страниц (1–100)",0,176,w,26,15,true);edit(code_id,"25",0,207,w,38,false,"25");
        label("Глубина (0–5; 0 — одна страница)",0,256,w,26,15,true);edit(marker_id,"3",0,287,w,38,false,"3");
        auto consent=widget(L"BUTTON","Мне разрешено обходить этот сайт",consent_id,0,337,w,37,BS_AUTOCHECKBOX|WS_TABSTOP|BS_NOTIFY);
        SendMessageW(consent,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(consent,BM_SETCHECK,ownership_confirmed()?BST_CHECKED:BST_UNCHECKED,0);
        label("Запросы только по одному origin, учитывая robots.txt; до 90 с + тайм-аут запроса. Пути страниц сохраняются в локальном отчёте: не используйте секретные ссылки.",0,383,w,84,13,false,false,palette.muted);
        button("Начать аудит",0,481,w,44,[&]{start_seo();},true);
        float y=542;label("Последние проверки",0,y,w,27,16,true);y+=34;unsigned n=0;
        for(const auto& r:history)if(r.title=="SEO · обход сайта"&&r.state!=TaskState::running){tile(r.target,task_result_title(r)+" · "+r.started,0,y,w,65,[this,id=r.id]{show_report(id);});y+=73;if(++n==5)break;}return y+12;
    }
    bool network_scope_visible(){return root==1&&(state().page=="tool:devices"||state().page=="tool:myip");}
    bool network_scope_needs_repaint(){return state().page=="tool:myip"||std::any_of(history.begin(),history.end(),[](const auto& r){return r.title=="Соседи LAN"||r.title=="Обнаружение LAN";});}
    std::string network_stamp(const std::string& value,std::uint64_t epoch,std::uint64_t generation)const noexcept{
        try{auto material=network_receipt_material(value,network_receipt_session,epoch,generation);if(material.empty())return {};std::array<unsigned char,32> bytes{};if(!sha256_bytes_win(material,bytes))return {};std::string id;for(auto v:bytes){id+="0123456789abcdef"[v>>4];id+="0123456789abcdef"[v&15];}return id;}catch(...){return {};}
    }
    bool network_ui_fresh()const{
        auto now=GetTickCount64();return network_scope_ui.observed_ms&&now>=network_scope_ui.observed_ms&&now-network_scope_ui.observed_ms<=4500&&network_scope_epoch==route_epoch.load();
    }
    void request_network_scope(){
        if(network_scope_busy||!network_scope_visible()||IsIconic(hwnd)||!IsWindowVisible(hwnd))return;
        if(network_ui_fresh()&&GetTickCount64()-network_scope_ui.observed_ms<2000)return;
        if(network_scope_worker.joinable())network_scope_worker.join();network_scope_busy=true;auto epoch=route_epoch.load();
        try{network_scope_worker=std::jthread([this,epoch](std::stop_token stop){auto sample=observe_network_scope();if(stop.stop_requested()){sample={};}{std::lock_guard lock(network_scope_mutex);network_scope_pending=std::pair{epoch,std::move(sample)};}PostMessageW(hwnd,network_scope_message,0,0);});}catch(...){network_scope_busy=false;network_scope_ui={};}
    }
    void finish_network_scope(){
        if(network_scope_worker.joinable())network_scope_worker.join();network_scope_busy=false;std::optional<std::pair<std::uint64_t,NetworkScopeSnapshot>> result;{std::lock_guard lock(network_scope_mutex);result=std::move(network_scope_pending);network_scope_pending.reset();}
        if(!result||!network_scope_visible()||!IsWindowVisible(hwnd)||IsIconic(hwnd)||result->first!=route_epoch.load())return;
        const bool changed=network_scope_epoch!=result->first||network_scope_ui.route_digest!=result->second.route_digest||network_scope_ui.lan!=result->second.lan||network_scope_ui.default_interfaces!=result->second.default_interfaces||network_scope_ui.adapters.size()!=result->second.adapters.size()||!network_scope_ui.observed_ms||
            !std::equal(network_scope_ui.adapters.begin(),network_scope_ui.adapters.end(),result->second.adapters.begin(),result->second.adapters.end(),[](const auto& a,const auto& b){return a.name==b.name&&a.addresses==b.addresses&&a.dns==b.dns&&a.gateway==b.gateway&&a.up==b.up&&a.index==b.index&&a.ipv6_index==b.ipv6_index;});
        std::string identity=result->second.route_digest;for(const auto& row:result->second.lan)identity+="|"+row.digest;
        const bool drift=network_seen&&identity!=network_last_observed;if(drift)++network_scope_generation;network_seen=true;network_last_observed=std::move(identity);
        network_scope_epoch=result->first;network_scope_ui=std::move(result->second);if((changed||drift)&&network_scope_needs_repaint())build();else if(state().page=="tool:myip"){if(auto c=GetDlgItem(viewport,25605)){const auto timestamp=wide("Локальный снимок · "+network_scope_ui.observed_when);SetWindowTextW(c,timestamp.c_str());InvalidateRect(c,nullptr,FALSE);}}
    }
    void network_scope_tick(){
        if(!network_scope_visible()){KillTimer(hwnd,network_scope_timer);network_scope_ui={};return;}
        if(!IsWindowVisible(hwnd)||IsIconic(hwnd)){network_scope_ui={};if(network_scope_worker.joinable())network_scope_worker.request_stop();return;}
        if(!network_ui_fresh()&&network_scope_ui.observed_ms){network_scope_ui={};if(network_scope_needs_repaint())build();}
        request_network_scope();
    }
    std::string current_lan_stamp(const LanScope& scope)const{return network_ui_fresh()?network_stamp(network_scope_ui.scope_digest(scope),network_scope_epoch,network_scope_generation.load()):std::string{};}
    std::string current_ip_stamp()const{return network_ui_fresh()?network_stamp(network_scope_ui.route_digest,network_scope_epoch,network_scope_generation.load()):std::string{};}
    static bool report_has_stamp(const Report& report,const std::string& stage,const std::string& stamp){
        return report.state==TaskState::completed&&!stamp.empty()&&std::any_of(report.facts.begin(),report.facts.end(),[&](const auto& f){return f.stage==stage&&f.state=="observed"&&current_network_receipt(f.detail,stamp,true,false);});
    }
    // Bounded periodic local sampling while an explicit user job runs; a detected
    // A→B→A transition stays invalid even if the final sample returns to A.
    bool same_network_scope(const NetworkScopeSnapshot& first,const NetworkScopeSnapshot& next,const std::optional<LanScope>& scope,bool all_lan)const noexcept{
        try{if(scope){auto key=lan_scope_receipt_key(*scope);return current_lan_receipt({key,first.scope_digest(*scope)},{key,next.scope_digest(*scope)},true,false);}
        if(all_lan)return !first.lan.empty()&&first.lan==next.lan;
        return current_network_receipt(first.route_digest,next.route_digest,true,false);}catch(...){return false;}
    }
    void start_ip_lookup(bool external,LookupKind family=LookupKind::ipv4){
        capture();if(running){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(route_busy()&&route_phase!=RouteHostPhase::ready){MessageBoxW(hwnd,L"Дождитесь завершения переключения маршрута.",L"Контур",MB_OK);return;}
        LookupTarget target;if(!external)target=parse_lookup_target(values()[target_id]);
        if(worker.joinable())worker.join();
        std::string route;{std::lock_guard lock(connection_mutex);route=(route_phase==RouteHostPhase::ready?"Системный маршрут Контур включён":"Текущий маршрут Windows")+std::string(" · ")+connection+" · на момент начала";}
        Report initial;initial.title=external?"Внешний IP":"Поиск IP / ASN";initial.target=external?(family==LookupKind::ipv4?"local://public-ipv4":"local://public-ipv6"):target.canonical;initial.route=route;initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}
        ++report_generation;running=true;done=false;auto id=initial.id;auto bgp=ip_bgp_enabled;const auto epoch=route_epoch.load(),generation=network_scope_generation.load();
        worker=std::jthread([this,external,family,target=std::move(target),route=std::move(route),id,bgp,epoch,generation](std::stop_token stop){
            NetworkScopeSnapshot first;if(external)first=observe_network_scope();std::atomic_bool changed{false};std::jthread observer;if(external)observer=std::jthread([this,&first,&changed,epoch](std::stop_token end){while(!end.stop_requested()){for(int i=0;i<20&&!end.stop_requested();++i)std::this_thread::sleep_for(std::chrono::milliseconds(100));if(end.stop_requested())break;if(route_epoch.load()!=epoch||!same_network_scope(first,observe_network_scope(),{},false)){if(!changed.exchange(true))++network_scope_generation;}}});
            auto update=[this](const Fact& f){{std::lock_guard lock(live_mutex);live.facts.push_back(f);}PostMessageW(hwnd,progress_message,0,0);};
            auto result=external?diagnose_external_ip(family,route,stop,update):diagnose_ip_lookup(target,bgp,route,stop,update);if(external){observer.request_stop();if(observer.joinable())observer.join();auto after=observe_network_scope();const bool same=same_network_scope(first,after,{},false);if(!same&&!changed.exchange(true))++network_scope_generation;std::string local_socket;for(const auto& fact:result.facts)if(fact.stage=="Источник сокета Windows"&&fact.state=="observed")local_socket=fact.detail;const bool bound=first.has_local_socket_source(local_socket)&&after.has_local_socket_source(local_socket);const bool stable=result.state==TaskState::completed&&!stop.stop_requested()&&!changed&&route_epoch.load()==epoch&&network_scope_generation.load()==generation&&same&&bound;auto stamp=stable?network_stamp(first.route_digest,epoch,generation):std::string{};if(!stamp.empty())result.facts.push_back({"Current route receipt","observed",stamp,0});else result.facts.push_back({"Current route receipt","unavailable","Актуальность текущего маршрута не подтверждена; результат только предыдущий",0});}result.id=id;
            {std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });
        root=1;show_report(id);tray();
    }
    static std::string dbip_source_label(const std::string& s){if(s.starts_with("official/"))return "DB-IP · "+s.substr(9);if(s.starts_with("local-file/"))return "Файл · "+s.substr(11)+" (по имени)";return "Локальный файл";}
    std::string dbip_kind_label(DbIpKind kind){return kind==DbIpKind::city?"Города и страны":"ASN и провайдеры";}
    bool dbip_exists(DbIpKind kind)const{auto path=dbip_path(directory,kind);auto a=GetFileAttributesW(path.c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));}
    void dbip_tab(const std::string& page){if(dbip_busy)return;capture();state().page=page;state().scroll=0;build();}
    void dbip_tabs(float w){
        const std::vector<std::pair<std::string,std::string>> tabs={{"База","dbip"},{"IP","dbip-ip"},{"По месту","dbip-place"},{"Провайдер","dbip-provider"}};
        const size_t cols=w<350?2:4;const float each=(w-static_cast<float>((cols-1)*8))/static_cast<float>(cols);for(size_t i=0;i<tabs.size();++i){auto page=tabs[i].second;button(tabs[i].first,static_cast<float>(i%cols)*(each+8),52+static_cast<float>(i/cols)*41,each,35,[this,page]{dbip_tab(page);},state().page==page,nullptr,4946+static_cast<int>(i));}
    }
    void start_dbip_work(const std::string& title,std::function<DbipUiResult(std::stop_token,DbIpProgress)> operation,bool query=false){
        if(dbip_busy||running||watch_busy||scan_running||source_running||subscription_running||dpi_scanning||dns_running||tv_loading||route_recovery_required||(route_busy()&&route_phase!=RouteHostPhase::ready)){MessageBoxW(hwnd,L"Дождитесь текущей задачи.",L"Контур",MB_OK);return;}
        if(worker.joinable())worker.join();dbip_pending={};dbip_pending_page=state().page;dbip_note.clear();if(query){dbip_rows.clear();dbip_results_page=dbip_pending_page;}
        {std::lock_guard lock(dbip_mutex);dbip_progress="Подготовка DB-IP…";}
        Report initial;initial.title=title;initial.target="local://db-ip";initial.route="DB-IP · "+std::string(query?"офлайн":"локальная установка или явно выбранная HTTPS-загрузка");initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}dbip_busy=true;++report_generation;running=true;done=false;
        worker=std::jthread([this,operation=std::move(operation),initial,query](std::stop_token stop)mutable{
            Report report=initial;ULONGLONG last=0;
            try{
                auto progress=[&](std::uint64_t count,const std::string& stage){auto now=GetTickCount64();if(now-last<250&&count!=0)return;last=now;{std::lock_guard lock(dbip_mutex);dbip_progress=stage+(count?" · "+std::to_string(count):"");}PostMessageW(hwnd,dbip_message,0,0);};
                dbip_pending=operation(stop,progress);report.state=TaskState::completed;report.result="dbip_completed";report.facts.push_back({"DB-IP","info",dbip_pending.note});
            }catch(const std::exception& e){dbip_pending.note=stop.stop_requested()?"Операция DB-IP отменена":std::string(e.what());report.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;report.result=stop.stop_requested()?"cancelled":"dbip_failed";report.facts.push_back({"DB-IP","warning",dbip_pending.note});}
            report.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(report);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    void finish_dbip_result(){
        if(!dbip_busy)return;dbip_busy=false;dbip_note=dbip_pending.note;if(dbip_pending_page!="dbip"){dbip_rows=std::move(dbip_pending.rows);dbip_results_page=dbip_pending_page;}else{dbip_rows.clear();dbip_results_page.clear();}
        dbip_pending={};dbip_pending_page.clear();std::lock_guard lock(dbip_mutex);dbip_progress.clear();
    }
    void dbip_import(DbIpKind kind){
        if(dbip_busy)return;if(!store||store->readonly())throw std::runtime_error("Хранилище только для чтения");auto path=file_dialog(false,L"DB-IP CSV/GZIP\0*.csv;*.csv.gz;*.gz\0\0",nullptr);if(path.empty())return;
        if(dbip_exists(kind)&&MessageBoxW(hwnd,L"Заменить локальную базу только после успешного импорта? Предыдущая сохранится при ошибке.",L"Контур · DB-IP",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        auto dir=directory;start_dbip_work("Импорт DB-IP",[dir,kind,path=std::move(path)](std::stop_token stop,DbIpProgress progress){
            auto r=install_dbip_file(dir,kind,path,stop,progress);return DbipUiResult{"Установлено диапазонов: "+std::to_string(r.rows)+" · "+dbip_source_label(r.source),{}};
        });
    }
    void dbip_download(DbIpKind kind){
        if(dbip_busy)return;if(!store||store->readonly())throw std::runtime_error("Хранилище только для чтения");
        const auto message=kind==DbIpKind::city?L"Скачать City Lite по HTTPS с download.db-ip.com? Большой файл и до 5 ГБ свободного места для установки. Предыдущая база сохранится при ошибке.":L"Скачать ASN Lite по HTTPS с download.db-ip.com? Для установки нужен 1 ГБ свободного места. Предыдущая база сохранится при ошибке.";
        if(MessageBoxW(hwnd,message,L"Контур · DB-IP",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        auto dir=directory;start_dbip_work("Обновление DB-IP",[dir,kind](std::stop_token stop,DbIpProgress progress){
            auto r=download_dbip_latest(dir,kind,stop,progress);return DbipUiResult{std::string(r.changed?"Установлено диапазонов: ":"Версия актуальна. Проверено диапазонов: ")+std::to_string(r.status.rows)+" · "+dbip_source_label(r.status.source),{}};
        });
    }
    void dbip_validate(DbIpKind kind){
        if(!dbip_exists(kind)||dbip_busy)return;auto path=dbip_path(directory,kind);
        start_dbip_work("Проверка базы DB-IP",[path,kind](std::stop_token stop,DbIpProgress progress){progress(0,"Полная проверка SQLite");auto r=dbip_status(path,kind,true,stop);return DbipUiResult{"Целостность подтверждена. Диапазонов: "+std::to_string(r.rows),{}};});
    }
    void dbip_clear(DbIpKind kind){
        if(dbip_busy||running||!dbip_exists(kind))return;if(!store||store->readonly())throw std::runtime_error("Хранилище только для чтения");
        if(MessageBoxW(hwnd,L"Удалить только выбранную локальную базу DB-IP?",L"Контур · DB-IP",MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        if(!DeleteFileW(dbip_path(directory,kind).c_str()))throw std::runtime_error("Не удалось удалить базу DB-IP");
        dbip_rows.clear();dbip_results_page.clear();dbip_note="Локальная база удалена";build();
    }
    void dbip_lookup_ui(){
        auto text=trim(value(target_id));auto key=dbip_key(text);auto dir=directory;const bool city=dbip_exists(DbIpKind::city),asn=dbip_exists(DbIpKind::asn);
        if(!city&&!asn){dbip_note="Сначала установите хотя бы одну базу DB-IP.";dbip_rows.clear();build();return;}
        start_dbip_work("Офлайн-поиск IP",[dir,key,city,asn](std::stop_token stop,DbIpProgress){
            DbipUiResult r;unsigned errors=0;for(auto kind:{DbIpKind::city,DbIpKind::asn}){if((kind==DbIpKind::city&&!city)||(kind==DbIpKind::asn&&!asn))continue;if(stop.stop_requested())throw std::runtime_error("Отменено");try{if(auto item=dbip_lookup(dbip_path(dir,kind),kind,key))r.rows.emplace_back(kind,std::move(*item));}catch(...){++errors;}}
            r.note= "Найдено диапазонов: "+std::to_string(r.rows.size())+"; ошибки чтения: "+std::to_string(errors)+". Данные приблизительные, не местоположение человека.";return r;
        },true);
    }
    void dbip_search_ui(DbIpKind kind,DbIpSearch q){
        if(!dbip_exists(kind)){dbip_note="Сначала установите нужную базу во вкладке «База».";dbip_rows.clear();build();return;}
        dbip_last_kind=kind;dbip_last_search=q;auto path=dbip_path(directory,kind);
        start_dbip_work("Офлайн-поиск диапазонов",[path,kind,q=std::move(q)](std::stop_token stop,DbIpProgress){
            DbipUiResult r;auto hits=dbip_search(path,kind,q,stop);r.note="Найдено на странице: "+std::to_string(hits.size())+" · смещение "+std::to_string(q.offset);for(auto& hit:hits)r.rows.emplace_back(kind,std::move(hit));return r;
        },true);
    }
    void dbip_copy(const DbIpRow& row){
        auto ranges=dbip_cidrs(row);std::string text;for(const auto& range:ranges){if(!text.empty())text+="\r\n";text+=range;}auto value=wide(text);
        auto memory=GlobalAlloc(GMEM_MOVEABLE,(value.size()+1)*sizeof(wchar_t));if(!memory)throw std::runtime_error("Буфер обмена недоступен");auto data=GlobalLock(memory);
        if(!data){GlobalFree(memory);throw std::runtime_error("Буфер обмена недоступен");}memcpy(data,value.c_str(),(value.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);
        bool opened=false;for(int attempt=0;attempt<8&&!opened;++attempt){opened=OpenClipboard(hwnd)!=FALSE;if(!opened&&attempt<7)Sleep(20);}
        if(!opened){GlobalFree(memory);throw std::runtime_error("Буфер обмена недоступен");}
        if(!EmptyClipboard()||!SetClipboardData(CF_UNICODETEXT,memory)){GlobalFree(memory);CloseClipboard();throw std::runtime_error("Буфер обмена недоступен");}CloseClipboard();
    }
    float dbip_view(float w){
        label("База IP · DB-IP",0,8,w,36,22,true);dbip_tabs(w);float y=w<350?139:98;
        label("Данные DB-IP Lite · db-ip.com · CC BY 4.0. Офлайн-поиск; данные геолокации приблизительные. База не включена в приложение.",0,y,w,82,13,false,false,palette.muted);y+=88;
        if(dbip_busy){
            std::string progress;{std::lock_guard lock(dbip_mutex);progress=dbip_progress;}auto ctl=label(progress,0,y,w,68,15,true,false,palette.accent);SetWindowLongPtrW(ctl,GWLP_ID,4944);y+=75;
            button("Остановить операцию DB-IP",0,y,w,40,[&]{worker.request_stop();},true);return y+54;
        }
        if(!dbip_note.empty()){auto ctl=label(dbip_note,0,y,w,68,14,true,false,palette.accent);SetWindowLongPtrW(ctl,GWLP_ID,4945);y+=76;}
        const auto half=(w-8)/2;const auto& page=state().page;
        if(page=="dbip"){
            for(auto kind:{DbIpKind::city,DbIpKind::asn}){
                bool exists=dbip_exists(kind);label(dbip_kind_label(kind),0,y,w,30,18,true);y+=36;
                std::string detail=exists?"База не прочитана":"Не установлена";if(exists)try{auto st=dbip_status(dbip_path(directory,kind),kind);detail="Диапазонов: "+std::to_string(st.rows)+" · "+dbip_source_label(st.source);}catch(...){detail="Ошибка чтения. Переустановите из файла или проверьте целостность.";}
                label(detail,0,y,w,58,14,false,false,palette.muted);y+=65;
                label(kind==DbIpKind::city?"Установка: от 4 ГБ свободного места; загрузка + установка: от 5 ГБ.":"Установка: от 768 МБ; загрузка + установка: от 1 ГБ.",0,y,w,58,13,false,false,palette.muted);y+=64;
                button(exists?"Обновить":"Скачать",0,y,half,39,[this,kind]{dbip_download(kind);},true);
                button("Из CSV / GZIP",half+8,y,half,39,[this,kind]{dbip_import(kind);},false,nullptr,kind==DbIpKind::city?4940:4941);y+=47;
                if(exists){button("Целостность",0,y,half,38,[this,kind]{dbip_validate(kind);});button("Удалить базу",half+8,y,half,38,[this,kind]{dbip_clear(kind);});y+=48;}
                y+=10;
            }return y+10;
        }
        if(page=="dbip-ip"){
            edit(target_id,"IPv4 или IPv6",0,y,w,40);y+=48;button("Найти офлайн",0,y,w,40,[&]{dbip_lookup_ui();},true,nullptr,4942);y+=50;
        }else if(page=="dbip-place"){
            label("Код страны (RU, DE, US…)",0,y,w,26,14,true);y+=30;edit(target_id,"RU",0,y,w,36);y+=44;
            label("Регион (начало названия)",0,y,w,26,14);y+=30;edit(code_id,"Rostov",0,y,w,36);y+=44;
            label("Город (начало названия)",0,y,w,26,14);y+=30;edit(marker_id,"Rostov",0,y,w,36);y+=44;
            button("Найти диапазоны",0,y,w,40,[&]{DbIpSearch q;q.country=trim(value(target_id));q.region=trim(value(code_id));q.city=trim(value(marker_id));dbip_search_ui(DbIpKind::city,q);},true);y+=50;
        }else{
            label("ASN или начало имени провайдера",0,y,w,30,14,true);y+=34;edit(target_id,"AS64496 или Provider",0,y,w,38);y+=46;
            button("Найти диапазоны",0,y,w,40,[&]{DbIpSearch q;auto text=trim(value(target_id));auto numeric=text;if(numeric.starts_with("AS")||numeric.starts_with("as"))numeric=numeric.substr(2);std::uint32_t n=0;auto [p,e]=std::from_chars(numeric.data(),numeric.data()+numeric.size(),n);if(!numeric.empty()&&p==numeric.data()+numeric.size()&&e==std::errc{}&&n)q.asn=n;else q.provider=text;dbip_search_ui(DbIpKind::asn,q);},true);y+=50;
        }
        if(dbip_results_page==page){
            if(!dbip_rows.empty())for(std::size_t i=0;i<dbip_rows.size();++i){auto& [kind,row]=dbip_rows[i];panel(0,y,w,161);
                auto summary=kind==DbIpKind::city?(row.country.empty()||row.country=="ZZ"?"Место неизвестно":row.country+" · "+row.region+" · "+row.city):(row.asn?"AS"+std::to_string(*row.asn)+" · "+row.provider:"Провайдер неизвестен");
                label(summary,10,y+8,w-20,44,15,true,true);label(row.first.text()+" — "+row.last.text(),10,y+56,w-20,42,13,false,true);
                if(row.latitude&&row.longitude)label("Прибл. "+std::to_string(*row.latitude)+", "+std::to_string(*row.longitude),10,y+100,w-20,23,12,false,true,palette.muted);
                button("Копировать CIDR",10,y+127,w-20,30,[this,i]{if(i<dbip_rows.size())dbip_copy(dbip_rows[i].second);});y+=171;
            }
            if(page!="dbip-ip"&&dbip_last_search){auto query=*dbip_last_search;auto kind=dbip_last_kind;if(query.offset>0)button("Предыдущая",0,y,half,36,[this,kind,query]()mutable{query.offset=query.offset>=query.limit?query.offset-query.limit:0;dbip_search_ui(kind,query);});if(dbip_rows.size()==query.limit&&query.offset+query.limit<=10000)button("Следующая",half+8,y,half,36,[this,kind,query]()mutable{query.offset+=query.limit;dbip_search_ui(kind,query);});y+=43;}
        }
        return y+13;
    }
    float ip_lookup_view(float w){
        label("Поиск IP / ASN",0,8,w,34,22,true);label("Публичный IPv4, IPv6 или AS номер",0,53,w,30,15,true);
        edit(target_id,"Например 1.1.1.1 или AS13335",0,88,w,40);
        label("Авторитетный реестр выбирается по IANA. Публичный адрес или ASN передаётся соответствующему региональному реестру. Локальные диапазоны не отправляются.",0,139,w,83,13,false,false,palette.muted);
        button(ip_bgp_enabled?"BGP: дополнительно проверять":"BGP: не запрашивать",0,230,w,38,[&]{ip_bgp_enabled=!ip_bgp_enabled;build();},ip_bgp_enabled);
        label("BGP: отдельное наблюдение RIPE RIS / RIPEstat для IP. Не является страной геолокации или подтверждением владельца конечного устройства.",0,276,w,70,13,false,false,palette.muted);
        button("Найти сведения",0,353,w,44,[&]{start_ip_lookup(false);},true);
        button("Локальная база DB-IP",0,405,w,38,[&]{push("dbip-ip");});
        float y=452;label("Последние запросы",0,y,w,29,16,true);y+=37;unsigned count=0;
        for(const auto& r:history)if(r.title=="Поиск IP / ASN"&&r.state!=TaskState::running){tile(r.target,task_result_title(r)+" · "+r.started,0,y,w,65,[this,id=r.id]{show_report(id);});y+=73;if(++count==5)break;}
        return y+12;
    }
    float my_ip_view(float w){
        label("Мои адреса и DNS",0,8,w,38,22,true);float y=54;
        label("Локальные интерфейсы и таблицы маршрутов читаются без внешних запросов. Публичный адрес — только явная проверка ipify текущего пути.",0,y,w,62,14,false,false,palette.muted);y+=70;
        const bool fresh=network_ui_fresh();auto observed=label(fresh?(network_scope_ui.route_digest.empty()?"Сеть наблюдается; точный профиль NLM/маршрут не подтверждён":"Наблюдение текущей сети подтверждено"):"Обновляется локальное наблюдение…",0,y,w,40,14,true,false,palette.muted);SetWindowLongPtrW(observed,GWLP_ID,25601);y+=47;
        if(fresh&&!network_scope_ui.observed_when.empty()){auto timestamp=label("Локальный снимок · "+network_scope_ui.observed_when,0,y,w,25,12,false,false,palette.muted);SetWindowLongPtrW(timestamp,GWLP_ID,25605);y+=30;}
        if(fresh)for(const auto& line:network_scope_ui.default_interfaces){label("Таблица маршрутов · "+line,0,y,w,28,13,false,false,palette.muted);y+=33;}
        if(fresh){unsigned count=0;for(const auto& adapter:network_scope_ui.adapters){if(!adapter.up||adapter.addresses.empty()||adapter.type==24)continue;if(++count>8)break;
            panel(0,y,w,98);label(adapter.name,10,y+7,w-20,22,15,true,true);auto local_ip=label("IP: "+adapter.addresses,10,y+32,w-20,22,12,false,true);if(count==1)SetWindowLongPtrW(local_ip,GWLP_ID,25602);fit_text(local_ip,adapter.addresses);
            fit_text(label("DNS: "+(adapter.dns.empty()?"—":adapter.dns),10,y+53,w-20,20,12,false,true,palette.muted),adapter.dns);
            fit_text(label("Шлюз: "+(adapter.gateway.empty()?"—":adapter.gateway),10,y+74,w-20,20,12,false,true,palette.muted),adapter.gateway);y+=106;}}
        button("Локальные адаптеры",0,y,w,40,[&]{start(true);});y+=49;
        const float half=(w-8)/2;button("Внешний IPv4",0,y,half,42,[&]{start_ip_lookup(true,LookupKind::ipv4);},true);
        button("Внешний IPv6",half+8,y,half,42,[&]{start_ip_lookup(true,LookupKind::ipv6);},true);y+=49;
        label(route_phase==RouteHostPhase::ready?"Маршрутизация Контур сейчас включена":"Используется текущий маршрут Windows",0,y,w,36,14,true,false,palette.accent);y+=41;
        label("Для сравнения вручную переключите маршрут и повторите запрос. Это не независимый обход VPN. История хранится локально; подтверждённый ранее замер не является непрерывным мониторингом.",0,y,w,75,13,false,false,palette.muted);y+=83;
        section_heading("Последние измерения",0,y,w);y+=32;unsigned count=0;const auto stamp=current_ip_stamp();
        for(const auto& r:history)if(r.title=="Внешний IP"&&r.state!=TaskState::running){
            std::string address="Нет подтверждённого адреса";for(const auto& f:r.facts)if(f.stage=="External IP")address=f.detail;
            const bool current=report_has_stamp(r,"Current route receipt",stamp);
            tile(address,(current?"На наблюдавшейся текущей сети":"Предыдущий замер · актуальность не подтверждена")+std::string(" · ")+r.started,0,y,w,76,[this,id=r.id]{show_report(id);});y+=84;if(++count==5)break;
        }
        return y+12;
    }

    enum class LanJob {neighbors,discover,ports,services};
    void start_lan_job(LanJob kind,LanScope scope={},std::string target={},std::vector<unsigned short> ports={}){
        capture();if(running){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(route_busy()&&route_phase!=RouteHostPhase::ready){MessageBoxW(hwnd,L"Дождитесь завершения переключения маршрута.",L"Контур",MB_OK);return;}
        if(kind==LanJob::discover){
            const auto network=lan_scan_subnet(scope);
            auto message=wide("Проверить собственную локальную сеть "+network.cidr()+" на интерфейсе "+scope.name+"? Отправляются только ARP-запросы в выбранной подсети.");
            if(MessageBoxW(hwnd,message.c_str(),L"Подтверждение LAN",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        }
        if(kind==LanJob::services){
            const auto network=lan_scan_subnet(scope);
            auto message=wide("Проверить объявления сервисов в собственной сети "+network.cidr()+" на интерфейсе "+scope.name+"? Только локальные UDP mDNS и WS-Discovery; никаких внешних подключений.");
            if(MessageBoxW(hwnd,message.c_str(),L"Подтверждение LAN",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        }
        if(kind==LanJob::ports){
            auto message=wide("Проверить "+std::to_string(ports.size())+" TCP-портов на "+target+"? Только localhost или разрешённая локальная сеть; без авторизации и прикладных команд.");
            if(MessageBoxW(hwnd,message.c_str(),L"Подтверждение TCP",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        }
        if(worker.joinable())worker.join();
        std::string route;{std::lock_guard lock(connection_mutex);route=(route_phase==RouteHostPhase::ready?"Системный маршрут Контур включён":"Текущий маршрут Windows")+std::string(" · ")+connection+" · на момент начала";}
        Report initial;initial.title=kind==LanJob::neighbors?"Соседи LAN":kind==LanJob::discover?"Обнаружение LAN":kind==LanJob::services?"Сервисы локальной сети":"Проверка TCP-портов";
        initial.target=kind==LanJob::neighbors?"local://neighbors":kind==LanJob::discover?"local://lan/"+scope.source:kind==LanJob::services?"local://services/"+scope.source:"local://ports/"+target;initial.route=route;initial.started=utc_now();initial.state=TaskState::running;
        if(kind==LanJob::discover)initial.units_total=lan_scan_targets(scope).size();else if(kind==LanJob::ports)initial.units_total=ports.size();else if(kind==LanJob::services)initial.units_total=2;
        persist(initial);{std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}
        ++report_generation;running=true;done=false;auto id=initial.id;const auto epoch=route_epoch.load(),generation=network_scope_generation.load();
        worker=std::jthread([this,kind,scope=std::move(scope),target=std::move(target),ports=std::move(ports),route=std::move(route),id,epoch,generation](std::stop_token stop){
            const bool observe=kind==LanJob::neighbors||kind==LanJob::discover;const bool all=kind==LanJob::neighbors;const std::optional<LanScope> exact=kind==LanJob::discover?std::optional<LanScope>{scope}:std::nullopt;
            NetworkScopeSnapshot first;if(observe)first=observe_network_scope();
            const bool known_scope=exact&&!first.scope_digest(*exact).empty();std::atomic_bool changed{false},scope_drift{false};std::stop_source lan_cancel;std::stop_callback parent_stop(stop,[&]{lan_cancel.request_stop();});
            if(exact&&!first.owns_exact_scope(*exact)){scope_drift=true;lan_cancel.request_stop();}
            std::jthread observer;if(observe)observer=std::jthread([this,&first,&changed,&scope_drift,&lan_cancel,&exact,all,epoch,known_scope](std::stop_token end){
                while(!end.stop_requested()){for(int i=0;i<20&&!end.stop_requested();++i)std::this_thread::sleep_for(std::chrono::milliseconds(100));if(end.stop_requested())break;
                    const auto next=observe_network_scope();const bool epoch_changed=route_epoch.load()!=epoch;const bool same=same_network_scope(first,next,exact,all);
                    if(epoch_changed||!same){if(!changed.exchange(true))++network_scope_generation;}
                    if(exact&&lan_observed_drift_requires_stop(known_scope,same,next.owns_exact_scope(*exact),epoch_changed)){scope_drift=true;lan_cancel.request_stop();break;}
                }
            });
            auto update=[this](const Fact& f){{std::lock_guard lock(live_mutex);live.facts.push_back(f);if(f.stage=="Port")++live.units_done;}PostMessageW(hwnd,progress_message,0,0);};
            Report result;if(kind==LanJob::neighbors)result=diagnose_neighbors(route,stop,update);else if(kind==LanJob::discover)result=discover_lan(scope,route,lan_cancel.get_token(),update);else if(kind==LanJob::services)result=diagnose_lan_services(scope,route,stop,update);else result=diagnose_ports(target,ports,route,stop,update);
            if(observe){observer.request_stop();if(observer.joinable())observer.join();const auto after=observe_network_scope();const bool same=same_network_scope(first,after,exact,all);if(!same&&!changed.exchange(true))++network_scope_generation;const bool stable=result.state==TaskState::completed&&!stop.stop_requested()&&!changed&&route_epoch.load()==epoch&&network_scope_generation.load()==generation&&same;
                if(stable){if(all){for(const auto& row:first.lan){auto stamp=network_stamp(row.digest,epoch,generation);if(!stamp.empty())result.facts.push_back({"LAN scope receipt","observed",stamp,0});}}
                    else{auto stamp=network_stamp(first.scope_digest(scope),epoch,generation);if(!stamp.empty())result.facts.push_back({"LAN scope receipt","observed",stamp,0});}}
                else result.facts.push_back({"LAN scope receipt","unavailable",scope_drift?"Выбранная локальная сеть изменилась; активное сканирование остановлено":"Локальная сеть изменилась или её идентификатор не подтверждён; только предыдущий снимок",0});
            }
            result.id=id;{std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });
        root=1;show_report(id);tray();
    }
    SpeedSettings speed_settings;std::string speed_server_id="cf",speed_custom_down,speed_custom_up;bool speed_loaded=false;
    void load_speed_settings(){
        if(speed_loaded)return;speed_loaded=true;if(!store)return;
        try{auto raw=store->get("speed-settings-v1");if(raw.empty())return;auto j=Json::parse(raw);SpeedSettings s;
            s.automatic=j.value("automatic",true);s.do_ping=j.value("ping",true);s.do_down=j.value("down",true);s.do_up=j.value("up",true);s.loaded_ping=j.value("loaded",true);
            s.seconds=j.value("seconds",10u);s.threads=j.value("threads",4u);s.pings=j.value("pings",10u);s.cap_mib=j.value("cap",32u);s.unit=j.value("unit",std::string("mbps"));validate_speed_settings(s);
            auto id=j.value("id",std::string("cf"));auto down=j.value("custom_down",std::string{}),up=j.value("custom_up",std::string{});
            if(id=="custom"){(void)custom_speed_server(down,up);}else if(std::none_of(speed_servers().begin(),speed_servers().end(),[&](const SpeedServer& server){return server.id==id;}))return;
            speed_settings=s;speed_server_id=id;speed_custom_down=std::move(down);speed_custom_up=std::move(up);
        }catch(...){}
    }
    void store_speed_settings(){
        if(!store||store->readonly())return;
        validate_speed_settings(speed_settings);store->set("speed-settings-v1",Json({{"automatic",speed_settings.automatic},{"ping",speed_settings.do_ping},{"down",speed_settings.do_down},{"up",speed_settings.do_up},{"loaded",speed_settings.loaded_ping},{"seconds",speed_settings.seconds},{"threads",speed_settings.threads},{"pings",speed_settings.pings},{"cap",speed_settings.cap_mib},{"unit",speed_settings.unit},{"id",speed_server_id},{"custom_down",speed_custom_down},{"custom_up",speed_custom_up}}).dump());
    }
    std::string speed_server_label()const{
        if(speed_settings.automatic)return "Автоподбор · 16 серверов";
        if(speed_server_id=="custom")return "Свой HTTPS-сервер";
        for(const auto& s:speed_servers())if(s.id==speed_server_id)return s.name+" · "+s.place;return "Не выбран";
    }
    void start_speed(){
        capture();load_speed_settings();
        if(running||watch_busy||source_running||scan_running||subscription_running||dpi_scanning||dns_running||tv_loading||route_recovery_required||(route_busy()&&route_phase!=RouteHostPhase::ready)){MessageBoxW(hwnd,L"Дождитесь текущих сетевых задач и переключения маршрута.",L"Контур",MB_OK);return;}
        validate_speed_settings(speed_settings);if(!speed_settings.automatic&&speed_server_id=="custom")(void)custom_speed_server(speed_custom_down,speed_custom_up);
        store_speed_settings();if(worker.joinable())worker.join();
        std::string route;{std::lock_guard lock(connection_mutex);route=(route_phase==RouteHostPhase::ready?"Системный маршрут Контур включён":"Текущий маршрут Windows")+std::string(" · ")+connection;}
        Report initial;initial.title="Скорость сети";initial.target="speed://current-route";initial.route=route;initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}++report_generation;running=true;done=false;auto id=initial.id;
        worker=std::jthread([this,opts=speed_settings,server=speed_server_id,down=speed_custom_down,up=speed_custom_up,route=std::move(route),id](std::stop_token stop){
            auto update=[this](const Fact& f){{std::lock_guard lock(live_mutex);live.facts.push_back(f);}PostMessageW(hwnd,progress_message,0,0);};
            Report result;try{result=run_speed_test(opts,server,down,up,route,stop,update);}catch(const std::exception& e){result.title="Скорость сети";result.target="speed://current-route";result.route=route;result.started=result.finished=utc_now();result.state=TaskState::failed;result.result="speed_no_data";result.facts.push_back({"Скорость","error",e.what(),0});}
            result.id=id;{std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });root=1;show_report(id);tray();
    }
    float speed_view(float w){
        load_speed_settings();label("Скорость сети",0,8,w,36,24,true);
        label("Настоящие HTTP-пробы, скачивание и отдача на выбранный сервер. Замер текущего маршрута Windows, не независимый обход VPN.",0,54,w,68,14,false,false,palette.muted);
        button(speed_server_label(),0,133,w,44,[&]{push("speed-servers");},true);
        const float half=(w-10)/2;float y=188;
        button(speed_settings.do_ping?"Задержка · ВКЛ":"Задержка · ВЫКЛ",0,y,half,38,[&]{if(!speed_settings.do_ping||speed_settings.do_down||speed_settings.do_up)speed_settings.do_ping=!speed_settings.do_ping;store_speed_settings();build();},speed_settings.do_ping);
        button(speed_settings.do_down?"Скачивание · ВКЛ":"Скачивание · ВЫКЛ",half+10,y,half,38,[&]{if(!speed_settings.do_down||speed_settings.do_ping||speed_settings.do_up)speed_settings.do_down=!speed_settings.do_down;store_speed_settings();build();},speed_settings.do_down);y+=48;
        button(speed_settings.do_up?"Отдача · ВКЛ":"Отдача · ВЫКЛ",0,y,half,38,[&]{if(!speed_settings.do_up||speed_settings.do_ping||speed_settings.do_down)speed_settings.do_up=!speed_settings.do_up;store_speed_settings();build();},speed_settings.do_up);
        button(speed_settings.loaded_ping?"Под нагрузкой · ВКЛ":"Под нагрузкой · ВЫКЛ",half+10,y,half,38,[&]{speed_settings.loaded_ping=!speed_settings.loaded_ping;store_speed_settings();build();},speed_settings.loaded_ping);y+=50;
        auto cycle=[](unsigned n,std::initializer_list<unsigned> list){auto pos=std::find(list.begin(),list.end(),n);return pos==list.end()||++pos==list.end()?*list.begin():*pos;};
        button("Длительность: "+std::to_string(speed_settings.seconds)+" с",0,y,half,38,[&,cycle]{speed_settings.seconds=cycle(speed_settings.seconds,{5,10,20,30});store_speed_settings();build();});
        button("Потоки: "+std::to_string(speed_settings.threads),half+10,y,half,38,[&,cycle]{speed_settings.threads=cycle(speed_settings.threads,{1,2,4,8});store_speed_settings();build();});y+=48;
        button("HTTP-пробы: "+std::to_string(speed_settings.pings),0,y,half,38,[&,cycle]{speed_settings.pings=cycle(speed_settings.pings,{3,5,10,15});store_speed_settings();build();});
        button("Лимит: "+std::to_string(speed_settings.cap_mib)+" МиБ",half+10,y,half,38,[&,cycle]{speed_settings.cap_mib=cycle(speed_settings.cap_mib,{8,16,32,64,128,256,512});store_speed_settings();build();});y+=48;
        auto unit=speed_settings.unit=="mbps"?"Мбит/с":speed_settings.unit=="mbs"?"МБ/с":"кбит/с";
        button("Единицы: "+std::string(unit),0,y,w,37,[&]{speed_settings.unit=speed_settings.unit=="mbps"?"mbs":speed_settings.unit=="mbs"?"kbps":"mbps";store_speed_settings();build();});y+=48;
        auto payload=speed_settings.cap_mib*(static_cast<unsigned>(speed_settings.do_down)+static_cast<unsigned>(speed_settings.do_up));
        label("До "+std::to_string(payload)+" МиБ тестового payload + служебный трафик. Нагрузка может расходовать тариф. Неответы HTTP не равны потерям IP-пакетов.",0,y,w,68,13,false,false,palette.muted);y+=76;
        button("Начать измерение",0,y,w,44,[&]{start_speed();},true);y+=58;
        label("История замеров",0,y,w,28,15,true);y+=37;unsigned n=0;for(const auto& r:history)if(r.title=="Скорость сети"&&r.state!=TaskState::running){tile(r.started,task_result_title(r)+" · "+r.route,0,y,w,65,[this,id=r.id]{show_report(id);});y+=73;if(++n==5)break;}return y+12;
    }
    float speed_servers_view(float w){
        label("Сервер измерения",0,8,w,34,22,true);
        label("Список Android/LibreSpeed. Доступность подтверждается HTTP-пробами при запуске, без скрытой проверки.",0,53,w,63,14,false,false,palette.muted);
        float y=128;tile("Автоподбор","Выбрать по фактическому HTTP-отклику",0,y,w,70,[&]{speed_settings.automatic=true;store_speed_settings();back();});y+=80;
        for(const auto& s:speed_servers()){tile(s.name,s.place+(s.up.empty()?" · скачивание":" · скачивание / отдача"),0,y,w,64,[this,id=s.id]{speed_server_id=id;speed_settings.automatic=false;store_speed_settings();back();});y+=73;}
        button("Свой HTTPS-сервер",0,y,w,40,[&]{roots[1].inputs["speed-custom"][target_id]=speed_custom_down;roots[1].inputs["speed-custom"][extra_id]=speed_custom_up;push("speed-custom");});return y+55;
    }
    float speed_custom_view(float w){
        label("Свой измерительный сервер",0,8,w,35,22,true);label("Ссылки на разрешённые оператором HTTPS endpoints: бинарный файл и принимающий тестовый POST. Без query или логинов.",0,53,w,78,14,false,false,palette.muted);
        label("Скачивание",0,139,w,26,14,true);edit(target_id,"https://example.com/test.bin",0,174,w,40);
        label("Отдача (необязательно)",0,226,w,26,14,true);edit(extra_id,"https://example.com/upload",0,261,w,40);
        button("Сохранить сервер",0,318,w,42,[&]{capture();auto server=custom_speed_server(values()[target_id],values()[extra_id]);speed_custom_down=server.down;speed_custom_up=server.up;speed_server_id="custom";speed_settings.automatic=false;store_speed_settings();state().page="tool:speed";state().back.clear();state().scroll=0;build();},true);return 380;
    }
    std::string selected_lan_fact,selected_lan_scope_key;
    static std::string lan_scope_key(const LanScope& scope){return lan_scope_receipt_key(scope);}
    float devices_dashboard(float w){
        std::vector<LanScope> scopes;std::string error;try{scopes=local_lan_scopes();}catch(const std::exception& e){error=e.what();}
        std::optional<LanScope> selected;for(const auto& scope:scopes)if(lan_scope_key(scope)==selected_lan_scope_key){selected=scope;break;}if(!selected&&!scopes.empty()){selected=scopes.front();selected_lan_scope_key.clear();}if(!selected)selected_lan_scope_key.clear();
        float y=6;const bool full=reference_body(w);const float tab=dashboard::cell(full?w*.73f:w,5,6);
        tab_visual(dense_button("Список известных соседей","Устройства",0,y,tab,31,[&]{start_lan_job(LanJob::neighbors);},true),"Устройства",6,tab,13.f);
        tab_visual(dense_button("Wi-Fi","Wi-Fi",tab+6,y,tab,31,[&]{push("tool:wifi");}),"Wi-Fi",1,tab,13.f);
        tab_visual(dense_button("Радиомонитор","Радиомонитор",2*(tab+6),y,tab,31,[&]{push("radio");}),"Радиомонитор",5,tab,13.f);
        tab_visual(dense_button("Карта покрытия","Покрытие",3*(tab+6),y,tab,31,[&]{push("radio-survey");}),"Покрытие",3,tab,13.f);
        tab_visual(dense_button("Роутеры","Роутеры",4*(tab+6),y,tab,31,[&]{push("tool:routers");}),"Роутеры",2,tab,13.f);
        if(full){auto discover=dense_button("Сканировать локальную подсеть","Сканировать сеть",w*.74f,y,w*.26f,31,[this,selected]{if(selected)start_lan_job(LanJob::discover,*selected);},true,25041);icon_visual(discover,19);EnableWindow(discover,selected.has_value()&&!running);}y+=40;
        std::optional<Report> latest,previous;const auto stamp=selected?current_lan_stamp(*selected):std::string{};
        if(selected)for(const auto& r:history)if((r.title=="Соседи LAN"||(r.title=="Обнаружение LAN"&&r.target=="local://lan/"+selected->source))&&r.state==TaskState::completed){if(!previous)previous=r;if(report_has_stamp(r,"LAN scope receipt",stamp)){latest=r;break;}}
        std::vector<std::string> neighbors;if(latest&&selected){const auto token=" · интерфейс #"+std::to_string(selected->interface_index)+" · ";const auto same_source=std::count_if(scopes.begin(),scopes.end(),[&](const auto& scope){return scope.source==selected->source;});for(const auto& f:latest->facts)if(f.stage=="Neighbor"&&(f.detail.find(token)!=std::string::npos||(latest->title=="Обнаружение LAN"&&same_source==1&&f.detail.find(" · интерфейс #")==std::string::npos))){auto sep=f.detail.find(" · ");auto ip=f.detail.substr(0,sep);try{if(ip.find(':')!=std::string::npos||lan_scope_contains(*selected,ip))neighbors.push_back(f.detail);}catch(...){}}}
        const float cw=dashboard::cell(w,3,8);const std::array<std::pair<std::string,std::string>,3> stats={{{selected_lan_scope_key.empty()?"Адаптер (авто)":"Адаптер (выбор)",selected?selected->name:"Не определён"},{"Подсеть",selected?lan_scan_subnet(*selected).cidr():"Нет локальной IPv4"},{"Найдено соседей",latest?std::to_string(neighbors.size()):"Не проверено"}}};
        for(int i=0;i<3;++i){const float x=i*(cw+8);panel(x,y,cw,71);const float inset=full?50.f:12.f;if(full){auto glyph=label(" ",x+10,y+18,35,35,12,false,true,palette.accent);icon_visual(glyph,i==0?6:i==1?3:2,true);if(DWORD_PTR d=0;GetWindowSubclass(glyph,skin_proc,1,&d)){auto* st=reinterpret_cast<Skin*>(d);st->nav_center=17.f;st->nav_scale=1.6f;st->accent_icon=true;}}label(stats[i].first,x+inset,y+8,cw-inset-12,23,13,true,true,palette.muted);if(i==0){auto choose=dense_button("Выбрать LAN-адаптер · "+stats[i].second,stats[i].second+" ▾",x+inset,y+33,cw-inset-12,32,[this,scopes]{HMENU m=CreatePopupMenu();if(!m)return;AppendMenuW(m,MF_STRING|(selected_lan_scope_key.empty()?MF_CHECKED:0),1,L"Авто · предпочтительный маршрут");for(std::size_t j=0;j<scopes.size();++j){const auto& scope=scopes[j];AppendMenuW(m,MF_STRING|(selected_lan_scope_key==lan_scope_key(scope)?MF_CHECKED:0),static_cast<UINT_PTR>(j+2),wide(scope.name+" · "+lan_scan_subnet(scope).cidr()+(scope.default_metric!=UINT64_MAX?" · шлюз по умолчанию":"")).c_str());}POINT p{};GetCursorPos(&p);auto cmd=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,hwnd,nullptr);DestroyMenu(m);if(cmd==1)selected_lan_scope_key.clear();else if(cmd>1&&static_cast<std::size_t>(cmd-2)<scopes.size())selected_lan_scope_key=lan_scope_key(scopes[cmd-2]);else return;selected_lan_fact.clear();build();},false,25040,14);fit_text(choose,stats[i].second+(selected?" · "+selected->source:""));EnableWindow(choose,!scopes.empty()&&!running);}else{auto metric=label(stats[i].second,x+inset,y+35,cw-inset-12,30,17,true,true,palette.accent);if(i==2)SetWindowLongPtrW(metric,GWLP_ID,25604);fit_text(metric,stats[i].second);}}y+=80;
        const float tw=w*.67f-4,dx=tw+8,dw=w-dx,th=std::max(reference_body(w)?490.f:310.f,74+static_cast<float>(neighbors.size())*36);
        panel(0,y,tw,th);section_heading("Устройства в сети",12,y+8,tw-24,5391);
        label("IP",12,y+41,tw*.25f-12,21,12,true,true,palette.muted);label("MAC",tw*.25f,y+41,tw*.27f-4,21,12,true,true,palette.muted);label("Интерфейс",tw*.52f,y+41,tw*.18f-4,21,12,true,true,palette.muted);label("Состояние",tw*.70f,y+41,tw*.30f-12,21,12,true,true,palette.muted);
        if(neighbors.empty())label(latest?"Для выбранного адаптера в подтверждённом снимке нет соседей.":previous?"Есть предыдущий снимок, актуальность этой сети не подтверждена. Получите ARP/ND снова.":"Нет подтверждённого снимка выбранной сети. Получите ARP/ND или выполните явное сканирование.",12,y+75,tw-24,75,14,false,true,palette.muted);
        float ry=y+68;for(const auto& fact:neighbors){std::vector<std::string> fields;std::size_t pos=0;while(pos<=fact.size()){auto sep=fact.find(" · ",pos);fields.push_back(fact.substr(pos,sep==std::string::npos?std::string::npos:sep-pos));if(sep==std::string::npos)break;pos=sep+4;}const auto ip=fields.empty()?fact:fields[0],mac=fields.size()>1?fields[1]:"—",iface=fields.size()>2&&fields[2].starts_with("интерфейс #")?fields[2].substr(std::string("интерфейс ").size()):selected?"#"+std::to_string(selected->interface_index):"—";const auto state=fields.size()>3?fields[3]:fields.size()>2&&!fields[2].starts_with("интерфейс #")?fields[2]:"—";const auto group=static_cast<UINT_PTR>(next_id);auto centered=[&](HWND c){if(c)SetPropW(c,L"Contour.RowCenter",reinterpret_cast<HANDLE>(group));return c;};auto address=centered(dense_button(ip,ip,10,row_center(ry,34,31),tw*.25f-15,31,[this,fact]{selected_lan_fact=fact;build();},selected_lan_fact==fact,0,12));fit_text(address,ip);fit_text(centered(label(mac,tw*.25f,row_center(ry,34,29),tw*.27f-4,29,11,false,true)),mac);centered(label(iface,tw*.52f,row_center(ry,34,29),tw*.18f-4,29,11,false,true,palette.muted));fit_text(centered(label(state,tw*.70f,row_center(ry,34,29),tw*.30f-12,29,11,false,true)),state);line(10,ry+34,tw-20,1,palette.border);ry+=36;}
        panel(dx,y,dw,th);section_heading("Выбранное устройство",dx+12,y+8,dw-24,5392);
        if(!selected_lan_fact.empty()&&std::find(neighbors.begin(),neighbors.end(),selected_lan_fact)!=neighbors.end())label(selected_lan_fact,dx+12,y+43,dw-24,105,14,true,true);
        else label("Выберите строку таблицы",dx+12,y+43,dw-24,65,14,false,true,palette.muted);
        dense_button("Мои адаптеры","Мои адаптеры",dx+12,y+159,dw-24,34,[&]{start(true);});
        dense_button("Проверка TCP-портов","Порты",dx+12,y+201,dw-24,34,[&]{push("tool:scanner");});
        if(latest||previous){const auto report=latest?*latest:*previous;dense_button(latest?"Открыть подтверждённый снимок LAN":"Открыть предыдущий снимок LAN",latest?"Сведения":"Предыдущий снимок",dx+12,y+243,dw-24,32,[this,id=report.id]{show_report(id);},false,25603);label(report.finished.empty()?report.started:report.finished,dx+12,y+280,dw-24,27,12,false,true,palette.muted);}y+=th+9;
        section_heading("Локальная подсеть · сканировать",0,y,w);y+=30;
        if(scopes.empty()){label(error.empty()?"Нет подходящей локальной IPv4-подсети":error,0,y,w,42,13,false,false,palette.muted);y+=48;}
        for(const auto& scope:scopes){dense_button(scope.name,scope.name+" · "+lan_scan_subnet(scope).cidr()+"   ▶ Сканировать",0,y,w,33,[this,scope]{selected_lan_scope_key=lan_scope_key(scope);selected_lan_fact.clear();build();start_lan_job(LanJob::discover,scope);});y+=39;}
        dense_button("Поиск сервисов · mDNS / WS-Discovery","Поиск сервисов · mDNS / WS-Discovery",0,y,(w-8)/2,34,[&]{push("lan-services");});dense_button("Скорость сети","Скорость сети",(w+8)/2,y,(w-8)/2,34,[&]{push("tool:speed");});y+=42;
        label("ARP/ND — обнаруженные адреса, не доказательство доступности сервисов.",0,y,w,30,12,false,false,palette.muted);y+=36;
        dense_button("Моя сеть · текущие адреса","Мои адреса и DNS",0,y,w,34,[&]{push("tool:myip");},false,25600);y+=42;return connection_buttons(w,y)+10;
    }
    float devices_view(float w){
        if(w>=730)return devices_dashboard(w);
        label("Устройства локальной сети",0,8,w,36,22,true);
        label("Соседи Windows: IPv4 ARP и IPv6 ND. Пассивное чтение таблицы не отправляет сетевые запросы.",0,53,w,62,14,false,false,palette.muted);
        panel(0,118,w,104);
        const auto half=(w-30)/2;
        button("Список известных соседей",12,127,w-24,38,[&]{start_lan_job(LanJob::neighbors);},true);
        button("Мои адаптеры",12,174,half,36,[&]{start(true);});button("Wi-Fi",18+half,174,half,36,[&]{push("tool:wifi");},false);
        label("Обнаружение своей сети",0,232,w,29,17,true);
        label("Только активные Ethernet/Wi-Fi, частный IPv4 и не более /24. MAC может быть получен из ARP-кэша, это не подтверждение работающих сервисов.",0,269,w,78,13,false,false,palette.muted);
        float y=355;try{
            auto scopes=local_lan_scopes();
            if(scopes.empty()){label("Подходящей локальной IPv4-подсети нет.",0,y,w,48,14);y+=58;}
            for(const auto& scope:scopes){auto network=lan_scan_subnet(scope);tile(scope.name,network.cidr()+" · "+scope.source,0,y,w,70,[this,scope]{start_lan_job(LanJob::discover,scope);});y+=80;}
        }catch(const std::exception& e){label(e.what(),0,y,w,60,14);y+=70;}
        button("Поиск сервисов · mDNS / WS-Discovery",0,y,w,40,[&]{push("lan-services");});y+=52;
        button("Радиомонитор",0,y,(w-10)/2,40,[&]{push("radio");},true);button("Карта покрытия",w/2+5,y,(w-10)/2,40,[&]{push("radio-survey");});y+=52;
        button("Проверка TCP-портов",0,y,w,40,[&]{push("tool:scanner");});y+=52;
        button("Скорость сети",0,y,w,40,[&]{push("tool:speed");},true);y+=52;
        button("Мои адреса и DNS",0,y,w,40,[&]{push("tool:myip");},false,nullptr,25600);y+=52;
        return connection_buttons(w,y)+10;
    }
    float connection_buttons(float w,float y){
        button("Удалённые файлы · WebDAV",0,y,w,40,[&]{push("webdav");});y+=52;
        button("Удалённый экран · VNC",0,y,w,40,[&]{push("vnc");});y+=52;
        button("Оборудование · SNMP",0,y,w,40,[&]{push("snmp");});y+=52;
        button("Сервер · SSH / SFTP",0,y,w,40,[&]{push("ssh");});y+=52;
        button("Файловый сервер · FTP / FTPS",0,y,w,40,[&]{push("ftp");});y+=52;
        button("Общие папки · SMB3",0,y,w,40,[&]{push("smb");});y+=52;
        button("MQTT · сообщения устройств",0,y,w,40,[&]{push("mqtt");});y+=52;
        button("Telnet / TCP · консоль",0,y,w,40,[&]{push("console");});y+=52;
        button("UPnP / DLNA · медиасервер",0,y,w,40,[&]{push("dlna");});y+=52;
        button("ONVIF · камеры",0,y,w,40,[&]{push("onvif");});y+=52;
        button("RDP · удалённый рабочий стол",0,y,w,40,[&]{push("rdp");});y+=52;
        return y;
    }
    float connections_view(float w){
        label("Подключения",0,8,w,36,22,true);
        label("Встроенные сетевые клиенты. Выберите принадлежащее вам устройство или разрешённый сервер; никаких подключений автоматически.",0,53,w,75,14,false,false,palette.muted);
        return connection_buttons(w,138)+10;
    }
    float lan_services_view(float w){
        label("Сетевые сервисы",0,8,w,36,22,true);float y=54;
        label("mDNS / DNS-SD: веб, SSH, SMB, принтеры, медиаплееры. WS-Discovery: камеры и другие устройства. Только объявления в выбранной частной сети.",0,y,w,76,14,false,false,palette.muted);y+=84;
        label("Без автоматического обращения к объявленным адресам. Отсутствие ответов не означает, что устройства отключены.",0,y,w,58,13,false,false,palette.muted);y+=64;
        button("Обновить список интерфейсов",0,y,w,40,[&]{build();},true,nullptr,4587);y+=50;
        try{auto scopes=local_lan_scopes();if(scopes.empty()){label("Нет подходящей локальной IPv4-подсети.",0,y,w,48,14);y+=58;}
            for(const auto& scope:scopes){auto network=lan_scan_subnet(scope);tile(scope.name,network.cidr()+" · "+scope.source,0,y,w,70,[this,scope]{start_lan_job(LanJob::services,scope);});y+=80;}
        }catch(const std::exception& e){label(e.what(),0,y,w,60,14);y+=70;}return y+10;
    }
    float port_scanner_view(float w){
        label("Сканер TCP-портов",0,8,w,36,22,true);
        label("Один локальный IPv4 или localhost",0,55,w,30,14,true);
        edit(target_id,"Например 192.168.1.1 или 127.0.0.1",0,90,w,40);
        label("Порты (до 64 уникальных)",0,142,w,30,14,true);
        edit(code_id,"22,80,443,8000-8005",0,178,w,40);
        label("Только адрес в своей активной LAN или localhost; TCP connect без подбора паролей и определения версии. Тайм-аут не доказывает блокировку.",0,229,w,82,13,false,false,palette.muted);
        button("Проверить порты",0,321,w,42,[&]{capture();auto target=parse_lookup_target(values()[target_id]);if(target.kind==LookupKind::asn||target.public_scope)throw std::invalid_argument("Разрешён только локальный IP");auto ports=parse_port_list(values()[code_id]);start_lan_job(LanJob::ports,{},target.canonical,ports);},true);
        float y=379;label("Последние проверки",0,y,w,30,16,true);y+=38;unsigned n=0;
        for(const auto& r:history)if(r.title=="Проверка TCP-портов"&&r.state!=TaskState::running){tile(r.target,task_result_title(r)+" · "+r.started,0,y,w,64,[this,id=r.id]{show_report(id);});y+=72;if(++n==5)break;}
        return y+12;
    }
    std::string router_pem,router_pem_endpoint,router_prepare_status;
    enum class RouterAction{manual,save_profile,read_profile};
    struct RouterPrepared{RouterEndpoint endpoint;std::string pem;RouterScopeEvidence scope;std::uint64_t epoch=0;RouterAction action=RouterAction::manual;std::string id,revision;std::uint64_t approval=0;};
    struct RouterLibraryResult{std::uint64_t approval=0;std::string id,detail;};
    bool router_prepare_busy=false;std::mutex router_prepare_mutex;std::optional<RouterPrepared> router_prepare_pending;std::optional<RouterLibraryResult> router_library_pending;std::jthread router_prepare_worker;
    RouterProfileIndex router_profiles_index;bool router_profiles_available=false;std::string router_profile_selected,router_profile_revision,router_saved_pem,router_saved_pem_id,router_library_status;
    std::atomic<std::uint64_t> router_profile_epoch{0};bool router_profile_active=false;std::int64_t router_saved_read_id=0,router_saved_result_id=0;
    void invalidate_router_profile_operation(){if(router_profile_active){router_profile_active=false;++router_profile_epoch;if(router_prepare_worker.joinable())router_prepare_worker.request_stop();}if(router_saved_read_id){router_saved_read_id=0;++router_profile_epoch;if(running&&worker.joinable())worker.request_stop();}}
    void router_profile_view_guard(){if(router_profile_active&&(root!=1||state().page!="tool:routers"||!IsWindowVisible(hwnd)||IsIconic(hwnd)))invalidate_router_profile_operation();if(router_saved_read_id){if(!running)router_saved_read_id=0;else if(root!=1||state().page!="report"||state().selected!=router_saved_read_id||!IsWindowVisible(hwnd)||IsIconic(hwnd))invalidate_router_profile_operation();}}
    static std::string router_profile_title(const RouterProfileMetadata& m){return std::string(m.identity.kind==RouterKind::routeros?"RouterOS":"OpenWrt")+" · "+m.identity.origin+" · "+m.id.substr(0,8);}
    void refresh_router_profiles(){
        router_profiles_available=false;router_profiles_index={};
        if(!store){router_library_status="Локальная база недоступна.";return;}
        try{auto current=saved_router_profiles(*store);if(router_profile_revision!=current.revision){router_profile_selected.clear();router_saved_pem.clear();router_saved_pem_id.clear();}router_profile_revision=current.revision;router_profiles_index=std::move(current);router_profiles_available=true;}
        catch(...){router_profile_selected.clear();router_profile_revision.clear();router_saved_pem.clear();router_saved_pem_id.clear();router_library_status="Защищённые профили недоступны. Данные не изменены; ручное чтение доступно.";}
    }
    std::optional<RouterProfileMetadata> selected_router_profile()const{
        if(!router_profiles_available||router_profile_selected.empty()||router_profile_revision!=router_profiles_index.revision)return {};
        auto at=std::find_if(router_profiles_index.profiles.begin(),router_profiles_index.profiles.end(),[&](const auto& m){return m.id==router_profile_selected;});if(at==router_profiles_index.profiles.end())return {};return *at;
    }
    void choose_router_profile(const std::string& id,const std::string& revision){
        if(router_prepare_busy||!wifi_idle())return;refresh_router_profiles();if(!router_profiles_available||router_profile_revision!=revision||!std::any_of(router_profiles_index.profiles.begin(),router_profiles_index.profiles.end(),[&](const auto& m){return m.id==id;}))throw std::runtime_error("Список профилей изменился");
        if(router_profile_selected!=id){router_saved_pem.clear();router_saved_pem_id.clear();}router_profile_selected=id;router_library_status="Профиль выбран. Чтение ещё не выполнялось.";build();
    }
    void choose_saved_router_pem(){
        if(router_prepare_busy||!wifi_idle())return;auto selected=selected_router_profile();if(!selected||selected->identity.trust=="system")return;const auto revision=router_profile_revision;
        auto path=file_dialog(false,L"Публичный сертификат PEM\0*.pem;*.crt\0\0",nullptr);if(path.empty())return;
        auto pem=read_router_ca_file(path);refresh_router_profiles();if(!router_profiles_available||router_profile_revision!=revision||router_profile_selected!=selected->id)throw std::runtime_error("Выбор профиля изменился");
        if(!router_profile_trust_matches(*selected,pem)){router_saved_pem.clear();router_saved_pem_id.clear();router_library_status="PEM не совпадает с сохранённым отпечатком. Сетевого обращения не было.";build();return;}
        router_saved_pem=std::move(pem);router_saved_pem_id=selected->id;router_library_status="PEM совпадает с сохранённым отпечатком. TLS будет проверен до расшифровки данных входа.";build();
    }
    void remove_saved_router_profile(){
        if(router_prepare_busy||!wifi_idle()||!store||store->readonly())return;auto selected=selected_router_profile();if(!selected)return;auto revision=router_profile_revision;
        auto question=wide("Удалить защищённый профиль "+router_profile_title(*selected)+"?\nЭто не обращается к роутеру и не изменяет его настройки.");
        if(MessageBoxW(hwnd,question.c_str(),L"Удаление профиля роутера",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES){router_library_status="Удаление отменено.";build();return;}
        if(root!=1||state().page!="tool:routers"||!IsWindowVisible(hwnd)||IsIconic(hwnd)||router_prepare_busy||!wifi_idle()||router_profile_selected!=selected->id||router_profile_revision!=revision)throw std::runtime_error("Выбор профиля изменился");
        delete_router_profile(*store,revision,selected->id,true);router_profile_selected.clear();router_saved_pem.clear();router_saved_pem_id.clear();router_library_status="Профиль удалён локально. Роутер не изменён.";build();
    }
    struct ExposureSaved {std::string host,ports;};
    static std::string exposure_port_text(const std::vector<unsigned short>& list){std::string out;for(auto port:list){if(!out.empty())out+=",";out+=std::to_string(port);}return out;}
    std::vector<ExposureSaved> exposure_saved(){
        std::vector<ExposureSaved> entries;if(!store)return entries;
        try{auto j=Json::parse(store->get("exposure-targets-v1","[]"));if(!j.is_array()||j.size()>32)return entries;
            for(const auto& item:j)try{auto target=parse_exposure_target(item.at("host").get<std::string>());auto raw=item.at("ports").get<std::string>();auto ports=parse_port_list(raw);entries.push_back({target.host,exposure_port_text(ports)});}catch(...){}
        }catch(...){}return entries;
    }
    void exposure_save(const std::vector<ExposureSaved>& entries){
        if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно для записи");if(entries.size()>32)throw std::runtime_error("Не более 32 сохранённых целей");
        Json j=Json::array();for(const auto& entry:entries){auto target=parse_exposure_target(entry.host);j.push_back({{"host",target.host},{"ports",exposure_port_text(parse_port_list(entry.ports))}});}
        store->set("exposure-targets-v1",j.dump());
    }
    void exposure_save_current(){
        capture();auto target=parse_exposure_target(values()[target_id]);auto ports=exposure_port_text(parse_port_list(values()[code_id]));auto entries=exposure_saved();
        if(std::none_of(entries.begin(),entries.end(),[&](const auto& e){return e.host==target.host&&e.ports==ports;})){entries.push_back({target.host,ports});exposure_save(entries);}build();
    }
    void exposure_choose(const ExposureSaved& entry){
        if(auto c=GetDlgItem(viewport,target_id))SetWindowTextW(c,wide(entry.host).c_str());
        if(auto c=GetDlgItem(viewport,code_id))SetWindowTextW(c,wide(entry.ports).c_str());
        ownership_confirmed()=false;if(auto c=GetDlgItem(viewport,consent_id))SendMessageW(c,BM_SETCHECK,BST_UNCHECKED,0);capture();state().scroll=0;build();
    }
    void exposure_remove(const ExposureSaved& entry){
        auto entries=exposure_saved();std::erase_if(entries,[&](const auto& e){return e.host==entry.host&&e.ports==entry.ports;});exposure_save(entries);build();
    }
    void start_exposure(){
        capture();if(!wifi_idle())throw std::runtime_error("Дождитесь текущей задачи.");
        if(!ownership_confirmed())throw std::runtime_error("Подтвердите право проверки этого сервиса.");
        auto target=parse_exposure_target(values()[target_id]);auto ports=parse_port_list(values()[code_id]);
        ownership_confirmed()=false;if(auto c=GetDlgItem(viewport,consent_id))SendMessageW(c,BM_SETCHECK,BST_UNCHECKED,0);
        if(worker.joinable())worker.join();std::string route;
        {std::lock_guard lock(connection_mutex);route=(route_phase==RouteHostPhase::ready?"Системный маршрут Контур включён":"Текущий маршрут Windows")+std::string(" · ")+connection;}
        Report initial;initial.title="Доступ извне · текущая сеть";initial.target=target.host;initial.route=route+" · внешний источник не подтверждён";initial.started=utc_now();initial.state=TaskState::running;initial.units_total=target.literal?ports.size():0;
        persist(initial);{std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}++report_generation;running=true;done=false;auto id=initial.id;
        worker=std::jthread([this,target=std::move(target),ports=std::move(ports),route=std::move(route),id](std::stop_token stop){
            auto update=[this](const Fact& f){{std::lock_guard lock(live_mutex);live.facts.push_back(f);if(f.stage=="Port")++live.units_done;}PostMessageW(hwnd,progress_message,0,0);};
            auto result=diagnose_exposure(target,ports,route,stop,update);result.id=id;
            {std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
        });root=1;show_report(id);tray();
    }
    float exposure_view(float w){
        label("Доступ извне",0,8,w,36,22,true);
        label("Проверка собственного сервиса с текущей сети Windows. Открытый порт подтверждает доступ только с этой точки. Без независимого подключения результат не доказывает доступ из интернета.",0,54,w,102,14,false,false,palette.muted);
        label("Публичный IP или полное DNS-имя",0,164,w,28,14,true);
        edit(target_id,"Например my-service.example",0,199,w,39);
        label("TCP-порты (до 64 проверок, один узел)",0,248,w,30,14,true);
        edit(code_id,"80,443",0,285,w,39,false,"80,443");
        auto consent=widget(L"BUTTON","Это мой сервис или у меня есть разрешение владельца",consent_id,0,335,w,48,BS_AUTOCHECKBOX|WS_TABSTOP|BS_NOTIFY);
        SendMessageW(consent,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(consent,BM_SETCHECK,ownership_confirmed()?BST_CHECKED:BST_UNCHECKED,0);
        button("Проверить с текущей сети",0,392,w,42,[this]{start_exposure();},true,nullptr,4950);
        button("Сохранить цель",0,444,w,38,[this]{exposure_save_current();},false,nullptr,4951);
        float y=495;label("Сохранённые цели",0,y,w,30,16,true);y+=38;
        for(const auto& entry:exposure_saved()){panel(0,y,w,103);label(entry.host+" · "+entry.ports,8,y+7,w-16,43,14,true,true);
            button("Выбрать",8,y+55,(w-24)/2,37,[this,entry]{exposure_choose(entry);});button("Убрать",w/2+4,y+55,(w-24)/2,37,[this,entry]{exposure_remove(entry);});y+=111;}
        label("История проверок",0,y,w,30,16,true);y+=38;unsigned n=0;
        for(const auto& r:history)if(r.title=="Доступ извне · текущая сеть"&&r.state!=TaskState::running){tile(r.target,task_result_title(r)+" · "+r.started,0,y,w,64,[this,id=r.id]{show_report(id);});y+=72;if(++n==10)break;}
        return y+12;
    }
    void select_router_ca(){
        capture();auto endpoint=router_endpoint(RouterKind::routeros,values()[target_id]);
        auto path=file_dialog(false,L"Публичный сертификат PEM\0*.pem;*.crt\0\0",nullptr);if(path.empty())return;
        auto pem=read_router_ca_file(path);router_pem=std::move(pem);router_pem_endpoint=endpoint.origin.origin();build();
    }
    struct RouterCredentials{std::string user,pass;~RouterCredentials(){if(!user.empty())SecureZeroMemory(user.data(),user.size());if(!pass.empty())SecureZeroMemory(pass.data(),pass.size());}};
    void router_prepare_feedback(std::string detail){
        router_prepare_status=std::move(detail);if(auto status=GetDlgItem(viewport,25610)){SetWindowTextW(status,wide(router_prepare_status).c_str());InvalidateRect(status,nullptr,FALSE);}
        for(int id:{25611,25612,25613,25614,25615,25616,25617,25620,25621,25622,target_id,4952,4953})if(auto c=GetDlgItem(viewport,id)){bool enabled=!router_prepare_busy;if(id==25613||id==25614)enabled=enabled&&router_profiles_available&&store&&!store->readonly();if(id>=25615&&id<=25617)enabled=enabled&&selected_router_profile().has_value();if(id==25615){auto selected=selected_router_profile();enabled=enabled&&selected&&(selected->identity.trust=="system"||router_saved_pem_id==selected->id);}if(id==25616)enabled=enabled&&store&&!store->readonly();if(id==25617){auto selected=selected_router_profile();enabled=enabled&&selected&&selected->identity.trust!="system";}if(id==25622)enabled=enabled&&!router_saved_pem.empty();EnableWindow(c,enabled);}
    }
    void begin_router_prepare(RouterEndpoint endpoint,std::string pem,RouterAction action,std::string id={},std::string revision={}){
        if(router_prepare_busy||!wifi_idle())throw std::runtime_error("Дождитесь текущей задачи.");
        const auto epoch=route_epoch.load();const auto approval=action==RouterAction::manual?0:++router_profile_epoch;
        if(router_prepare_worker.joinable())router_prepare_worker.join();router_prepare_busy=true;router_profile_active=action!=RouterAction::manual;router_prepare_feedback("Проверяем локальную сеть перед подтверждением…");
        try{router_prepare_worker=std::jthread([this,endpoint=std::move(endpoint),pem=std::move(pem),epoch,action,id=std::move(id),revision=std::move(revision),approval](std::stop_token stop)mutable{
            auto scope=observe_router_scope(endpoint);if(stop.stop_requested())scope={};
            {std::lock_guard lock(router_prepare_mutex);router_prepare_pending=RouterPrepared{std::move(endpoint),std::move(pem),std::move(scope),epoch,action,std::move(id),std::move(revision),approval};}PostMessageW(hwnd,router_prepare_message,0,0);
        });}catch(...){router_prepare_busy=false;router_profile_active=false;router_prepare_feedback("Не удалось начать проверку локальной сети");}
    }
    void start_router(RouterKind kind,RouterAction action=RouterAction::manual){
        capture();auto endpoint=router_endpoint(kind,values()[target_id]);auto pem=router_pem_endpoint==endpoint.origin.origin()?router_pem:std::string{};
        std::string revision;if(action==RouterAction::save_profile){if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно для записи");refresh_router_profiles();if(!router_profiles_available)throw std::runtime_error("Защищённые профили недоступны");revision=router_profile_revision;}
        begin_router_prepare(std::move(endpoint),std::move(pem),action,{},std::move(revision));
    }
    void start_saved_router(){
        if(router_prepare_busy||!wifi_idle())throw std::runtime_error("Дождитесь текущей задачи.");auto selected=selected_router_profile();if(!selected||!store)throw std::runtime_error("Выберите сохранённый профиль");
        auto endpoint=router_endpoint(selected->identity.kind,selected->identity.origin);std::string pem;if(selected->identity.trust!="system"){if(router_saved_pem_id!=selected->id||router_saved_pem.empty())throw std::runtime_error("Выберите исходный PEM этого профиля; без него данные входа не расшифровываются.");pem=router_saved_pem;}
        begin_router_prepare(std::move(endpoint),std::move(pem),RouterAction::read_profile,selected->id,router_profile_revision);
    }
    void finish_router_prepare(){
        if(router_prepare_worker.joinable())router_prepare_worker.join();router_prepare_busy=false;std::optional<RouterPrepared> prepared;std::optional<RouterLibraryResult> saved;{std::lock_guard lock(router_prepare_mutex);prepared=std::move(router_prepare_pending);router_prepare_pending.reset();saved=std::move(router_library_pending);router_library_pending.reset();}
        if(saved){router_profile_active=false;if(root==1&&state().page=="tool:routers"&&IsWindowVisible(hwnd)&&!IsIconic(hwnd)&&router_profile_epoch.load()==saved->approval){refresh_router_profiles();if(router_profiles_available&&!saved->id.empty()&&std::any_of(router_profiles_index.profiles.begin(),router_profiles_index.profiles.end(),[&](const auto& p){return p.id==saved->id;}))router_profile_selected=saved->id;router_library_status=saved->detail;router_prepare_status=saved->detail;build();}return;}
        if(!prepared||root!=1||state().page!="tool:routers"||!IsWindowVisible(hwnd)||IsIconic(hwnd)){router_profile_active=false;router_prepare_status.clear();return;}
        const bool saving=prepared->action==RouterAction::save_profile,reading=prepared->action==RouterAction::read_profile;
        try{
            auto still_selected=[&]{
                if(root!=1||state().page!="tool:routers"||route_epoch.load()!=prepared->epoch||!wifi_idle()||!IsWindowVisible(hwnd)||IsIconic(hwnd))return false;
                if(prepared->action!=RouterAction::manual&&(!store||router_profile_epoch.load()!=prepared->approval||!router_profile_active))return false;
                if(reading){auto index=saved_router_profiles(*store);if(index.revision!=prepared->revision||router_profile_selected!=prepared->id||router_profile_revision!=prepared->revision)return false;auto i=std::find_if(index.profiles.begin(),index.profiles.end(),[&](const auto& p){return p.id==prepared->id;});if(i==index.profiles.end()||i->identity.origin!=prepared->endpoint.origin.origin()||i->identity.kind!=prepared->endpoint.kind)return false;const auto pem=i->identity.trust=="system"?std::string{}:(router_saved_pem_id==i->id?router_saved_pem:std::string{});return pem==prepared->pem;}
                capture();auto current=router_endpoint(prepared->endpoint.kind,values()[target_id]);const auto pem=router_pem_endpoint==current.origin.origin()?router_pem:std::string{};
                if(saving&&(store->readonly()||saved_router_profiles(*store).revision!=prepared->revision))return false;
                return current.origin.origin()==prepared->endpoint.origin.origin()&&pem==prepared->pem;
            };
            const auto abort=[&](std::string status){router_profile_active=false;router_prepare_feedback(std::move(status));};
            if(!still_selected()||prepared->scope.raw_key.empty()||((saving||reading)&&prepared->scope.network_digest.empty())){abort("Сеть или адрес не подтверждены; повторите явный запрос. Данные входа не отправлялись.");return;}
            const auto kind=prepared->endpoint.kind==RouterKind::routeros?"RouterOS":"OpenWrt";
            router_prepare_feedback(prepared->scope.network_digest.empty()?"Локальный интерфейс подтверждён, профиль сети неизвестен":"Локальная сеть наблюдалась; подтвердите точную точку доступа");
            std::string question;if(saving)question=std::string("Сохранить защищённый профиль ")+kind+" · "+prepared->endpoint.origin.origin()+"?\n\nЛогин и пароль сохраняются только в зашифрованном хранилище текущей учётной записи Windows. Сеть и TLS будут подтверждены без отправки данных входа. Чтения или изменения роутера не будет.";
            else{question=std::string(reading?"Прочитать сохранённый профиль ":"Прочитать ")+kind+" · "+prepared->endpoint.origin.origin()+"?\n\nСистема, интерфейсы и DHCP через проверенный HTTPS; "+(prepared->pem.empty()?"системное доверие TLS.":"выбранный PEM.")+"\n"+(prepared->scope.loopback?"Локальный контроль на этом компьютере.":prepared->scope.network_digest.empty()?"Профиль сети неизвестен: только разовое ручное чтение, без сравнения.":"Подтверждение относится к наблюдавшейся локальной сети.")+"\nСнимок сохраняется локально. Конфигурация не изменяется.";if(reading)question+="\nДанные входа расшифровываются только после свежей точной проверки TLS и сети.";}
            if(MessageBoxW(hwnd,wide(question).c_str(),L"Подтверждение владельца",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES){abort(saving?"Сохранение отменено. Данные входа не отправлялись.":"Чтение отменено. Данные входа не отправлялись.");return;}
            if(!still_selected()){abort("Адрес, доверие, профиль или маршрут изменились; данные входа не отправлялись.");return;}
            if(saving){auto credentials=std::make_shared<RouterCredentials>();credentials->user=take_gateway_input(4952);credentials->pass=take_gateway_input(4953);validate_router_credentials(credentials->user,credentials->pass);
                router_prepare_busy=true;router_prepare_feedback("Проверяем TLS без данных входа и сохраняем защищённый профиль…");auto dir=directory;auto epoch=prepared->epoch,approval=prepared->approval;
                router_prepare_worker=std::jthread([this,dir=std::move(dir),endpoint=std::move(prepared->endpoint),pem=std::move(prepared->pem),scope=std::move(prepared->scope),revision=std::move(prepared->revision),credentials=std::move(credentials),epoch,approval](std::stop_token stop)mutable{
                    RouterLibraryResult result;result.approval=approval;try{Store own(dir,false,false);auto m=save_router_profile(own,revision,endpoint,scope,pem,credentials->user,credentials->pass,true,stop,[this,epoch,approval]{return route_epoch.load()==epoch&&router_profile_epoch.load()==approval;});result.id=std::move(m.id);result.detail="Профиль сохранён в защищённом хранилище. Данные входа не отправлялись.";}catch(...){result.detail="Профиль не сохранён: проверьте точную сеть, TLS и хранилище. Данные входа не отправлялись.";}credentials.reset();
                    {std::lock_guard lock(router_prepare_mutex);router_library_pending=std::move(result);}PostMessageW(hwnd,router_prepare_message,0,0);
                });return;}
            std::shared_ptr<RouterCredentials> key;if(!reading){key=std::make_shared<RouterCredentials>();key->user=take_gateway_input(4952);key->pass=take_gateway_input(4953);validate_router_credentials(key->user,key->pass);}else{RouterCredentials unused;unused.user=take_gateway_input(4952);unused.pass=take_gateway_input(4953);}
            if(worker.joinable())worker.join();Report initial;initial.title=prepared->endpoint.kind==RouterKind::routeros?"Роутер · RouterOS":"Роутер · OpenWrt";initial.target=prepared->endpoint.origin.origin();initial.route="HTTPS · собственная LAN";initial.started=utc_now();initial.state=TaskState::running;
            persist(initial);{std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}++report_generation;running=true;done=false;auto id=initial.id;auto epoch=prepared->epoch,approval=prepared->approval;router_profile_active=false;
            if(reading){router_saved_read_id=id;router_saved_result_id=id;auto dir=directory;worker=std::jthread([this,initial,dir=std::move(dir),profile=std::move(prepared->id),revision=std::move(prepared->revision),pem=std::move(prepared->pem),scope=std::move(prepared->scope),id,epoch,approval](std::stop_token stop)mutable{
                Report result;try{Store own(dir,true,false);result=read_saved_router_profile(own,revision,profile,scope,pem,true,stop,[this,epoch,approval]{return route_epoch.load()==epoch&&router_profile_epoch.load()==approval;});}catch(...){result=initial;result.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;result.result=stop.stop_requested()?"router_cancelled":"router_failed";result.finished=utc_now();result.facts.push_back({"Роутер","error",stop.stop_requested()?"Чтение остановлено. Снимок не подтверждён.":"Сохранённый контекст или защищённые данные не подтверждены. Снимок не получен.",0});}result.id=id;
                {std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
            });}else{worker=std::jthread([this,endpoint=std::move(prepared->endpoint),key=std::move(key),pem=std::move(prepared->pem),scope=std::move(prepared->scope),id,epoch](std::stop_token stop)mutable{
                auto result=diagnose_router(endpoint,key->user,key->pass,stop,pem,scope,[this,epoch]{return route_epoch.load()==epoch;});key.reset();result.id=id;
                {std::lock_guard lock(live_mutex);live=std::move(result);}done=true;PostMessageW(hwnd,done_message,0,0);
            });}root=1;show_report(id);tray();
        }catch(const std::exception& e){router_profile_active=false;router_prepare_busy=false;router_prepare_feedback(std::string("Действие не начато: ")+e.what());}
    }
    std::vector<Report> earlier_router_snapshots(const Report& r){
        std::vector<Report> out;for(const auto& old:history)if(old.id<r.id&&router_reports_comparable(old,r)){out.push_back(old);if(out.size()>=20)break;}return out;
    }
    void choose_router_comparison(std::int64_t id){
        const auto current=std::find_if(history.begin(),history.end(),[&](const auto& r){return r.id==id;});if(current==history.end())return;
        const auto after=*current;auto candidates=earlier_router_snapshots(after);if(candidates.empty())return;
        HMENU menu=CreatePopupMenu();if(!menu)return;for(std::size_t n=0;n<candidates.size();++n)AppendMenuW(menu,MF_STRING,static_cast<UINT_PTR>(n+1),wide(candidates[n].started).c_str());
        POINT point{};GetCursorPos(&point);auto selected=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,point.x,point.y,0,hwnd,nullptr);DestroyMenu(menu);if(!selected||selected>candidates.size())return;
        auto report=compare_router_reports(candidates[selected-1],after);persist(report);show_report(report.id);
    }
    float router_view(float w){
        label("Роутеры · только чтение",0,8,w,36,22,true);
        label("RouterOS v7 REST / OpenWrt ubus. Только свой локальный IPv4 и HTTPS. Нужны разрешение владельца, включённый API и доверенный сертификат. Ручной вход не сохраняется. Защищённый профиль создаётся только по явной команде. Сравнение только для полной пары одной сети/TLS.",0,50,w,105,14,false,false,palette.muted);
        edit(target_id,"https://192.168.1.1",0,160,w,38);
        auto credential=[&](int id,const wchar_t* cue,bool mask){auto field=widget(L"EDIT","",id,0,mask?252:206,w,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|(mask?ES_PASSWORD:0));SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(field,EM_SETLIMITTEXT,mask?512:128,0);SendMessageW(field,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(cue));};
        credential(4952,L"Логин",false);credential(4953,L"Пароль",true);
        button("Выбрать сертификат PEM",0,300,w-96,38,[this]{select_router_ca();},false,nullptr,25620);button("Сбросить",w-88,300,88,38,[this]{router_pem.clear();router_pem_endpoint.clear();build();},false,nullptr,25621);
        label(router_pem.empty()?"Доверие: системное хранилище Windows":"Собственный сертификат выбран для "+router_pem_endpoint,0,344,w,47,13,false,false,palette.muted);
        auto half=(w-8)/2;auto ros=button("Прочитать RouterOS",0,397,half,42,[this]{start_router(RouterKind::routeros);},true,nullptr,25611);auto ow=button("Прочитать OpenWrt",half+8,397,half,42,[this]{start_router(RouterKind::openwrt);},true,nullptr,25612);EnableWindow(ros,!router_prepare_busy);EnableWindow(ow,!router_prepare_busy);
        auto prep=label(router_prepare_status.empty()?"Перед подтверждением читается точная локальная сеть.":router_prepare_status,0,444,w,45,12,false,false,palette.muted);SetWindowLongPtrW(prep,GWLP_ID,25610);
        if(!router_prepare_busy)refresh_router_profiles();const bool available=router_profiles_available&&store&&!store->readonly()&&!router_prepare_busy&&wifi_idle();
        auto save_ros=button("Сохранить профиль RouterOS",0,495,half,38,[this]{start_router(RouterKind::routeros,RouterAction::save_profile);},false,nullptr,25613);auto save_ow=button("Сохранить профиль OpenWrt",half+8,495,half,38,[this]{start_router(RouterKind::openwrt,RouterAction::save_profile);},false,nullptr,25614);EnableWindow(save_ros,available);EnableWindow(save_ow,available);
        float y=542;section_heading("Защищённые профили (DPAPI)",0,y,w);y+=29;
        auto count=label(router_profiles_available?"Сохранено: "+std::to_string(router_profiles_index.profiles.size())+" · только метаданные":"Защищённый список недоступен",0,y,w,26,13,true,true,palette.muted);SetWindowLongPtrW(count,GWLP_ID,25619);y+=29;
        if(router_profiles_available){for(const auto& m:router_profiles_index.profiles){const auto title=router_profile_title(m);auto ctl=dense_button("Выбрать сохранённый профиль "+title,title,0,y,w,32,[this,id=m.id,revision=router_profile_revision]{choose_router_profile(id,revision);},router_profile_selected==m.id);fit_text(ctl,title);EnableWindow(ctl,!router_prepare_busy&&wifi_idle());y+=37;}}
        auto chosen=selected_router_profile();auto selected=label(chosen?router_profile_title(*chosen):"Профиль не выбран",0,y,w,29,14,true,true,palette.accent);SetWindowLongPtrW(selected,GWLP_ID,25618);fit_text(selected,chosen?router_profile_title(*chosen):"Профиль не выбран");y+=33;
        if(chosen){label(chosen->identity.trust=="system"?"Доверие: системное TLS · выбор проверяется перед чтением":router_saved_pem_id==chosen->id?"PEM выбран · точный отпечаток проверяется до расшифровки":"Требуется заново выбрать исходный PEM",0,y,w,32,12,false,true,palette.muted);y+=34;}
        auto choose_pem=button("Выбрать PEM сохранённого профиля",0,y,w-96,32,[this]{choose_saved_router_pem();},false,nullptr,25617);auto reset_pem=dense_button("Сбросить PEM профиля","Сброс PEM",w-88,y,88,32,[this]{router_saved_pem.clear();router_saved_pem_id.clear();build();},false,25622,12);EnableWindow(choose_pem,chosen&&chosen->identity.trust!="system"&&!router_prepare_busy&&wifi_idle());EnableWindow(reset_pem,!router_saved_pem.empty()&&!router_prepare_busy&&wifi_idle());y+=36;
        auto read=button("Прочитать сохранённый профиль",0,y,half,38,[this]{start_saved_router();},true,nullptr,25615);auto remove=button("Удалить сохранённый профиль",half+8,y,half,38,[this]{remove_saved_router_profile();},false,nullptr,25616);EnableWindow(read,chosen&&router_profiles_available&&!router_prepare_busy&&wifi_idle()&&(chosen->identity.trust=="system"||router_saved_pem_id==chosen->id));EnableWindow(remove,chosen&&available);y+=42;
        if(!router_library_status.empty()){auto status=label(router_library_status,0,y,w,42,13,false,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,25623);y+=47;}if(router_prepare_busy)router_prepare_feedback(router_prepare_status);
        label("Локальная история снимков",0,y,w,30,16,true);y+=37;unsigned n=0;
        for(const auto& r:history)if((r.title=="Роутер · RouterOS"||r.title=="Роутер · OpenWrt")&&r.state!=TaskState::running){
            tile(r.title+" · "+r.target,task_result_title(r)+" · "+r.started+(router_snapshot_scope(r)?" · сеть подтверждена":" · сеть не подтверждена"),0,y,w,67,[this,id=r.id]{show_report(id);});y+=73;
            if(!earlier_router_snapshots(r).empty()){button("Сравнить с полным снимком…",0,y,w,38,[this,id=r.id]{choose_router_comparison(id);});y+=45;}
            if(++n==10)break;
        }
        return y+12;
    }
    bool wifi_idle()const{return !running&&!watch_busy&&!scan_running&&!source_running&&!subscription_running&&!dpi_scanning&&!dns_running&&!tv_loading&&!route_recovery_required&&(!route_busy()||route_phase==RouteHostPhase::ready);}
    void radio_leave(){
        if(radio_busy){radio_discard=true;if(worker.joinable())worker.request_stop();}
        std::lock_guard lock(radio_mutex);radio_data={};radio_series.clear();radio_note.clear();radio_started=false;
    }
    void start_radio(bool meter){
        if(!wifi_idle()){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(worker.joinable())worker.join();Report initial;initial.title="Радиомонитор Windows";initial.target="local://wwan";initial.route="Локальный системный WinRT";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}
        {std::lock_guard lock(radio_mutex);radio_data={};radio_series.clear();radio_note="Чтение профилей Windows…";}
        radio_started=true;radio_busy=true;radio_meter=meter;radio_discard=false;++report_generation;running=true;done=false;
        worker=std::jthread([this,initial,meter](std::stop_token stop){
            Report r=initial;unsigned measured=0,wwan=0,with_bars=0;
            try{
                unsigned rounds=meter?90:1;
                for(unsigned n=0;n<rounds&&!stop.stop_requested();++n){
                    auto current=read_mobile_radio();++measured;wwan=static_cast<unsigned>(current.mobile.size());with_bars=static_cast<unsigned>(std::count_if(current.mobile.begin(),current.mobile.end(),[](const auto& p){return p.bars.has_value();}));
                    {std::lock_guard lock(radio_mutex);if(!radio_discard){
                        std::map<std::array<std::uint8_t,16>,unsigned> present;
                        for(const auto& p:current.mobile)if(p.adapter_key){++present[*p.adapter_key];}
                        std::erase_if(radio_series,[&](const auto& row){return !present.contains(row.first)||present[row.first]!=1;});
                        for(const auto& p:current.mobile)if(p.adapter_key&&present[*p.adapter_key]==1){auto& series=radio_series[*p.adapter_key];series.push_back(p.bars);if(series.size()>60)series.erase(series.begin());}
                        radio_data=std::move(current);radio_note=wwan?"Локальные показания Windows · "+utc_now():"Windows не предоставила WWAN-профилей. Это не доказательство отсутствия модема.";
                    }}
                    PostMessageW(hwnd,radio_message,0,0);
                    if(!wwan)break;
                    if(n+1<rounds)for(unsigned wait=0;wait<20&&!stop.stop_requested();++wait)std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                r.state=stop.stop_requested()?TaskState::cancelled:TaskState::completed;r.result=stop.stop_requested()?"cancelled":wwan?"radio_observed":"radio_no_wwan_profiles";
                r.facts.push_back({"WinRT","observed","Замеров: "+std::to_string(measured)+"; WWAN-профилей: "+std::to_string(wwan)+"; с показанием шкалы: "+std::to_string(with_bars)+". Идентификаторы адаптеров, SIM и координаты в отчёте отсутствуют.",0});
            }catch(const std::exception& e){r.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;r.result="radio_unavailable";r.facts.push_back({"WinRT","error","Системный интерфейс или данные WWAN недоступны",0});std::lock_guard lock(radio_mutex);if(!radio_discard)radio_note=e.what();}
            r.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(r);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    float radio_view(float w){
        MobileRadioSnapshot data;std::map<std::array<std::uint8_t,16>,std::vector<std::optional<unsigned>>> series;std::string note;
        {std::lock_guard lock(radio_mutex);data=radio_data;series=radio_series;note=radio_note;}
        float y=8;auto half=(w-10)/2;label("Радиомонитор",0,y,w,38,23,true);y+=44;
        label("Фактические WWAN-профили Windows: сигнал 0–5 делений, технология и регистрация. Wi-Fi измеряется отдельно в dBm.",0,y,w,62,14,false,false,palette.muted);y+=70;
        if(radio_busy){button("Остановить измерение",0,y,w,40,report_cancel_action(),true);y+=48;}
        else{button("Обновить WWAN",0,y,half,40,[&]{start_radio(false);},true,nullptr,4591);button("90 замеров",half+10,y,half,40,[&]{start_radio(true);});y+=48;}
        button("Wi-Fi · сигнал и эфир",0,y,half,36,[&]{push("tool:wifi");});button("Карта покрытия",half+10,y,half,36,[&]{push("radio-survey");},true);y+=44;
        if(!radio_started){label("Нажмите «Обновить WWAN». До чтения системного API показания отсутствуют.",0,y,w,54,14,false,false,palette.muted);y+=62;}
        if(!note.empty()){label(note,0,y,w,72,14,false,false,palette.muted);y+=80;}
        if(radio_started){label("Профилей Windows: "+std::to_string(data.profiles_examined)+" · WWAN: "+std::to_string(data.mobile.size())+" · не определено: "+std::to_string(data.unclassified),0,y,w,45,13,true);y+=51;}
        unsigned index=0;
        for(const auto& p:data.mobile){
            ++index;panel(0,y,w,190);
            label("Сотовый профиль "+std::to_string(index),12,y+7,w-24,28,16,true,true);
            label(p.bars?std::to_string(*p.bars)+" / 5 делений":"Уровень сигнала не предоставлен",12,y+37,w-24,27,17,true,true,palette.accent);
            for(unsigned b=0;b<5;++b){auto ht=12.f+4*b;line(15+b*21,y+93-ht,16,ht,p.bars&&b<*p.bars?palette.accent:palette.border);}
            label(p.data_class?radio_data_class(*p.data_class):"Класс данных не предоставлен",12,y+99,w-24,26,14,false,true);
            label(p.registration?radio_registration(*p.registration):"Регистрация неизвестна",12,y+128,w-24,26,14,false,true);
            label(p.connectivity?radio_connectivity(*p.connectivity):"Подключение неизвестно",12,y+157,w-24,26,13,false,true,palette.muted);
            y+=198;
            if(p.adapter_key){auto it=series.find(*p.adapter_key);if(it!=series.end()&&!it->second.empty()){
                panel(0,y,w,104);label("История делений · только фактические замеры",12,y+6,w-24,24,13,true,true);
                auto bar=(w-30)/static_cast<float>(std::max<std::size_t>(20,it->second.size()));for(std::size_t i=0;i<it->second.size();++i){auto value=it->second[i];if(!value)continue;const float ht=std::max(2.f,55.f*(*value)/5.f);line(15+bar*i,y+90-ht,std::max(1.f,bar-1),ht,palette.accent);}
                y+=112;
            }}
        }
        label("CID, PCI, соседние соты и точный dBm требуют поддерживаемого модема и доступа оператора. RNDIS/USB-раздача не выдаёт их Windows; неподтверждённые значения не показываются.",0,y,w,86,13,false,false,palette.muted);return y+96;
    }
    void reset_survey_view(){survey_zoom=1;survey_pan_x=survey_pan_y=0;survey_selection.clear();}
    void refresh_survey_map(){survey_projection=project_radio_map(survey_rows,survey_towers,survey_neighbors);reset_survey_view();}
    void clear_survey(){survey_rows.clear();survey_towers.clear();survey_projection={};survey_note.clear();reset_survey_view();if(survey_surface)InvalidateRect(survey_surface,nullptr,FALSE);}
    void import_survey(bool catalog){
        auto path=file_dialog(false,catalog?L"Справочник ContourScope CLF\0*.clf\0\0":L"Журнал ContourScope CSV / KML\0*.csv;*.kml\0\0",nullptr);if(path.empty())return;
        try{
            std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Не удалось открыть выбранный файл");
            constexpr std::size_t limit=16*1024*1024;std::string bytes(limit+1,'\0');in.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));auto count=in.gcount();if(!count||count>static_cast<std::streamsize>(limit)||in.bad())throw std::runtime_error("Файл пуст или больше 16 МБ");
            bytes.resize(static_cast<std::size_t>(count));struct Erase{std::string& value;~Erase(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}} erase{bytes};
            if(catalog){auto parsed=parse_android_clf(bytes);auto projection=project_radio_map(survey_rows,parsed.rows,survey_neighbors);survey_note="Станций в импортированном справочнике: "+std::to_string(parsed.rows.size())+" · пропущено "+std::to_string(parsed.skipped);survey_towers=std::move(parsed.rows);survey_projection=std::move(projection);}
            else{bool kml=_wcsicmp(path.extension().c_str(),L".kml")==0;auto parsed=kml?parse_android_survey_kml(bytes):parse_android_survey_csv(bytes);auto projection=project_radio_map(parsed.rows,survey_towers,survey_neighbors);survey_note="Измерений импортировано: "+std::to_string(parsed.rows.size())+" · пропущено "+std::to_string(parsed.skipped)+(kml?" · KML без идентификаторов сот":"");survey_rows=std::move(parsed.rows);survey_projection=std::move(projection);}
            reset_survey_view();build();
        }catch(const std::exception& e){survey_note=std::string("Импорт не выполнен: ")+e.what();build();}
    }
    std::pair<double,double> survey_xy(const RadioMapPoint& p,RECT r)const{
        const auto sx=std::max(1.0,static_cast<double>(r.right-r.left)-36)/std::max(0.05,survey_projection.width_km);
        const auto sy=std::max(1.0,static_cast<double>(r.bottom-r.top)-36)/std::max(0.05,survey_projection.height_km);
        const auto scale=std::min(sx,sy)*survey_zoom;
        return {static_cast<double>(r.right+r.left)/2+survey_pan_x+p.x*scale,static_cast<double>(r.bottom+r.top)/2+survey_pan_y-p.y*scale};
    }
    void survey_select(HWND surface,POINT pointer){
        RECT r{};GetClientRect(surface,&r);const RadioMapPoint* nearest=nullptr;double d=144;
        for(const auto& p:survey_projection.points){auto [x,y]=survey_xy(p,r);auto v=(x-pointer.x)*(x-pointer.x)+(y-pointer.y)*(y-pointer.y);if(v<=d){d=v;nearest=&p;}}
        if(!nearest){survey_selection="Выберите точку измерения или станцию.";return;}
        if(nearest->station&&nearest->index<survey_towers.size()){
            const auto& t=survey_towers[nearest->index];survey_selection=(t.name.empty()?"Станция":t.name)+" · "+t.rat+" "+t.mcc+t.mnc+" · CID "+std::to_string(t.cid)+" · координаты из справочника";
            if(t.point)survey_selection+=" · "+std::to_string(t.point->lat)+", "+std::to_string(t.point->lon);
        }else if(!nearest->station&&nearest->index<survey_rows.size()){
            const auto& s=survey_rows[nearest->index];survey_selection=s.rat+" · "+(s.dbm?std::to_string(*s.dbm)+" dBm":"сигнал неизвестен")+" · "+(s.cid?"CID "+std::to_string(*s.cid):"без CID");
            if(s.point)survey_selection+=" · "+std::to_string(s.point->lat)+", "+std::to_string(s.point->lon);
        }
    }
    static LRESULT CALLBACK survey_proc(HWND surface,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
        auto* app=reinterpret_cast<App*>(data);if(!app)return DefSubclassProc(surface,msg,wp,lp);
        if(msg==WM_PAINT||msg==WM_PRINTCLIENT){
            PAINTSTRUCT ps{};HDC dc=msg==WM_PAINT?BeginPaint(surface,&ps):reinterpret_cast<HDC>(wp);RECT r{};GetClientRect(surface,&r);
            auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};
            auto bg=CreateSolidBrush(rgb(app->palette.panel));FillRect(dc,&r,bg);DeleteObject(bg);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,rgb(app->palette.muted));
            auto grid=CreatePen(PS_SOLID,1,rgb(app->palette.border));auto old=SelectObject(dc,grid);
            for(int i=1;i<5;i++){int x=r.right*i/5,y=r.bottom*i/5;MoveToEx(dc,x,0,nullptr);LineTo(dc,x,r.bottom);MoveToEx(dc,0,y,nullptr);LineTo(dc,r.right,y);}
            SelectObject(dc,old);DeleteObject(grid);
            if(app->survey_projection.points.empty()){const wchar_t* empty=L"Нет измерений с координатами";DrawTextW(dc,empty,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);}
            else{
                // Draw measured route segments only between consecutive same-SIM points, no interpolated heatmap.
                auto route=CreatePen(PS_SOLID,1,rgb(app->palette.muted));auto prevpen=SelectObject(dc,route);std::map<std::string,std::pair<const RadioMapPoint*,std::int64_t>> previous;
                if(app->survey_projection.points.size()<=8192)for(const auto& p:app->survey_projection.points)if(!p.station&&p.index<app->survey_rows.size()){
                    const auto& row=app->survey_rows[p.index];if(row.serving==false||row.sim.empty())continue;auto previous_it=previous.find(row.sim);
                    if(previous_it!=previous.end()){auto [last,time]=previous_it->second;if(row.time>=time&&row.time-time<=120000&&std::hypot(p.x-last->x,p.y-last->y)<=5){auto [x1,y1]=app->survey_xy(*last,r);auto [x2,y2]=app->survey_xy(p,r);MoveToEx(dc,static_cast<int>(x1),static_cast<int>(y1),nullptr);LineTo(dc,static_cast<int>(x2),static_cast<int>(y2));}}
                    previous[row.sim]={&p,row.time};
                }
                SelectObject(dc,prevpen);DeleteObject(route);
                HBRUSH brushes[]={CreateSolidBrush(RGB(105,208,157)),CreateSolidBrush(RGB(230,179,93)),CreateSolidBrush(RGB(229,105,111)),CreateSolidBrush(RGB(164,171,180)),CreateSolidBrush(RGB(150,133,240))};
                auto oldpen=SelectObject(dc,GetStockObject(NULL_PEN));auto saved=SelectObject(dc,brushes[0]);std::size_t visible=0;
                for(const auto& p:app->survey_projection.points){auto [x,y]=app->survey_xy(p,r);if(x>=-5&&x<=r.right+5&&y>=-5&&y<=r.bottom+5)++visible;}
                std::size_t stride=std::max<std::size_t>(1,(visible+8191)/8192),seen=0;
                for(const auto& p:app->survey_projection.points){auto [x,y]=app->survey_xy(p,r);if(x< -5||x>r.right+5||y< -5||y>r.bottom+5)continue;if(seen++%stride)continue;
                    auto color=p.station?4:!p.dbm?3:*p.dbm>=-85?0:*p.dbm>=-105?1:2;SelectObject(dc,brushes[color]);int a=static_cast<int>(x),b=static_cast<int>(y);if(p.station)Rectangle(dc,a-5,b-5,a+6,b+6);else Ellipse(dc,a-3,b-3,a+4,b+4);}
                SelectObject(dc,saved);SelectObject(dc,oldpen);for(auto brush:brushes)DeleteObject(brush);
                if(stride>1){auto caption=L"Прорежены точки только для отображения";TextOutW(dc,8,7,caption,static_cast<int>(wcslen(caption)));}
                auto north=L"С ↑";TextOutW(dc,std::max(2L,r.right-37),5,north,3);
            }
            if(msg==WM_PAINT)EndPaint(surface,&ps);return 0;
        }
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_MOUSEWHEEL){app->survey_zoom=std::clamp(app->survey_zoom*(GET_WHEEL_DELTA_WPARAM(wp)>0?1.25:0.8),1.0,24.0);InvalidateRect(surface,nullptr,FALSE);return 0;}
        if(msg==WM_LBUTTONDOWN){app->survey_drag=true;app->survey_moved=false;app->survey_pointer={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};SetCapture(surface);return 0;}
        if(msg==WM_MOUSEMOVE&&app->survey_drag){POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};auto dx=p.x-app->survey_pointer.x,dy=p.y-app->survey_pointer.y;if(dx||dy){app->survey_moved=true;app->survey_pan_x=std::clamp(app->survey_pan_x+dx,-20000.0,20000.0);app->survey_pan_y=std::clamp(app->survey_pan_y+dy,-20000.0,20000.0);app->survey_pointer=p;InvalidateRect(surface,nullptr,FALSE);}return 0;}
        if(msg==WM_LBUTTONUP&&app->survey_drag){app->survey_drag=false;ReleaseCapture();if(!app->survey_moved){app->survey_select(surface,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});if(auto label=GetDlgItem(app->viewport,4595)){SetWindowTextW(label,wide(app->survey_selection).c_str());InvalidateRect(label,nullptr,FALSE);}}return 0;}
        if(msg==WM_CAPTURECHANGED)app->survey_drag=false;
        return DefSubclassProc(surface,msg,wp,lp);
    }
    float radio_survey_view(float w){
        float y=8;auto half=(w-10)/2;label("Карта покрытия",0,y,w,38,23,true);y+=44;
        label("Импорт журнала CSV/KML или справочника CLF из Android. Локальная схема без интернет-карт и выдуманных БС. CSV/CLF до 16 МБ, KML до 2 МБ; данные в памяти до скрытия/очистки.",0,y,w,90,14,false,false,palette.muted);y+=98;
        button("Импорт CSV / KML",0,y,half,40,[&]{import_survey(false);},true,nullptr,4592);button("Импорт CLF",half+10,y,half,40,[&]{import_survey(true);},false,nullptr,4593);y+=48;
        button(survey_neighbors?"Соседние: все":"Только маршрут",0,y,half,36,[&]{survey_neighbors=!survey_neighbors;refresh_survey_map();build();});button("Очистить данные",half+10,y,half,36,[&]{clear_survey();build();});y+=44;
        if(!survey_note.empty()){auto status=label(survey_note,0,y,w,56,14,false,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,4594);y+=62;}
        label("Измерений: "+std::to_string(survey_rows.size())+" · станций в CLF: "+std::to_string(survey_towers.size())+" · точек на схеме: "+std::to_string(survey_projection.points.size()),0,y,w,44,13,true);y+=50;
        if(!survey_projection.points.empty()){
            button("−",0,y,w/3-6,32,[&]{survey_zoom=std::max(1.0,survey_zoom/1.5);InvalidateRect(survey_surface,nullptr,FALSE);});button("Вписать",w/3+3,y,w/3-6,32,[&]{reset_survey_view();InvalidateRect(survey_surface,nullptr,FALSE);});button("+",2*w/3+6,y,w/3-6,32,[&]{survey_zoom=std::min(24.0,survey_zoom*1.5);InvalidateRect(survey_surface,nullptr,FALSE);});y+=40;
        }
        if(!survey_surface){survey_surface=CreateWindowExW(0,L"STATIC",L"Локальная схема покрытия",WS_CHILD|SS_NOTIFY,0,0,1,1,viewport,reinterpret_cast<HMENU>(4596),instance,nullptr);if(!survey_surface)throw std::runtime_error("Схема недоступна");SetWindowSubclass(survey_surface,survey_proc,5,reinterpret_cast<DWORD_PTR>(this));}
        survey_visible=true;survey_y=y;survey_height=std::clamp(w*.7f,230.f,420.f);y+=survey_height+10;
        label("● зелёный ≥ −85 dBm · ● янтарный ≥ −105 · ● красный слабее · ● серый неизвестно · ■ фиолетовый станция из CLF",0,y,w,62,12,false,false,palette.muted);y+=68;
        auto selection=label(survey_selection.empty()?"Нажмите на точку, чтобы узнать фактические данные. Перетаскивание и масштаб доступны на схеме.":survey_selection,0,y,w,76,13,false,false,palette.muted);SetWindowLongPtrW(selection,GWLP_ID,4595);y+=82;
        return y+10;
    }
    void start_wifi(bool active,std::string adapter={}){
        if(!wifi_idle()){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(active&&MessageBoxW(hwnd,L"Запросить свежее сканирование Wi-Fi у Windows? Сеть не переподключается; при сканировании возможна краткая задержка.",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        if(worker.joinable())worker.join();
        Report initial;initial.title=adapter.empty()?"Wi-Fi: локальная диагностика":"Wi-Fi: измерение сигнала";initial.target="local://wifi";initial.route="Локальный WLAN API Windows";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}
        wifi_started=true;wifi_busy=true;wifi_meter=!adapter.empty();wifi_page=0;++report_generation;running=true;done=false;
        if(wifi_meter){std::lock_guard lock(wifi_mutex);wifi_samples.clear();}
        worker=std::jthread([this,active,adapter=std::move(adapter),initial](std::stop_token stop){
            Report r=initial;
            try{
                if(adapter.empty()){
                    auto result=wifi_snapshot(active,stop);
                    r.state=result.cancelled?TaskState::cancelled:(result.access_denied||result.adapters.empty())?TaskState::failed:TaskState::completed;
                    r.result=result.cancelled?"wifi_cancelled":result.access_denied?"wifi_denied":result.fresh_scan?"wifi_scan":result.adapters.empty()?"wifi_unavailable":"wifi_cache";
                    r.facts.push_back({"WLAN","observed","Интерфейсов: "+std::to_string(result.adapters.size())+"; сетей BSS: "+std::to_string(result.networks.size())+"; "+(result.fresh_scan?"новое сканирование подтверждено":"свежесть не подтверждена"),0});
                    if(result.access_denied)r.facts.push_back({"WLAN","warning","Проверка заблокирована разрешениями Windows; список не выдумывается",0});
                    // SSID/BSSID and AP data stay in memory, not persisted in task history.
                    {std::lock_guard lock(wifi_mutex);wifi_data=std::move(result);}
                }else{
                    std::size_t measured=0,rssi_count=0;std::string last_bssid;
                    for(unsigned n=0;n<90&&!stop.stop_requested();++n){
                        auto sample=wifi_signal(adapter);
                        if(sample.rssi||sample.quality){++measured;if(sample.rssi)++rssi_count;}
                        {std::lock_guard lock(wifi_mutex);
                            if(sample.bssid!=last_bssid){wifi_samples.clear();last_bssid=sample.bssid;}
                            wifi_samples.push_back(std::move(sample));if(wifi_samples.size()>90)wifi_samples.erase(wifi_samples.begin());
                        }
                        PostMessageW(hwnd,wifi_message,0,0);
                        if(n<89)for(unsigned wait=0;wait<12&&!stop.stop_requested();++wait)std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                    r.state=stop.stop_requested()?TaskState::cancelled:measured?TaskState::completed:TaskState::failed;r.result=measured?"wifi_meter":"wifi_unavailable";
                    r.facts.push_back({"WLAN","observed","Замеров: "+std::to_string(measured)+"; с реальным RSSI: "+std::to_string(rssi_count)+"; смена BSSID начинает новую серию",0});
                }
            }catch(const std::exception& e){r.state=TaskState::failed;r.result="wifi_unavailable";r.facts.push_back({"WLAN","error","Не удалось выполнить локальное измерение",0});}
            r.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(r);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    float wifi_view(float w){
        WifiSnapshot snapshot;std::vector<WifiSignal> samples;{std::lock_guard lock(wifi_mutex);snapshot=wifi_data;samples=wifi_samples;}
        label("Wi-Fi",0,8,w,36,24,true);
        label("Локальный анализ эфира Windows. SSID и BSSID остаются в оперативной памяти; к сетям автоматически не подключаемся.",0,48,w,58,14,false,false,palette.muted);
        const auto half=(w-10)/2;
        if(wifi_busy){button(wifi_meter?"Остановить измеритель":"Отменить сканирование",0,114,w,40,report_cancel_action(),true);}
        else{button("Сканировать Wi-Fi",0,114,half,40,[&]{start_wifi(true);},true);button("Список Windows",half+10,114,half,40,[&]{start_wifi(false);});}
        float y=164;
        if(!wifi_started){label("Нажмите «Сканировать» для нового замера или «Список Windows» для просмотра кеша.",0,y,w,54);return y+66;}
        if(wifi_busy&&!wifi_meter){label("Ожидание ответа WLAN API…",0,y,w,32,14);y+=38;}
        if(snapshot.access_denied){label("Windows не разрешает доступ к сведениям Wi-Fi. Проверьте разрешение на местоположение в системных настройках.",0,y,w,58,14,false,false,palette.muted);y+=64;}
        for(const auto& a:snapshot.adapters){
            panel(0,y,w,124);
            label(a.name,12,y+7,w-24,25,16,true,true);
            auto connected=a.connected_ssid.empty()?a.detail:a.connected_ssid+" · "+a.security;
            label(connected,12,y+35,w-24,27,14,false,true);
            auto link=a.quality>=0?"Качество "+std::to_string(a.quality)+"% · "+std::to_string(a.rx_bits/1000000)+"/"+std::to_string(a.tx_bits/1000000)+" Мбит/с (согласованная скорость)":"Нет сведений о качестве текущего соединения";
            label(link,12,y+61,w-24,25,12,false,true,palette.muted);
            if(!a.connected_bssid.empty()&&!wifi_busy)button("Измеритель сигнала · 90 замеров",12,y+87,w-24,30,[this,id=a.id]{start_wifi(false,id);},true);
            y+=132;
        }
        if(!samples.empty()){
            panel(0,y,w,140);const auto& last=samples.back();
            label(last.ssid.empty()?"Измеритель сигнала":last.ssid+" · "+last.bssid,12,y+6,w-24,24,14,true,true);
            auto value=last.rssi?std::to_string(*last.rssi)+" dBm":last.quality?std::to_string(*last.quality)+"% качества":"Нет замера";
            label(value+" · "+last.detail,12,y+30,w-24,28,14,true,true,palette.accent);
            const bool dbm=last.rssi.has_value();const float base=y+116,bar=(w-30)/static_cast<float>(std::max<std::size_t>(samples.size(),20));
            for(std::size_t i=0;i<samples.size();++i){auto v=dbm?samples[i].rssi:samples[i].quality;if(!v)continue;const auto fraction=dbm?std::clamp((*v+100)/70.f,0.f,1.f):std::clamp(*v/100.f,0.f,1.f);const float ht=std::max(1.f,54.f*fraction);line(15+bar*i,base-ht,std::max(1.f,bar-1),ht,palette.accent);}
            label(dbm?"Шкала RSSI −100…−30 dBm":"Шкала качества Windows 0…100%",12,y+116,w-24,20,12,false,true,palette.muted);
            y+=148;
        }
        for(const auto& note:snapshot.notes){label(note,0,y,w,44,13,false,false,palette.muted);y+=49;}
        label(std::to_string(snapshot.networks.size())+" BSS · "+(snapshot.fresh_scan?"сканирование завершено":"кеш / свежесть не подтверждена"),0,y,w,36,16,true);y+=42;
        const int bands[]={0,24,5,6,60};const char* titles[]={"Все","2,4","5","6","60"};
        auto bw=(w-24)/5;for(int i=0;i<5;++i)button(titles[i],i*(bw+6),y,bw,32,[this,v=bands[i]]{capture();wifi_filter=v;wifi_page=0;build();},wifi_filter==bands[i]);y+=40;
        edit(code_id,"Найти SSID или BSSID",0,y,w-92,36);button("Найти",w-84,y,84,36,[&]{capture();wifi_page=0;build();});y+=44;
        auto fold=[](std::string v){auto ws=wide(v);if(!ws.empty())CharLowerBuffW(ws.data(),static_cast<DWORD>(ws.size()));return utf8(ws);};auto query=fold(values()[code_id]);
        std::vector<const WifiNetwork*> rows;for(const auto& n:snapshot.networks)if((!wifi_filter||n.channel.band==wifi_filter)&&(query.empty()||fold(n.ssid+" "+n.bssid).find(query)!=std::string::npos))rows.push_back(&n);
        if(rows.empty()){label("Нет подходящих сетей. Измените фильтр или повторите сканирование.",0,y,w,50,14);return y+60;}
        const auto pages=(rows.size()+11)/12;wifi_page=std::min(wifi_page,pages-1);label(std::to_string(rows.size())+" · стр. "+std::to_string(wifi_page+1)+"/"+std::to_string(pages),0,y,w,25,13,false,false,palette.muted);y+=30;
        for(std::size_t i=wifi_page*12;i<std::min(rows.size(),(wifi_page+1)*12);++i){
            const auto& n=*rows[i];panel(0,y,w,106,n.connected);
            auto signal=n.rssi?std::to_string(n.rssi)+" dBm":n.quality>=0?std::to_string(n.quality)+"%":"—";
            label(n.ssid+(n.connected?" · подключено":""),12,y+6,w-122,26,16,true,true);
            label(signal,w-106,y+6,94,26,16,true,true,palette.accent);
            std::string width=n.info.intervals.empty()?"ширина неизвестна":n.info.intervals.size()>1?"80+80 МГц":std::to_string(n.info.intervals.front().width)+" МГц";
            label(n.bssid+" · "+wifi_band_name(n.channel.band)+" · "+(n.mhz?std::to_string(n.mhz)+" МГц":"частота неизвестна")+(n.channel.channel?" · CH "+std::to_string(n.channel.channel):""),12,y+32,w-24,22,13,false,true,palette.muted);
            label(width+" · "+n.info.security+" · "+n.phy,12,y+53,w-24,24,13,false,true,n.info.open||n.info.legacy_privacy?0xe0a86b:palette.text);
            std::string last=n.age_seconds>=0?"Замер "+std::to_string(n.age_seconds)+" с назад":"Возраст замера неизвестен";
            if(n.connected&&!n.info.intervals.empty()){std::size_t overlaps=0,unknown=0;for(const auto& other:snapshot.networks)if(other.adapter_id==n.adapter_id&&other.bssid!=n.bssid&&other.channel.band==n.channel.band){if(other.info.intervals.empty())++unknown;else if(wifi_overlaps(n,other))++overlaps;}last+=" · пересечение "+std::to_string(overlaps)+"; неизвестная ширина "+std::to_string(unknown);}
            label(last,12,y+78,w-24,22,12,false,true,palette.muted);
            y+=114;
        }
        if(wifi_page>0)button("Назад",0,y,half,36,[&]{--wifi_page;build();});if(wifi_page+1<pages)button("Далее",half+10,y,half,36,[&]{++wifi_page;build();});return y+52;
    }
    using DavOperation=std::function<DavReply(const DavClient&,std::stop_token)>;
    void start_dav(std::shared_ptr<DavClient> client,std::string action,std::string directory,DavOperation op,bool refresh,bool opening=false){
        if(!wifi_idle()){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(worker.joinable())worker.join();
        Report initial;initial.title="WebDAV · "+action;initial.target="local://webdav";initial.route="Прямой WinHTTP (без системного прокси)";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}{std::lock_guard lock(dav_mutex);dav_note=action+"…";}
        ++report_generation;running=true;done=false;dav_busy=true;dav_page=0;
        worker=std::jthread([this,client=std::move(client),directory=std::move(directory),op=std::move(op),refresh,opening,initial](std::stop_token stop){
            Report report=initial;std::optional<DavReply> result;
            try{
                auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))throw std::runtime_error("WebDAV: COM недоступен");
                struct Uninit{~Uninit(){CoUninitialize();}} co;
                result=op(*client,stop);report.state=TaskState::completed;report.result="dav_ok";
                report.facts.push_back({"WebDAV","observed","HTTP "+std::to_string(result->status)+"; "+result->detail+"; байт "+std::to_string(result->bytes),0});
                std::string note=result->detail;
                std::optional<std::vector<DavEntry>> rows;
                if(opening||(!refresh&&result->status==207))rows=std::move(result->entries);
                else if(refresh){
                    try{auto listing=client->list(directory,stop);rows=std::move(listing.entries);}
                    catch(...){note+=". Список не обновлён, нажмите «Обновить».";}
                }
                {std::lock_guard lock(dav_mutex);
                    if(opening)dav_client=client;
                    if(rows){dav_entries=std::move(*rows);dav_directory=directory;}dav_note=std::move(note);
                }
            }catch(const std::exception& e){
                report.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;report.result=stop.stop_requested()?"dav_cancelled":"dav_failed";
                // No remote path, username, or password is persisted in history.
                report.facts.push_back({"WebDAV","error",stop.stop_requested()?"Отменено":"Операция не подтверждена сервером",0});
                std::lock_guard lock(dav_mutex);dav_note=e.what();
            }
            report.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(report);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    void connect_dav(){
        if(!wifi_idle())return;capture();auto endpoint=trim(values()[target_id]);auto user=values()[code_id];auto password=take_gateway_input(4500);
        // DavClient keeps password only in this session; it never enters view inputs or reports.
        auto client=std::make_shared<DavClient>(endpoint,std::move(user),std::move(password));
        if(!password.empty())SecureZeroMemory(password.data(),password.size());
        if(!client->secure()&&MessageBoxW(hwnd,L"HTTP WebDAV передаёт пароль и файлы без шифрования. Продолжать только в доверенной сети?",L"Контур",MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        auto root=client->root();start_dav(client,"Подключение",root,[root](const DavClient& c,std::stop_token stop){return c.list(root,stop);},false,true);
    }
    void dav_open(std::shared_ptr<DavClient> c,const std::string& path){start_dav(c,"Каталог",path,[path](const DavClient& client,std::stop_token stop){return client.list(path,stop);},false);}
    float dav_view(float w){
        std::shared_ptr<DavClient> session;std::vector<DavEntry> entries;std::string directory,note;
        {std::lock_guard lock(dav_mutex);session=dav_client;entries=dav_entries;directory=dav_directory;note=dav_note;}
        label("Удалённые файлы",0,8,w,36,23,true);
        label("WebDAV · встроенный клиент",0,47,w,26,15,false,false,palette.muted);
        if(!session){
            label("Адрес конечного каталога (HTTPS рекомендуется)",0,82,w,33,14);
            edit(target_id,"https://server.example/dav/",0,119,w,38);
            edit(code_id,"Логин",0,168,w,38);
            auto pwd=widget(L"EDIT","",4500,0,217,w,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD);
            SendMessageW(pwd,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(pwd,EM_SETLIMITTEXT,4096,0);SendMessageW(pwd,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Пароль (не сохраняется)"));
            if(dav_busy)button("Отменить",0,267,w,42,report_cancel_action(),true);else button("Подключиться",0,267,w,42,[&]{connect_dav();},true);
            label(note.empty()?"Сертификат проверяется Windows. Без перенаправлений и скрытых внешних приложений.":note,0,318,w,62,14,false,false,palette.muted);return 392;
        }
        panel(0,82,w,82);label(session->origin(),12,88,w-24,25,15,true,true);
        label(directory,12,115,w-24,24,14,false,true,palette.muted);
        const auto half=(w-10)/2;float y=173;
        if(dav_busy){button("Остановить операцию",0,y,w,38,report_cancel_action(),true);y+=46;}
        else{
            button("Вверх",0,y,half,38,[this,session,directory]{dav_open(session,dav_parent(session->root(),directory));});
            button("Обновить",half+10,y,half,38,[this,session,directory]{dav_open(session,directory);},true);y+=46;
            button("Загрузить файл",0,y,half,38,[this,session,directory]{
                auto local=file_dialog(false,L"Все файлы\0*.*\0\0",nullptr);if(local.empty())return;
                auto ask=L"Отправить выбранный файл "+local.filename().wstring()+L" на сервер в текущий каталог? Перезапись запрещена.";
                if(MessageBoxW(hwnd,ask.c_str(),L"WebDAV · Загрузка",MB_YESNO|MB_ICONQUESTION)==IDYES)start_dav(session,"Загрузка",directory,[directory,local](const DavClient& c,std::stop_token stop){return c.upload(directory,local,stop);},true);
            },true);
            button("Отключиться",half+10,y,half,38,[&]{std::lock_guard lock(dav_mutex);dav_client.reset();dav_entries.clear();dav_directory.clear();dav_note.clear();dav_page=0;PostMessageW(hwnd,wifi_message,0,0);});y+=46;
            edit(extra_id,"Имя новой папки / новое имя",0,y,w-120,36);
            button("Новая папка",w-112,y,112,36,[this,session,directory]{auto name=trim(value(extra_id));if(name.empty())return;start_dav(session,"Новая папка",directory,[directory,name](const DavClient& c,std::stop_token stop){return c.mkdir(directory,name,stop);},true);});y+=44;
        }
        if(!note.empty()){label(note,0,y,w,48,14,false,false,palette.muted);y+=54;}
        auto pages=std::max<std::size_t>(1,(entries.size()+11)/12);dav_page=std::min(dav_page,pages-1);
        label("Объектов: "+std::to_string(entries.size())+" · "+std::to_string(dav_page+1)+"/"+std::to_string(pages),0,y,w,30,15,true);y+=36;
        for(std::size_t i=dav_page*12;i<std::min(entries.size(),(dav_page+1)*12);++i){
            auto entry=entries[i];std::string detail=entry.directory?"Папка":entry.bytes?std::to_string(*entry.bytes/1024)+" КБ":"Размер неизвестен";
            auto download=[this,session,directory,entry]{if(dav_busy)return;auto dest=file_dialog(true,L"Все файлы\0*.*\0\0",nullptr);if(dest.empty())return;start_dav(session,"Скачивание",directory,[entry,dest](const DavClient& c,std::stop_token stop){return c.download(entry,dest,stop);},false);};
            tile(entry.name,detail,0,y,w-164,58,[this,session,entry,download]{if(dav_busy)return;if(entry.directory)dav_open(session,entry.path);else download();});
            if(!dav_busy){button("Имя",w-156,y,70,58,[this,session,directory,entry]{auto name=trim(value(extra_id));if(name.empty()){MessageBoxW(hwnd,L"Введите новое имя в поле выше.",L"Контур",MB_OK);return;}if(MessageBoxW(hwnd,L"Переименовать выбранный объект без замены существующего?",L"WebDAV",MB_YESNO|MB_ICONQUESTION)==IDYES)start_dav(session,"Переименование",directory,[entry,name](const DavClient& c,std::stop_token stop){return c.rename(entry,name,stop);},true);});
                button("Удалить",w-80,y,80,58,[this,session,directory,entry]{auto q=L"Удалить на сервере: "+wide(entry.name)+(entry.directory?L" и всё её содержимое? Это нельзя отменить.":L"? Это нельзя отменить.");
                    if(MessageBoxW(hwnd,q.c_str(),L"WebDAV · Удаление",MB_YESNO|MB_ICONWARNING)==IDYES)start_dav(session,"Удаление",directory,[entry](const DavClient& c,std::stop_token stop){return c.remove(entry,stop);},true);});}
            y+=66;
        }
        if(entries.empty()){label("Каталог пуст или ещё не получен.",0,y,w,38);y+=44;}
        if(dav_page>0)button("Назад",0,y,half,36,[&]{--dav_page;build();});
        if(dav_page+1<pages)button("Далее",half+10,y,half,36,[&]{++dav_page;build();});return y+54;
    }
    static RECT vnc_rect(HWND window,const RfbFrame& frame){
        RECT bounds{};GetClientRect(window,&bounds);auto w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
        if(!w||!h||!frame.width||!frame.height)return {};
        double scale=std::min(double(w)/frame.width,double(h)/frame.height);LONG x=static_cast<LONG>(frame.width*scale),y=static_cast<LONG>(frame.height*scale);
        return {(w-x)/2,(h-y)/2,(w+x)/2,(h+y)/2};
    }
    static std::uint32_t vnc_keysym(WPARAM key){
        switch(key){case VK_ESCAPE:return 0xff1b;case VK_TAB:return 0xff09;case VK_RETURN:return 0xff0d;
        case VK_BACK:return 0xff08;case VK_INSERT:return 0xff63;case VK_DELETE:return 0xffff;
        case VK_HOME:return 0xff50;case VK_END:return 0xff57;case VK_PRIOR:return 0xff55;case VK_NEXT:return 0xff56;
        case VK_LEFT:return 0xff51;case VK_UP:return 0xff52;case VK_RIGHT:return 0xff53;case VK_DOWN:return 0xff54;
        case VK_SHIFT:case VK_LSHIFT:return 0xffe1;case VK_RSHIFT:return 0xffe2;
        case VK_CONTROL:case VK_LCONTROL:return 0xffe3;case VK_RCONTROL:return 0xffe4;
        case VK_MENU:case VK_LMENU:return 0xffe9;case VK_RMENU:return 0xffea;
        case VK_LWIN:return 0xffeb;case VK_RWIN:return 0xffec;default:if(key>=VK_F1&&key<=VK_F12)return 0xffbe+static_cast<std::uint32_t>(key-VK_F1);return 0;}
    }
    static std::uint32_t vnc_unicode(std::uint32_t code){return code>=32&&code<=0x10ffff&&!(code>=0xd800&&code<=0xdfff)?(code<=255?code:0x01000000|code):0;}
    static LRESULT CALLBACK vnc_proc(HWND surface,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
        auto* app=reinterpret_cast<App*>(data);if(!app||!app->vnc)return DefSubclassProc(surface,msg,wp,lp);
        auto state=app->vnc->state();auto frame=state.frame;
        if(msg==WM_PAINT){
            PAINTSTRUCT paint{};HDC dc=BeginPaint(surface,&paint);RECT client{};GetClientRect(surface,&client);FillRect(dc,&client,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            if(frame){auto r=vnc_rect(surface,*frame);BITMAPINFO bitmap{};bitmap.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bitmap.bmiHeader.biWidth=frame->width;bitmap.bmiHeader.biHeight=-static_cast<LONG>(frame->height);bitmap.bmiHeader.biPlanes=1;bitmap.bmiHeader.biBitCount=32;bitmap.bmiHeader.biCompression=BI_RGB;
                SetStretchBltMode(dc,COLORONCOLOR);StretchDIBits(dc,r.left,r.top,r.right-r.left,r.bottom-r.top,0,0,frame->width,frame->height,frame->bgra.data(),&bitmap,DIB_RGB_COLORS,SRCCOPY);}
            EndPaint(surface,&paint);return 0;
        }
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_GETDLGCODE&&state.control)return DLGC_WANTALLKEYS|DLGC_WANTCHARS;
        if(msg==WM_KILLFOCUS||msg==WM_CAPTURECHANGED){app->vnc->release_inputs();app->vnc_high=0;app->vnc_pressed_keys.clear();}
        if(state.control&&frame){
            switch(msg){
            case WM_MOUSEMOVE:case WM_LBUTTONDOWN:case WM_LBUTTONUP:case WM_RBUTTONDOWN:case WM_RBUTTONUP:case WM_MBUTTONDOWN:case WM_MBUTTONUP:case WM_MOUSEWHEEL:{
                POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};if(msg==WM_MOUSEWHEEL)ScreenToClient(surface,&point);
                auto r=vnc_rect(surface,*frame);bool inside=PtInRect(&r,point)!=FALSE;
                if(!inside&&GetCapture()!=surface)return 0;
                if(r.right<=r.left||r.bottom<=r.top)return 0;
                auto x=static_cast<unsigned>(std::clamp<LONG>(point.x-r.left,0,r.right-r.left-1)*std::uint64_t(frame->width)/(r.right-r.left));
                auto y=static_cast<unsigned>(std::clamp<LONG>(point.y-r.top,0,r.bottom-r.top-1)*std::uint64_t(frame->height)/(r.bottom-r.top));
                auto mask=((wp&MK_LBUTTON)?1u:0u)|((wp&MK_MBUTTON)?2u:0u)|((wp&MK_RBUTTON)?4u:0u);
                if(msg==WM_LBUTTONDOWN||msg==WM_RBUTTONDOWN||msg==WM_MBUTTONDOWN){SetFocus(surface);SetCapture(surface);}
                if(msg==WM_MOUSEWHEEL){app->vnc->pointer(x,y,mask|(GET_WHEEL_DELTA_WPARAM(wp)>0?8u:16u));app->vnc->pointer(x,y,mask);}
                else app->vnc->pointer(x,y,mask);
                if(!mask&&GetCapture()==surface)ReleaseCapture();return 0;}
            case WM_KEYDOWN:case WM_SYSKEYDOWN:case WM_KEYUP:case WM_SYSKEYUP:{
                auto key=vnc_keysym(wp);bool down=msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN;
                if(!down){auto it=app->vnc_pressed_keys.find(wp);if(it!=app->vnc_pressed_keys.end()){app->vnc->key(it->second,false);app->vnc_pressed_keys.erase(it);return 0;}}
                if(down&&!key&&(GetKeyState(VK_CONTROL)&0x8000)&&wp>='A'&&wp<='Z')key=static_cast<std::uint32_t>(wp-'A'+'a');
                if(key){if(down)app->vnc_pressed_keys[wp]=key;app->vnc->key(key,down);return 0;}break;}
            case WM_CHAR:{
                auto code=static_cast<std::uint32_t>(wp);
                if(code>=0xd800&&code<=0xdbff){app->vnc_high=static_cast<wchar_t>(code);return 0;}
                if(code>=0xdc00&&code<=0xdfff&&app->vnc_high){code=0x10000+((app->vnc_high-0xd800)<<10)+(code-0xdc00);app->vnc_high=0;}
                else app->vnc_high=0;
                if(auto key=vnc_unicode(code)){app->vnc->key(key,true);app->vnc->key(key,false);}return 0;}
            }
        }
        return DefSubclassProc(surface,msg,wp,lp);
    }
    void connect_vnc(){
        capture();auto host=trim(values()[target_id]);if(host=="localhost")host="127.0.0.1";
        auto raw=trim(values()[code_id]);if(raw.empty())raw="5900";unsigned port=0;auto [end,ec]=std::from_chars(raw.data(),raw.data()+raw.size(),port);if(ec!=std::errc{}||end!=raw.data()+raw.size()||!port||port>65535)throw std::invalid_argument("Порт VNC 1–65535");
        if(MessageBoxW(hwnd,L"Обычный VNC не шифрует экран и ввод. Подключиться к вашему устройству в доверенной локальной сети или защищённом VPN?",L"Контур · VNC",MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        auto password=take_gateway_input(4502);if(!vnc)vnc=std::make_unique<NativeRfb>();
        vnc->start(host,static_cast<unsigned short>(port),std::move(password),[window=hwnd]{PostMessageW(window,vnc_message,0,0);});
        if(!password.empty())SecureZeroMemory(password.data(),password.size());build();
    }
    void vnc_press(std::initializer_list<std::uint32_t> keys){
        if(!vnc)return;for(auto key:keys)vnc->key(key,true);for(auto it=std::rbegin(keys);it!=std::rend(keys);++it)vnc->key(*it,false);
    }
    float vnc_view(float w){
        if(!vnc)vnc=std::make_unique<NativeRfb>();auto state=vnc->state();vnc_rendered_phase=state.phase;vnc_rendered_frame=bool(state.frame);
        label("Удалённый экран · VNC",0,8,w,36,23,true);
        if(state.phase==RfbPhase::off||state.phase==RfbPhase::error){
            label("Нативный RFB 3.3/3.7/3.8 · выбранный частный IPv4",0,50,w,32,14,false,false,palette.muted);
            edit(target_id,"IPv4, например 192.168.1.20",0,91,w,38);
            edit(code_id,"Порт 5900",0,139,w,38);
            auto pwd=widget(L"EDIT","",4502,0,187,w,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD);SendMessageW(pwd,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(pwd,EM_SETLIMITTEXT,8,0);SendMessageW(pwd,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Пароль (до 8 ASCII, не сохраняется)"));
            button("Подключиться",0,237,w,42,[&]{connect_vnc();},true);
            label(state.note.empty()?"Без передачи буфера обмена. Управление экраном по отдельному согласию.":state.note,0,291,w,70,14,false,false,palette.muted);return 374;
        }
        auto status=label(state.note,0,49,w,34,14,false,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,4501);
        if(state.phase==RfbPhase::connecting){button("Отменить",0,92,w,40,[&]{vnc->stop();build();});return 150;}
        label(state.name+" · "+std::to_string(state.width)+"×"+std::to_string(state.height),0,89,w,32,16,true);
        if(!vnc_surface){vnc_surface=CreateWindowExW(0,L"STATIC",L"Удалённый экран VNC",WS_CHILD|WS_TABSTOP|SS_NOTIFY,0,0,1,1,viewport,reinterpret_cast<HMENU>(4504),instance,nullptr);if(!vnc_surface)throw std::runtime_error("Окно VNC недоступно");SetWindowSubclass(vnc_surface,vnc_proc,3,reinterpret_cast<DWORD_PTR>(this));}
        vnc_visible=true;vnc_y=128;vnc_height=std::clamp(w*9/16,180.0f,360.0f);float y=vnc_y+vnc_height+12;auto half=(w-10)/2;
        button(state.control?"Только просмотр":"Разрешить управление",0,y,half,38,[&]{
            auto now=vnc->state();if(now.control)vnc->control(false);else if(now.frame&&MessageBoxW(hwnd,L"Разрешить ручной ввод мышью и клавиатурой на этом вашем устройстве?",L"VNC",MB_YESNO|MB_ICONQUESTION)==IDYES)vnc->control(true);
            build();if(vnc->state().control&&vnc_surface)SetFocus(vnc_surface);
        },state.control);
        button("Отключиться",half+10,y,half,38,[&]{vnc->control(false);vnc->stop();build();});y+=46;
        if(state.control){
            auto third=(w-12)/3;button("Ctrl+Alt+Del",0,y,third,34,[&]{vnc_press({0xffe3,0xffe9,0xffff});});button("Esc",third+6,y,third,34,[&]{vnc_press({0xff1b});});button("Tab",2*(third+6),y,third,34,[&]{vnc_press({0xff09});});y+=42;
            button("Enter",0,y,third,34,[&]{vnc_press({0xff0d});});button("Backspace",third+6,y,third,34,[&]{vnc_press({0xff08});});button("Win",2*(third+6),y,third,34,[&]{vnc_press({0xffeb});});y+=42;
            auto input=widget(L"EDIT","",4503,0,y,w-100,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL);SendMessageW(input,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(input,EM_SETLIMITTEXT,200,0);SendMessageW(input,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Текст для удалённого ввода"));
            button("Ввести",w-92,y,92,38,[&]{auto text=take_gateway_input(4503);auto characters=wide(text);for(std::size_t i=0;i<characters.size();++i){std::uint32_t c=characters[i];if(c>=0xd800&&c<=0xdbff&&i+1<characters.size()&&characters[i+1]>=0xdc00&&characters[i+1]<=0xdfff)c=0x10000+((c-0xd800)<<10)+(characters[++i]-0xdc00);if(auto key=vnc_unicode(c))vnc_press({key});}if(!text.empty())SecureZeroMemory(text.data(),text.size());if(!characters.empty())SecureZeroMemory(characters.data(),characters.size()*sizeof(wchar_t));});y+=46;
        }
        return y+18;
    }
    void start_snmp(bool walk){
        if(!wifi_idle())return;capture();auto host=trim(values()[target_id]);if(host=="localhost")host="127.0.0.1";auto raw=trim(values()[marker_id]);if(raw.empty())raw="161";unsigned port=0;auto [end,ec]=std::from_chars(raw.data(),raw.data()+raw.size(),port);if(ec!=std::errc{}||end!=raw.data()+raw.size()||!port||port>65535)throw std::invalid_argument("Некорректный SNMP порт");
        auto oid=snmp_oid(trim(values()[code_id]));auto community=take_gateway_input(4505);if(community.empty())throw std::invalid_argument("Введите community");
        if(MessageBoxW(hwnd,L"SNMP v2c передаёт community открытым текстом. Выполнить только чтение выбранного локального устройства?",L"Контур",MB_YESNO|MB_ICONWARNING)!=IDYES){SecureZeroMemory(community.data(),community.size());return;}
        if(worker.joinable())worker.join();
        Report initial;initial.title="SNMP · "+std::string(walk?"Чтение ветки":"Чтение значения");initial.target="local://snmp";initial.route="Локальный UDP";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}{std::lock_guard lock(snmp_mutex);snmp_result={};}
        ++report_generation;running=true;done=false;snmp_busy=true;snmp_page=0;
        worker=std::jthread([this,host=std::move(host),port,community=std::move(community),oid=std::move(oid),walk,initial](std::stop_token stop) mutable{
            Report report=initial;auto r=snmp_read(host,static_cast<unsigned short>(port),std::move(community),oid,walk,stop);if(!community.empty())SecureZeroMemory(community.data(),community.size());
            report.state=r.cancelled?TaskState::cancelled:r.complete?TaskState::completed:TaskState::failed;report.result=r.complete?"snmp_read":r.rows.empty()?"snmp_failed":"snmp_partial";report.facts.push_back({"SNMP","observed","Получено значений: "+std::to_string(r.rows.size())+"; "+r.note,0});
            {std::lock_guard lock(snmp_mutex);snmp_result=std::move(r);}report.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(report);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    float snmp_view(float w){
        label("Оборудование · SNMP",0,8,w,38,23,true);label("SNMP v2c, только GET/GETNEXT. Нет записи на устройство. Community не сохраняется.",0,52,w,54,14,false,false,palette.muted);
        edit(target_id,"Локальный IPv4",0,114,w,38);edit(marker_id,"Порт UDP 161",0,160,w,38);
        auto pwd=widget(L"EDIT","",4505,0,206,w,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD);SendMessageW(pwd,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(pwd,EM_SETLIMITTEXT,128,0);SendMessageW(pwd,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Community (слово доступа)"));
        edit(code_id,"1.3.6.1.2.1.1",0,252,w,38);
        auto half=(w-10)/2;float y=298;
        if(snmp_busy){button("Отменить",0,y,w,38,report_cancel_action(),true);y+=46;}
        else{button("Одно значение",0,y,half,38,[&]{start_snmp(false);});button("Прочитать ветку",half+10,y,half,38,[&]{start_snmp(true);},true);y+=46;
            auto preset=[&](const char* title,const char* oid,float x,float yy){button(title,x,yy,half,34,[this,oid]{if(auto field=GetDlgItem(viewport,code_id))SetWindowTextW(field,wide(oid).c_str());});};
            preset("Об устройстве","1.3.6.1.2.1.1",0,y);preset("Интерфейсы","1.3.6.1.2.1.2.2.1",half+10,y);y+=42;
            preset("IP-адреса","1.3.6.1.2.1.4.20.1.1",0,y);preset("Хранилища","1.3.6.1.2.1.25.2.3.1",half+10,y);y+=42;
        }
        SnmpScan result;{std::lock_guard lock(snmp_mutex);result=snmp_result;}
        if(!result.note.empty()){label(result.note+" · значений "+std::to_string(result.rows.size()),0,y,w,44,14,false,false,palette.muted);y+=50;}
        auto pages=std::max<std::size_t>(1,(result.rows.size()+11)/12);snmp_page=std::min(snmp_page,pages-1);
        for(std::size_t i=snmp_page*12;i<std::min(result.rows.size(),(snmp_page+1)*12);++i){const auto& row=result.rows[i];panel(0,y,w,74);label(snmp_oid_text(row.oid)+" · "+row.type,10,y+5,w-20,23,13,true,true,palette.muted);label(row.value,10,y+28,w-20,42,14,false,true);y+=80;}
        if(snmp_page>0)button("Назад",0,y,half,36,[&]{--snmp_page;build();});if(snmp_page+1<pages)button("Далее",half+10,y,half,36,[&]{++snmp_page;build();});return y+52;
    }
    using SshOperation=std::function<std::string(std::stop_token)>;
    void launch_ssh(std::string title,SshOperation op){
        if(!wifi_idle()){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(worker.joinable())worker.join();
        Report initial;initial.title="SSH/SFTP · "+title;initial.target="local://ssh";initial.route="Прямой TCP, SSH с проверкой ключа";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}{std::lock_guard lock(ssh_mutex);ssh_note=title+"…";}
        ++report_generation;running=true;done=false;ssh_busy=true;ssh_page=0;
        worker=std::jthread([this,op=std::move(op),initial](std::stop_token stop){
            Report r=initial;
            try{
                auto note=op(stop);r.state=TaskState::completed;r.result="ssh_ok";r.facts.push_back({"SSH/SFTP","observed","Сервер подтвердил ответ; подробности только в текущем сеансе",0});
                {std::lock_guard lock(ssh_mutex);ssh_note=std::move(note);}
            }catch(const std::exception& e){
                r.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;r.result=stop.stop_requested()?"ssh_cancelled":"ssh_failed";
                r.facts.push_back({"SSH/SFTP","error",stop.stop_requested()?"Отменено":"Операция не подтверждена; команда, пути, логин и вывод не сохраняются",0});
                {std::lock_guard lock(ssh_mutex);ssh_note=e.what();}
            }
            r.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(r);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    std::pair<std::string,unsigned short> ssh_endpoint(){
        capture();auto host=trim(values()[target_id]);if(host=="localhost")host="127.0.0.1";(void)Subnet4::ip(host);
        auto text=trim(values()[code_id]);if(text.empty())text="22";unsigned port=0;auto [end,ec]=std::from_chars(text.data(),text.data()+text.size(),port);
        if(ec!=std::errc{}||end!=text.data()+text.size()||!port||port>65535)throw std::invalid_argument("SSH: порт 1–65535");
        return {host,static_cast<unsigned short>(port)};
    }
    void probe_ssh(){
        if(!wifi_idle())return;auto [host,port]=ssh_endpoint();
        launch_ssh("Проверка ключа",[this,host,port](std::stop_token stop){
            auto key=SshClient::probe(host,port,stop);std::lock_guard lock(ssh_mutex);ssh_observed=std::move(key);
            return "Ключ получен без отправки учётных данных. Сверьте отпечаток независимо.";
        });
    }
    void connect_ssh(){
        if(!wifi_idle())return;auto [host,port]=ssh_endpoint();auto pin=trim(values()[extra_id]);if(!ssh_pin_valid(pin))throw std::invalid_argument("Введите точный SHA256: отпечаток, предварительно проверенный на сервере");
        auto auth=std::make_shared<SshAuth>();auth->user=trim(values()[marker_id]);auth->secret=take_gateway_input(4510);auth->private_key=ssh_key_file;
        if(MessageBoxW(hwnd,L"Подключиться к вашему SSH-серверу? Пароль или ключ будут использованы только после совпадения SHA-256 отпечатка.",L"Контур · SSH",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        if(auto field=GetDlgItem(viewport,extra_id))SetWindowTextW(field,L"");values()[extra_id].clear();
        launch_ssh("Подключение",[this,host,port,pin,auth](std::stop_token stop){
            auto client=SshClient::connect(host,port,pin,std::move(*auth),stop);
            std::lock_guard lock(ssh_mutex);ssh_client=std::move(client);ssh_observed=ssh_client->key();ssh_output.clear();ssh_files={};
            return "SSH: ключ подтверждён и вход выполнен";
        });ssh_file_mode=false;
    }
    void open_sftp(std::shared_ptr<SshClient> client,std::optional<std::string> path){
        launch_ssh("Корень SFTP",[this,client,path=std::move(path)](std::stop_token stop){auto list=client->open_files(path,stop);auto count=list.entries.size();auto skipped=list.skipped;{std::lock_guard lock(ssh_mutex);ssh_files=std::move(list);}return "Каталог получен: "+std::to_string(count)+"; неподдерживаемых/ссылок пропущено "+std::to_string(skipped);});
    }
    void list_sftp(std::shared_ptr<SshClient> client,std::string path){
        launch_ssh("Каталог SFTP",[this,client,path=std::move(path)](std::stop_token stop){auto list=client->list(path,stop);auto count=list.entries.size();auto skipped=list.skipped;{std::lock_guard lock(ssh_mutex);ssh_files=std::move(list);}return "Каталог получен: "+std::to_string(count)+"; пропущено "+std::to_string(skipped);});
    }
    using SftpChange=std::function<std::string(SshClient&,std::stop_token)>;
    void change_sftp(std::shared_ptr<SshClient> client,std::string directory,std::string title,SftpChange action){
        launch_ssh(std::move(title),[this,client,directory=std::move(directory),action=std::move(action)](std::stop_token stop){auto note=action(*client,stop);
            try{auto list=client->list(directory,stop);std::lock_guard lock(ssh_mutex);ssh_files=std::move(list);}
            catch(...){note+="; каталог не обновлён";}
            return note;
        });
    }
    float ssh_view(float w){
        std::shared_ptr<SshClient> client;SshHostKey observed;SftpList files;std::string note,output;
        {std::lock_guard lock(ssh_mutex);client=ssh_client;observed=ssh_observed;files=ssh_files;note=ssh_note;output=ssh_output;}
        const bool connected=client&&client->connected();float y=8;auto half=(w-10)/2;
        label("SSH / SFTP",0,y,w,38,23,true);y+=44;
        if(!connected){
            label("Нативный WinCNG SSH. Перед входом обязательно проверьте ключ сервера. Пароль и файлы ключей не сохраняются.",0,y,w,59,14,false,false,palette.muted);y+=65;
            edit(target_id,"IPv4 вашего сервера",0,y,w-110,38);edit(code_id,"22",w-102,y,102,38);y+=46;
            button("Получить отпечаток без входа",0,y,w,38,[&]{probe_ssh();},true);y+=46;
            if(!observed.fingerprint.empty()){
                label("Наблюдаемый ключ · "+observed.algorithm,0,y,w,26,14,true);y+=28;
                auto copy=widget(L"EDIT",observed.fingerprint,4513,0,y,w,36,WS_TABSTOP|WS_BORDER|ES_READONLY|ES_AUTOHSCROLL);SendMessageW(copy,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);y+=44;
            }
            edit(extra_id,"Проверенный SHA256:…",0,y,w,38);y+=46;
            edit(marker_id,"Логин",0,y,w,38);y+=46;
            auto pwd=widget(L"EDIT","",4510,0,y,w,38,WS_TABSTOP|WS_BORDER|ES_PASSWORD|ES_AUTOHSCROLL);SendMessageW(pwd,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(pwd,EM_SETLIMITTEXT,4096,0);SendMessageW(pwd,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(ssh_key_file.empty()?L"Пароль":L"Пароль ключа (если есть)"));y+=46;
            button("Выбрать RSA/ECDSA ключ",0,y,half,38,[&]{auto path=file_dialog(false,L"Файлы ключей\0*.*\0\0",nullptr);if(!path.empty()){ssh_key_file=std::move(path);build();}});
            button("Вход с паролем",half+10,y,half,38,[&]{ssh_key_file.clear();build();});y+=46;
            if(!ssh_key_file.empty()){label("Ключ: "+utf8(ssh_key_file.filename().wstring()),0,y,w,28,13,false,false,palette.muted);y+=32;}
            if(ssh_busy)button("Отменить",0,y,w,40,report_cancel_action(),true);else button("Подключиться",0,y,w,40,[&]{connect_ssh();},true);y+=48;
            label(note.empty()?"Совместимые ключи: RSA-SHA2/ECDSA. Ed25519 и старые SHA-1 режимы не используются.":note,0,y,w,65,14,false,false,palette.muted);return y+76;
        }
        panel(0,y,w,65);label("Сеанс подтверждён · "+observed.algorithm,12,y+6,w-24,24,15,true,true,palette.accent);label(observed.fingerprint,12,y+32,w-24,24,12,false,true,palette.muted);y+=74;
        if(ssh_busy){button("Остановить операцию",0,y,w,38,report_cancel_action(),true);y+=46;}
        else{
            button("Команды",0,y,half,38,[&]{ssh_file_mode=false;build();},!ssh_file_mode);button("SFTP — файлы",half+10,y,half,38,[&]{ssh_file_mode=true;build();},ssh_file_mode);y+=46;
            button("Отключиться",0,y,w,36,[&]{{std::lock_guard lock(ssh_mutex);ssh_client.reset();ssh_files={};ssh_output.clear();ssh_note="Отключено";}build();});y+=44;
        }
        if(!note.empty()){label(note,0,y,w,51,14,false,false,palette.muted);y+=57;}
        if(!ssh_file_mode){
            if(!ssh_busy){
                auto cmd=widget(L"EDIT","",4511,0,y,w-110,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL);SendMessageW(cmd,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(cmd,EM_SETLIMITTEXT,4096,0);SendMessageW(cmd,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Команда для вашего сервера"));
                button("Выполнить",w-102,y,102,38,[this,client]{auto command=take_gateway_input(4511);if(command.empty())return;
                    if(MessageBoxW(hwnd,L"Выполнить введённую вами команду на сервере с проверенным ключом?",L"SSH",MB_YESNO|MB_ICONQUESTION)==IDYES)
                        launch_ssh("Команда",[this,client,command=std::move(command)](std::stop_token stop) mutable {auto result=client->exec(std::move(command),stop);{std::lock_guard lock(ssh_mutex);ssh_output=std::move(result.output);}return result.exit_status?"Код завершения: "+std::to_string(*result.exit_status):"Вывод получен; сервер не передал код завершения";});
                },true);y+=46;
                label("Быстрые команды (вставляются, но не запускаются)",0,y,w,24,13,false,false,palette.muted);y+=28;
                auto third=(w-12)/3;auto snippet=[&](const char* text,float x){button(text,x,y,third,32,[this,text]{if(auto input=GetDlgItem(viewport,4511))SetWindowTextW(input,wide(text).c_str());});};
                snippet("uptime",0);snippet("df -h",third+6);snippet("uname -a",2*(third+6));y+=40;
            }
            auto console=widget(L"EDIT","",4514,0,y,w,258,WS_TABSTOP|WS_BORDER|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL);
            SendMessageW(console,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(console,EM_SETLIMITTEXT,4*1024*1024,0);SetWindowTextW(console,wide(output).c_str());y+=267;
            label("Вывод только в памяти. Не запускаем команды сами; лимит 60 секунд / 1 МБ необработанного вывода.",0,y,w,48,12,false,false,palette.muted);return y+58;
        }
        if(files.root.empty()){
            if(!ssh_busy){auto field=widget(L"EDIT","",4512,0,y,w,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL);SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(field,EM_SETLIMITTEXT,4096,0);SendMessageW(field,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Корень каталога, пусто — домашний"));y+=46;
                button("Открыть SFTP",0,y,w,40,[this,client]{auto raw=trim(take_gateway_input(4512));open_sftp(client,raw.empty()?std::nullopt:std::optional<std::string>(raw));},true);y+=48;}
            return y+20;
        }
        label(files.path,0,y,w,32,14,true);y+=38;
        if(!ssh_busy){
            button("Вверх",0,y,half,36,[this,client,files]{list_sftp(client,ssh_parent(files.root,files.path));});button("Обновить",half+10,y,half,36,[this,client,files]{list_sftp(client,files.path);},true);y+=44;
            edit(extra_id,"Имя новой папки / новое имя",0,y,w-120,36);
            button("Новая папка",w-112,y,112,36,[this,client,files]{auto name=trim(value(extra_id));if(!name.empty())change_sftp(client,files.path,"Новая папка",[path=files.path,name](SshClient& c,std::stop_token stop){c.mkdir(path,name,stop);return "Папка создана";});});y+=44;
            button("Загрузить файл",0,y,w,38,[this,client,files]{
                auto path=file_dialog(false,L"Все файлы\0*.*\0\0",nullptr);if(path.empty())return;
                if(MessageBoxW(hwnd,L"Передать выбранный файл на ваш сервер? Существующий файл не заменяется.",L"SFTP",MB_YESNO|MB_ICONQUESTION)==IDYES)change_sftp(client,files.path,"Загрузка",[dir=files.path,path](SshClient& c,std::stop_token stop){return "Загружено "+std::to_string(c.upload(dir,path,stop))+" байт";});
            },true);y+=46;
        }
        auto pages=std::max<std::size_t>(1,(files.entries.size()+11)/12);ssh_page=std::min(ssh_page,pages-1);
        label("Объектов: "+std::to_string(files.entries.size())+" · "+std::to_string(ssh_page+1)+"/"+std::to_string(pages),0,y,w,30,15,true);y+=36;
        for(std::size_t i=ssh_page*12;i<std::min(files.entries.size(),(ssh_page+1)*12);++i){auto entry=files.entries[i];auto detail=entry.directory?"Папка":entry.bytes?std::to_string(*entry.bytes/1024)+" КБ":"Размер неизвестен";
            tile(entry.name,detail,0,y,w-164,58,[this,client,entry]{if(ssh_busy)return;if(entry.directory){list_sftp(client,entry.path);return;}auto dest=file_dialog(true,L"Все файлы\0*.*\0\0",nullptr);if(!dest.empty())launch_ssh("Скачивание",[client,entry,dest](std::stop_token stop){return "Сохранено "+std::to_string(client->download(entry,dest,stop))+" байт";});});
            if(!ssh_busy){button("Имя",w-156,y,70,58,[this,client,files,entry]{auto name=trim(value(extra_id));if(name.empty())return;if(MessageBoxW(hwnd,L"Переименовать без замены существующего объекта?",L"SFTP",MB_YESNO|MB_ICONQUESTION)==IDYES)change_sftp(client,files.path,"Переименование",[entry,name](SshClient& c,std::stop_token stop){c.rename(entry,name,stop);return "Объект переименован";});});
            button("Удалить",w-80,y,80,58,[this,client,files,entry]{auto question=L"Удалить на сервере: "+wide(entry.name)+(entry.directory?L"? Только пустая папка.":L"? Отмена невозможна.");
                if(MessageBoxW(hwnd,question.c_str(),L"SFTP",MB_YESNO|MB_ICONWARNING)==IDYES)change_sftp(client,files.path,"Удаление",[entry](SshClient& c,std::stop_token stop){c.remove(entry,stop);return "Объект удалён";});});}
            y+=66;
        }
        if(files.entries.empty()){label("Каталог пуст или содержит только неподдерживаемые объекты.",0,y,w,44,14);y+=50;}
        if(ssh_page>0)button("Назад",0,y,half,36,[&]{--ssh_page;build();});if(ssh_page+1<pages)button("Далее",half+10,y,half,36,[&]{++ssh_page;build();});return y+52;
    }
    using FtpOperation=std::function<std::string(std::stop_token)>;
    void launch_ftp(std::string title,FtpOperation op){
        if(!wifi_idle()){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(worker.joinable())worker.join();
        Report initial;initial.title="FTP/FTPS · "+title;initial.target="local://ftp";initial.route="Пассивный FTP, прямое соединение";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}{std::lock_guard lock(ftp_mutex);ftp_note=title+"…";}
        ++report_generation;running=true;done=false;ftp_busy=true;ftp_page=0;
        worker=std::jthread([this,initial,op=std::move(op)](std::stop_token stop){
            Report r=initial;
            try{auto note=op(stop);r.state=TaskState::completed;r.result="ftp_ok";r.facts.push_back({"FTP/FTPS","observed","Сервер подтвердил операцию; имена и данные не сохраняются в отчёте",0});std::lock_guard lock(ftp_mutex);ftp_note=std::move(note);}
            catch(const std::exception& e){r.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;r.result=stop.stop_requested()?"ftp_cancelled":"ftp_failed";r.facts.push_back({"FTP/FTPS","error",stop.stop_requested()?"Отменено":"Операция не подтверждена",0});std::lock_guard lock(ftp_mutex);ftp_note=e.what();}
            r.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(r);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    static std::string ftp_summary(const FtpListing& r){return std::to_string(r.entries.size())+" объектов · "+(r.mlsd?"MLSD":"LIST, только просмотр")+" · пропущено "+std::to_string(r.skipped);}
    void connect_ftp(){
        if(!wifi_idle())return;capture();auto host=trim(values()[target_id]);auto port_text=trim(values()[code_id]);if(port_text.empty())port_text=ftp_security==FtpSecurity::implicit_tls?"990":"21";
        unsigned port=0;auto [end,ec]=std::from_chars(port_text.data(),port_text.data()+port_text.size(),port);if(ec!=std::errc{}||end!=port_text.data()+port_text.size()||!port||port>65535)throw std::invalid_argument("FTP: порт 1–65535");
        auto root=trim(values()[extra_id]);if(root.empty())root="/";
        if(ftp_security==FtpSecurity::plain&&MessageBoxW(hwnd,L"FTP передаёт пароль и файлы незашифрованными. Подключить выбранный вами локальный сервер?",L"Контур",MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        auto pass=take_gateway_input(4520);auto client=std::make_shared<FtpClient>(ftp_security,host,static_cast<unsigned short>(port),trim(values()[marker_id]),std::move(pass),root);
        if(!pass.empty())SecureZeroMemory(pass.data(),pass.size());if(auto field=GetDlgItem(viewport,extra_id))SetWindowTextW(field,L"");values()[extra_id].clear();
        launch_ftp("Подключение",[this,client](std::stop_token stop){auto listing=client->list(client->root(),stop);auto note=ftp_summary(listing);{std::lock_guard lock(ftp_mutex);ftp_client=client;ftp_listing=std::move(listing);}return note;});
    }
    void list_ftp(std::shared_ptr<FtpClient> client,std::string directory){
        launch_ftp("Каталог",[this,client,directory=std::move(directory)](std::stop_token stop){auto listing=client->list(directory,stop);auto note=ftp_summary(listing);{std::lock_guard lock(ftp_mutex);ftp_listing=std::move(listing);}return note;});
    }
    using FtpChange=std::function<std::string(const FtpClient&,std::stop_token)>;
    void change_ftp(std::shared_ptr<FtpClient> client,std::string directory,std::string title,FtpChange change){
        launch_ftp(std::move(title),[this,client,directory=std::move(directory),change=std::move(change)](std::stop_token stop){auto note=change(*client,stop);
            try{auto listing=client->list(directory,stop);std::lock_guard lock(ftp_mutex);ftp_listing=std::move(listing);}catch(...){note+="; список не обновлён";}return note;});
    }
    HWND mqtt_edit(int id,const wchar_t* cue,float x,float y,float w,float h,bool password=false,bool multi=false,const std::string& initial={}){
        auto field=widget(L"EDIT",initial,id,x,y,w,h,WS_TABSTOP|WS_BORDER|(password?ES_PASSWORD:0)|(multi?ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL:ES_AUTOHSCROLL));
        SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(field,EM_SETLIMITTEXT,multi?32768:4096,0);
        if(!multi)SendMessageW(field,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(cue));return field;
    }
    static std::string mqtt_log(const MqttState& s){std::string out;for(const auto& line:s.lines)out+=line+"\r\n";return out.empty()?"Сообщений пока нет":out;}
    void mqtt_start(){
        if(!mqtt)mqtt=std::make_unique<NativeMqtt>();
        auto host=trim(take_gateway_input(4530)),port_text=trim(take_gateway_input(4531)),client=trim(take_gateway_input(4532)),user=take_gateway_input(4533),pass=take_gateway_input(4534);
        struct Secret{std::string& a;std::string& b;~Secret(){if(!a.empty())SecureZeroMemory(a.data(),a.size());if(!b.empty())SecureZeroMemory(b.data(),b.size());}} secret{user,pass};
        if(host.empty()||client.empty())throw std::runtime_error("Укажите брокер и идентификатор клиента");
        unsigned port=mqtt_tls?8883:1883;
        if(!port_text.empty()){auto [end,ec]=std::from_chars(port_text.data(),port_text.data()+port_text.size(),port);if(ec!=std::errc{}||end!=port_text.data()+port_text.size()||!port||port>65535)throw std::runtime_error("Некорректный порт");}
        if(!mqtt_tls&&MessageBoxW(hwnd,L"Обычный MQTT отправляет логин, пароль и сообщения без шифрования. Только ваше доверенное локальное устройство. Подключить?",L"MQTT",MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        mqtt->start(std::move(host),static_cast<unsigned short>(port),mqtt_tls,std::move(client),std::move(user),std::move(pass),[this,window=hwnd]{if(!mqtt_posted.exchange(true))PostMessageW(window,mqtt_message,0,0);});build();
    }
    float mqtt_view(float w){
        if(!mqtt)mqtt=std::make_unique<NativeMqtt>();auto s=mqtt->state();mqtt_rendered=s.phase;float y=8;auto half=(w-10)/2;
        label("MQTT · устройства",0,y,w,38,23,true);y+=44;
        label(s.note,0,y,w,42,14,false,false,s.phase==MqttState::Phase::connected?palette.accent:palette.muted);y+=46;
        if(s.phase==MqttState::Phase::connecting){button("Отменить",0,y,w,38,[&]{mqtt->stop();build();},true);return y+46;}
        if(s.phase!=MqttState::Phase::connected){
            label("Встроенный клиент MQTT 3.1.1. TLS проверяет сертификат, пароль не сохраняется. Только явно указанный брокер.",0,y,w,55,14,false,false,palette.muted);y+=60;
            button("TLS / 8883",0,y,half,38,[&]{mqtt_tls=true;build();},mqtt_tls);button("MQTT / 1883",half+10,y,half,38,[&]{mqtt_tls=false;build();},!mqtt_tls);y+=46;
            mqtt_edit(4530,L"Брокер: имя или IPv4",0,y,w-110,38);mqtt_edit(4531,L"Порт",w-102,y,102,38,false,false,mqtt_tls?"8883":"1883");y+=46;
            mqtt_edit(4532,L"Уникальный ID клиента",0,y,w,38,false,false,"contour-"+std::to_string(GetCurrentProcessId()));y+=46;
            mqtt_edit(4533,L"Логин (необязательно)",0,y,w,38);y+=46;mqtt_edit(4534,L"Пароль (необязательно)",0,y,w,38,true);y+=46;
            button("Подключить",0,y,w,40,[&]{mqtt_start();},true);return y+50;
        }
        button("Отключить",0,y,w,38,[&]{mqtt->stop();build();});y+=46;
        mqtt_edit(4535,L"Фильтр: home/+/status",0,y,w,38);y+=46;
        button("Подписаться",0,y,half,38,[&]{auto t=take_gateway_input(4535);if(!mqtt->subscribe(std::move(t)))throw std::runtime_error("Неверный фильтр или очередь занята");},true);
        button("Отписаться",half+10,y,half,38,[&]{auto t=take_gateway_input(4535);if(!mqtt->unsubscribe(std::move(t)))throw std::runtime_error("Неверный фильтр или очередь занята");});y+=46;
        mqtt_edit(4536,L"Тема публикации (без + и #)",0,y,w,38);y+=46;mqtt_edit(4537,L"",0,y,w,82,false,true);y+=90;
        auto r=widget(L"BUTTON","Retain · оставить сообщение на брокере",4538,0,y,w,26,WS_TABSTOP|BS_AUTOCHECKBOX);SendMessageW(r,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);y+=32;
        button("Отправить QoS 0",0,y,w,40,[&]{bool retain=SendMessageW(GetDlgItem(viewport,4538),BM_GETCHECK,0,0)==BST_CHECKED;
            if(MessageBoxW(hwnd,retain?L"Отправить введённое сообщение и сохранить его на брокере? Оно может влиять на подключенные устройства.":L"Отправить введённое сообщение в эту тему? Оно может влиять на подключенные устройства. QoS 0 не подтверждает доставку.",L"MQTT",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
            auto t=take_gateway_input(4536),body=take_gateway_input(4537);if(!mqtt->publish(std::move(t),std::move(body),retain))throw std::runtime_error("Неверная тема, размер или очередь занята");},true);y+=48;
        label("Журнал сеанса · последние 60 событий",0,y,w,28,14,true);y+=32;report_box(mqtt_log(s),0,y,w,176);return y+188;
    }
    static std::string console_log(const ConsoleState& s){if(s.text.empty())return "Ожидание текста от устройства";std::string out;out.reserve(s.text.size()+256);for(char c:s.text){if(c=='\n')out+='\r';out+=c;}return out;}
    void console_start(){
        if(!console)console=std::make_unique<NativeConsole>();
        auto host=trim(take_gateway_input(4540)),port_text=trim(take_gateway_input(4541));
        if(host.empty())throw std::runtime_error("Укажите сервер или IP");
        unsigned port=console_kind==ConsoleKind::telnet?(console_tls?992:23):(console_tls?443:8080);
        if(!port_text.empty()){auto [end,ec]=std::from_chars(port_text.data(),port_text.data()+port_text.size(),port);if(ec!=std::errc{}||end!=port_text.data()+port_text.size()||!port||port>65535)throw std::runtime_error("Некорректный порт");}
        if(!console_tls&&MessageBoxW(hwnd,L"Текст, команды и пароль передаются открытым текстом. Используйте только своё доверенное локальное устройство. Продолжить?",L"Консоль",MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        console->start(std::move(host),static_cast<unsigned short>(port),console_tls,console_kind,[this,window=hwnd]{if(!console_posted.exchange(true))PostMessageW(window,console_message,0,0);});build();
    }
    float console_view(float w){
        if(!console)console=std::make_unique<NativeConsole>();auto s=console->state();console_rendered=s.phase;float y=8;auto half=(w-10)/2;
        label("Telnet / TCP · консоль",0,y,w,38,23,true);y+=44;
        label(s.note,0,y,w,42,14,false,false,s.phase==ConsoleState::Phase::connected?palette.accent:palette.muted);y+=46;
        if(s.phase==ConsoleState::Phase::connecting){button("Отменить",0,y,w,38,[&]{console->stop();build();},true);return y+46;}
        if(s.phase!=ConsoleState::Phase::connected){
            label("Текстовый сеанс без внешней программы. TLS проверяет сертификат. Telnet согласует опции отказом; Raw TCP передаёт только текст.",0,y,w,60,14,false,false,palette.muted);y+=66;
            button("Telnet",0,y,half,38,[&]{console_kind=ConsoleKind::telnet;build();},console_kind==ConsoleKind::telnet);button("Raw TCP",half+10,y,half,38,[&]{console_kind=ConsoleKind::raw;build();},console_kind==ConsoleKind::raw);y+=46;
            button("TLS",0,y,half,38,[&]{console_tls=true;build();},console_tls);button("Без TLS · LAN",half+10,y,half,38,[&]{console_tls=false;build();},!console_tls);y+=46;
            mqtt_edit(4540,L"Адрес вашего устройства",0,y,w-110,38);
            mqtt_edit(4541,L"Порт",w-102,y,102,38,false,false,std::to_string(console_kind==ConsoleKind::telnet?(console_tls?992:23):(console_tls?443:8080)));y+=46;
            button("Подключить",0,y,w,40,[&]{console_start();},true);return y+50;
        }
        button("Отключить",0,y,w,38,[&]{console->stop();build();});y+=46;
        report_box(console_log(s),0,y,w,214);y+=222;
        mqtt_edit(4542,L"Одна строка (CRLF)",0,y,w-96,38);
        button("Скрыть",w-88,y,88,38,[&]{auto f=GetDlgItem(viewport,4542);if(f){auto old=SendMessageW(f,EM_GETPASSWORDCHAR,0,0);SendMessageW(f,EM_SETPASSWORDCHAR,old?0:L'●',0);InvalidateRect(f,nullptr,TRUE);}});y+=46;
        button("Отправить строку",0,y,w,40,[&]{if(MessageBoxW(hwnd,L"Передать указанную строку удалённому устройству? Она может выполнить действие на нём.",L"Консоль",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;auto line=take_gateway_input(4542);if(!console->send(std::move(line)))throw std::runtime_error("Строка не принята в очередь или сеанс закрыт");},true);y+=48;
        label("Локальный ввод не сохраняется и не выводится здесь; удалённый сервер может повторить его в ответе.",0,y,w,45,13,false,false,palette.muted);return y+50;
    }
    using DlnaOperation=std::function<std::string(std::stop_token)>;
    void launch_dlna(std::string title,DlnaOperation op){
        if(!wifi_idle()){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(worker.joinable())worker.join();
        Report initial;initial.title="UPnP/DLNA · "+title;initial.target="local://dlna";initial.route="Текущая локальная сеть Windows, выбранный интерфейс или устройство";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}{std::lock_guard lock(dlna_mutex);dlna_note=title+"…";}
        ++report_generation;running=true;done=false;dlna_busy=true;dlna_visual_page=0;dlna_found_page=0;
        worker=std::jthread([this,initial,op=std::move(op)](std::stop_token stop){
            Report r=initial;
            try{auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))throw std::runtime_error("COM недоступен");struct Com{~Com(){CoUninitialize();}} com;
                auto note=op(stop);r.state=TaskState::completed;r.result="dlna_ok";r.facts.push_back({"UPnP/DLNA","observed","Ответы проверены; адреса и названия медиа не сохраняются в отчёте",0});std::lock_guard lock(dlna_mutex);dlna_note=std::move(note);
            }catch(const std::exception& e){r.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;r.result=stop.stop_requested()?"dlna_cancelled":"dlna_failed";r.facts.push_back({"UPnP/DLNA","error",stop.stop_requested()?"Отменено":"Операция не подтверждена",0});std::lock_guard lock(dlna_mutex);dlna_note=e.what();}
            r.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(r);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    void dlna_discover(const LanScope& scope){
        if(MessageBoxW(hwnd,wide("Найти медиасерверы в собственной сети на интерфейсе "+scope.name+"? Один локальный UDP M-SEARCH, ответы не открываются автоматически.").c_str(),L"UPnP / DLNA",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        launch_dlna("Поиск SSDP",[this,scope](std::stop_token stop){auto found=discover_dlna(scope,stop);auto n=found.size();{std::lock_guard lock(dlna_mutex);dlna_found=std::move(found);}return "Получено объявлений: "+std::to_string(n)+"; доступность каталога пока не проверена";});
    }
    void dlna_open(DeviceUrl url){
        auto warning=wide("Запросить описание и каталог с устройства "+url.origin()+"? Только чтение. "+(url.secure()?std::string("Сертификат проверяется."):std::string("HTTP без шифрования.")));
        if(MessageBoxW(hwnd,warning.c_str(),L"UPnP / DLNA",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        launch_dlna("Открытие каталога",[this,url=std::move(url)](std::stop_token stop){
            auto dev=dlna_describe(url,stop);auto page=dlna_browse(dev,"0",0,stop);auto count=page.items.size();
            {std::lock_guard lock(dlna_mutex);dlna_device=std::move(dev);dlna_page=std::move(page);dlna_path={{"0","Главная"}};dlna_offsets={0};}
            return "Каталог подтверждён: "+std::to_string(count)+" объектов на странице";
        });
    }
    void dlna_navigate(DlnaDevice dev,std::vector<std::pair<std::string,std::string>> path,std::vector<unsigned> offsets){
        if(offsets.empty()||offsets.size()>2000)throw std::runtime_error("DLNA: предел истории страниц");auto start=offsets.back();
        if(path.empty()||path.size()>32)throw std::runtime_error("DLNA: предел глубины каталога");
        launch_dlna("Каталог",[this,dev=std::move(dev),path=std::move(path),offsets=std::move(offsets),start](std::stop_token stop){
            auto page=dlna_browse(dev,path.back().first,start,stop);auto count=page.items.size();{std::lock_guard lock(dlna_mutex);dlna_page=std::move(page);dlna_path=std::move(path);dlna_offsets=std::move(offsets);}
            return "Получено "+std::to_string(count)+" объектов";
        });
    }
    float dlna_view(float w){
        std::optional<DlnaDevice> dev;DlnaPage page;std::vector<SsdpAnnouncement> found;std::vector<std::pair<std::string,std::string>> path;std::vector<unsigned> offsets;std::string note;
        {std::lock_guard lock(dlna_mutex);dev=dlna_device;page=dlna_page;found=dlna_found;path=dlna_path;offsets=dlna_offsets;note=dlna_note;}
        float y=8;auto half=(w-10)/2;
        label("UPnP / DLNA",0,y,w,38,23,true);y+=44;
        if(!note.empty()){label(note,0,y,w,52,14,false,false,palette.muted);y+=57;}
        if(dlna_busy){button("Отменить",0,y,w,38,report_cancel_action(),true);return y+48;}
        if(!dev){
            label("Найдите медиасервер по SSDP или укажите его описание. Список и папки читаются внутри Контура.",0,y,w,52,14,false,false,palette.muted);y+=60;
            mqtt_edit(4550,L"http://192.168.1.2:8200/desc.xml",0,y,w,38);y+=46;
            button("Открыть описание",0,y,w,40,[&]{dlna_open(local_device_url(trim(take_gateway_input(4550))));},true);y+=48;
            label("Поиск собственных медиасерверов",0,y,w,28,16,true);y+=36;
            try{auto scopes=local_lan_scopes();if(scopes.empty()){label("Нет активного подходящего LAN-интерфейса",0,y,w,36,14,false,false,palette.muted);y+=44;}
                for(auto& scope:scopes){tile(scope.name,scope.source+" · SSDP",0,y,w,62,[this,scope]{dlna_discover(scope);});y+=70;}
            }catch(const std::exception& e){label(e.what(),0,y,w,44,14,false,false,palette.muted);y+=52;}
            label("Объявленные устройства",0,y,w,28,16,true);y+=36;
            if(found.empty()){label("Пока нет объявлений",0,y,w,36,14,false,false,palette.muted);y+=44;}
            for(std::size_t i=dlna_found_page*8;i<std::min(found.size(),dlna_found_page*8+8);++i){const auto& a=found[i];tile(a.location.origin(),a.server.empty()?"ContentDirectory · проверить":a.server,0,y,w,62,[this,url=a.location]{dlna_open(url);});y+=70;}
            if(dlna_found_page>0)button("Предыдущие",0,y,half,36,[&]{--dlna_found_page;build();});if((dlna_found_page+1)*8<found.size())button("Следующие",half+10,y,half,36,[&]{++dlna_found_page;build();});y+=44;
            return y+8;
        }
        panel(0,y,w,78);label(dev->name,12,y+6,w-24,30,18,true,true);label(dev->manufacturer+" "+dev->model+" · "+dev->description.origin(),12,y+37,w-24,34,13,false,true,palette.muted);y+=87;
        button("Закрыть каталог",0,y,half,38,[&]{{std::lock_guard lock(dlna_mutex);dlna_device.reset();dlna_page={};dlna_path.clear();dlna_offsets={0};dlna_note.clear();}build();});
        button("В папку выше",half+10,y,half,38,[this,dev,path]()mutable{if(path.size()>1){path.pop_back();dlna_navigate(*dev,std::move(path),{0});}},path.size()>1);y+=46;
        label((path.empty()?"":path.back().second)+" · "+(page.number_returned?std::to_string(page.start+1)+"–"+std::to_string(page.start+page.number_returned):std::string("0"))+(page.total_matches?" из "+std::to_string(page.total_matches):""),0,y,w,30,15,true);y+=38;
        if(page.items.empty()){label("Папка пуста; сервер подтвердил 0 объектов.",0,y,w,40,14,false,false,palette.muted);y+=48;}
        auto first=dlna_visual_page*10,last=std::min(first+10,page.items.size());if(first>=page.items.size()&&first){dlna_visual_page=0;first=0;last=std::min<std::size_t>(10,page.items.size());}
        for(auto i=first;i<last;++i){auto item=page.items[i];
            if(item.container)tile(item.title,"Папка",0,y,w,58,[this,dev,path,item]()mutable{path.push_back({item.id,item.title});dlna_navigate(*dev,std::move(path),{0});});
            else if(item.media){tile(item.title,item.mime+" · "+item.media->origin(),0,y,w-100,58,[this,item]{auto url=item.media->string();auto message=wide("Открыть выбранное медиа с "+item.media->origin()+"? Ссылка проверена на принадлежность устройству. Кодеки и возможные перенаправления определяет встроенный Windows-плеер, не все потоки поддерживаются.");if(MessageBoxW(hwnd,message.c_str(),L"DLNA",MB_YESNO|MB_ICONQUESTION)==IDYES)open_tv_url(url,item.title);});
                button("Проверить",w-92,y,92,58,[this,item]{auto url=Url::parse(item.media->string());if(!url.secure()&&MessageBoxW(hwnd,L"Проверить выбранное медиа по HTTP без шифрования?",L"DLNA",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;launch_dlna("Проверка медиа",[url](std::stop_token stop){auto sample=probe_stream(url,"Текущая сеть Windows",stop);if(sample.state==StreamProbeState::cancelled)throw std::runtime_error("Отменено");auto note=stream_probe_state_name(sample.state)+": "+sample.detail;if(sample.state!=StreamProbeState::sample&&sample.state!=StreamProbeState::manifest)throw std::runtime_error(note);return note;});});}
            else{panel(0,y,w,58);label(item.title,10,y+5,w-20,24,15,true,true);label("Нет подходящего HTTP(S) аудио/видео этого устройства",10,y+29,w-20,24,12,false,true,palette.muted);}
            y+=66;
        }
        if(dlna_visual_page>0)button("Предыдущие",0,y,half,36,[&]{--dlna_visual_page;build();});
        if(last<page.items.size())button("Следующие",half+10,y,half,36,[&]{++dlna_visual_page;build();});y+=44;
        if(offsets.size()>1)button("Страница назад",0,y,half,38,[this,dev,path,offsets]()mutable{offsets.pop_back();dlna_navigate(*dev,path,std::move(offsets));});
        if(page.has_more)button("Загрузить ещё",half+10,y,half,38,[this,dev,path,page,offsets]()mutable{offsets.push_back(page.start+page.number_returned);dlna_navigate(*dev,path,std::move(offsets));},true);return y+50;
    }
    using CameraOperation=std::function<std::string(std::stop_token)>;
    void clear_camera_stream_locked(){
        if(!camera_uri.empty())SecureZeroMemory(camera_uri.data(),camera_uri.size());
        if(!camera_selected_profile.empty())SecureZeroMemory(camera_selected_profile.data(),camera_selected_profile.size());
        camera_uri.clear();camera_selected_profile.clear();++camera_selection_generation;
    }
    void clear_camera(){
        ++camera_view_epoch;
        std::lock_guard lock(camera_mutex);camera_client.reset();camera_device.reset();clear_camera_stream_locked();camera_note.clear();camera_page=0;
    }
    bool camera_onvif_visible(){return root==1&&state().page=="onvif"&&IsWindowVisible(hwnd)&&!IsIconic(hwnd);}
    bool camera_video_page_visible(){return root==1&&state().page=="camera-video"&&IsWindowVisible(hwnd)&&!IsIconic(hwnd);}
    void camera_video_leave(){
        ++camera_view_epoch;KillTimer(hwnd,camera_video_timer);
        if(camera_player)camera_player->request_stop();
        if(camera_surface)InvalidateRect(camera_surface,nullptr,FALSE);
    }
    void camera_privacy_leave(){
        camera_video_leave();
        // Revoke before unrelated shutdown work; discard is checked under
        // camera_mutex by every ONVIF publication. No wait on this UI path.
        if(camera_busy&&worker.joinable()){camera_discard=true;worker.request_stop();}
        clear_camera();
        if(viewport&&rendered_root==1&&rendered_page=="onvif"){
            for(int id:{4560,4561,4562,4563})if(auto edit=GetDlgItem(viewport,id)){
                SetWindowTextW(edit,L"");SendMessageW(edit,EM_EMPTYUNDOBUFFER,0,0);
            }
            if(auto start=GetDlgItem(viewport,4566))EnableWindow(start,FALSE);
        }
    }
    void refresh_camera_video(){
        if(!camera_player||(!camera_video_page_visible()&&!camera_onvif_visible())){KillTimer(hwnd,camera_video_timer);return;}
        const bool clean=camera_player->poll_cleanup();auto s=camera_player->state();
        if(camera_video_page_visible()){
            if(auto status=GetDlgItem(viewport,4564)){auto note=wide(s.note);SetWindowTextW(status,note.c_str());InvalidateRect(status,nullptr,FALSE);}
            if(camera_surface)InvalidateRect(camera_surface,nullptr,FALSE);
            if(!clean)SetTimer(hwnd,camera_video_timer,80,nullptr);else KillTimer(hwnd,camera_video_timer);
        }else{
            if(auto start=GetDlgItem(viewport,4566))EnableWindow(start,clean&&!camera_busy);
            if(auto status=GetDlgItem(viewport,4567))SetWindowTextW(status,clean?L"":L"Предыдущий видеосеанс завершается…");
            if(!clean)SetTimer(hwnd,camera_video_timer,120,nullptr);else KillTimer(hwnd,camera_video_timer);
        }
    }
    void launch_camera(std::string title,CameraOperation op){
        if(!wifi_idle()){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(worker.joinable())worker.join();
        Report initial;initial.title="ONVIF · "+title;initial.target="local://camera";initial.route="Текущий локальный маршрут Windows · только чтение";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}{std::lock_guard lock(camera_mutex);camera_note=title+"…";}
        ++report_generation;running=true;done=false;camera_busy=true;camera_discard=false;camera_page=0;
        worker=std::jthread([this,initial,op=std::move(op)](std::stop_token stop){
            Report r=initial;
            try{auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))throw std::runtime_error("COM недоступен");struct Com{~Com(){CoUninitialize();}} com;
                auto note=op(stop);std::lock_guard lock(camera_mutex);if(stop.stop_requested()||camera_discard)throw std::runtime_error("Отменено");r.state=TaskState::completed;r.result="onvif_ok";r.facts.push_back({"ONVIF","observed","Прочитаны данные камеры; пароли, профили и URI не сохраняются в журнале",0});camera_note=std::move(note);
            }catch(const std::exception& e){r.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;r.result=stop.stop_requested()?"onvif_cancelled":"onvif_failed";r.facts.push_back({"ONVIF","error",stop.stop_requested()?"Отменено":"Операция не подтверждена",0});std::lock_guard lock(camera_mutex);if(!camera_discard)camera_note=e.what();}
            r.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(r);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    void camera_open(){
        if(!camera_onvif_visible())return;const auto view_epoch=camera_view_epoch;
        auto raw=trim(take_gateway_input(4560)),user=take_gateway_input(4561),pass=take_gateway_input(4562);
        struct Secret{std::string& u;std::string& p;~Secret(){if(!u.empty())SecureZeroMemory(u.data(),u.size());if(!p.empty())SecureZeroMemory(p.data(),p.size());}} secret{user,pass};
        auto url=local_device_url(raw);
        if(!url.secure()&&MessageBoxW(hwnd,L"ONVIF по HTTP не шифрует запросы; UsernameToken/Digest не заменяют TLS. Подключить только свою доверенную камеру?",L"ONVIF",MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        if(!camera_onvif_visible()||camera_view_epoch!=view_epoch)throw std::runtime_error("Страница камеры изменилась; подтвердите заново");
        clear_camera();auto client=std::make_shared<OnvifClient>(std::move(url),std::move(user),std::move(pass));
        launch_camera("Опрос камеры",[this,client](std::stop_token stop){auto device=client->inspect(stop);auto n=device.profiles.size();{std::lock_guard lock(camera_mutex);if(stop.stop_requested()||camera_discard)throw std::runtime_error("Отменено");camera_client=client;camera_device=std::move(device);}return "Подтверждено профилей: "+std::to_string(n);});
    }
    void camera_copy(){
        if(!camera_onvif_visible())return;const auto epoch=camera_view_epoch;std::string uri;std::uint64_t selection=0;{std::lock_guard lock(camera_mutex);uri=camera_uri;selection=camera_selection_generation;}if(uri.empty())return;
        struct Clear{std::string& value;~Clear(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}} clear{uri};
        if(MessageBoxW(hwnd,L"Скопировать RTSP адрес без встроенных данных входа? Ссылка может содержать приватный идентификатор.",L"ONVIF",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        if(!camera_onvif_visible()||camera_view_epoch!=epoch)return;
        {std::lock_guard lock(camera_mutex);if(camera_selection_generation!=selection||camera_uri!=uri)return;}
        auto value=wide(uri);auto memory=GlobalAlloc(GMEM_MOVEABLE,(value.size()+1)*sizeof(wchar_t));if(!memory)throw std::runtime_error("Буфер обмена недоступен");
        auto data=GlobalLock(memory);if(!data){GlobalFree(memory);throw std::runtime_error("Буфер обмена недоступен");}
        memcpy(data,value.c_str(),(value.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);
        if(!OpenClipboard(hwnd)){GlobalFree(memory);throw std::runtime_error("Буфер обмена недоступен");}EmptyClipboard();
        if(!SetClipboardData(CF_UNICODETEXT,memory)){GlobalFree(memory);CloseClipboard();throw std::runtime_error("Буфер обмена недоступен");}CloseClipboard();
        MessageBoxW(hwnd,L"Адрес скопирован. Вход и воспроизведение не выполнялись.",L"ONVIF",MB_OK);if(!uri.empty())SecureZeroMemory(uri.data(),uri.size());
    }
    static LRESULT CALLBACK camera_video_proc(HWND surface,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
        auto* app=reinterpret_cast<App*>(data);if(!app||!app->camera_player)return DefSubclassProc(surface,msg,wp,lp);
        if(msg==WM_PAINT){
            auto state=app->camera_player->state();PAINTSTRUCT paint{};auto dc=BeginPaint(surface,&paint);RECT client{};GetClientRect(surface,&client);FillRect(dc,&client,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            if(state.frame&&state.frame->width&&state.frame->height&&client.right>0&&client.bottom>0){
                auto& f=*state.frame;auto dw=client.right,dh=static_cast<LONG>(std::int64_t(dw)*f.height/f.width);
                if(dh>client.bottom){dh=client.bottom;dw=static_cast<LONG>(std::int64_t(dh)*f.width/f.height);}
                if(dw>0&&dh>0){BITMAPINFO bitmap{};bitmap.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bitmap.bmiHeader.biWidth=static_cast<LONG>(f.width);bitmap.bmiHeader.biHeight=-static_cast<LONG>(f.height);bitmap.bmiHeader.biPlanes=1;bitmap.bmiHeader.biBitCount=32;bitmap.bmiHeader.biCompression=BI_RGB;
                    SetStretchBltMode(dc,COLORONCOLOR);StretchDIBits(dc,(client.right-dw)/2,(client.bottom-dh)/2,dw,dh,0,0,f.width,f.height,f.bgra.data(),&bitmap,DIB_RGB_COLORS,SRCCOPY);}
            }EndPaint(surface,&paint);return 0;
        }
        if(msg==WM_ERASEBKGND)return 1;return DefSubclassProc(surface,msg,wp,lp);
    }
    void camera_video_start(){
        if(camera_busy||!camera_onvif_visible())return;
        if(camera_player&&!camera_player->poll_cleanup())throw std::runtime_error("RTSP: предыдущий видеосеанс ещё не завершён");
        std::shared_ptr<OnvifClient> client;std::optional<OnvifDevice> dev;std::string uri,profile;std::uint64_t selected=0;
        struct Clear{std::string& a;std::string& b;~Clear(){if(!a.empty())SecureZeroMemory(a.data(),a.size());if(!b.empty())SecureZeroMemory(b.data(),b.size());}} clear{uri,profile};
        {std::lock_guard lock(camera_mutex);client=camera_client;dev=camera_device;uri=camera_uri;profile=camera_selected_profile;selected=camera_selection_generation;}
        if(!client||!dev||uri.empty()||profile.empty()||std::none_of(dev->profiles.begin(),dev->profiles.end(),[&](const auto& p){return p.token==profile;}))throw std::runtime_error("Выберите подтверждённый профиль камеры");
        const auto view_epoch=camera_view_epoch;
        if(MessageBoxW(hwnd,L"Запустить выбранное видео собственной камеры? RTSP/TCP без шифрования, Digest при необходимости. Только H.264 видео до 1920×1088, без звука и записи.",L"RTSP · просмотр",MB_YESNO|MB_ICONWARNING)!=IDYES)return;
        // This modal pumps UI messages. A changed selection/page, hide, suspend
        // or network receipt may not authorize a later session.
        if(!camera_onvif_visible()||camera_view_epoch!=view_epoch||camera_busy||camera_discard)throw std::runtime_error("Выбор камеры изменился; подтвердите заново");
        {std::lock_guard lock(camera_mutex);
            if(camera_selection_generation!=selected||camera_client!=client||!camera_device||
                camera_device->base.string()!=dev->base.string()||camera_device->media.string()!=dev->media.string()||
                camera_device->media_ns!=dev->media_ns||camera_device->network!=dev->network||camera_uri!=uri||camera_selected_profile!=profile||
                std::none_of(camera_device->profiles.begin(),camera_device->profiles.end(),[&](const auto& p){return p.token==profile;}))
                throw std::runtime_error("Выбор камеры изменился; подтвердите заново");
        }
        if(!camera_player)camera_player=std::make_unique<NativeCameraPlayer>();
        // OnvifClient independently rechecks the exact current LAN route/trust.
        client->play(*camera_player,*dev,uri);
        try{push("camera-video");}catch(...){camera_video_leave();throw;}
    }
    float camera_video_view(float w){
        if(!camera_player)camera_player=std::make_unique<NativeCameraPlayer>();camera_player->poll_cleanup();auto s=camera_player->state();
        label("Камера · RTSP / H.264",0,8,w,36,22,true);auto status=label(s.note,0,50,w,48,14,false,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,4564);
        if(!camera_surface){camera_surface=CreateWindowExW(0,L"STATIC",L"Изображение камеры",WS_CHILD|SS_NOTIFY,0,0,1,1,viewport,reinterpret_cast<HMENU>(4565),instance,nullptr);if(!camera_surface)throw std::runtime_error("Окно видео недоступно");SetWindowSubclass(camera_surface,camera_video_proc,4,reinterpret_cast<DWORD_PTR>(this));}
        camera_video_visible=true;camera_video_y=105;camera_video_h=std::clamp(w*9/16,180.0f,360.0f);float y=camera_video_y+camera_video_h+12;
        button("Остановить и вернуться",0,y,w,40,[&]{camera_video_leave();back();},true);y+=48;
        label("Кадры появляются только после реального декодирования. При потере связи окно очищается. Видео и пароли не записываются.",0,y,w,58,13,false,false,palette.muted);return y+66;
    }
    float camera_view(float w){
        std::shared_ptr<OnvifClient> client;std::optional<OnvifDevice> dev;std::string uri,note;
        {std::lock_guard lock(camera_mutex);client=camera_client;dev=camera_device;uri=camera_uri;note=camera_note;}
        float y=8;auto half=(w-10)/2;label("ONVIF · камеры",0,y,w,38,23,true);y+=44;
        if(!note.empty()){label(note,0,y,w,52,14,false,false,palette.muted);y+=58;}
        if(camera_busy){button("Отменить",0,y,w,38,report_cancel_action(),true);return y+48;}
        if(!client||!dev){
            label("Прочитать сведения и профили своей камеры. ONVIF Media1/Media2, UsernameToken и HTTP Digest; без изменения настроек. Пароль только на сеанс.",0,y,w,64,14,false,false,palette.muted);y+=71;
            mqtt_edit(4560,L"http://192.168.1.2/onvif/device_service",0,y,w,38);y+=46;
            mqtt_edit(4561,L"Логин камеры",0,y,w,38);y+=46;mqtt_edit(4562,L"Пароль",0,y,w,38,true);y+=46;
            button("Прочитать камеру",0,y,w,40,[&]{camera_open();},true);return y+50;
        }
        label(dev->base.origin()+" · "+(dev->media_ns.find("/ver20/")!=std::string::npos?"Media2":"Media1"),0,y,w,34,16,true);y+=40;
        for(auto& [key,value]:dev->info){label(key+": "+value,0,y,w,42,14);y+=46;}
        if(dev->info.empty()){label("Сведения об устройстве не поддержаны; профили проверены отдельно.",0,y,w,46,13,false,false,palette.muted);y+=50;}
        button("Закрыть сеанс",0,y,w,38,[&]{clear_camera();build();});y+=46;
        label("Видеопрофили",0,y,w,28,17,true);y+=36;
        if(dev->profiles.empty()){label("Камера вернула пустой список профилей.",0,y,w,42,14,false,false,palette.muted);y+=48;}
        auto first=camera_page*8,last=std::min(first+8,dev->profiles.size());if(first>=dev->profiles.size()&&first){camera_page=0;first=0;last=std::min<std::size_t>(8,dev->profiles.size());}
        for(auto i=first;i<last;++i){auto profile=dev->profiles[i];tile(profile.name,"Получить адрес RTSP",0,y,w,58,[this,client,dev,profile]{
            if(!camera_onvif_visible())return;
            if(!wifi_idle()){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
            std::uint64_t selection=0;
            {std::lock_guard lock(camera_mutex);if(camera_client!=client||!camera_device||camera_device->network!=dev->network||camera_device->base.string()!=dev->base.string())return;
                clear_camera_stream_locked();selection=camera_selection_generation;}
            launch_camera("Получение адреса",[this,client,dev,profile,selection](std::stop_token stop){
                auto uri=client->stream_uri(*dev,profile.token,stop);auto selected_profile=profile.token;
                struct Clear{std::string& s;std::string& p;~Clear(){if(!s.empty())SecureZeroMemory(s.data(),s.size());if(!p.empty())SecureZeroMemory(p.data(),p.size());}} clear{uri,selected_profile};
                {std::lock_guard lock(camera_mutex);if(stop.stop_requested()||camera_discard||camera_client!=client||camera_selection_generation!=selection)throw std::runtime_error("Отменено");
                    camera_uri=std::move(uri);camera_selected_profile=std::move(selected_profile);++camera_selection_generation;}
                return "Камера подтвердила RTSP адрес; поток не запущен";
            });
        });y+=66;}
        if(camera_page>0)button("Предыдущие",0,y,half,36,[&]{--camera_page;build();});
        if(last<dev->profiles.size())button("Следующие",half+10,y,half,36,[&]{++camera_page;build();});y+=44;
        if(!uri.empty()){label("Адрес RTSP подтверждён",0,y,w,30,16,true);y+=36;
            auto edit=widget(L"EDIT",uri,4563,0,y,w,38,WS_TABSTOP|WS_BORDER|ES_READONLY|ES_AUTOHSCROLL);SendMessageW(edit,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);y+=46;
            auto clean=!camera_player||camera_player->poll_cleanup();auto view=button("Смотреть видео",0,y,half,40,[&]{camera_video_start();},true,nullptr,4566);EnableWindow(view,clean);button("Копировать адрес",half+10,y,half,40,[&]{camera_copy();});y+=48;
            auto pending=label(clean?"":"Предыдущий видеосеанс завершается…",0,y,w,24,13,false,false,palette.muted);SetWindowLongPtrW(pending,GWLP_ID,4567);y+=28;
            label("Поток не проверен до фактического декодирования. Встроенный H.264/TCP, без звука; профиль и кодек должны быть поддержаны.",0,y,w,60,14,false,false,palette.muted);y+=66;
        }return y+10;
    }
    void rdp_draft_clear(){rdp_draft_host.clear();rdp_draft_port="3389";if(!rdp_draft_user.empty())SecureZeroMemory(rdp_draft_user.data(),rdp_draft_user.size());rdp_draft_user.clear();}
    void rdp_size(unsigned w,unsigned h){rdp_draft_host=take_gateway_input(4570);rdp_draft_port=take_gateway_input(4571);rdp_draft_user=take_gateway_input(4572);rdp_width=w;rdp_height=h;build();}
    void rdp_stop(){
        KillTimer(hwnd,rdp_timer);if(rdp_client)rdp_client->stop();rdp_client.reset();rdp_state={};rdp_draft_clear();if(rdp_surface)ShowWindow(rdp_surface,SW_HIDE);
    }
    void rdp_prepare(){
        auto host=take_gateway_input(4570),port=take_gateway_input(4571),user=take_gateway_input(4572);
        auto endpoint=rdp_endpoint(host,port,user,rdp_width,rdp_height);rdp_stop();
        try{
            if(!rdp_surface){rdp_surface=CreateWindowExW(0,L"STATIC",L"RDP · удалённый экран",WS_CHILD|WS_TABSTOP|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,0,0,1,1,viewport,reinterpret_cast<HMENU>(4573),instance,nullptr);if(!rdp_surface)throw std::runtime_error("RDP: контейнер недоступен");}
            RECT area{};GetClientRect(viewport,&area);MoveWindow(rdp_surface,0,100,std::max<LONG>(1,area.right),std::max<LONG>(1,area.bottom-100),TRUE);ShowWindow(rdp_surface,SW_SHOW);
            rdp_client=std::make_unique<NativeRdp>(rdp_surface);rdp_client->prepare(endpoint);rdp_state=rdp_client->poll();build();
        }catch(const std::exception& e){rdp_stop();rdp_state={RdpPhase::failed,e.what()};build();}
    }
    void rdp_connect(){
        if(!rdp_client||rdp_state.phase!=RdpPhase::ready)return;
        if(MessageBoxW(hwnd,L"Подключиться к указанному рабочему столу? Сервер должен успешно пройти проверку подлинности. Windows может показать собственный диалог входа; пароль не передаётся в Контур. Диски, буфер обмена и другие перенаправления отключены.",L"RDP",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        try{rdp_client->connect();rdp_state=rdp_client->poll();SetTimer(hwnd,rdp_timer,300,nullptr);build();}
        catch(const std::exception& e){rdp_stop();rdp_state={RdpPhase::failed,e.what()};build();}
    }
    void rdp_tick(){
        if(!rdp_client)return;try{auto now=rdp_client->poll();bool changed=now.phase!=rdp_state.phase;rdp_state=std::move(now);if(rdp_state.phase==RdpPhase::failed){KillTimer(hwnd,rdp_timer);rdp_client.reset();}
            if(changed&&root==1&&state().page=="rdp")build();
        }catch(const std::exception& e){rdp_stop();rdp_state={RdpPhase::failed,e.what()};if(root==1&&state().page=="rdp")build();}
    }
    float rdp_view(float w){
        label("Удалённый рабочий стол · RDP",0,8,w,38,22,true);float y=52;auto half=(w-10)/2;
        label(rdp_state.note,0,y,w,60,14,false,false,palette.muted);y+=66;
        if(rdp_state.phase==RdpPhase::off||rdp_state.phase==RdpPhase::failed){
            label("Встроенный системный RDP-контрол Windows, без внешнего клиента. Укажите свой сервер; сертификат/подлинность проверяет Windows.",0,y,w,60,14,false,false,palette.muted);y+=68;
            mqtt_edit(4570,L"Имя или IPv4 вашего сервера",0,y,w-110,38,false,false,rdp_draft_host);mqtt_edit(4571,L"Порт",w-102,y,102,38,false,false,rdp_draft_port);y+=46;
            mqtt_edit(4572,L"Имя пользователя (необязательно)",0,y,w,38,false,false,rdp_draft_user);y+=46;
            auto third=(w-12)/3;button("1024×768",0,y,third,36,[&]{rdp_size(1024,768);},rdp_width==1024);
            button("1280×720",third+6,y,third,36,[&]{rdp_size(1280,720);},rdp_width==1280);
            button("1920×1080",2*third+12,y,third,36,[&]{rdp_size(1920,1080);},rdp_width==1920);y+=44;
            button("Подготовить",0,y,w,42,[&]{rdp_prepare();},true);return y+52;
        }
        if(rdp_state.phase==RdpPhase::ready){button("Подключиться",0,y,half,40,[&]{rdp_connect();},true);button("Отмена",half+10,y,half,40,[&]{rdp_stop();build();});y+=48;}
        else{button("Отключиться",0,y,w,40,[&]{rdp_stop();build();},true);y+=48;}
        rdp_visible=true;rdp_y=y;rdp_h=std::clamp(w*9/16,230.0f,420.0f);y+=rdp_h+10;
        label("Клавиатура и мышь управляют выбранным рабочим столом. Отключение не завершает удалённую Windows-сессию.",0,y,w,52,13,false,false,palette.muted);return y+60;
    }
    void smb_leave(){
        if(smb_busy){smb_discard=true;if(worker.joinable())worker.request_stop();}
        std::lock_guard lock(smb_mutex);smb_client.reset();smb_listing={};smb_note.clear();
    }
    using SmbOperation=std::function<std::string(std::stop_token)>;
    void launch_smb(std::string title,SmbOperation op){
        if(!wifi_idle()){MessageBoxW(hwnd,L"Дождитесь завершения текущей задачи.",L"Контур",MB_OK);return;}
        if(worker.joinable())worker.join();
        Report initial;initial.title="SMB3 · "+title;initial.target="local://smb";initial.route="Прямой локальный SMB3, шифрование";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}{std::lock_guard lock(smb_mutex);smb_note=title+"…";}
        ++report_generation;running=true;done=false;smb_busy=true;smb_discard=false;smb_page=0;
        worker=std::jthread([this,initial,op=std::move(op)](std::stop_token stop){
            Report r=initial;
            try{auto note=op(stop);r.state=TaskState::completed;r.result="smb3_ok";r.facts.push_back({"SMB3","observed","Защищённая операция подтверждена; путь, учётная запись и файлы не сохраняются в отчёте",0});std::lock_guard lock(smb_mutex);if(!smb_discard)smb_note=std::move(note);}
            catch(const std::exception& e){r.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;r.result=stop.stop_requested()?"smb_cancelled":"smb_failed";r.facts.push_back({"SMB3","error",stop.stop_requested()?"Отменено":"Операция не подтверждена",0});std::lock_guard lock(smb_mutex);if(!smb_discard)smb_note=e.what();}
            r.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(r);}done=true;PostMessageW(hwnd,done_message,0,0);
        });tray();build();
    }
    static std::string smb_summary(const SmbListing& value){
        auto version=value.dialect==0x311?"3.1.1":value.dialect==0x302?"3.0.2":"3.0";
        return std::string("SMB ")+version+" · шифрование · "+std::to_string(value.entries.size())+" объектов · пропущено "+std::to_string(value.omitted);
    }
    void list_smb(std::shared_ptr<SmbClient> client,std::string directory){
        launch_smb("Чтение папки",[this,client,directory=std::move(directory)](std::stop_token stop){
            auto listing=client->list(directory,stop);auto note=smb_summary(listing);
            {std::lock_guard lock(smb_mutex);if(!smb_discard){smb_client=client;smb_listing=std::move(listing);}}return note;
        });
    }
    using SmbChange=std::function<std::string(const SmbClient&,std::stop_token)>;
    void change_smb(std::shared_ptr<SmbClient> client,std::string directory,std::string title,SmbChange op){
        launch_smb(std::move(title),[this,client,directory=std::move(directory),op=std::move(op)](std::stop_token stop){
            auto note=op(*client,stop);
            try{auto listing=client->list(directory,stop);auto summary=smb_summary(listing);std::lock_guard lock(smb_mutex);if(!smb_discard)smb_listing=std::move(listing);return note+" · "+summary;}
            catch(...){return note+" · обновите список вручную";}
        });
    }
    void connect_smb(){
        if(!wifi_idle())return;
        auto host=trim(take_gateway_input(4580)),share=take_gateway_input(4581),domain=trim(take_gateway_input(4582)),user=take_gateway_input(4583),pass=take_gateway_input(4584);
        struct Secret{std::string& value;~Secret(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}} wipe{pass};
        auto endpoint=smb_endpoint(host,"445",share,domain,user);
        auto client=std::make_shared<SmbClient>(std::move(endpoint),std::move(pass));list_smb(client,"");
    }
    float smb_view(float w){
        std::shared_ptr<SmbClient> client;SmbListing listing;std::string note;{std::lock_guard lock(smb_mutex);client=smb_client;listing=smb_listing;note=smb_note;}
        float y=8;auto half=(w-10)/2;label("Общие папки · SMB3",0,y,w,38,23,true);y+=44;
        if(!client){
            label("Локальная сеть · TCP 445. Только SMB3 с шифрованием, явная учётная запись. Старый SMB1, анонимный вход и DFS не используются.",0,y,w,64,14,false,false,palette.muted);y+=72;
            mqtt_edit(4580,L"IPv4 вашего файлового сервера",0,y,w,38);y+=46;
            mqtt_edit(4581,L"Имя общей папки (например, Media)",0,y,w,38);y+=46;
            mqtt_edit(4582,L"Домен или имя сервера (необязательно)",0,y,w,38);y+=46;
            mqtt_edit(4583,L"Пользователь",0,y,w,38);y+=46;
            mqtt_edit(4584,L"Пароль (не сохраняется)",0,y,w,38,true);y+=46;
            if(smb_busy)button("Отменить",0,y,w,40,report_cancel_action(),true);else button("Открыть папку",0,y,w,40,[&]{connect_smb();},true);y+=48;
            if(!note.empty()){label(note,0,y,w,54,14,false,false,palette.muted);y+=60;}return y+10;
        }
        panel(0,y,w,66);label(listing.path.empty()?"Корень общей папки":listing.path,12,y+7,w-24,25,15,true,true);label(smb_summary(listing),12,y+34,w-24,24,13,false,true,palette.muted);y+=74;
        if(smb_busy){button("Отменить операцию",0,y,w,38,report_cancel_action(),true);y+=46;}
        else{
            button("Вверх",0,y,half,36,[this,client,listing]{auto parts=smb_path(listing.path);if(!parts.empty())parts.pop_back();list_smb(client,smb_join(parts));});
            button("Обновить",half+10,y,half,36,[this,client,listing]{list_smb(client,listing.path);},true);y+=44;
            button("Закрыть",0,y,w,36,[&]{smb_leave();build();});y+=44;
            mqtt_edit(4650,L"Имя новой папки или новое имя",0,y,w,38);y+=46;
            button("Создать папку",0,y,half,38,[this,client,listing]{auto name=smb_component(trim(take_gateway_input(4650)));auto question=L"Создать папку на сервере: "+wide(name)+L"?";if(MessageBoxW(hwnd,question.c_str(),L"SMB3",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;change_smb(client,listing.path,"Создание папки",[path=listing.path,name](const SmbClient& c,std::stop_token stop){c.mkdir(path,name,stop);return "Папка создана";});},false,nullptr,4651);
            button("Загрузить файл",half+10,y,half,38,[this,client,listing]{auto file=file_dialog(false,L"Все файлы\0*.*\0\0",nullptr);if(file.empty())return;auto name=smb_component(utf8(file.filename().wstring()));auto question=L"Загрузить на сервер: "+wide(name)+L"? Существующий файл не будет перезаписан.";if(MessageBoxW(hwnd,question.c_str(),L"SMB3",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;change_smb(client,listing.path,"Загрузка файла",[path=listing.path,name,file](const SmbClient& c,std::stop_token stop){return "Загружено "+std::to_string(c.upload(path,name,file,stop))+" байт";});},false,nullptr,4652);y+=46;
        }
        if(!note.empty()){label(note,0,y,w,47,14,false,false,palette.muted);y+=54;}
        label("Файлы до 256 МБ, без перезаписи. Переименование/удаление только по подтверждённому ID; папки удаляются только пустые. Ссылки не используются.",0,y,w,72,13,false,false,palette.muted);y+=78;
        auto pages=std::max<std::size_t>(1,(listing.entries.size()+11)/12);smb_page=std::min(smb_page,pages-1);
        label("Объектов: "+std::to_string(listing.entries.size())+" · "+std::to_string(smb_page+1)+"/"+std::to_string(pages),0,y,w,28,15,true);y+=34;
        for(std::size_t i=smb_page*12;i<std::min(listing.entries.size(),(smb_page+1)*12);++i){
            auto entry=listing.entries[i];auto detail=entry.directory?"Папка":std::to_string(entry.size/1024)+" КБ · скачать";bool can_change=entry.inode!=0&&!smb_busy;
            tile(entry.name,detail,0,y,can_change?w-148:w,58,[this,client,listing,entry]{if(smb_busy)return;if(entry.directory){auto parts=smb_path(listing.path);parts.push_back(smb_component(entry.name));list_smb(client,smb_join(parts));return;}
                auto dest=file_dialog(true,L"Все файлы\0*.*\0\0",nullptr);if(dest.empty())return;
                launch_smb("Скачивание",[client,path=listing.path,entry,dest](std::stop_token stop){return "Сохранено "+std::to_string(client->download(path,entry,dest,stop))+" байт";});});
            if(can_change){button("Имя",w-142,y,66,58,[this,client,listing,entry]{auto name=smb_component(trim(take_gateway_input(4650)));auto question=L"Переименовать "+wide(entry.name)+L" в "+wide(name)+L"? Перезапись запрещена.";if(MessageBoxW(hwnd,question.c_str(),L"SMB3",MB_YESNO|MB_ICONQUESTION)==IDYES)change_smb(client,listing.path,"Переименование",[path=listing.path,entry,name](const SmbClient& c,std::stop_token stop){c.rename(path,entry,name,stop);return "Переименование подтверждено";});});
                button("Удалить",w-70,y,70,58,[this,client,listing,entry]{auto question=L"Удалить на сервере: "+wide(entry.name)+(entry.directory?L"? Только пустая папка.":L"? Отмена невозможна.");if(MessageBoxW(hwnd,question.c_str(),L"SMB3",MB_YESNO|MB_ICONWARNING)==IDYES)change_smb(client,listing.path,"Удаление",[path=listing.path,entry](const SmbClient& c,std::stop_token stop){c.remove(path,entry,stop);return "Удаление подтверждено";});});}y+=66;
        }
        if(listing.entries.empty()){label("Нет доступных файлов или папок.",0,y,w,42,14);y+=48;}
        if(smb_page>0)button("Назад",0,y,half,36,[&]{--smb_page;build();});if(smb_page+1<pages)button("Далее",half+10,y,half,36,[&]{++smb_page;build();});return y+52;
    }
    float ftp_view(float w){
        std::shared_ptr<FtpClient> client;FtpListing listing;std::string note;{std::lock_guard lock(ftp_mutex);client=ftp_client;listing=ftp_listing;note=ftp_note;}
        float y=8;auto half=(w-10)/2;label("FTP / FTPS",0,y,w,38,23,true);y+=44;
        if(!client){
            label("Пассивный встроенный клиент. FTPS проверяет сертификат и шифрует управление и файлы; FTP — только локальная сеть.",0,y,w,58,14,false,false,palette.muted);y+=65;
            auto third=(w-12)/3;button("FTP",0,y,third,38,[&]{ftp_security=FtpSecurity::plain;build();},ftp_security==FtpSecurity::plain);
            button("FTPS явный",third+6,y,third,38,[&]{ftp_security=FtpSecurity::explicit_tls;build();},ftp_security==FtpSecurity::explicit_tls);
            button("FTPS 990",2*(third+6),y,third,38,[&]{ftp_security=FtpSecurity::implicit_tls;build();},ftp_security==FtpSecurity::implicit_tls);y+=46;
            edit(target_id,"Адрес FTP-сервера",0,y,w-110,38);edit(code_id,ftp_security==FtpSecurity::implicit_tls?"990":"21",w-102,y,102,38);y+=46;
            edit(marker_id,"Логин (пусто — anonymous)",0,y,w,38);y+=46;
            auto pwd=widget(L"EDIT","",4520,0,y,w,38,WS_TABSTOP|WS_BORDER|ES_PASSWORD|ES_AUTOHSCROLL);SendMessageW(pwd,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(pwd,EM_SETLIMITTEXT,4096,0);SendMessageW(pwd,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Пароль (не сохраняется)"));y+=46;
            edit(extra_id,"Корень от папки входа, / по умолчанию",0,y,w,38);y+=46;
            if(ftp_busy)button("Отменить",0,y,w,40,report_cancel_action(),true);else button("Подключиться",0,y,w,40,[&]{connect_ftp();},true);y+=48;
            if(!note.empty()){label(note,0,y,w,54,14,false,false,palette.muted);y+=60;}return y+10;
        }
        panel(0,y,w,66);label(client->origin(),12,y+7,w-24,25,15,true,true);label(listing.directory+" · "+(listing.mlsd?"MLSD":"LIST (только просмотр)"),12,y+34,w-24,24,13,false,true,palette.muted);y+=74;
        if(ftp_busy){button("Отменить операцию",0,y,w,38,report_cancel_action(),true);y+=46;}
        else{
            button("Вверх",0,y,half,36,[this,client,listing]{list_ftp(client,ssh_parent(client->root(),listing.directory));});button("Обновить",half+10,y,half,36,[this,client,listing]{list_ftp(client,listing.directory);},true);y+=44;
            button("Отключиться",0,y,w,36,[&]{{std::lock_guard lock(ftp_mutex);ftp_client.reset();ftp_listing={};ftp_note="Отключено";}build();});y+=44;
            if(listing.mlsd){
                edit(extra_id,"Имя новой папки / новое имя",0,y,w-120,36);button("Новая папка",w-112,y,112,36,[this,client,listing]{auto name=trim(value(extra_id));if(!name.empty())change_ftp(client,listing.directory,"Создание папки",[dir=listing.directory,name](const FtpClient& c,std::stop_token stop){c.mkdir(dir,name,stop);return "Папка создана";});});y+=44;
                button("Загрузить новый файл",0,y,w,38,[this,client,listing]{auto file=file_dialog(false,L"Все файлы\0*.*\0\0",nullptr);if(file.empty())return;
                    if(MessageBoxW(hwnd,L"Загрузить файл на ваш сервер? FTP проверяет отсутствие цели, но не гарантирует атомарную защиту от параллельного переименования. Не используйте одновременно изменяемый каталог.",L"FTP/FTPS",MB_YESNO|MB_ICONWARNING)==IDYES)change_ftp(client,listing.directory,"Загрузка",[dir=listing.directory,file](const FtpClient& c,std::stop_token stop){return "Загружено "+std::to_string(c.upload(dir,file,stop))+" байт";});
                },true);y+=46;
            }
        }
        if(!note.empty()){label(note,0,y,w,47,14,false,false,palette.muted);y+=54;}
        if(!listing.mlsd){label("Сервер не предоставил однозначные факты MLSD. LIST показываем без изменения и скачивания файлов.",0,y,w,54,13,false,false,palette.muted);y+=60;}
        auto pages=std::max<std::size_t>(1,(listing.entries.size()+11)/12);ftp_page=std::min(ftp_page,pages-1);label("Объектов: "+std::to_string(listing.entries.size())+" · "+std::to_string(ftp_page+1)+"/"+std::to_string(pages),0,y,w,28,15,true);y+=34;
        for(std::size_t i=ftp_page*12;i<std::min(listing.entries.size(),(ftp_page+1)*12);++i){auto entry=listing.entries[i];auto detail=entry.directory?"Папка":entry.bytes?std::to_string(*entry.bytes/1024)+" КБ":"Размер неизвестен";
            tile(entry.name,detail,0,y,listing.mlsd?w-164:w,58,[this,client,entry,mlsd=listing.mlsd]{if(ftp_busy)return;if(entry.directory){list_ftp(client,entry.path);return;}if(!mlsd)return;auto dest=file_dialog(true,L"Все файлы\0*.*\0\0",nullptr);if(!dest.empty())launch_ftp("Скачивание",[client,entry,dest](std::stop_token stop){return "Сохранено "+std::to_string(client->download(entry,dest,stop))+" байт";});});
            if(listing.mlsd&&!ftp_busy){button("Имя",w-156,y,70,58,[this,client,listing,entry]{auto name=trim(value(extra_id));if(name.empty())return;if(MessageBoxW(hwnd,L"Переименовать объект? FTP не гарантирует защиту от параллельных изменений, существующее имя проверяется перед командой.",L"FTP",MB_YESNO|MB_ICONWARNING)==IDYES)change_ftp(client,listing.directory,"Переименование",[entry,name](const FtpClient& c,std::stop_token stop){c.rename(entry,name,stop);return "Переименование подтверждено";});});
                button("Удалить",w-80,y,80,58,[this,client,listing,entry]{auto question=L"Удалить на сервере: "+wide(entry.name)+(entry.directory?L"? Только пустая папка.":L"? Отмена невозможна.");if(MessageBoxW(hwnd,question.c_str(),L"FTP/FTPS",MB_YESNO|MB_ICONWARNING)==IDYES)change_ftp(client,listing.directory,"Удаление",[entry](const FtpClient& c,std::stop_token stop){c.remove(entry,stop);return "Удаление подтверждено";});});}
            y+=66;
        }
        if(listing.entries.empty()){label("Каталог пуст или не получены однозначные сведения.",0,y,w,42,14);y+=48;}
        if(ftp_page>0)button("Назад",0,y,half,36,[&]{--ftp_page;build();});if(ftp_page+1<pages)button("Далее",half+10,y,half,36,[&]{++ftp_page;build();});return y+52;
    }
    float tool_view(float w,const std::string& id) {
        if(id=="satellite")return dish_view(w);
        if(id=="radio")return radio_view(w);
        if(id=="survey")return radio_survey_view(w);
        if(id=="channels")return channels_view(w);
        if(id=="speed")return speed_view(w);
        if(id=="devices")return devices_view(w);
        if(id=="connections")return connections_view(w);
        if(id=="scanner")return port_scanner_view(w);
        if(id=="external")return exposure_view(w);
        if(id=="routers")return router_view(w);
        if(id=="ipsearch")return ip_lookup_view(w);
        if(id=="myip")return my_ip_view(w);
        if(id=="blocking")return blocking_view(w);
        if(id=="keys")return routing_cards_view(w);
        if(id=="dpi")return dpi_view(w);
        if(id=="smartdns")return smart_dns_view(w);
        if(id=="anon")return anonymity_view(w);
        auto it=std::find_if(tools().begin(),tools().end(),[&](const auto& t){return t.id==id;});
        if(it==tools().end())throw std::runtime_error("Unknown tool");
        label(it->title,0,8,w,36,24,true);label(it->reason,0,56,w,58,15,false,false,palette.muted);
        
        if(id=="batch"){button("Открыть локальный пакет",0,128,320,44,[&]{push("batch");},true);return 216;}
        if(id=="audit") {button("Доступность сайта",0,128,w,44,[&]{push("probe");},true);button("SEO и обход",0,186,w,44,[&]{push("seo");},true);button("Метрики Google и Яндекс",0,244,w,44,[&]{push("search-metrics");},true);button("Наблюдение за сайтами",0,302,w,44,[&]{push("site-monitor");},true);return 368;}
        if(id=="wifi")return wifi_view(w);
        if(id=="subnets") {
            edit(target_id,"192.0.2.5/24 или 2001:db8::1/64",0,130,w,44);
            label("VLSM (IPv4, необязательно): имя=20;другое=8",0,190,w,32);
            edit(extra_id,"Офис=20;Лаборатория=8",0,230,w,44);
            button("Рассчитать",0,294,220,44,[&]{calculate_subnet();},true);return 370;
        }
        panel(0,132,w,136);label("Недоступно в этой сборке",20,150,w-40,32,20,true,true);
        label("Функция не запускает внешние программы и не меняет сеть. Причина: "+it->reason,20,192,w-40,64,15,false,true);
        return 290;
    }
    std::string tor_status() const{
        switch(tor_phase){
        case TorPhase::off:return "Выключен";
        case TorPhase::starting:return "Проверка локального ядра…";
        case TorPhase::bootstrapping:return "Подключение к сети Tor · "+std::to_string(tor_progress)+"%";
        case TorPhase::ready:return "Tor подключён · SOCKS5 127.0.0.1:"+std::to_string(tor_core.port());
        case TorPhase::offline_test:return "Сеть отключена, локальный контроль подтверждён";
        case TorPhase::error:return "Ошибка: "+tor_core.error();
        }return {};
    }
    void refresh_tor(){
        auto phase=tor_core.poll();int progress=tor_core.bootstrap_percent();
        if(phase!=tor_phase||progress!=tor_progress){tor_phase=phase;tor_progress=progress;tray();if(root==1&&state().page=="tool:anon"&&IsWindowVisible(hwnd))build();}
        if(phase==TorPhase::off||phase==TorPhase::error)KillTimer(hwnd,tor_timer);
    }
    std::string i2p_status() const{
        switch(i2p_phase){
        case GatewayPhase::off:return "Выключен";
        case GatewayPhase::starting:return "Запуск I2P и начальная загрузка сети…";
        case GatewayPhase::listening:return "Локальный SOCKS5 · 127.0.0.1:"+std::to_string(i2p_core.port())+" · доступ к сайтам не проверен";
        case GatewayPhase::error:return "Ошибка: "+i2p_core.error();
        }return {};
    }
    void refresh_i2p(){
        auto phase=i2p_core.poll();
        if(phase!=i2p_phase){i2p_phase=phase;tray();if(root==1&&state().page=="tool:anon"&&IsWindowVisible(hwnd))build();}
        if(phase==GatewayPhase::off||phase==GatewayPhase::error)KillTimer(hwnd,i2p_timer);
    }
    std::string browser_mode_label()const{return browser_mode==BrowserMode::tor?"Tor":browser_mode==BrowserMode::i2p?"I2P":"Обычный";}
    void open_browser(BrowserMode mode,const std::string& address={}){
        if(mode==BrowserMode::tor&&(tor_core.poll()!=TorPhase::ready||!tor_core.port())){MessageBoxW(hwnd,L"Сначала подключите Tor и дождитесь готовности сети.",L"Контур",MB_OK|MB_ICONINFORMATION);return;}
        if(mode==BrowserMode::i2p&&(i2p_core.poll()!=GatewayPhase::listening||!i2p_core.port())){MessageBoxW(hwnd,L"Сначала запустите локальный шлюз I2P.",L"Контур",MB_OK|MB_ICONINFORMATION);return;}
        if(browser&&browser->browser_data_receipt().pending()){MessageBoxW(hwnd,L"Дождитесь результата очистки WebView2.",L"Данные браузера",MB_OK);return;}
        if(browser)browser->close();browser_last_sequence=0;browser_address_dirty=false;browser_syncing_address=false;browser_ledger_feedback.clear();browser_bookmark_feedback.clear();browser_mode=mode;browser_start_pending=true;browser_pending_address=address;state().inputs["browser"].clear();if(!address.empty())state().inputs["browser"][target_id]=address;if(state().page=="browser"){state().scroll=0;build();}else push("browser");
    }
    bool browser_history_enabled(){
        if(!store)return false;try{return read_browser_ledger(*store).history_enabled;}catch(...){return false;}
    }
    bool current_browser_site(const BrowserSnapshot& s){return s.mode==BrowserMode::web&&s.phase==BrowserPhase::ready&&s.completed_navigation&&s.http_code>=200&&s.http_code<400&&browser_ledger_origin(s.mode,s.address).has_value();}
    void browser_toggle_history(){
        if(!store||store->readonly())throw std::runtime_error("Хранилище истории недоступно");
        const bool enable=!read_browser_ledger(*store).history_enabled;
        if(enable&&MessageBoxW(hwnd,L"Сохранять историю обычного веб-режима в зашифрованном хранилище Контура? Только адрес сайта (без пути, параметров, фрагмента или заголовка). Tor/I2P никогда не записываются. Отдельный профиль WebView2 сохраняет прежнее поведение.",L"История сайтов",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        if(browser){const auto snapshot=browser->snapshot();if(snapshot.mode==BrowserMode::web)browser_last_sequence=snapshot.completed_navigation;}
        set_browser_history_enabled(*store,enable);build();
    }
    void browser_save_current(){
        if(!store||store->readonly()||!browser||browser_mode!=BrowserMode::web||!save_browser_favorite(*store,browser->snapshot()))throw std::runtime_error("Откройте успешно загруженный обычный сайт");
        browser_ledger_feedback="Адрес сайта сохранён в избранном";if(auto ctl=GetDlgItem(viewport,25254)){SetWindowTextW(ctl,wide(browser_ledger_feedback).c_str());InvalidateRect(ctl,nullptr,FALSE);}
    }
    void show_browser_ledger(bool favorites){
        if(!store)throw std::runtime_error("Хранилище сайтов недоступно");
        if(state().page=="browser"&&browser_mode!=BrowserMode::web)return;
        const auto ledger=read_browser_ledger(*store);const auto& rows=favorites?ledger.favorites:ledger.history;
        HMENU menu=CreatePopupMenu();if(!menu)return;
        if(rows.empty())AppendMenuW(menu,MF_STRING|MF_GRAYED,0,favorites?L"Нет избранных сайтов":L"История сайтов пуста");
        for(std::size_t n=0;n<rows.size();++n){auto label=wide(rows[n].origin+" · "+rows[n].seen);AppendMenuW(menu,MF_STRING,static_cast<UINT_PTR>(n+1),label.c_str());}
        if(!store->readonly()&&!rows.empty()){AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
            if(favorites){auto remove=CreatePopupMenu();if(remove){for(std::size_t n=0;n<rows.size();++n)AppendMenuW(remove,MF_STRING,1000+static_cast<UINT_PTR>(n),wide(rows[n].origin).c_str());AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(remove),L"Удалить из избранного");}}
            else AppendMenuW(menu,MF_STRING,2000,L"Очистить историю Контура…");}
        POINT point{};GetCursorPos(&point);auto cmd=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,point.x,point.y,0,hwnd,nullptr);DestroyMenu(menu);
        if(cmd>=1&&static_cast<std::size_t>(cmd)<=rows.size()){const auto origin=rows[cmd-1].origin;if(browser&&state().page=="browser"&&browser_mode==BrowserMode::web){browser_address_dirty=false;browser->navigate(origin);refresh_browser();}else open_browser(BrowserMode::web,origin);return;}
        if(favorites&&cmd>=1000&&static_cast<std::size_t>(cmd-1000)<rows.size()){remove_browser_favorite(*store,rows[cmd-1000].origin);return;}
        if(!favorites&&cmd==2000&&MessageBoxW(hwnd,L"Удалить все сохранённые адреса из истории Контура? Избранное и данные профиля WebView2 не затрагиваются.",L"История сайтов",MB_YESNO|MB_ICONQUESTION)==IDYES)clear_browser_history(*store);
    }

    std::optional<std::pair<BrowserPageSource,BrowserPageBookmarkCandidate>> current_browser_page_bookmark(){
        if(!browser||browser_mode!=BrowserMode::web||root!=1||state().page!="browser")return {};
        const auto actual=browser->confirmed_page_source();if(!actual)return {};
        const auto candidate=browser_page_bookmark_candidate(actual->mode,actual->source);if(!candidate)return {};
        return std::pair{*actual,*candidate};
    }
    void browser_save_page_bookmark(){
        if(!store||store->readonly())throw std::runtime_error("Хранилище закладок недоступно");
        auto current=current_browser_page_bookmark();if(!current)throw std::runtime_error("Нет подтверждённого адреса обычной веб-страницы");
        const auto& [receipt,candidate]=*current;
        std::string preview="Сохранить именно этот адрес страницы в защищённом локальном хранилище?\n\n"+candidate.url+"\n\n";
        if(candidate.removed_query_fragment)preview+="Параметры запроса и фрагмент исключены. Страница может открыться иначе.\n";
        if(receipt.same_document)preview+="Это текущий адрес внутри уже загруженного документа, не новая проверка HTTP.\n";
        preview+="Путь может содержать приватную информацию или ключи. Не сохраняйте такой адрес, если он чувствительный. История и избранное сайтов не меняются.";
        if(MessageBoxW(hwnd,wide(preview).c_str(),L"Закладка страницы",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        auto again=current_browser_page_bookmark();
        if(!again||again->first!=receipt||again->second.url!=candidate.url||!store||store->readonly())throw std::runtime_error("Адрес страницы изменился. Сохранение не выполнено");
        if(!save_browser_page_bookmark(*store,receipt,candidate.url))throw std::runtime_error("Не удалось сохранить подтверждённую закладку");
        browser_bookmark_feedback="Последняя закладка страницы сохранена";if(auto ctl=GetDlgItem(viewport,25572)){SetWindowTextW(ctl,wide(browser_bookmark_feedback).c_str());InvalidateRect(ctl,nullptr,FALSE);}
    }
    void open_browser_bookmarks(){
        if(!store)throw std::runtime_error("Хранилище закладок недоступно");
        if(state().page=="browser"&&browser_mode!=BrowserMode::web)return;
        push("browser-bookmarks");
    }
    float browser_bookmarks_view(float w){
        label("Закладки страниц",0,8,w,38,22,true);
        label("Только вручную сохранённые обычные HTTP(S) страницы. Путь остаётся точным, параметры и фрагменты не сохраняются. Открытие выполняется только по вашей команде в обычном веб-режиме.",0,50,w,76,13,false,false,palette.muted);float y=133;
        try{
            if(!store)throw std::runtime_error("Хранилище закладок недоступно");const auto pages=read_browser_page_bookmarks(*store);
            auto summary=label("Сохранено: "+std::to_string(pages.size()),0,y,w,34,15,true);SetWindowLongPtrW(summary,GWLP_ID,25573);y+=42;
            if(pages.empty()){label("Закладок страниц пока нет",0,y,w,40,14);return y+48;}
            for(std::size_t i=0;i<pages.size();++i){
                const auto page=pages[i];panel(0,y,w,102);fit_text(label(page.url,10,y+6,w-20,30,15,true,true),page.url);label(page.saved,10,y+40,w-20,24,12,false,true,palette.muted);
                auto open=dense_button("Открыть закладку "+page.url,"Открыть страницу",10,y+68,(w-28)/2,29,[this,page]{back();open_browser(BrowserMode::web,page.url);},true,i==0?25574:0);
                auto remove=dense_button("Удалить закладку "+page.url,"Удалить",18+(w-28)/2,y+68,(w-28)/2,29,[this,page]{if(!store||store->readonly())return;const auto preview="Удалить только эту закладку страницы?\n\n"+page.url+"\n\nИстория, избранное и данные WebView2 не меняются.";if(MessageBoxW(hwnd,wide(preview).c_str(),L"Удаление закладки",MB_YESNO|MB_ICONQUESTION)==IDYES){if(!remove_browser_page_bookmark(*store,page.url))throw std::runtime_error("Закладка уже недоступна");build();}},false,i==0?25575:0);EnableWindow(remove,!store->readonly());y+=111;
            }
        }catch(const std::exception& e){label(e.what(),0,y,w,55,14,false,false,palette.muted);y+=63;}
        return y+12;
    }
    static std::string browser_data_status_text(const BrowserDataReceipt& receipt){
        if(receipt.phase==BrowserDataPhase::idle)return "Очистка данных только по вашей команде";
        const auto kind=receipt.kind==BrowserDataKind::disk_cache?"Дисковый кэш":receipt.kind==BrowserDataKind::site_data?"Cookies и данные сайтов":"История WebView2";
        const auto phase=receipt.phase==BrowserDataPhase::preparing?"подготовка":receipt.phase==BrowserDataPhase::clearing?"очистка":receipt.phase==BrowserDataPhase::succeeded?"подтверждено":receipt.phase==BrowserDataPhase::refused?"отклонено":receipt.phase==BrowserDataPhase::uncertain?"не подтверждено":"ошибка";
        return std::string(kind)+" · "+phase+(receipt.detail.empty()?"":" · "+receipt.detail);
    }
    void browser_clear_data(BrowserDataKind kind){
        if(!store||store->readonly()||!browser||browser_mode!=BrowserMode::web||root!=1||state().page!="browser"||browser->browser_data_receipt().pending())return;
        const auto session=browser->ordinary_data_session();if(!session)return;
        const int selected=kind==BrowserDataKind::disk_cache?1:kind==BrowserDataKind::site_data?2:3;
        std::wstring question=selected==1?L"Очистить дисковый кэш встроенного браузера?":selected==2?L"Удалить cookies и данные сайтов встроенного браузера? Вы можете выйти из аккаунтов.":L"Очистить историю профиля WebView2? Переходы Назад/Вперёд будут недоступны до нового сеанса.";
        question+=L"\n\nТолько обычный встроенный браузер Контура. Активная страница будет закрыта. Edge, Chrome, Tor/I2P, история Контура и закладки не затрагиваются.";
        if(MessageBoxW(hwnd,question.c_str(),L"Данные встроенного браузера",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES)return;
        if(!store||store->readonly()||!browser||browser_mode!=BrowserMode::web||root!=1||state().page!="browser"||browser->ordinary_data_session()!=session)return;
        browser_pending_address.clear();if(browser->clear_browser_data(kind)&&!browser_address_dirty){browser_syncing_address=true;if(auto field=GetDlgItem(viewport,target_id))SetWindowTextW(field,L"");browser_syncing_address=false;}refresh_browser();
    }
    float browser_ledger_controls(float x,float y,float w,bool current){
        const bool enabled=browser_history_enabled();const float column=dashboard::cell(w,2,6);auto toggle=dense_button(enabled?"История обычного веба: вкл.":"История обычного веба: выкл.",enabled?"История: вкл.":"История: выкл.",x,y,column,31,[&]{browser_toggle_history();},enabled,25250);
        EnableWindow(toggle,store&&!store->readonly());auto history_btn=dense_button("Открыть историю сайтов","История",x+column+6,y,column,31,[&]{show_browser_ledger(false);},false,25251);EnableWindow(history_btn,bool(store));y+=37;
        auto favorites=dense_button("Открыть избранное","Избранное",x,y,current?column:w,31,[&]{show_browser_ledger(true);},false,25252);EnableWindow(favorites,bool(store));
        if(current){auto save=dense_button("Добавить текущий сайт в избранное","☆ Сохранить",x+column+6,y,column,31,[&]{browser_save_current();},false,25253);EnableWindow(save,store&&!store->readonly()&&browser&&current_browser_site(browser->snapshot()));}y+=37;
        auto bookmarks=dense_button("Закладки отдельных страниц","Закладки страниц",x,y,current?column:w,31,[&]{open_browser_bookmarks();},false,25570);EnableWindow(bookmarks,bool(store));
        if(current){auto bookmark=dense_button("Сохранить текущую веб-страницу","☆ Страница",x+column+6,y,column,31,[&]{browser_save_page_bookmark();},false,25571);EnableWindow(bookmark,store&&!store->readonly()&&current_browser_page_bookmark().has_value());}y+=37;
        if(current){auto saved=label(browser_bookmark_feedback.empty()?"Страницы сохраняются только вручную":browser_bookmark_feedback,x,y,w,30,12,false,true,palette.muted);SetWindowLongPtrW(saved,GWLP_ID,25572);y+=34;}
        if(current){
            const bool available=store&&!store->readonly()&&browser&&browser->ordinary_data_session()&&browser->browser_data_receipt().phase!=BrowserDataPhase::uncertain;
            label("Данные профиля WebView2",x,y,w,23,12,true,true,palette.muted);y+=26;
            auto cache=dense_button("Очистить дисковый кэш WebView2","Кэш",x,y,column,31,[&]{browser_clear_data(BrowserDataKind::disk_cache);},false,25576);EnableWindow(cache,available);
            auto history=dense_button("Очистить историю профиля WebView2","История WebView2",x+column+6,y,column,31,[&]{browser_clear_data(BrowserDataKind::history);},false,25578);EnableWindow(history,available);y+=37;
            auto sites=dense_button("Очистить cookies и данные сайтов WebView2","Cookies и данные сайтов",x,y,w,31,[&]{browser_clear_data(BrowserDataKind::site_data);},false,25577);EnableWindow(sites,available);y+=37;
            auto receipt=label(browser?browser_data_status_text(browser->browser_data_receipt()):"Очистка данных только по вашей команде",x,y,w,48,12,false,false,palette.muted);SetWindowLongPtrW(receipt,GWLP_ID,25583);y+=52;
        }
        const std::string notice=browser_ledger_feedback.empty()?"Только сайты без пути и параметров. Tor/I2P не записываются. Профиль WebView2 отдельно.":browser_ledger_feedback;
        auto status=label(notice,x,y,w,57,12,false,true,palette.muted);SetWindowLongPtrW(status,GWLP_ID,25254);return y+63;
    }
    void refresh_browser(){
        if(!browser)return;auto snapshot=browser->snapshot();
        if(!browser_visible)return;
        const auto clear_receipt=browser->browser_data_receipt();const bool clear_pending=clear_receipt.pending();
        if(auto c=GetDlgItem(viewport,25583)){auto text=wide(browser_data_status_text(clear_receipt));SetWindowTextW(c,text.c_str());InvalidateRect(c,nullptr,FALSE);}
        if(auto c=GetDlgItem(viewport,25579))EnableWindow(c,!clear_pending&&snapshot.can_back);
        if(auto c=GetDlgItem(viewport,25580))EnableWindow(c,!clear_pending&&snapshot.can_forward);
        if(auto c=GetDlgItem(viewport,25581))EnableWindow(c,!clear_pending&&(snapshot.phase==BrowserPhase::ready||snapshot.phase==BrowserPhase::loading||snapshot.phase==BrowserPhase::error));
        if(auto c=GetDlgItem(viewport,25582))EnableWindow(c,!clear_pending&&snapshot.phase!=BrowserPhase::unavailable&&snapshot.phase!=BrowserPhase::off);
        if(snapshot.mode==BrowserMode::web&&snapshot.completed_navigation&&snapshot.completed_navigation!=browser_last_sequence){browser_last_sequence=snapshot.completed_navigation;try{if(store&&!store->readonly())record_browser_visit(*store,snapshot);}catch(...){browser_ledger_feedback="Не удалось записать историю Контура";if(auto ctl=GetDlgItem(viewport,25254))SetWindowTextW(ctl,wide(browser_ledger_feedback).c_str());}}
        for(int id:{25576,25577,25578})if(auto clear=GetDlgItem(viewport,id))EnableWindow(clear,store&&!store->readonly()&&browser->ordinary_data_session()&&browser->browser_data_receipt().phase!=BrowserDataPhase::uncertain);
        if(auto save=GetDlgItem(viewport,25253))EnableWindow(save,store&&!store->readonly()&&current_browser_site(snapshot));if(auto page=GetDlgItem(viewport,25571))EnableWindow(page,store&&!store->readonly()&&current_browser_page_bookmark().has_value());
        if(snapshot.phase==BrowserPhase::ready&&!browser_pending_address.empty()){auto next=std::move(browser_pending_address);browser_pending_address.clear();browser->navigate(next);}
        if(auto status=GetDlgItem(viewport,278)){auto detail=snapshot.detail;if(!snapshot.title.empty())detail=snapshot.title+" · "+detail;SetWindowTextW(status,wide(detail).c_str());InvalidateRect(status,nullptr,FALSE);}
        if(!clear_pending&&!browser_address_dirty&&!snapshot.address.empty()&&(snapshot.phase==BrowserPhase::ready||snapshot.phase==BrowserPhase::error)&&snapshot.address!="about:blank"){
            auto field=GetDlgItem(viewport,target_id);if(field&&GetFocus()!=field){auto next=wide(snapshot.address);int n=GetWindowTextLengthW(field);std::wstring current(static_cast<std::size_t>(n)+1,0);GetWindowTextW(field,current.data(),n+1);current.resize(n);if(current!=next){browser_syncing_address=true;SetWindowTextW(field,next.c_str());browser_syncing_address=false;}}
        }
    }
    void browser_go_address(){if(!browser||browser->browser_data_receipt().pending())return;auto address=value(target_id);if(address.empty())return;browser->navigate(address);if(browser->snapshot().phase!=BrowserPhase::error)browser_address_dirty=false;refresh_browser();}
    float browser_view(float w){
        browser_visible=true;
        if(!browser_surface){browser_surface=CreateWindowExW(0,L"STATIC",L"Встроенный браузер",WS_CHILD,0,0,1,1,viewport,reinterpret_cast<HMENU>(279),instance,nullptr);if(!browser_surface)throw std::runtime_error("Browser surface unavailable");browser=std::make_unique<NativeBrowser>(hwnd,browser_message,browser_surface);}
        if(w>=730){
            const float left=w*.69f-4,dx=left+8,dw=w-dx;float y=6;
            const float tabs=dashboard::cell(w,4,6);
            dense_button("Веб","Веб",0,y,tabs,31,[&]{open_browser(BrowserMode::web);},browser_mode==BrowserMode::web);
            dense_button("Tor","Tor",tabs+6,y,tabs,31,[&]{open_browser(BrowserMode::tor);},browser_mode==BrowserMode::tor);
            dense_button("I2P","I2P",2*(tabs+6),y,tabs,31,[&]{open_browser(BrowserMode::i2p);},browser_mode==BrowserMode::i2p);
            dense_button("Сети","Режим подключения",3*(tabs+6),y,tabs,31,[&]{browser->close();back();});y+=40;
            const float nav=30;
            dense_button("←","←",0,y,nav,34,[&]{if(browser&&!browser->browser_data_receipt().pending()&&browser->snapshot().can_back){browser_address_dirty=false;browser->back();}},false,25579);
            dense_button("→","→",nav+5,y,nav,34,[&]{if(browser&&!browser->browser_data_receipt().pending()&&browser->snapshot().can_forward){browser_address_dirty=false;browser->forward();}},false,25580);
            dense_button("Обновить","↻",2*(nav+5),y,nav,34,[&]{if(browser&&!browser->browser_data_receipt().pending()){browser_address_dirty=false;browser->reload();}},false,25581);
            const float inputx=3*(nav+5);
            edit(target_id,browser_mode==BrowserMode::i2p?"http://имя.i2p":browser_mode==BrowserMode::tor?"http://адрес.onion":"https://example.com",inputx,y,w-inputx-89,34);
            dense_button("Перейти","Перейти",w-82,y,82,34,[&]{browser_go_address();},true,25582);y+=43;
            auto status=label("Браузер запускается…",0,y,left,36,13,false,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,278);y+=42;
            browser_y=y;browser_width=left;browser_height=std::clamp(w*.58f,browser_mode==BrowserMode::web?590.f:350.f,600.f);
            panel(dx,y,dw,browser_height);section_heading("Режим подключения",dx+10,y+8,dw-20);
            label(browser_mode_label(),dx+10,y+40,dw-20,34,17,true,true,palette.accent);
            label(browser_mode==BrowserMode::web?"Системный WebView2":browser_mode==BrowserMode::tor?tor_status():i2p_status(),dx+10,y+78,dw-20,75,13,false,true,palette.muted);
            dense_button("Настроить подключение","Настроить подключение",dx+10,y+166,dw-20,33,[&]{browser->close();back();});
            if(browser_mode==BrowserMode::web)browser_ledger_controls(dx+10,y+211,dw-20,true);
            else label("Не гарантирует анонимность. Приватные режимы используют только HTTP(S); история Контура не записывается.",dx+10,y+211,dw-20,90,12,false,true,palette.muted);
            if(browser_start_pending){browser_start_pending=false;unsigned short port=browser_mode==BrowserMode::tor?tor_core.port():browser_mode==BrowserMode::i2p?i2p_core.port():0;browser->start(directory,browser_mode,port);SetTimer(hwnd,browser_timer,500,nullptr);}
            return y+browser_height+12;
        }
        label("Браузер · "+browser_mode_label(),0,8,w,32,21,true);
        float buttons=(w-24)/4;button("←",0,48,buttons,32,[&]{if(browser&&!browser->browser_data_receipt().pending()&&browser->snapshot().can_back){browser_address_dirty=false;browser->back();}},false,nullptr,25579);button("→",buttons+8,48,buttons,32,[&]{if(browser&&!browser->browser_data_receipt().pending()&&browser->snapshot().can_forward){browser_address_dirty=false;browser->forward();}},false,nullptr,25580);button("Обновить",2*(buttons+8),48,buttons,32,[&]{if(browser&&!browser->browser_data_receipt().pending()){browser_address_dirty=false;browser->reload();}},false,nullptr,25581);button("Сети",3*(buttons+8),48,buttons,32,[&]{browser->close();back();});
        float inputw=std::max(100.f,w-92);edit(target_id,browser_mode==BrowserMode::i2p?"http://имя.i2p":browser_mode==BrowserMode::tor?"http://адрес.onion":"https://example.com",0,89,inputw,37);
        button("Перейти",inputw+8,89,84,37,[&]{browser_go_address();},true,nullptr,25582);
        auto status=label("Браузер запускается…",0,135,w,44,13,false,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,278);
        browser_y=184;browser_width=w;browser_height=std::clamp(w*0.96f,290.f,480.f);
        if(browser_start_pending){browser_start_pending=false;
            unsigned short port=browser_mode==BrowserMode::tor?tor_core.port():browser_mode==BrowserMode::i2p?i2p_core.port():0;
            browser->start(directory,browser_mode,port);SetTimer(hwnd,browser_timer,500,nullptr);}
        float y=browser_y+browser_height+10;
        label(browser_mode==BrowserMode::web?"Используется системный WebView2, без установки отдельного браузера.":"HTTP(S) через проверенный локальный SOCKS; JavaScript и внешние схемы отключены. Это не Tor Browser и не гарантия анонимности.",0,y,w,70,13,false,false,palette.muted);
        return browser_mode==BrowserMode::web?browser_ledger_controls(0,y+78,w,true):y+78;
    }
    float browser_home_dashboard(float w){
        const float tab=dashboard::cell(w,3,6);float y=6;
        tab_visual(dense_button("Обычный веб","Веб",0,y,tab,31,[&]{open_browser(BrowserMode::web);},true),"Веб",3,tab,15.f);
        tab_visual(dense_button("Браузер Tor","Tor",tab+6,y,tab,31,[&]{open_browser(BrowserMode::tor);}),"Tor",4,tab,15.f);
        tab_visual(dense_button("Браузер I2P","I2P",2*(tab+6),y,tab,31,[&]{open_browser(BrowserMode::i2p);}),"I2P",2,tab,15.f);y+=40;
        edit(target_id,"https://example.org",0,y,w-103,35);
        dense_button("Перейти","Перейти",w-95,y,95,35,[&]{auto address=value(target_id);open_browser(BrowserMode::web,address);},true);y+=44;
        const float bw=w*.69f-4,dx=bw+8,dw=w-dx,ph=reference_body(w)?560.f:465.f;
        panel(0,y,bw,ph);label("Новая вкладка",12,y+9,bw-24,24,13,true,true,palette.muted);line(1,y+38,bw-2,1,palette.border);
        SetWindowLongPtrW(label("Встроенный веб-браузер",22,y+112,bw-44,44,23,true,true),GWLP_ID,5393);label("Откройте адрес в строке выше или выберите режим подключения.",22,y+160,bw-44,70,15,false,true,palette.muted);
        dense_button("Обычный веб","Открыть браузер",22,y+240,bw-44,35,[&]{open_browser(BrowserMode::web);},true);
        browser_ledger_controls(22,y+282,bw-44,false);
        panel(dx,y,dw,ph);section_heading("Режим подключения",dx+12,y+9,dw-24,5394);
        dense_button("Обычный веб","●  Системный WebView2",dx+10,y+40,dw-20,34,[&]{open_browser(BrowserMode::web);},true);
        label("Tor",dx+12,y+83,dw-24,23,15,true,true);auto status=label(tor_status(),dx+12,y+109,dw-24,60,12,false,true,tor_phase==TorPhase::ready?palette.accent:palette.muted);SetWindowLongPtrW(status,GWLP_ID,275);
        const bool active=tor_phase==TorPhase::starting||tor_phase==TorPhase::bootstrapping||tor_phase==TorPhase::ready;
        if(active)dense_button("Остановить Tor","■ Остановить Tor",dx+10,y+166,dw-20,32,[&]{if(route_busy()&&route_need_tor){MessageBoxW(hwnd,L"Сначала отключите маршрутизацию, которая использует Tor.",L"Контур",MB_OK);return;}tor_core.stop();tor_phase=TorPhase::off;tor_progress=0;KillTimer(hwnd,tor_timer);tray();build();});
        else dense_button("Подключить Tor","▶ Подключить Tor",dx+10,y+166,dw-20,32,[&]{tor_core.start(bundled_tor(),directory/L"Tor",true);tor_phase=tor_core.poll();tor_progress=tor_core.bootstrap_percent();if(tor_phase==TorPhase::starting||tor_phase==TorPhase::bootstrapping||tor_phase==TorPhase::ready)SetTimer(hwnd,tor_timer,800,nullptr);tray();build();},true);
        label("I2P",dx+12,y+213,dw-24,23,15,true,true);const bool packaged=std::filesystem::is_regular_file(bundled_i2p());auto i2status=label(packaged?i2p_status():"Модуль отсутствует",dx+12,y+239,dw-24,60,12,false,true,i2p_phase==GatewayPhase::listening?palette.accent:palette.muted);SetWindowLongPtrW(i2status,GWLP_ID,276);
        if(packaged){if(i2p_phase==GatewayPhase::starting||i2p_phase==GatewayPhase::listening)dense_button("Остановить I2P","■ Остановить I2P",dx+10,y+296,dw-20,32,[&]{if(route_busy()&&route_need_i2p){MessageBoxW(hwnd,L"Сначала отключите маршрутизацию, которая использует I2P.",L"Контур",MB_OK);return;}bool clean=i2p_core.stop();i2p_phase=clean?GatewayPhase::off:GatewayPhase::error;KillTimer(hwnd,i2p_timer);tray();build();});
        else dense_button("Подключить I2P","▶ Подключить I2P",dx+10,y+296,dw-20,32,[&]{i2p_core.start(bundled_i2p(),directory/L"I2P",true);i2p_phase=i2p_core.poll();if(i2p_phase==GatewayPhase::starting||i2p_phase==GatewayPhase::listening)SetTimer(hwnd,i2p_timer,800,nullptr);tray();build();},true);}
        label("Не гарантирует анонимность. Приватные режимы — HTTP(S), без JavaScript.",dx+12,y+344,dw-24,70,12,false,true,palette.muted);return y+ph+12;
    }
    float anonymity_view(float w){
        if(w>=730)return browser_home_dashboard(w);
        label("Браузер и приватные сети",0,8,w,34,22,true);
        panel(0,52,w,166);label("Tor",12,62,w-24,28,20,true,true);
        auto status=label(tor_status(),12,96,w-24,48,14,true,true,tor_phase==TorPhase::ready?palette.accent:palette.text);SetWindowLongPtrW(status,GWLP_ID,275);
        const bool active=tor_phase==TorPhase::starting||tor_phase==TorPhase::bootstrapping||tor_phase==TorPhase::ready;
        if(active)button("Остановить Tor",10,164,w-20,40,[&]{if(route_busy()&&route_need_tor){MessageBoxW(hwnd,L"Сначала отключите маршрутизацию, которая использует Tor.",L"Контур",MB_OK);return;}tor_core.stop();tor_phase=TorPhase::off;tor_progress=0;KillTimer(hwnd,tor_timer);tray();build();},true);
        else button("Подключить Tor",10,164,w-20,40,[&]{tor_core.start(bundled_tor(),directory/L"Tor",true);tor_phase=tor_core.poll();tor_progress=tor_core.bootstrap_percent();if(tor_phase==TorPhase::starting||tor_phase==TorPhase::bootstrapping||tor_phase==TorPhase::ready)SetTimer(hwnd,tor_timer,800,nullptr);tray();build();},true);
        panel(0,230,w,166);label("I2P",12,242,w-24,28,20,true,true);
        const bool packaged=std::filesystem::is_regular_file(bundled_i2p());
        auto i2status=label(packaged?i2p_status():"Проверенный headless-модуль ещё не включён в эту сборку",12,276,w-24,48,14,true,true,i2p_phase==GatewayPhase::listening?palette.accent:palette.text);SetWindowLongPtrW(i2status,GWLP_ID,276);
        if(packaged){
            if(i2p_phase==GatewayPhase::starting||i2p_phase==GatewayPhase::listening)button("Остановить I2P",10,342,w-20,40,[&]{if(route_busy()&&route_need_i2p){MessageBoxW(hwnd,L"Сначала отключите маршрутизацию, которая использует I2P.",L"Контур",MB_OK);return;}bool clean=i2p_core.stop();i2p_phase=clean?GatewayPhase::off:GatewayPhase::error;KillTimer(hwnd,i2p_timer);tray();build();},true);
            else button("Подключить I2P",10,342,w-20,40,[&]{i2p_core.start(bundled_i2p(),directory/L"I2P",true);i2p_phase=i2p_core.poll();if(i2p_phase==GatewayPhase::starting||i2p_phase==GatewayPhase::listening)SetTimer(hwnd,i2p_timer,800,nullptr);tray();build();},true);
        }
        float third=(w-12)/3;
        button("Обычный веб",0,410,third,42,[&]{open_browser(BrowserMode::web);},true);
        button("Браузер Tor",third+6,410,third,42,[&]{open_browser(BrowserMode::tor);});
        button("Браузер I2P",2*(third+6),410,third,42,[&]{open_browser(BrowserMode::i2p);});
        label("Встроенный браузер использует установленный системный WebView2. Приватные режимы HTTP(S) проверяют локальный SOCKS и не используют JavaScript. Не является Tor Browser.",0,464,w,84,14,false,false,palette.muted);
        return browser_ledger_controls(0,560,w,false);
    }
    std::string dpi_status() const {
        switch(dpi_phase){
        case GatewayPhase::off:return "Выключен";
        case GatewayPhase::starting:return "Запуск ByeDPI…";
        case GatewayPhase::listening:return "Слушатель подтверждён · 127.0.0.1:"+std::to_string(dpi_core.port());
        case GatewayPhase::error:return "Ошибка: "+dpi_core.error();
        }return {};
    }
    void record_dpi_event(const std::string& event){if(event.empty()||event==dpi_last_event)return;dpi_last_event=event;dpi_events.emplace_back(utc_now(),event);if(dpi_events.size()>64)dpi_events.erase(dpi_events.begin());}
    void refresh_dpi(){
        auto phase=dpi_core.poll();
        if(phase!=dpi_phase){dpi_phase=phase;if(phase!=GatewayPhase::listening)dpi_expire_receipts();record_dpi_event(dpi_status());tray();if(root==1&&state().page=="tool:dpi"&&IsWindowVisible(hwnd))build();}
        if(phase==GatewayPhase::listening&&std::chrono::steady_clock::now()-dpi_active_checked>=std::chrono::seconds(3)){
            dpi_active_checked=std::chrono::steady_clock::now();if(dpi_expire_receipts()&&root==1&&state().page=="tool:dpi"&&dpi_section==0&&IsWindowVisible(hwnd))build();
        }
        if(phase==GatewayPhase::off||phase==GatewayPhase::error)KillTimer(hwnd,dpi_timer);
    }
    DpiOptions dpi_selected_options() const{return dpi_custom?*dpi_custom:dpi_options(dpi_strategy);}
    bool dpi_active()const{return dpi_phase==GatewayPhase::starting||dpi_phase==GatewayPhase::listening;}
    std::string dpi_selected_name(){return dpi_custom?(dpi_custom->passthrough?"Без изменений (контроль)":"Свой профиль"):dpi_strategy_label(dpi_strategy);}
    std::string dpi_running_text()const{return dpi_active()?(dpi_running.passthrough?"Активный профиль: без изменений":"Активная команда:"+utf8(dpi_arguments(dpi_running))):"Шлюз остановлен";}
    void save_dpi_selection(DpiStrategy strategy,std::optional<DpiOptions> options){
        if(!store||store->readonly())throw std::runtime_error("Настройки доступны только для чтения");
        (void)dpi_arguments(options?*options:dpi_options(strategy));
        Json record={{"custom",bool(options)},{"preset",static_cast<int>(strategy)}};
        if(options){record.update(dpi_options_json(*options));record["tls_record"]=options->tls_record;}
        Json history=Json::array();try{auto raw=store->get("dpi-options-history-v1");if(!raw.empty()){auto prior=Json::parse(raw);if(prior.is_array())for(const auto& item:prior)if(item.is_object()&&item!=record&&history.size()<7)history.push_back(item);}}catch(...){}
        history.insert(history.begin(),record);
        store->set("dpi-options-v2",record.dump());
        try{store->set("dpi-options-history-v1",history.dump());}catch(...){record_dpi_event("Профиль сохранён, запись истории не удалась");}
        dpi_strategy=strategy;dpi_custom=std::move(options);
        dpi_apply_feedback=dpi_active()?"Профиль сохранён на следующий запуск. Действующий шлюз не изменён.":"Профиль сохранён для запуска. Доступ к сервисам не подтверждён.";
        record_dpi_event(dpi_apply_feedback);
    }
    void select_dpi_strategy(DpiStrategy s){if(dpi_scanning){dpi_apply_feedback="Сначала завершите или остановите проверку.";build();return;}save_dpi_selection(s,{});build();}
    void apply_dpi_selection(){
        if(dpi_scanning){dpi_apply_feedback="Сначала завершите или остановите проверку.";build();return;}
        if(route_busy()&&route_need_dpi){dpi_apply_feedback="Маршрутизация использует текущий шлюз. Отключите её перед применением; работающий слушатель сохранён.";build();return;}
        if(dpi_active()&&MessageBoxW(hwnd,L"Перезапустить локальный DPI шлюз с сохранённым профилем? Подключённые к нему программы временно потеряют соединение.",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        dpi_apply_feedback="Запуск сохранённого профиля…";start_local_dpi(true);
    }
    using DpiDraftField=std::pair<int,std::string DpiOptions::*>;
    static constexpr std::array<DpiDraftField,12> dpi_draft_fields={{{target_id,&DpiOptions::split},{code_id,&DpiOptions::tls_record},{marker_id,&DpiOptions::disorder},{25120,&DpiOptions::oob},{25121,&DpiOptions::disoob},{25122,&DpiOptions::fake},{25123,&DpiOptions::fake_ttl},{25124,&DpiOptions::fake_sni},{25125,&DpiOptions::protocol},{25126,&DpiOptions::http_mod},{25127,&DpiOptions::tls_minor},{25128,&DpiOptions::oob_byte}}};
    DpiOptions dpi_draft_options(){capture();DpiOptions result;for(const auto& [id,field]:dpi_draft_fields)result.*field=trim(values()[id]);return result;}
    void load_dpi_draft(const DpiOptions& options){
        capture();for(const auto& [id,field]:dpi_draft_fields){const auto& value=options.*field;values()[id]=value;if(auto control=GetDlgItem(viewport,id))SetWindowTextW(control,wide(value).c_str());}
        auto command=trim(utf8(dpi_arguments(options)));values()[25132]=command;if(auto control=GetDlgItem(viewport,25132))SetWindowTextW(control,wide(command).c_str());
    }
    void open_dpi_constructor(){if(!dpi_constructor)load_dpi_draft(dpi_selected_options());dpi_constructor=true;state().scroll=0;build();}
    template<class Work>void launch_dpi_job(Work&& work){
        dpi_job_ticket={};try{dpi_worker=std::jthread(std::forward<Work>(work));dpi_job_ticket=dpi_worker.get_stop_token();}
        catch(...){dpi_scanning=false;dpi_job=DpiJobKind::none;dpi_job_service.clear();throw;}
    }
    template<class Work>void launch_dns_job(Work&& work){
        dns_job_ticket={};try{dns_worker=std::jthread(std::forward<Work>(work));dns_job_ticket=dns_worker.get_stop_token();}
        catch(...){dns_running=dns_registry_running=dns_access_running=custom_dns_running=false;dns_job=DnsJobKind::none;dns_job_region_keys.clear();throw;}
    }
    void test_dpi_draft(){
        if(dpi_scanning)return;
        auto options=dpi_draft_options();(void)dpi_arguments(options);
        if(dpi_worker.joinable())dpi_worker.join();dpi_scanning=true;dpi_done=false;dpi_job=DpiJobKind::draft;dpi_job_service.clear();
        {std::lock_guard lock(dpi_mutex);dpi_auto_candidate.reset();dpi_feedback="Изолированная проверка запуска и SOCKS5…";}
        launch_dpi_job([this,options,module=bundled_dpi(),window=hwnd](std::stop_token stop){
            std::string feedback;try{NativeDpi instance;instance.start(module,options);
            while(!stop.stop_requested()&&instance.poll()==GatewayPhase::starting)std::this_thread::sleep_for(std::chrono::milliseconds(60));
            feedback=stop.stop_requested()?"Проверка отменена":instance.poll()==GatewayPhase::listening&&instance.probe_binding()?"Изолированный SOCKS5 подтверждён; доступ к внешним сервисам не проверялся.":"Запуск конструктора не подтверждён: "+instance.error();instance.stop();
            }catch(const std::exception& e){feedback=e.what();}
            {std::lock_guard lock(dpi_mutex);dpi_feedback=std::move(feedback);}dpi_done=true;PostMessageW(window,dpi_scan_message,0,0);
        });build();
    }
    std::string dpi_strategy_label(DpiStrategy s){for(const auto& [id,label]:dpi_strategies())if(id==s)return label;return "Неизвестный профиль";}
    std::string dpi_network_identity()const{
        try{auto scopes=local_lan_scopes();std::string key;std::set<unsigned> selected;for(const auto& scope:scopes)if(scope.egress||scope.gateway){selected.insert(scope.interface_index);key+=scope.name+"|"+scope.source+"/"+std::to_string(scope.prefix)+"|"+std::to_string(scope.interface_index)+"|"+std::to_string(scope.default_metric)+"|"+(scope.egress?"egress":"other")+";";}if(key.empty())return {};std::vector<std::string> network;for(const auto& adapter:local_adapters())if(adapter.up&&selected.contains(adapter.index))network.push_back(std::to_string(adapter.index)+"|"+adapter.dns+"|"+adapter.gateway);std::sort(network.begin(),network.end());for(const auto& value:network)key+=value+";";return key;}catch(...){return {};}
    }
    static bool dpi_rank(const DpiResult& a,const DpiResult& b){
        if(a.control_ok!=b.control_ok)return a.control_ok>b.control_ok;
        const unsigned ac=a.content_ok*(b.content_total?b.content_total:1),bc=b.content_ok*(a.content_total?a.content_total:1);if(ac!=bc)return ac>bc;
        const unsigned ar=a.target_ok*(b.target_total?b.target_total:1),br=b.target_ok*(a.target_total?a.target_total:1);if(ar!=br)return ar>br;
        if(a.full!=b.full)return a.full>b.full;
        if(a.passed!=b.passed)return a.passed>b.passed;
        return a.target_ok&&b.target_ok&&a.latency<b.latency;
    }
    void finish_dpi_scan(){
        if(dpi_done&&dpi_scanning){if(dpi_worker.joinable())dpi_worker.join();const bool publish=operation_completion_current(dpi_job_ticket,dpi_worker.get_stop_token());const auto job=dpi_job;const auto scoped_service=dpi_job_service;dpi_scanning=false;std::optional<DpiStrategy> candidate;std::string feedback;{
            std::lock_guard lock(dpi_mutex);candidate=dpi_auto_candidate;dpi_auto_candidate.reset();
            if(!publish){candidate.reset();if(job==DpiJobKind::search){dpi_results.clear();dpi_baseline_note="Подбор остановлен; текущий результат не подтверждён";}else if(job==DpiJobKind::active&&!scoped_service.empty())dpi_active_observations.erase(scoped_service);
                dpi_feedback="Проверка остановлена; текущий результат не подтверждён.";}
            feedback=dpi_feedback;
        }dpi_job=DpiJobKind::none;dpi_job_ticket={};dpi_job_service.clear();record_dpi_event(feedback);
            if(publish&&candidate&&dpi_auto_select&&!route_busy()&&dpi_scan_epoch==route_epoch.load()&&!dpi_scan_network.empty()&&dpi_scan_network==dpi_network_identity())try{save_dpi_selection(*candidate,{});dpi_apply_feedback="Автовыбор подтверждён полной проверкой на той же сети. "+dpi_apply_feedback;}catch(const std::exception& e){dpi_apply_feedback=e.what();}
        }
        if(root==1&&state().page=="tool:dpi"&&IsWindowVisible(hwnd))build();
    }
    DpiResult measure_dpi(const GatewayProbeBinding& binding,const std::string& service,DpiStrategy strategy,std::stop_token stop,bool full=true,const std::function<bool()>& current={}){
        const auto targets=dpi_service_targets(service,full),controls=dpi_control_targets(full);
        DpiResult row{strategy,false,0,{}};row.full=full;row.target_total=static_cast<unsigned>(targets.size());row.control_ok=true;
        for(const auto& site:targets)if(site.transport_only)++row.transport_total;else ++row.content_total;
        auto check=[&]{if(current&&!current())throw std::runtime_error("Сеть или слушатель изменились; проверка аннулирована");};
        std::vector<ProfileHealth> target_samples,control_samples;std::int64_t elapsed=0;
        for(const auto& site:targets){if(stop.stop_requested())break;check();auto measured=probe_gateway_dpi_target(binding,site,stop);check();if(measured.state==ProfileHealthState::reachable){++row.target_ok;elapsed+=measured.latency_ms;if(site.transport_only)++row.transport_ok;else ++row.content_ok;}
            if(!row.description.empty())row.description+=" · ";row.description+=Url::parse(site.url).host+(site.transport_only?" (только транспорт): ":": ")+measured.detail;target_samples.push_back(std::move(measured));}
        for(const auto& site:controls){if(stop.stop_requested()){row.control_ok=false;break;}check();auto measured=probe_gateway_dpi_target(binding,site,stop);check();row.control_ok=row.control_ok&&measured.state==ProfileHealthState::reachable;row.description+=" · Контроль "+Url::parse(site.url).host+": "+measured.detail;control_samples.push_back(std::move(measured));}
        row.passed=!stop.stop_requested()&&row.control_ok&&row.content_total>0&&row.content_ok==row.content_total&&row.transport_ok>=dpi_optional_transport_required(row.transport_total);row.rounds_passed=row.passed?1:0;row.latency=row.target_ok?elapsed/row.target_ok:0;row.receipt=summarize_service_receipt(target_samples,static_cast<unsigned>(targets.size()),control_samples,static_cast<unsigned>(controls.size()),stop.stop_requested());
        row.description=(full?"Полная · ":"Быстрая · ")+std::string("HTTP-критерии ")+std::to_string(row.content_ok)+"/"+std::to_string(row.content_total)+" · транспорт "+std::to_string(row.transport_ok)+"/"+std::to_string(row.transport_total)+" (нужно "+std::to_string(dpi_optional_transport_required(row.transport_total))+") · "+row.description+(row.passed?"":" · Критерии не подтверждены");
        return row;
    }
    static DpiResult combine_dpi_rounds(DpiResult first,DpiResult second){
        const auto first_ok=first.passed,second_ok=second.passed,both_controls=first.control_ok&&second.control_ok,both_complete=first.receipt.complete&&second.receipt.complete;
        auto detail="Раунд 1: "+first.description+" | Раунд 2: "+second.description;auto worst=dpi_rank(first,second)?std::move(second):std::move(first);worst.full=true;worst.rounds_total=2;worst.rounds_passed=unsigned(first_ok)+unsigned(second_ok);worst.passed=dpi_two_rounds_confirmed(first_ok,second_ok,both_controls,both_controls,both_complete);worst.control_ok=both_controls;worst.receipt.complete=both_complete;worst.description="Полные раунды "+std::to_string(worst.rounds_passed)+"/2 · "+detail;return worst;
    }
    void create_dpi_route_draft(){
        if(route_busy())throw std::runtime_error("Отключите системную маршрутизацию перед изменением карточки.");
        RoutingCard card;card.mode=CardMode::dpi;card.name=dpi_service+" · DPI";card.domains=service_domains(dpi_service);
        if(dpi_service=="Telegram")card.domains={"telegram.org","t.me","telegram.me"};
        else if(dpi_service=="Discord")card.domains={"discord.com","discord.gg","discordapp.com","discordapp.net","discord.media"};
        if(card.domains.empty())throw std::runtime_error("Нет подтверждённого набора доменов сервиса");
        open_section("keys");edit_card(std::move(card));
    }
    void check_active_dpi(){
        if(dpi_scanning||dpi_phase!=GatewayPhase::listening)return;
        auto binding=dpi_core.probe_binding();
        if(!binding){std::lock_guard lock(dpi_mutex);dpi_feedback="Собственный активный слушатель не подтверждён";PostMessageW(hwnd,dpi_scan_message,0,0);return;}
        if(dpi_worker.joinable())dpi_worker.join();
        auto service=dpi_service;auto strategy=dpi_strategy;auto window=hwnd;dpi_auto_candidate.reset();const auto network=dpi_network_identity();const auto route=route_epoch.load();auto owned=std::make_shared<GatewayProbeBinding>(std::move(*binding));
        {std::lock_guard lock(dpi_mutex);dpi_active_observations.erase(service);dpi_feedback="Проверка действующего локального шлюза…";}
        dpi_scanning=true;dpi_done=false;dpi_job=DpiJobKind::active;dpi_job_service=service;
        try{launch_dpi_job([this,service,strategy,window,owned,network,route](std::stop_token stop){
            try{
                auto current=[&]{return owned->valid()&&route_epoch.load()==route&&(network.empty()||dpi_network_identity()==network);};auto first=measure_dpi(*owned,service,strategy,stop,true,current);auto second=measure_dpi(*owned,service,strategy,stop,true,current);auto result=combine_dpi_rounds(std::move(first),std::move(second));
                const auto fresh=service_receipt_current(owned->valid(),network,dpi_network_identity(),route,route_epoch.load());const auto measured_at=utc_now();
                std::lock_guard lock(dpi_mutex);
                dpi_feedback=stop.stop_requested()?"Проверка остановлена":!fresh?"Сеть или слушатель изменились; результат не относится к текущему шлюзу":"Активный шлюз · "+service+": "+result.description;
                if(fresh&&!stop.stop_requested())dpi_active_observations.insert_or_assign(service,DpiActiveObservation{std::move(result),owned,network,measured_at,route});
            }catch(const std::exception& e){std::lock_guard lock(dpi_mutex);dpi_feedback=e.what();}
            dpi_done=true;PostMessageW(window,dpi_scan_message,0,0);
        });}catch(...){dpi_scanning=false;std::lock_guard lock(dpi_mutex);dpi_feedback="Не удалось запустить проверку";}
        build();
    }
    void find_dpi_strategy(){
        if(dpi_scanning)return;
        if(dpi_worker.joinable())dpi_worker.join();
        auto service=dpi_service;auto module=bundled_dpi();dpi_scan_network=dpi_network_identity();dpi_auto_candidate.reset();const auto network=dpi_scan_network;const auto epoch=route_epoch.load();dpi_scan_epoch=epoch;const bool routed=route_busy();
        {std::lock_guard lock(dpi_mutex);dpi_results.clear();dpi_baseline_note.clear();dpi_feedback="Контроль без изменений пакетов перед быстрым прогоном…";}
        dpi_scanning=true;dpi_done=false;dpi_job=DpiJobKind::search;dpi_job_service.clear();
        launch_dpi_job([this,service,module,network,epoch,routed,window=hwnd](std::stop_token stop){
            try{
                auto changed=[&]{return route_epoch.load()!=epoch||(!network.empty()&&dpi_network_identity()!=network);};
                auto require_network=[&]{if(changed())throw std::runtime_error("Сеть изменилась; подбор аннулирован");};
                auto evaluate=[&](DpiStrategy strategy,bool full){DpiResult row{strategy,false,0,{}};row.full=full;NativeDpi instance;instance.start(module,strategy);
                    while(!stop.stop_requested()&&instance.poll()==GatewayPhase::starting)std::this_thread::sleep_for(std::chrono::milliseconds(60));
                    if(!stop.stop_requested()){if(instance.poll()!=GatewayPhase::listening)row.description="Ядро: "+instance.error();else if(auto binding=instance.probe_binding())row=measure_dpi(*binding,service,strategy,stop,full,[&]{return binding->valid()&&!changed();});else row.description="Собственный слушатель не подтверждён";}instance.stop();return row;};
                DpiResult untreated{DpiStrategy::split1,false,0,{}};bool baseline_valid=false;
                require_network();{DpiOptions plain;plain.passthrough=true;NativeDpi control;control.start(module,plain);
                    while(!stop.stop_requested()&&control.poll()==GatewayPhase::starting)std::this_thread::sleep_for(std::chrono::milliseconds(60));
                    if(!stop.stop_requested()&&control.poll()==GatewayPhase::listening)if(auto binding=control.probe_binding()){auto current=[&]{return binding->valid()&&!changed();};auto first=measure_dpi(*binding,service,DpiStrategy::split1,stop,true,current);auto second=measure_dpi(*binding,service,DpiStrategy::split1,stop,true,current);untreated=combine_dpi_rounds(std::move(first),std::move(second));baseline_valid=untreated.receipt.complete;}control.stop();}
                require_network();{std::lock_guard lock(dpi_mutex);dpi_baseline_note=(routed?std::string("Текущий путь через активную маршрутизацию · "):std::string("Текущая сеть · "))+(baseline_valid?("Без DPI изменений · раунды "+std::to_string(untreated.rounds_passed)+"/2 · "+(untreated.control_ok?"оба контроля подтверждены":"контроль не подтверждён")):"Контрольный SOCKS5 без изменений не подтверждён");if(untreated.rounds_passed>0)dpi_baseline_note+=" · HTTP/TLS-критерии уже подтверждены, необходимость DPI не доказана";}PostMessageW(window,dpi_scan_message,0,0);
                std::vector<DpiResult> quick;unsigned completed=0;
                const auto presets=dpi_strategies();
                for(std::size_t first=0;first<presets.size()&&!stop.stop_requested();first+=2){require_network();std::vector<std::future<DpiResult>> batch;
                    for(std::size_t n=first;n<std::min(first+2,presets.size());++n){auto strategy=presets[n].first;batch.push_back(std::async(std::launch::async,[&,strategy]{return evaluate(strategy,false);}));}
                    for(auto& job:batch){auto row=job.get();require_network();if(stop.stop_requested())break;quick.push_back(std::move(row));
                        ++completed;}
                    {std::lock_guard lock(dpi_mutex);dpi_results=quick;dpi_feedback="Быстрый прогон "+std::to_string(completed)+" / "+std::to_string(presets.size());}PostMessageW(window,dpi_scan_message,0,0);
                }
                std::stable_sort(quick.begin(),quick.end(),dpi_rank);
                std::vector<DpiStrategy> finalists;for(const auto& row:quick)if(row.control_ok&&row.target_ok&&finalists.size()<4)finalists.push_back(row.strategy);
                std::vector<DpiResult> merged=quick;completed=0;
                for(auto strategy:finalists){if(stop.stop_requested())break;require_network();auto first=evaluate(strategy,true);require_network();if(stop.stop_requested())break;auto second=evaluate(strategy,true);require_network();if(stop.stop_requested())break;auto row=combine_dpi_rounds(std::move(first),std::move(second));
                    auto found=std::find_if(merged.begin(),merged.end(),[&](const auto& old){return old.strategy==strategy;});if(found!=merged.end())*found=std::move(row);std::stable_sort(merged.begin(),merged.end(),dpi_rank);
                    {std::lock_guard lock(dpi_mutex);dpi_results=merged;dpi_feedback="Полная проверка "+std::to_string(++completed)+" / "+std::to_string(finalists.size());}PostMessageW(window,dpi_scan_message,0,0);}
                {std::lock_guard lock(dpi_mutex);if(stop.stop_requested()){dpi_results.clear();dpi_feedback="Подбор остановлен; неполные результаты не выбираются";}
                    else{auto best=std::find_if(merged.begin(),merged.end(),[](const auto& row){return row.full&&row.passed;});if(best!=merged.end()){if(!routed&&!network.empty()&&baseline_valid&&untreated.control_ok&&untreated.rounds_passed==0&&best->rounds_passed==2)dpi_auto_candidate=best->strategy;dpi_feedback="Все заданные HTTP/TLS-критерии подтверждены: "+dpi_strategy_label(best->strategy)+" · видео/вход не измерялись; выберите или примените профиль";}else dpi_feedback="Подбор завершён; нет полностью подтверждённой стратегии. Ручной тест доступен.";}}
            }catch(const std::exception& e){std::lock_guard lock(dpi_mutex);dpi_results.clear();dpi_auto_candidate.reset();dpi_feedback=e.what();}
            dpi_done=true;PostMessageW(window,dpi_scan_message,0,0);
        });build();
    }
    bool dpi_expire_receipts(){
        std::lock_guard lock(dpi_mutex);if(dpi_active_observations.empty())return false;
        const auto network=dpi_network_identity();const auto route=route_epoch.load();bool changed=false;
        for(auto& pair:dpi_active_observations){auto& x=pair.second;if(x.binding&&(dpi_phase!=GatewayPhase::listening||!service_receipt_current(x.binding->valid(),x.network,network,x.route,route))){x.binding.reset();changed=true;if(pair.first==dpi_service&&dpi_feedback.rfind("Активный шлюз",0)==0)dpi_feedback="Прошлая проверка: сеть или слушатель изменились. Повторите проверку.";}}
        return changed;
    }
    void dpi_service_rows(float x,float y,float w){
        dpi_expire_receipts();std::map<std::string,DpiActiveObservation> copies;{std::lock_guard lock(dpi_mutex);copies=dpi_active_observations;}if(dpi_scanning&&dpi_job==DpiJobKind::active)copies.erase(dpi_job_service);
        const auto network=copies.empty()?std::string{}:dpi_network_identity();const auto route=route_epoch.load();
        label("Сервис / подтверждённые стадии HTTPS",x,y,w,22,12,true,true,palette.muted);
        int n=0;for(const std::string service:{"YouTube","Telegram","Discord"}){
            const auto yy=y+25+n*43;std::string status="Не измерено",facts="DNS цели — · SOCKS TCP — · TLS — · HTTP —";
            auto it=copies.find(service);bool good=false;
            if(it!=copies.end()){const auto& o=it->second;const auto& r=o.result.receipt;const bool current=dpi_phase==GatewayPhase::listening&&service_receipt_current(o.binding&&o.binding->valid(),o.network,network,o.route,route);
                if(current){good=o.result.passed&&r.complete&&o.result.rounds_passed==2;status=good?"2/2 HTTPS · "+std::to_string(o.result.latency)+" мс":r.complete?"Не подтверждено":"Неполная проверка";
                    const auto count=std::to_string(r.targets);
                    facts="SOCKS "+std::to_string(r.local_tcp)+"/"+count+" · TLS "+std::to_string(r.tls)+"/"+count+" · HTTP-крит. "+std::to_string(o.result.content_ok)+"/"+std::to_string(o.result.content_total)+" · транс. "+std::to_string(o.result.transport_ok)+"/"+std::to_string(o.result.transport_total)+" · раунды "+std::to_string(o.result.rounds_passed)+"/"+std::to_string(o.result.rounds_total)+" · контр. "+std::to_string(r.control_ok)+"/"+std::to_string(r.control_targets);
                }else{status="Прошлая проверка";facts="Сеть или слушатель изменились · повторите проверку";}
            }
            auto name=label(service,x,yy,w*.40f,19,13,true,true);fit_text(name,service);
            auto state=label(status,x+w*.40f,yy,w*.60f,19,readable_font(status,w*.60f,12.f),true,true,good?palette.accent:palette.muted);SetWindowLongPtrW(state,GWLP_ID,25230+n);fit_text(state,status);
            auto detail=label(facts,x,yy+19,w,21,readable_font(facts,w,11.f),false,true,palette.muted);fit_text(detail,facts);line(x,yy+41,w,1,palette.border);++n;
        }
    }
    bool native_dpi_current()const{return !(dpi_scanning&&dpi_job==DpiJobKind::search)&&!dpi_scan_network.empty()&&dpi_scan_epoch==route_epoch.load()&&dpi_scan_network==dpi_network_identity();}
    void native_dpi_details(){
        if(!native_dpi_draft)return;const auto strategy=*native_dpi_draft;std::string title="В таблице: "+dpi_strategy_label(strategy)+" · Сохранён: "+dpi_selected_name(),detail="Тип: "+native_dpi_type(strategy)+" · Команда: ciadpi"+utf8(dpi_arguments(dpi_options(strategy)));
        const bool current=native_dpi_current();{std::lock_guard lock(dpi_mutex);auto found=std::find_if(dpi_results.begin(),dpi_results.end(),[&](const auto& row){return row.strategy==strategy;});if(dpi_scanning&&dpi_job==DpiJobKind::search)detail+="\nПодбор выполняется; итоговые измерения ещё не опубликованы.";else if(found!=dpi_results.end()){detail+="\n"+std::string(current?"Последний замер: ":"Прошлый замер: ")+found->description;if(found->receipt.control_targets)detail+=" · Контроль "+std::to_string(found->receipt.control_ok)+"/"+std::to_string(found->receipt.control_targets);}else detail+="\nНе измерено. Выбор профиля отдельно от запуска и проверки.";}
        if(auto c=GetDlgItem(viewport,25735)){SetWindowTextW(c,wide(title).c_str());if(DWORD_PTR d=0;GetWindowSubclass(c,skin_proc,1,&d))reinterpret_cast<Skin*>(d)->ellipsize=true;update_full_tooltip(c,title);InvalidateRect(c,nullptr,FALSE);}if(auto c=GetDlgItem(viewport,25736)){SetWindowTextW(c,wide(detail).c_str());update_full_tooltip(c,detail);InvalidateRect(c,nullptr,FALSE);}
    }
    LRESULT native_dpi_notice(const NMHDR* header){if(!header||header->hwndFrom!=native_dpi_list)return 0;if(header->code==NM_CUSTOMDRAW)return native_report_item_draw(header);if(rebuilding)return 0;if(header->code==LVN_ITEMCHANGED){auto* n=reinterpret_cast<const NMLISTVIEW*>(header);if((n->uChanged&LVIF_STATE)&&(n->uNewState&LVIS_SELECTED)&&n->iItem>=0&&static_cast<std::size_t>(n->iItem)<native_dpi_ids.size()){native_dpi_draft=native_dpi_ids[n->iItem];native_dpi_details();}}return 0;}
    static std::string native_dpi_type(DpiStrategy strategy){const auto o=dpi_options(strategy);std::string type;auto add=[&](const std::string& value){if(!type.empty())type+=" + ";type+=value;};if(!o.tls_record.empty())add("TLS");if(!o.split.empty())add("Split");if(!o.disorder.empty())add("Disorder");if(!o.oob.empty())add("OOB");if(!o.disoob.empty())add("DisOOB");if(!o.fake.empty())add("Fake");return type.empty()?"Профиль":type;}
    void native_dpi_table(float w,float y,float height,const std::vector<DpiResult>& measured,bool current){
        const auto old=native_dpi_list;native_dpi_list=widget(WC_LISTVIEWW,"Стратегии ByeDPI",25730,0,y,w,height,WS_TABSTOP|WS_BORDER|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,viewport);if(old!=native_dpi_list)SetWindowSubclass(native_dpi_list,native_route_list_proc,27,reinterpret_cast<DWORD_PTR>(this));
        ListView_SetExtendedListViewStyle(native_dpi_list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_INFOTIP);auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};ListView_SetBkColor(native_dpi_list,rgb(palette.panel));ListView_SetTextBkColor(native_dpi_list,rgb(palette.panel));ListView_SetTextColor(native_dpi_list,rgb(palette.text));SendMessageW(native_dpi_list,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);
        const wchar_t* titles[]={L"Стратегия",L"Тип",L"HTTPS / TLS",L"Контроль",L"Статус"};const float shares[]={.24f,.18f,.20f,.16f,.22f},compact_shares[]={.43f,0.f,.27f,0.f,.30f};const bool compact=w<730;const int available=std::max(40,px(w)-GetSystemMetrics(SM_CXVSCROLL)-6);int remaining=available;for(int col=0;col<5;++col){const int width=col==4?remaining:static_cast<int>(available*(compact?compact_shares[col]:shares[col]));remaining-=width;if(old!=native_dpi_list){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;c.pszText=const_cast<wchar_t*>(titles[col]);c.cx=width;c.iSubItem=col;SendMessageW(native_dpi_list,LVM_INSERTCOLUMNW,col,reinterpret_cast<LPARAM>(&c));}else ListView_SetColumnWidth(native_dpi_list,col,width);}
        auto presets=dpi_strategies();std::vector<DpiStrategy> ids;std::vector<std::array<std::wstring,5>> rows;
        auto append=[&](DpiStrategy strategy){if(std::find(ids.begin(),ids.end(),strategy)!=ids.end())return;ids.push_back(strategy);auto result=std::find_if(measured.begin(),measured.end(),[&](const auto& value){return value.strategy==strategy;});std::string https="—",control="—",status="Не измерено";if(result!=measured.end()){if(!current)status="Прошлый замер";else{if(result->receipt.targets)https="TLS "+std::to_string(result->receipt.tls)+"/"+std::to_string(result->receipt.targets);if(result->content_total)https+=" · HTTP "+std::to_string(result->content_ok)+"/"+std::to_string(result->content_total);if(result->receipt.control_targets)control=std::to_string(result->receipt.control_ok)+"/"+std::to_string(result->receipt.control_targets);status=result->full&&result->passed&&result->rounds_passed==2?"2/2 критерии подтверждены":result->full?"Не подтверждено":result->receipt.complete?"Быстрый замер":"Не завершено";}}rows.push_back({wide(dpi_strategy_label(strategy)),wide(native_dpi_type(strategy)),wide(https),wide(control),wide(status)});};
        if(current&&!dpi_scanning){auto sorted=measured;std::stable_sort(sorted.begin(),sorted.end(),dpi_rank);for(const auto& row:sorted)append(row.strategy);}for(const auto& [strategy,name]:presets)append(strategy);
        if(old==native_dpi_list&&ids==native_dpi_ids&&rows.size()==native_dpi_rows.size()){for(std::size_t n=0;n<rows.size();++n)for(int col=0;col<5;++col)if(rows[n][col]!=native_dpi_rows[n][col]){LVITEMW item{};item.iSubItem=col;item.pszText=rows[n][col].data();SendMessageW(native_dpi_list,LVM_SETITEMTEXTW,n,reinterpret_cast<LPARAM>(&item));}native_dpi_rows=std::move(rows);}else{ListView_DeleteAllItems(native_dpi_list);for(std::size_t n=0;n<rows.size();++n){LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=static_cast<int>(n);item.pszText=rows[n][0].data();SendMessageW(native_dpi_list,LVM_INSERTITEMW,0,reinterpret_cast<LPARAM>(&item));for(int col=1;col<5;++col){item.iSubItem=col;item.pszText=rows[n][col].data();SendMessageW(native_dpi_list,LVM_SETITEMTEXTW,n,reinterpret_cast<LPARAM>(&item));}}native_dpi_ids=std::move(ids);native_dpi_rows=std::move(rows);}
        if(!native_dpi_draft)native_dpi_draft=dpi_strategy;auto at=std::find(native_dpi_ids.begin(),native_dpi_ids.end(),*native_dpi_draft);if(at!=native_dpi_ids.end()){const int n=static_cast<int>(at-native_dpi_ids.begin());if(ListView_GetNextItem(native_dpi_list,-1,LVNI_SELECTED)!=n){ListView_SetItemState(native_dpi_list,n,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);ListView_EnsureVisible(native_dpi_list,n,FALSE);}}
    }
    float dpi_start_dashboard(float w){
        float y=6;const bool broad=w>=730,active=dpi_phase==GatewayPhase::starting||dpi_phase==GatewayPhase::listening;const float half=(w-8)/2,h=broad?32.f:28.f;
        panel(0,y,w,46);auto status=label(dpi_status(),8,y+2,w-16,23,14,true,true,dpi_phase==GatewayPhase::listening?palette.accent:palette.text);SetWindowLongPtrW(status,GWLP_ID,274);fit_text(label("Сохранён: "+dpi_selected_name()+" · "+dpi_running_text(),8,y+24,w-16,20,12,false,true,palette.muted),dpi_selected_name()+" · "+dpi_running_text());y+=52;
        auto start=dense_button("Запустить локальный шлюз","Запустить",0,y,half,h,[&]{start_local_dpi(true);},true,25733);EnableWindow(start,!active);auto stop=dense_button("Остановить","Остановить",half+8,y,half,h,[&]{stop_local_dpi();},false,25734);EnableWindow(stop,active||intent.dpi);y+=h+5;
        const float sw=(w-12)/3;int index=0;for(std::string service:{"YouTube","Telegram","Discord"}){auto ctl=dense_button(service,service,index++*(sw+6),y,sw,h,[this,service]{if(dpi_scanning)return;dpi_service=service;{std::lock_guard lock(dpi_mutex);dpi_results.clear();dpi_feedback.clear();dpi_baseline_note.clear();}build();},dpi_service==service);EnableWindow(ctl,!dpi_scanning);}y+=h+5;
        if(dpi_scanning)button("Остановить проверку",0,y,w,h,[&]{dpi_worker.request_stop();},true);else{auto find=button("Подобрать стратегию",0,y,half,h,[&]{dpi_section=1;find_dpi_strategy();},true,nullptr,25737);EnableWindow(find,!dpi_scanning);auto check=button("Проверить шлюз",half+8,y,half,h,[&]{check_active_dpi();},false,nullptr,5112);EnableWindow(check,dpi_phase==GatewayPhase::listening);}y+=h+5;
        std::vector<DpiResult> results;std::string feedback,baseline;{std::lock_guard lock(dpi_mutex);results=dpi_results;feedback=dpi_feedback;baseline=dpi_baseline_note;}
        if(dpi_scanning){feedback=dpi_job_ticket.stop_requested()?"Остановка проверки; итог не опубликован.":"Проверка выполняется; итог ещё не опубликован.";if(dpi_job==DpiJobKind::search){results.clear();baseline="Подбор выполняется; итоговый контроль не подтверждён.";}}const bool current=native_dpi_current();if(!current&&!results.empty())baseline="Прошлый подбор · текущие условия не подтверждены";panel(0,y,w,45);fit_text(label(baseline.empty()?"Доступность сервиса и необходимость DPI отдельно не измерены.":baseline,8,y+2,w-16,21,12,true,true,palette.muted),baseline.empty()?"Доступность сервиса и необходимость DPI отдельно не измерены.":baseline);const auto note=feedback.empty()?"Локальный SOCKS5 не подключает внешний браузер автоматически.":feedback;fit_text(label(note,8,y+23,w-16,20,12,false,true,palette.muted),note);y+=51;
        // Keep explicit select/apply/constructor above the native scrolling table.
        if(!native_dpi_draft)native_dpi_draft=dpi_strategy;auto name=label("",0,y,w,24,14,true,true);SetWindowLongPtrW(name,GWLP_ID,25735);y+=26;const float bw=(w-12)/3;auto choose=dense_button("Выбрать профиль","Выбрать",0,y,bw,h,[&]{if(native_dpi_draft)select_dpi_strategy(*native_dpi_draft);},true,25731);EnableWindow(choose,!dpi_scanning&&native_dpi_draft.has_value());auto apply=dense_button("Применить и перезапустить","Применить",bw+6,y,bw,h,[&]{apply_dpi_selection();},false,25076);EnableWindow(apply,!dpi_scanning);auto ctor=dense_button("Конструктор стратегии","Конструктор",2*(bw+6),y,bw,h,[&]{dpi_section=2;open_dpi_constructor();},false,25732);EnableWindow(ctor,!dpi_scanning);y+=h+5;
        auto auto_select=dense_button(dpi_auto_select?"✓ Автовыбор после полной проверки":"○ Автовыбор после полной проверки",dpi_auto_select?"Автовыбор: вкл.":"Автовыбор: выкл.",0,y,half,h,[&]{if(!dpi_scanning){dpi_auto_select=!dpi_auto_select;if(store&&!store->readonly())store->set("dpi-auto-select-v1",dpi_auto_select?"1":"0");build();}},dpi_auto_select,25134);EnableWindow(auto_select,!dpi_scanning);auto draft=dense_button("Настроить карточку для "+dpi_service,"Карточка "+dpi_service,half+8,y,half,h,[&]{create_dpi_route_draft();},false,25137);EnableWindow(draft,!route_busy()&&!dpi_scanning);y+=h+5;
        section_heading("Стратегии",0,y,w,5387);y+=26;native_dpi_table(w,y,broad?174.f:128.f,results,current);y+=broad?180.f:134.f;
        panel(0,y,w,67);auto details=label("",8,y+3,w-16,60,12,false,true,palette.muted);SetWindowLongPtrW(details,GWLP_ID,25736);native_dpi_details();y+=73;
        if(!dpi_apply_feedback.empty()){auto note=label(dpi_apply_feedback,0,y,w,28,12,true,true,palette.accent);fit_text(note,dpi_apply_feedback);y+=34;}
        panel(0,y,w,170);section_heading("Действующий шлюз · сервисы",10,y+5,w-20);dpi_service_rows(10,y+35,w-20);y+=178;
        section_heading("Журнал",0,y,w,5388);y+=28;const auto latest=dpi_events.empty()?"Событий в текущем сеансе пока нет.":dpi_events.back().first+" · "+dpi_events.back().second;fit_text(label(latest,0,y,w,30,12,false,true,palette.muted),latest);y+=34;button("Открыть журнал",0,y,w,h,[&]{dpi_section=4;state().scroll=0;build();});y+=h+5;label("Выбор сохраняет профиль, применение отдельно. HTTP/TLS не подтверждают вход, воспроизведение видео или UDP/QUIC.",0,y,w,35,12,false,false,palette.muted);return y+40;
    }
    float dpi_view(float w){
        if(dpi_section==0||dpi_section==1)return dpi_start_dashboard(w);
        if(dpi_section==4){
            label("Журнал локального шлюза",0,8,w,34,21,true);float y=48;
            if(dpi_events.empty()){label("Событий в текущем сеансе пока нет.",0,y,w,48,14,false,false,palette.muted);return y+60;}
            std::string log;for(const auto& [when,event]:dpi_events)log+=when+" · "+event+"\r\n";
            report_box(log,0,y,w,250);y+=260;
            label("Журнал состояний и результатов проверок текущего сеанса, без содержимого соединений.",0,y,w,60,13,false,false,palette.muted);return y+70;
        }
        if(dpi_section==3){
            label("Приложения и домены DPI",0,8,w,34,21,true);
            label("DPI применяется только к карточкам с выходом «Локальный шлюз · DPI» при системной маршрутизации.",0,48,w,58,14,false,false,palette.muted);
            float y=112;bool any=false;
            if(store)for(const auto& card:routing_cards(*store))if(card.mode==CardMode::dpi){any=true;panel(0,y,w,62);label(card.name,10,y+6,w-20,27,15,true,true);label(std::to_string(card.domains.size())+" доменов · "+(card.enabled?"В конфигурации":"Выключена"),10,y+33,w-20,23,13,false,true,palette.muted);y+=70;}
            if(!any){label("Карточек DPI пока нет.",0,y,w,36,14);y+=43;}
            auto add=button("Создать карточку для "+dpi_service,0,y,w,36,[&]{create_dpi_route_draft();},true,nullptr,25137);EnableWindow(add,!route_busy()&&!dpi_scanning);y+=44;button("Открыть список карточек",0,y,w,36,[&]{open_section("keys");},false);return y+48;
        }
        if(dpi_section==2){
            label("Стратегия обработки",0,8,w,34,22,true);float y=48;
            label("Выбран: "+dpi_selected_name()+" · "+dpi_running_text(),0,y,w,54,15,true,false,palette.accent);y+=62;
            button("Профили",0,y,(w-8)/2,36,[&]{dpi_constructor=false;build();},!dpi_constructor,nullptr,25070);
            button("Конструктор",(w+8)/2,y,(w-8)/2,36,[&]{open_dpi_constructor();},dpi_constructor,nullptr,25071);y+=44;
            auto plain=button("Без изменений пакетов (контроль)",0,y,w,34,[&]{DpiOptions options;options.passthrough=true;save_dpi_selection(dpi_strategy,options);build();},dpi_custom&&dpi_custom->passthrough,nullptr,25135);EnableWindow(plain,!dpi_scanning);y+=42;
            if(!dpi_apply_feedback.empty()){auto feedback_label=label(dpi_apply_feedback,0,y,w,43,13,false,false,palette.accent);SetWindowLongPtrW(feedback_label,GWLP_ID,25136);y+=48;}
            if(dpi_constructor){
                const int action_cols=w>=760?4:2;const float action_w=(w-(action_cols-1)*6)/action_cols;auto action=[&](int id,int n,const std::string& title,std::function<void()> fn,bool primary=false){return button(title,(n%action_cols)*(action_w+6),y+(n/action_cols)*39,action_w,33,std::move(fn),primary,nullptr,id);};
                action(25072,0,"Показать команду",[&]{dpi_apply_feedback="ciadpi"+utf8(dpi_arguments(dpi_draft_options()));build();});
                auto save=action(25073,1,"Сохранить профиль",[&]{save_dpi_selection(dpi_strategy,dpi_draft_options());build();},true);EnableWindow(save,!dpi_scanning);
                action(25074,2,dpi_scanning?"Остановить проверку":"Изолированная проверка",[&]{if(dpi_scanning)dpi_worker.request_stop();else test_dpi_draft();});
                action(25075,3,"Применить и перезапустить",[&]{apply_dpi_selection();},true);y+=(4/action_cols)*39+5;
                label("Позиции: ±1–4096, 0 с относительным флагом; +s SNI, +h Host, +n начало; e/m конец/середина. Пустое поле выключает метод.",0,y,w,56,14,false,false,palette.muted);y+=62;
                const int main_cols=w>=760?3:w>=520?2:1;const float main_w=(w-(main_cols-1)*8)/main_cols;const std::array<std::tuple<int,const char*,const char*>,3> basic={{{target_id,"Split · разделение","1+s"},{code_id,"TLS record · разделение TLS","1+s"},{marker_id,"Disorder · изменение порядка","3+s"}}};for(std::size_t n=0;n<basic.size();++n){const auto& [id,title,hint]=basic[n];const float x=(n%main_cols)*(main_w+8),by=y+(n/main_cols)*65;label(title,x,by,main_w,25,14,true);edit(id,hint,x,by+25,main_w,34);}y+=((basic.size()+main_cols-1)/main_cols)*65;
                section_heading("Расширенные методы Windows",0,y,w);y+=35;
                const std::array<std::tuple<int,const char*,const char*>,9> advanced={{{25120,"OOB · внеполосные данные","3+s"},{25121,"DisOOB · порядок + OOB","3+s"},{25122,"Fake · экспериментально Windows","-1"},{25123,"TTL поддельного пакета · 1–64","8"},{25124,"Поддельный SNI","example.com"},{25125,"Протокол: t (HTTPS), h (HTTP), t,h","t,h"},{25126,"HTTP: h регистр Host, d домен, r пробел","h,d,r"},{25127,"TLS minor · 1–255","3"},{25128,"OOB байт · один ASCII символ","a"}}};
                const int cols=w>=930?3:w>=580?2:1;const float cell=(w-(cols-1)*8)/cols;
                for(std::size_t n=0;n<advanced.size();++n){const auto& [id,title,hint]=advanced[n];float x=(n%cols)*(cell+8),by=y+(n/cols)*68;auto field_title=label(title,x,by,cell,29,12,true,true);fit_text(field_title,title);edit(id,hint,x,by+29,cell,33);}
                y+=((advanced.size()+cols-1)/cols)*68;
                label("TCP Fast Open, drop-SACK, MD5, transparent, daemon, файлы/произвольные адреса не поддерживаются этим Windows конструктором.",0,y,w,52,13,false,false,palette.muted);y+=58;
                label("Строка параметров: поддерживаемые короткие -s1+s и длинные --split 1+s. Порядок нормализуется в конструкторе; неизвестные флаги отклоняются.",0,y,w,52,13,false,false,palette.muted);y+=58;
                edit(25132,"-s1+s -r1+s",0,y,w,40);y+=46;
                button("Разобрать строку в конструктор",0,y,w,36,[&]{auto options=parse_dpi_arguments(trim(value(25132)));load_dpi_draft(options);dpi_apply_feedback="Параметры разобраны; проверьте нормализованную команду перед сохранением.";build();},false,nullptr,25133);y+=44;
                
                std::string feedback;{std::lock_guard lock(dpi_mutex);feedback=dpi_feedback;}if(dpi_scanning)feedback=dpi_job_ticket.stop_requested()?"Остановка проверки; итог не опубликован.":"Проверка выполняется; итог ещё не опубликован.";if(!feedback.empty()){auto receipt=label(feedback,0,y,w,64,13,false,false,palette.muted);SetWindowLongPtrW(receipt,GWLP_ID,25890);y+=70;}
                if(store)try{auto raw=store->get("dpi-options-history-v1");if(!raw.empty()){auto history=Json::parse(raw);if(history.is_array()){
                    label("Последние сохранённые варианты",0,y,w,32,16,true);y+=38;std::size_t count=0;
                    for(const auto& item:history){if(++count>8)break;if(!item.is_object()||!item.value("custom",false))continue;DpiOptions options=dpi_options_from_json(item);auto args=utf8(dpi_arguments(options));button("Загрузить"+args,0,y,w,36,[&,options]{load_dpi_draft(options);build();});y+=44;}
                }}}catch(...){}
            }else{
            for(const auto& [strategy,name]:dpi_strategies()){tile(name,"Ручной профиль · доступность проверяется отдельно",0,y,w,58,[this,strategy]{select_dpi_strategy(strategy);},!dpi_custom&&dpi_strategy==strategy);y+=66;}
            }
            if(!dpi_constructor){button("Применить и перезапустить",0,y,w,38,[&]{apply_dpi_selection();},true,nullptr,25075);y+=46;}
            label("Сохранение не меняет активный шлюз. Применение отдельно; только поддерживаемые Windows профили.",0,y,w,60,13,false,false,palette.muted);return y+68;
        }
        return dpi_start_dashboard(w);
    }
    std::string gateway_status() const {
        switch(gateway_phase){
        case GatewayPhase::off:return "Выключен";
        case GatewayPhase::starting:return gateway.native_socks_active()?"Запуск нативного SOCKS5…":"Запуск сетевого ядра…";
        case GatewayPhase::listening:return std::string(gateway.native_socks_active()?"Нативный SOCKS5 TCP":"Локальный SOCKS5")+" · 127.0.0.1:"+std::to_string(gateway.port())+" · слушатель подтверждён";
        case GatewayPhase::error:return "Ошибка: "+gateway.error();
        }
        return {};
    }
    void reset_gateway_health(){
        ++gateway_generation;gateway_health_auto=false;gateway_health_due=0;gateway_health_note.clear();
        if(gateway_health_worker.joinable())gateway_health_worker.request_stop();
    }
    void start_gateway_health(){
        if(gateway_health_busy||gateway_phase!=GatewayPhase::listening)return;
        std::optional<GatewayProbeBinding> binding;try{binding=gateway.probe_binding();}catch(...){binding.reset();}if(!binding){gateway_health_note="Собственный локальный слушатель не подтверждён";gateway_health_due=GetTickCount64()+60000;return;}
        if(gateway_health_worker.joinable())gateway_health_worker.join();
        gateway_health_busy=true;gateway_health_note="Проверка HTTPS через текущий SOCKS5…";auto generation=gateway_generation;auto window=hwnd;
        {std::lock_guard lock(gateway_health_mutex);gateway_health_result.reset();}
        try{gateway_health_worker=std::jthread([this,window,generation,binding=std::move(*binding)](std::stop_token stop){
            auto result=probe_gateway_binding(binding,Url::parse("https://www.gstatic.com/generate_204"),204,{},stop);
            {std::lock_guard lock(gateway_health_mutex);gateway_health_result=std::make_pair(generation,std::move(result));}
            PostMessageW(window,gateway_health_message,0,0);
        });}catch(...){gateway_health_busy=false;gateway_health_note="Не удалось запустить проверку";gateway_health_due=GetTickCount64()+60000;}
    }
    void finish_gateway_health(){
        if(gateway_health_worker.joinable())gateway_health_worker.join();gateway_health_busy=false;
        std::optional<std::pair<std::uint64_t,ProfileHealth>> result;{std::lock_guard lock(gateway_health_mutex);result=std::move(gateway_health_result);gateway_health_result.reset();}
        if(result&&result->first==gateway_generation&&gateway_phase==GatewayPhase::listening){
            const auto& health=result->second;
            gateway_health_note=health.state==ProfileHealthState::reachable?"HTTPS 204 · "+std::to_string(health.latency_ms)+" мс (подтверждено через текущий шлюз)":health.state==ProfileHealthState::cancelled?"Проверка отменена":"Контрольный HTTPS не подтверждён: "+health.detail;
            gateway_health_due=GetTickCount64()+60000;
        }
        if(root==1&&state().page=="gateway"&&IsWindowVisible(hwnd))build();
    }
    void toggle_gateway_health(){
        if(gateway_health_auto){gateway_health_auto=false;gateway_health_due=0;if(gateway_health_worker.joinable())gateway_health_worker.request_stop();build();return;}
        if(MessageBoxW(hwnd,L"Проверять текущий локальный SOCKS5 раз в 60 секунд запросом HTTPS к www.gstatic.com? Прямой обход не используется; это дополнительный сетевой трафик.",L"Контур · автопроверка",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        gateway_health_auto=true;gateway_health_due=0;start_gateway_health();build();
    }
    void refresh_gateway() {
        auto phase=gateway.poll();
        if(phase!=gateway_phase){gateway_phase=phase;if(phase==GatewayPhase::off||phase==GatewayPhase::error){reset_gateway_health();gateway_pool_count=0;}tray();if(root==1&&state().page=="gateway"&&IsWindowVisible(hwnd))build();}
        if(phase==GatewayPhase::listening&&gateway_health_auto&&!gateway_health_busy&&GetTickCount64()>=gateway_health_due){start_gateway_health();if(root==1&&state().page=="gateway"&&IsWindowVisible(hwnd))build();}
        if(phase==GatewayPhase::off||phase==GatewayPhase::error)KillTimer(hwnd,gateway_timer);
    }
    void copy_gateway() {
        if(gateway.poll()!=GatewayPhase::listening)return;
        auto value=wide(std::string(gateway.native_socks_active()?"socks5h://":"socks5://")+gateway.user()+":"+gateway.password()+"@127.0.0.1:"+std::to_string(gateway.port()));
        auto memory=GlobalAlloc(GMEM_MOVEABLE,(value.size()+1)*sizeof(wchar_t));if(!memory)throw std::runtime_error("Clipboard allocation failed");
        auto data=GlobalLock(memory);if(!data){GlobalFree(memory);throw std::runtime_error("Clipboard allocation failed");}memcpy(data,value.c_str(),(value.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);
        if(!OpenClipboard(hwnd)){GlobalFree(memory);throw std::runtime_error("Clipboard unavailable");}EmptyClipboard();
        if(!SetClipboardData(CF_UNICODETEXT,memory)){GlobalFree(memory);CloseClipboard();throw std::runtime_error("Clipboard write failed");}CloseClipboard();
        MessageBoxW(hwnd,L"Адрес локального прокси и его временные данные доступа скопированы. Удалите их из буфера обмена после использования.",L"Контур",MB_OK|MB_ICONINFORMATION);
    }
    std::string take_gateway_input(int id=target_id){
        auto field=GetDlgItem(viewport,id);if(!field)throw std::runtime_error("Поле профиля недоступно");
        int n=GetWindowTextLengthW(field);struct WipeWide{std::wstring text;~WipeWide(){if(!text.empty())SecureZeroMemory(text.data(),text.size()*sizeof(wchar_t));}} value{std::wstring(static_cast<std::size_t>(n)+1,0)};
        GetWindowTextW(field,value.text.data(),n+1);value.text.resize(n);SetWindowTextW(field,L"");
        return utf8(value.text);
    }
    void start_gateway(const GatewayProfile& profile,bool native=false){
        if(profile.protocol=="direct"&&MessageBoxW(hwnd,L"Запустить локальный прокси с прямым выходом без VPN?",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        native=native||(native_classic_relay_supported(profile)&&native_modern_core_known_unsupported(native_windows_version()));
        if(native&&!native_classic_relay_supported(profile))throw std::runtime_error("Нативный локальный режим: HTTP(S) CONNECT или SOCKS4/4a/5");
        reset_gateway_health();gateway_pool_count=0;if(native)gateway.start_native_socks(profile);else gateway.start(bundled_xray(),profile);gateway_phase=gateway.poll();
        if(gateway_phase==GatewayPhase::starting||gateway_phase==GatewayPhase::listening)SetTimer(hwnd,gateway_timer,350,nullptr);
        tray();build();
    }
    float gateway_view(float w){
        label("Локальный прокси",0,8,w,30,22,true);
        panel(0,46,w,72);auto status=label(gateway_status(),12,59,w-24,50,15,true,true,gateway_phase==GatewayPhase::listening?palette.accent:palette.text);SetWindowLongPtrW(status,GWLP_ID,268);
        label(gateway_pool_count?"Пул из "+std::to_string(gateway_pool_count)+" серверов: "+std::string(gateway_pool_score?"выбор по рейтингу.":gateway_pool_rotation?"ротация новых соединений каждые "+std::to_string(gateway_pool_rotation/60)+" мин.":"основной, затем резервы.")+" Адрес SOCKS5 и пароль не меняются.":gateway.native_socks_active()?"Нативный TCP через HTTP(S) CONNECT / SOCKS4/4a/5. SOCKS4 разрешает имена локально; UDP и системный VPN не используются.":"Подключает только клиентов с явно указанным SOCKS5. Это не системный VPN и не маршрут по приложениям.",0,130,w,64,14,false,false,palette.muted);
        const bool active=gateway_phase==GatewayPhase::listening||gateway_phase==GatewayPhase::starting;
        if(!active){
            label("Профиль: SOCKS5, HTTP/HTTPS, VLESS, VMess TLS, Trojan TLS, Shadowsocks, HY2, WireGuard, TUIC, AnyTLS, SOCKS4/4a или direct",0,198,w,45,14,true);
            auto field=widget(L"EDIT","direct",target_id,0,246,w,36,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD);
            input=field;SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);
            SendMessageW(field,EM_SETLIMITTEXT,4096,0);SendMessageW(field,EM_SETPASSWORDCHAR,L'●',0);
            SendMessageW(field,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"direct или ссылка профиля"));
            float half=(w-8)*0.5f;
            button("Запустить прокси",0,294,half,36,[&]{auto raw=take_gateway_input();start_gateway(GatewayProfile::parse(raw));},true);
            button("Сохранить профиль",half+8,294,half,36,[&]{
                std::string raw;
                try {
                    if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно");
                    raw=take_gateway_input();bool added=save_profile(*store,raw);
                    profile_feedback=added?"Профиль сохранён":"Профиль уже сохранён";
                }catch(const std::exception& e){profile_feedback=std::string("Ошибка сохранения: ")+e.what();}
                if(!raw.empty())SecureZeroMemory(raw.data(),raw.size());build();
            });
            auto note=label(profile_feedback.empty()?"Ключи защищены учётной записью Windows. На другом ПК потребуется повторный импорт.":profile_feedback,0,340,w,60,14,true,false,profile_feedback.empty()?palette.muted:palette.accent);SetWindowLongPtrW(note,GWLP_ID,269);
            button("Импорт подписок",0,407,w,36,[&]{push("gateway-import");},true);
            button("Автозамена локального прокси",0,453,w,36,[&]{push("gateway-pool");},false,nullptr,4681);
            button("Нативный прокси (HTTP(S)/SOCKS, без Xray)",0,497,w,36,[&]{auto raw=take_gateway_input();start_gateway(GatewayProfile::parse(raw),true);},false,nullptr,5291);
            label("Сохранённые серверы",0,541,w,28,18,true);float y=578;
            if(!store){label("Хранилище недоступно.",0,y,w,36,14);return y+46;}
            try{
                auto profiles=saved_profiles(*store);
                if(profiles.empty()){label("Сохранённых профилей пока нет.",0,y,w,42,14,false,false,palette.muted);return y+52;}
                for(std::size_t i=0;i<profiles.size();++i){
                    const auto& p=profiles[i];panel(0,y,w,89);
                    label(p.protocol+" · "+p.host+":"+std::to_string(p.port),10,y+5,w-20,35,14,true,true);
                    button("Подключить",10,y+44,(w-30)*0.55f,34,[this,i]{start_gateway(load_profile(*store,i));},true);
                    button("Удалить",20+(w-30)*0.55f,y+44,(w-30)*0.45f,34,[this,id=p.id]{delete_saved_server(id);});y+=98;
                }
            }catch(const std::exception& e){label(e.what(),0,y,w,72,14,false,false,palette.muted);y+=80;}
            return y+12;
        }
        button("Остановить",0,198,w,38,[&]{reset_gateway_health();gateway_pool_count=0;gateway.stop();gateway_phase=GatewayPhase::off;KillTimer(hwnd,gateway_timer);tray();build();},true);
        if(gateway_phase==GatewayPhase::listening){
            button("Копировать адрес и пароль",0,246,w,38,[&]{copy_gateway();});
            button(gateway_health_busy?"Отменить проверку":"Проверить текущий прокси",0,294,w,38,[&]{if(gateway_health_busy){if(gateway_health_worker.joinable())gateway_health_worker.request_stop();}else start_gateway_health();build();},true,nullptr,4678);
            button(gateway_health_auto?"Автопроверка: включена":"Автопроверка: выключена",0,342,w,38,[&]{toggle_gateway_health();},gateway_health_auto,nullptr,4679);
            auto text=label(gateway_health_note.empty()?"Контрольный HTTPS: www.gstatic.com · HTTP 204. Пока не проверено.":gateway_health_note,0,390,w,72,14,false,false,palette.muted);SetWindowLongPtrW(text,GWLP_ID,4680);
            label("Проверка выполняется через этот же SOCKS5 с текущими временными данными доступа. Не проверяет остальные сайты и не подменяет системный VPN.",0,468,w,70,13,false,false,palette.muted);if(gateway_pool_count&&gateway_pool_score){button("Рейтинг серверов",0,548,w,38,[this]{push("gateway-rating");},true);return 596;}return 548;
        }
        label("Состояние слушателя не означает подтверждённый доступ к внешним сайтам.",0,298,w,55,13,false,false,palette.muted);return 365;
    }
    float gateway_rating_view(float w){
        label("Рейтинг серверов · 0–100",0,8,w,40,22,true);
        label("40% успешность, 20% задержка, 30% стабильность, 10% HTTPS; доверие растёт после пяти проб. Каждый сервер проверяется отдельно, не через резерв. Лидер по рейтингу не равен подтверждённому фактическому выходу каждого потока.",0,54,w,110,14,false,false,palette.muted);
        button("Обновить рейтинг",0,174,w,38,[this]{build();});auto snapshot=gateway.rating_snapshot();float y=220;
        if(!snapshot){label("Активной рейтинговой сессии нет.",0,y,w,38);return y+48;}
        std::vector<std::string> ids{gateway_pool_primary};ids.insert(ids.end(),gateway_pool_reserves.begin(),gateway_pool_reserves.end());
        label(snapshot->preferred&&*snapshot->preferred<ids.size()?"Предпочтительный сервер: "+selected_server_label(ids[*snapshot->preferred]):"Нет подтверждённого предпочтительного сервера. Новые соединения ожидают проверку.",0,y,w,62,15,true);y+=70;
        for(std::size_t n=0;n<snapshot->ratings.size()&&n<ids.size();++n){const auto& stats=snapshot->ratings[n];panel(0,y,w,89);label(selected_server_label(ids[n]),8,y+5,w-16,30,14,true,true);
            auto text="Рейтинг "+std::to_string(stats.score(snapshot->now_ms))+" · "+std::to_string(stats.successes)+"/"+std::to_string(stats.checks)+" · "+(stats.median()>=0?std::to_string(stats.median())+" мс":"нет замеров")+" · "+(stats.eligible(snapshot->now_ms,180000)?"проверен":"не подтверждён");
            label(text,8,y+37,w-16,46,14,false,true);y+=97;}
        return y+12;
    }
    void load_gateway_pool(){
        if(gateway_pool_loaded)return;gateway_pool_loaded=true;if(!store)return;
        try{auto raw=store->get("gateway-pool-v1");if(raw.empty()||raw.size()>8192)return;auto doc=Json::parse(raw);
            auto primary=doc.at("primary").get<std::string>();auto reserves=doc.at("reserves").get<std::vector<std::string>>();if(primary.size()>128||reserves.size()>16||std::any_of(reserves.begin(),reserves.end(),[](const auto& id){return id.size()>128;}))return;
            gateway_pool_primary=std::move(primary);gateway_pool_reserves=std::move(reserves);auto rotation=doc.value("rotation_seconds",0u);if(rotation==60||rotation==300||rotation==600||rotation==900||rotation==1800||rotation==3600)gateway_pool_rotation=rotation;gateway_pool_score=doc.value("score_best",false);if(gateway_pool_score)gateway_pool_rotation=0;
        }catch(...){}
    }
    void start_gateway_pool(){
        if(gateway_phase==GatewayPhase::starting||gateway_phase==GatewayPhase::listening||!store||store->readonly())return;
        if(gateway_pool_primary.empty()||gateway_pool_reserves.empty())throw std::runtime_error("Выберите основной сервер и хотя бы один резерв");
        std::vector<GatewayProfile> profiles;profiles.push_back(load_profile_by_id(*store,gateway_pool_primary));for(const auto& id:gateway_pool_reserves)profiles.push_back(load_profile_by_id(*store,id));
        if(std::any_of(profiles.begin(),profiles.end(),[](const auto& profile){return profile.protocol=="direct";}))throw std::runtime_error("Прямой выход запрещён в пуле");
        auto question=gateway_pool_score?L"Рейтинг вычисляется по успешным независимым HTTPS-пробам, задержке и стабильности. Новые TCP-соединения используют подтверждённый участник пула, если он недоступен, применяется проверенный резерв. Без рабочих выходов связь блокируется. Старые соединения не переносятся. Запустить?":gateway_pool_rotation?L"Новые TCP-соединения используют следующий предпочтительный сервер по таймеру. Недоступный выход заменяется проверенным резервом. Уже открытые соединения не переносятся. Один адрес SOCKS5 и пароль сохраняются. Проверка выбранных серверов через HTTPS каждые 30 секунд. Запустить?":L"Адрес SOCKS5 и пароль сохраняются до остановки. Каждый выбранный сервер проверяется через HTTPS примерно раз в 30 секунд. Если основной недоступен, новые соединения пойдут через проверенный резерв; без рабочих серверов связь блокируется. Уже открытое соединение при отказе не переносится. Запустить?";
        if(MessageBoxW(hwnd,question,L"Контур · пул серверов",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        store->set("gateway-pool-v1",Json{{"primary",gateway_pool_primary},{"reserves",gateway_pool_reserves},{"rotation_seconds",gateway_pool_rotation},{"score_best",gateway_pool_score}}.dump());
        reset_gateway_health();gateway_pool_count=profiles.size();gateway.start_pool(bundled_xray(),std::move(profiles),gateway_pool_rotation,gateway_pool_score);gateway_phase=gateway.poll();
        if(gateway_phase==GatewayPhase::starting||gateway_phase==GatewayPhase::listening)SetTimer(hwnd,gateway_timer,350,nullptr);else gateway_pool_count=0;
        tray();back();
    }
    float gateway_pool_view(float w){
        load_gateway_pool();float y=8;
        label("Автозамена локального прокси",0,y,w,42,22,true);y+=50;
        label("Один SOCKS5 для всех выбранных серверов. Автозамена, рейтинг или ротация новых TCP-соединений по интервалу. Прямого выхода нет. Старые соединения не переносятся.",0,y,w,95,14,false,false,palette.muted);y+=103;
        auto mode_label=label("Режим: "+std::string(gateway_pool_score?"Лучший по рейтингу":gateway_pool_rotation?"Ротация по таймеру · "+std::to_string(gateway_pool_rotation/60)+" мин":"Основной → резервы"),0,y,w,32,15,true);SetWindowLongPtrW(mode_label,GWLP_ID,4986);y+=38;
        const std::array<std::pair<unsigned,std::string>,6> periods{{{0,"Автозамена"},{60,"1 мин"},{300,"5 мин"},{900,"15 мин"},{1800,"30 мин"},{3600,"60 мин"}}};
        const auto cell=(w-16)/3;for(std::size_t n=0;n<periods.size();++n){auto [seconds,title]=periods[n];button(title,(cell+8)*static_cast<float>(n%3),y+42*static_cast<float>(n/3),cell,36,[this,seconds]{gateway_pool_score=false;gateway_pool_rotation=seconds;build();},!gateway_pool_score&&gateway_pool_rotation==seconds,nullptr,4980+static_cast<int>(n));}y+=90;button("10 мин",0,y,cell,36,[this]{gateway_pool_score=false;gateway_pool_rotation=600;build();},!gateway_pool_score&&gateway_pool_rotation==600,nullptr,4988);button("Рейтинг",cell+8,y,2*cell+8,36,[this]{gateway_pool_score=true;gateway_pool_rotation=0;build();},gateway_pool_score,nullptr,4987);y+=46;
        if(!store){label("Хранилище недоступно.",0,y,w,40,14);return y+44;}
        auto profiles=saved_profiles(*store);profiles.erase(std::remove_if(profiles.begin(),profiles.end(),[](const auto& p){return p.protocol=="direct";}),profiles.end());
        auto exists=[&](const std::string& id){return std::any_of(profiles.begin(),profiles.end(),[&](const auto& p){return p.id==id;});};
        if(!exists(gateway_pool_primary))gateway_pool_primary.clear();
        std::set<std::string> unique_ids;gateway_pool_reserves.erase(std::remove_if(gateway_pool_reserves.begin(),gateway_pool_reserves.end(),[&](const auto& id){return !exists(id)||id==gateway_pool_primary||!unique_ids.insert(id).second;}),gateway_pool_reserves.end());
        label("Основной: "+selected_server_label(gateway_pool_primary)+" · резервов "+std::to_string(gateway_pool_reserves.size())+"/16",0,y,w,56,15,true);y+=64;
        button("Запустить пул",0,y,w,40,[&]{start_gateway_pool();},true,nullptr,4682);if(auto ctl=GetDlgItem(viewport,4682))EnableWindow(ctl,!gateway_pool_primary.empty()&&!gateway_pool_reserves.empty());y+=48;
        edit(extra_id,"Протокол или адрес сервера",0,y,w-86,38);button("Найти",w-78,y,78,38,[&]{gateway_pool_filter=trim(value(extra_id));gateway_pool_page=0;build();});y+=46;
        if(!gateway_pool_filter.empty()){auto fold=[](std::string text){auto q=wide(text);if(!q.empty())CharLowerBuffW(q.data(),static_cast<DWORD>(q.size()));return q;};auto q=fold(gateway_pool_filter);profiles.erase(std::remove_if(profiles.begin(),profiles.end(),[&](const auto& p){return fold(p.protocol+" "+p.host+":"+std::to_string(p.port)).find(q)==std::wstring::npos;}),profiles.end());}
        auto pages=std::max<std::size_t>(1,(profiles.size()+19)/20);gateway_pool_page=std::min(gateway_pool_page,pages-1);label("Серверов: "+std::to_string(profiles.size())+" · страница "+std::to_string(gateway_pool_page+1)+"/"+std::to_string(pages),0,y,w,27,13);y+=32;
        for(std::size_t n=gateway_pool_page*20;n<std::min(profiles.size(),(gateway_pool_page+1)*20);++n){const auto& p=profiles[n];
            auto id=p.id;bool primary=id==gateway_pool_primary,reserve=std::find(gateway_pool_reserves.begin(),gateway_pool_reserves.end(),id)!=gateway_pool_reserves.end();
            panel(0,y,w,76);label(p.protocol+" · "+p.host+":"+std::to_string(p.port),10,y+6,w-20,29,14,true,true);
            auto half=(w-30)/2;button(primary?"✓ Основной":"Основной",10,y+38,half,32,[this,id]{gateway_pool_primary=id;auto& r=gateway_pool_reserves;r.erase(std::remove(r.begin(),r.end(),id),r.end());build();},primary,nullptr,4700+2*static_cast<int>(n%20));
            button(reserve?"✓ Резерв":"Резерв",20+half,y+38,half,32,[this,id]{if(id==gateway_pool_primary)return;auto& r=gateway_pool_reserves;auto it=std::find(r.begin(),r.end(),id);if(it!=r.end())r.erase(it);else if(r.size()<16)r.push_back(id);build();},reserve,nullptr,4701+2*static_cast<int>(n%20));y+=84;
        }
        if(profiles.empty()){label("Нет подходящих серверов. Импортируйте или измените поиск.",0,y,w,45,14);y+=52;}auto half=(w-8)/2;if(gateway_pool_page>0)button("Назад",0,y,half,36,[&]{--gateway_pool_page;build();});if(gateway_pool_page+1<pages)button("Далее",half+8,y,half,36,[&]{++gateway_pool_page;build();});return y+46;
    }
    void apply_subscription(const SubscriptionPlan& plan){
        if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно");
        auto receipt=import_profiles(*store,plan);
        subscription_feedback="Добавлено: "+std::to_string(receipt.added)+" · Дубли: "+std::to_string(receipt.duplicates)+" · Отклонено: "+std::to_string(receipt.invalid);
        if(!receipt.added)subscription_feedback+=". Новых поддерживаемых профилей нет.";
    }
    void start_subscription(){
        if(subscription_running)return;
        if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно");
        if(subscription_worker.joinable())subscription_worker.join();
        auto url=take_gateway_input();subscription_running=true;subscription_feedback="Загрузка HTTPS…";subscription_error.clear();subscription_ready.reset();
        auto window=hwnd;
        subscription_worker=std::jthread([this,window,url=std::move(url)](std::stop_token stop) mutable {
            try {
                auto plan=download_subscription(url,stop);
                if(stop.stop_requested())subscription_error="Загрузка отменена";else subscription_ready=std::move(plan);
            }catch(const std::exception& e){subscription_error=e.what();}
            if(!url.empty())SecureZeroMemory(url.data(),url.size());
            PostMessageW(window,subscription_message,0,0);
        });
        build();
    }
    void finish_subscription(){
        if(subscription_worker.joinable())subscription_worker.join();
        subscription_running=false;
        try{
            if(subscription_ready){if(subscription_worker.get_stop_token().stop_requested())subscription_feedback="Загрузка отменена";else apply_subscription(*subscription_ready);}
            else subscription_feedback=subscription_error.empty()?"Загрузка не завершена":subscription_error;
        }catch(const std::exception& e){subscription_feedback=e.what();}
        subscription_ready.reset();subscription_error.clear();
        if(root==1&&state().page=="gateway-import")build();
    }
    void import_profile_file(){
        auto path=file_dialog(false,L"Профили WireGuard и списки\0*.conf;*.txt\0\0",nullptr);if(path.empty())return;
        std::string raw;
        try{
            std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Не удалось открыть файл");
            raw.resize(1024*1024+1);in.read(raw.data(),static_cast<std::streamsize>(raw.size()));auto n=in.gcount();
            if(in.bad()||n<0||n>1024*1024)throw std::runtime_error("Файл превышает 1 МБ или не читается");
            raw.resize(static_cast<std::size_t>(n));apply_subscription(parse_subscription(raw));
        }catch(const std::exception& e){subscription_feedback=e.what();}
        if(!raw.empty())SecureZeroMemory(raw.data(),raw.size());build();
    }
    bool qr_page_visible()const{return root>=0&&static_cast<std::size_t>(root)<roots.size()&&roots[static_cast<std::size_t>(root)].page=="qr-scan"&&hwnd&&IsWindowVisible(hwnd)&&!IsIconic(hwnd);}
    void clear_visible_qr_result()noexcept{++qr_result_generation;clear_qr_result(qr_result);}
    void qr_camera_clear_devices()noexcept{
        qr_camera_devices.clear();qr_camera_selected.reset();qr_camera_page=0;
        if(viewport){for(int id=26010;id<=26013;++id)if(auto ctl=GetDlgItem(viewport,id)){SetWindowTextW(ctl,L"");EnableWindow(ctl,FALSE);}
            if(auto ctl=GetDlgItem(viewport,26004))SetWindowTextW(ctl,L"Камера не выбрана");}
    }
    void qr_camera_clear_frame()noexcept{
        qr_camera_preview.reset();if(viewport)if(auto ctl=GetDlgItem(viewport,26005)){ShowWindow(ctl,SW_HIDE);InvalidateRect(ctl,nullptr,FALSE);}
    }
    void qr_camera_cancel(bool leaving){
        const bool was_scan=qr_camera_session&&!qr_camera_listing;
        qr_camera_gate.cancel();if(qr_camera_session)qr_camera_session->cancel();
        qr_camera_clear_frame();qr_camera_clear_devices();if(leaving||was_scan)clear_visible_qr_result();
        if(qr_camera_gate.blocked())qr_camera_note="Завершение локальной камеры не подтверждено. Новый запуск заблокирован до закрытия приложения.";
        else if(qr_camera_session)qr_camera_note="Остановка локального модуля…";
        else if(leaving)qr_camera_note.clear();
    }
    void qr_leave(){if(qr_busy){qr_discard=true;qr_worker.request_stop();}qr_camera_cancel(true);qr_note.clear();}
    void qr_camera_status(std::string text){if(qr_camera_note==text)return;qr_camera_note=std::move(text);if(qr_page_visible())if(auto ctl=GetDlgItem(viewport,26003)){SetWindowTextW(ctl,wide(qr_camera_note).c_str());InvalidateRect(ctl,nullptr,FALSE);}}
    std::string qr_camera_status_text()const{return qr_camera_note.empty()?"Камера выключена. Список устройств по запросу.":qr_camera_note;}
    void qr_camera_launch(bool listing){
        if(!qr_page_visible()||qr_busy||qr_camera_session||qr_camera_gate.blocked())return;
        if(!listing&&(!qr_camera_selected||*qr_camera_selected>=qr_camera_devices.size()))return;
        auto ticket=qr_camera_gate.begin(true);if(!ticket)return;
        qr_camera_ticket=*ticket;qr_camera_listing=listing;qr_camera_clear_frame();
        if(!SetTimer(hwnd,qr_camera_timer,100,nullptr)){qr_camera_gate.finish(*ticket,false,true);qr_camera_ticket=0;qr_camera_listing=false;qr_camera_note="Локальный QR-модуль не запущен: таймер недоступен.";build();return;}
        try{
            if(listing){qr_camera_clear_devices();qr_camera_session.emplace(QrHostSession::enumerate());qr_camera_note="Чтение списка видеоустройств Windows…";}
            else{
                // Take only the exact explicitly selected identity, never a name or guessed first device.
                const auto index=*qr_camera_selected;std::wstring id=qr_camera_devices[index].id;struct Clear{std::wstring& id;~Clear(){wipe_qr_device_text(id);}} clear{id};
                qr_camera_clear_devices();clear_visible_qr_result();qr_note.clear();
                qr_camera_session.emplace(QrHostSession::scan(id));qr_camera_note="Запуск выбранной камеры · ожидание кадров…";
            }
        }catch(...){qr_camera_gate.finish(*ticket,false,true);qr_camera_ticket=0;qr_camera_listing=false;qr_camera_session.reset();KillTimer(hwnd,qr_camera_timer);qr_camera_note="Локальный QR-модуль не запущен."; }
        build();
    }
    void qr_camera_tick(){
        if(!qr_camera_session){KillTimer(hwnd,qr_camera_timer);return;}
        const bool visible=qr_page_visible();
        if(!visible&&qr_camera_gate.accepts(qr_camera_ticket,true))qr_camera_cancel(true);
        const auto snapshot=qr_camera_session->snapshot();
        if(!snapshot.finished){
            if(qr_camera_gate.accepts(qr_camera_ticket,visible)&&!qr_camera_listing){
                if(auto frame=qr_camera_session->take_preview()){
                    if(!qr_camera_gate.accepts(qr_camera_ticket,qr_page_visible()))return;
                    qr_camera_preview=std::move(*frame);qr_camera_status("Кадры получены · распознавание только в памяти.");
                    if(auto ctl=GetDlgItem(viewport,26005)){ShowWindow(ctl,SW_SHOW);InvalidateRect(ctl,nullptr,FALSE);}
                }
            }return;
        }
        const auto ticket=qr_camera_ticket;const bool accepted=qr_camera_gate.finish(ticket,visible,snapshot.cleanup_confirmed);qr_camera_clear_frame();
        if(!snapshot.cleanup_confirmed){
            qr_camera_session->cancel();qr_camera_clear_devices();clear_visible_qr_result();
            qr_camera_note="Завершение локальной камеры не подтверждено. Новый запуск заблокирован до закрытия приложения.";
            KillTimer(hwnd,qr_camera_timer);if(visible)build();return; // retain blocked owner, never retry
        }
        if(accepted){
            if(qr_camera_listing){
                qr_camera_clear_devices();
                if(snapshot.phase==QrHostPhase::completed){qr_camera_devices=qr_camera_session->take_devices();qr_camera_note=qr_camera_devices.empty()?"Локальные камеры не найдены.":"Найдено камер: "+std::to_string(qr_camera_devices.size())+" · ничего не запущено. Выберите камеру.";}
                else if(snapshot.phase==QrHostPhase::empty)qr_camera_note="Локальные камеры не найдены.";
                else if(snapshot.phase==QrHostPhase::unavailable)qr_camera_note="Список камер недоступен: Media Foundation или доступ Windows.";
                else qr_camera_note="Не удалось подтвердить список камер. Камера не запускалась.";
            }else{
                qr_camera_clear_devices();clear_visible_qr_result();
                if(snapshot.phase==QrHostPhase::completed){qr_result=qr_camera_session->take_result();if(!qr_result.hits.empty()){qr_note="Найдено: "+std::to_string(qr_result.hits.size())+" · пропущено: "+std::to_string(qr_result.skipped);qr_camera_note="Код распознан. Локальный сеанс завершён.";}else qr_camera_note="Результат камеры не подтверждён.";}
                else if(snapshot.phase==QrHostPhase::empty)qr_camera_note="Код не найден. Локальный сеанс завершён.";
                else if(snapshot.phase==QrHostPhase::unavailable)qr_camera_note="Камера недоступна: разрешение Windows, устройство занято или формат не поддерживается.";
                else qr_camera_note="Проверка камеры не завершена.";
            }
        }else{qr_camera_clear_devices();qr_camera_note=visible?"Локальный модуль остановлен.":"Камера выключена.";}
        qr_camera_session.reset();qr_camera_ticket=0;qr_camera_listing=false;KillTimer(hwnd,qr_camera_timer);if(visible)build();
    }
    static LRESULT CALLBACK qr_camera_preview_proc(HWND surface,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
        auto* app=reinterpret_cast<App*>(data);if(!app)return DefSubclassProc(surface,msg,wp,lp);
        if(msg==WM_PAINT){PAINTSTRUCT paint{};auto dc=BeginPaint(surface,&paint);RECT client{};GetClientRect(surface,&client);FillRect(dc,&client,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            try{if(app->qr_page_visible()&&app->qr_camera_gate.accepts(app->qr_camera_ticket,true)&&app->qr_camera_preview){const auto& f=*app->qr_camera_preview;
                if(f.width&&f.height&&f.width<=1280&&f.height<=720&&f.luminance.size()==static_cast<std::size_t>(f.width)*f.height&&client.right>0&&client.bottom>0){
                    auto dw=client.right,dh=static_cast<LONG>(std::int64_t(dw)*f.height/f.width);if(dh>client.bottom){dh=client.bottom;dw=static_cast<LONG>(std::int64_t(dh)*f.width/f.height);}
                    if(dw>0&&dh>0){
                        struct GrayBitmap{BITMAPINFOHEADER header;RGBQUAD colors[256];} bitmap{};bitmap.header.biSize=sizeof(BITMAPINFOHEADER);bitmap.header.biWidth=static_cast<LONG>(f.width);bitmap.header.biHeight=-static_cast<LONG>(f.height);bitmap.header.biPlanes=1;bitmap.header.biBitCount=8;bitmap.header.biCompression=BI_RGB;bitmap.header.biClrUsed=256;
                        for(unsigned n=0;n<256;++n)bitmap.colors[n]={static_cast<BYTE>(n),static_cast<BYTE>(n),static_cast<BYTE>(n),0};
                        const std::size_t stride=(f.width+3u)&~3u;std::vector<std::uint8_t> padded;struct Clear{std::vector<std::uint8_t>& bytes;~Clear(){if(!bytes.empty())SecureZeroMemory(bytes.data(),bytes.size());}} clear{padded};const void* source=f.luminance.data();
                        if(stride!=f.width){padded.resize(stride*f.height);for(unsigned y=0;y<f.height;++y)std::copy_n(f.luminance.data()+static_cast<std::size_t>(y)*f.width,f.width,padded.data()+y*stride);source=padded.data();}
                        SetStretchBltMode(dc,COLORONCOLOR);StretchDIBits(dc,(client.right-dw)/2,(client.bottom-dh)/2,dw,dh,0,0,f.width,f.height,source,reinterpret_cast<BITMAPINFO*>(&bitmap),DIB_RGB_COLORS,SRCCOPY);
                    }
                }
            }}catch(...){}EndPaint(surface,&paint);return 0;}
        if(msg==WM_ERASEBKGND)return 1;return DefSubclassProc(surface,msg,wp,lp);
    }
    std::string qr_camera_device_caption(std::size_t n)const{
        const auto generic="Камера "+std::to_string(n+1);if(n>=qr_camera_devices.size())return generic;
        const auto& device=qr_camera_devices[n];if(device.label.empty()||device.label.find(device.id)!=std::wstring::npos)return generic+" · видеоустройство Windows";
        std::wstring name;struct Clear{std::wstring& name;~Clear(){wipe_qr_device_text(name);}} clear{name};name.reserve(std::min<std::size_t>(device.label.size(),96));
        for(wchar_t ch:device.label){if(name.size()>=96)break;if(ch<32||ch==127||(ch>=0x202a&&ch<=0x202e)||(ch>=0x2066&&ch<=0x2069))name+=L' ';else name+=ch;}
        try{return generic+" · "+utf8(name);}catch(...){return generic+" · видеоустройство Windows";}
    }
    void start_qr(){
        if(qr_busy||(qr_camera_session&&!qr_camera_gate.blocked())||!qr_page_visible())return;
        auto path=file_dialog(false,L"Изображения PNG/JPEG/BMP\0*.png;*.jpg;*.jpeg;*.bmp\0\0",nullptr);if(path.empty()||!qr_page_visible())return;
        if(qr_worker.joinable())qr_worker.join();clear_visible_qr_result();clear_qr_result(qr_pending_result);qr_pending_note.clear();qr_discard=false;qr_busy=true;qr_note="Распознавание изображения…";
        auto window=hwnd;qr_worker=std::jthread([this,window,path=std::move(path)](std::stop_token stop){
            try{qr_pending_result=scan_qr_image(path,stop);}
            catch(const std::exception&){qr_pending_note=stop.stop_requested()?"Распознавание отменено":"Изображение не прочитано: повреждение, формат, размер или недоступность файла";}
            PostMessageW(window,qr_message,0,0);
        });build();
    }
    void finish_qr(){
        if(qr_worker.joinable())qr_worker.join();qr_busy=false;
        if(qr_discard||!qr_page_visible()){clear_qr_result(qr_pending_result);qr_note.clear();}
        else{clear_visible_qr_result();qr_result=std::move(qr_pending_result);qr_note=qr_pending_note.empty()?("Найдено: "+std::to_string(qr_result.hits.size())+" · пропущено: "+std::to_string(qr_result.skipped)):qr_pending_note;}
        qr_discard=false;qr_pending_note.clear();if(qr_page_visible())build();
    }
    bool qr_result_current(std::uint64_t generation,std::size_t n)const{return qr_page_visible()&&generation==qr_result_generation&&n<qr_result.hits.size();}
    void copy_qr(std::size_t n){
        const auto generation=qr_result_generation;if(!qr_result_current(generation,n))return;
        if(MessageBoxW(hwnd,L"Код может содержать пароль или ключ. Скопировать в системный буфер обмена?",L"Контур · QR",MB_YESNO|MB_ICONQUESTION)!=IDYES||!qr_result_current(generation,n))return;
        auto value=wide(qr_result.hits[n].text);struct Wipe{std::wstring& value;~Wipe(){wipe_qr_device_text(value);}} wipe{value};auto memory=GlobalAlloc(GMEM_MOVEABLE,(value.size()+1)*sizeof(wchar_t));
        if(!memory)throw std::runtime_error("Буфер обмена недоступен");
        struct Memory{HGLOBAL h;~Memory(){if(h){if(auto p=GlobalLock(h)){SecureZeroMemory(p,GlobalSize(h));GlobalUnlock(h);}GlobalFree(h);}}} owned{memory};
        auto data=GlobalLock(memory);if(!data)throw std::runtime_error("Буфер обмена недоступен");memcpy(data,value.c_str(),(value.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);
        if(!OpenClipboard(hwnd))throw std::runtime_error("Буфер обмена недоступен");struct Clipboard{~Clipboard(){CloseClipboard();}} clipboard;
        if(!EmptyClipboard()||!SetClipboardData(CF_UNICODETEXT,memory))throw std::runtime_error("Буфер обмена недоступен");owned.h=nullptr;
    }
    void import_qr(std::size_t n){
        const auto generation=qr_result_generation;if(!qr_result_current(generation,n))return;
        auto plan=parse_subscription(qr_result.hits[n].text);struct Wipe{SubscriptionPlan& plan;~Wipe(){for(auto& uri:plan.uris)if(!uri.empty())SecureZeroMemory(uri.data(),uri.size());}} wipe{plan};
        if(plan.uris.empty()){qr_note="Код не содержит поддерживаемого серверного профиля. Ссылку подписки можно скопировать и импортировать отдельно.";build();return;}
        if(MessageBoxW(hwnd,L"Добавить распознанные серверные профили в защищённое хранилище? Соединение и внешний запрос не запускаются.",L"Контур · импорт QR",MB_YESNO|MB_ICONQUESTION)!=IDYES||!qr_result_current(generation,n))return;
        apply_subscription(plan);qr_note=subscription_feedback;build();
    }
    float qr_view(float w){
        label("QR · распознавание",0,8,w,36,22,true);
        label("QR, Data Matrix, Aztec из локального изображения или камеры. Без записи, отправки и автоматического открытия ссылок. Код может содержать ключ доступа.",0,52,w,82,14,false,false,palette.muted);
        const float half=(w-8)/2;float y=142;const bool camera_pending=qr_camera_session&&!qr_camera_gate.blocked();
        if(qr_busy)button("Отменить изображение",0,y,half,38,[&]{qr_discard=true;qr_worker.request_stop();});
        else{auto file=button("Выбрать изображение",0,y,half,38,[&]{start_qr();},true,nullptr,4921);EnableWindow(file,!camera_pending);}
        auto list=button("Список камер",half+8,y,half,38,[&]{qr_camera_launch(true);},false,nullptr,26000);EnableWindow(list,!qr_busy&&!qr_camera_session&&!qr_camera_gate.blocked());y+=44;
        auto status=label(qr_note.empty()?"Выберите изображение с кодом.":qr_note,0,y,w,48,14,true,false,palette.accent);SetWindowLongPtrW(status,GWLP_ID,4922);y+=55;
        for(std::size_t n=0;n<qr_result.hits.size();++n){
            const auto& hit=qr_result.hits[n];label(hit.format+" · "+std::to_string(hit.text.size())+" байт · скрыто",0,y,w,30,15,true);y+=35;
            button("Копировать",0,y,half,36,[&,n]{copy_qr(n);});
            button("Импорт сервера",half+8,y,half,36,[&,n]{import_qr(n);});y+=48;
        }
        if(!qr_result.hits.empty()){button("Очистить результат",0,y,w,36,[&]{clear_visible_qr_result();qr_note="Результат очищен";build();},false,nullptr,4923);y+=44;}
        section_heading("Локальная камера",0,y,w);y+=32;
        auto start=button("Начать сканирование",0,y,half,36,[&]{qr_camera_launch(false);},true,nullptr,26001);EnableWindow(start,!qr_busy&&!qr_camera_session&&!qr_camera_gate.blocked()&&qr_camera_selected&&*qr_camera_selected<qr_camera_devices.size());
        auto stop=button("Стоп камеры",half+8,y,half,36,[&]{qr_camera_cancel(false);build();},false,nullptr,26002);EnableWindow(stop,camera_pending&&qr_camera_gate.accepts(qr_camera_ticket,true));y+=43;
        auto camera_status=label(qr_camera_status_text(),0,y,w,63,13,false,false,palette.muted);SetWindowLongPtrW(camera_status,GWLP_ID,26003);y+=69;
        auto selected=label(qr_camera_selected?"Выбрана камера №"+std::to_string(*qr_camera_selected+1):"Камера не выбрана",0,y,w,25,13,true);SetWindowLongPtrW(selected,GWLP_ID,26004);y+=30;
        if(!qr_camera_devices.empty()){
            constexpr std::size_t per_page=4;const auto pages=(qr_camera_devices.size()+per_page-1)/per_page;qr_camera_page=std::min(qr_camera_page,pages-1);
            for(std::size_t i=0;i<per_page&&qr_camera_page*per_page+i<qr_camera_devices.size();++i){const auto n=qr_camera_page*per_page+i;auto caption=qr_camera_device_caption(n);struct Clear{std::string& value;~Clear(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}} clear{caption};
                auto ctl=button(caption,0,y,w,31,[this,n]{if(!qr_camera_session&&qr_page_visible()&&n<qr_camera_devices.size()){qr_camera_selected=n;build();}},qr_camera_selected&&*qr_camera_selected==n,nullptr,26010+static_cast<int>(i));DWORD_PTR data=0;if(GetWindowSubclass(ctl,skin_proc,1,&data))reinterpret_cast<Skin*>(data)->ellipsize=true;y+=36;}
            if(pages>1){auto prev=button("Предыдущие камеры",0,y,half,31,[&]{if(qr_camera_page)--qr_camera_page;build();},false,nullptr,26006);EnableWindow(prev,qr_camera_page>0);auto next=button("Следующие камеры",half+8,y,half,31,[&]{++qr_camera_page;build();},false,nullptr,26007);EnableWindow(next,qr_camera_page+1<pages);y+=38;}
        }
        if(camera_pending&&!qr_camera_listing&&qr_camera_gate.accepts(qr_camera_ticket,true)){
            const float height=std::min(240.f,std::max(125.f,w*.42f));auto surface=widget(L"STATIC","Локальный предпросмотр камеры",26005,0,y,w,height,WS_BORDER);if(!SetWindowSubclass(surface,qr_camera_preview_proc,41,reinterpret_cast<DWORD_PTR>(this)))throw std::runtime_error("Предпросмотр камеры недоступен");y+=height+8;
        }
        return y+16;
    }
    float subscription_view(float w){
        label("Импорт подписок",0,8,w,32,22,true);
        label("HTTPS-ссылка, список строк/Base64 или WireGuard .conf. Ключи защищаются DPAPI; повторы не добавляются.",0,50,w,68,14,false,false,palette.muted);
        if(!subscription_running){
            auto field=widget(L"EDIT","",target_id,0,128,w,36,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD);
            SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(field,EM_SETLIMITTEXT,4096,0);
            SendMessageW(field,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"https://… ссылка подписки"));
            button("Скачать и импортировать",0,174,w,38,[&]{start_subscription();},true);
            label("Или вставьте содержимое",0,225,w,28,15,true);
            auto body=widget(L"EDIT","",marker_id,0,259,w,110,WS_TABSTOP|WS_BORDER|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL);
            SendMessageW(body,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(body,EM_SETLIMITTEXT,1024*1024,0);
            button("Импортировать список",0,380,w,38,[&]{
                std::string raw;
                try{raw=take_gateway_input(marker_id);apply_subscription(parse_subscription(raw));}
                catch(const std::exception& e){subscription_feedback=e.what();}
                if(!raw.empty())SecureZeroMemory(raw.data(),raw.size());build();
            },true);
            button("Импорт .conf / .txt",0,428,(w-8)/2,38,[&]{import_profile_file();});
            button("QR из файла",(w+8)/2,428,(w-8)/2,38,[&]{push("qr-scan");});
        }else{
            button("Отменить загрузку",0,128,w,40,[&]{subscription_worker.request_stop();subscription_feedback="Отмена загрузки…";build();});
        }
        auto status=label(subscription_feedback.empty()?"Подписка не запрашивается автоматически. Серверы нужно проверять отдельно перед использованием.":subscription_feedback,0,480,w,70,14,true,false,palette.accent);SetWindowLongPtrW(status,GWLP_ID,270);
        if(!subscription_running)button("К сохранённым серверам",0,559,w,38,[&]{back();});
        return 608;
    }

    static bool observed_country_matches(const std::optional<ProxyExitObservation>& observed,const std::string& filter){
        if(filter.empty())return true;
        if(!observed||observed->ip.empty())return false;
        return filter=="??"?observed->country.empty():observed->country==filter;
    }
    static bool anonymity_matches(const std::optional<ProxyExitObservation>& observed,int filter){
        return filter<0||(observed&&!observed->ip.empty()&&static_cast<int>(observed->anonymity)==filter);
    }
    float anonymity_controls(float w,float y,int& filter,bool source){
        label("Анонимность · наблюдение, не гарантия",0,y,w,28,14,true);y+=32;
        const int codes[]={-1,static_cast<int>(ProxyAnonymity::elite),static_cast<int>(ProxyAnonymity::anonymous),static_cast<int>(ProxyAnonymity::transparent),static_cast<int>(ProxyAnonymity::unknown)};
        const std::string labels[]={"Все","Elite","Anonymous","Transparent","Неизвестно"};
        auto* target=&filter;float third=(w-8)/3;
        for(int i=0;i<5;++i){const auto code=codes[i];button(labels[i],(i%3)*(third+4),y+(i/3)*36,third,31,[this,target,code,source]{*target=code;if(source)source_page=0;build();},filter==code);}
        return y+76;
    }
    void apply_country_filter(std::string& field,int input,bool source){
        auto code=trim(value(input));std::transform(code.begin(),code.end(),code.begin(),[](unsigned char ch){return static_cast<char>(std::toupper(ch));});
        if(!code.empty()&&code!="??"&&(code.size()!=2||!std::all_of(code.begin(),code.end(),[](char ch){return ch>='A'&&ch<='Z';})))throw std::runtime_error("Введите код страны (например, US), ?? или оставьте пустым");
        field=code;if(source)source_page=0;build();
    }
    float country_filter_controls(float w,float y,int input,std::string& field,bool source){
        const float half=(w-8)/2;auto* target=&field;
        label("Фильтр наблюдаемой страны: "+(field.empty()?"Все":field),0,y,w,27,14,true);y+=31;
        edit(input,"US / DE / ??",0,y,half,33,false,field);
        button("Применить",half+8,y,half,33,[this,target,input,source]{apply_country_filter(*target,input,source);},true);y+=39;
        button("Все страны",0,y,w,30,[this,target,input,source]{
            target->clear();if(source)source_page=0;
            if(auto control=GetDlgItem(viewport,input))SetWindowTextW(control,L"");state().inputs[state().page][input].clear();build();
        });return y+39;
    }
    bool confirm_exit_observation(){
        if(route_busy())return false;
        return MessageBoxW(hwnd,L"Проверить выход, страну и признаки анонимности? api.country.is / api.ipify.org увидят IP текущей сети и выбранных прокси. Через прокси отправляется тест HTTP-заголовков в httpbin.org или postman-echo.com (без TLS). IP текущей сети сравнивается только внутри Контура. Elite — результат теста, не гарантия анонимности.",L"Контур · выходной IP",MB_YESNO|MB_ICONQUESTION)==IDYES;
    }
    void check_saved_exit(std::size_t index,const std::string& expected){
        const auto still_selected=[&]{auto chosen=native_profile_action_selection("profile-scan");if(!chosen||chosen->id!=expected||!store)return false;auto saved=saved_profiles(*store);return index<saved.size()&&saved[index].id==expected;};
        if(scan_running||!still_selected()||!confirm_exit_observation()||scan_running||!still_selected())return;
        if(scan_worker.joinable())scan_worker.join();
        GatewayProfile p;
        {std::lock_guard lock(scan_mutex);if(index>=scan_rows.size()||scan_rows[index].rating_id!=expected||!scan_rows[index].health||scan_rows[index].health->state!=ProfileHealthState::reachable||!classic_proxy_protocol(scan_rows[index].profile))return;p=scan_rows[index].profile;scan_rows[index].exit.reset();}
        scan_done=false;scan_running=true;scan_exit_running=true;scan_feedback="Проверка выхода через выбранный прокси";
        scan_worker=std::jthread([this,index,p=std::move(p),window=hwnd](std::stop_token stop){
            auto reference=observe_current_reference_ip(stop);auto observation=observe_classic_identity(p,reference,stop);
            {std::lock_guard lock(scan_mutex);scan_rows[index].exit=std::move(observation);}
            scan_done=true;PostMessageW(window,scan_message,0,0);
        });build();
    }
    std::string scanner_current_network(bool fresh=false){if(route_busy()||route_recovery_required)return {};const auto now=GetTickCount64(),epoch=route_epoch.load();if(fresh||!scanner_network_checked||now-scanner_network_checked>=2000||scanner_network_epoch!=epoch){scanner_ui_network=scanner_observed_network();scanner_network_epoch=epoch;scanner_network_checked=now;}return scanner_ui_network;}
    ScannerRatingScope scanner_current_saved_scope(){try{auto target=Url::parse(values()[target_id]);auto rule=SiteRule::parse(values()[code_id],"");return {scanner_current_network(),rule.expected_code?scanner_saved_criteria(target,*rule.expected_code):std::string{}};}catch(...){return {};}}
    ScannerRatingScope scanner_current_source_scope(bool fresh=false){return {scanner_current_network(fresh),scanner_source_criteria()};}
    void invalidate_scanner_history(bool source){auto& c=source?source_history_cache:scan_history_cache;++c.generation;c.loaded=false;c.error=false;c.ratings.clear();if(c.busy)c.worker.request_stop();}
    const ScannerRatingMap& scanner_history(bool source){
        auto scope=source?scanner_current_source_scope():scanner_current_saved_scope();auto& c=source?source_history_cache:scan_history_cache;
        if(c.scope!=scope||c.dir!=directory){invalidate_scanner_history(source);c.scope=scope;c.dir=directory;}
        if(!c.loaded&&!c.busy&&scope.valid()&&store){
            // Full bounded scope snapshot runs off the UI thread; re-imported profiles can recover their own historical IDs without rescanning.
            c.busy=true;const auto generation=c.generation;const auto dir=directory;auto* cache=&c;
            c.worker=std::jthread([cache,scope,generation,dir,window=hwnd](std::stop_token stop){
                ScannerRatingMap result;bool failed=false;try{Store reader(dir,true,false);result=load_scanner_ratings(reader,scope,{},stop);}catch(...){failed=true;}
                {std::lock_guard lock(cache->mutex);cache->pending=ScannerHistoryCache::Pending{generation,std::move(result),stop.stop_requested(),failed};}PostMessageW(window,scanner_rating_message,0,0);
            });
        }
        return c.ratings;
    }
    void finish_scanner_history(){for(auto* c:{&scan_history_cache,&source_history_cache}){std::optional<ScannerHistoryCache::Pending> result;{std::lock_guard lock(c->mutex);result=std::move(c->pending);c->pending.reset();}if(!result)continue;if(c->worker.joinable())c->worker.join();c->busy=false;if(result->generation==c->generation&&!result->cancelled){c->ratings=std::move(result->ratings);c->loaded=true;c->error=result->failed;}}
        if(root==1&&(state().page=="profile-scan"||state().page=="routing-sources"))build();
    }
    static const ScannerRatingSummary& scanner_rating_for(const ScannerRatingMap& ratings,const std::string& id){static const ScannerRatingSummary empty;auto it=ratings.find(id);return it==ratings.end()?empty:it->second;}
    static bool scanner_rating_filter(const ScannerRatingSummary& rating,int mode){return mode!=2&&mode!=3||(mode==2?rating.checks>0:rating.checks==0);}
    static std::string scanner_rating_text(const ScannerRatingSummary& r){return r.checks?std::to_string(100*r.successes/r.checks)+"% · "+std::to_string(r.successes)+"/"+std::to_string(r.checks)+" · медиана HTTPS "+(r.median_ms>=0?std::to_string(r.median_ms)+" мс":"—")+" · последнее выполнение критерия: "+(r.last_success?"успех":"не пройдено")+" "+r.at+" · не общая доступность сервера":"История рейтинга: не измерено";}
    static bool scanner_rating_ready(const ScannerHistoryCache& cache){return cache.loaded&&!cache.busy&&!cache.error&&cache.scope.valid();}
    static std::string scanner_rating_status(const ScannerHistoryCache& cache){if(cache.error)return "История недоступна";if(cache.busy)return "История загружается…";if(!cache.scope.valid())return "Нет сопоставимой HTTPS-сети";return "История HTTPS: текущая сеть и точные критерии";}
    static std::string scanner_rating_label(const ScannerHistoryCache& cache,const ScannerRatingSummary& r){return scanner_rating_ready(cache)?scanner_rating_text(r):scanner_rating_status(cache);}
    static std::string scanner_rating_mode_text(int mode){switch(mode){case 1:return "Рейтинг ↓";case 2:return "С историей";case 3:return "Без истории";default:return "Текущая проверка";}}
    void start_profile_scan(std::optional<std::size_t> selected={},const std::string& expected_profile={}){
        if(scan_running)return;
        if(!store)throw std::runtime_error("Хранилище недоступно");
        if(scan_worker.joinable())scan_worker.join();
        auto target=Url::parse(value(target_id));auto rule=SiteRule::parse(value(code_id),"");
        if(!rule.expected_code)throw std::runtime_error("Укажите ожидаемый HTTP-код");
        auto saved=saved_profiles(*store);if(saved.empty()){scan_feedback="Сначала импортируйте или добавьте серверы";build();return;}
        const auto indexes=profile_scan_indices(saved.size(),selected);const auto exact_target=target.string();const int code=*rule.expected_code;
        if(selected&&saved[*selected].id!=expected_profile)throw std::runtime_error("Выбранный профиль изменился. Откройте список заново.");
        std::vector<ScanRow> rows;rows.reserve(saved.size());
        for(std::size_t i=0;i<saved.size();++i){rows.push_back({i,load_profile(*store,i),std::nullopt});rows.back().rating_id=saved[i].id;}
        if(selected&&profile_id(rows[*selected].profile)!=expected_profile)throw std::runtime_error("Выбранный профиль изменился. Откройте список заново.");
        {std::lock_guard lock(scan_mutex);
            // Preserve other observations ONLY for the exact same target/status and exact profile identity.
            if(selected&&profile_scan_same_criteria(scan_target_key,scan_target_code,exact_target,code)){for(auto& row:rows)if(row.index!=*selected&&row.index<scan_rows.size()){
                const auto& old=scan_rows[row.index];if(profile_id(row.profile)==profile_id(old.profile)){row.health=old.health;row.exit=old.exit;}
            }}
            scan_rows=std::move(rows);scan_target_key=exact_target;scan_target_code=code;scan_control_note="Контроль Google/Cloudflare…";}
        if(selected)scan_selected_id=expected_profile;
        scan_country.clear();scan_anonymity=-1;state().inputs[state().page][marker_id].clear();scan_done=false;scan_running=true;scan_feedback=std::string(selected?"Выбранный профиль · ":"Все сохранённые · ")+(target.secure()?"HTTPS · ":"HTTP без TLS · ")+target.host+" · "+std::to_string(code);
        const auto window=hwnd;auto exe=bundled_xray();const ScannerRatingScope rating_scope{route_busy()||route_recovery_required?std::string{}:scanner_observed_network(),scanner_saved_criteria(target,code)};const auto rating_epoch=route_epoch.load();
        scan_worker=std::jthread([this,window,target,code,exe,indexes,rating_scope,rating_epoch,dir=directory,write_rating=store&&!store->readonly()](std::stop_token stop){
            std::optional<ScanControl> rating_before;std::vector<ScannerRatingUpdate> updates;bool rating_same=rating_scope.valid();std::size_t completed=0;ULONGLONG next_rating_observe=0;
            ScanFailureGuard guard([&]{auto result=probe_scan_controls(stop);if(!rating_before)rating_before=result;return result;},8);
            guard.prepare();if(!rating_before||!scanner_control_ok(*rating_before))rating_same=false;
            {std::lock_guard lock(scan_mutex);scan_control_note=guard.summary();}
            PostMessageW(window,scan_message,0,0);
            for(const auto i:indexes){
                GatewayProfile p;
                {std::lock_guard lock(scan_mutex);if(i>=scan_rows.size()||stop.stop_requested())break;p=scan_rows[i].profile;}
                auto health=guard.filter(scan_profile(exe,p,target,code,{},stop));++completed;
                if(rating_same&&rating_epoch!=route_epoch.load())rating_same=false;const auto now=GetTickCount64();if(rating_same&&now>=next_rating_observe){next_rating_observe=now+2000;if(rating_scope.network!=scanner_observed_network())rating_same=false;}
                if(rating_same)try{if(auto sample=scanner_rating_observation(health,target.secure()))updates.push_back({profile_id(p),*sample,utc_now()});}catch(...){rating_same=false;}
                {std::lock_guard lock(scan_mutex);scan_rows[i].health=std::move(health);scan_control_note=guard.summary();}
                PostMessageW(window,scan_message,0,0);
                if(stop.stop_requested())break;
            }
            if(write_rating&&rating_same&&rating_before&&scanner_control_ok(*rating_before)&&completed==indexes.size()&&!stop.stop_requested()&&!updates.empty())try{auto after=probe_scan_controls(stop);if(scanner_rating_commit_allowed(rating_scope,scanner_observed_network(),*rating_before,after,rating_epoch==route_epoch.load()&&rating_same,true,stop.stop_requested())){Store rating_store(dir,false,false);auto receipt=save_scanner_ratings(rating_store,rating_scope,updates);std::lock_guard lock(scan_mutex);scan_control_note+=" · История: "+std::to_string(receipt.saved)+" сохранено / "+std::to_string(receipt.failed)+" не сохранено";}}catch(...){std::lock_guard lock(scan_mutex);scan_control_note+=" · История рейтинга не сохранена";}
            scan_done=true;PostMessageW(window,scan_message,0,0);
        });build();
    }
    void finish_scan_update(){
        if(scan_done&&scan_running){if(scan_worker.joinable())scan_worker.join();scan_running=false;scan_exit_running=false;invalidate_scanner_history(false);scan_feedback+=(scan_worker.get_stop_token().stop_requested()?" · Остановлено":" · Завершено");}
        if(root==1&&state().page=="profile-scan")build();
    }
    struct ScanDisplayRow{std::size_t index{};SavedProfile profile;bool classic=false;std::optional<ProfileHealth> health;std::optional<ProxyExitObservation> exit;};
    std::vector<ScanDisplayRow> scan_display_rows(std::string& control){
        std::vector<ScanDisplayRow> rows;std::vector<SavedProfile> saved;if(store)try{saved=saved_profiles(*store);}catch(const std::exception& e){control=e.what();}
        std::map<std::string,std::pair<std::optional<ProfileHealth>,std::optional<ProxyExitObservation>>> observations;
        {std::lock_guard lock(scan_mutex);if(control.empty())control=scan_control_note;for(const auto& r:scan_rows)if(!r.rating_id.empty()){auto health=r.health;auto exit=r.exit;if(health)health->detail.clear();if(exit)exit->detail.clear();observations.emplace(r.rating_id,std::pair{std::move(health),std::move(exit)});}}
        rows.reserve(saved.size());for(std::size_t n=0;n<saved.size();++n){auto& p=saved[n];const bool classic=p.protocol=="http"||p.protocol=="https"||p.protocol=="socks4"||p.protocol=="socks4a"||p.protocol=="socks5";ScanDisplayRow row{n,p,classic};if(auto observed=observations.find(p.id);observed!=observations.end()){row.health=observed->second.first;row.exit=observed->second.second;}rows.push_back(std::move(row));}return rows;
    }
    float selected_scan_stages(const ScanDisplayRow& row,float x,float y,float w){
        ProfileStageReceipt receipt;if(row.health)receipt=row.health->stages;
        const bool local=row.health?receipt.local_gateway:!row.classic;
        const std::array<std::string,4> titles={local?"DNS прокси (ядро)":"DNS прокси",local?"TCP лок. SOCKS":"TCP прокси","TLS цели",receipt.target_secure?"HTTP цели (TLS)":"HTTP-ответ"};
        const std::array<ProfileStage,4> stages={receipt.proxy_dns,receipt.peer_tcp,receipt.target_tls,receipt.target_http};
        if(!receipt.target_host.empty()){const auto target=std::string(scan_running?"Проверка: ":"Прошлая: ")+(receipt.target_secure?"HTTPS ":"HTTP ")+receipt.target_host+" · "+std::to_string(receipt.expected_http);fit_text(label(target,x,y,w,23,12,false,true,palette.muted),target);y+=26;}
        else{label("Стадии проверки",x,y,w,23,12,true,true,palette.muted);y+=26;}
        for(int n=0;n<4;++n){
            const float namew=w*.45f;const auto value=n==3?profile_http_stage_label(receipt):profile_stage_label(stages[n]);auto name=label(titles[n],x,y,namew-6,27,readable_font(titles[n],namew-6,13.f),true,true,palette.muted);fit_text(name,titles[n]);
            auto status=label(value,x+namew,y,w-namew,27,readable_font(value,w-namew,13.f),false,true,stages[n].state==ProfileStageState::confirmed&&(n!=3||!receipt.expected_http||receipt.expected_http==receipt.observed_http)?palette.accent:palette.muted);SetWindowLongPtrW(status,GWLP_ID,25210+n);fit_text(status,value);const auto group=static_cast<UINT_PTR>(next_id);SetPropW(name,L"Contour.RowCenter",reinterpret_cast<HANDLE>(group));SetPropW(status,L"Contour.RowCenter",reinterpret_cast<HANDLE>(group));y+=29;
        }
        const std::string scope=!receipt.target_host.empty()&&!receipt.target_secure?"HTTP без TLS: ответ прокси-пути, origin не подтверждён.":local?"Удалённые DNS/TCP внутри ядра не измерялись.":"DNS/TCP относятся к прокси, а не к целевому сайту.";
        fit_text(label(scope,x,y,w,29,12,false,true,palette.muted),scope);return y+32;
    }
    HWND selected_scan_action(const ScanDisplayRow& row,float x,float y,float w,float h){
        const auto index=row.index;const auto id=row.profile.id;auto ctl=dense_button("Проверить выбранный профиль","Проверить выбранный",x,y,w,h,[this,index,id]{auto current=native_profile_action_selection("profile-scan");if(!current||current->id!=id)throw std::runtime_error("Выбор изменился");start_profile_scan(index,id);},true,25214);EnableWindow(ctl,!scan_running);return ctl;
    }
    float profile_scan_view(float w){
        const bool expanded=w>=730;float y=6;const float half=(w-8)/2;
        panel(0,y,w,expanded?58.f:94.f);label("Цель проверки",8,y+2,w*.58f,20,12,true,true,palette.muted);
        auto target=edit(target_id,"https://www.gstatic.com/generate_204",8,y+23,expanded?w*.43f:w*.64f-8,29,false,"https://www.gstatic.com/generate_204");EnableWindow(target,!scan_running);
        const float code_x=expanded?w*.45f:w*.66f;label("HTTP-код",code_x,y+2,expanded?w*.18f:w*.31f,20,12,true,true,palette.muted);auto code=edit(code_id,"204",code_x,y+23,expanded?w*.14f:w*.31f-8,29,false,"204");EnableWindow(code,!scan_running);
        const float action_x=expanded?w*.61f:8.f,action_y=expanded?y+23:y+58,action_w=expanded?(w-action_x-14)/2:(w-22)/2;
        auto start=dense_button("Проверить сохранённые","Запустить",action_x,action_y,action_w,29,[&]{start_profile_scan();},true);EnableWindow(start,!scan_running);auto stop=dense_button("Остановить проверку","Стоп",action_x+action_w+6,action_y,action_w,29,[&]{scan_worker.request_stop();scan_feedback="Отмена…";build();});EnableWindow(stop,scan_running);y+=expanded?64.f:100.f;
        std::string control;auto rows=scan_display_rows(control);std::size_t completed=0,good=0,unknown=0;for(const auto& r:rows)if(r.health){++completed;if(r.health->state==ProfileHealthState::reachable)++good;else if(r.health->state==ProfileHealthState::inconclusive)++unknown;}
        const auto& historical=scanner_history(false);const auto effective_rating_mode=scanner_rating_ready(scan_history_cache)?scan_rating_mode:0;
        std::stable_sort(rows.begin(),rows.end(),[&](const auto& a,const auto& b){if(effective_rating_mode==1||effective_rating_mode==2){const auto& ar=scanner_rating_for(historical,a.profile.id);const auto& br=scanner_rating_for(historical,b.profile.id);if(scanner_rating_precedes(ar,br))return true;if(scanner_rating_precedes(br,ar))return false;}const bool ag=a.health&&a.health->state==ProfileHealthState::reachable,bg=b.health&&b.health->state==ProfileHealthState::reachable;if(ag!=bg)return ag;return ag&&bg&&a.health->latency_ms<b.health->latency_ms;});
        const auto summary=std::string(scan_running||!completed?"":"Прошлая проверка: ")+scan_feedback+" · "+std::to_string(completed)+"/"+std::to_string(rows.size())+" · Доступно: "+std::to_string(good)+" · Неопределённо: "+std::to_string(unknown);auto status=label(summary,0,y,w,26,12,true,false,palette.accent);SetWindowLongPtrW(status,GWLP_ID,271);fit_text(status,summary+" · "+control);y+=29;
        const float search_w=expanded?w*.30f:w*.54f;edit(extra_id,"Поиск адреса или протокола",0,y,search_w,31);dense_button("Поиск сервера","Найти",search_w+5,y,expanded?w*.11f:w*.23f,31,[&]{capture();state().scroll=0;build();},false,5430);
        auto reset=[&]{if(auto field=GetDlgItem(viewport,extra_id))SetWindowTextW(field,L"");capture();values()[extra_id].clear();scan_filter_protocol.clear();scan_filter_health=0;scan_rating_mode=0;build();};
        if(!expanded){dense_button("Сбросить фильтры сканера","Сброс",w*.80f,y,w*.20f,31,reset,false,5431);y+=36;}
        const std::array<std::string,5> filters={"Все статусы","Доступно","Неопределённо","Недоступно","Не измерено"};std::vector<std::string> protocols{""};for(const auto& row:rows)if(std::find(protocols.begin(),protocols.end(),row.profile.protocol)==protocols.end())protocols.push_back(row.profile.protocol);
        const float filter_x=expanded?w*.43f:0.f,filter_w=expanded?w*.22f:half;
        dense_button("Фильтр протокола",scan_filter_protocol.empty()?"Все протоколы ▾":scan_filter_protocol+" ▾",filter_x,y,filter_w,31,[this,protocols]{HMENU m=CreatePopupMenu();if(!m)return;for(std::size_t i=0;i<protocols.size();++i)AppendMenuW(m,MF_STRING,static_cast<UINT_PTR>(i+1),wide(protocols[i].empty()?"Все протоколы":protocols[i]).c_str());POINT p{};GetCursorPos(&p);auto cmd=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,hwnd,nullptr);DestroyMenu(m);if(cmd>0&&static_cast<std::size_t>(cmd)<=protocols.size()){scan_filter_protocol=protocols[cmd-1];build();}});
        dense_button("Фильтр статуса",filters[scan_filter_health]+" ▾",filter_x+filter_w+5,y,filter_w,31,[this,filters]{HMENU m=CreatePopupMenu();if(!m)return;for(std::size_t i=0;i<filters.size();++i)AppendMenuW(m,MF_STRING,static_cast<UINT_PTR>(i+1),wide(filters[i]).c_str());POINT p{};GetCursorPos(&p);auto cmd=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,hwnd,nullptr);DestroyMenu(m);if(cmd>0&&static_cast<std::size_t>(cmd)<=filters.size()){scan_filter_health=static_cast<int>(cmd)-1;build();}});
        if(expanded)dense_button("Сбросить фильтры сканера","Сброс",w*.895f,y,w*.105f,31,reset,false,5431);y+=36;
        auto sort_history=dense_button("Сортировка и фильтр рейтинга",scanner_rating_ready(scan_history_cache)?scanner_rating_mode_text(scan_rating_mode):scanner_rating_status(scan_history_cache),0,y,expanded?w*.40f:w,30,[&]{capture();scan_rating_mode=(scan_rating_mode+1)%4;build();},scan_rating_mode!=0,25450);SetPropW(sort_history,L"Contour.ScannerRatingMode",reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(scan_rating_mode+1)));fit_text(sort_history,scanner_rating_mode_text(scan_rating_mode));EnableWindow(sort_history,scanner_rating_ready(scan_history_cache));if(expanded)label(scanner_rating_status(scan_history_cache),w*.42f,y,w*.58f,30,12,false,true,palette.muted);y+=36;
        auto fold=[](std::string v){std::transform(v.begin(),v.end(),v.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return v;};const auto query=fold(values()[extra_id]);std::vector<ProfileListRow> model;
        for(const auto& row:rows){const int health=!row.health?4:row.health->state==ProfileHealthState::reachable?1:row.health->state==ProfileHealthState::inconclusive?2:3;if(!scanner_rating_filter(scanner_rating_for(historical,row.profile.id),effective_rating_mode)||!observed_country_matches(row.exit,scan_country)||!anonymity_matches(row.exit,scan_anonymity)||(!scan_filter_protocol.empty()&&row.profile.protocol!=scan_filter_protocol)||(scan_filter_health&&health!=scan_filter_health)||(!query.empty()&&fold(row.profile.host+":"+std::to_string(row.profile.port)+" "+row.profile.protocol).find(query)==std::string::npos))continue;
            const bool ok=row.health&&row.health->state==ProfileHealthState::reachable;const auto rating=scanner_rating_for(historical,row.profile.id);model.push_back({row.profile.id,{wide(row.profile.host+":"+std::to_string(row.profile.port)),wide(row.profile.protocol),wide(row.exit&&!row.exit->country.empty()?row.exit->country:"—"),wide(ok?std::to_string(row.health->latency_ms)+" мс":"—"),wide(ok?"Доступно":row.health?(row.health->state==ProfileHealthState::inconclusive?"Неопределённо":"Не подтверждено"):"Не измерено"),wide(rating.checks?std::to_string(100*rating.successes/rating.checks)+"%":"—")}});}
        const float table=expanded?w*.66f-5:w,dx=expanded?table+9:0.f,dw=expanded?w-dx:w;const float list_height=expanded?340.f:145.f;
        section_heading("Сохранённые профили",0,y,table,5383);if(expanded)section_heading("Выбранный профиль",dx,y,dw,5384);y+=35;
        const std::array<const wchar_t*,6> headings={L"Адрес",L"Протокол",L"Страна",L"HTTPS",L"Состояние",L"Рейтинг"};
        const std::array<float,6> shares=expanded?std::array<float,6>{.28f,.15f,.10f,.15f,.20f,.12f}:std::array<float,6>{.42f,.18f,0,.15f,.25f,0};
        const bool empty=model.empty();native_profile_table("profile-scan","Результаты проверки сохранённых серверов",0,y,table,list_height,std::move(model),headings,shares);
        if(empty){auto note=label(rows.empty()?"Нет сохранённых серверов":"Нет серверов по выбранным фильтрам.",0,y+list_height+3,table,28,12,false,true,palette.muted);SetWindowLongPtrW(note,GWLP_ID,5432);}
        float detail_y=expanded?y:y+list_height+8;if(!expanded){section_heading("Выбранный профиль",0,detail_y,w,5384);detail_y+=35;}
        auto chosen=native_profile_action_selection("profile-scan");const ScanDisplayRow* selected=nullptr;if(chosen){auto at=std::find_if(rows.begin(),rows.end(),[&](const auto& row){return row.profile.id==chosen->id;});if(at!=rows.end())selected=&*at;}
        if(selected){auto title=selected->profile.protocol+" · "+selected->profile.host+":"+std::to_string(selected->profile.port);fit_text(label(title,dx,detail_y,dw,28,14,true,true),title);detail_y+=32;
            const auto rating=scanner_rating_for(historical,selected->profile.id);const auto rating_text=scanner_rating_label(scan_history_cache,rating);fit_text(label(rating_text,dx,detail_y,dw,27,12,false,true,palette.muted),rating_text);detail_y+=31;
            detail_y=selected_scan_stages(*selected,dx,detail_y,dw);selected_scan_action(*selected,dx,detail_y+2,dw,31);detail_y+=38;
            if(selected->health&&selected->health->state==ProfileHealthState::reachable&&!scan_running){const auto id=selected->profile.id;const auto index=selected->index;const bool identity=selected->classic&&!route_busy();const float cw=identity?(dw-6)/2:dw;
                dense_button("Подключить локальный прокси","Подключить",dx,detail_y,cw,32,[this,id]{auto before=native_profile_action_selection("profile-scan");if(!before||before->id!=id||!store)return;if(gateway.poll()==GatewayPhase::listening&&MessageBoxW(hwnd,L"Заменить текущий локальный прокси?",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;auto current=native_profile_action_selection("profile-scan");if(!current||current->id!=id||current->generation!=before->generation)throw std::runtime_error("Выбор изменился");auto profile=load_profile_by_id(*store,id);if(profile_id(profile)!=id)throw std::runtime_error("Профиль изменился");start_gateway(profile);push("gateway");},true);
                if(identity)dense_button("IP, страна и анонимность","IP / страна",dx+cw+6,detail_y,cw,32,[this,index,id]{check_saved_exit(index,id);});detail_y+=38;
                if(selected->exit){const auto text="Выход: "+selected->exit->ip+" · "+selected->exit->country+" · "+proxy_anonymity_label(selected->exit->anonymity);fit_text(label(text,dx,detail_y,dw,32,12,false,true,palette.muted),text);detail_y+=36;}
            }
        }else{label("Выберите профиль из списка.",dx,detail_y,dw,40,13,false,true,palette.muted);detail_y+=44;}
        y=std::max(y+list_height+(empty?32.f:7.f),detail_y)+5;
        y=country_filter_controls(w,y,marker_id,scan_country,false);y=anonymity_controls(w,y,scan_anonymity,false);
        const auto note="Задержка HTTP(S), не ICMP. "+control;fit_text(label(note,0,y,w,35,12,false,false,palette.muted),note);y+=39;
        const float utility=dashboard::cell(w,3,6);dense_button("Сохранённые серверы","Серверы",0,y,utility,30,[this]{switch_routing_workspace("route-servers");});dense_button("Настройки маршрутов","Настройки",utility+6,y,utility,30,[this]{switch_routing_workspace("route-settings");},false,5306);dense_button("Локальный прокси","Прокси",2*(utility+6),y,utility,30,[this]{switch_routing_workspace("gateway");},false,5307);return y+38;
    }
    Json read_registry(const wchar_t* file) {
        auto path=bundled_xray().parent_path().parent_path()/file;
        if(!std::filesystem::is_regular_file(path)||std::filesystem::file_size(path)>1024*1024)throw std::runtime_error("Реестр не найден или повреждён");
        std::ifstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Реестр недоступен");auto j=Json::parse(f);if(std::wstring_view(file)==L"dns-registry.json"){validate_dns_registry(j);if(store)try{j=merge_custom_dns_registry(j,load_custom_dns_profiles(*store));}catch(const std::exception& e){custom_dns_feedback=e.what();}}return j;
    }
    static std::string join_lines(const std::vector<std::string>& items){std::string text;for(const auto& item:items){if(!text.empty())text+="\r\n";text+=item;}return text;}
    static std::vector<std::string> split_lines(std::string text,bool domains=false){
        if(domains)for(auto& ch:text)if(ch==','||ch==';')ch='\n';std::vector<std::string> out;std::size_t begin=0;
        while(begin<text.size()){auto end=text.find('\n',begin);if(end==std::string::npos)end=text.size();auto line=trim(text.substr(begin,end-begin));if(!line.empty())out.push_back(line);begin=end+1;}return out;
    }
    std::string mode_label(CardMode m)const{
        switch(m){case CardMode::blocked:return "Блокировка";case CardMode::direct:return "Напрямую";case CardMode::server:return "Через сервер";case CardMode::smart_dns:return "Smart DNS";case CardMode::dpi:return "Локальный шлюз · DPI";case CardMode::tor:return "Tor · TCP";case CardMode::i2p:return "I2P · TCP";}return "Неизвестно";
    }
    void edit_card(RoutingCard c){
        if(route_check_running){{std::lock_guard lock(route_check_mutex);route_check_feedback="Дождитесь или остановите проверку карточек перед редактированием";}if(root==1&&state().page=="tool:keys")build();else MessageBoxW(hwnd,L"Сначала завершите или остановите проверку карточек.",L"Контур",MB_OK|MB_ICONINFORMATION);return;}
        card_draft=std::move(c);auto& fields=state().inputs["card-editor"];fields.clear();fields[target_id]=card_draft.name;fields[code_id]=join_lines(card_draft.executables);fields[marker_id]=join_lines(card_draft.domains);push("card-editor");
    }
    void replace_card_field(int id,const std::string& text){
        state().inputs["card-editor"][id]=text;
        if(state().page=="card-editor")if(auto field=GetDlgItem(viewport,id))SetWindowTextW(field,wide(text).c_str());
    }
    void append_card_exe(const std::string& path){
        if(state().page=="card-editor")capture();
        auto list=split_lines(state().inputs["card-editor"][code_id]);if(std::find(list.begin(),list.end(),path)==list.end())list.push_back(path);
        replace_card_field(code_id,join_lines(list));
    }
    std::string selected_server_label(const std::string& id){
        if(id.empty()||!store)return "Не выбран";
        for(const auto& p:saved_profiles(*store))if(p.id==id)return p.protocol+" · "+p.host+":"+std::to_string(p.port);
        return "Сервер удалён";
    }
    static std::string dns_transport_name(const std::string& kind){return kind=="dot"?"DoT":kind=="doq"?"DoQ":"DoH";}
    bool dns_provider_supports(const std::string& id,const std::string& transport){try{auto registry=read_registry(L"dns-registry.json");for(const auto& row:registry.at("providers"))if(row.value("id","")==id)return !row.at("protocols").value(transport,"").empty();}catch(...){}return false;}
    std::string selected_dns_label(const std::string& id){
        if(id.empty())return "Не выбран";try{auto registry=read_registry(L"dns-registry.json");for(const auto& p:registry.at("providers"))if(p.value("id","")==id)return p.value("name",id);}catch(...){}return "Провайдер недоступен";
    }
    bool route_busy()const{return route_pending||route_phase==RouteHostPhase::awaiting_admin||route_phase==RouteHostPhase::starting||route_phase==RouteHostPhase::ready||route_phase==RouteHostPhase::stopping;}
    std::string route_status_text()const{
        if(route_recovery_required)return route_recovery_busy?"Проверка восстановления сети · только чтение":"Восстановление сети требует проверки";
        if(route_pending)return "Подготовка выбранных локальных шлюзов";
        if(route_restore_wait.pending())return "Ожидание физической сети для восстановления";
        switch(route_phase){
        case RouteHostPhase::off:return "Системный туннель выключен";
        case RouteHostPhase::awaiting_admin:return "Ожидается подтверждение администратора";
        case RouteHostPhase::starting:return "Создание туннеля и проверка маршрутов";
        case RouteHostPhase::ready:return "Системные маршруты применены";
        case RouteHostPhase::stopping:return "Остановка и восстановление сети";
        case RouteHostPhase::error:return "Ошибка маршрутизации";
        }return {};
    }
    static std::string traffic_bytes(double bytes,bool speed=false){
        const char* units[]={"Б","КиБ","МиБ","ГиБ","ТиБ"};int n=0;while(bytes>=1024.0&&n<4){bytes/=1024.0;++n;}
        char text[64]{};std::snprintf(text,sizeof(text),n==0?"%.0f":"%.1f",bytes);return std::string(text)+" "+units[n]+(speed?"/с":"");
    }
    void sync_route_monitor(){
        auto status=route_status_text();auto stage=route_host.stage();if(!stage.empty()&&(route_busy()||route_phase==RouteHostPhase::error))status+=" · "+stage;if(route_phase==RouteHostPhase::error&&!route_feedback.empty())status+=" · "+safe_route_note(route_feedback);if(status!=route_last_event){route_last_event=status;route_events.emplace_back(utc_now(),status);if(route_events.size()>48)route_events.erase(route_events.begin());}
        route_monitor.select(route_phase==RouteHostPhase::ready&&!route_pending&&!route_stop_requested&&!route_recovery_required?route_host.adapter_guid():std::string{});
    }
    static std::string monitor_status(const RouteMonitorSnapshot& s){
        if(!s.active)return s.points.empty()?"Ожидание запуска системного туннеля":"Последний завершённый снимок · счётчики не обновляются";
        if(!s.available)return "Адаптер ожидается или счётчики Windows недоступны";
        return s.link_up?"Адаптер Wintun активен · счётчики Windows":"Адаптер Wintun доступен · канал не подтверждён";
    }
    static std::string monitor_total(const RouteMonitorSnapshot& s){if(!s.last_ms)return "Нет измеренных данных";return "Принято: "+traffic_bytes(static_cast<double>(s.total_rx))+" · Отправлено: "+traffic_bytes(static_cast<double>(s.total_tx));}
    static std::string monitor_speed(const RouteMonitorSnapshot& s){return "↓ "+(s.rx_per_sec?traffic_bytes(*s.rx_per_sec,true):"—")+"     ↑ "+(s.tx_per_sec?traffic_bytes(*s.tx_per_sec,true):"—");}
    static std::string monitor_errors(const RouteMonitorSnapshot& s){if(!s.last_ms)return "Ошибки адаптера: нет данных";return "Ошибки адаптера RX/TX: "+std::to_string(s.errors_rx)+"/"+std::to_string(s.errors_tx)+" · сбросы счётчиков: "+std::to_string(s.reset_count);}
    static std::string pool_shape(const std::vector<CardPoolTelemetry>& pools){
        Json shape=Json::array();for(const auto& p:pools)shape.push_back({{"cards",p.card_ids},{"seconds",p.rotation_seconds},{"score",p.score_best},{"count",p.count}});return shape.dump();
    }
    const RoutePoolDisplay* pool_display(const CardPoolTelemetry& p)const{
        for(const auto& id:p.card_ids){auto it=route_pool_display.find(id);if(it!=route_pool_display.end()&&it->second.labels.size()==p.count)return &it->second;}return nullptr;
    }
    static std::string pool_preference(const CardPoolTelemetry& p){
        if(!p.preferred)return p.score_best?"Нет подтверждённого предпочтительного сервера":"Предпочтительный сервер пока не определён";
        return "Предпочтительный для новых TCP: №"+std::to_string(*p.preferred+1);
    }
    static std::string pool_row_observation(const CardPoolTelemetry& p,std::size_t n){
        const auto marker=p.preferred&&*p.preferred==n?"Предпочтительный · ":"";
        if(!p.score_best)return marker+std::string("Проверка рейтинга не выбрана; доступность не показана");
        const auto& r=p.ratings.at(n);
        if(!r.checks)return marker+std::string("Пока нет замеров");
        return marker+std::to_string(r.score)+"/100 · "+(r.median_ms<0?"—":std::to_string(r.median_ms)+" мс")+" · "+std::to_string(r.successes)+"/"+std::to_string(r.checks)+" · "+(r.eligible?"Свежая успешная":"Нет свежей успешной");
    }
    float route_pool_monitor_view(float w){
        auto pools=route_host.card_pool_telemetry();route_pool_shape=pool_shape(pools);float y=8;
        label("Серверы карточек",0,y,w,38,22,true);y+=44;
        label("Предпочтительный сервер только для новых TCP. При отказе возможен резерв. Это не факт выхода конкретного соединения. UDP/QUIC для этих карточек блокируются.",0,y,w,86,13,false,false,palette.muted);y+=90;
        if(pools.empty()){auto c=label("Нет свежих данных карточек",0,y,w,48,15,true);SetWindowLongPtrW(c,GWLP_ID,5100);y+=54;label("Включите системный маршрут с таймером или рейтингом. Данные только текущего сеанса.",0,y,w,64,14);return y+74;}
        for(std::size_t i=0;i<pools.size();++i){
            const auto& p=pools[i];const auto* display=pool_display(p);const auto name=display?display->name:"Пул "+std::to_string(i+1);
            label(name+(p.card_ids.size()>1?" · ещё "+std::to_string(p.card_ids.size()-1):""),0,y,w,38,17,true);y+=42;
            label(p.score_best?"Рейтинг TCP":"Таймер "+std::to_string(p.rotation_seconds/60)+" мин · TCP",0,y,w,30,14);y+=33;
            auto pref=label(pool_preference(p),0,y,w,48,14,true);SetWindowLongPtrW(pref,GWLP_ID,5110+static_cast<int>(i)*32);y+=52;
            for(std::size_t n=0;n<p.count;++n){
                panel(0,y,w,80);
                label("№"+std::to_string(n+1)+(display?" · "+display->labels[n]:""),10,y+4,w-20,32,14,true,true);
                auto row=label(pool_row_observation(p,n),10,y+34,w-20,42,13,false,true,palette.muted);SetWindowLongPtrW(row,GWLP_ID,5111+static_cast<int>(i)*32+static_cast<int>(n));y+=88;
            }
            y+=8;
        }
        return y+10;
    }

    std::vector<RouteTrafficRow> current_route_traffic()const{
        if(route_stop_requested||route_pending||route_phase!=RouteHostPhase::ready)return {};auto rows=route_host.route_traffic();for(const auto& row:rows)for(const auto& id:row.card_ids)if(!route_traffic_names.contains(id))return {};return rows;
    }
    static std::string traffic_shape(const std::vector<RouteTrafficRow>& rows){Json j=Json::array();for(const auto& row:rows)j.push_back(row.card_ids);return j.dump();}
    std::string route_traffic_group_name(const RouteTrafficRow& row)const{
        std::string name;for(const auto& id:row.card_ids){auto found=route_traffic_names.find(id);if(found==route_traffic_names.end())return "Группа недоступна";if(!name.empty())name+=" · ";name+=found->second;}
        return name+(row.card_ids.size()>1?" · общий выход":"");
    }
    static std::string route_traffic_totals(const RouteTrafficRow& row){return "↓ "+(row.downlink?traffic_bytes(static_cast<double>(*row.downlink),false):"—")+"  ·  ↑ "+(row.uplink?traffic_bytes(static_cast<double>(*row.uplink),false):"—");}
    static std::string route_traffic_rates(const RouteTrafficRow& row){return "↓ "+(row.down_per_sec?traffic_bytes(static_cast<double>(*row.down_per_sec),true):"—")+"  ·  ↑ "+(row.up_per_sec?traffic_bytes(static_cast<double>(*row.up_per_sec),true):"—");}
    float route_traffic_view(float w){
        auto rows=current_route_traffic();route_traffic_shape=traffic_shape(rows);float y=8;label("Трафик карточек",0,y,w,38,22,true);y+=45;
        label("Измеренные байты внешних выходов Xray текущего туннеля. Общая группа учитывается один раз; это не байты конкретного процесса или внутреннего сервера пула. Могут учитываться служебные проверки. Адреса, содержимое и история не сохраняются.",0,y,w,88,13,false,false,palette.muted);y+=96;
        if(rows.empty()){auto status=label(route_phase==RouteHostPhase::ready?"Нет свежих измерений выходов":"Туннель выключен · нет измерений выходов",0,y,w,52,15,true);SetWindowLongPtrW(status,GWLP_ID,25501);return y+60;}
        constexpr std::size_t per_page=6;const auto pages=(rows.size()+per_page-1)/per_page;route_traffic_page=std::min(route_traffic_page,pages-1);
        label("Выходы: "+std::to_string(rows.size())+" · стр. "+std::to_string(route_traffic_page+1)+"/"+std::to_string(pages),0,y,w,28,13,true);y+=34;
        for(std::size_t i=0;i<per_page&&route_traffic_page*per_page+i<rows.size();++i){const auto& row=rows[route_traffic_page*per_page+i];panel(0,y,w,104);
            auto name=route_traffic_group_name(row);fit_text(label(name,10,y+6,w-20,29,16,true,true),name);auto totals=label("Всего: "+route_traffic_totals(row),10,y+38,w-20,28,14,false,true);SetWindowLongPtrW(totals,GWLP_ID,25510+static_cast<int>(i)*2);auto rates=label("Скорость: "+route_traffic_rates(row),10,y+68,w-20,27,14,false,true,palette.muted);SetWindowLongPtrW(rates,GWLP_ID,25511+static_cast<int>(i)*2);y+=112;
        }
        if(pages>1){auto prev=button("Назад",0,y,(w-8)/2,36,[&]{if(route_traffic_page){--route_traffic_page;state().scroll=0;build();}},false,nullptr,25502);EnableWindow(prev,route_traffic_page>0);auto next=button("Далее",(w+8)/2,y,(w-8)/2,36,[&]{++route_traffic_page;state().scroll=0;build();},false,nullptr,25503);EnableWindow(next,route_traffic_page+1<pages);y+=44;}
        return y+12;
    }

    void prepare_app_socket_view(){
        app_socket_monitor.select({});app_socket_groups.clear();app_socket_paths.clear();app_socket_page=0;app_socket_domain_only=0;app_socket_scope_failed=false;
        try{
            if(!store)throw std::runtime_error("Хранилище недоступно");std::map<std::string,SocketDisplay> unique;
            for(const auto& card:routing_cards(*store))if(card.enabled){
                if(card.executables.empty()){++app_socket_domain_only;continue;}
                for(const auto& path:card.executables){auto key=app_socket_path_key(path);auto& row=unique[key];if(row.path.empty())row.path=path;if(std::find(row.cards.begin(),row.cards.end(),card.name)==row.cards.end())row.cards.push_back(card.name);}
            }
            if(unique.size()>128)throw std::runtime_error("Слишком много EXE");
            for(auto& [key,row]:unique){app_socket_paths.push_back(row.path);app_socket_groups.push_back(std::move(row));}
        }catch(...){app_socket_paths.clear();app_socket_groups.clear();app_socket_scope_failed=true;}
    }
    std::string app_socket_scope_text()const{
        if(app_socket_scope_failed)return "Выбранные EXE недоступны · измерения не начаты";
        return "Точных EXE: "+std::to_string(app_socket_groups.size())+" · только домены: "+std::to_string(app_socket_domain_only)+" (без привязки к процессу)";
    }
    std::string app_socket_value(const SocketDisplay& group,const AppSocketSnapshot& snapshot)const{
        const auto row=std::find_if(snapshot.rows.begin(),snapshot.rows.end(),[&](const auto& r){return r.path==group.path;});
        if(row==snapshot.rows.end()||!row->instances||!row->tcp_established||!row->udp_bound)return "Процессы —  ·  TCP Established —  ·  UDP bound —";
        return "Процессы "+std::to_string(*row->instances)+"  ·  TCP Established "+std::to_string(*row->tcp_established)+"  ·  UDP bound "+std::to_string(*row->udp_bound);
    }
    float route_app_sockets_view(float w){
        SetTimer(hwnd,app_socket_timer,500,nullptr);if(IsWindowVisible(hwnd)&&!IsIconic(hwnd)&&!route_sleep_seen)app_socket_monitor.select(app_socket_paths);auto sample=app_socket_monitor.snapshot();float y=8;
        label("Подключения приложений",0,y,w,38,22,true);y+=45;
        auto title=label("Локальные таблицы Windows: TCP Established и UDP bound (привязанные сокеты IPv4 + IPv6). Только точный путь образа EXE, сообщённый ОС и указанный в карточках. Один EXE отображается один раз. Это не трафик туннеля и не подтверждение соединения с сервисом. Адреса, порты и история не сохраняются.",0,y,w,100,13,false,false,palette.muted);SetWindowLongPtrW(title,GWLP_ID,25551);y+=108;
        auto scope=label(app_socket_scope_text(),0,y,w,50,14,true);SetWindowLongPtrW(scope,GWLP_ID,25552);y+=58;
        if(app_socket_groups.empty()){auto status=label(app_socket_scope_failed?"Нет надёжной выборки":"Нет карточек с выбранным EXE",0,y,w,42,15,true);SetWindowLongPtrW(status,GWLP_ID,25553);return y+50;}
        constexpr std::size_t per_page=5;const auto pages=(app_socket_groups.size()+per_page-1)/per_page;app_socket_page=std::min(app_socket_page,pages-1);
        label("Страница "+std::to_string(app_socket_page+1)+"/"+std::to_string(pages)+" · обновление ~2 с",0,y,w,28,13,true);y+=34;
        for(std::size_t i=0;i<per_page&&app_socket_page*per_page+i<app_socket_groups.size();++i){const auto& row=app_socket_groups[app_socket_page*per_page+i];
            std::string cards;for(const auto& name:row.cards){if(!cards.empty())cards+=" · ";cards+=name;}
            panel(0,y,w,120);auto name=utf8(std::filesystem::path(wide(row.path)).filename().wstring());fit_text(label(name,10,y+6,w-20,27,16,true,true),row.path);fit_text(label(cards,10,y+36,w-20,27,13,false,true,palette.muted),cards);
            auto values=label(app_socket_value(row,sample),10,y+66,w-20,45,14,false,false);SetWindowLongPtrW(values,GWLP_ID,25560+static_cast<int>(i));y+=128;
        }
        if(pages>1){auto prev=button("Назад",0,y,(w-8)/2,36,[&]{if(app_socket_page){--app_socket_page;state().scroll=0;build();}},false,nullptr,25554);EnableWindow(prev,app_socket_page>0);auto next=button("Далее",(w+8)/2,y,(w-8)/2,36,[&]{++app_socket_page;state().scroll=0;build();},false,nullptr,25555);EnableWindow(next,app_socket_page+1<pages);y+=44;}
        return y+12;
    }
    void update_app_socket_widgets(){
        if(root!=1||state().page!="route-app-sockets"){app_socket_monitor.select({});KillTimer(hwnd,app_socket_timer);return;}
        if(!IsWindowVisible(hwnd)||IsIconic(hwnd)||route_sleep_seen){app_socket_monitor.select({});return;}
        app_socket_monitor.select(app_socket_paths);const auto sample=app_socket_monitor.snapshot();
        for(std::size_t i=0;i<5&&app_socket_page*5+i<app_socket_groups.size();++i)if(auto control=GetDlgItem(viewport,25560+static_cast<int>(i))){
            const auto next=wide(app_socket_value(app_socket_groups[app_socket_page*5+i],sample));const auto length=GetWindowTextLengthW(control);std::wstring old(static_cast<std::size_t>(length)+1,0);GetWindowTextW(control,old.data(),length+1);old.resize(length);if(old!=next){SetWindowTextW(control,next.c_str());InvalidateRect(control,nullptr,FALSE);}
        }
    }
    void update_route_monitor_widgets(){
        if(!IsWindowVisible(hwnd)||IsIconic(hwnd))return;
        auto header_update=[&](int id,const std::string& value){if(auto c=GetDlgItem(hwnd,id)){const auto wanted=wide(value);const auto n=GetWindowTextLengthW(c);std::wstring current(static_cast<std::size_t>(n)+1,0);GetWindowTextW(c,current.data(),n+1);current.resize(n);if(current!=wanted){SetWindowTextW(c,wanted.c_str());InvalidateRect(c,nullptr,FALSE);}}};
        const auto header_sample=route_monitor.snapshot();const auto rx=header_sample.active&&header_sample.rx_per_sec?traffic_bytes(*header_sample.rx_per_sec,true):"—",tx=header_sample.active&&header_sample.tx_per_sec?traffic_bytes(*header_sample.tx_per_sec,true):"—";
        header_update(25001,"↓ "+rx);header_update(25002,"↑ "+tx);header_update(25004,"↓ "+rx+"   ↑ "+tx);header_update(25005,route_phase==RouteHostPhase::ready?"●  Туннель: активен":"○  Туннель: выключен");header_update(25006,route_header_dns);
        if(auto status=GetDlgItem(hwnd,25005)){DWORD_PTR d=0;if(GetWindowSubclass(status,skin_proc,1,&d))reinterpret_cast<Skin*>(d)->palette.text=route_phase==RouteHostPhase::ready?palette.accent:palette.muted;}
        header_update(25007,(route_phase==RouteHostPhase::ready?"Маршрутов: ":"Настроено: ")+route_header_count);
        if(auto graph=GetDlgItem(hwnd,25003))InvalidateRect(graph,nullptr,FALSE);
        if(root!=0&&root!=1)return;
        auto update=[&](int id,const std::string& value){if(auto c=GetDlgItem(viewport,id)){SetWindowTextW(c,wide(value).c_str());InvalidateRect(c,nullptr,FALSE);}};
        if(root==0){auto sample=header_sample;update(5350,sample.active&&sample.rx_per_sec?traffic_bytes(*sample.rx_per_sec,true):"—");update(5351,sample.active&&sample.tx_per_sec?traffic_bytes(*sample.tx_per_sec,true):"—");if(auto graph=GetDlgItem(viewport,5352))InvalidateRect(graph,nullptr,FALSE);return;}
        if(state().page=="route-pools"){
            auto pools=route_host.card_pool_telemetry();
            if(pool_shape(pools)!=route_pool_shape){build();return;}
            for(std::size_t i=0;i<pools.size();++i){
                const auto& p=pools[i];update(5110+static_cast<int>(i)*32,pool_preference(p));
                for(std::size_t n=0;n<p.count;++n)update(5111+static_cast<int>(i)*32+static_cast<int>(n),pool_row_observation(p,n));
            }
            return;
        }
        if(state().page=="route-traffic"){
            auto rows=current_route_traffic();if(traffic_shape(rows)!=route_traffic_shape){build();return;}
            for(std::size_t i=0;i<6&&route_traffic_page*6+i<rows.size();++i){const auto& row=rows[route_traffic_page*6+i];update(25510+static_cast<int>(i)*2,"Всего: "+route_traffic_totals(row));update(25511+static_cast<int>(i)*2,"Скорость: "+route_traffic_rates(row));}return;
        }
        if(state().page!="route-monitor")return;
        auto sample=route_monitor.snapshot();
        update(4670,route_status_text()+(route_host.stage().empty()?"":" · "+route_host.stage()));update(4671,monitor_status(sample));update(4672,monitor_total(sample));update(4673,monitor_speed(sample));update(4674,monitor_errors(sample));
        if(auto graph=GetDlgItem(viewport,4675))InvalidateRect(graph,nullptr,FALSE);if(auto save=GetDlgItem(viewport,4676))EnableWindow(save,sample.last_ms!=0);
    }
    static LRESULT CALLBACK route_spark_proc(HWND control,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){
        auto* app=reinterpret_cast<App*>(data);if(msg==WM_PAINT||msg==WM_PRINTCLIENT){PAINTSTRUCT ps{};HDC dc=msg==WM_PAINT?BeginPaint(control,&ps):reinterpret_cast<HDC>(wp);RECT r{};GetClientRect(control,&r);auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};auto background=CreateSolidBrush(rgb(app->palette.panel));FillRect(dc,&r,background);DeleteObject(background);const auto sample=app->route_monitor.snapshot();double peak=1;bool measured=false;
            if(sample.active)for(const auto& p:sample.points){if(p.rx_per_sec){peak=std::max(peak,*p.rx_per_sec);measured=true;}if(p.tx_per_sec){peak=std::max(peak,*p.tx_per_sec);measured=true;}}const int left=3,right=std::max(4L,r.right-3),top=4,bottom=std::max(5L,r.bottom-4);auto grid=CreatePen(PS_SOLID,1,rgb(app->palette.border));auto saved=SelectObject(dc,grid);MoveToEx(dc,left,bottom,nullptr);LineTo(dc,right,bottom);SelectObject(dc,saved);DeleteObject(grid);
            if(sample.active&&measured){auto plot=[&](bool rx,COLORREF tint){auto pen=CreatePen(PS_SOLID,1,tint);auto old=SelectObject(dc,pen);const auto n=sample.points.size(),from=n>60?n-60:0;for(std::size_t i=from;i<n;++i){auto rate=rx?sample.points[i].rx_per_sec:sample.points[i].tx_per_sec;if(!rate)continue;const int x=left+static_cast<int>((right-left)*(i-from)/std::max<std::size_t>(1,n-from-1)),height=static_cast<int>((bottom-top)*(*rate)/peak);MoveToEx(dc,x,bottom,nullptr);LineTo(dc,x,bottom-height);}SelectObject(dc,old);DeleteObject(pen);};plot(false,RGB(65,158,236));plot(true,rgb(app->palette.accent));}else{RECT center{left,top,right,bottom};SetBkMode(dc,TRANSPARENT);SetTextColor(dc,rgb(app->palette.muted));DrawTextW(dc,L"—",-1,&center,DT_CENTER|DT_SINGLELINE|DT_VCENTER);}
            if(msg==WM_PAINT)EndPaint(control,&ps);return 0;}
        if(msg==WM_ERASEBKGND)return 1;if(msg==WM_NCDESTROY)RemoveWindowSubclass(control,route_spark_proc,id);return DefSubclassProc(control,msg,wp,lp);
    }
    static LRESULT CALLBACK route_meter_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
        auto* app=reinterpret_cast<App*>(data);
        if(msg==WM_PAINT||msg==WM_PRINTCLIENT){
            PAINTSTRUCT ps{};HDC dc=msg==WM_PAINT?BeginPaint(hwnd,&ps):reinterpret_cast<HDC>(wp);RECT r{};GetClientRect(hwnd,&r);auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};
            auto background=CreateSolidBrush(rgb(app->palette.panel));FillRect(dc,&r,background);DeleteObject(background);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,rgb(app->palette.text));
            auto sample=app->route_monitor.snapshot();double peak=1;bool measured=false;for(const auto& p:sample.points){if(p.rx_per_sec){peak=std::max(peak,*p.rx_per_sec);measured=true;}if(p.tx_per_sec){peak=std::max(peak,*p.tx_per_sec);measured=true;}}
            if(!measured){
                // Keep the approved chart structure even with no samples. No values or waveform are manufactured.
                const int left=12,right=std::max(13L,r.right-12),top=23,bottom=std::max(24L,r.bottom-24);
                auto grid=CreatePen(PS_SOLID,1,rgb(app->palette.border));auto old=SelectObject(dc,grid);
                for(int i=0;i<=5;++i){int y=top+(bottom-top)*i/5;MoveToEx(dc,left,y,nullptr);LineTo(dc,right,y);}
                for(int i=0;i<=8;++i){int x=left+(right-left)*i/8;MoveToEx(dc,x,top,nullptr);LineTo(dc,x,bottom);}
                SelectObject(dc,old);DeleteObject(grid);
                RECT center{left,top,right,bottom};SetTextColor(dc,rgb(app->palette.muted));DrawTextW(dc,L"Нет измеренной скорости",-1,&center,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
                SetTextColor(dc,rgb(app->palette.accent));TextOutW(dc,left,r.bottom-19,L"↓ RX",4);SetTextColor(dc,RGB(65,158,236));TextOutW(dc,left+67,r.bottom-19,L"↑ TX",4);
            }
            else{
                int left=8,right=std::max(9L,r.right-8),top=26,bottom=std::max(27L,r.bottom-20);auto grid=CreatePen(PS_SOLID,1,rgb(app->palette.border));auto old=SelectObject(dc,grid);
                for(int i=0;i<4;++i){int y=top+(bottom-top)*i/3;MoveToEx(dc,left,y,nullptr);LineTo(dc,right,y);}SelectObject(dc,old);DeleteObject(grid);
                auto scale=wide("Пик шкалы "+traffic_bytes(peak,true));TextOutW(dc,left,5,scale.c_str(),static_cast<int>(scale.size()));
                auto plot=[&](bool rx,COLORREF color){auto pen=CreatePen(PS_SOLID,2,color);auto saved=SelectObject(dc,pen);bool have=false;for(std::size_t i=0;i<sample.points.size();++i){auto rate=rx?sample.points[i].rx_per_sec:sample.points[i].tx_per_sec;if(!rate){have=false;continue;}int x=left+static_cast<int>((right-left)*i/119),y=bottom-static_cast<int>((bottom-top)*(*rate)/peak);if(have)LineTo(dc,x,y);else{MoveToEx(dc,x,y,nullptr);SetPixel(dc,x,y,color);}have=true;}SelectObject(dc,saved);DeleteObject(pen);};
                plot(true,rgb(app->palette.accent));plot(false,RGB(65,158,236));SetTextColor(dc,rgb(app->palette.accent));TextOutW(dc,8,r.bottom-17,L"↓ RX",4);SetTextColor(dc,RGB(65,158,236));TextOutW(dc,75,r.bottom-17,L"↑ TX",4);
            }
            if(msg==WM_PAINT)EndPaint(hwnd,&ps);return 0;
        }
        if(msg==WM_ERASEBKGND)return 1;if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,route_meter_proc,7);return DefSubclassProc(hwnd,msg,wp,lp);
    }
    void save_route_snapshot(){
        auto sample=route_monitor.snapshot();if(!sample.last_ms)throw std::runtime_error("Нет измерений для отчёта");
        Report r;r.title="Маршрутизация · счётчики туннеля";r.target="local://route-monitor";r.started=utc_now();r.finished=r.started;r.state=TaskState::completed;r.result="measured";
        r.facts.push_back({"Wintun","observed",monitor_status(sample)+"\r\n"+monitor_total(sample)+"\r\n"+monitor_speed(sample)+"\r\n"+monitor_errors(sample)+"\r\nАгрегатные счётчики адаптера, не измерение отдельных карточек или доступности сайта.",0});persist(r);show_report(r.id);
    }
    float route_monitor_view(float w){
        sync_route_monitor();auto sample=route_monitor.snapshot();float y=8;
        label("Мониторинг маршрутизации",0,y,w,38,23,true);y+=46;
        auto text_label=[&](std::string text,int id,float height,float size,bool bold=false){auto c=label(text,0,y,w,height,size,bold);SetWindowLongPtrW(c,GWLP_ID,id);y+=height+5;};
        text_label(route_status_text()+(route_host.stage().empty()?"":" · "+route_host.stage()),4670,36,16,true);if(!route_feedback.empty()){label("Последняя причина: "+safe_route_note(route_feedback),0,y,w,68,14,true,false,palette.muted);y+=75;}if(route_recovery_required)y=route_recovery_controls(w,y);if(!route_restore_note.empty())text_label(route_restore_note,25471,45,13);text_label(monitor_status(sample),4671,42,14);
        text_label(monitor_total(sample),4672,36,15,true);text_label(monitor_speed(sample),4673,34,16,true);
        auto graph=widget(L"STATIC","График реальных счётчиков туннеля",4675,0,y,w,170,SS_NOTIFY);SetWindowSubclass(graph,route_meter_proc,7,reinterpret_cast<DWORD_PTR>(this));y+=178;
        text_label(monitor_errors(sample),4674,46,13);label("Счётчики адаптера Контур с первого доступного замера, включая служебный трафик. Не статистика отдельных карточек или сервера. Адреса и содержимое не записываются.",0,y,w,70,12,false,false,palette.muted);y+=78;
        button("Серверы карточек",0,y,(w-8)/2,36,[&]{push("route-pools");},false,nullptr,5101);button("Трафик карточек",(w+8)/2,y,(w-8)/2,36,[&]{route_traffic_page=0;push("route-traffic");},false,nullptr,25500);y+=44;
        button("Подключения приложений",0,y,w,36,[&]{prepare_app_socket_view();push("route-app-sockets");},false,nullptr,25550);y+=44;
        button("Сохранить текущий отчёт",0,y,w,36,[&]{save_route_snapshot();},false,nullptr,4676);if(auto save=GetDlgItem(viewport,4676))EnableWindow(save,sample.last_ms!=0);y+=46;
        label("Последние события сеанса",0,y,w,29,18,true);y+=35;
        if(route_events.empty()){label("Событий пока нет.",0,y,w,30,14);y+=35;}
        for(auto it=route_events.rbegin();it!=route_events.rend()&&static_cast<std::size_t>(it-route_events.rbegin())<12;++it){const auto event=it->first+" · "+it->second;const float height=event.size()>200?94.f:45.f;auto line=label(event,0,y,w,height,13,false,false,palette.muted);full_tooltip(line,event);y+=height+6;}
        return y+10;
    }
    void save_route_options(){
        if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно");
        store->set("route-fallback-v1",route_fallback);store->set("route-default-profile-v1",route_default_profile);store->set("route-common-dns-v1",route_dns);store->set("route-dns-via-default-v1",route_dns_via_default?"1":"0");
    }
    void stop_auto_modules(){
        if(route_started_dpi){dpi_core.stop();dpi_phase=GatewayPhase::off;KillTimer(hwnd,dpi_timer);}
        if(route_started_tor){tor_core.stop();tor_phase=TorPhase::off;tor_progress=0;KillTimer(hwnd,tor_timer);}
        if(route_started_i2p){bool clean=i2p_core.stop();i2p_phase=clean?GatewayPhase::off:GatewayPhase::error;KillTimer(hwnd,i2p_timer);}
        route_started_dpi=route_started_tor=route_started_i2p=false;
    }
    static std::string safe_route_note(std::string value){if(value.size()>1024)value.resize(1024);if(value.find("://")!=std::string::npos||value.find('\\')!=std::string::npos||value.find('@')!=std::string::npos)return "Детали маршрута скрыты; смотрите этап и результат восстановления.";return value;}
    static bool recovery_yes(const Json& value,const char* key){auto it=value.find(key);return it!=value.end()&&it->is_boolean()&&it->get<bool>();}
    static std::string recovery_summary(const Json& value){auto flag=[&](const char* key){auto it=value.find(key);return it==value.end()||!it->is_boolean()?std::string("не проверено"):it->get<bool>()?"подтверждено":"не совпадает";};std::string text="Исходный снимок: "+(value.contains("baseline_valid")&&value.at("baseline_valid").is_boolean()&&!value.at("baseline_valid").get<bool>()?std::string("отсутствует"):flag("baseline_valid"))+" · прежний host отсутствует: "+flag("host_absent")+" · его дочерние ядра отсутствуют: "+flag("route_children_absent")+"\r\nАдаптер отсутствует: "+flag("adapter_absent")+" · маршруты: "+flag("routes_match")+" · DNS: "+flag("dns_match")+" · WFP: "+flag("wfp_match")+" · HTTPS: "+flag("ordinary_https");
        for(const auto& [key,title]:std::array<std::pair<const char*,const char*>,6>{{{"contour_named_adapters","Адаптеров с именем Contour"},{"default_route_count","Маршрутов по умолчанию"},{"dns_interface_count","DNS-интерфейсов"},{"xray_guard_count","Xray WFP-подслоёв"},{"other_named_route_hosts","Других процессов ContourRouteHost.exe"},{"named_xray_processes","Процессов xray.exe (не обязательно Контур)"}}})if(value.contains(key)&&value.at(key).is_number_unsigned())text+="\r\n"+std::string(title)+": "+std::to_string(value.at(key).get<std::uint64_t>());if(value.contains("legacy_current_clean")){text+="\r\nТекущая чистая сеть: "+flag("legacy_current_clean")+" · физический egress: "+flag("legacy_egress_valid");if(value.contains("legacy_egress_name"))text+="\r\nАдаптер: "+value.value("legacy_egress_name",std::string{})+" · DNS: "+value.value("legacy_egress_dns",std::string{});for(const auto& [key,title]:std::array<std::pair<const char*,const char*>,4>{{{"legacy_peer_routes","Маршруты peer"},{"legacy_peer_addresses","Адреса peer"},{"legacy_peer_dns","DNS peer"},{"legacy_ambiguous_wintun","Другие активные туннели"}}})if(value.contains(key)&&value.at(key).is_number_unsigned())text+=" · "+std::string(title)+": "+std::to_string(value.at(key).get<std::uint64_t>());}
        return text;}
    void save_route_diagnostic(){if(!store||store->readonly())return;try{store->set("system-route-last-diagnostic-v1",Json{{"when",utc_now()},{"stage",route_host.stage()},{"detail",safe_route_note(route_feedback)},{"rollback",route_host.rollback_status()}}.dump());}catch(...){}}
    bool legacy_route_gate()const noexcept{try{return route_recovery_required&&!route_attempted&&store&&!store->readonly()&&store->get("system-route-recovery-v1").empty()&&!route_busy()&&route_host.phase()==RouteHostPhase::off;}catch(...){return false;}}
    Json legacy_restart_saved()const{try{if(store){auto raw=store->get("system-route-legacy-restart-v1");if(!raw.empty())return Json::parse(raw);}}catch(...){}return Json::object();}
    bool legacy_restart_ready()const{return route_restart_observed(legacy_restart_saved(),route_restart_checkpoint());}
    bool legacy_evidence_fresh(const Json& assessment)const{
        try{if(!legacy_route_gate()||!recovery_yes(assessment,"legacy_current_clean")||!assessment.contains("boot")||!route_restart_observed(legacy_restart_saved(),assessment.at("boot")))return false;
            auto current=route_restart_checkpoint();const auto& prior=assessment.at("boot");auto now=current.at("uptime_ms").get<std::uint64_t>(),then=prior.at("uptime_ms").get<std::uint64_t>();auto wall=current.at("observed_100ns").get<std::uint64_t>(),observed=prior.at("observed_100ns").get<std::uint64_t>();
            return now>=then&&now-then<=90000&&wall>=observed&&wall-observed<=1200000000ULL&&assessment.value("legacy_current_digest",std::string{}).size()==64;
        }catch(...){return false;}
    }
    void prepare_legacy_restart(){
        if(!legacy_route_gate()||route_recovery_busy)return;
        if(MessageBoxW(hwnd,L"Подготовить новый контрольный снимок времени загрузки? После этого выполните обычную команду Windows «Перезагрузка» самостоятельно. Сеть и блокировка не меняются.",L"Контур · восстановление",MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)!=IDYES)return;
        auto checkpoint=route_restart_checkpoint();if(checkpoint.value("uptime_ms",0ULL)<30000)throw std::runtime_error("Слишком скоро после загрузки; подготовьте проверку через 30 секунд");
        store->set("system-route-legacy-restart-v1",checkpoint.dump());
        route_recovery_note="Контрольная точка сохранена. Выполните штатную Перезагрузку Windows, откройте Контур и нажмите «Проверить с администратором». Маршрутизация заблокирована.";build();
    }
    void accept_legacy_current(){
        Json assessment;{std::lock_guard lock(route_recovery_mutex);assessment=route_recovery_result;}
        if(!legacy_evidence_fresh(assessment)){route_recovery_note="Нужна свежая повышенная проверка после документированного перезапуска. Блокировка сохранена.";build();return;}
        auto text="Текущая сеть проверена после обычного перезапуска. Адаптер: "+assessment.value("legacy_egress_name",std::string("неизвестно"))+"\r\nDNS: "+assessment.value("legacy_egress_dns",std::string("неизвестно"))+"\r\nСтарого исходного снимка нет: прежнее состояние доказать невозможно. Вы принимаете именно эту текущую сеть как НОВУЮ точку отсчёта? Маршрутизация останется выключенной. Будет выполнена повторная read-only проверка.";
        if(MessageBoxW(hwnd,wide(text).c_str(),L"Контур · новая исходная сеть",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)!=IDYES)return;
        legacy_accept_digest=assessment.value("legacy_current_digest",std::string{});begin_route_recovery(true,true);
    }
    void begin_route_recovery(bool elevated,bool accept_legacy=false){
        if(exiting||!route_recovery_required||route_recovery_busy||route_busy()||!store||store->readonly())return;
        Json receipt;try{auto raw=store->get("system-route-recovery-v1");if(!raw.empty())receipt=Json::parse(raw);}catch(...){}
        if(elevated&&!accept_legacy&&MessageBoxW(hwnd,L"Выполнить только чтение состояния адаптеров, маршрутов, DNS и WFP с правами администратора? Сетевые настройки не изменяются.",L"Проверка восстановления",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        if(accept_legacy&&(!elevated||!legacy_route_gate()||legacy_accept_digest.size()!=64))return;legacy_accept_requested=accept_legacy;
        if(route_recovery_worker.joinable())route_recovery_worker.join();route_recovery_busy=true;route_recovery_note="Проверяем фактическое состояние без изменения сети…";build();
        route_recovery_worker=std::jthread([this,receipt=std::move(receipt),elevated](std::stop_token stop){Json result;std::string error;try{result=elevated?inspect_route_recovery_elevated(receipt,error):assess_route_recovery(receipt,true,stop);}catch(...){error="Проверка состояния недоступна";}if(stop.stop_requested())return;{std::lock_guard lock(route_recovery_mutex);route_recovery_result=std::move(result);route_recovery_error=std::move(error);}PostMessageW(hwnd,recovery_message,0,0);});
    }
    void finish_route_recovery(){
        if(route_recovery_worker.joinable())route_recovery_worker.join();route_recovery_busy=false;const bool accept_legacy=std::exchange(legacy_accept_requested,false);const auto accepted_digest=std::exchange(legacy_accept_digest,std::string{});Json result;std::string error;{std::lock_guard lock(route_recovery_mutex);result=route_recovery_result;error=route_recovery_error;}
        const bool confirmed=recovery_yes(result,"confirmed")&&recovery_yes(result,"baseline_valid")&&recovery_yes(result,"host_absent")&&recovery_yes(result,"route_children_absent")&&recovery_yes(result,"adapter_absent")&&recovery_yes(result,"routes_match")&&recovery_yes(result,"dns_match")&&recovery_yes(result,"wfp_match")&&recovery_yes(result,"ordinary_https");
        if(store&&!store->readonly())try{store->set("system-route-last-recovery-v1",result.dump());if(confirmed&&route_recovery_required&&!route_busy()&&route_host.accept_verified_recovery(result)){store->set("system-route-pending-v1","0");route_attempted=false;route_recovery_required=false;stop_auto_modules();route_recovery_note="Исходное состояние и обычный HTTPS подтверждены. Маршрутизация остаётся выключенной.";route_feedback="Восстановление подтверждено; повторный запуск только вручную.";}}catch(...){error="Не удалось сохранить подтверждение восстановления";}
        if(accept_legacy&&legacy_evidence_fresh(result)&&result.value("legacy_current_digest",std::string{})==accepted_digest)try{
            // Write explicit evidence and OFF intent before clearing the legacy gate. Never manufacture a historic receipt.
            intent.user_routing(false);save_runtime_intent();store->set("system-route-legacy-accepted-v1",Json{{"when",utc_now()},{"kind","explicit-new-current-baseline"},{"assessment",result},{"restart_checkpoint",legacy_restart_saved()}}.dump());store->set("system-route-pending-v1","0");
            route_recovery_required=false;route_attempted=false;route_recovery_note="Принята новая исходная сеть; историческое восстановление не подтверждалось. Маршрутизация выключена.";route_feedback=route_recovery_note;
        }catch(...){error="Новая исходная сеть не сохранена; блокировка остаётся.";}
        else if(accept_legacy)error="Повторная проверка не совпала с показанным состоянием. Блокировка сохранена.";
        if(route_recovery_required){const bool legacy=store&&store->get("system-route-recovery-v1").empty();route_recovery_note=(error.empty()?(legacy?"Старый формат: нет снимка до запуска, сравнение невозможно. Текущие наблюдения ниже, они не подтверждают прежнее состояние. Выполните проверку с администратором и экспортируйте JSON для диагностики; не запускайте маршрут повторно.":"Восстановление не доказано. Сетевые настройки не изменялись."):safe_route_note(error))+"\r\n"+recovery_summary(result);}
        route_events.emplace_back(utc_now(),route_recovery_note);if(route_events.size()>48)route_events.erase(route_events.begin());tray();if(IsWindowVisible(hwnd))build();
    }
    void export_route_recovery(){auto path=file_dialog(true,L"Диагностика JSON\0*.json\0\0",L"json");if(path.empty())return;Json evaluation;{std::lock_guard lock(route_recovery_mutex);evaluation=route_recovery_result;}if(evaluation.empty()&&store)try{auto saved=store->get("system-route-last-recovery-v1");if(!saved.empty())evaluation=Json::parse(saved);}catch(...){}Json rollback=route_host.rollback_status();std::string stage=route_host.stage(),detail=safe_route_note(route_feedback);if(store&&rollback.empty())try{auto raw=store->get("system-route-last-diagnostic-v1");if(!raw.empty()){auto saved=Json::parse(raw);rollback=saved.value("rollback",Json::object());stage=saved.value("stage",stage);detail=safe_route_note(saved.value("detail",detail));}}catch(...){}Json document={{"version",1},{"when",utc_now()},{"status",route_status_text()},{"stage",stage},{"detail",detail},{"rollback",rollback},{"assessment",evaluation}};auto temporary=path;temporary+=L".contour.tmp";if(std::filesystem::exists(temporary))throw std::runtime_error("Временный файл диагностики уже существует");{std::ofstream out(temporary,std::ios::binary);auto text=document.dump(2);out.write(text.data(),static_cast<std::streamsize>(text.size()));if(!out)throw std::runtime_error("Не удалось записать диагностику");}if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){std::filesystem::remove(temporary);throw std::runtime_error("Не удалось сохранить диагностику");}}
    float route_recovery_controls(float w,float y){if(!route_recovery_required)return y;const auto note=route_recovery_note.empty()?std::string("Исходное состояние не подтверждено; повторный запуск заблокирован."):route_recovery_note;const float nh=note.size()>650?250.f:note.size()>300?190.f:note.size()>160?110.f:62.f;panel(0,y,w,nh+8);auto message=label(note,10,y+7,w-20,nh,13,true,true,palette.muted);full_tooltip(message,note);y+=nh+16;const float bw=w>=730?dashboard::cell(w,3,8):w;auto check=dense_button("Проверить восстановление","Проверить · только чтение",0,y,bw,35,[&]{begin_route_recovery(false);},true,25060);EnableWindow(check,!route_recovery_busy);if(w<730)y+=43;auto elevated=dense_button("Проверить восстановление с администратором","Проверить с администратором",w>=730?bw+8:0,y,bw,35,[&]{begin_route_recovery(true);},false,25061);EnableWindow(elevated,!route_recovery_busy);if(w<730)y+=43;dense_button("Экспорт диагностики восстановления","Экспорт диагностики",w>=730?2*(bw+8):0,y,bw,35,[&]{export_route_recovery();},false,25062);y+=43;
        if(legacy_route_gate()){
            const bool restarted=legacy_restart_ready();Json assessment;{std::lock_guard lock(route_recovery_mutex);assessment=route_recovery_result;}
            label(restarted?"Штатный перезапуск после контрольной точки обнаружен. Подтвердите текущее состояние только повышенной проверкой.":"Старый снимок отсутствует. 1. Запишите контрольную точку. 2. Перезагрузите Windows самостоятельно. 3. Повышенная проверка текущей сети.",0,y,w,65,13,false,false,palette.muted);y+=72;
            auto prepare=button("Подготовить проверку после перезапуска",0,y,w,36,[&]{prepare_legacy_restart();},false,nullptr,25063);EnableWindow(prepare,!route_recovery_busy&&!restarted);y+=43;
            auto accept=button("Принять текущую проверенную сеть как новую исходную",0,y,w,38,[&]{accept_legacy_current();},true,nullptr,25064);EnableWindow(accept,!route_recovery_busy&&legacy_evidence_fresh(assessment));y+=47;
        }return y;}
    void finish_route_attempt(){
        save_route_diagnostic();
        if(route_attempted&&route_host.rollback_confirmed()){if(store&&!store->readonly())store->set("system-route-pending-v1","0");route_attempted=false;route_recovery_required=false;stop_auto_modules();}
        else if(route_attempted){cancel_route_waits();route_restore_note="Автовосстановление не продолжится: требуется подтвердить восстановление сети.";route_recovery_required=true;route_recovery_note="Приватный host не подтвердил восстановление. Выполняется только чтение исходного снимка.";if(!exiting)begin_route_recovery(false);}
    }
    std::string effective_route_dns(){
        if(route_dns!="auto")return route_dns;
        if(route_fallback!="direct"||!store)return "google";
        const auto cards=routing_cards(*store);bool smart=false;
        for(const auto& card:cards)if(card.enabled){
            smart|=card.mode==CardMode::smart_dns;
            if(card.mode==CardMode::server||card.mode==CardMode::tor||card.mode==CardMode::i2p)return "google";
        }
        return smart?"system":"google";
    }
    std::string route_dns_label(){
        auto mode=effective_route_dns();
        std::string label=mode=="system"?"Системный DNS":mode=="cloudflare"?"Cloudflare DoH":"Google DoH";
        return route_dns=="auto"?"Авто · "+label:label;
    }
    void launch_route_host(){
        if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно");
        auto request=make_tunnel_request(*store,route_fallback,route_default_profile,effective_route_dns(),route_fallback=="server"&&route_dns_via_default,dpi_core.port(),tor_core.port(),i2p_core.port());
        // Preflight before elevation; the elevated host independently verifies the same semantic request and actual listener owners.
        auto process=[](const std::string& raw){return canonical_executable(std::filesystem::path(wide(raw)));};
        auto module=[&](const std::string& type,unsigned short port){if(type=="dpi"&&dpi_core.poll()==GatewayPhase::listening&&dpi_core.port()==port)return canonical_executable(bundled_dpi());if(type=="tor"&&tor_core.poll()==TorPhase::ready&&tor_core.port()==port)return canonical_executable(bundled_tor());if(type=="i2p"&&i2p_core.poll()==GatewayPhase::listening&&i2p_core.port()==port)return canonical_executable(bundled_i2p());throw std::runtime_error("Локальный шлюз не подтверждён");};
        (void)parse_tunnel_request(request,read_registry(L"dns-registry.json"),"Contour-check","12345678-1234-1234-1234-123456789abc",process,module);
        store->set("system-route-recovery-v1","");store->set("system-route-pending-v1","1");route_attempted=true;route_pending=false;
        route_pool_display.clear();route_traffic_names.clear();const auto cards=routing_cards(*store);for(const auto& card:cards)if(card.enabled)route_traffic_names.emplace(card.id,card.name);
        if(std::any_of(cards.begin(),cards.end(),[](const auto& c){return c.enabled&&(c.rotation_seconds||c.score_best);})){
            std::map<std::string,std::string> labels;for(const auto& p:saved_profiles(*store))labels.emplace(p.id,p.protocol+" · "+p.host+":"+std::to_string(p.port));
            auto local_label=[&](const std::string& id){auto it=labels.find(id);return it==labels.end()?std::string("Сервер удалён"):it->second;};
            for(const auto& card:cards)if(card.enabled&&(card.rotation_seconds||card.score_best)){
                RoutePoolDisplay display;display.name=card.name;display.labels.push_back(local_label(card.profile_id));
                for(const auto& id:card.reserve)display.labels.push_back(local_label(id));
                route_pool_display.emplace(card.id,std::move(display));
            }
        }
        const auto recovery_directory=directory;route_host.start(std::move(request),[recovery_directory](const Json& receipt){if(!valid_route_recovery_baseline(receipt))return false;return Store::persist_route_recovery_baseline(recovery_directory,receipt.dump());});route_phase=route_host.phase();route_feedback.clear();
    }
    void start_route(bool restoring=false){
        if(!restoring){cancel_route_waits();route_restore_note.clear();}
        if(route_busy()||route_recovery_required||!store||store->readonly())return;
        if(route_check_running){route_feedback="Дождитесь или остановите проверку карточек";build();return;}
        if(scan_exit_running||source_exit_running){route_feedback="Дождитесь завершения проверки выхода прокси";build();return;}
        if(smart_dns_busy()){route_feedback="Остановите локальный шлюз Smart DNS перед включением туннеля";build();return;}
        if(dns_registry_running||dns_access_running){route_feedback="Дождитесь завершения текущей операции Smart DNS";build();return;}
        auto cards=routing_cards(*store);route_need_dpi=route_need_tor=route_need_i2p=false;unsigned enabled=0;
        for(const auto& card:cards)if(card.enabled){++enabled;if(card.mode==CardMode::dpi)route_need_dpi=true;if(card.mode==CardMode::tor)route_need_tor=true;if(card.mode==CardMode::i2p)route_need_i2p=true;}
        if(!enabled){route_feedback="Включите хотя бы одну карточку";build();return;}
        if(route_fallback=="server"&&route_default_profile.empty()){route_feedback="Выберите сервер для остальных приложений";build();return;}
        std::wstring explanation=L"Контур запустит системный туннель Wintun через подтверждение администратора. ";
        explanation+=route_fallback=="block"?L"Программы без карточки будут заблокированы.":route_fallback=="server"?L"Остальные программы направятся через выбранный сервер.":L"Остальные программы пойдут напрямую.";
        if(std::any_of(cards.begin(),cards.end(),[](const auto& c){return c.enabled&&c.auto_reserve&&!c.reserve.empty();}))explanation+=L" Автозамена проверяет HTTPS-соединение через выбранные серверы; если ни один не отвечает, карточка блокирует трафик.";
        if(std::any_of(cards.begin(),cards.end(),[](const auto& c){return c.enabled&&(c.rotation_seconds||c.score_best);}))explanation+=L" Для карточек с ротацией или рейтингом поддерживаются только новые TCP-соединения; UDP и QUIC блокируются. Уже открытые соединения не переносятся.";
        if(effective_route_dns()=="system")explanation+=L" Для обычных доменов останется DNS текущей сети (без дополнительного DoH); выбранные зоны Smart DNS используют свои провайдеры.";
        if(route_fallback=="direct"&&std::any_of(cards.begin(),cards.end(),[](const auto& card){return card.enabled&&card.mode==CardMode::smart_dns;}))explanation+=L" Контроль обычной связи HTTPS до и после включения; при подтверждённой потере связи туннель будет остановлен.";
        explanation+=L" При остановке проверяется восстановление маршрутов. Подключение может временно изменить доступ к сети. Запустить?";
        if(route_need_tor||route_need_i2p)explanation+=L" Для частных зон используется синтетический локальный DNS; обычный DNS их не получает. После отключения может понадобиться заново открыть браузер. Это не Tor Browser."; 
        if(intent.restore)explanation+=L" Состояние сохраняется до ручного отключения; после нового входа Windows потребуется UAC.";
        if(!restoring&&MessageBoxW(hwnd,explanation.c_str(),L"Контур · системная маршрутизация",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        route_stop_requested=false;route_active_config_identity=route_restore_config_identity();{auto physical=read_physical_route_network();route_active_physical_identity=physical.ready&&!physical.other_route?physical.identity:std::string{};}
        ++route_epoch;route_pending=true;route_feedback.clear();
        SetTimer(hwnd,route_timer,500,nullptr);
        try{if(route_need_dpi){dpi_phase=dpi_core.poll();if(dpi_phase==GatewayPhase::off||dpi_phase==GatewayPhase::error){dpi_running=dpi_selected_options();dpi_core.start(bundled_dpi(),dpi_running);dpi_phase=dpi_core.poll();route_started_dpi=true;}SetTimer(hwnd,dpi_timer,350,nullptr);}
        if(route_need_tor&&tor_core.poll()!=TorPhase::ready){if(tor_phase!=TorPhase::starting&&tor_phase!=TorPhase::bootstrapping){tor_core.start(bundled_tor(),directory/L"Tor",true);route_started_tor=true;}tor_phase=tor_core.poll();SetTimer(hwnd,tor_timer,800,nullptr);}
        if(route_need_i2p){i2p_phase=i2p_core.poll();if(i2p_phase==GatewayPhase::off||i2p_phase==GatewayPhase::error){i2p_core.start(bundled_i2p(),directory/L"I2P",true);i2p_phase=i2p_core.poll();route_started_i2p=true;}SetTimer(hwnd,i2p_timer,800,nullptr);}
        }catch(const std::exception& e){route_pending=false;stop_auto_modules();route_feedback=e.what();KillTimer(hwnd,route_timer);build();return;}refresh_route();build();
    }
    void stop_route(){
        cancel_route_waits();route_restore_note="Автовосстановление отключено вручную.";
        ++route_epoch;route_stop_requested=true;intent.user_routing(false);try{save_runtime_intent();}catch(...){MessageBoxW(hwnd,L"Остановка продолжится, но выключенное состояние не сохранено. Проверьте настройки перед следующим запуском.",L"Контур",MB_ICONWARNING);}
        if(!route_busy()){route_feedback="Восстановление маршрутизации отключено";build();return;}
        if(route_pending){route_pending=false;stop_auto_modules();route_feedback="Подключение отменено";route_phase=RouteHostPhase::off;sync_route_monitor();KillTimer(hwnd,route_timer);tray();build();return;}
        route_host.request_stop();route_monitor.select({});route_feedback="Остановка…";build();
    }
    void refresh_route(){
        bool changed=false;
        if(route_pending){
            try{
                if(route_need_dpi){dpi_phase=dpi_core.poll();if(dpi_phase==GatewayPhase::error||dpi_phase==GatewayPhase::off)throw std::runtime_error("DPI не подтвердил локальный шлюз");}
                if(route_need_tor){tor_phase=tor_core.poll();if(tor_phase==TorPhase::error||tor_phase==TorPhase::off)throw std::runtime_error("Tor не подключился к сети");}
                if(route_need_i2p){i2p_phase=i2p_core.poll();if(i2p_phase==GatewayPhase::error||i2p_phase==GatewayPhase::off)throw std::runtime_error("I2P не подтвердил локальный шлюз");}
                if((!route_need_dpi||dpi_phase==GatewayPhase::listening)&&(!route_need_tor||tor_phase==TorPhase::ready)&&(!route_need_i2p||i2p_phase==GatewayPhase::listening)){launch_route_host();changed=true;}
            }catch(const std::exception& e){route_pending=false;route_feedback=e.what();stop_auto_modules();if(route_attempted&&route_host.rollback_confirmed())finish_route_attempt();changed=true;}
        }
        auto phase=route_host.phase();
        if(phase!=route_phase&&!route_pending){++route_epoch;route_phase=phase;changed=true;if(phase==RouteHostPhase::error||phase==RouteHostPhase::off){route_pool_display.clear();route_traffic_names.clear();}if(phase==RouteHostPhase::error||phase==RouteHostPhase::off){auto detail=route_host.error();if(!detail.empty())route_feedback=safe_route_note(detail);save_route_diagnostic();}if(phase==RouteHostPhase::ready&&!route_stop_requested&&!intent.routing){intent.user_routing(true);try{save_runtime_intent();}catch(...){route_feedback="Маршрут включён, но сохранить состояние не удалось";}}}
        if(!route_pending&&(phase==RouteHostPhase::off||phase==RouteHostPhase::error)){if(route_attempted){finish_route_attempt();changed=true;}KillTimer(hwnd,route_timer);}
        sync_route_monitor();if(changed){tray();if(IsWindowVisible(hwnd)&&(root==0||(root==1&&(state().page=="tool:keys"||state().page=="route-monitor"||state().page=="route-pools"||state().page=="route-settings"))))build();else update_route_monitor_widgets();}else update_route_monitor_widgets();
    }
    float default_server_view(float w){
        label("Сервер по умолчанию",0,8,w,34,21,true);float y=54;
        if(store)for(const auto& p:saved_profiles(*store)){auto id=p.id;tile(p.protocol,p.host+":"+std::to_string(p.port),0,y,w,61,[this,id]{route_default_profile=id;save_route_options();back();},route_default_profile==id);y+=70;}
        if(y==54){label("Сначала импортируйте серверы.",0,y,w,50,14);y+=60;}return y+10;
    }
    float routing_settings_view(float w){
        label("Настройки маршрутов",0,8,w,36,21,true);
        label(route_busy()?"Маршрутизация активна. Остановите её для изменения параметров.":"Общие правила для программ без карточек и DNS по умолчанию.",0,52,w,58,14,false,false,palette.muted);
        float y=115;const float third=(w-12)/3,half=(w-8)/2;const bool idle=!route_busy();
        label("Программы без карточек",0,y,w,28,16,true);y+=35;
        for(int i=0;i<3;++i){const std::string mode=i==0?"direct":i==1?"block":"server";const std::string title=i==0?"Напрямую":i==1?"Блок":"Сервер";auto ctl=button(title,i*(third+6),y,third,35,[this,mode]{if(!route_busy()){route_fallback=mode;if(mode!="direct"&&route_dns=="system")route_dns="auto";save_route_options();build();}},route_fallback==mode);EnableWindow(ctl,idle);}
        y+=45;if(route_fallback=="server"){auto ctl=button("Сервер: "+selected_server_label(route_default_profile),0,y,w,38,[&]{if(!route_busy())push("route-default-server");});EnableWindow(ctl,idle);y+=45;}
        label("Общий DNS",0,y,w,28,16,true);y+=35;
        auto automatic=button("Авто",0,y,half,34,[&]{if(!route_busy()){route_dns="auto";save_route_options();build();}},route_dns=="auto",nullptr,5330);
        auto system=button("Системный DNS",half+8,y,half,34,[&]{if(!route_busy()&&route_fallback=="direct"){route_dns="system";save_route_options();build();}},route_dns=="system",nullptr,5331);EnableWindow(automatic,idle);EnableWindow(system,idle&&route_fallback=="direct");y+=40;
        auto google=button("Google DoH",0,y,half,34,[&]{if(!route_busy()){route_dns="google";save_route_options();build();}},route_dns=="google");
        auto cloudflare=button("Cloudflare DoH",half+8,y,half,34,[&]{if(!route_busy()){route_dns="cloudflare";save_route_options();build();}},route_dns=="cloudflare");EnableWindow(google,idle);EnableWindow(cloudflare,idle);y+=44;
        label(route_dns_label()+" · Системный DNS применим только при прямом выходе. Выбранные зоны Smart DNS не меняются.",0,y,w,62,13,false,false,palette.muted);y+=68;
        if(route_fallback=="server"){auto ctl=button(route_dns_via_default?"Общий DNS через сервер":"Общий DNS напрямую",0,y,w,36,[&]{if(!route_busy()){route_dns_via_default=!route_dns_via_default;save_route_options();build();}});EnableWindow(ctl,idle);y+=45;}
        label("Smart DNS и отдельные провайдеры назначаются в карточках. Настройка не запускает туннель автоматически.",0,y,w,65,14,false,false,palette.muted);return y+75;
    }
    float routing_server_add_view(float w){
        label("Добавить сервер",0,8,w,36,21,true);
        label("Вставьте ссылку профиля. Ключи остаются в защищённом локальном хранилище.",0,52,w,52,14,false,false,palette.muted);
        auto field=widget(L"EDIT","",target_id,0,112,w,38,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|ES_PASSWORD);
        input=field;SendMessageW(field,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(field,EM_SETLIMITTEXT,4096,0);SendMessageW(field,EM_SETPASSWORDCHAR,L'●',0);
        button("Сохранить сервер",0,160,w,40,[&]{
            struct Secret{std::string value;~Secret(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}} raw{take_gateway_input()};
            if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно");
            profile_feedback=save_profile(*store,raw.value)?"Профиль сохранён":"Профиль уже сохранён";back();
        },true,nullptr,5311);
        return 212;
    }
    void delete_saved_server(const std::string& id){
        const auto require_removable=[&]{if(!store||store->readonly()||route_busy()||route_check_running||gateway_phase==GatewayPhase::starting||gateway_phase==GatewayPhase::listening||scan_running||source_running||subscription_running)throw std::runtime_error("Остановите подключение/проверки перед удалением профиля");
        for(const auto& card:routing_cards(*store))if(card.profile_id==id||std::find(card.reserve.begin(),card.reserve.end(),id)!=card.reserve.end())throw std::runtime_error("Сервер используется карточкой: "+card.name);
        if(route_fallback=="server"&&route_default_profile==id)throw std::runtime_error("Сервер назначен остальным приложениям");
        load_gateway_pool();
        if(gateway_pool_primary==id||std::find(gateway_pool_reserves.begin(),gateway_pool_reserves.end(),id)!=gateway_pool_reserves.end())throw std::runtime_error("Сервер используется пулом");
        auto profiles=saved_profiles(*store);auto it=std::find_if(profiles.begin(),profiles.end(),[&](const auto& p){return p.id==id;});
        if(it==profiles.end())throw std::runtime_error("Профиль не найден");};require_removable();
        if(MessageBoxW(hwnd,L"Удалить этот сохранённый профиль?",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        require_removable();remove_profile_by_id(*store,id);profile_feedback="Сервер удалён";build();
    }
    HWND native_profile_list=nullptr;ProfileListSnapshot native_profile_model;std::string native_profile_page,library_selected_id,scan_selected_id,source_result_selected_id,task_native_selected_id,data_project_native_selected_id,data_report_native_selected_id;std::optional<ProfileListSelection> native_profile_pending;
    bool native_profile_context_current(){
        if(root==2)return state().page.empty()&&state().filter!="Расписание"&&native_profile_page=="tasks";
        if(root==3)return state().page.empty()&&((state().filter=="Проекты"&&native_profile_page=="data-projects")||((state().filter=="История"||state().filter=="Отчёты")&&native_profile_page=="data-reports"));
        return root==1&&state().page==native_profile_page&&(native_profile_page=="route-servers"||native_profile_page=="profile-scan"||(native_profile_page=="routing-sources"&&!source_catalog_first));
    }
    std::string& native_profile_selection(){return native_profile_page=="data-projects"?data_project_native_selected_id:native_profile_page=="data-reports"?data_report_native_selected_id:native_profile_page=="tasks"?task_native_selected_id:native_profile_page=="route-servers"?library_selected_id:native_profile_page=="routing-sources"?source_result_selected_id:scan_selected_id;}
    LRESULT native_profile_notice(const NMHDR* header){
        if(!header||header->hwndFrom!=native_profile_list)return 0;
        if(header->code==LVN_GETDISPINFOW){auto* info=reinterpret_cast<NMLVDISPINFOW*>(const_cast<NMHDR*>(header));auto& item=info->item;if((item.mask&LVIF_TEXT)&&item.pszText&&item.cchTextMax>0){const auto* row=item.iItem>=0?native_profile_model.row(static_cast<std::size_t>(item.iItem)):nullptr;const wchar_t* text=row&&item.iSubItem>=0&&item.iSubItem<6?row->cells[item.iSubItem].c_str():L"";wcsncpy_s(item.pszText,static_cast<std::size_t>(item.cchTextMax),text,_TRUNCATE);}return 0;}
        if(header->code==NM_CUSTOMDRAW)return native_report_item_draw(header);if(rebuilding)return 0;
        if(header->code==LVN_ENDSCROLL&&native_profile_page=="routing-sources"){source_result_range_label();return 0;}
        if(header->code==LVN_ITEMCHANGED||header->code==LVN_ODSTATECHANGED){const auto row=ListView_GetNextItem(native_profile_list,-1,LVNI_SELECTED);if(row>=0)if(auto selection=native_profile_model.select(static_cast<std::size_t>(row));selection&&selection->id!=native_profile_selection()){native_profile_pending=*selection;PostMessageW(hwnd,WM_COMMAND,MAKEWPARAM(25751,0),0);}}
        return 0;
    }
    void native_profile_table(const std::string& page,const std::string& title,float x,float y,float w,float h,std::vector<ProfileListRow> rows,const std::array<const wchar_t*,6>& headings,const std::array<float,6>& shares){
        const auto old=native_profile_list;native_profile_page=page;native_profile_list=widget(WC_LISTVIEWW,title,25750,x,y,w,h,WS_TABSTOP|WS_BORDER|LVS_REPORT|LVS_OWNERDATA|LVS_SINGLESEL|LVS_SHOWSELALWAYS,viewport);if(old!=native_profile_list)SetWindowSubclass(native_profile_list,native_route_list_proc,27,reinterpret_cast<DWORD_PTR>(this));
        ListView_SetExtendedListViewStyle(native_profile_list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_INFOTIP);auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};ListView_SetBkColor(native_profile_list,rgb(palette.panel));ListView_SetTextBkColor(native_profile_list,rgb(palette.panel));ListView_SetTextColor(native_profile_list,rgb(palette.text));SendMessageW(native_profile_list,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);
        const int space=std::max(40,px(w)-GetSystemMetrics(SM_CXVSCROLL)-6);for(int col=0;col<6;++col){const int width=static_cast<int>(space*shares[col]);if(old!=native_profile_list){LVCOLUMNW item{};item.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;item.pszText=const_cast<wchar_t*>(headings[col]);item.cx=width;item.iSubItem=col;SendMessageW(native_profile_list,LVM_INSERTCOLUMNW,col,reinterpret_cast<LPARAM>(&item));}else{wchar_t current[128]{};LVCOLUMNW title{};title.mask=LVCF_TEXT;title.pszText=current;title.cchTextMax=128;if(!SendMessageW(native_profile_list,LVM_GETCOLUMNW,col,reinterpret_cast<LPARAM>(&title))||std::wstring(current)!=headings[col]){title.pszText=const_cast<wchar_t*>(headings[col]);SendMessageW(native_profile_list,LVM_SETCOLUMNW,col,reinterpret_cast<LPARAM>(&title));}ListView_SetColumnWidth(native_profile_list,col,width);}}
        auto& selected=native_profile_selection();const bool different=native_profile_model.replace(std::move(rows));SetPropW(native_profile_list,L"Contour.ViewGeneration",reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(native_profile_model.generation())));if(different||old!=native_profile_list){SendMessageW(native_profile_list,LVM_SETITEMCOUNT,static_cast<WPARAM>(native_profile_model.size()),LVSICF_NOINVALIDATEALL|LVSICF_NOSCROLL);InvalidateRect(native_profile_list,nullptr,FALSE);}
        auto index=native_profile_model.index(selected);if(!index){selected.clear();if(const auto* first=native_profile_model.row(0)){selected=first->id;index=0;}}
        if(index&&ListView_GetNextItem(native_profile_list,-1,LVNI_SELECTED)!=static_cast<int>(*index)){ListView_SetItemState(native_profile_list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);ListView_SetItemState(native_profile_list,static_cast<int>(*index),LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);ListView_EnsureVisible(native_profile_list,static_cast<int>(*index),FALSE);}
    }
    void reveal_explicit_native_profile_selection(const ProfileListSelection& selection){
        if(!native_profile_list||!native_profile_model.current(selection)||native_profile_selection()!=selection.id)return;auto index=native_profile_model.index(selection.id);if(!index||ListView_GetNextItem(native_profile_list,-1,LVNI_SELECTED)!=static_cast<int>(*index))return;
        const auto row=static_cast<int>(*index);ListView_EnsureVisible(native_profile_list,row,FALSE);
        // The child geometry is final now. On owner-data report views the
        // pre-layout visibility can be invalidated by persistent sizing.
        RECT area{},bounds{},header{};auto heading=ListView_GetHeader(native_profile_list);if(GetClientRect(native_profile_list,&area)&&ListView_GetItemRect(native_profile_list,row,&bounds,LVIR_BOUNDS)){
            if(heading&&GetWindowRect(heading,&header))MapWindowPoints(nullptr,native_profile_list,reinterpret_cast<POINT*>(&header),2);else header.bottom=0;
            const auto delta=bounds.bottom>area.bottom?bounds.bottom-area.bottom:bounds.top<header.bottom?bounds.top-header.bottom:0;
            if(delta)ListView_Scroll(native_profile_list,0,delta);
        }
        if(native_profile_page=="routing-sources")source_result_range_label();
    }
    std::optional<ProfileListSelection> native_profile_action_selection(const std::string& page){if(native_profile_page!=page||!native_profile_list||!native_profile_context_current())return {};auto n=ListView_GetNextItem(native_profile_list,-1,LVNI_SELECTED);if(n<0)return {};auto selection=native_profile_model.select(static_cast<std::size_t>(n));if(!selection||selection->id!=native_profile_selection()||!native_profile_model.current(*selection))return {};return selection;}
    float routing_servers_view(float w){
        label("Сохранённые серверы",0,8,w,36,21,true);
        const auto half=(w-8)/2;
        button("Импорт подписок",0,51,half,38,[&]{push("gateway-import");},true);
        button("Добавить профиль",half+8,51,half,38,[&]{push("route-server-add");});
        edit(target_id,"Поиск по адресу или протоколу",0,98,w-106,34);
        button("Найти",w-98,98,98,34,[&]{capture();state().scroll=0;build();});
        // The scanner stays four-tab; retain the independent route settings/local gateway entry points.
        button("Настройки маршрутов",0,141,half,32,[&]{switch_routing_workspace("route-settings");},false,nullptr,5306);
        button("Локальный прокси",half+8,141,half,32,[&]{switch_routing_workspace("gateway");},false,nullptr,5307);
        float y=181;
        auto flag=label(profile_feedback.empty()?"Список независим от локального прокси и сохраняется при его запуске.":profile_feedback,0,y,w,48,14,false,false,palette.muted);SetWindowLongPtrW(flag,GWLP_ID,5310);y+=53;
        if(!store){label("Хранилище недоступно",0,y,w,36,14);return y+42;}
        auto fold=[](std::string value){auto ws=wide(value);if(!ws.empty())CharLowerBuffW(ws.data(),static_cast<DWORD>(ws.size()));return utf8(ws);};
        auto query=fold(values()[target_id]);auto saved=saved_profiles(*store);
        std::map<std::string,std::pair<std::optional<ProfileHealth>,std::optional<ProxyExitObservation>>> health;
        {std::lock_guard lock(scan_mutex);for(const auto& row:scan_rows)try{health.emplace(profile_id(row.profile),std::pair{row.health,row.exit});}catch(...){}}
        label("Сохранено: "+std::to_string(saved.size())+" · проверки текущего сеанса",0,y,w,35,14,true);y+=40;
        std::vector<ProfileListRow> model;model.reserve(saved.size());
        for(const auto& p:saved){const auto name=p.protocol+" · "+p.host+":"+std::to_string(p.port);if(!query.empty()&&fold(name).find(query)==std::string::npos)continue;auto found=health.find(p.id);
            std::string status="Не измерено",delay="—",country="—";if(found!=health.end()&&found->second.first){const auto& h=*found->second.first;status=h.state==ProfileHealthState::reachable?"Доступно":h.state==ProfileHealthState::inconclusive?"Неопределённо":h.state==ProfileHealthState::cancelled?"Отменено":"Не подтверждено";if(h.state==ProfileHealthState::reachable)delay=std::to_string(h.latency_ms)+" мс";if(found->second.second&&!found->second.second->country.empty())country=found->second.second->country;}
            model.push_back({p.id,{wide(name),wide(p.protocol),wide(delay),wide(status),wide(country),L""}});}
        if(model.empty()){label(saved.empty()?"Нет сохранённых серверов. Импортируйте подписку или добавьте профиль.":"По этому поиску серверы не найдены.",0,y,w,60,14,false,false,palette.muted);y+=68;}
        const bool compact=w<730;const std::array<const wchar_t*,6> headings={L"Сервер",L"Протокол",L"HTTPS",L"Состояние",L"Страна",L""};const std::array<float,6> shares=compact?std::array<float,6>{.58f,0,.18f,.24f,0,0}:std::array<float,6>{.40f,.14f,.14f,.19f,.13f,0};
        native_profile_table("route-servers","Сохранённые серверы",0,y,w,compact?145.f:240.f,std::move(model),headings,shares);y+=compact?151.f:246.f;
        const auto selected=native_profile_action_selection("route-servers");if(selected){const auto n=native_profile_model.index(selected->id);if(n)if(const auto* row=native_profile_model.row(*n)){auto name=label(utf8(row->cells[0]),0,y,w,25,14,true,true);SetWindowLongPtrW(name,GWLP_ID,25754);fit_text(name,utf8(row->cells[0]));y+=28;auto detail=utf8(row->cells[3])+" · HTTPS "+utf8(row->cells[2])+" · Страна "+utf8(row->cells[4]);fit_text(label(detail,0,y,w,31,12,false,true,palette.muted),detail);y+=35;}}
        auto connect=button("Подключить локально",0,y,half,32,[this]{
            auto selected=native_profile_action_selection("route-servers");if(!selected||!store)return;
            if(gateway_phase==GatewayPhase::starting||gateway_phase==GatewayPhase::listening)if(MessageBoxW(hwnd,L"Заменить текущий локальный прокси этим сервером?",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
            const auto current=native_profile_action_selection("route-servers");if(!current||current->id!=selected->id||current->generation!=selected->generation)throw std::runtime_error("Выбор изменился");auto profile=load_profile_by_id(*store,selected->id);if(profile_id(profile)!=selected->id)throw std::runtime_error("Профиль изменился");start_gateway(profile);switch_routing_workspace("gateway");},true,nullptr,25752);EnableWindow(connect,selected.has_value());
        auto remove=button("Удалить",half+8,y,half,32,[this]{auto selected=native_profile_action_selection("route-servers");if(selected)delete_saved_server(selected->id);},false,nullptr,25753);EnableWindow(remove,selected.has_value()&&!route_busy()&&gateway_phase!=GatewayPhase::starting&&gateway_phase!=GatewayPhase::listening&&!scan_running&&!source_running&&!subscription_running&&store&&!store->readonly());y+=38;
        return y+12;
    }
    HWND native_dns_list=nullptr;HIMAGELIST native_dns_images=nullptr;int native_dns_icon_px=0;unsigned native_dns_icon_bg=0,native_dns_icon_text=0,native_dns_icon_border=0;bool native_dns_icon_hc=false;std::vector<std::string> native_dns_ids;std::vector<std::array<std::wstring,9>> native_dns_rows;std::string native_dns_pending_id,native_dns_pending_transport;std::string native_dns_row_transport;
    struct RouteCheckReceipt{std::string key,scope,detail,when;DnsObservationStamp stamp;bool measured=false,complete=false;};std::map<std::string,RouteCheckReceipt> route_check_receipts;std::jthread route_check_worker;std::mutex route_check_mutex;std::atomic_bool route_check_done{false};bool route_check_running=false;std::string route_check_feedback;
    std::string design_route_selected;std::string native_route_pending_edit;std::vector<std::string> native_route_ids;std::vector<std::array<std::wstring,5>> native_route_rows;HWND native_route_list=nullptr;bool native_route_check_sync=false;
    static LRESULT CALLBACK native_route_list_proc(HWND ctl,UINT message,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
        auto* app=reinterpret_cast<App*>(data);
        if(message==WM_NOTIFY&&lp&&app){auto* header=reinterpret_cast<NMHDR*>(lp);if(header->code==NM_CUSTOMDRAW&&header->hwndFrom==ListView_GetHeader(ctl)&&!app->palette.high_contrast){auto* draw=reinterpret_cast<NMCUSTOMDRAW*>(lp);if(draw->dwDrawStage==CDDS_PREPAINT){
                    RECT bounds{};GetClientRect(header->hwndFrom,&bounds);const auto p=app->palette.panel;HBRUSH fill=CreateSolidBrush(RGB((p>>16)&255,(p>>8)&255,p&255));if(fill){FillRect(draw->hdc,&bounds,fill);DeleteObject(fill);}return CDRF_NOTIFYITEMDRAW;
                }if(draw->dwDrawStage==CDDS_ITEMPREPAINT){auto rgb=[](unsigned p){return RGB((p>>16)&255,(p>>8)&255,p&255);};const auto r=draw->rc;auto* dc=draw->hdc;HBRUSH fill=CreateSolidBrush(rgb(app->palette.footer));if(!fill)return CDRF_DODEFAULT;FillRect(dc,&r,fill);DeleteObject(fill);HPEN line=CreatePen(PS_SOLID,1,rgb(app->palette.border));if(line){auto old=SelectObject(dc,line);MoveToEx(dc,r.right-1,r.top,nullptr);LineTo(dc,r.right-1,r.bottom);MoveToEx(dc,r.left,r.bottom-1,nullptr);LineTo(dc,r.right,r.bottom-1);SelectObject(dc,old);DeleteObject(line);}wchar_t text[128]{};HDITEMW item{};item.mask=HDI_TEXT;item.pszText=text;item.cchTextMax=128;if(!SendMessageW(header->hwndFrom,HDM_GETITEMW,draw->dwItemSpec,reinterpret_cast<LPARAM>(&item)))return CDRF_DODEFAULT;const int saved=SaveDC(dc);if(!saved)return CDRF_DODEFAULT;SetBkMode(dc,TRANSPARENT);SetTextColor(dc,rgb(app->palette.text));if(app->input_font)SelectObject(dc,app->input_font);RECT inset=r;inset.left+=app->px(6);inset.right-=app->px(4);DrawTextW(dc,text,-1,&inset,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);RestoreDC(dc,saved);return CDRF_SKIPDEFAULT;}}}
        if(message==WM_NCDESTROY)RemoveWindowSubclass(ctl,native_route_list_proc,27);
        return DefSubclassProc(ctl,message,wp,lp);
    }
    static void wipe_route_check_json(Json& value)noexcept{try{if(value.is_string()){auto& text=value.get_ref<std::string&>();if(!text.empty())SecureZeroMemory(text.data(),text.size());}else if(value.is_object()||value.is_array())for(auto& item:value)wipe_route_check_json(item);}catch(...){}}
    struct RouteCheckProfileGuard{GatewayProfile& profile;~RouteCheckProfileGuard(){for(auto* text:{&profile.protocol,&profile.host,&profile.user,&profile.password,&profile.sni,&profile.flow,&profile.transport,&profile.security,&profile.fingerprint,&profile.server_key,&profile.short_id,&profile.spider_path,&profile.transport_host,&profile.transport_path,&profile.service,&profile.mode,&profile.obfs_password})if(!text->empty())SecureZeroMemory(text->data(),text->size());for(auto& text:profile.alpn)if(!text.empty())SecureZeroMemory(text.data(),text.size());wipe_route_check_json(profile.singbox);wipe_route_check_json(profile.wireguard);}};
    struct RouteCheckPlan{RoutingCard card;RouteCheckTargets targets;std::string key,endpoint,scope,refusal;bool profile_present=false;std::optional<DpiOptions> dpi;};
    static std::set<std::string> route_check_known_hosts(){std::set<std::string> result={"telegram.org","t.me","api.telegram.org","discord.com","discord.gg","cdn.discordapp.com","gateway.discord.gg"};for(const auto* service:{"ChatGPT","Claude","Gemini","Grok","Copilot","YouTube","RuTube","Telegram","Discord"})for(const auto& domain:service_domains(service))result.insert(domain);return result;}
    static std::string route_check_key_for(const RoutingCard& card,const std::string& endpoint,const std::optional<DpiOptions>& dpi){
        Json scope={{"id",card.id},{"mode",static_cast<int>(card.mode)},{"enabled",card.enabled},{"domains",card.domains},{"exe",card.executables},{"provider",card.provider_id},{"transport",card.dns_transport},{"profile",card.profile_id},{"reserve",card.reserve},{"auto",card.auto_reserve},{"rotation",card.rotation_seconds},{"score",card.score_best}};
        if(card.mode==CardMode::smart_dns)scope["endpoint"]=endpoint;else if(card.mode==CardMode::dpi){if(!dpi)return {};scope["dpi"]=dpi_options_json(*dpi);}auto raw=scope.dump();std::array<unsigned char,32> hash{};if(!sha256_bytes_win(raw,hash))return {};std::string out;for(auto n:hash){out+="0123456789abcdef"[n>>4];out+="0123456789abcdef"[n&15];}return out;
    }
    std::string route_check_key(const RoutingCard& card){return route_check_key_for(card,card.mode==CardMode::smart_dns?dns_endpoint_now(card.provider_id,card.dns_transport):std::string{},card.mode==CardMode::dpi?std::optional<DpiOptions>(dpi_selected_options()):std::nullopt);}
    static DpiOptions route_check_persisted_dpi(const Store& source){
        auto preset=[&](int wanted){for(const auto& [strategy,name]:dpi_strategies())if(static_cast<int>(strategy)==wanted)return dpi_options(strategy);throw std::runtime_error("Сохранённая стратегия изменилась");};
        const auto raw=source.get("dpi-options-v2");if(!raw.empty()){auto j=Json::parse(raw);if(j.value("custom",false))return dpi_options_from_json(j);return preset(j.at("preset").get<int>());}const auto legacy=source.get("dpi-strategy-v1","0");std::size_t used=0;const int selected=std::stoi(legacy,&used);if(used!=legacy.size())throw std::runtime_error("Сохранённая стратегия недействительна");return preset(selected);
    }
    static bool route_check_persisted_current(const Store& source,const RouteCheckPlan& plan,const std::filesystem::path& registry_file)noexcept{
        try{const auto cards=routing_cards(source);const auto at=std::find_if(cards.begin(),cards.end(),[&](const auto& c){return c.id==plan.card.id;});if(at==cards.end()||!route_check_card_matches(plan.card,*at))return false;std::string endpoint;std::optional<DpiOptions> dpi;
            if(at->mode==CardMode::smart_dns){if(!std::filesystem::is_regular_file(registry_file)||std::filesystem::file_size(registry_file)>1024*1024)return false;std::ifstream file(registry_file,std::ios::binary);if(!file)return false;auto registry=Json::parse(file);validate_dns_registry(registry);registry=merge_custom_dns_registry(registry,load_custom_dns_profiles(source));for(const auto& provider:registry.at("providers"))if(provider.value("id","")==at->provider_id){endpoint=provider.at("protocols").value(at->dns_transport,"");break;}if(endpoint!=plan.endpoint)return false;}
            else if(at->mode==CardMode::dpi)dpi=route_check_persisted_dpi(source);
            else if(at->mode==CardMode::server){bool present=false;for(const auto& profile:saved_profiles(source))if(profile.id==at->profile_id&&profile.protocol!="direct"){present=true;break;}if(!present)return false;}
            return !plan.key.empty()&&route_check_key_for(*at,endpoint,dpi)==plan.key;
        }catch(...){return false;}
    }
    RouteCheckPlan make_route_check(const RoutingCard& card,const std::set<std::string>& known){
        RouteCheckPlan plan;plan.card=card;plan.key=route_check_key(card);plan.targets=route_check_targets(card.domains,known,8);
        if(plan.key.empty())plan.refusal="Не удалось определить точную конфигурацию";
        else if(!card.enabled)plan.refusal="Правило выключено; запросы не отправлены";
        else if(plan.targets.hosts.empty())plan.refusal="Нет известных доменов для этой проверки; используйте отдельную диагностику";
        else switch(card.mode){
            case CardMode::smart_dns:plan.endpoint=dns_endpoint_now(card.provider_id,card.dns_transport);plan.scope="Точный DNS "+selected_dns_label(card.provider_id)+" · "+dns_transport_name(card.dns_transport);if(plan.endpoint.empty())plan.refusal="Точный DNS-провайдер недоступен";break;
            case CardMode::dpi:plan.dpi=dpi_selected_options();plan.scope="Изолированный сохранённый ByeDPI · не действующий шлюз";break;
            case CardMode::direct:plan.scope="Системный DNS + HTTPS к одному адресу каждой семьи · Контур, туннель выключен";break;
            case CardMode::server:{plan.scope="Изолированный основной сервер · не пулы и резерв";try{for(const auto& profile:saved_profiles(*store))if(profile.id==card.profile_id&&profile.protocol!="direct"){plan.profile_present=true;break;}}catch(...){}if(!plan.profile_present)plan.refusal="Точный основной сервер отсутствует";break;}
            case CardMode::blocked:plan.refusal="Блокировка настроена; внешние запросы не отправлены";break;
            case CardMode::tor:case CardMode::i2p:plan.refusal="Приватный шлюз проверяется отдельно в своём разделе";break;
        }return plan;
    }
    bool route_check_available()const{return !route_check_running&&!route_busy()&&!route_recovery_required&&!route_restore_wait.pending()&&!route_resume_wait.pending()&&!intent.routing&&!dns_running&&!dpi_scanning&&!scan_running&&!source_running;}
    void finish_route_check(){if(route_check_running&&route_check_done){if(route_check_worker.joinable())route_check_worker.join();route_check_running=false;}if(root==1&&state().page=="tool:keys"&&IsWindowVisible(hwnd))build();}
    void start_card_checks(bool all){
        if(route_check_running){route_check_worker.request_stop();return;}if(!route_check_available()||!store){route_check_feedback="Проверка доступна при выключенной маршрутизации и без другой сетевой проверки";build();return;}
        std::vector<RoutingCard> cards;if(all)cards=routing_cards(*store);else if(auto card=selected_native_route())cards.push_back(*card);if(cards.empty()){route_check_feedback="Выберите правило";build();return;}if(cards.size()>16){route_check_feedback="Массовая проверка ограничена 16 карточками; выберите отдельную карточку";build();return;}
        auto known=route_check_known_hosts();std::vector<RouteCheckPlan> plans;std::size_t total=0;for(const auto& card:cards){auto plan=make_route_check(card,known);if(plan.refusal.empty())total+=plan.targets.hosts.size();plans.push_back(std::move(plan));}if(total>32){route_check_feedback="За одну проверку доступно до 32 известных доменов; выберите отдельные карточки";build();return;}
        auto initial=dns_current_observation();if(initial.network.empty()){route_check_feedback="Исходная сеть не определена";build();return;}
        const auto warning="Проверить "+std::to_string(total)+" известных доменов в "+std::to_string(plans.size())+" карточках? Будут отдельные DNS/HTTPS-запросы к выбранным механизмам, не к Edge. До 8 известных доменов на карточку; остальные домены, отключённые и приватные правила не проверяются. Это не вход в аккаунт, видео или проверка перехвата конкретного EXE. Активный маршрут не меняется.";
        if(total&&MessageBoxW(hwnd,wide(warning).c_str(),L"Проверка правил",MB_YESNO|MB_ICONQUESTION)!=IDYES){route_check_feedback="Проверка отменена до отправки запросов";build();return;}
        if(!route_check_available()||!dns_observation_current(initial,dns_current_observation(),true)){route_check_feedback="Сеть изменилась до начала; запросы не отправлены";build();return;}
        const auto registry_file=bundled_xray().parent_path().parent_path()/L"dns-registry.json";for(const auto& plan:plans)if(plan.refusal.empty()&&!route_check_persisted_current(*store,plan,registry_file)){route_check_feedback="Карточка или провайдер изменились до начала; запросы не отправлены";build();return;}
        if(route_check_worker.joinable())route_check_worker.join();route_check_done=false;route_check_running=true;dns_ui_observed_generation=initial.generation;SetTimer(hwnd,dns_observation_timer,1500,nullptr);route_check_feedback="Проверка 0 / "+std::to_string(plans.size());{std::lock_guard lock(route_check_mutex);for(const auto& plan:plans)route_check_receipts.erase(plan.card.id);}
        const auto window=hwnd;const auto dpi_module=bundled_dpi(),xray_module=bundled_xray();try{route_check_worker=std::jthread([this,initial,plans=std::move(plans),window,dpi_module,xray_module,registry_file,dir=directory](std::stop_token stop){
            unsigned completed=0;const auto fresh=[&]{return dns_worker_fresh(initial,stop);};std::unique_ptr<Store> check_store;try{check_store=std::make_unique<Store>(dir,true);}catch(...){}
            for(auto& plan:plans){if(!fresh())break;RouteCheckScopeGuard scope;const auto current=[&]{if(scope.lost)return false;const bool network=fresh();const bool exact=network&&check_store&&route_check_persisted_current(*check_store,plan,registry_file);return scope.observe(exact,network,stop.stop_requested());};RouteCheckReceipt receipt;receipt.key=plan.key;receipt.stamp=initial;receipt.scope=plan.scope;receipt.when=utc_now();receipt.detail=plan.refusal;std::size_t measured=0,http=0,success=0,dns=0;bool stable=true;
                try{if(plan.refusal.empty()){
                    if(!current())throw std::runtime_error("Изменились параметры карточки или провайдера");
                    if(plan.card.mode==CardMode::smart_dns){std::vector<DnsMatrixTarget> targets;for(const auto& host:plan.targets.hosts)targets.push_back({"Правило",Url::parse("https://"+host+"/")});auto result=probe_dns_matrix(plan.card.provider_id,plan.card.name,plan.card.dns_transport,plan.endpoint,targets,stop,current);measured=result.complete?result.hosts.size():0;http=result.http_response;success=result.https_ok;dns=result.dns_answered;stable=result.complete;}
                    else if(plan.card.mode==CardMode::dpi){NativeDpi isolated;isolated.start(dpi_module,*plan.dpi);while(current()&&isolated.poll()==GatewayPhase::starting)std::this_thread::sleep_for(std::chrono::milliseconds(60));auto binding=isolated.probe_binding();if(!binding)throw std::runtime_error("Изолированный SOCKS5 не подтверждён");for(const auto& host:plan.targets.hosts){if(!current())break;auto result=probe_gateway_dpi_target(*binding,{"https://"+host+"/",0,"",true},stop);if(!current()||!binding->valid())break;++measured;auto observed=route_check_http(result.stages.target_tls.state==ProfileStageState::confirmed&&result.stages.target_http.state==ProfileStageState::confirmed,result.http_code);if(observed.response)++http;if(observed.successful)++success;}isolated.stop();}
                    else if(plan.card.mode==CardMode::server){if(!current())throw std::runtime_error("Выбранный профиль изменился");Store selected_store(dir,true);auto profile=load_profile_by_id(selected_store,plan.card.profile_id);RouteCheckProfileGuard clean{profile};if(profile_id(profile)!=plan.card.profile_id||profile.protocol=="direct")throw std::runtime_error("Выбранный профиль изменился");
                        for(const auto& host:plan.targets.hosts){if(!current())break;auto result=scan_profile(xray_module,profile,Url::parse("https://"+host+"/"),200,{},stop);if(!current())break;++measured;auto observed=route_check_http(result.stages.target_tls.state==ProfileStageState::confirmed&&result.stages.target_http.state==ProfileStageState::confirmed,result.http_code);if(observed.response)++http;if(observed.successful)++success;}}
                    else for(const auto& host:plan.targets.hosts){if(!current())break;auto url=Url::parse("https://"+host+"/");std::vector<std::string> addresses;try{addresses=resolve_source_host(host,stop);}catch(...){}if(!current())break;++measured;if(!addresses.empty())++dns;bool a=false,aaaa=false,answer=false,good=false;for(const auto& address:addresses){if(!current())break;auto& used=address.find(':')==std::string::npos?a:aaaa;if(used)continue;used=true;auto result=probe_dns_address_https(url,address,stop);auto observed=route_check_http(result.state==ProfileHealthState::reachable,result.http_code);answer|=observed.response;good|=observed.successful;if(a&&aaaa)break;}if(!current())break;if(answer)++http;if(good)++success;}
                    stable=stable&&current()&&measured==plan.targets.hosts.size();receipt.measured=stable&&measured>0;receipt.complete=route_check_complete_scope(plan.targets,measured,stable,stop.stop_requested());receipt.detail=(plan.card.mode==CardMode::smart_dns||plan.card.mode==CardMode::direct?"DNS "+std::to_string(dns)+"/"+std::to_string(measured)+" · ":"")+"HTTP-ответ через заявленный путь "+std::to_string(http)+"/"+std::to_string(measured);receipt.detail+=" · 2xx/3xx "+std::to_string(success)+"/"+std::to_string(measured);receipt.detail+=" · проверено "+std::to_string(measured)+"/"+std::to_string(plan.targets.total)+" доменов";if(plan.targets.skipped)receipt.detail+=" · "+std::to_string(plan.targets.skipped)+" не проверены";
                    if(!stable){receipt.measured=false;receipt.complete=false;receipt.detail=scope.lost?"Карточка, провайдер или сеть изменились; последующие запросы остановлены":"Проверка не завершена или сеть изменилась";}
                }}catch(...){receipt.measured=false;receipt.complete=false;receipt.detail=scope.lost?"Карточка, провайдер или сеть изменились; последующие запросы остановлены":"Проверка механизма не подтверждена";}
                {std::lock_guard lock(route_check_mutex);route_check_receipts[plan.card.id]=std::move(receipt);++completed;route_check_feedback="Проверка "+std::to_string(completed)+" / "+std::to_string(plans.size());}PostMessageW(window,route_check_message,0,0);
            }
            {std::lock_guard lock(route_check_mutex);route_check_feedback=stop.stop_requested()?"Проверка остановлена":!fresh()?"Сеть изменилась; текущие результаты не подтверждены":"Завершено "+std::to_string(completed)+"/"+std::to_string(plans.size())+" · только указанные пути, не проверка EXE";}route_check_done=true;PostMessageW(window,route_check_message,0,0);
        });}catch(...){route_check_running=false;route_check_done=true;route_check_feedback="Не удалось запустить проверку карточек";}build();
    }
    std::string route_check_visible(const RoutingCard& card,const DnsObservationStamp& now,std::string* detail=nullptr){
        RouteCheckReceipt receipt;{std::lock_guard lock(route_check_mutex);auto it=route_check_receipts.find(card.id);if(it==route_check_receipts.end())return "—";receipt=it->second;}
        const bool same=receipt.key==route_check_key(card)&&dns_observation_current(receipt.stamp,now,true);const bool current=same&&receipt.measured;if(detail)*detail=receipt.scope+" · "+receipt.detail+" · "+receipt.when+(current?"":" · не подтверждение текущего пути");
        return !same?"Прошлая проверка":current?(receipt.complete?receipt.detail:"Частично · "+receipt.detail):receipt.detail;
    }
    std::optional<RoutingCard> selected_native_route() {
        if(!store||design_route_selected.empty())return {};try{for(auto card:routing_cards(*store))if(card.id==design_route_selected)return card;}catch(...){}return {};
    }
    void native_route_details(){
        auto card=selected_native_route();std::string name=card?card->name:"Правило не выбрано",description="Выберите правило в таблице.";
        if(card){description="Домены: ";if(card->domains.empty())description+="все домены приложения";else for(std::size_t i=0;i<card->domains.size();++i){if(i)description+=", ";description+=card->domains[i];}description+=" · Приложения: ";if(card->executables.empty())description+="все";else for(std::size_t i=0;i<std::min<std::size_t>(card->executables.size(),3);++i){if(i)description+=", ";const auto& path=card->executables[i];auto cut=path.find_last_of("\\/");description+=cut==std::string::npos?path:path.substr(cut+1);}if(card->executables.size()>3)description+=" +"+std::to_string(card->executables.size()-3);description+=" · "+mode_label(card->mode);if(card->mode==CardMode::smart_dns)description+=" · "+selected_dns_label(card->provider_id)+" · "+dns_transport_name(card->dns_transport);else if(card->mode==CardMode::server)description+=" · "+selected_server_label(card->profile_id);}
        if(card){bool have=false;{std::lock_guard lock(route_check_mutex);have=route_check_receipts.contains(card->id);}std::string receipt;if(have)(void)route_check_visible(*card,dns_current_observation(),&receipt);if(!receipt.empty())description+="\n"+receipt;}
        if(auto c=GetDlgItem(viewport,25710))EnableWindow(c,card&&route_check_available());
        if(auto c=GetDlgItem(viewport,25695)){SetWindowTextW(c,wide(name).c_str());InvalidateRect(c,nullptr,FALSE);}if(auto c=GetDlgItem(viewport,25696)){SetWindowTextW(c,wide(description).c_str());update_full_tooltip(c,description);InvalidateRect(c,nullptr,FALSE);}
        const bool editable=card&&!route_busy()&&!route_check_running&&store&&!store->readonly();for(int id:{25697,25698,25699})if(auto c=GetDlgItem(viewport,id))EnableWindow(c,editable);if(auto c=GetDlgItem(viewport,25697)){SetWindowTextW(c,card&&card->enabled?L"Выключить":L"Включить");InvalidateRect(c,nullptr,FALSE);}
    }
    void native_route_edit(){if(!route_busy()&&!route_check_running)if(auto card=selected_native_route())edit_card(*card);}
    void native_route_toggle(){if(route_busy()||route_check_running||!store||store->readonly())return;if(auto card=selected_native_route()){card->enabled=!card->enabled;save_routing_card(*store,*card);card_feedback=card->enabled?"Карточка включена":"Карточка выключена";build();}}
    void native_route_delete(){if(route_busy()||route_check_running||!store||store->readonly())return;if(auto card=selected_native_route())if(MessageBoxW(hwnd,L"Удалить выбранную карточку маршрута?",L"Контур",MB_YESNO|MB_ICONQUESTION)==IDYES&&!route_busy()&&!route_check_running&&design_route_selected==card->id){delete_routing_card(*store,card->id);card_feedback="Карточка удалена";build();}}
    LRESULT native_report_item_draw(const NMHDR* header){
        if(!header||header->code!=NM_CUSTOMDRAW||palette.high_contrast)return CDRF_DODEFAULT;
        auto* draw=reinterpret_cast<NMLVCUSTOMDRAW*>(const_cast<NMHDR*>(header));
        if(draw->nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;
        if(draw->nmcd.dwDrawStage==CDDS_ITEMPREPAINT){
            auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};
            const auto selected=(ListView_GetItemState(header->hwndFrom,static_cast<int>(draw->nmcd.dwItemSpec),LVIS_SELECTED)&LVIS_SELECTED)!=0;
            draw->clrText=rgb(palette.text);draw->clrTextBk=rgb(selected?palette.selected:palette.panel);
            // Only rendering state changes; LVIS_SELECTED and the native accessible
            // selection, focus, keyboard and state-image checkboxes are untouched.
            if(selected)draw->nmcd.uItemState&=~CDIS_SELECTED;
            return CDRF_NEWFONT;
        }return CDRF_DODEFAULT;
    }
    LRESULT native_route_notice(const NMHDR* header){
        if(!header||header->hwndFrom!=native_route_list)return 0;if(header->code==NM_CUSTOMDRAW)return native_report_item_draw(header);if(rebuilding)return 0;
        if(header->code==LVN_ITEMCHANGED){auto* change=reinterpret_cast<const NMLISTVIEW*>(header);if(!native_route_check_sync&&(change->uChanged&LVIF_STATE)&&((change->uNewState^change->uOldState)&LVIS_STATEIMAGEMASK)&&change->iItem>=0&&static_cast<std::size_t>(change->iItem)<native_route_ids.size()){const auto id=native_route_ids[change->iItem];try{if(store)for(auto card:routing_cards(*store))if(card.id==id){const bool checked=((change->uNewState&LVIS_STATEIMAGEMASK)>>12)==2;if(!route_busy()&&!route_check_running&&!store->readonly()&&checked!=card.enabled){card.enabled=checked;save_routing_card(*store,card);card_feedback=checked?"Карточка включена":"Карточка выключена";PostMessageW(hwnd,WM_COMMAND,MAKEWPARAM(25701,0),0);}else if(checked!=card.enabled){native_route_check_sync=true;ListView_SetCheckState(native_route_list,change->iItem,card.enabled);native_route_check_sync=false;}break;}}catch(...){native_route_check_sync=false;card_feedback="Не удалось сохранить правило. Состояние перечитано из базы.";PostMessageW(hwnd,WM_COMMAND,MAKEWPARAM(25701,0),0);}}if((change->uChanged&LVIF_STATE)&&(change->uNewState&LVIS_SELECTED)&&change->iItem>=0&&static_cast<std::size_t>(change->iItem)<native_route_ids.size()){design_route_selected=native_route_ids[change->iItem];native_route_details();}}
        else if(header->code==NM_DBLCLK){auto* click=reinterpret_cast<const NMITEMACTIVATE*>(header);if(click->iItem>=0&&static_cast<std::size_t>(click->iItem)<native_route_ids.size()){design_route_selected=native_route_ids[click->iItem];native_route_pending_edit=design_route_selected;PostMessageW(hwnd,WM_COMMAND,MAKEWPARAM(25702,0),0);}}
        return 0;
    }
    float native_route_table(float w,float y,const std::vector<RoutingCard>& cards){
        const auto old=native_route_list;const bool narrow=w<730;const float list_height=narrow?std::clamp(static_cast<float>(cards.size())*24.f+30.f,94.f,126.f):std::clamp(static_cast<float>(cards.size())*27.f+34.f,115.f,183.f);
        native_route_list=widget(WC_LISTVIEWW,"Правила маршрутизации",25694,0,y,w,list_height,WS_TABSTOP|WS_BORDER|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,viewport);
        if(old!=native_route_list)SetWindowSubclass(native_route_list,native_route_list_proc,27,reinterpret_cast<DWORD_PTR>(this));ListView_SetExtendedListViewStyle(native_route_list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_INFOTIP|LVS_EX_CHECKBOXES);
        auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};ListView_SetBkColor(native_route_list,rgb(palette.panel));ListView_SetTextBkColor(native_route_list,rgb(palette.panel));ListView_SetTextColor(native_route_list,rgb(palette.text));SendMessageW(native_route_list,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);
        const wchar_t* titles[]={L"Сервис",L"Приложение / домены",L"Маршрут",L"Статус",L"Последняя проверка"};const float shares[]={.17f,.24f,.24f,.17f,.18f};const float narrow_shares[]={.33f,0.f,.42f,.25f,0.f};const int column_space=std::max(40,px(w)-GetSystemMetrics(SM_CXVSCROLL)-6);int remaining=column_space;for(int n=0;n<5;++n){const auto share=narrow?narrow_shares[n]:shares[n];const int width=(narrow?n==3:n==4)?remaining:static_cast<int>(column_space*share);remaining-=width;if(old!=native_route_list){LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;col.pszText=const_cast<wchar_t*>(titles[n]);col.cx=width;col.iSubItem=n;SendMessageW(native_route_list,LVM_INSERTCOLUMNW,n,reinterpret_cast<LPARAM>(&col));}else ListView_SetColumnWidth(native_route_list,n,width);}
        std::vector<std::string> ids;std::vector<std::array<std::wstring,5>> rows;DnsObservationStamp check_now;{bool have=false;{std::lock_guard lock(route_check_mutex);have=!route_check_receipts.empty();}if(have)check_now=dns_current_observation();}for(const auto& card:cards){std::string scope;if(card.executables.empty())scope="Все приложения";else{const auto& path=card.executables.front();auto cut=path.find_last_of("\\/");scope=cut==std::string::npos?path:path.substr(cut+1);if(card.executables.size()>1)scope+=" +"+std::to_string(card.executables.size()-1);}scope+=" · "+std::to_string(card.domains.size())+" дом.";if(!card.domains.empty())scope+=" · "+card.domains.front();std::string route=mode_label(card.mode);if(card.mode==CardMode::smart_dns)route+=" · "+selected_dns_label(card.provider_id)+" · "+dns_transport_name(card.dns_transport);if(card.mode==CardMode::server)route+=" · "+selected_server_label(card.profile_id);ids.push_back(card.id);rows.push_back({wide(card.name),wide(scope),wide(route),wide(!card.enabled?"Отключено":route_phase==RouteHostPhase::ready?"Применено":"В конфиг."),wide(route_check_visible(card,check_now))});}
        if(old==native_route_list&&ids==native_route_ids&&rows.size()==native_route_rows.size()){for(std::size_t n=0;n<rows.size();++n)for(int col=0;col<5;++col)if(rows[n][col]!=native_route_rows[n][col]){LVITEMW item{};item.iSubItem=col;item.pszText=rows[n][col].data();SendMessageW(native_route_list,LVM_SETITEMTEXTW,n,reinterpret_cast<LPARAM>(&item));}native_route_rows=std::move(rows);}else{ListView_DeleteAllItems(native_route_list);for(std::size_t n=0;n<rows.size();++n){LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=static_cast<int>(n);item.pszText=rows[n][0].data();SendMessageW(native_route_list,LVM_INSERTITEMW,0,reinterpret_cast<LPARAM>(&item));for(int col=1;col<5;++col){item.iSubItem=col;item.pszText=rows[n][col].data();SendMessageW(native_route_list,LVM_SETITEMTEXTW,n,reinterpret_cast<LPARAM>(&item));}}native_route_ids=std::move(ids);native_route_rows=std::move(rows);}
        for(std::size_t n=0;n<cards.size();++n)if(ListView_GetCheckState(native_route_list,static_cast<int>(n))!=cards[n].enabled)ListView_SetCheckState(native_route_list,static_cast<int>(n),cards[n].enabled);
        if(std::find(native_route_ids.begin(),native_route_ids.end(),design_route_selected)==native_route_ids.end())design_route_selected=native_route_ids.empty()?"":native_route_ids.front();
        auto at=std::find(native_route_ids.begin(),native_route_ids.end(),design_route_selected);if(at!=native_route_ids.end()){const int row=static_cast<int>(at-native_route_ids.begin());if(ListView_GetNextItem(native_route_list,-1,LVNI_SELECTED)!=row){ListView_SetItemState(native_route_list,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);ListView_EnsureVisible(native_route_list,row,FALSE);}}
        y+=list_height+6;const float detail_h=narrow?87.f:91.f;panel(0,y,w,detail_h);auto title=widget(L"STATIC","",25695,8,y+2,w-16,20);skin(title,14,true,false,false,palette.panel,palette.text);auto details=widget(L"STATIC","",25696,8,y+22,w-16,narrow?30.f:32.f);skin(details,12,false,false,false,palette.panel,palette.muted);
        const float bw=(w-31)/4,by=y+detail_h-31;button("Выключить",8,by,bw,27,[&]{native_route_toggle();},false,nullptr,25697);button("Настроить",13+bw,by,bw,27,[&]{native_route_edit();},false,nullptr,25698);button("Удалить",18+2*bw,by,bw,27,[&]{native_route_delete();},false,nullptr,25699);button("Проверить",23+3*bw,by,bw,27,[&]{start_card_checks(false);},false,nullptr,25710);native_route_details();return y+detail_h+6;
    }
    float routing_cards_view(float w){
        const bool wide=w>=730;
        const auto fallback=route_fallback=="direct"?"Напрямую (Direct)":route_fallback=="block"?"Блокировать":selected_server_label(route_default_profile);
        float y=6;const bool editing=!route_busy()&&!route_check_running&&store&&!store->readonly();
        const bool waiting=route_restore_wait.pending()||route_resume_wait.pending();
        const bool single_toolbar=w>=1100;const float h=wide?32.f:28.f,gap=6.f,bw=(w-(single_toolbar?7:3)*gap)/(single_toolbar?8:4);
        auto start=dense_button("Включить маршрутизацию","Включить",0,y,bw,h,[&]{start_route();},true,25703);
        auto stop=dense_button("Отключить маршрутизацию","Остановить",bw+gap,y,bw,h,[&]{stop_route();},false,25704);
        auto monitor=dense_button("Журнал маршрутизации","Журнал",2*(bw+gap),y,bw,h,[&]{switch_routing_workspace("route-monitor");},false,4677);
        auto config=dense_button(route_check_running?"Остановить проверку правил":"Проверить все правила",route_check_running?"Стоп проверки":"Проверить всё",3*(bw+gap),y,bw,h,[&]{start_card_checks(true);},false,25706);
        EnableWindow(start,!route_busy()&&!waiting&&!route_recovery_required&&!route_check_running);EnableWindow(stop,route_busy()||waiting);EnableWindow(config,route_check_running||route_check_available());y+=single_toolbar?0:h+5;
        const float other=single_toolbar?4*(bw+gap):0.f;
        auto add=dense_button("Добавить карточку","+ Добавить",other,y,bw,h,[&]{RoutingCard c;c.name="Новая карточка";c.mode=CardMode::blocked;edit_card(std::move(c));},true,5382);
        auto imp=dense_button("Импорт серверов","Импорт",other+bw+gap,y,bw,h,[&]{push("gateway-import");},false,25707);auto exp=dense_button("Резервная копия","Экспорт копии",other+2*(bw+gap),y,bw,h,[&]{backup();},false,25708);
        auto more=dense_button("Локальный прокси","Прокси",other+3*(bw+gap),y,bw,h,[&]{switch_routing_workspace("gateway");},false,25709);
        EnableWindow(add,editing);EnableWindow(imp,editing);EnableWindow(exp,store&&!store->readonly());y+=h+6;
        std::string route_banner=route_status_text();std::string route_hint;
        if(route_feedback.find("Ordinary HTTPS connectivity lost after Smart DNS")!=std::string::npos){route_banner="Обычный HTTPS перестал работать после запуска Smart DNS";route_hint=route_recovery_required?"Защитная остановка · восстановление сети не доказано.":"Защитная остановка · смотрите результат восстановления в журнале.";}
        else if(route_recovery_required){route_banner="Запуск заблокирован до восстановления сети";route_hint="Выполните проверку исходного сетевого состояния; программа не снимет блокировку вслепую.";}
        else if(route_phase==RouteHostPhase::ready){route_banner="Маршрутизация активна";route_hint="Правила применены. Доступ к конкретным сайтам проверяется отдельно.";}
        else if(waiting){route_banner="Ожидание восстановления маршрутизации";route_hint=route_restore_note;}
        else if(route_phase==RouteHostPhase::off){route_banner="Маршрутизация выключена";route_hint="Остальной трафик: "+fallback+" · "+route_dns_label();}
        else route_hint=route_feedback.empty()?"Состояние сетевой службы":safe_route_note(route_feedback);
        if(!route_feedback.empty()&&route_phase==RouteHostPhase::error&&route_host.rollback_confirmed()&&!route_recovery_required)route_hint="Восстановление исходных маршрутов и DNS подтверждено. "+route_hint;
        const float banner_height=wide?48.f:45.f;panel(0,y,w,banner_height);auto banner=label(route_banner,8,y+2,w-16,22,14,true,true,route_phase==RouteHostPhase::ready?palette.accent:palette.text);fit_text(banner,route_banner+(route_feedback.empty()?"":" · "+safe_route_note(route_feedback)));auto hint=label(route_hint,8,y+24,w-16,banner_height-26,12,false,true,palette.muted);fit_text(hint,route_hint);y+=banner_height+6;
        if(route_recovery_required)y=route_recovery_controls(w,y);
        if(waiting){button("Отменить восстановление маршрутизации",0,y,w,32,[&]{stop_route();},false,nullptr,25472);y+=40;}
        else if(!route_busy()&&intent.routing){button("Не восстанавливать маршрут",0,y,w,30,[&]{stop_route();});y+=36;}
        std::string check_note;{std::lock_guard lock(route_check_mutex);check_note=route_check_feedback;}if(!check_note.empty()){auto note=label(check_note,0,y,w,30,12,false,false,palette.muted);SetWindowLongPtrW(note,GWLP_ID,25711);fit_text(note,check_note);y+=34;}
        // Keep the exact saved-state receipt accessible without treating it as a traffic measurement.
        auto status=label(card_feedback.empty()?"Правила приложений и доменов":card_feedback,0,y,w,20,12,true,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,272);y+=21;
        std::vector<RoutingCard> cards;
        if(store)try{cards=routing_cards(*store);}catch(const std::exception& e){label(e.what(),0,y,w,46,13);y+=50;}
        // In short windows the default setting precedes the scrollable table, so
        // it is visible without reaching the bottom of a long list.
        auto draw_default=[&]{const float fh=wide?43.f:40.f;panel(0,y,w,fh);const float button_w=wide?std::min(235.f,w*.32f):std::max(100.f,w*.36f);const float inset=8.f;
            auto title=label("Остальной трафик (по умолчанию)",inset,y+1,w-button_w-inset-9,19,12,true,true,palette.muted);fit_text(title,"Остальной трафик (по умолчанию)");
            auto value=label(fallback+" · "+route_dns_label(),inset,y+20,w-button_w-inset-9,20,12,false,true,palette.text);SetWindowLongPtrW(value,GWLP_ID,5360);fit_text(value,fallback+" · "+route_dns_label());
            auto open=dense_button("Настройки маршрутов","Настройки  ▾",w-button_w-5,y+5,button_w,fh-10,[&]{switch_routing_workspace("route-settings");},false,5306);EnableWindow(open,!route_busy()&&!route_check_running);y+=fh+6;};
        if(!wide)draw_default();y=native_route_table(w,y,cards);if(wide)draw_default();
        auto enabled=std::count_if(cards.begin(),cards.end(),[](const auto& c){return c.enabled;});
        // Compact summary uses the same real configured/active values once.
        std::set<std::string> modes;for(const auto& c:cards)if(c.enabled)modes.insert(mode_label(c.mode));
        const auto blocks=std::count_if(cards.begin(),cards.end(),[](const auto& c){return c.enabled&&c.mode==CardMode::blocked;});
        const auto count_text=std::to_string(enabled)+" / "+std::to_string(cards.size());
        const std::string tunnel=route_phase==RouteHostPhase::ready?(modes.size()>1?"Гибридный":"Включён"):"Выключен";
        std::string engines;for(const auto& mode:modes){if(!engines.empty())engines+=" · ";engines+=mode;}
        const float metric_w=w/2;panel(0,y,w,wide?44.f:42.f);
        auto glyph=label(" ",8,y+7,23,27,12,false,true,palette.accent);SetWindowLongPtrW(glyph,GWLP_ID,25043);icon_visual(glyph,10,true);
        auto count=label(count_text,34,y+2,metric_w-42,22,14,true,true,palette.accent);SetWindowLongPtrW(count,GWLP_ID,25042);
        auto count_caption=label(route_phase==RouteHostPhase::ready?"Правила применены":"Правила настроены",34,y+23,metric_w-42,18,11,false,true,palette.muted);fit_text(count_caption,"Настроенные и включенные правила");
        auto active=label(tunnel,metric_w+8,y+2,metric_w-16,22,14,true,true,palette.text);SetWindowLongPtrW(active,GWLP_ID,25203);fit_text(active,tunnel);
        auto info=label("Блокирующих: "+std::to_string(blocks),metric_w+8,y+23,metric_w-16,18,11,false,true,palette.muted);fit_text(info,"Блокирующих правил: "+std::to_string(blocks)+" · Режимы: "+(engines.empty()?"—":engines));y+=wide?50.f:48.f;
        // Scanner, server library and Sources are directly reachable from the
        // persistent Scanner entry; Journal and Proxy use the toolbar above.
        if(!route_restore_note.empty()){auto note=label(route_restore_note,0,y,w,40,12,false,false,palette.muted);SetWindowLongPtrW(note,GWLP_ID,25471);y+=45;}
        if(!route_feedback.empty()){auto detail=label(route_feedback,0,y,w,37,12,false,false,palette.muted);fit_text(detail,route_feedback);y+=42;}return y+5;
    }
    float card_editor_view(float w){
        label("Карточка маршрута",0,8,w,34,22,true);
        edit(target_id,"Название",0,52,w,38,false);
        label("Приложения Windows (необязательно)",0,98,w,27,14,true);
        button("Установленные браузеры",0,130,w,38,[&]{browser_choices=installed_browsers();push("card-browser");},true,nullptr,5120);
        edit(code_id,"Абсолютные EXE, по одному на строке",0,178,w,80,true);
        const float half=(w-8)*0.5f;
        button("Выбрать EXE",0,268,half,34,[&]{auto path=file_dialog(false,L"Программы Windows\0*.exe\0\0",L"exe");if(!path.empty()){append_card_exe(canonical_executable(path));build();}});
        button("Запущенные приложения",half+8,268,half,34,[&]{process_choices=running_executables();push("card-process");});
        label("Домены (необязательно, поддомены входят)",0,312,w,30,14,true);
        edit(marker_id,"example.com",0,347,w,90,true);
        float y=448,third=(w-12)/3;
        const std::string presets[]={"ChatGPT","Claude","Gemini","Grok","Copilot","YouTube","RuTube"};
        for(int i=0;i<7;++i){auto key=presets[i];button(key,(i%3)*(third+6),y+(i/3)*38,third,32,[this,key]{capture();if(values()[target_id]=="Новая карточка"||values()[target_id].empty())replace_card_field(target_id,key);replace_card_field(marker_id,join_lines(service_domains(key)));build();});}
        y+=118;button("Вся .onion",0,y,half,32,[&]{replace_card_field(marker_id,"onion");build();});button("Вся .i2p",half+8,y,half,32,[&]{replace_card_field(marker_id,"i2p");build();});y+=42;label("Выход: "+mode_label(card_draft.mode),0,y,w,28,16,true);y+=34;
        const CardMode modes[]={CardMode::server,CardMode::direct,CardMode::smart_dns,CardMode::blocked,CardMode::dpi,CardMode::tor,CardMode::i2p};
        for(int i=0;i<7;++i){auto mode=modes[i];button(mode_label(mode),(i%2)*(half+8),y+(i/2)*38,half,32,[this,mode]{capture();card_draft.mode=mode;card_draft.profile_id.clear();card_draft.provider_id.clear();card_draft.dns_transport="doh";card_draft.reserve.clear();card_draft.auto_reserve=false;card_draft.rotation_seconds=0;card_draft.score_best=false;build();},card_draft.mode==mode);}
        y+=154;
        if(card_draft.mode==CardMode::server){
            button("Сервер: "+selected_server_label(card_draft.profile_id),0,y,w,38,[&]{push("card-server");},true,nullptr,4958);y+=48;
            button("Резервные серверы · "+std::to_string(card_draft.reserve.size()),0,y,w,38,[&]{push("card-reserves");},false,nullptr,4959);y+=48;
            button(card_draft.auto_reserve?"Автозамена: включена":"Автозамена: выключена",0,y,w,36,[&]{if(!card_draft.reserve.empty()){card_draft.auto_reserve=!card_draft.auto_reserve;if(!card_draft.auto_reserve){card_draft.rotation_seconds=0;card_draft.score_best=false;}build();}},card_draft.auto_reserve,nullptr,4961);y+=43;
            if(card_draft.auto_reserve&&!card_draft.reserve.empty()){
                button("Основной → резервы · TCP/UDP",0,y,w,34,[this]{card_draft.rotation_seconds=0;card_draft.score_best=false;build();},!card_draft.rotation_seconds&&!card_draft.score_best);y+=40;
                auto mode=label(card_draft.score_best?"Режим: Рейтинг TCP":card_draft.rotation_seconds?"Режим: "+std::to_string(card_draft.rotation_seconds/60)+" мин TCP":"Режим: Основной → резервы",0,y,w,30,13,true,false,palette.muted);SetWindowLongPtrW(mode,GWLP_ID,4978);y+=34;
                label("Ротация новых TCP-соединений (UDP/QUIC блокируется)",0,y,w,45,13,true,false,palette.muted);y+=49;
                const std::pair<unsigned,std::string> periods[]={{600,"10 мин"},{900,"15 мин"},{1800,"30 мин"},{3600,"60 мин"},{7200,"120 мин"},{10800,"180 мин"},{21600,"360 мин"}};
                const float cell=(w-12)/3;
                for(int n=0;n<7;++n){const auto [seconds,title]=periods[n];button(title,static_cast<float>(n%3)*(cell+6),y+static_cast<float>(n/3)*38,cell,32,[this,seconds]{card_draft.rotation_seconds=seconds;card_draft.score_best=false;build();},card_draft.rotation_seconds==seconds&&!card_draft.score_best,nullptr,4970+n);}
                button("Рейтинг",cell+6,y+76,2*cell+6,32,[this]{card_draft.score_best=true;card_draft.rotation_seconds=0;build();},card_draft.score_best,nullptr,4977);y+=120;
            }
            label(card_draft.score_best?"Рейтинг 0–100 по независимым HTTPS-пробам. Новые TCP-соединения используют подтверждённый сервер, при его отказе — проверенный резерв. UDP заблокирован.":card_draft.rotation_seconds?"Новые TCP-соединения меняют предпочтительный сервер по таймеру. Резервирование без прямого выхода. Уже открытые соединения не переносятся; UDP заблокирован.":"Основной сохраняется, пока отвечает на проверку HTTPS. Иначе выбирается доступный резерв с наименьшей задержкой. Без резерва связь блокируется.",0,y,w,80,13,false,false,palette.muted);y+=87;
        }
        if(card_draft.mode==CardMode::smart_dns){button("DNS: "+selected_dns_label(card_draft.provider_id)+" · "+dns_transport_name(card_draft.dns_transport),0,y,w,38,[&]{push("card-dns");},true);y+=48;}
        label("Tor/I2P: TCP через свой локальный шлюз. Для Chrome выберите EXE и зону onion или i2p; обычные сайты останутся на других карточках. Используйте системный DNS. Без outproxy I2P не обслуживает обычные сайты. Это не гарантия анонимности.",0,y,w,92,13,false,false,palette.muted);y+=100;
        button(card_draft.enabled?"В конфигурации: да":"В конфигурации: нет",0,y,w,36,[&]{card_draft.enabled=!card_draft.enabled;build();});y+=48;
        button("Сохранить карточку",0,y,w,40,[&]{
            if(!store)throw std::runtime_error("Хранилище недоступно");capture();
            card_draft.name=values()[target_id];card_draft.executables=split_lines(values()[code_id]);card_draft.domains=split_lines(values()[marker_id],true);
            save_routing_card(*store,card_draft);card_feedback="Карточка сохранена";back();
        },true);return y+52;
    }

    float card_browser_view(float w){
        label("Установленные браузеры",0,8,w,36,21,true);
        label("Найдены реальные EXE из регистрации Windows, папок установки и запущенных процессов. Выберите браузер, запускать его не нужно.",0,50,w,66,14,false,false,palette.muted);
        button("Обновить список",0,124,w,36,[&]{browser_choices=installed_browsers();build();},false,nullptr,5121);
        float y=170;bool first=true;
        for(const auto& installed:browser_choices){
            tile(installed.name,installed.path+" · "+installed.source,0,y,w,76,[this,path=installed.path]{append_card_exe(canonical_executable(std::filesystem::path(wide(path))));back();},false,first?5122:0);first=false;y+=85;
        }
        if(browser_choices.empty()){label("Браузеры не найдены. Проверьте регистрацию или выберите запущенное приложение / EXE вручную.",0,y,w,72,14,false,false,palette.muted);y+=80;}
        return y+12;
    }
    float card_process_view(float w){
        label("Запущенные приложения",0,8,w,34,21,true);float y=56;
        for(const auto& p:process_choices){tile(p.name,p.path,0,y,w,65,[this,path=p.path]{append_card_exe(path);back();});y+=73;}
        if(process_choices.empty()){label("Доступных процессов нет. Можно выбрать файл EXE вручную.",0,y,w,60,14,false,false,palette.muted);y+=65;}
        return y+12;
    }
    float card_server_view(float w){
        label("Выбор сервера",0,8,w,36,21,true);float y=58;
        if(store)for(const auto& p:saved_profiles(*store)){tile(p.protocol,p.host+":"+std::to_string(p.port),0,y,w,61,[this,id=p.id]{card_draft.profile_id=id;auto& r=card_draft.reserve;r.erase(std::remove(r.begin(),r.end(),id),r.end());if(r.empty()){card_draft.auto_reserve=false;card_draft.rotation_seconds=0;card_draft.score_best=false;}back();},card_draft.profile_id==p.id,y==58?4960:0);y+=70;}
        if(y==58){label("Сначала добавьте или импортируйте серверы.",0,y,w,52,14);y+=60;}return y+10;
    }


    float card_reserves_view(float w){
        label("Резервные серверы",0,8,w,36,21,true);float y=52;
        label("Выберите до 16 сохранённых серверов. Основной не входит в резерв. Автозамена использует только отмеченные серверы.",0,y,w,65,14,false,false,palette.muted);y+=74;
        const float half=(w-8)/2;
        button("Готово · "+std::to_string(card_draft.reserve.size()),0,y,half,36,[&]{back();},true);
        button("Очистить",half+8,y,half,36,[&]{card_draft.reserve.clear();card_draft.auto_reserve=false;card_draft.rotation_seconds=0;card_draft.score_best=false;build();});y+=46;
        bool first_reserve=true;
        if(store)for(const auto& p:saved_profiles(*store)){
            if(p.id==card_draft.profile_id)continue;
            const bool selected=std::find(card_draft.reserve.begin(),card_draft.reserve.end(),p.id)!=card_draft.reserve.end();
            tile((selected?"✓ ":"○ ")+p.protocol,p.host+":"+std::to_string(p.port),0,y,w,61,[this,id=p.id]{
                auto& r=card_draft.reserve;auto it=std::find(r.begin(),r.end(),id);
                if(it!=r.end())r.erase(it);else if(r.size()<16)r.push_back(id);
                if(r.empty()){card_draft.auto_reserve=false;card_draft.rotation_seconds=0;card_draft.score_best=false;}build();
            },selected,first_reserve?4965:0);first_reserve=false;y+=70;
        }
        return y+10;
    }
    Json dns_overrides(){
        Json flags=Json::object();if(!store)return flags;
        try{auto old=Json::parse(store->get("smart-dns-excluded-v1","[]"));if(old.is_array()&&old.size()<=128)for(const auto& id:old)if(id.is_string())flags[id.get<std::string>()]=false;}catch(...){}
        try{auto j=Json::parse(store->get("smart-dns-overrides-v1","{}"));if(j.is_object()&&j.size()<=256)for(auto it=j.begin();it!=j.end();++it)if(it.value().is_boolean())flags[it.key()]=it.value();}catch(...){}
        return flags;
    }
    DnsObservationStamp observe_dns_network(){
        // Serialize sampling so out-of-order concurrent observations cannot revive a stamp.
        std::lock_guard lock(dns_observation_mutex);return dns_observation_clock.observe(dpi_network_identity(),route_epoch.load());
    }
    std::uint64_t dns_observed_generation(){std::lock_guard lock(dns_observation_mutex);return dns_observation_clock.stamp.generation;}
    DnsObservationStamp dns_current_observation(){
        auto stamp=observe_dns_network();if(route_busy()||route_recovery_required)stamp.network.clear();return stamp;
    }
    bool dns_worker_fresh(const DnsObservationStamp& initial,std::stop_token stop){
        return !stop.stop_requested()&&dns_observation_current(initial,observe_dns_network(),true);
    }
    void dns_observation_tick(){
        bool route_receipts=false;{std::lock_guard lock(route_check_mutex);route_receipts=!route_check_receipts.empty();}
        {std::lock_guard lock(dns_mutex);if(!route_check_running&&!route_receipts&&!dns_running&&dns_results.empty()&&dns_matrix_rows.empty()&&dns_peer_regions.empty()&&custom_dns_test_text.empty()){KillTimer(hwnd,dns_observation_timer);return;}}
        auto current=observe_dns_network();const bool changed=dns_ui_observed_generation!=current.generation;dns_ui_observed_generation=current.generation;
        if(changed&&root==1&&(state().page=="tool:smartdns"||state().page=="dns-custom"||state().page=="tool:keys")&&IsWindowVisible(hwnd))build();
    }
    std::string dns_endpoint_now(const std::string& id,const std::string& transport){
        try{auto registry=read_registry(L"dns-registry.json");for(const auto& p:registry.at("providers"))if(p.value("id","")==id)return p.at("protocols").value(transport,"");}catch(...){}return {};
    }
    bool dns_single_current(const std::string& id,const std::string& transport,const std::string& domain,const std::string& endpoint,const DnsObservationStamp& now){
        auto it=dns_single_endpoints.find(id+"|"+transport);return !(dns_running&&dns_job==DnsJobKind::single)&&dns_single_domain==domain&&it!=dns_single_endpoints.end()&&!endpoint.empty()&&it->second==endpoint&&dns_observation_current(dns_single_stamp,now,dns_single_complete);
    }
    std::string dns_network_fingerprint()const{
        auto raw=dpi_network_identity();if(raw.empty())return {};std::array<unsigned char,32> digest{};if(!sha256_bytes_win(raw,digest))return {};std::string id;for(auto x:digest){id+="0123456789abcdef"[x>>4];id+="0123456789abcdef"[x&15];}return id;
    }
    std::string dns_health_network(){return route_busy()||route_recovery_required?std::string{}:dns_network_fingerprint();}
    Json dns_health_ledger(){if(!store)return fresh_dns_ledger();auto value=read_protected_setting(*store,"dns-health-ledger-v1");if(value.is_array()&&value.empty())return fresh_dns_ledger();validate_dns_ledger(value);return value;}
    static Json dns_signature(const Json& row){Json endpoints=Json::object();for(const std::string transport:{"doh","dot","doq"}){auto endpoint=row.at("protocols").value(transport,"");if(!endpoint.empty())endpoints[transport]=endpoint;}return endpoints;}
    std::set<std::string> dns_excluded(){
        std::set<std::string> excluded;auto flags=dns_overrides();const auto network=dns_health_network();Json ledger;try{ledger=dns_health_ledger();}catch(...){}
        try{auto registry=read_registry(L"dns-registry.json");for(const auto& row:registry.at("providers")){
            auto id=row.value("id","");if(!id.empty()&&(!flags.value(id,row.value("enabled",false))||dns_quarantined(ledger,network,id,dns_signature(row))))excluded.insert(id);
        }}catch(...){}return excluded;
    }
    void dns_exclude(const std::string& id,bool excluded){
        if(!store||store->readonly())throw std::runtime_error("Хранилище недоступно");
        auto flags=dns_overrides();flags[id]=!excluded;if(!excluded){auto ledger=dns_health_ledger();clear_dns_quarantine(ledger,dns_health_network(),id);write_protected_setting(*store,"dns-health-ledger-v1",ledger);}store->set("smart-dns-overrides-v1",flags.dump());build();
    }
    void update_dns_registry(){
        if(dns_running)return;
        if(route_busy()){dns_feedback="Отключите системную маршрутизацию перед обновлением реестра";build();return;}
        if(dns_worker.joinable())dns_worker.join();
        dns_done=false;dns_running=true;dns_registry_running=true;dns_job=DnsJobKind::registry;dns_job_region_keys.clear();{std::lock_guard lock(dns_mutex);dns_feedback="Загрузка реестра GitHub…";}
        auto target=bundled_xray().parent_path().parent_path()/L"dns-registry.json";
        launch_dns_job([this,target,window=hwnd](std::stop_token stop){
            try{auto registry=contour::refresh_dns_registry(target,stop);std::lock_guard lock(dns_mutex);dns_results.clear();dns_access_results.clear();dns_matrix_rows.clear();dns_peer_regions.clear();dns_single_complete=false;dns_matrix_complete=false;dns_matrix_scope.clear();dns_matrix_open.clear();dns_matrix_total=dns_matrix_finished=0;dns_feedback="Обновлён: "+registry.at("updated").get<std::string>()+" · "+std::to_string(registry.at("providers").size())+" провайдеров";}
            catch(const std::exception& e){std::lock_guard lock(dns_mutex);dns_feedback=e.what();}
            dns_done=true;PostMessageW(window,dns_message,0,0);
        });build();
    }
    std::string dns_result_text(const DnsHealth& result){
        switch(result.state){
        case DnsHealthState::answered:return "Адресов "+std::to_string(result.addresses)+" · "+std::to_string(result.latency_ms)+" мс"+(result.http_protocol.empty()?"":" · "+result.http_protocol);
        case DnsHealthState::no_address:return "Ответ без адресов";
        case DnsHealthState::dns_error:return result.detail;
        case DnsHealthState::transport_error:return result.detail;
        case DnsHealthState::cancelled:return "Отменено";
        }return {};
    }
    void finish_dns_check(){
        if(dns_done&&dns_running){if(dns_worker.joinable())dns_worker.join();const bool publish=operation_completion_current(dns_job_ticket,dns_worker.get_stop_token());const auto job=dns_job;dns_running=false;dns_registry_running=false;dns_access_running=false;custom_dns_running=false;
            std::optional<DnsAvailabilityRun> completed;{
                std::lock_guard lock(dns_mutex);completed=std::move(dns_availability_pending);dns_availability_pending.reset();
                if(!publish){completed.reset();
                    if(job==DnsJobKind::single||job==DnsJobKind::matrix){if(job==DnsJobKind::single)dns_single_complete=false;else dns_matrix_complete=false;for(const auto& key:dns_job_region_keys)dns_peer_regions.erase(key);dns_feedback="Проверка остановлена; текущий результат не подтверждён.";}
                    else if(job==DnsJobKind::custom){custom_dns_test_complete=false;custom_dns_test_text="Проверка остановлена; текущий результат не подтверждён.";}
                    else if(job==DnsJobKind::gateway){smart_dns_gateway_rows.clear();smart_dns_gateway_feedback="Проверка шлюза остановлена; текущий результат не подтверждён.";}
                    else if(job==DnsJobKind::availability)dns_feedback="Контроль остановлен. Рейтинг и отметки не изменены.";
                    // Registry refresh may already be atomically committed; retain its actual receipt.
                }
            }dns_job=DnsJobKind::none;dns_job_ticket={};dns_job_region_keys.clear();
            if(publish&&completed)try{if(!completed->controlled||route_busy()||route_recovery_required||completed->epoch!=route_epoch.load()||completed->network!=dns_health_network()||!store||store->readonly()){dns_feedback="Контроль сети не подтверждён / проверка неполная. Рейтинг и отметки не изменены.";}else{auto registry=read_registry(L"dns-registry.json");for(const auto& provider:completed->providers){bool same=false;for(const auto& row:registry.at("providers"))if(row.value("id","")==provider.id&&dns_signature(row)==dns_endpoint_signature(provider))same=true;if(!same)throw std::runtime_error("Реестр изменился: рейтинг и отметки не обновлены");}auto ledger=dns_health_ledger();record_dns_availability(ledger,completed->network,completed->providers,true,utc_now());write_protected_setting(*store,"dns-health-ledger-v1",ledger);const auto count=std::count_if(completed->providers.begin(),completed->providers.end(),[](const auto& row){return dns_provider_quarantine(row,true);});dns_feedback="Контроль завершён: "+std::to_string(completed->providers.size())+" провайдеров · автоисключено "+std::to_string(count)+" · только текущая сеть. Карточки не изменены.";}}catch(const std::exception& e){dns_feedback=e.what();}
        }
        if(root==1&&(state().page=="tool:smartdns"||state().page=="dns-custom")&&IsWindowVisible(hwnd))build();
    }
    bool needs_dns_peer_region(const std::string& id,const std::string& endpoint)const{if(custom_dns_id(id))return false;try{return declared_dns_region(id,Url::parse(endpoint).host).kind==DnsRegionKind::unknown;}catch(...){return false;}}
    DnsRegion dns_peer_region_lookup(const std::filesystem::path& dir,const std::vector<const DnsHealth*>& samples,std::stop_token stop){
        std::set<std::string> peers;for(auto sample:samples)if(sample&&sample->http_code==200&&(sample->state==DnsHealthState::answered||sample->state==DnsHealthState::no_address||sample->state==DnsHealthState::dns_error)&&!sample->endpoint_peer.empty()&&(public_source_ipv4(sample->endpoint_peer)||public_source_ipv6(sample->endpoint_peer)))peers.insert(sample->endpoint_peer);
        if(peers.empty()||peers.size()>8||stop.stop_requested())return {};
        try{const auto db=dbip_path(dir,DbIpKind::city);const auto local_identity=component_file_identity(db);if(!local_identity)return {};std::vector<std::pair<std::string,std::string>> observed;for(const auto& ip:peers){if(stop.stop_requested())return {};auto row=dbip_lookup(db,DbIpKind::city,dbip_key(ip));if(!row)return {};observed.emplace_back(ip,row->country);}if(component_file_identity(db)!=local_identity)return {};return local_dns_peer_region(observed,utc_now());}catch(...){return {};}
    }
    DnsRegion dns_region_for(const std::string& id,const std::string& transport,const std::string& endpoint,const std::string& network,const std::map<std::string,DnsPeerRegion>& observed){
        std::string host;try{host=transport=="doh"?Url::parse(endpoint).host:parse_secure_dns_endpoint(endpoint,transport=="dot"?SecureDnsTransport::dot:SecureDnsTransport::doq).host;}catch(...){return {};}
        auto declared=declared_dns_region(id,host);if(declared.kind!=DnsRegionKind::unknown)return declared;
        const auto found=observed.find(id+"|"+transport);if(transport=="doh"&&!network.empty()&&found!=observed.end()&&found->second.endpoint==endpoint&&found->second.network==network&&found->second.route==route_epoch.load()&&found->second.generation==dns_observed_generation()&&!dns_running)return found->second.region;return {};
    }
    void start_dns_availability(){
        if(dns_running||route_busy()||route_recovery_required||smart_dns_busy()||!store||store->readonly()){dns_feedback="Остановите маршрутизацию и локальный шлюз, дождитесь проверок. Требуется доступное хранилище.";build();return;}
        const auto network=dns_health_network();if(network.empty()){dns_feedback="Исходная сеть не определена. Автоотбор недоступен.";build();return;}
        auto registry=read_registry(L"dns-registry.json");auto flags=dns_overrides();std::vector<DnsAvailabilityProvider> providers;
        for(const auto& row:registry.at("providers")){auto id=row.value("id","");if(id.empty()||!flags.value(id,row.value("enabled",false)))continue;DnsAvailabilityProvider provider;provider.id=id;
            for(const std::string transport:{"doh","dot","doq"}){auto endpoint=row.at("protocols").value(transport,"");if(!endpoint.empty())provider.transports.push_back({transport,endpoint,{}});}if(!provider.transports.empty())providers.push_back(std::move(provider));}
        if(providers.empty()){dns_feedback="Нет отмеченных провайдеров для контроля";build();return;}
        if(MessageBoxW(hwnd,L"Проверить объявленные DNS-транспорты на двух нейтральных именах (второе при отказе), до и после проверить обычную сеть? При двух подтверждённых отказах всех транспортов провайдер будет исключён из массовых проверок только в этой сети до успешной повторной проверки или ручного включения. Карточки и активные подключения не изменяются.",L"Smart DNS · контроль доступности",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        if(dns_worker.joinable())dns_worker.join();dns_done=false;dns_running=true;dns_access_running=true;dns_job=DnsJobKind::availability;dns_job_region_keys.clear();const auto epoch=route_epoch.load();{std::lock_guard lock(dns_mutex);dns_availability_pending.reset();dns_feedback="Контроль обычной сети…";}
        launch_dns_job([this,providers=std::move(providers),network,epoch,window=hwnd](std::stop_token stop)mutable{
            bool controlled=false;try{
                auto unchanged=[&]{return !stop.stop_requested()&&route_epoch.load()==epoch&&dns_network_fingerprint()==network;};
                auto before=probe_route_connectivity(7,stop);if(!unchanged()||!route_connectivity_healthy(before))throw std::runtime_error("Независимый контроль до проверки не пройден");std::atomic_size_t next{0},finished{0};std::atomic_bool all{true};std::vector<std::jthread> workers;
                for(unsigned n=0;n<std::min<std::size_t>(3,providers.size());++n)workers.emplace_back([&]{try{for(;;){auto index=next.fetch_add(1);if(index>=providers.size())break;if(!unchanged()){all=false;break;}auto& provider=providers[index];
                    if(!observe_dns_availability(provider,[&](const DnsAvailabilitySample& transport,const std::string& domain){
                        if(custom_dns_id(provider.id))return probe_custom_dns(transport.endpoint,transport.transport,domain,1,stop);
                        if(transport.transport=="doh")return probe_doh(Url::parse(transport.endpoint),domain,1,stop);
                        auto endpoint=parse_secure_dns_endpoint(transport.endpoint,transport.transport=="dot"?SecureDnsTransport::dot:SecureDnsTransport::doq);
                        std::vector<std::string> peers;if(public_source_ipv4(endpoint.host)||public_source_ipv6(endpoint.host))peers.push_back(endpoint.host);else peers=resolve_source_host(endpoint.host,stop);
                        auto found=std::find_if(peers.begin(),peers.end(),[](const auto& ip){return public_source_ipv4(ip)||public_source_ipv6(ip);});if(found==peers.end())return DnsHealth{};
                        endpoint.pinned_peer=*found;return probe_secure_dns(endpoint,domain,1,stop);
                    },unchanged))all=false;
                    const auto done=++finished;{std::lock_guard lock(dns_mutex);dns_feedback="Контроль DNS: "+std::to_string(done)+" / "+std::to_string(providers.size());}PostMessageW(window,dns_message,0,0);
                }}catch(...){all=false;}});
                for(auto& worker:workers)worker.join();auto after=unchanged()?probe_route_connectivity(7,stop):RouteConnectivity{};
                controlled=all.load()&&finished.load()==providers.size()&&unchanged()&&route_connectivity_retained(before,after);
            }catch(...){controlled=false;}
            {std::lock_guard lock(dns_mutex);dns_availability_pending=DnsAvailabilityRun{network,epoch,std::move(providers),controlled};dns_feedback="Контроль завершён; сверка исходной сети…";}dns_done=true;PostMessageW(window,dns_message,0,0);
        });build();
    }
    void check_smart_dns(const std::string& only={},bool https_check=false){
        if(dns_running||route_busy()||route_recovery_required){dns_feedback="Отключите туннель для проверки исходной сети";build();return;}
        auto domains=service_domains(dns_service);if(domains.empty())return;auto domain=domains.front();
        if(https_check&&(only.empty()||dns_transport!="doh"||route_busy())){dns_feedback="Для проверки HTTPS выберите DoH и отключите системный туннель";build();return;}
        auto registry=read_registry(L"dns-registry.json");auto excluded=dns_excluded();const auto transport=dns_transport;
        std::vector<std::pair<std::string,std::string>> checks;
        for(const auto& row:registry.at("providers")){
            auto id=row.value("id","");if(id.empty())continue;
            if(only.empty()?excluded.contains(id):id!=only)continue;
            auto endpoint=row.at("protocols").value(transport,"");if(!endpoint.empty())checks.emplace_back(id,endpoint);
        }
        if(checks.empty()){dns_feedback="Нет отмеченных провайдеров с выбранным транспортом";build();return;}
        if(dns_worker.joinable())dns_worker.join();const auto initial=dns_current_observation();if(initial.network.empty()){dns_feedback="Исходная сеть не определена";build();return;}dns_ui_observed_generation=initial.generation;SetTimer(hwnd,dns_observation_timer,1500,nullptr);const auto region_network=initial.network;const auto region_epoch=initial.route;const auto region_dir=directory;
        {std::lock_guard lock(dns_mutex);dns_single_stamp=initial;dns_single_complete=false;dns_single_domain=domain;dns_single_endpoints.clear();dns_results.clear();dns_access_results.clear();for(const auto& entry:checks)dns_single_endpoints[entry.first+"|"+transport]=entry.second;for(const auto& entry:checks)dns_peer_regions.erase(entry.first+"|"+transport);if(only.empty()){if(transport=="doh")dns_access_results.clear();for(auto it=dns_results.begin();it!=dns_results.end();){if(it->first.ends_with("|"+transport))it=dns_results.erase(it);else ++it;}}else {dns_results.erase(only+"|"+transport);if(transport=="doh")dns_access_results.erase(only);}dns_feedback=(https_check?"Проверка DNS и HTTPS HEAD: ":"Проверка A и AAAA: ")+domain;}
        dns_done=false;dns_running=true;dns_access_running=https_check;dns_job=DnsJobKind::single;dns_job_region_keys.clear();for(const auto& entry:checks)dns_job_region_keys.insert(entry.first+"|"+transport);
        launch_dns_job([this,checks=std::move(checks),domain,transport,https_check,initial,region_network,region_epoch,region_dir,window=hwnd](std::stop_token stop){
            std::size_t finished=0;for(const auto& [id,endpoint]:checks){
                if(!dns_worker_fresh(initial,stop))break;DnsHealth a,aaaa;
                try{if(custom_dns_id(id)){a=probe_custom_dns(endpoint,transport,domain,1,stop);if(!dns_worker_fresh(initial,stop))break;aaaa=probe_custom_dns(endpoint,transport,domain,28,stop);}else if(transport=="doh"){auto url=Url::parse(endpoint);a=probe_doh(url,domain,1,stop);if(!dns_worker_fresh(initial,stop))break;aaaa=probe_doh(url,domain,28,stop);}else{auto secure=parse_secure_dns_endpoint(endpoint,transport=="dot"?SecureDnsTransport::dot:SecureDnsTransport::doq);a=probe_secure_dns(secure,domain,1,stop);if(!dns_worker_fresh(initial,stop))break;aaaa=probe_secure_dns(secure,domain,28,stop);}}
                catch(const std::exception& e){a.detail=aaaa.detail=e.what();}
                std::string access;
                if(https_check&&dns_worker_fresh(initial,stop)){
                    auto check_family=[&](const DnsHealth& answer,bool v6){
                        auto prefix=v6?"IPv6: ":"IPv4: ";
                        if(!dns_worker_fresh(initial,stop)||answer.state!=DnsHealthState::answered)return std::string(prefix)+"нет подтверждённого адреса";
                        for(const auto& ip:answer.values)if(v6?public_source_ipv6(ip):public_source_ipv4(ip)){
                            auto check=probe_dns_address_https(Url::parse("https://"+domain+"/"),ip,stop);
                            return std::string(prefix)+check.detail;
                        }
                        return std::string(prefix)+"нет публичного адреса; запрос не отправлен";
                    };
                    try{access=check_family(a,false)+"\n"+check_family(aaaa,true);}catch(const std::exception& e){access=e.what();}
                }
                if(!dns_worker_fresh(initial,stop))break;DnsRegion region;if(transport=="doh"&&needs_dns_peer_region(id,endpoint)&&!region_network.empty()&&region_epoch==route_epoch.load()&&dns_worker_fresh(initial,stop))region=dns_peer_region_lookup(region_dir,{&a,&aaaa},stop);
                {std::lock_guard lock(dns_mutex);dns_results[id+"|"+transport]={std::move(a),std::move(aaaa)};if(https_check)dns_access_results[id]=std::move(access);if(region.kind==DnsRegionKind::by_ip)dns_peer_regions[id+"|"+transport]={endpoint,region_network,region_epoch,initial.generation,std::move(region)};}
                ++finished;PostMessageW(window,dns_message,0,0);
            }
            const bool complete=finished==checks.size()&&dns_worker_fresh(initial,stop);{std::lock_guard lock(dns_mutex);dns_single_complete=complete;if(!complete)for(const auto& key:checks)dns_peer_regions.erase(key.first+"|"+transport);dns_feedback=!complete?"Прошлая/неполная проверка: сеть изменилась или остановлено":https_check?"Проверка DNS и HTTPS завершена":"Проверка DNS завершена";}
            dns_done=true;PostMessageW(window,dns_message,0,0);
        });build();
    }

    bool smart_dns_busy()const{return smart_dns_phase==SmartDnsGatewayPhase::starting||smart_dns_phase==SmartDnsGatewayPhase::listening||smart_dns_phase==SmartDnsGatewayPhase::stopping;}
    std::string smart_dns_gateway_status()const{
        switch(smart_dns_phase){
            case SmartDnsGatewayPhase::off:return "Выключен";
            case SmartDnsGatewayPhase::starting:return "Проверяется слушатель";
            case SmartDnsGatewayPhase::listening:{auto port=smart_dns_core.port();return port?"Слушатель подтверждён · 127.0.0.1:"+std::to_string(port):"Проверяется слушатель";}
            case SmartDnsGatewayPhase::stopping:return "Останавливается · ожидаем текущие запросы";
            case SmartDnsGatewayPhase::error:return "Ошибка: "+smart_dns_core.error();
        }return {};
    }
    void refresh_smart_dns_gateway(){
        auto phase=smart_dns_core.poll();
        if(phase!=smart_dns_phase){smart_dns_phase=phase;tray();if(root==1&&state().page=="tool:smartdns"&&IsWindowVisible(hwnd))build();}
        if(phase==SmartDnsGatewayPhase::off)KillTimer(hwnd,smart_dns_timer);
    }
    void start_smart_dns_gateway(const std::string& id){
        if(smart_dns_busy()||dns_running||route_busy())return;
        auto registry=read_registry(L"dns-registry.json");
        for(const auto& row:registry.at("providers"))if(row.value("id","")==id){
            const auto transport=dns_selected_transport;const auto endpoint=row.at("protocols").value(transport,"");if(endpoint.empty()){std::lock_guard lock(dns_mutex);smart_dns_gateway_feedback="Выбранный транспорт отсутствует в актуальном реестре. Выберите DNS заново.";}if(endpoint.empty()){MessageBoxW(hwnd,L"Выбранный транспорт отсутствует в актуальном реестре. Выберите DNS заново.",L"Smart DNS",MB_OK|MB_ICONWARNING);build();return;}
            smart_dns_provider=row.value("name",id)+(transport=="dot"?" · DoT":transport=="doq"?" · DoQ":" · DoH");smart_dns_provider_id=id;
            {std::lock_guard lock(dns_mutex);smart_dns_gateway_feedback.clear();smart_dns_gateway_rows.clear();}
            if(custom_dns_id(id))smart_dns_core.start(parse_custom_dns_endpoint(endpoint,transport));else if(transport=="doh")smart_dns_core.start(Url::parse(endpoint));else smart_dns_core.start(parse_secure_dns_endpoint(endpoint,transport=="dot"?SecureDnsTransport::dot:SecureDnsTransport::doq));smart_dns_phase=smart_dns_core.poll();
            if(smart_dns_phase!=SmartDnsGatewayPhase::off)SetTimer(hwnd,smart_dns_timer,400,nullptr);
            tray();build();return;
        }
        {std::lock_guard lock(dns_mutex);smart_dns_gateway_feedback="Выбранный провайдер отсутствует в актуальном реестре. Выберите DNS заново.";}MessageBoxW(hwnd,L"Выбранный провайдер отсутствует в актуальном реестре. Выберите DNS заново.",L"Smart DNS",MB_OK|MB_ICONWARNING);build();
    }
    void stop_smart_dns_gateway(){
        smart_dns_core.request_stop();smart_dns_phase=smart_dns_core.poll();
        {std::lock_guard lock(dns_mutex);smart_dns_gateway_feedback.clear();smart_dns_gateway_rows.clear();}
        if(smart_dns_phase==SmartDnsGatewayPhase::off)KillTimer(hwnd,smart_dns_timer);
        else SetTimer(hwnd,smart_dns_timer,400,nullptr);
        tray();build();
    }
    void copy_smart_dns_gateway(){
        if(smart_dns_core.poll()!=SmartDnsGatewayPhase::listening)return;
        auto value=wide("socks5h://"+smart_dns_core.user()+":"+smart_dns_core.password()+"@127.0.0.1:"+std::to_string(smart_dns_core.port()));
        auto memory=GlobalAlloc(GMEM_MOVEABLE,(value.size()+1)*sizeof(wchar_t));if(!memory)throw std::runtime_error("Буфер обмена недоступен");
        auto data=GlobalLock(memory);if(!data){GlobalFree(memory);throw std::runtime_error("Буфер обмена недоступен");}memcpy(data,value.c_str(),(value.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);
        if(!value.empty())SecureZeroMemory(value.data(),value.size()*sizeof(wchar_t));
        if(!OpenClipboard(hwnd)){GlobalFree(memory);throw std::runtime_error("Буфер обмена недоступен");}EmptyClipboard();
        if(!SetClipboardData(CF_UNICODETEXT,memory)){GlobalFree(memory);CloseClipboard();throw std::runtime_error("Буфер обмена недоступен");}CloseClipboard();
        MessageBoxW(hwnd,L"Скопирован SOCKS5 с временными логином и паролем. В клиенте включите DNS через прокси (имя домена, не IP). Удалите данные из буфера после использования.",L"Контур",MB_OK|MB_ICONINFORMATION);
    }
    void check_smart_dns_gateway(){
        if(dns_running||smart_dns_phase!=SmartDnsGatewayPhase::listening)return;
        auto bound=smart_dns_core.probe_binding();if(!bound)return;
        capture();auto targets=selected_dns_matrix_targets();
        if(dns_worker.joinable())dns_worker.join();
        {std::lock_guard lock(dns_mutex);smart_dns_gateway_rows.clear();smart_dns_gateway_feedback="Проверка "+std::to_string(targets.size())+" доменов через активный шлюз…";}
        dns_done=false;dns_running=true;dns_access_running=true;dns_job=DnsJobKind::gateway;dns_job_region_keys.clear();
        launch_dns_job([this,binding=std::move(*bound),targets=std::move(targets),window=hwnd](std::stop_token stop){
            std::size_t received=0,ok=0,done=0;
            for(const auto& target:targets){
                if(stop.stop_requested()||!binding.valid())break;
                auto checked=probe_gateway_https_head(binding,target.target,stop);if(stop.stop_requested()||!binding.valid())break;
                if(checked.state==ProfileHealthState::reachable){++received;if(checked.http_code>=200&&checked.http_code<400)++ok;}
                {std::lock_guard lock(dns_mutex);smart_dns_gateway_rows.emplace_back(target.target.host,std::move(checked));smart_dns_gateway_feedback="Проверено "+std::to_string(++done)+" / "+std::to_string(targets.size())+" · HTTP: "+std::to_string(received)+" · 2xx/3xx: "+std::to_string(ok);}
                PostMessageW(window,dns_message,0,0);
            }
            dns_done=true;PostMessageW(window,dns_message,0,0);
        });build();
    }
    void load_dns_selection(){
        if(dns_selection_loaded)return;dns_selection_loaded=true;
        if(store){dns_selected_id=store->get("smart-dns-selected-v1","");dns_selected_transport=store->get("smart-dns-selected-transport-v1","doh");}
        if(dns_selected_transport!="doh"&&dns_selected_transport!="dot"&&dns_selected_transport!="doq")dns_selected_transport="doh";
    }
    std::string dns_selection_text(){
        load_dns_selection();if(dns_selected_id.empty())return "Провайдер не выбран";
        return selected_dns_label(dns_selected_id)+" · "+dns_selected_transport;
    }
    void choose_dns_matrix_provider(const std::string& id,const std::string& transport){
        if(dns_running||!dns_provider_supports(id,transport))return;
        dns_selected_id=id;dns_selected_transport=transport;dns_transport=transport;
        if(store&&!store->readonly()){store->set("smart-dns-selected-v1",id);store->set("smart-dns-selected-transport-v1",transport);}
        build();
    }
    std::vector<DnsMatrixTarget> selected_dns_matrix_targets(bool include_custom=true){
        std::vector<DnsMatrixTarget> targets;std::set<std::string> seen;
        const auto services=include_custom?dns_matrix_services:std::set<std::string>{"YouTube","Telegram","ChatGPT","Claude"};for(const auto& service:services){auto domains=service_domains(service);if(service=="Telegram"&&domains.empty())domains={"telegram.org"};for(const auto& domain:domains)if(seen.insert(domain).second)targets.push_back({service,Url::parse("https://"+domain+"/")});}
        auto custom=include_custom?trim(values()[extra_id]):std::string{};if(!custom.empty()){
            std::transform(custom.begin(),custom.end(),custom.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
            if(!public_source_hostname(custom))throw std::invalid_argument("Введите только публичное имя домена, без URL/IP");
            if(seen.insert(custom).second)targets.push_back({"Свой домен",Url::parse("https://"+custom+"/")});
        }
        if(targets.empty()||targets.size()>24)throw std::runtime_error("Выберите от 1 до 24 доменов");
        return targets;
    }
    DnsTargetSignature dns_required_scope(bool catalog){
        try{return dns_target_signature(selected_dns_matrix_targets(!catalog));}catch(...){return {};}
    }
    std::string dns_pending_display()const{return dns_job_ticket.stop_requested()?"Остановка операции · итог не опубликован.":"Операция выполняется · итог ещё не опубликован.";}
    std::vector<DnsMatrixRow> current_dns_rows(std::vector<DnsMatrixRow> rows,bool catalog){
        auto now=dns_current_observation();auto required=dns_required_scope(catalog);DnsObservationStamp initial;bool complete;
        {std::lock_guard lock(dns_mutex);initial=dns_matrix_stamp;complete=dns_matrix_complete&&!dns_running;}
        std::map<std::string,std::string> endpoints;try{auto registry=read_registry(L"dns-registry.json");for(const auto& p:registry.at("providers"))for(const std::string t:{"doh","dot","doq"})endpoints[p.value("id","")+"|"+t]=p.at("protocols").value(t,"");}catch(...){}
        std::erase_if(rows,[&](const auto& row){auto it=endpoints.find(row.id+"|"+row.transport);return it==endpoints.end()||!dns_matrix_current(row,it->second,required,initial,now,complete);});
        return rows;
    }
    HWND dns_current_label(HWND ctl){if(ctl)dns_comparison_measurements.push_back(ctl);return ctl;}
    void dns_edit_scope_changed(){
        bool had_rows;{std::lock_guard lock(dns_mutex);had_rows=!dns_matrix_rows.empty();}if(!had_rows)return;
        SetTimer(hwnd,dns_scope_edit_timer,300,nullptr);
        for(auto ctl:dns_comparison_measurements)if(IsWindow(ctl)){SetWindowTextW(ctl,L"—");DWORD_PTR d=0;if(GetWindowSubclass(ctl,skin_proc,1,&d))reinterpret_cast<Skin*>(d)->palette.text=palette.muted;InvalidateRect(ctl,nullptr,FALSE);}
        if(auto note=GetDlgItem(viewport,25449)){SetWindowTextW(note,L"Прошлая проверка · состав доменов изменён");InvalidateRect(note,nullptr,FALSE);}
    }
    void start_dns_matrix(bool selected_only,bool catalog_only=false){
        if(dns_running||route_busy()||route_recovery_required){dns_feedback="Дождитесь проверки и отключите системный туннель";build();return;}
        capture();load_dns_selection();auto targets=selected_dns_matrix_targets(!catalog_only);auto registry=read_registry(L"dns-registry.json");auto excluded=dns_excluded();
        struct Attempt{std::string id,name,transport,endpoint;};
        std::vector<Attempt> attempts;
        for(const auto& p:registry.at("providers")){
            auto id=p.value("id","");if(id.empty()||(selected_only?id!=dns_selected_id:excluded.contains(id)))continue;
            for(const std::string transport:{"doh","dot","doq"}){
                if(selected_only&&transport!=dns_selected_transport)continue;
                auto endpoint=p.at("protocols").value(transport,"");if(!endpoint.empty())attempts.push_back({id,p.value("name",id),transport,endpoint});
            }
        }
        if(attempts.empty()){dns_feedback=selected_only?"Выберите доступный транспорт провайдера во вкладке DNS":"Нет отмеченных DNS-провайдеров";build();return;}
        if(dns_worker.joinable())dns_worker.join();const auto initial=dns_current_observation();if(initial.network.empty()){dns_feedback="Исходная сеть не определена";build();return;}dns_ui_observed_generation=initial.generation;SetTimer(hwnd,dns_observation_timer,1500,nullptr);const auto region_network=initial.network;const auto region_epoch=initial.route;const auto region_dir=directory;
        std::string scope;for(const auto& target:targets){if(!scope.empty())scope+=", ";scope+=target.target.host;}
        {std::lock_guard lock(dns_mutex);dns_matrix_stamp=initial;dns_matrix_complete=false;for(const auto& attempt:attempts)dns_peer_regions.erase(attempt.id+"|"+attempt.transport);dns_matrix_rows.clear();dns_matrix_open.clear();dns_matrix_scope=std::move(scope);dns_matrix_total=attempts.size();dns_matrix_finished=0;dns_feedback="Подбор: DNS A/AAAA и HTTPS к полученным адресам";}
        dns_done=false;dns_running=true;dns_access_running=true;dns_job=DnsJobKind::matrix;dns_job_region_keys.clear();for(const auto& attempt:attempts)dns_job_region_keys.insert(attempt.id+"|"+attempt.transport);
        launch_dns_job([this,attempts=std::move(attempts),targets=std::move(targets),initial,region_network,region_epoch,region_dir,window=hwnd](std::stop_token stop){
            const auto fresh=[&]{return dns_worker_fresh(initial,stop);};std::atomic_size_t next{0};
            auto work=[&]{
                while(fresh()){
                    auto index=next.fetch_add(1);if(index>=attempts.size())return;
                    const auto& a=attempts[index];DnsMatrixRow row;
                    try{row=probe_dns_matrix(a.id,a.name,a.transport,a.endpoint,targets,stop,fresh);}catch(...){}
                    if(row.id.empty()){row.id=a.id;row.name=a.name;row.transport=a.transport;row.requested=targets.size();}
                    DnsRegion region;if(row.complete&&a.transport=="doh"&&needs_dns_peer_region(a.id,a.endpoint)&&!region_network.empty()&&region_epoch==route_epoch.load()&&fresh()){std::vector<const DnsHealth*> samples;for(const auto& host:row.hosts){samples.push_back(&host.a);samples.push_back(&host.aaaa);}region=dns_peer_region_lookup(region_dir,samples,stop);}
                    {std::lock_guard lock(dns_mutex);if(region.kind==DnsRegionKind::by_ip)dns_peer_regions[a.id+"|"+a.transport]={a.endpoint,region_network,region_epoch,initial.generation,std::move(region)};if(row.complete)++dns_matrix_finished;if(!row.hosts.empty()||!stop.stop_requested())dns_matrix_rows.push_back(std::move(row));}
                    PostMessageW(window,dns_message,0,0);
                }
            };
            std::vector<std::jthread> workers;try{for(std::size_t n=0;n<std::min<std::size_t>(3,attempts.size());++n)workers.emplace_back(work);}catch(...){}
            for(auto& worker:workers)if(worker.joinable())worker.join();
            const auto stable=fresh();{std::lock_guard lock(dns_mutex);dns_matrix_complete=stable&&dns_matrix_finished==attempts.size();if(!dns_matrix_complete)for(const auto& a:attempts)dns_peer_regions.erase(a.id+"|"+a.transport);dns_feedback=!dns_matrix_complete?"Прошлая/неполная проверка: сеть изменилась или остановлено.":"Подбор завершён. Вход в аккаунты не проверялся.";}
            dns_done=true;PostMessageW(window,dns_message,0,0);
        });build();
    }
    float smart_dns_matrix_table(float w){
        load_dns_selection();float y=6;
        label("Сервисы для проверки",0,y,w*.20f,28,13,true);
        const std::array<std::string,7> svcs={"ChatGPT","Claude","Gemini","Grok","Copilot","YouTube","RuTube"};
        const float sx=w*.20f,sw=(w-sx-36)/7;
        for(int i=0;i<7;++i){auto service=svcs[i];auto ctl=dense_button(service,(dns_matrix_services.contains(service)?"✓ ":"")+service,sx+i*(sw+6),y,sw,31,[this,service]{if(dns_running)return;if(dns_matrix_services.contains(service))dns_matrix_services.erase(service);else dns_matrix_services.insert(service);build();},dns_matrix_services.contains(service),0,12);EnableWindow(ctl,!dns_running);}
        y+=40;const float bw=w*.29f;
        if(dns_running)dense_button("Остановить","■ Остановить",0,y,bw,35,[&]{dns_worker.request_stop();},true);
        else {dense_button("Подобрать лучший DNS","⌕  Подобрать лучший DNS",0,y,bw,35,[&]{start_dns_matrix(false);},true,5320);dense_button("Проверить выбранный DNS","Проверить выбранный DNS",bw+8,y,bw,35,[&]{start_dns_matrix(true);},false,5321);}
        auto field=edit(extra_id,"Дополнительный домен",2*bw+16,y,w-2*bw-16,35);EnableWindow(field,!dns_running);y+=44;
        std::vector<DnsMatrixRow> rows;std::string scope,feedback;std::size_t total=0,finished=0;
        {std::lock_guard lock(dns_mutex);rows=dns_matrix_rows;scope=dns_matrix_scope;feedback=dns_feedback;total=dns_matrix_total;finished=dns_matrix_finished;}
        panel(0,y,w,40);label(dns_selection_text(),10,y+9,w*.48f,25,13,true,true,palette.accent);
        label("Последний запуск: "+std::to_string(finished)+" / "+std::to_string(total)+" · Общий DNS: "+route_dns_label(),w*.49f,y+9,w*.51f-10,25,12,false,true,palette.muted);y+=49;
        const bool had_rows=!rows.empty();rows=current_dns_rows(std::move(rows),false);std::stable_sort(rows.begin(),rows.end(),dns_matrix_precedes);
        std::vector<std::string> shown={"ChatGPT","Claude","YouTube","RuTube"};for(const auto& service:svcs)if(shown.size()<5&&dns_matrix_services.contains(service)&&std::find(shown.begin(),shown.end(),service)==shown.end())shown.push_back(service);
        const float namew=w*.22f,dnsw=w*.13f,httpw=w*.13f,actionsw=94,service_x=namew+dnsw+httpw,servicew=(w-service_x-actionsw-8)/std::max<std::size_t>(shown.size(),1);
        panel(0,y,w,35);SetWindowLongPtrW(label("DNS-сервис",10,y+8,namew-14,24,13,true,true),GWLP_ID,5385);label("A/AAAA",namew,y+8,dnsw-5,24,12,true,true);label("HTTPS",namew+dnsw,y+8,httpw-5,24,12,true,true);
        for(std::size_t i=0;i<shown.size();++i)label(shown[i],service_x+i*servicew,y+8,servicew-3,24,11,true,true,palette.muted);
        y+=39;
        if(rows.empty()){
            // The registry is real; no measurements exist before the user explicitly runs them.
            try{auto registry=read_registry(L"dns-registry.json");int displayed=0;for(const auto& provider:registry.at("providers")){
                auto id=provider.value("id",""),name=provider.value("name",id);if(id.empty()||provider.at("protocols").value("doh","").empty())continue;
                if(displayed>=5)break;++displayed;panel(0,y,w,39);const bool chosen=dns_selected_id==id&&dns_selected_transport=="doh";
                provider_glyph(id,name,9,row_center(y,39,27),27);fit_text(label(name,42,row_center(y,39,28),namew-46,28,13,true,true),name);
                label("—",namew,y+9,dnsw-4,24,13,false,true,palette.muted);label("—",namew+dnsw,y+9,httpw-4,24,13,false,true,palette.muted);
                for(std::size_t k=0;k<shown.size();++k)label("—",service_x+k*servicew,y+9,servicew-3,24,12,false,true,palette.muted);
                dense_button(chosen?"Выбран":"Выбрать",chosen?"✓":"□",w-86,y+5,34,29,[this,id]{choose_dns_matrix_provider(id,"doh");},chosen,0,15);
                dense_button("Каталог DNS","…",w-46,y+5,36,29,[&]{dns_section=1;state().scroll=0;build();});y+=43;
            }}catch(const std::exception& e){label(e.what(),0,y,w,42,13);y+=48;}
            label(had_rows?"Реестр провайдеров · прежние замеры в журнале":"Реестр провайдеров · измерений ещё нет",0,y,w,24,12,false,false,palette.muted);y+=28;
        }
        for(const auto& row:rows){
            const auto key=row.id+"|"+row.transport;
            const bool selected=dns_selected_id==row.id&&dns_selected_transport==row.transport,opened=dns_matrix_open==key;
            panel(0,y,w,41);if(selected)line(1,y+3,2,35,palette.accent);
            provider_glyph(row.id,row.name,9,row_center(y,41,27),27);fit_text(label(row.name+" · "+row.transport,42,row_center(y,41,28),namew-47,28,13,true,true),row.name+" · "+row.transport);
            dns_current_label(label(std::to_string(row.dns_answered)+"/"+std::to_string(row.requested),namew,y+9,dnsw-4,28,12,true,true,row.dns_answered?palette.accent:palette.muted));
            dns_current_label(label(std::to_string(row.https_ok)+"/"+std::to_string(row.requested),namew+dnsw,y+9,httpw-4,28,12,true,true,row.https_ok?palette.accent:palette.muted));
            std::map<std::string,std::pair<unsigned,unsigned>> stats;for(const auto& host:row.hosts){auto& v=stats[host.target.service];++v.second;auto pass=[](const std::optional<ProfileHealth>& p){return p&&p->state==ProfileHealthState::reachable&&p->http_code>=200&&p->http_code<400;};if(pass(host.ipv4)||pass(host.ipv6))++v.first;}
            for(std::size_t i=0;i<shown.size();++i){auto it=stats.find(shown[i]);const auto fact=it==stats.end()?"—":std::to_string(it->second.first)+"/"+std::to_string(it->second.second);dns_current_label(label(fact,service_x+i*servicew,y+9,servicew-3,27,12,false,true,it!=stats.end()&&it->second.first?palette.accent:palette.muted));}
            auto choose=dense_button(selected?"Выбран":"Выбрать",selected?"✓":"□",w-86,y+6,34,29,[this,id=row.id,transport=row.transport]{choose_dns_matrix_provider(id,transport);},selected,0,15);EnableWindow(choose,!dns_running&&dns_provider_supports(row.id,row.transport));
            dense_button(opened?"Свернуть":"Подробнее",opened?"−":"…",w-46,y+6,36,29,[this,key]{dns_matrix_open=dns_matrix_open==key?"":key;build();});y+=45;
            if(opened)for(const auto& host:row.hosts){auto response=[](const std::optional<ProfileHealth>& p){return p?p->state==ProfileHealthState::reachable?"HTTP "+std::to_string(p->http_code):p->detail:"не проверено";};label(host.target.service+" · "+host.target.target.host,10,y,w-20,22,13,true);dns_current_label(label("A: "+dns_result_text(host.a)+" · "+response(host.ipv4)+"   AAAA: "+dns_result_text(host.aaaa)+" · "+response(host.ipv6),10,y+24,w-20,44,12,false,false,palette.muted));y+=73;}
        }
        const bool full=reference_body(w);const float detail_h=full?164.f:100.f;panel(0,y,w,detail_h);section_heading("Выбранный DNS",12,y+7,w-24,5386);label(dns_selection_text(),12,y+33,w*.58f-12,28,15,true,true,palette.accent);
        auto assign=dense_button("Назначить карточке","Назначить выбранный DNS",w*.60f,y+34,w*.40f-12,33,[&]{push("dns-catalog-assign");},true);EnableWindow(assign,!route_busy()&&!dns_running&&dns_provider_supports(dns_selected_id,dns_selected_transport));icon_visual(assign,19);
        if(full){const DnsMatrixRow* chosen=nullptr;for(const auto& row:rows)if(row.id==dns_selected_id&&row.transport==dns_selected_transport)chosen=&row;const std::array<std::pair<std::string,std::string>,4> summary={{{"Протокол",dns_selected_transport.empty()?"—":dns_selected_transport},{"Ответы DNS",chosen?std::to_string(chosen->dns_answered)+"/"+std::to_string(chosen->requested):"Нет замера"},{"Доступ HTTPS",chosen?std::to_string(chosen->https_ok)+"/"+std::to_string(chosen->requested):"Нет замера"},{"Состояние",chosen?(chosen->complete?"Завершён":"Не завершён"):"Не измерено"}}};const float cw=dashboard::cell(w-24,4,8);for(int i=0;i<4;++i){const float x=12+i*(cw+8);panel(x,y+73,cw,55);label(summary[i].first,x+8,y+77,cw-16,19,12,true,true,palette.muted);auto summary_value=label(summary[i].second,x+8,y+97,cw-16,26,15,true,true,palette.accent);if(i>0)dns_current_label(summary_value);}}
        label("Выбор провайдера не меняет действующие маршруты.",12,y+(full?135.f:70.f),w-24,23,12,false,true,palette.muted);y+=detail_h+8;
        {auto note=label(had_rows&&rows.empty()?"Прошлая проверка · текущие результаты не измерены. См. журнал.":rows.empty()?"Текущая сеть · измерений нет":"Текущая сеть · полный состав замера",0,y,w,38,13,true,false,palette.muted);SetWindowLongPtrW(note,GWLP_ID,25449);y+=43;}
        if(!scope.empty()){label("Домены замера: "+scope,0,y,w,53,12,false,false,palette.muted);y+=58;}
        label("HTTPS 2xx/3xx и DNS — фактические результаты. 401/403 не подтверждают доступ к аккаунту.",0,y,w,40,12,false,false,palette.muted);return y+48;
    }
    float smart_dns_compare_view(float w){
        if(w>=730)return smart_dns_matrix_table(w);
        load_dns_selection();label("Подбор Smart DNS",0,8,w,36,21,true);
        label(dns_selection_text()+" · выбор не изменяет действующие маршруты",0,49,w,42,14,true,false,palette.accent);
        const bool wide=w>=760;const int columns=wide?7:3;const float bw=(w-(columns-1)*6)/columns;int pos=0;
        for(std::string service:{"ChatGPT","Claude","Gemini","Grok","Copilot","YouTube","RuTube"}){
            auto control=button(service,(pos%columns)*(bw+6),97+(pos/columns)*38,bw,33,[this,service]{if(dns_running)return;if(dns_matrix_services.contains(service))dns_matrix_services.erase(service);else dns_matrix_services.insert(service);build();},dns_matrix_services.contains(service));
            EnableWindow(control,!dns_running);++pos;
        }
        float y=97+((pos+columns-1)/columns)*38.f;
        label("Дополнительный домен (необязательно)",0,y,w,26,14,true);y+=30;
        auto field=edit(extra_id,"example.com",0,y,w,35);EnableWindow(field,!dns_running);y+=44;
        if(dns_running){button("Остановить",0,y,w,39,[&]{dns_worker.request_stop();},true);y+=48;}
        else if(wide){const auto half=(w-8)/2;button("Подобрать лучший DNS",0,y,half,40,[&]{start_dns_matrix(false);},true,nullptr,5320);button("Проверить выбранный DNS",half+8,y,half,40,[&]{start_dns_matrix(true);},false,nullptr,5321);y+=48;}
        else{button("Подобрать лучший DNS",0,y,w,40,[&]{start_dns_matrix(false);},true,nullptr,5320);y+=47;button("Проверить выбранный DNS",0,y,w,36,[&]{start_dns_matrix(true);},false,nullptr,5321);y+=44;}
        std::vector<DnsMatrixRow> rows;std::string scope,feedback;std::size_t total=0,finished=0;
        {std::lock_guard lock(dns_mutex);rows=dns_matrix_rows;scope=dns_matrix_scope;feedback=dns_feedback;total=dns_matrix_total;finished=dns_matrix_finished;}
        label("Рейтинг по фактическим HTTPS 2xx/3xx, затем другим HTTP, DNS и задержке. 401/403 не означают доступ к аккаунту.",0,y,w,64,13,false,false,palette.muted);y+=69;
        if(dns_running)feedback=dns_pending_display();if(!feedback.empty()){label(feedback,0,y,w,46,14,true,false,dns_running?palette.muted:palette.accent);y+=51;}
        if(total){label("Проверено в последнем запуске "+std::to_string(finished)+" / "+std::to_string(total)+" подключений",0,y,w,30,16,true);y+=36;}
        if(!scope.empty()){label("Домены замера: "+scope,0,y,w,70,12,false,false,palette.muted);y+=76;}
        const bool had_rows=!rows.empty();rows=current_dns_rows(std::move(rows),false);std::stable_sort(rows.begin(),rows.end(),dns_matrix_precedes);
        auto note=label(had_rows&&rows.empty()?"Прошлая проверка · текущие результаты не измерены. См. журнал.":rows.empty()?"Текущая сеть · измерений нет":"Текущая сеть · полный состав замера",0,y,w,35,12,false,false,palette.muted);SetWindowLongPtrW(note,GWLP_ID,25449);y+=40;
        for(const auto& row:rows){
            auto key=row.id+"|"+row.transport;const bool expanded=dns_matrix_open==key;
            const float row_h=wide?108.f:153.f;panel(0,y,w,row_h);
            const auto https="HTTPS 2xx/3xx: "+std::to_string(row.https_ok)+"/"+std::to_string(row.requested)+" · HTTP: "+std::to_string(row.http_response)+"/"+std::to_string(row.requested);
            const auto dns="DNS: "+std::to_string(row.dns_answered)+"/"+std::to_string(row.requested)+(row.dns_answered?" · "+std::to_string(row.avg_dns_ms)+" мс":"");
            std::map<std::string,std::pair<unsigned,unsigned>> service_stats;
            for(const auto& host:row.hosts){auto& stats=service_stats[host.target.service];++stats.second;auto success=[](const std::optional<ProfileHealth>& p){return p&&p->http_code>=200&&p->http_code<400&&p->state==ProfileHealthState::reachable;};if(success(host.ipv4)||success(host.ipv6))++stats.first;}
            std::string services;for(const auto& [service,stats]:service_stats){if(!services.empty())services+=" · ";services+=service+" "+std::to_string(stats.first)+"/"+std::to_string(stats.second);}
            if(wide){
                provider_glyph(row.id,row.name,10,y+6,28);fit_text(label(row.name+" · "+row.transport+(row.complete?"":" · неполный"),44,y+6,w*.25f-34,28,14,true,true),row.name+" · "+row.transport);
                dns_current_label(label(dns,w*.27f,y+7,w*.22f,30,13,true,true,palette.muted));
                dns_current_label(label(https,w*.49f,y+7,w*.50f-12,30,13,true,true,palette.text));
                dns_current_label(label(services.empty()?"Нет измерений по сервисам":services,10,y+39,w-20,31,13,false,true,palette.muted));
            }else{
                provider_glyph(row.id,row.name,10,y+4,27);fit_text(label(row.name+" · "+row.transport+(row.complete?"":" · неполный"),44,y+4,w-54,27,15,true,true),row.name+" · "+row.transport);
                dns_current_label(label(https,10,y+32,w-20,25,13,true,true,palette.text));dns_current_label(label(dns,10,y+57,w-20,24,13,false,true,palette.muted));
                dns_current_label(label(services.empty()?"Нет измерений по сервисам":services,10,y+82,w-20,35,12,false,true,palette.muted));
            }
            const auto half=(w-28)/2;
            button(expanded?"Свернуть":"Подробнее",10,y+row_h-36,half,29,[this,key]{dns_matrix_open=dns_matrix_open==key?"":key;build();});
            auto choose=button(dns_selected_id==row.id&&dns_selected_transport==row.transport?"Выбран":"Выбрать",18+half,y+row_h-36,half,29,[this,id=row.id,transport=row.transport]{choose_dns_matrix_provider(id,transport);},dns_selected_id==row.id&&dns_selected_transport==row.transport);
            EnableWindow(choose,!dns_running&&dns_provider_supports(row.id,row.transport));y+=row_h+8;
            if(expanded)for(const auto& host:row.hosts){
                auto response=[](const std::optional<ProfileHealth>& p){return p?p->state==ProfileHealthState::reachable?"HTTP "+std::to_string(p->http_code):p->detail:"нет публичного адреса/не проверено";};
                label(host.target.service+" · "+host.target.target.host,10,y,w-20,26,14,true,true);y+=29;
                dns_current_label(label("A: "+dns_result_text(host.a)+" · "+response(host.ipv4)+"\nAAAA: "+dns_result_text(host.aaaa)+" · "+response(host.ipv6),10,y,w-20,58,12,false,false,palette.muted));y+=65;
            }
        }
        return y+12;
    }
    float dns_catalog_assign_view(float w){
        SetWindowLongPtrW(label("Назначить Smart DNS карточке",0,6,w,40,22,true),GWLP_ID,5415);provider_glyph(dns_selected_id,selected_dns_label(dns_selected_id),0,60,36);label("Выбранный "+dns_transport_name(dns_selected_transport)+": "+selected_dns_label(dns_selected_id)+" · сохранение не запускает туннель",44,52,w-44,58,14,false,false,palette.muted);float y=118;
        if(!store||store->readonly()||route_busy()||!dns_provider_supports(dns_selected_id,dns_selected_transport)){label("Назначение недоступно: остановите маршрутизацию и выберите поддерживаемый транспорт.",0,y,w,48,14);return y+58;}
        auto cards=routing_cards(*store);bool any=false;const auto provider=dns_selected_id,transport=dns_selected_transport;
        for(const auto& card:cards)if(card.mode==CardMode::smart_dns){any=true;tile(card.name,"Текущий провайдер: "+selected_dns_label(card.provider_id)+" · "+dns_transport_name(card.dns_transport),0,y,w,64,[this,id=card.id,provider,transport]{
            if(route_busy()||!store||store->readonly()||!dns_provider_supports(provider,transport))return;
            for(auto current:routing_cards(*store))if(current.id==id&&current.mode==CardMode::smart_dns){
                if(MessageBoxW(hwnd,L"Сохранить выбранный DNS для этой карточки? Туннель не будет запущен.",L"Контур",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
                current.provider_id=provider;current.dns_transport=transport;save_routing_card(*store,current);dns_feedback="DNS назначен карточке "+current.name;back();return;
            }
        },card.provider_id==provider&&card.dns_transport==transport);y+=72;}
        if(!any){label("Нет карточек с режимом Smart DNS. Создайте карточку в маршрутизации.",0,y,w,60,14,false,false,palette.muted);y+=66;}
        dense_button("Открыть маршрутизацию","Открыть маршрутизацию",0,y,w,36,[&]{open_section("keys");});return y+45;
    }
    std::string dns_catalog_region="Все",dns_catalog_service="Все";std::size_t dns_catalog_page=0;
    std::vector<std::string> dns_region_options(const std::string& network,const std::map<std::string,DnsPeerRegion>& observed){
        std::vector<std::string> values{"Все"};try{auto registry=read_registry(L"dns-registry.json");for(const auto& row:registry.at("providers")){const auto id=row.value("id",""),endpoint=row.at("protocols").value(dns_transport,"");if(endpoint.empty())continue;auto region=dns_region_for(id,dns_transport,endpoint,network,observed);if(std::find(values.begin(),values.end(),region.key)==values.end())values.push_back(region.key);}}catch(...){}
        if(std::find(values.begin(),values.end(),dns_catalog_region)==values.end())dns_catalog_region="Все";return values;
    }
    void next_dns_region(const std::vector<std::string>& values){auto it=std::find(values.begin(),values.end(),dns_catalog_region);dns_catalog_region=it==values.end()||std::next(it)==values.end()?"Все":*std::next(it);dns_catalog_page=0;state().scroll=0;build();}
    HWND dns_region_filter(float x,float y,float w,float h,const std::vector<std::string>& values){auto ctl=dense_button("Регион каталога: "+dns_catalog_region,"Регион: "+dns_catalog_region,x,y,w,h,[this,values]{next_dns_region(values);},false,25440,12);fit_text(ctl,"Регион: "+dns_catalog_region+" · нажмите для следующего варианта");return ctl;}

    bool native_dns_icon_list(){
        const int size=std::max(18,px(30));const bool same=native_dns_images&&native_dns_icon_px==size&&native_dns_icon_bg==palette.panel&&native_dns_icon_text==palette.text&&native_dns_icon_border==palette.border&&native_dns_icon_hc==palette.high_contrast;
        if(same)return true;
        if(native_dns_images){if(native_dns_list)ListView_SetImageList(native_dns_list,nullptr,LVSIL_SMALL);ImageList_Destroy(native_dns_images);native_dns_images=nullptr;}
        HIMAGELIST images=ImageList_Create(size,size,ILC_COLOR32|ILC_MASK,11,0);if(!images)return false;
        const auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);ID2D1DCRenderTarget* render=nullptr;ID2D1SolidColorBrush* brush=nullptr;
        bool complete=SUCCEEDED(factory->CreateDCRenderTarget(&props,&render))&&SUCCEEDED(render->CreateSolidColorBrush(color(palette.text),&brush));
        for(int mark=0;complete&&mark<11;++mark){BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=size;info.bmiHeader.biHeight=-size;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;void* bits=nullptr;HBITMAP bitmap=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bits,nullptr,0);HDC dc=CreateCompatibleDC(nullptr);if(!bitmap||!dc||!bits){if(bitmap)DeleteObject(bitmap);if(dc)DeleteDC(dc);complete=false;break;}auto old=SelectObject(dc,bitmap);RECT area{0,0,size,size};complete=SUCCEEDED(render->BindDC(dc,&area));if(complete){render->BeginDraw();render->Clear(color(palette.panel));Skin::paint_provider_mark_on(render,brush,palette,mark,size*.5f,size*.5f,static_cast<float>(size-2));complete=SUCCEEDED(render->EndDraw());}
            SelectObject(dc,old);DeleteDC(dc);if(complete){auto* pixels=static_cast<unsigned char*>(bits);for(std::size_t n=0;n<static_cast<std::size_t>(size)*size;++n)pixels[n*4+3]=255;complete=ImageList_Add(images,bitmap,nullptr)==mark;}DeleteObject(bitmap);}
        release(brush);release(render);if(!complete||ImageList_GetImageCount(images)!=11){ImageList_Destroy(images);return false;}native_dns_images=images;native_dns_icon_px=size;native_dns_icon_bg=palette.panel;native_dns_icon_text=palette.text;native_dns_icon_border=palette.border;native_dns_icon_hc=palette.high_contrast;return true;
    }
    LRESULT native_dns_notice(const NMHDR* header){
        if(!header||header->hwndFrom!=native_dns_list)return 0;if(header->code==NM_CUSTOMDRAW)return native_report_item_draw(header);if(rebuilding)return 0;
        if(header->code==LVN_ITEMCHANGED){auto* change=reinterpret_cast<const NMLISTVIEW*>(header);if((change->uChanged&LVIF_STATE)&&(change->uNewState&LVIS_SELECTED)&&change->iItem>=0&&static_cast<std::size_t>(change->iItem)<native_dns_ids.size()){
            if(!dns_running){native_dns_pending_id=native_dns_ids[change->iItem];native_dns_pending_transport=native_dns_row_transport;PostMessageW(hwnd,WM_COMMAND,MAKEWPARAM(25721,0),0);}else{const auto selected=std::find(native_dns_ids.begin(),native_dns_ids.end(),dns_selected_id);if(selected!=native_dns_ids.end()&&dns_selected_transport==native_dns_row_transport){ListView_SetItemState(native_dns_list,static_cast<int>(selected-native_dns_ids.begin()),LVIS_SELECTED,LVIS_SELECTED);}else{ListView_SetItemState(native_dns_list,change->iItem,0,LVIS_SELECTED);}}
        }}return 0;
    }
    void native_dns_table(float w,float y,float height,const std::vector<std::string>& ids,const std::vector<std::array<std::wstring,9>>& rows){
        const auto old=native_dns_list;native_dns_list=widget(WC_LISTVIEWW,"Каталог Smart DNS",25720,0,y,w,height,WS_TABSTOP|WS_BORDER|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_SHAREIMAGELISTS,viewport);
        if(old!=native_dns_list)SetWindowSubclass(native_dns_list,native_route_list_proc,27,reinterpret_cast<DWORD_PTR>(this));
        ListView_SetExtendedListViewStyle(native_dns_list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_INFOTIP);
        auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};ListView_SetBkColor(native_dns_list,rgb(palette.panel));ListView_SetTextBkColor(native_dns_list,rgb(palette.panel));ListView_SetTextColor(native_dns_list,rgb(palette.text));SendMessageW(native_dns_list,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);
        const bool icons=native_dns_icon_list();ListView_SetImageList(native_dns_list,icons?native_dns_images:nullptr,LVSIL_SMALL);SetPropW(native_dns_list,L"Contour.NativeDnsIcons",reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(icons?11:0)));
        const wchar_t* titles[]={L"Провайдер",L"Протокол",L"Регион",L"Задержка",L"Доступность",L"ChatGPT",L"Claude",L"YouTube",L"Telegram"};const float weights[]={.22f,.09f,.13f,.11f,.13f,.08f,.08f,.08f,.08f},compact_weights[]={.46f,0.f,.23f,.15f,.16f,0.f,0.f,0.f,0.f};const bool compact=w<730;const int available=std::max(40,px(w)-GetSystemMetrics(SM_CXVSCROLL)-6);int remaining=available;for(int col=0;col<9;++col){const int width=(compact?col==4:col==8)?remaining:static_cast<int>(available*(compact?compact_weights[col]:weights[col]));remaining-=width;if(old!=native_dns_list){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;c.pszText=const_cast<wchar_t*>(titles[col]);c.cx=width;c.iSubItem=col;SendMessageW(native_dns_list,LVM_INSERTCOLUMNW,col,reinterpret_cast<LPARAM>(&c));}else ListView_SetColumnWidth(native_dns_list,col,width);}
        if(old==native_dns_list&&ids==native_dns_ids&&dns_transport==native_dns_row_transport&&rows.size()==native_dns_rows.size()){for(std::size_t n=0;n<rows.size();++n)for(int col=0;col<9;++col)if(rows[n][col]!=native_dns_rows[n][col]){LVITEMW item{};item.iSubItem=col;item.pszText=const_cast<wchar_t*>(rows[n][col].c_str());SendMessageW(native_dns_list,LVM_SETITEMTEXTW,n,reinterpret_cast<LPARAM>(&item));}native_dns_rows=rows;}else{ListView_DeleteAllItems(native_dns_list);for(std::size_t n=0;n<rows.size();++n){LVITEMW item{};item.mask=LVIF_TEXT|LVIF_IMAGE;item.iItem=static_cast<int>(n);item.pszText=const_cast<wchar_t*>(rows[n][0].c_str());item.iImage=static_cast<int>(dns_provider_mark(ids[n]));SendMessageW(native_dns_list,LVM_INSERTITEMW,0,reinterpret_cast<LPARAM>(&item));item.mask=LVIF_TEXT;for(int col=1;col<9;++col){item.iSubItem=col;item.pszText=const_cast<wchar_t*>(rows[n][col].c_str());SendMessageW(native_dns_list,LVM_SETITEMTEXTW,n,reinterpret_cast<LPARAM>(&item));}}native_dns_ids=ids;native_dns_rows=rows;native_dns_row_transport=dns_transport;}
        const auto at=std::find(ids.begin(),ids.end(),dns_selected_id);if(at!=ids.end()&&dns_selected_transport==dns_transport){const int row=static_cast<int>(at-ids.begin());if(ListView_GetNextItem(native_dns_list,-1,LVNI_SELECTED)!=row){ListView_SetItemState(native_dns_list,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);ListView_EnsureVisible(native_dns_list,row,FALSE);}}else ListView_SetItemState(native_dns_list,-1,0,LVIS_SELECTED);
        EnableWindow(native_dns_list,!dns_running);
    }
    float dns_reference_catalog(float w){
        load_dns_selection();float y=6;const bool broad=w>=730;
        std::vector<DnsMatrixRow> measured;std::map<std::string,DnsPeerRegion> observed;std::string feedback;{std::lock_guard lock(dns_mutex);measured=dns_matrix_rows;observed=dns_peer_regions;feedback=dns_feedback;}if(dns_running&&(dns_job==DnsJobKind::single||dns_job==DnsJobKind::matrix))for(const auto& key:dns_job_region_keys)observed.erase(key);const bool prior_matrix=!measured.empty();measured=current_dns_rows(std::move(measured),true);if(dns_running)feedback=dns_pending_display();else if(prior_matrix&&measured.empty())feedback="Прошлая проверка · текущая матрица не измерена. См. журнал.";
        const auto health_network=dns_health_network();Json ledger;try{ledger=dns_health_ledger();}catch(...){}const auto network=dns_current_observation().network;auto options=dns_region_options(network,observed);
        auto compatibility=[](const DnsMatrixRow* result,const std::string& service){if(!result||!result->complete)return std::string("—");unsigned tested=0,passed=0;auto pass=[](const std::optional<ProfileHealth>& p){return p&&p->state==ProfileHealthState::reachable&&p->http_code>=200&&p->http_code<400;};for(const auto& host:result->hosts)if(host.target.service==service){++tested;if(pass(host.ipv4)||pass(host.ipv6))++passed;}if(!tested)return std::string("—");return passed==tested?std::string("✓"):passed?std::string("!"):std::string("×");};
        const float gap=6,h=34,search_width=broad?w*.28f:w-78;
        edit(target_id,"Поиск провайдера / URL",0,y,search_width,h);dense_button("Поиск DNS","Найти",search_width+gap,y,72,h,[&]{capture();dns_catalog_page=0;build();});
        if(!broad)y+=h+gap;
        const float fx=broad?search_width+84:0,fw=(w-fx-3*gap)/4;
        dns_region_filter(fx,y,fw,h,options);dense_button("Протокол каталога",dns_transport=="doh"?"DoH":dns_transport=="dot"?"DoT":"DoQ",fx+fw+gap,y,fw,h,[&]{if(!dns_running){dns_transport=dns_transport=="doh"?"dot":dns_transport=="dot"?"doq":"doh";dns_catalog_page=0;build();}},false,25441);
        dense_button("Фильтр совместимости",dns_catalog_service,fx+2*(fw+gap),y,fw,h,[&]{dns_catalog_service=dns_catalog_service=="Все"?"YouTube":dns_catalog_service=="YouTube"?"Telegram":dns_catalog_service=="Telegram"?"ChatGPT":dns_catalog_service=="ChatGPT"?"Claude":"Все";dns_catalog_page=0;build();});
        dense_button("Обновить реестр","Обновить",fx+3*(fw+gap),y,fw,h,[&]{update_dns_registry();});y+=h+8;
        auto heading=label("Провайдер",0,y,w,24,14,true);SetWindowLongPtrW(heading,GWLP_ID,5410);y+=29;
        struct CatalogRow{std::string id,name,endpoint;DnsRegion region;const DnsMatrixRow* result=nullptr;bool quarantined=false;};std::vector<CatalogRow> filtered;std::string first_doh_id,query=values()[target_id];std::transform(query.begin(),query.end(),query.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        try{auto registry=read_registry(L"dns-registry.json");for(const auto& r:registry.at("providers")){auto id=r.value("id",""),name=r.value("name",id),endpoint=r.at("protocols").value(dns_transport,"");if(first_doh_id.empty()&&!r.at("protocols").value("doh","").empty())first_doh_id=id;if(endpoint.empty())continue;auto region=dns_region_for(id,dns_transport,endpoint,network,observed);if(dns_catalog_region!="Все"&&dns_catalog_region!=region.key)continue;auto searchable=name+" "+endpoint+" "+region.label;std::transform(searchable.begin(),searchable.end(),searchable.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});if(!query.empty()&&searchable.find(query)==std::string::npos)continue;const DnsMatrixRow* result=nullptr;for(const auto& m:measured)if(m.id==id&&m.transport==dns_transport)result=&m;if(dns_catalog_service!="Все"&&compatibility(result,dns_catalog_service)!="✓")continue;filtered.push_back({id,name,endpoint,region,result,dns_quarantined(ledger,health_network,id,dns_signature(r))});}}catch(const std::exception& e){label(e.what(),0,y,w,35,13);y+=39;}
        const auto chosen_id=dns_selected_id,chosen_transport=dns_selected_transport;const auto endpoint=dns_endpoint_now(chosen_id,chosen_transport);const auto selected_text=chosen_id.empty()?"Не выбран":selected_dns_label(chosen_id)+" · "+dns_transport_name(chosen_transport);const DnsMatrixRow* chosen=nullptr;for(const auto& r:measured)if(r.id==chosen_id&&r.transport==chosen_transport)chosen=&r;const auto region=chosen_id.empty()?DnsRegion{}:dns_region_for(chosen_id,chosen_transport,endpoint,network,observed);
        panel(0,y,w,32);provider_glyph(chosen_id,selected_text,5,y+2,28);auto selected=label(selected_text,38,y+3,w-46,26,14,true,true);SetWindowLongPtrW(selected,GWLP_ID,25442);fit_text(selected,selected_text+" · "+endpoint);y+=37;
        const int cols=broad?5:3;const float bw=(w-(cols-1)*gap)/cols;auto action=[&](int n,const std::string& name,const std::string& caption,std::function<void()> fn,bool primary=false,int id=0){return dense_button(name,caption,(n%cols)*(bw+gap),y+(n/cols)*34,bw,29,std::move(fn),primary,id);};
        auto check=action(0,"Тестировать выбранный","Проверить",[&]{dns_matrix_services={"YouTube","Telegram","ChatGPT","Claude"};start_dns_matrix(true,true);},true,25724);EnableWindow(check,!dns_running&&dns_provider_supports(chosen_id,chosen_transport));auto bench=action(1,"Бенчмарк все","Проверить всё",[&]{dns_matrix_services={"YouTube","Telegram","ChatGPT","Claude"};start_dns_matrix(false,true);},false,25725);EnableWindow(bench,!dns_running);action(2,"Сравнить DNS","Сравнить",[&]{dns_section=0;state().scroll=0;build();},false,5322);auto assign=action(3,"Назначить DNS","Назначить",[&]{push("dns-catalog-assign");},true,5414);EnableWindow(assign,!route_busy()&&!dns_running&&dns_provider_supports(chosen_id,chosen_transport));auto health=action(4,"Контроль DNS и автоотбор","Контроль DNS",[&]{start_dns_availability();},false,25443);EnableWindow(health,!dns_running&&!route_busy()&&!route_recovery_required);y+=((5+cols-1)/cols)*34;
        if(dns_running){button("Остановить проверку",0,y,w,28,[&]{dns_worker.request_stop();},true);y+=34;}
        RECT area{};GetClientRect(viewport,&area);const float logical_h=area.bottom/factor();const std::size_t page_rows=static_cast<std::size_t>(std::clamp(static_cast<int>((logical_h-y-(broad?118.f:90.f))/34.f),broad?4:2,8));const auto pages=std::max<std::size_t>(1,(filtered.size()+page_rows-1)/page_rows);dns_catalog_page=std::min(dns_catalog_page,pages-1);
        std::vector<std::string> ids;std::vector<std::array<std::wstring,9>> rows;for(std::size_t n=dns_catalog_page*page_rows;n<std::min(filtered.size(),(dns_catalog_page+1)*page_rows);++n){const auto& row=filtered[n];auto* result=row.result;const auto rating=dns_measured_rating(ledger,health_network,row.id,dns_transport,row.endpoint);const auto available=row.quarantined?std::string("Автоиск."):rating.total?"DNS "+std::to_string(100*rating.usable/rating.total)+"%":result&&result->complete&&result->requested?std::to_string(100*result->https_ok/result->requested)+"% · "+std::to_string(result->https_ok)+"/"+std::to_string(result->requested):"—";ids.push_back(row.id);rows.push_back({wide(row.name),wide(dns_transport_name(dns_transport)),wide(row.region.label),wide(result&&result->dns_answered?std::to_string(result->avg_dns_ms)+" мс":"—"),wide(available),wide(compatibility(result,"ChatGPT")),wide(compatibility(result,"Claude")),wide(compatibility(result,"YouTube")),wide(compatibility(result,"Telegram"))});}
        const float table_h=std::max(92.f,32.f+static_cast<float>(std::max<std::size_t>(2,ids.size()))*34.f);native_dns_table(w,y,table_h,ids,rows);y+=table_h+5;
        if(!native_dns_images){label("Пиктограммы недоступны; названия DNS сохранены.",0,y,w,26,12,false,false,palette.muted);y+=30;}
        if(filtered.empty()){SetWindowLongPtrW(label("Нет провайдеров по фильтрам",0,y,w,28,13,false,false,palette.muted),GWLP_ID,5411);y+=34;}
        else{auto prev=dense_button("Предыдущая страница","‹",0,y,40,27,[&]{if(dns_catalog_page)--dns_catalog_page;build();});EnableWindow(prev,dns_catalog_page>0);auto page_label=label(std::to_string(dns_catalog_page+1)+" / "+std::to_string(pages)+" · провайдеров "+std::to_string(filtered.size()),47,y+3,w-94,24,12,false);SetWindowLongPtrW(page_label,GWLP_ID,5412);auto next=dense_button("Следующая страница","›",w-40,y,40,27,[&]{++dns_catalog_page;build();},false,5413);EnableWindow(next,dns_catalog_page+1<pages);y+=34;}
        const float pane_h=broad?82.f:87.f;panel(0,y,w,pane_h);
        const auto detail=endpoint.empty()?std::string("Адрес не выбран"):endpoint;fit_text(label(detail,8,y+2,w-16,20,12,false,true,palette.muted),detail);fit_text(label(region.label+" · "+(smart_dns_phase==SmartDnsGatewayPhase::listening?"Локально активен: "+smart_dns_provider:"Локальный шлюз выключен"),8,y+22,w-16,20,12,false,true,palette.muted),region.detail);
        const auto availability=chosen&&chosen->complete&&chosen->requested?std::to_string(100*chosen->https_ok/chosen->requested)+" %":"—";const auto availability_note=chosen&&chosen->complete?std::to_string(chosen->https_ok)+" / "+std::to_string(chosen->requested)+" HTTPS":"HTTPS не измерено";
        auto av_title=label("Доступность",10,y+42,w*.3f-12,22,12,true,true);SetWindowLongPtrW(av_title,GWLP_ID,25204);auto av=label(availability,w*.3f,y+42,w*.2f,22,15,true,true);SetWindowLongPtrW(av,GWLP_ID,25205);auto av_note=label(availability_note,w*.5f,y+42,w*.5f-10,22,12,false,true,palette.muted);SetWindowLongPtrW(av_note,GWLP_ID,25206);fit_text(av_note,availability_note);
        std::string facts="DNS: "+(chosen&&chosen->dns_answered?std::to_string(chosen->avg_dns_ms)+" мс":"—")+" · GPT "+compatibility(chosen,"ChatGPT")+" · Claude "+compatibility(chosen,"Claude")+" · YouTube "+compatibility(chosen,"YouTube")+" · TG "+compatibility(chosen,"Telegram");fit_text(label(facts,10,y+63,w-20,broad?16.f:21.f,12,false,true,palette.muted),facts);y+=pane_h+8;
        if(!feedback.empty()){label(feedback,0,y,w,42,13,false,false,palette.muted);y+=48;}
        const std::array<std::string,7> services={"ChatGPT","Claude","Gemini","Grok","Copilot","YouTube","RuTube"};const int sc=broad?7:3;const float sw=(w-(sc-1)*gap)/sc;for(int n=0;n<7;++n){auto service=services[n];auto ctl=dense_button(service,service,(n%sc)*(sw+gap),y+(n/sc)*35,sw,30,[this,service]{if(dns_running)return;dns_service=service;{std::lock_guard lock(dns_mutex);dns_feedback.clear();smart_dns_gateway_feedback.clear();}build();},dns_service==service);EnableWindow(ctl,!dns_running);}y+=((7+sc-1)/sc)*35;
        if(!chosen_id.empty()){const bool off=dns_excluded().contains(chosen_id);const float tw=(w-2*gap)/3;auto exclude=dense_button(off?"Включить в проверку":"Отмечен · отключить",off?"Включить":"Исключить",0,y,tw,32,[this,chosen_id,off]{if(!dns_running)dns_exclude(chosen_id,!off);});EnableWindow(exclude,!dns_running);auto one=dense_button("Проверить этот DNS","Проверить DNS",tw+gap,y,tw,32,[this,chosen_id,chosen_transport]{dns_transport=chosen_transport;check_smart_dns(chosen_id);});EnableWindow(one,!dns_running&&dns_provider_supports(chosen_id,chosen_transport));if(chosen_transport=="doh"){auto https=dense_button("DNS + HTTPS выбранный","DNS + HTTPS",2*(tw+gap),y,tw,32,[this,chosen_id]{dns_transport="doh";check_smart_dns(chosen_id,true);});EnableWindow(https,!dns_running);}y+=37;
            std::string previous;const auto now=dns_current_observation();{std::lock_guard lock(dns_mutex);auto it=dns_results.find(chosen_id+"|"+chosen_transport);if(it!=dns_results.end()&&!(dns_running&&dns_job==DnsJobKind::single)){const auto domains=service_domains(dns_service);const bool current=!domains.empty()&&dns_single_current(chosen_id,chosen_transport,domains.front(),endpoint,now);previous=(current?std::string("Текущий замер · "):std::string("Прошлая проверка · "))+dns_single_domain+"\nA: "+dns_result_text(it->second.first)+" · AAAA: "+dns_result_text(it->second.second);auto access=dns_access_results.find(chosen_id);if(chosen_transport=="doh"&&access!=dns_access_results.end())previous+="\n"+access->second;}}if(!previous.empty()){label(previous,0,y,w,64,13,false,false,palette.muted);y+=70;}
        }
        if(!first_doh_id.empty()){auto first=button("DNS + HTTPS через полученный IP",0,y,(w-8)/2,32,[this,id=first_doh_id]{dns_transport="doh";check_smart_dns(id,true);},false,nullptr,5113);EnableWindow(first,!dns_running);auto choose=button(chosen_id==first_doh_id&&chosen_transport=="doh"?"✓ Выбран DoH":"Выбрать DoH",(w+8)/2,y,(w-8)/2,32,[this,id=first_doh_id]{choose_dns_matrix_provider(id,"doh");},chosen_id==first_doh_id&&chosen_transport=="doh",nullptr,5114);EnableWindow(choose,!dns_running);y+=40;}
         label("DNS-ответ, HTTP и доступ к аккаунту различаются. Выбор не изменяет действующие маршруты.",0,y,w,44,12,false,false,palette.muted);return y+50;
    }
    float smart_dns_catalog_view(float w){return dns_reference_catalog(w);}
    bool custom_dns_editable()const{return !dns_running&&!route_busy()&&!route_recovery_required&&!smart_dns_busy()&&store&&!store->readonly();}
    CustomDnsProfile custom_dns_draft(){
        capture();return validate_custom_dns_profile({custom_dns_edit_id.empty()?"custom-dns-00000000-0000-0000-0000-000000000000":custom_dns_edit_id,values()[target_id],custom_dns_transport,values()[code_id]});
    }
    void reset_custom_dns_editor(const CustomDnsProfile& p={}){
        if(dns_running)return;custom_dns_edit_id=p.id;custom_dns_transport=p.transport.empty()?"doh":p.transport;custom_dns_feedback.clear();
        if(auto c=GetDlgItem(viewport,target_id))SetWindowTextW(c,wide(p.name).c_str());if(auto c=GetDlgItem(viewport,code_id))SetWindowTextW(c,wide(p.endpoint).c_str());
        values()[target_id]=p.name;values()[code_id]=p.endpoint;build();
    }
    void persist_custom_dns(){
        if(!custom_dns_editable())return;
        try{auto draft=custom_dns_draft();if(custom_dns_edit_id.empty())draft.id.clear();auto saved=save_custom_dns_profile(*store,std::move(draft));reset_custom_dns_editor(saved);custom_dns_feedback="Свой DNS сохранён. Выберите его отдельно; активный маршрут не меняется.";}
        catch(const std::exception& e){custom_dns_feedback=e.what();}build();
    }
    void start_custom_dns_test(){
        if(!custom_dns_editable())return;
        try{
            auto draft=custom_dns_draft();if(MessageBoxW(hwnd,L"Отправить только DNS A и AAAA для example.com на указанный сервер? Это не проверка доступа к аккаунтам и не запуск маршрута.",L"Свой Smart DNS",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
            auto initial=dns_current_observation();if(initial.network.empty())throw std::runtime_error("Исходная сеть не определена");
            if(dns_worker.joinable())dns_worker.join();dns_ui_observed_generation=initial.generation;SetTimer(hwnd,dns_observation_timer,1500,nullptr);
            {std::lock_guard lock(dns_mutex);custom_dns_test_endpoint=draft.endpoint;custom_dns_test_transport=draft.transport;custom_dns_test_stamp=initial;custom_dns_test_complete=false;custom_dns_test_text="Проверка DNS…";}
            dns_done=false;dns_running=true;dns_access_running=true;custom_dns_running=true;dns_job=DnsJobKind::custom;dns_job_region_keys.clear();launch_dns_job([this,draft,initial,window=hwnd](std::stop_token stop){
                DnsHealth a,aaaa;bool complete=false;try{if(dns_worker_fresh(initial,stop)){a=probe_custom_dns(draft.endpoint,draft.transport,"example.com",1,stop);if(dns_worker_fresh(initial,stop)){aaaa=probe_custom_dns(draft.endpoint,draft.transport,"example.com",28,stop);complete=dns_worker_fresh(initial,stop);}}}catch(...){}
                {std::lock_guard lock(dns_mutex);custom_dns_test_complete=complete;custom_dns_test_text=complete?"DNS A: "+dns_result_text(a)+" · AAAA: "+dns_result_text(aaaa):"Проверка не завершена или сеть изменилась";}
                dns_done=true;PostMessageW(window,dns_message,0,0);
            });custom_dns_feedback="Проверяется только выбранный защищённый DNS.";build();
        }catch(const std::exception& e){custom_dns_feedback=e.what();build();}
    }
    float custom_dns_view(float w){
        load_dns_selection();label("Свои Smart DNS профили",0,8,w,36,21,true);label("Локальные профили DoH / DoT, отдельные от реестра. Сохранение и выбор не запускают туннель.",0,50,w,52,13,false,false,palette.muted);
        const bool editable=custom_dns_editable();float y=108;const float half=(w-8)/2;
        const std::string transport_label=custom_dns_transport=="doh"?"DoH · HTTPS":"DoT · TLS";auto type=dense_button("Транспорт своего DNS: "+transport_label,transport_label,0,y,half,35,[&]{if(custom_dns_editable()&&custom_dns_edit_id.empty()){capture();custom_dns_transport=custom_dns_transport=="doh"?"dot":"doh";build();}},false,25461);EnableWindow(type,editable&&custom_dns_edit_id.empty());
        auto fresh=dense_button("Новый профиль DNS","＋ Новый",half+8,y,half,35,[&]{reset_custom_dns_editor();},false,25464);EnableWindow(fresh,editable);y+=42;
        auto name=edit(target_id,"Название профиля",0,y,w,36);EnableWindow(name,editable);SendMessageW(name,EM_SETLIMITTEXT,128,0);y+=43;
        auto endpoint=edit(code_id,custom_dns_transport=="doh"?"https://dns.example.com/dns-query":"dns.example.com:853",0,y,w,36);EnableWindow(endpoint,editable);SendMessageW(endpoint,EM_SETLIMITTEXT,512,0);y+=43;
        auto save=dense_button("Сохранить свой DNS","Сохранить",0,y,half,37,[&]{persist_custom_dns();},true,25462);EnableWindow(save,editable);
        auto test=dense_button(custom_dns_running?"Остановить проверку":"Проверить свой DNS",custom_dns_running?"Остановить":"Проверить DNS",half+8,y,half,37,[&]{if(custom_dns_running)dns_worker.request_stop();else start_custom_dns_test();},false,25463);EnableWindow(test,editable||custom_dns_running);y+=44;
        auto feedback_ctl=label(custom_dns_feedback.empty()?"URL без пароля, параметров и фрагмента. TLS и публичный IP обязательны.":custom_dns_feedback,0,y,w,55,13,false,false,palette.muted);SetWindowLongPtrW(feedback_ctl,GWLP_ID,25465);y+=62;
        std::string result;{const auto observed=dns_current_observation();std::lock_guard lock(dns_mutex);bool exact=false;try{exact=custom_dns_test_endpoint==canonical_custom_dns_endpoint(parse_custom_dns_endpoint(values()[code_id],custom_dns_transport))&&custom_dns_test_transport==custom_dns_transport;}catch(...){}
            if(dns_running&&dns_job==DnsJobKind::custom)result=dns_pending_display();else if(!custom_dns_test_text.empty())result=(exact&&!(dns_running&&dns_job==DnsJobKind::custom)&&dns_observation_current(custom_dns_test_stamp,observed,custom_dns_test_complete)?std::string("Текущая проверка · "):std::string("Прошлая/неполная проверка · "))+custom_dns_test_text;}
        auto result_ctl=label(result.empty()?"Не проверено":result,0,y,w,63,13,false,false,palette.muted);SetWindowLongPtrW(result_ctl,GWLP_ID,25466);y+=70;
        auto assign=dense_button("Назначить выбранный свой DNS","Назначить выбранный карточке",0,y,w,35,[&]{push("dns-catalog-assign");},true,25470);EnableWindow(assign,editable&&custom_dns_id(dns_selected_id)&&dns_provider_supports(dns_selected_id,dns_selected_transport));y+=44;
        label("Сохранённые профили DNS",0,y,w,30,16,true);y+=37;
        try{if(!store)throw std::runtime_error("Хранилище недоступно");auto profiles=load_custom_dns_profiles(*store);if(profiles.empty()){label("Своих профилей пока нет",0,y,w,34,13,false,false,palette.muted);return y+42;}
            for(std::size_t i=0;i<profiles.size();++i){const auto p=profiles[i];const bool chosen=dns_selected_id==p.id&&dns_selected_transport==p.transport;reference_selection_panel(0,y,w,104,chosen);provider_glyph(p.id,p.name,10,y+9,32);fit_text(label(p.name+" · "+dns_transport_name(p.transport),49,y+8,w-59,28,15,true,true),p.name);fit_text(label(p.endpoint,12,y+39,w-24,24,12,false,true,palette.muted),p.endpoint);const auto third=(w-32)/3;
                auto choose=dense_button("Выбрать свой DNS "+p.name,chosen?"✓ Выбран":"Выбрать",10,y+68,third,29,[this,p]{choose_dns_matrix_provider(p.id,p.transport);},chosen,i==0?25467:0);EnableWindow(choose,!dns_running);
                auto change=dense_button("Редактировать свой DNS "+p.name,"Редактировать",16+third,y+68,third,29,[this,p]{reset_custom_dns_editor(p);},false,i==0?25468:0);EnableWindow(change,editable);
                auto erase=dense_button("Удалить свой DNS "+p.name,"Удалить",22+2*third,y+68,third,29,[this,p]{if(!custom_dns_editable()||MessageBoxW(hwnd,L"Удалить сохранённый DNS? Назначенный карточке профиль удалить нельзя.",L"Свой Smart DNS",MB_YESNO|MB_ICONWARNING)!=IDYES)return;try{delete_custom_dns_profile(*store,p.id);if(dns_selected_id==p.id){dns_selected_id.clear();store->set("smart-dns-selected-v1","");}if(custom_dns_edit_id==p.id)reset_custom_dns_editor();custom_dns_feedback="Профиль удалён.";}catch(const std::exception& e){custom_dns_feedback=e.what();}build();},false,i==0?25469:0);EnableWindow(erase,editable);y+=112;
            }
        }catch(const std::exception& e){label(e.what(),0,y,w,55,13);y+=63;}
        return y+12;
    }
    float smart_dns_connection_view(float w){
        load_dns_selection();label("Подключение Smart DNS",0,8,w,36,21,true);
        label("Выбран: "+dns_selection_text(),0,51,w,42,15,true,false,palette.accent);
        button("Выбрать в каталоге DNS",0,99,(w-8)/2,37,[&]{dns_section=1;build();});button("Свои DNS профили",(w+8)/2,99,(w-8)/2,37,[&]{push("dns-custom");},false,nullptr,25460);
        label("Локальный шлюз · SOCKS5",0,145,w,29,17,true);
        label((smart_dns_provider.empty()?"Нет активного провайдера":smart_dns_provider)+" · "+smart_dns_gateway_status(),0,180,w,50,14,true,false,palette.accent);
        label("Приложение должно поддерживать SOCKS5 с временным логином и паролем и передачу имени домена. Системный DNS не меняется.",0,238,w,66,14,false,false,palette.muted);
        float y=311;
        if(smart_dns_busy()||smart_dns_phase==SmartDnsGatewayPhase::error){
            const float half=(w-8)/2;
            button("Остановить шлюз",0,y,half,34,[&]{stop_smart_dns_gateway();},false,nullptr,5115);
            if(smart_dns_phase==SmartDnsGatewayPhase::listening){
                button("Копировать SOCKS5",half+8,y,half,34,[&]{copy_smart_dns_gateway();},true,nullptr,5116);y+=42;
                button(dns_running?"Остановить проверку":"Проверить шлюз",0,y,w,36,[&]{if(dns_running)dns_worker.request_stop();else check_smart_dns_gateway();},true,nullptr,5117);
            }
            y+=44;
        }else{
            auto ctl=button(dns_selected_transport=="doh"?"Запустить шлюз выбранного DoH":dns_selected_transport=="dot"?"Запустить шлюз выбранного DoT":"Запустить шлюз выбранного DoQ",0,y,w,40,[&]{start_smart_dns_gateway(dns_selected_id); },true,nullptr,5325);
            EnableWindow(ctl,!dns_running&&!route_busy()&&!dns_selected_id.empty());y+=48;
            if(dns_selected_transport!="doh"||custom_dns_id(dns_selected_id)){label("Защищённый DNS: TLS / QUIC без fallback. До 4 одновременных соединений; отдельный защищённый DNS-процесс на запрос A/AAAA может добавить задержку. Слушатель не подтверждает доступность сервера.",0,y,w,84,13,false,false,palette.muted);y+=91;}
        }
        std::string note;std::vector<std::pair<std::string,ProfileHealth>> checks;
        {std::lock_guard lock(dns_mutex);note=smart_dns_gateway_feedback;checks=smart_dns_gateway_rows;}if(dns_running&&dns_job==DnsJobKind::gateway){note=dns_pending_display();checks.clear();}
        if(!note.empty()){label(note,0,y,w,62,13,false,false,dns_running?palette.muted:palette.accent);y+=70;}
        for(const auto& [domain,check]:checks){label(domain+" · "+check.detail,0,y,w,44,13,false,true,palette.muted);y+=48;}
        label("Через карточки маршрутов",0,y,w,30,17,true);y+=38;
        label("Для Edge и других программ выберите Smart DNS на карточке и назначьте провайдера для доменов сервиса. Это отдельный системный режим; запуск потребует подтверждения.",0,y,w,80,14,false,false,palette.muted);y+=87;
        button("Открыть карточки маршрутов",0,y,w,39,[&]{open_section("keys");},true);
        return y+52;
    }
    float dns_rules_view(float w){
        label("Правила сервисов",0,7,w,36,21,true);label("Smart DNS назначается отдельно карточке. Сохранённая конфигурация не означает активный туннель.",0,48,w,50,13,false,false,palette.muted);float y=104;
        if(store)for(const auto& card:routing_cards(*store))if(card.mode==CardMode::smart_dns){panel(0,y,w,68);service_glyph(card.name,12,y+15,34);label(card.name,55,y+8,w*.40f-55,25,16,true,true);label(std::to_string(card.domains.size())+" доменов",55,y+37,w*.40f-55,22,12,false,true,palette.muted);provider_glyph(card.provider_id,selected_dns_label(card.provider_id),w*.42f,row_center(y,68,30),30);fit_text(label(selected_dns_label(card.provider_id)+" · "+dns_transport_name(card.dns_transport),w*.42f+37,y+12,w*.34f-37,43,14,true,true),selected_dns_label(card.provider_id)+" · "+dns_transport_name(card.dns_transport));auto action=dense_button("Настроить "+card.name,"Настроить",w*.77f,y+17,w*.23f-10,34,[this,card]{if(!route_busy())edit_card(card);});EnableWindow(action,!route_busy());y+=76;}
        dense_button("Открыть маршрутизацию","Открыть маршрутизацию",0,y,w,36,[&]{open_section("keys");},true);return y+48;
    }
    float dns_journal_view(float w){
        label("Журнал Smart DNS",0,7,w,36,21,true);std::vector<DnsMatrixRow> rows;std::string status,scope;{std::lock_guard lock(dns_mutex);rows=dns_matrix_rows;status=dns_feedback;scope=dns_matrix_scope;}if(dns_running){status=dns_pending_display();if(dns_job==DnsJobKind::matrix)rows.clear();}
        float y=53;panel(0,y,w,66);label(status.empty()?"В этом сеансе проверок нет":status,12,y+8,w-24,25,14,true,true,dns_running?palette.muted:palette.accent);label(scope.empty()?"Домены не измерены":scope,12,y+35,w-24,24,12,false,true,palette.muted);y+=76;
        for(const auto& row:rows){panel(0,y,w,69);provider_glyph(row.id,row.name,12,y+6,28);fit_text(label(row.name+" · "+row.transport,48,y+6,w-60,28,15,true,true),row.name+" · "+row.transport);label(row.complete?("История замера · DNS "+std::to_string(row.dns_answered)+"/"+std::to_string(row.requested)+" · HTTPS 2xx/3xx "+std::to_string(row.https_ok)+"/"+std::to_string(row.requested)):"Замер неполный",12,y+37,w-24,25,13,false,true,palette.muted);y+=77;for(const auto& host:row.hosts){auto response=[](const std::optional<ProfileHealth>& h){return h?h->detail:"не проверено";};label(host.target.service+" · "+host.target.target.host,12,y,w-24,24,13,true);label("Прошлый замер A: "+dns_result_text(host.a)+" · "+response(host.ipv4)+"\nAAAA: "+dns_result_text(host.aaaa)+" · "+response(host.ipv6),12,y+25,w-24,55,12,false,false,palette.muted);y+=85;}}
        dense_button("Открыть подробное сравнение","Открыть подробное сравнение",0,y,w,35,[&]{dns_section=0;state().scroll=0;build();});return y+45;
    }
    float smart_dns_view(float w){
        if(dns_section==1)return smart_dns_catalog_view(w);
        if(dns_section==2)return smart_dns_connection_view(w);
        if(dns_section==3)return dns_rules_view(w);
        if(dns_section==4)return dns_journal_view(w);
        return smart_dns_compare_view(w);
    }
    float card_dns_view(float w){
        label("Провайдер Smart DNS",0,8,w,36,21,true);label("Доступность зависит от сети. Здесь показан каталог, не результат проверки.",0,49,w,50,13,false,false,palette.muted);float y=110;
        try{auto registry=read_registry(L"dns-registry.json");auto excluded=dns_excluded();for(const auto& p:registry.at("providers")){
            auto id=p.value("id",""),name=p.value("name",id);if(id.empty())continue;
            for(const std::string transport:{"doh","dot","doq"}){if(p.at("protocols").value(transport,"").empty())continue;const auto protocol=dns_transport_name(transport);provider_inline_visual(tile(name+" · "+protocol,p.at("protocols").value(transport,"")+(excluded.contains(id)?" · исключён из массовой проверки":""),0,y,w,61,[this,id,transport]{card_draft.provider_id=id;card_draft.dns_transport=transport;back();},card_draft.provider_id==id&&card_draft.dns_transport==transport),id);y+=70;}
        }}catch(const std::exception& e){label(e.what(),0,y,w,60,14);y+=70;}return y+12;
    }
    void finish_source_update(){
        if(source_done&&source_running){if(source_worker.joinable())source_worker.join();source_running=false;source_exit_running=false;source_paused=false;invalidate_scanner_history(true);
            const bool interrupted_fetch=source_fetch_cancelled.exchange(false);if(interrupted_fetch){source_scan_after_fetch=false;source_cache_loaded=false;restore_source_cache();build();return;}
            if(source_scan_after_fetch){source_scan_after_fetch=false;std::vector<std::size_t> checks;{std::lock_guard lock(source_mutex);checks.resize(source_rows.size());for(std::size_t i=0;i<checks.size();++i)checks[i]=i;}if(!checks.empty()){check_source(std::move(checks));return;}}}
        if(root==1&&state().page=="routing-sources"){const auto now=GetTickCount64();if(!source_running||source_catalog_first||now-source_view_last_render>=1000){source_view_last_render=now;build();}}
    }
    void restore_source_cache(){
        if(source_cache_loaded||source_running)return;source_cache_loaded=true;
        if(!store)return;
        source_running=true;source_done=false;
        {std::lock_guard lock(source_mutex);source_feedback="Загрузка сохранённого списка…";}
        source_worker=std::jthread([this,dir=directory,window=hwnd](std::stop_token stop){
            try{
                Store saved(dir,true);auto cache=load_source_cache(saved);std::vector<SourceRow> rows;rows.reserve(cache.rows.size());
                for(auto& row:cache.rows){if(stop.stop_requested())break;auto profile=GatewayProfile::parse(row.uri);std::string rating_id;try{rating_id=profile_id(profile);}catch(...){}if(row.source_ids.empty()&&!row.source_id.empty())row.source_ids.push_back(row.source_id);rows.push_back({std::move(row.uri),std::move(row.source),std::move(profile),std::nullopt,{},std::nullopt,std::move(row.source_id),std::move(row.measured_at),std::move(row.previous_state),row.previous_https_ms,std::move(row.source_ids)});rows.back().rating_id=std::move(rating_id);}
                std::lock_guard lock(source_mutex);source_rows=std::move(rows);++source_rows_revision;source_states=std::move(cache.source_states);source_fetched_at=cache.fetched_at;
                source_feedback=source_rows.empty()?"Сохранённых кандидатов нет":"Сохранено "+cache.fetched_at+" · "+std::to_string(source_rows.size())+" кандидатов · требуется свежая проверка";
            }catch(const std::exception& e){std::lock_guard lock(source_mutex);source_feedback=e.what();}
            source_done=true;PostMessageW(window,source_message,0,0);
        });
    }
    bool source_wait(std::stop_token stop){while(source_paused.load()&&!stop.stop_requested())std::this_thread::sleep_for(std::chrono::milliseconds(100));return !stop.stop_requested();}
    void collect_sources(bool scan_after=false){
        if(source_running)return;source_cache_loaded=true;
        auto registry=read_registry(L"uce-registry.json");std::vector<Json> selected;
        for(const auto& row:registry.at("sources"))if(source_selected.contains(row.at("id").get<std::string>()))selected.push_back(row);
        if(selected.empty()){source_feedback="Выберите источники";build();return;}
        if(source_worker.joinable())source_worker.join();
        std::map<std::string,std::vector<std::shared_ptr<const SourceCacheRow>>> previous;Json prior_states;{std::lock_guard lock(source_mutex);
            for(auto& r:source_rows)if(!r.source_id.empty()){auto record=std::make_shared<SourceCacheRow>(SourceCacheRow{std::move(r.uri),std::move(r.name),r.source_id,r.measured_at,r.previous_state,r.previous_https_ms,r.source_ids});if(record->source_ids.empty())record->source_ids.push_back(record->source_id);for(const auto& id:record->source_ids)previous[id].push_back(record);}
            prior_states=source_states;source_rows.clear();++source_rows_revision;source_states=Json::object();source_reports.clear();source_feedback="Скачивание выбранных списков…";}
        auto priority=[&](const Json& item){try{return prior_states.at(item.at("id").get<std::string>()).value("exclusive_working",0ULL);}catch(...){return 0ULL;}};std::stable_sort(selected.begin(),selected.end(),[&](const auto& a,const auto& b){return priority(a)>priority(b);});source_paused=false;
        source_page=0;source_country.clear();source_anonymity=-1;state().inputs[state().page][code_id].clear();source_scan_after_fetch=scan_after;source_fetch_cancelled=false;source_running=true;source_done=false;
        const int fetch_budget=source_performance==0?2:source_performance==2?6:4;
        source_worker=std::jthread([this,selected=std::move(selected),window=hwnd,dir=directory,write_cache=store&&!store->readonly(),fetch_budget,previous=std::move(previous),prior_states=std::move(prior_states)](std::stop_token stop) mutable{
            std::map<std::string,std::size_t> known;std::size_t skipped=0,bytes=0,provenance_links=0;std::atomic_size_t next{0},finished{0};
            auto fetch=[&]{
                while(source_wait(stop)){
                    auto n=next.fetch_add(1);if(n>=selected.size())break;const auto& row=selected[n];std::string report,id=row.value("id","");
                    const auto url=row.at("url").get<std::string>(),protocol=row.value("protocol",""),name=row.value("name",id);
                    Json state=Json::object();std::vector<std::shared_ptr<const SourceCacheRow>> cached;
                    {std::lock_guard lock(source_mutex);if(prior_states.is_object()&&prior_states.contains(id))state=prior_states[id];auto it=previous.find(id);if(it!=previous.end()){cached=std::move(it->second);previous.erase(it);}}
                    auto now=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                    bool same=false,known_complete=false;try{same=state.is_object()&&state.value("url",std::string{})==url&&state.value("protocol",std::string{})==protocol;known_complete=same&&state.value("complete",false)&&state.value("count",0ULL)==cached.size()&&!cached.empty();(void)state.value("etag",std::string{});(void)state.value("last_modified",std::string{});(void)state.value("retry_after",0LL);(void)state.value("failures",0);(void)state.value("exclusive_working",0ULL);}catch(...){same=false;known_complete=false;state=Json::object();}
                    std::size_t added=0,retained=0,shared=0,dupes=0,invalid=0,truncated=0;bool complete=false;SourceFetchValidators validators;
                    auto add=[&](SourceCacheRow data){auto p=GatewayProfile::parse(data.uri);auto key=p.outbound().dump();const auto cost=data.uri.size()+key.size()+name.size()+256;std::lock_guard lock(source_mutex);
                        auto found=known.find(key);if(found!=known.end()){auto& existing=source_rows[found->second];if(std::find(existing.source_ids.begin(),existing.source_ids.end(),id)!=existing.source_ids.end()){++dupes;return;}if(existing.source_ids.size()>=16||provenance_links>=source_total_entries*4){++skipped;return;}existing.source_ids.push_back(id);++provenance_links;++shared;++retained;return;}
                        if(source_rows.size()>=source_total_entries||cost>source_total_bytes-bytes||provenance_links>=source_total_entries*4){++skipped;return;}std::string rating_id;try{rating_id=profile_id(p);}catch(...){}known.emplace(std::move(key),source_rows.size());bytes+=cost;source_rows.push_back({std::move(data.uri),name,std::move(p),std::nullopt,{},std::nullopt,id,std::move(data.measured_at),std::move(data.previous_state),data.previous_https_ms,{id}});source_rows.back().rating_id=std::move(rating_id);++source_rows_revision;++added;++retained;++provenance_links;};
                    try{
                        if(same&&state.value("retry_after",0LL)>now)throw std::runtime_error("Отложен повтор запроса");
                        if(known_complete)validators={state.value("etag",std::string{}),state.value("last_modified",std::string{})};
                        auto fetched=download_source_conditional(url,protocol,validators,stop);validators=fetched.validators;
                        if(fetched.unchanged){for(const auto& prior:cached){if(!source_wait(stop))break;add(*prior);}complete=retained==cached.size();report="HTTP 304 · сохранённый список: "+std::to_string(retained);}
                        else {auto& plan=fetched.plan;dupes=plan.duplicates;invalid=plan.invalid;truncated=plan.truncated;
                            std::map<std::string_view,std::size_t,std::less<>> prior_index;if(same)for(std::size_t i=0;i<cached.size();++i)prior_index.emplace(cached[i]->uri,i);
                            for(auto& uri:plan.uris){if(!source_wait(stop))break;SourceCacheRow data{std::move(uri),name,id};auto found=prior_index.find(data.uri);if(found!=prior_index.end()){const auto& old=*cached[found->second];data.measured_at=old.measured_at;data.previous_state=old.previous_state;data.previous_https_ms=old.previous_https_ms;}add(std::move(data));}
                            complete=retained==plan.uris.size()&&!plan.truncated;report="Новые кандидаты: "+std::to_string(added);}
                        state={{"url",url},{"protocol",protocol},{"etag",complete?validators.etag:std::string{}},{"last_modified",complete?validators.last_modified:std::string{}},{"complete",complete},{"count",retained},{"retry_after",0},{"failures",0},{"exclusive_working",same?state.value("exclusive_working",0ULL):0ULL}};
                    }catch(const std::exception& e){
                        if(!same)cached.clear();
                        for(const auto& prior:cached){if(!source_wait(stop))break;add(*prior);}
                        auto failures=same?std::clamp(state.value("failures",0),0,6):0;
                        auto retry=same?state.value("retry_after",0LL):0LL;
                        if(retry<=now&&!stop.stop_requested()){++failures;retry=now+std::min<long long>(3600,30LL<<(std::min(failures,6)-1));}
                        state={{"url",url},{"protocol",protocol},{"etag",known_complete?state.value("etag",std::string{}):std::string{}},{"last_modified",known_complete?state.value("last_modified",std::string{}):std::string{}},{"complete",known_complete&&retained==cached.size()},{"count",retained},{"retry_after",retry},{"failures",failures},{"exclusive_working",same?state.value("exclusive_working",0ULL):0ULL}};
                        report=std::string(e.what())+" · сохранённых: "+std::to_string(added)+" · повтор отложен; прежние измерения не признаны свежими";
                    }
                    report+=" · Общих с другими: "+std::to_string(shared)+" · Дубли: "+std::to_string(dupes)+" · Отклонено: "+std::to_string(invalid)+" · Лимит: "+std::to_string(truncated);
                    {std::lock_guard lock(source_mutex);source_states[id]=std::move(state);source_reports[id]=std::move(report);source_feedback="Источники: "+std::to_string(finished.fetch_add(1)+1)+" / "+std::to_string(selected.size())+" · Кандидаты: "+std::to_string(source_rows.size());}
                    PostMessageW(window,source_message,0,0);
                }
            };
            std::vector<std::jthread> fetchers;
            for(int n=0;n<std::min<int>(fetch_budget,static_cast<int>(selected.size()));++n)fetchers.emplace_back(fetch);
            for(auto& thread:fetchers)thread.join();
            SourceCache cache{utc_now(),{}};
            {std::lock_guard lock(source_mutex);source_feedback=(stop.stop_requested()?"Сбор остановлен: ":"Собрано: ")+std::to_string(source_rows.size())+" · За общим лимитом: "+std::to_string(skipped);
             if(write_cache&&!stop.stop_requested()){source_fetched_at=cache.fetched_at;cache.source_states=source_states;cache.rows.reserve(source_rows.size());for(const auto& row:source_rows)cache.rows.push_back({row.uri,row.name,row.source_id,row.measured_at,row.previous_state,row.previous_https_ms,row.source_ids});}}
            if(write_cache&&!stop.stop_requested())try{Store saved(dir,false,false);save_source_cache(saved,cache);}
            catch(const std::exception& e){std::lock_guard lock(source_mutex);source_feedback+=" · Кэш не сохранён: "+std::string(e.what());}
            if(stop.stop_requested())source_fetch_cancelled=true;
            source_done=true;PostMessageW(window,source_message,0,0);
        });build();
    }
    bool source_selection_editable()const noexcept{return source_selection_writable(source_running,store!=nullptr,store&&store->readonly());}
    bool save_source_selection(std::set<std::string> desired){return publish_source_selection(source_selected,std::move(desired),source_selection_editable(),[&](const auto& value){store->set("source-selection-v1",Json(value).dump());});}
    void check_source(std::vector<std::size_t> indexes){
        if(source_running||indexes.empty())return;
        if(source_worker.joinable())source_worker.join();
        source_running=true;source_done=false;source_paused=false;{std::lock_guard lock(source_mutex);source_feedback="Нативные прокси / изолированные ядра · 0 / "+std::to_string(indexes.size());}
        const int native_budget=source_performance==0?4:source_performance==2?16:8,modern_budget=source_performance==2?4:source_performance==0?1:2;
        auto exe=bundled_xray();const auto rating_scope=scanner_current_source_scope(true);const auto rating_epoch=route_epoch.load();source_worker=std::jthread([this,indexes=std::move(indexes),exe,window=hwnd,native_budget,modern_budget,dir=directory,write_cache=store&&!store->readonly(),rating_scope,rating_epoch](std::stop_token stop){
            std::vector<std::size_t> native,modern;{std::lock_guard lock(source_mutex);for(auto i:indexes)if(i<source_rows.size())(classic_proxy_protocol(source_rows[i].profile)?native:modern).push_back(i);
                auto rank=[&](std::size_t i){const auto& row=source_rows[i];if(row.measured_at.empty())return 0;if(row.previous_state=="reachable")return 1;if(row.previous_state=="inconclusive")return 2;return 3;};
                auto order=[&](std::size_t a,std::size_t b){auto ra=rank(a),rb=rank(b);if(ra!=rb)return ra<rb;return source_rows[a].measured_at<source_rows[b].measured_at;};std::stable_sort(native.begin(),native.end(),order);std::stable_sort(modern.begin(),modern.end(),order);}
            std::atomic_size_t done{0},unknown{0};std::atomic<ULONGLONG> notified{0};
            std::optional<ScanControl> rating_before;std::vector<ScannerRatingUpdate> rating_updates;std::atomic_bool rating_same{rating_scope.valid()};
            ScanFailureGuard guard([&]{auto result=probe_scan_controls(stop);if(!rating_before)rating_before=result;return result;},40);
            guard.prepare();if(!rating_before||!scanner_control_ok(*rating_before))rating_same=false;
            {std::lock_guard lock(source_mutex);source_feedback=guard.summary()+" · Проверка кандидатов";}
            PostMessageW(window,source_message,0,0);
            std::atomic_int native_allowed{native_budget},modern_allowed{modern_budget};std::atomic_bool governor_done=false;
            std::jthread governor([&](std::stop_token token){
                auto ticks=[](FILETIME value){return (static_cast<std::uint64_t>(value.dwHighDateTime)<<32)|value.dwLowDateTime;};FILETIME idle{},kernel{},user{};bool have=GetSystemTimes(&idle,&kernel,&user)!=0;
                auto prev_idle=ticks(idle),prev_total=ticks(kernel)+ticks(user);
                while(!token.stop_requested()&&!stop.stop_requested()&&!governor_done){
                    for(int i=0;i<30&&!token.stop_requested()&&!stop.stop_requested()&&!governor_done;++i)std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    if(token.stop_requested()||stop.stop_requested()||governor_done)break;if(rating_same&&(rating_epoch!=route_epoch.load()||rating_scope.network!=scanner_observed_network()))rating_same=false;MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);bool pressure=GlobalMemoryStatusEx(&memory)&&(memory.dwMemoryLoad>=85||memory.ullAvailPhys<256ULL*1024*1024);
                    if(GetSystemTimes(&idle,&kernel,&user)){auto total=ticks(kernel)+ticks(user),idle_now=ticks(idle);if(have&&total>prev_total&&idle_now>=prev_idle){auto elapsed=total-prev_total;auto inactive=std::min(elapsed,idle_now-prev_idle);pressure=pressure||((elapsed-inactive)*100/elapsed>=90);}prev_total=total;prev_idle=idle_now;have=true;}
                    if(pressure){native_allowed=std::max(1,native_allowed.load()/2);modern_allowed=std::max(1,modern_allowed.load()/2);}else{native_allowed=std::min(native_budget,native_allowed.load()+1);modern_allowed=std::min(modern_budget,modern_allowed.load()+1);}
                }
            });
            auto work=[&](std::size_t i,bool){
                    GatewayProfile p;{std::lock_guard lock(source_mutex);if(i>=source_rows.size())return;p=source_rows[i].profile;}
                    ProfileHealth h;std::string pinned;bool remote_tcp_failure=false;
                    try{
                        std::string literal;
                        if(public_source_ipv4(p.host)||public_source_ipv6(p.host))literal=choose_public_source_address({p.host});
                        else if(public_source_hostname(p.host))literal=choose_public_source_address(resolve_source_host(p.host,stop));
                        else throw std::invalid_argument("Исключён непубличный или специальный адрес");
                        pinned=pinned_source_uri(p,literal);auto checked=GatewayProfile::parse(pinned);
                        auto preflight=source_tcp_preflight(checked,stop);
                        if(preflight.cancelled)h={ProfileHealthState::cancelled,0,0,"Отменено на TCP preflight"};
                        else if(preflight.applicable&&!preflight.connected){remote_tcp_failure=preflight.remote_failure;h=guard.filter({ProfileHealthState::unavailable,0,0,"TCP соединение не подтверждено (1,5 с); HTTPS не запускался"});}
                        else {h=guard.filter(scan_source_profile(exe,checked,stop));if(preflight.applicable&&preflight.connected)h.detail+=" · TCP connect: "+std::to_string(preflight.ms)+" мс";}
                        if(h.state==ProfileHealthState::reachable)h.detail+=" · IP закреплён: "+literal;
                        else pinned.clear();
                    }catch(const std::exception& e){h.detail=e.what();pinned.clear();if(stop.stop_requested())h.state=ProfileHealthState::cancelled;else h=guard.filter(std::move(h));}
                    std::size_t count=0;if(h.state==ProfileHealthState::inconclusive)unknown.fetch_add(1);
                    const auto control=guard.summary();
                    {std::lock_guard lock(source_mutex);count=done.fetch_add(1)+1;if(h.state!=ProfileHealthState::cancelled){auto& r=source_rows[i];if(rating_same&&!r.rating_id.empty())try{if(auto sample=scanner_rating_observation(h,true,remote_tcp_failure))rating_updates.push_back({r.rating_id,*sample,utc_now()});}catch(...){rating_same=false;}r.measured_at=utc_now();r.previous_state=h.state==ProfileHealthState::reachable?"reachable":h.state==ProfileHealthState::inconclusive?"inconclusive":h.state==ProfileHealthState::unexpected_http?"unexpected_http":"unavailable";r.previous_https_ms=h.state==ProfileHealthState::reachable?std::max<long long>(0,h.latency_ms):0;}source_rows[i].health=std::move(h);source_rows[i].pinned_uri=std::move(pinned);source_rows[i].exit.reset();source_rows[i].icmp.reset();source_feedback="Проверено "+std::to_string(count)+" / "+std::to_string(indexes.size())+" · Неопределённо: "+std::to_string(unknown.load())+" · "+control;}
                    auto now=GetTickCount64(),old=notified.load();if(count==indexes.size()||(now-old>=400&&notified.compare_exchange_strong(old,now)))PostMessageW(window,source_message,0,0);
            };
            std::string dispatch_error;SourceDispatchStats dispatch;
            try{dispatch=dispatch_source_lanes(native,modern,native_budget,modern_budget,[&]{return source_paused.load();},[&](bool modern_lane,std::size_t slot){return slot<static_cast<std::size_t>(modern_lane?modern_allowed.load():native_allowed.load());},work,stop);}catch(const std::exception& e){dispatch_error=e.what();}catch(...){dispatch_error="Неизвестная ошибка планировщика";}
            governor_done=true;governor.request_stop();governor.join();
            {std::lock_guard lock(source_mutex);source_feedback=(!dispatch_error.empty()?"Проверка прервана: "+dispatch_error+" · ":stop.stop_requested()?"Проверка остановлена · ":"Проверка завершена · ")+std::to_string(done.load())+" / "+std::to_string(indexes.size())+" · Неопределённо: "+std::to_string(unknown.load())+" · "+guard.summary()+" · Пик параллельности: "+std::to_string(dispatch.peak_native)+"/"+std::to_string(dispatch.peak_modern);
             if(!stop.stop_requested()&&dispatch_error.empty()){struct Stats{std::size_t total=0,decided=0,exclusive=0;};std::map<std::string,Stats> current;for(const auto& r:source_rows)for(const auto& id:r.source_ids){auto& stats=current[id];++stats.total;const bool decided=r.health&&(r.health->state==ProfileHealthState::reachable||r.health->state==ProfileHealthState::unavailable||r.health->state==ProfileHealthState::unexpected_http);if(decided)++stats.decided;if(r.health&&r.health->state==ProfileHealthState::reachable&&r.source_ids.size()==1)++stats.exclusive;}for(const auto& [id,stats]:current)if(stats.total&&stats.total==stats.decided&&source_states.contains(id))source_states[id]["exclusive_working"]=stats.exclusive;}}
            if(write_cache&&rating_same&&rating_before&&scanner_control_ok(*rating_before)&&done.load()==indexes.size()&&!stop.stop_requested()&&dispatch_error.empty()&&!rating_updates.empty())try{auto after=probe_scan_controls(stop);if(scanner_rating_commit_allowed(rating_scope,scanner_observed_network(),*rating_before,after,rating_epoch==route_epoch.load()&&rating_same.load(),done.load()==indexes.size()&&dispatch_error.empty(),stop.stop_requested())){Store rating_store(dir,false,false);auto receipt=save_scanner_ratings(rating_store,rating_scope,rating_updates);std::lock_guard lock(source_mutex);source_feedback+=" · История: "+std::to_string(receipt.saved)+" сохранено / "+std::to_string(receipt.failed)+" не сохранено";}}catch(...){std::lock_guard lock(source_mutex);source_feedback+=" · История рейтинга не сохранена";}
            if(write_cache)try{SourceCache cache;{std::lock_guard lock(source_mutex);cache.fetched_at=source_fetched_at.empty()?utc_now():source_fetched_at;cache.source_states=source_states;cache.rows.reserve(source_rows.size());for(const auto& r:source_rows)cache.rows.push_back({r.uri,r.name,r.source_id,r.measured_at,r.previous_state,r.previous_https_ms,r.source_ids});}Store saved(dir,false,false);save_source_cache(saved,cache);}catch(...){std::lock_guard lock(source_mutex);source_feedback+=" · Не удалось сохранить историю результатов";}
            source_done=true;PostMessageW(window,source_message,0,0);
        });build();
    }

    void check_source_ping(std::size_t index){
        if(source_running||route_busy())return;std::string host;
        {std::lock_guard lock(source_mutex);if(index>=source_rows.size())return;const auto& row=source_rows[index];if(!row.health||row.health->state!=ProfileHealthState::reachable||row.pinned_uri.empty())return;host=GatewayProfile::parse(row.pinned_uri).host;}
        if(!public_source_ipv4(host)&&!public_source_ipv6(host))throw std::runtime_error("ICMP только к подтверждённому публичному адресу источника");
        if(source_worker.joinable())source_worker.join();source_running=true;source_done=false;source_paused=false;
        {std::lock_guard lock(source_mutex);source_feedback="ICMP к выбранному адресу по текущей сети (отдельно от HTTPS)…";}
        source_worker=std::jthread([this,index,host,window=hwnd](std::stop_token stop){std::optional<Fact> measured;try{auto facts=trace_ip(host,0,stop);for(auto& fact:facts)if(fact.stage=="Ping"){measured=std::move(fact);break;}}catch(const std::exception& e){measured=Fact{"Ping","error",e.what(),0};}
            {std::lock_guard lock(source_mutex);if(index<source_rows.size()&&measured)source_rows[index].icmp=measured;source_feedback=stop.stop_requested()?"ICMP отменён":measured?measured->detail:"ICMP не подтверждён";}source_done=true;PostMessageW(window,source_message,0,0);
        });build();
    }
    void check_source_exits(std::vector<std::size_t> indexes){
        std::uint64_t revision=0;{std::lock_guard lock(source_mutex);revision=source_rows_revision;}
        if(source_running||indexes.empty()||indexes.size()>25||!confirm_exit_observation()||source_running)return;
        {std::lock_guard lock(source_mutex);if(revision!=source_rows_revision)return;}
        if(source_worker.joinable())source_worker.join();
        source_running=true;source_exit_running=true;source_done=false;source_paused=false;
        {std::lock_guard lock(source_mutex);source_feedback="IP, страна и анонимность · 0 / "+std::to_string(indexes.size());}
        source_worker=std::jthread([this,indexes=std::move(indexes),window=hwnd](std::stop_token stop){
            std::size_t count=0;auto reference=observe_current_reference_ip(stop);
            for(auto i:indexes){
                if(!source_wait(stop))break;
                std::string uri;
                {std::lock_guard lock(source_mutex);if(i>=source_rows.size())continue;const auto& r=source_rows[i];if(r.health&&r.health->state==ProfileHealthState::reachable&&classic_proxy_protocol(r.profile))uri=r.pinned_uri;}
                ProxyExitObservation exit;
                try{if(uri.empty())throw std::runtime_error("Сначала проверьте классический прокси");exit=observe_classic_identity(GatewayProfile::parse(uri),reference,stop);}
                catch(const std::exception& e){exit.detail=e.what();}
                {std::lock_guard lock(source_mutex);source_rows[i].exit=std::move(exit);source_feedback="IP, страна и анонимность · "+std::to_string(++count)+" / "+std::to_string(indexes.size());}
                PostMessageW(window,source_message,0,0);
                for(int n=0;n<5&&!stop.stop_requested();++n)std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            {std::lock_guard lock(source_mutex);source_feedback+=(stop.stop_requested()?" · Остановлено":" · Завершено");}
            source_done=true;PostMessageW(window,source_message,0,0);
        });build();
    }
    HWND native_source_list=nullptr;bool native_source_sync=false;std::string native_source_selected;std::vector<std::string> native_source_ids;std::vector<std::array<std::wstring,3>> native_source_rows;
    void native_source_details(){if(auto c=GetDlgItem(viewport,25742)){auto at=std::find(native_source_ids.begin(),native_source_ids.end(),native_source_selected);std::string text="Выберите источник";if(at!=native_source_ids.end()){const auto& row=native_source_rows[static_cast<std::size_t>(at-native_source_ids.begin())];text=utf8(row[0])+" · "+utf8(row[1])+" · "+utf8(row[2]);}SetWindowTextW(c,wide(text).c_str());update_full_tooltip(c,text);InvalidateRect(c,nullptr,FALSE);}}
    LRESULT native_source_notice(const NMHDR* header){
        if(!header||header->hwndFrom!=native_source_list)return 0;if(header->code==NM_CUSTOMDRAW)return native_report_item_draw(header);if(rebuilding||native_source_sync)return 0;
        if(header->code==LVN_ITEMCHANGED){auto* change=reinterpret_cast<const NMLISTVIEW*>(header);if(change->iItem<0||static_cast<std::size_t>(change->iItem)>=native_source_ids.size()||!(change->uChanged&LVIF_STATE))return 0;const auto id=native_source_ids[change->iItem];
            if((change->uNewState^change->uOldState)&LVIS_STATEIMAGEMASK){const bool before=source_selected.contains(id),checked=((change->uNewState&LVIS_STATEIMAGEMASK)>>12)==2;if(checked!=before){bool saved=false;if(source_selection_editable()){try{auto desired=source_selected;if(checked)desired.insert(id);else desired.erase(id);saved=save_source_selection(std::move(desired));}catch(...){ {std::lock_guard lock(source_mutex);source_feedback="Не удалось сохранить выбор источника";}PostMessageW(hwnd,WM_COMMAND,MAKEWPARAM(25741,0),0);}}if(!saved){native_source_sync=true;ListView_SetCheckState(native_source_list,change->iItem,before);native_source_sync=false;}else PostMessageW(hwnd,WM_COMMAND,MAKEWPARAM(25741,0),0);}}
            if(change->uNewState&LVIS_SELECTED){native_source_selected=id;native_source_details();}
        }return 0;
    }
    float native_source_catalog(float w,float y,std::vector<std::string> ids,std::vector<std::array<std::wstring,3>> rows){
        const auto old=native_source_list;const bool narrow=w<730;const float table_h=narrow?126.f:std::clamp(static_cast<float>(rows.size())*26.f+36.f,152.f,286.f);
        native_source_list=widget(WC_LISTVIEWW,"Каталог источников серверов",25740,0,y,w,table_h,WS_TABSTOP|WS_BORDER|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,viewport);if(old!=native_source_list)SetWindowSubclass(native_source_list,native_route_list_proc,27,reinterpret_cast<DWORD_PTR>(this));
        ListView_SetExtendedListViewStyle(native_source_list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_CHECKBOXES|LVS_EX_INFOTIP);auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};ListView_SetBkColor(native_source_list,rgb(palette.panel));ListView_SetTextBkColor(native_source_list,rgb(palette.panel));ListView_SetTextColor(native_source_list,rgb(palette.text));SendMessageW(native_source_list,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);
        const wchar_t* titles[]={L"Источник",L"Протокол",L"Состояние / результаты"};const int space=std::max(40,px(w)-GetSystemMetrics(SM_CXVSCROLL)-6);const int widths[]={static_cast<int>(space*(narrow?.68f:.40f)),static_cast<int>(space*(narrow?.32f:.16f)),narrow?0:space-static_cast<int>(space*.40f)-static_cast<int>(space*.16f)};
        for(int col=0;col<3;++col){if(old!=native_source_list){LVCOLUMNW item{};item.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_SUBITEM;item.pszText=const_cast<wchar_t*>(titles[col]);item.cx=widths[col];item.iSubItem=col;SendMessageW(native_source_list,LVM_INSERTCOLUMNW,col,reinterpret_cast<LPARAM>(&item));}else ListView_SetColumnWidth(native_source_list,col,widths[col]);}
        if(old==native_source_list&&ids==native_source_ids&&rows.size()==native_source_rows.size()){for(std::size_t n=0;n<rows.size();++n)for(int col=0;col<3;++col)if(rows[n][col]!=native_source_rows[n][col]){LVITEMW item{};item.iSubItem=col;item.pszText=rows[n][col].data();SendMessageW(native_source_list,LVM_SETITEMTEXTW,n,reinterpret_cast<LPARAM>(&item));}}
        else{ListView_DeleteAllItems(native_source_list);for(std::size_t n=0;n<rows.size();++n){LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=static_cast<int>(n);item.pszText=rows[n][0].data();SendMessageW(native_source_list,LVM_INSERTITEMW,0,reinterpret_cast<LPARAM>(&item));for(int col=1;col<3;++col){item.iSubItem=col;item.pszText=rows[n][col].data();SendMessageW(native_source_list,LVM_SETITEMTEXTW,n,reinterpret_cast<LPARAM>(&item));}}}
        native_source_ids=std::move(ids);native_source_rows=std::move(rows);for(std::size_t n=0;n<native_source_ids.size();++n){const bool checked=source_selected.contains(native_source_ids[n]);if(ListView_GetCheckState(native_source_list,static_cast<int>(n))!=checked)ListView_SetCheckState(native_source_list,static_cast<int>(n),checked);}
        if(std::find(native_source_ids.begin(),native_source_ids.end(),native_source_selected)==native_source_ids.end())native_source_selected=native_source_ids.empty()?"":native_source_ids.front();auto selected=std::find(native_source_ids.begin(),native_source_ids.end(),native_source_selected);if(selected!=native_source_ids.end()){const auto row=static_cast<int>(selected-native_source_ids.begin());if(ListView_GetNextItem(native_source_list,-1,LVNI_SELECTED)!=row){ListView_SetItemState(native_source_list,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);ListView_EnsureVisible(native_source_list,row,FALSE);}}
        y+=table_h+5;auto detail=widget(L"STATIC","",25742,0,y,w,32);skin(detail,12,false,false,false,palette.panel,palette.muted);native_source_details();return y+36;
    }
    struct CandidateDisplay{std::size_t index{};std::uint64_t revision{};std::string id,rating_id,protocol,host,name,previous,when,country,ip;unsigned short port{};long long https_ms=0,previous_ms=0;ProfileHealthState state=ProfileHealthState::unavailable;ProxyAnonymity anonymity=ProxyAnonymity::unknown;bool measured=false,classic=false,pinned=false,has_exit=false;std::string icmp;};
    struct CandidateProof{std::size_t index{};std::uint64_t revision{};std::string id,rating_id;};
    std::vector<CandidateProof> source_result_proofs;
    static std::string candidate_identity(std::uint64_t revision,std::size_t index,const std::string& rating){return std::to_string(revision)+":"+std::to_string(index)+":"+rating;}
    bool candidate_exact_locked(const CandidateProof& proof)const{return !proof.rating_id.empty()&&proof.revision==source_rows_revision&&proof.index<source_rows.size()&&source_rows[proof.index].rating_id==proof.rating_id&&candidate_identity(proof.revision,proof.index,proof.rating_id)==proof.id;}
    std::pair<std::size_t,std::size_t> source_result_visible_range()const{
        if(native_profile_page!="routing-sources"||!native_profile_list||!native_profile_model.size())return {0,0};const auto top=std::max(0,ListView_GetTopIndex(native_profile_list));const auto per=std::max(1,ListView_GetCountPerPage(native_profile_list));const auto begin=std::min(native_profile_model.size(),static_cast<std::size_t>(top));return {begin,std::min(native_profile_model.size(),begin+static_cast<std::size_t>(per))};
    }
    void source_result_range_label(){auto [begin,end]=source_result_visible_range();const auto text=std::to_string(end?begin+1:0)+"–"+std::to_string(end)+" из "+std::to_string(native_profile_model.size());if(auto label=GetDlgItem(viewport,25452)){SetWindowTextW(label,wide(text).c_str());InvalidateRect(label,nullptr,FALSE);}}
    std::optional<CandidateProof> source_result_selected(){auto chosen=native_profile_action_selection("routing-sources");if(!chosen)return {};auto n=native_profile_model.index(chosen->id);if(!n||*n>=source_result_proofs.size())return {};const auto proof=source_result_proofs[*n];if(proof.id!=chosen->id)return {};std::lock_guard lock(source_mutex);if(!candidate_exact_locked(proof))return {};return proof;}
    void source_result_check(bool all,bool exits){
        if(source_running||native_profile_page!="routing-sources"||native_profile_model.size()!=source_result_proofs.size())return;auto [from,to]=all?std::pair<std::size_t,std::size_t>{0,source_result_proofs.size()}:source_result_visible_range();std::vector<std::size_t> indexes;{
            std::lock_guard lock(source_mutex);if(to>source_result_proofs.size())return;for(std::size_t n=from;n<to;++n){const auto& proof=source_result_proofs[n];if(proof.revision!=source_rows_revision){source_feedback="Список кандидатов изменился; запросы не отправлены";PostMessageW(hwnd,source_message,0,0);return;}if(!candidate_exact_locked(proof))continue;const auto& r=source_rows[proof.index];if(!exits||(r.health&&r.health->state==ProfileHealthState::reachable&&classic_proxy_protocol(r.profile)&&!r.pinned_uri.empty()))indexes.push_back(proof.index);if(exits&&indexes.size()==25)break;}}
        if(!indexes.empty()){if(exits)check_source_exits(std::move(indexes));else check_source(std::move(indexes));}
        else{{std::lock_guard lock(source_mutex);source_feedback=exits?"Нет видимых подтверждённых классических прокси для проверки выхода":"Нет кандидатов с точной идентичностью в выбранном диапазоне";}build();}
    }
    void source_result_save(){if(source_running||!store||store->readonly())return;auto proof=source_result_selected();if(!proof)return;SubscriptionPlan plan;struct Wipe{SubscriptionPlan& plan;~Wipe(){for(auto& uri:plan.uris)if(!uri.empty())SecureZeroMemory(uri.data(),uri.size());}} wipe{plan};{
        std::lock_guard lock(source_mutex);if(!candidate_exact_locked(*proof))return;const auto& r=source_rows[proof->index];if(!r.health||r.health->state!=ProfileHealthState::reachable||r.pinned_uri.empty())return;plan.uris.push_back(r.pinned_uri);}
        auto receipt=import_profiles(*store,plan);{std::lock_guard lock(source_mutex);source_feedback=receipt.added?"Сервер сохранён":"Сервер уже есть или хранилище заполнено";}build();
    }
    float routing_sources_view(float w){
        restore_source_cache();
        const bool compact_source=w<730,one_toolbar=w>=900;
        if(!compact_source){label("Источники серверов",0,3,w*.38f,27,18,true);label("Каталог Android · кандидат не означает рабочий сервер.",w*.39f,5,w*.61f,25,13,false,false,palette.muted);}
        const float half=(w-8)/2;float top=compact_source?5.f:33.f;
        auto sources_tab=button("Каталог источников",0,top,half,29,[&]{source_catalog_first=true;state().scroll=0;build();},source_catalog_first,nullptr,25080);tab_visual(sources_tab,"Каталог источников",9,half,compact_source?12.f:14.f);
        auto results_tab=button("Кандидаты и результаты",half+8,top,half,29,[&]{source_catalog_first=false;state().scroll=0;build();},!source_catalog_first,nullptr,25081);tab_visual(results_tab,"Кандидаты и результаты",13,half,compact_source?12.f:14.f);top+=34;
        const float action_w=one_toolbar?w*.235f-5.f:half;
        if(source_running){auto stop=button("Остановить",0,top,action_w,30,[&]{source_scan_after_fetch=false;source_paused=false;source_worker.request_stop();},true,nullptr,25082);tab_visual(stop,"Остановить",-1,action_w,13.f);auto pause=button(source_paused?"Возобновить":"Пауза",action_w+6,top,action_w,30,[&]{source_paused=!source_paused.load();build();},false,nullptr,25092);tab_visual(pause,source_paused?"Возобновить":"Пауза",-1,action_w,13.f);}
        else {
            auto update=button("Обновить выбранные",0,top,action_w,30,[&]{collect_sources(false);},false,nullptr,25083);tab_visual(update,"Обновить выбранные",17,action_w,13.f);
            auto run=button("Собрать и проверить",action_w+6,top,action_w,30,[&]{collect_sources(true);},true,nullptr,25084);tab_visual(run,"Собрать и проверить",5,action_w,13.f);
        }
        const float mode_x=one_toolbar?2*(action_w+6):0.f;if(!one_toolbar)top+=35;const float third=(w-mode_x-12)/3;
        const char* modes[]={"Щадящий","Баланс","Максимум"};
        for(int i=0;i<3;++i){auto c=button(modes[i],mode_x+i*(third+6),top,third,30,[this,i]{if(source_running)return;source_performance=i;if(store&&!store->readonly())store->set("source-performance-v1",std::to_string(i));build();},source_performance==i,nullptr,25085+i);tab_visual(c,modes[i],-1,third,13.f);EnableWindow(c,!source_running);}top+=35;
        const ScannerRatingMap empty_ratings;const auto& historical=source_catalog_first?empty_ratings:scanner_history(true);const auto effective_source_rating_mode=scanner_rating_ready(source_history_cache)?source_rating_mode:0;
        std::vector<CandidateDisplay> candidates;std::map<std::string,std::string> reports;struct Counts{std::size_t checked=0,working=0,exclusive=0;};std::map<std::string,Counts> counts;
        std::string feedback;std::size_t total=0,worked=0,checked=0;
        {std::lock_guard lock(source_mutex);reports=source_reports;feedback=source_feedback;total=source_rows.size();if(!source_catalog_first)candidates.reserve(total);
         for(std::size_t i=0;i<source_rows.size();++i){const auto& r=source_rows[i];const bool good=r.health&&r.health->state==ProfileHealthState::reachable;if(good)++worked;const bool seen=r.health&&r.health->state!=ProfileHealthState::cancelled;if(seen)++checked;
             if(source_catalog_first){for(const auto& id:r.source_ids){auto& count=counts[id];if(seen)++count.checked;if(good){++count.working;if(r.source_ids.size()==1)++count.exclusive;}}}
             else if((source_filter=="Все"||(source_filter=="Рабочие"&&good)||(source_filter=="HTTP"&&r.profile.protocol=="http")||source_filter==r.profile.protocol)&&observed_country_matches(r.exit,source_country)&&anonymity_matches(r.exit,source_anonymity)){
                 CandidateDisplay row;row.index=i;row.revision=source_rows_revision;row.rating_id=r.rating_id;row.id=candidate_identity(row.revision,i,row.rating_id);row.protocol=r.profile.protocol;row.host=r.profile.host;row.port=r.profile.port;row.name=r.name;row.previous=r.previous_state;row.when=r.measured_at;row.previous_ms=r.previous_https_ms;row.classic=classic_proxy_protocol(r.profile);row.pinned=!r.pinned_uri.empty();row.measured=r.health.has_value();if(r.health){row.state=r.health->state;row.https_ms=r.health->latency_ms;}if(r.exit){row.has_exit=true;row.ip=r.exit->ip;row.country=r.exit->country;row.anonymity=r.exit->anonymity;}if(r.icmp)row.icmp=r.icmp->detail;candidates.push_back(std::move(row));}
         }}
        if(!source_catalog_first){candidates.erase(std::remove_if(candidates.begin(),candidates.end(),[&](const auto& row){return !scanner_rating_filter(scanner_rating_for(historical,row.rating_id),effective_source_rating_mode);}),candidates.end());if(effective_source_rating_mode==1||effective_source_rating_mode==2)std::stable_sort(candidates.begin(),candidates.end(),[&](const auto& a,const auto& b){return scanner_rating_precedes(scanner_rating_for(historical,a.rating_id),scanner_rating_for(historical,b.rating_id));});else if(source_filter=="Рабочие")std::stable_sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& b){return a.https_ms<b.https_ms;});}
        const auto info_text=(source_paused?std::string("Пауза · новые операции ожидают. "):std::string{})+(feedback.empty()?"Выбрано источников: "+std::to_string(source_selected.size()):feedback);const float info_w=compact_source?w:w*.49f;
        auto info=label(info_text,0,top,info_w,26,readable_font(info_text,info_w,13.f),true,false,palette.accent);SetWindowLongPtrW(info,GWLP_ID,273);fit_text(info,info_text);
        const auto totals="Кандидаты: "+std::to_string(total)+" · Проверено: "+std::to_string(checked)+" · Рабочие: "+std::to_string(worked);
        if(compact_source)top+=28;const float totals_x=compact_source?0.f:info_w+6,totals_w=w-totals_x;label(totals,totals_x,top,totals_w,26,readable_font(totals,totals_w,13.f),true,true);float y=top+30;
        if(source_catalog_first){
            const bool same_row=w>=730;const float sw=same_row?std::min(150.f,w*.19f):half;
            auto all=button("Выбрать все",0,y,sw,28,[&]{if(!source_selection_editable())return;auto reg=read_registry(L"uce-registry.json");auto desired=source_selected;for(const auto& r:reg.at("sources"))desired.insert(r.at("id").get<std::string>());if(save_source_selection(std::move(desired)))build();},false,nullptr,25088);EnableWindow(all,source_selection_editable());tab_visual(all,"Выбрать все",-1,sw,13.f);
            auto none=button("Снять все",sw+6,y,same_row?sw:w-sw-6,28,[&]{if(save_source_selection({}))build();},false,nullptr,25089);EnableWindow(none,source_selection_editable());tab_visual(none,"Снять все",-1,sw,13.f);
            try{auto registry=read_registry(L"uce-registry.json");const auto& items=registry.at("sources");constexpr std::size_t per_page=10;
                if(sources_catalog_page*per_page>=items.size())sources_catalog_page=0;
                auto begin=sources_catalog_page*per_page,until=std::min(items.size(),begin+per_page);
                if(!same_row)y+=32;const float px=same_row?2*(sw+6):0.f;
                auto previous=button("←",px,y,36,28,[&]{if(sources_catalog_page){--sources_catalog_page;build();}},false,nullptr,25090);EnableWindow(previous,sources_catalog_page>0);
                const auto page_text=std::to_string(items.empty()?0:begin+1)+"–"+std::to_string(until)+" из "+std::to_string(items.size())+" · выбрано "+std::to_string(source_selected.size());const float page_w=w-px-84;
                auto source_page_status=label(page_text,px+42,y,page_w,28,readable_font(page_text,page_w,13.f),true);SetWindowLongPtrW(source_page_status,GWLP_ID,25093);fit_text(source_page_status,page_text);
                auto next=button("→",w-36,y,36,28,[&,until,count=items.size()]{if(until<count){++sources_catalog_page;build();}},false,nullptr,25091);EnableWindow(next,until<items.size());y+=34;
                std::vector<std::string> ids;std::vector<std::array<std::wstring,3>> names;
                for(auto i=begin;i<until;++i){const auto& row=items[i];auto id=row.at("id").get<std::string>(),name=row.value("name",id),protocol=row.value("protocol","");auto summary=reports.contains(id)?reports[id]:"Не загружен";if(counts.contains(id))summary+=" · Проверено: "+std::to_string(counts[id].checked)+" · Рабочие: "+std::to_string(counts[id].working)+" · Уникальные рабочие: "+std::to_string(counts[id].exclusive);ids.push_back(id);names.push_back({wide(name),wide(protocol.empty()?"Смешанные":protocol),wide(summary)});}
                y=native_source_catalog(w,y,std::move(ids),std::move(names));
            }catch(const std::exception& e){y+=34;label(e.what(),0,y,w,68,14);y+=76;}return y+12;
        }
        if(!total){label("Нет кандидатов. Выберите источники и нажмите «Собрать и проверить».",0,y,w,38,14,false,false,palette.muted);y+=42;}
        const std::vector<std::string> filters={"Все","HTTP","https","socks5","vless","vmess","trojan","ss","hysteria2","wireguard","tuic","anytls","socks4","socks4a","Рабочие"};const float filter_w=compact_source?w*.43f:w*.31f;
        dense_button("Фильтр кандидатов",source_filter+" ▾",0,y,filter_w,31,[this,filters]{HMENU menu=CreatePopupMenu();if(!menu)return;for(std::size_t n=0;n<filters.size();++n)AppendMenuW(menu,MF_STRING,static_cast<UINT_PTR>(n+1),wide(filters[n]).c_str());POINT p{};GetCursorPos(&p);const auto cmd=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,hwnd,nullptr);DestroyMenu(menu);if(cmd>0&&static_cast<std::size_t>(cmd)<=filters.size()){source_filter=filters[cmd-1];source_page=0;build();}});
        auto sort_history=dense_button("Сортировка и фильтр рейтинга источников",scanner_rating_ready(source_history_cache)?scanner_rating_mode_text(source_rating_mode):scanner_rating_status(source_history_cache),filter_w+6,y,w-filter_w-6,31,[&]{source_rating_mode=(source_rating_mode+1)%4;source_page=0;build();},source_rating_mode!=0,25451);SetPropW(sort_history,L"Contour.ScannerRatingMode",reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(source_rating_mode+1)));fit_text(sort_history,scanner_rating_mode_text(source_rating_mode));EnableWindow(sort_history,scanner_rating_ready(source_history_cache));y+=37;
        y=country_filter_controls(w,y,code_id,source_country,true);y=anonymity_controls(w,y,source_anonymity,true);
        const float aw=dashboard::cell(w,3,6);auto visible_check=button("Проверить видимые",0,y,aw,31,[&]{source_result_check(false,false);});auto all_check=button("Проверить всё ("+std::to_string(candidates.size())+")",aw+6,y,aw,31,[&]{source_result_check(true,false);},true);auto exit_check=button("IP / страна видимых",2*(aw+6),y,aw,31,[&]{source_result_check(false,true);});EnableWindow(visible_check,!source_running&&!candidates.empty());EnableWindow(all_check,!source_running&&!candidates.empty());EnableWindow(exit_check,!source_running&&!route_busy()&&!candidates.empty());y+=36;
        static_assert(ProfileListSnapshot::capacity>=source_total_entries);std::vector<ProfileListRow> model;model.reserve(candidates.size());source_result_proofs.clear();source_result_proofs.reserve(candidates.size());
        for(const auto& row:candidates){const auto rating=scanner_rating_for(historical,row.rating_id);const bool good=row.measured&&row.state==ProfileHealthState::reachable;const auto status=good?"Доступно":row.measured?(row.state==ProfileHealthState::inconclusive?"Неопределённо":row.state==ProfileHealthState::cancelled?"Отменено":"Не подтверждено"):row.when.empty()?"Не измерено":"Прошлая проверка";model.push_back({row.id,{wide(row.host+":"+std::to_string(row.port)),wide(row.protocol),wide(row.country.empty()?"—":row.country),wide(good?std::to_string(row.https_ms)+" мс":"—"),wide(status),wide(rating.checks?std::to_string(100*rating.successes/rating.checks)+"%":"—")}});source_result_proofs.push_back({row.index,row.revision,row.id,row.rating_id});}
        const std::array<const wchar_t*,6> headings={L"Адрес",L"Протокол",L"Страна",L"HTTPS",L"Состояние",L"Рейтинг"};const std::array<float,6> shares=compact_source?std::array<float,6>{.43f,.18f,0,.15f,.24f,0}:std::array<float,6>{.28f,.15f,.10f,.15f,.20f,.12f};const float table_h=compact_source?132.f:235.f;
        native_profile_table("routing-sources","Кандидаты и результаты проверки",0,y,w,table_h,std::move(model),headings,shares);if(!source_result_proofs.empty())SetPropW(native_profile_list,L"Contour.SourceRowsRevision",reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(source_result_proofs.front().revision)));else RemovePropW(native_profile_list,L"Contour.SourceRowsRevision");y+=table_h+4;
        auto range=label("",0,y,w,23,12,true,true,palette.muted);SetWindowLongPtrW(range,GWLP_ID,25452);source_result_range_label();y+=27;
        auto proof=source_result_selected();if(proof){auto at=std::find_if(candidates.begin(),candidates.end(),[&](const auto& row){return row.id==proof->id;});if(at!=candidates.end()){const auto& row=*at;const auto title=row.protocol+" · "+row.host+":"+std::to_string(row.port);auto title_control=label(title,0,y,w,27,14,true,true);SetWindowLongPtrW(title_control,GWLP_ID,25755);fit_text(title_control,title);y+=30;
            const bool good=row.measured&&row.state==ProfileHealthState::reachable;std::string detail=row.name+" · "+(good?"Доступно · "+std::to_string(row.https_ms)+" мс HTTPS":row.measured?"Текущая проверка не подтвердила доступность":row.when.empty()?"Не проверен":"Прошлая проверка: "+row.when+" · "+(row.previous=="reachable"?"Доступен ранее":row.previous=="inconclusive"?"Неопределённо":row.previous=="unexpected_http"?"HTTP не подтверждён":"Недоступен ранее")+(row.previous=="reachable"?" · "+std::to_string(row.previous_ms)+" мс HTTPS":""));fit_text(label(detail,0,y,w,32,12,false,true,palette.muted),detail);y+=36;
            const auto rating=scanner_rating_for(historical,row.rating_id);if(rating.checks){auto ctl=label(scanner_rating_text(rating),0,y,w,25,12,false,true,palette.muted);SetWindowLongPtrW(ctl,GWLP_ID,25453);fit_text(ctl,scanner_rating_text(rating));y+=29;}
            if(good&&!source_running&&row.pinned){auto save=button("Сохранить",0,y,aw,30,[&]{source_result_save();},true);EnableWindow(save,store&&!store->readonly());if(row.classic&&!route_busy())button("IP и анонимность",aw+6,y,aw,30,[&]{if(auto p=source_result_selected())check_source_exits({p->index});});if(!route_busy())button("ICMP пинг",2*(aw+6),y,aw,30,[&]{if(auto p=source_result_selected())check_source_ping(p->index);});y+=35;}
            if(row.has_exit){const auto exit="Выход: "+row.ip+" · "+row.country+" · "+proxy_anonymity_label(row.anonymity);fit_text(label(exit,0,y,w,30,12,false,true,palette.muted),exit);y+=34;}if(!row.icmp.empty()){label("ICMP текущая сеть: "+row.icmp,0,y,w,30,12,false,true,palette.muted);y+=34;}
        }}else{label(candidates.empty()?"Нет кандидатов по выбранным фильтрам.":"Точная идентичность выбранного кандидата не подтверждена; действие недоступно.",0,y,w,30,12,false,true,palette.muted);y+=34;}
        return y+12;
    }
    // Read-only snapshot of existing UI-owned state. Sampling never polls a
    // network endpoint or starts/stops a worker; no raw addresses/credentials.
    // Called only on the window thread (build, WM_TIMER, native action dispatch).
    // The phase/running flags are published by the existing UI-thread start,
    // finish-message and refresh handlers; only source_paused is atomic here.
    // Worker-owned progress/results are never read by this snapshot.
    enum class LiveActivityKind:unsigned {route,dpi,dns_service,proxy,tor,i2p,source,scan,dns_job,dpi_job,route_check,watch,subscription,tv};
    struct LiveActivityRow {
        LiveActivityKind kind;
        std::string title,status;
        bool service=false;
        std::stop_token stop_ticket;
        bool operator==(const LiveActivityRow&)const=default;
    };
    std::vector<LiveActivityRow> rendered_live_activities;bool live_activity_rendered_valid=false;
    bool task_activity_page()const{return root==2&&roots[2].page.empty()&&roots[2].filter!="Расписание";}
    bool task_activity_visible()const{return task_activity_page()&&IsWindowVisible(hwnd)&&!IsIconic(hwnd);}
    // Only workers with an existing safe individual cancellation path are
    // exposed. DPI/DNS checks use the exact queued-result completion gate;
    // atomic registry installation remains owning-module only.
    std::jthread App::* task_operation_worker(LiveActivityKind kind)const noexcept{
        using K=LiveActivityKind;switch(kind){
        case K::source:return &App::source_worker;case K::scan:return &App::scan_worker;
        case K::dpi_job:return dpi_job!=DpiJobKind::none?&App::dpi_worker:nullptr;case K::dns_job:return dns_job!=DnsJobKind::none&&dns_job!=DnsJobKind::registry?&App::dns_worker:nullptr;
        case K::route_check:return &App::route_check_worker;case K::watch:return &App::watch_worker;
        case K::subscription:return &App::subscription_worker;case K::tv:return &App::tv_worker;
        default:return nullptr;
        }
    }
    bool task_operation_finished(LiveActivityKind kind)const noexcept{
        using K=LiveActivityKind;switch(kind){case K::source:return source_done.load();case K::scan:return scan_done.load();case K::route_check:return route_check_done.load();case K::dpi_job:return dpi_done.load();case K::dns_job:return dns_done.load();default:return false;}
    }
    std::vector<LiveActivityRow> task_activity_snapshot()const{
        using K=LiveActivityKind;std::vector<LiveActivityRow> rows;
        auto add=[&](K kind,const char* title,std::string status,bool service=false){std::stop_token ticket;
            if(auto member=task_operation_worker(kind);member&&!service){const auto& worker=this->*member;if(task_operation_finished(kind))status="Завершение операции";else if(worker.joinable())ticket=worker.get_stop_token();if((kind==K::dpi_job&&ticket!=dpi_job_ticket)||(kind==K::dns_job&&ticket!=dns_job_ticket))ticket={};}
            rows.push_back({kind,title,std::move(status),service,std::move(ticket)});};
        const auto local=[](GatewayPhase phase)->std::string{return phase==GatewayPhase::listening?"Локальный слушатель подтверждён":phase==GatewayPhase::starting?"Запуск локального модуля":"";};
        if(route_busy()||route_restore_wait.pending()||route_resume_wait.pending()){
            std::string status=route_stop_requested||route_phase==RouteHostPhase::stopping?"Остановка / проверка восстановления":
                route_recovery_required?"Восстановление сети не подтверждено":route_restore_wait.pending()||route_resume_wait.pending()?"Ожидание физической сети":
                route_phase==RouteHostPhase::ready&&!route_pending?"Туннель активен · сервисы отдельно":route_phase==RouteHostPhase::awaiting_admin?"Ожидание разрешения администратора":"Запуск / контроль маршрута";
            add(K::route,"Системная маршрутизация",std::move(status),true);
        }
        if(auto status=local(dpi_phase);!status.empty())add(K::dpi,"ByeDPI · локальный шлюз",std::move(status),true);
        if(smart_dns_phase==SmartDnsGatewayPhase::starting||smart_dns_phase==SmartDnsGatewayPhase::listening||smart_dns_phase==SmartDnsGatewayPhase::stopping)
            add(K::dns_service,"Smart DNS · локальный шлюз",smart_dns_phase==SmartDnsGatewayPhase::listening?"Локальный слушатель подтверждён":smart_dns_phase==SmartDnsGatewayPhase::stopping?"Остановка":"Запуск локального модуля",true);
        if(auto status=local(gateway_phase);!status.empty())add(K::proxy,"Локальный прокси",std::move(status),true);
        if(tor_phase==TorPhase::starting||tor_phase==TorPhase::bootstrapping||tor_phase==TorPhase::ready)
            add(K::tor,"Tor",tor_phase==TorPhase::ready?"Модуль сообщил о готовности":tor_phase==TorPhase::bootstrapping?(tor_progress>=0&&tor_progress<=100?"Подключение · "+std::to_string(tor_progress)+"%":"Подключение · процент не измерен"):"Запуск модуля",true);
        if(auto status=local(i2p_phase);!status.empty())add(K::i2p,"I2P",std::move(status),true);
        if(source_running)add(K::source,"Источники сканера",source_worker.get_stop_token().stop_requested()?"Остановка":source_paused.load()?"Пауза":source_exit_running?"Проверка выхода":"Загрузка / проверка");
        if(scan_running)add(K::scan,"Сканер сохранённых серверов",scan_worker.get_stop_token().stop_requested()?"Остановка":scan_exit_running?"Проверка выхода":"Проверка профилей");
        if(dns_running)add(K::dns_job,"Проверка Smart DNS",dns_worker.get_stop_token().stop_requested()?"Остановка":dns_registry_running?"Обновление реестра":custom_dns_running?"Проверка своего DNS":dns_access_running?"Проверка DNS / HTTPS":"Проверка DNS");
        if(dpi_scanning)add(K::dpi_job,"Проверка ByeDPI",dpi_worker.get_stop_token().stop_requested()?"Остановка":"Подбор / проверка");
        if(route_check_running)add(K::route_check,"Проверка карточек маршрутов",route_check_worker.get_stop_token().stop_requested()?"Остановка":"Проверка правил");
        if(watch_busy)add(K::watch,"Наблюдение за сайтом",watch_cancel_requested?"Остановка":"Проверка разрешённого сайта");
        if(subscription_running)add(K::subscription,"Импорт подписки",subscription_worker.get_stop_token().stop_requested()?"Остановка":"Загрузка / проверка");
        if(tv_loading)add(K::tv,tv_guide_loading?"Загрузка программы передач":"Загрузка IPTV",tv_worker.get_stop_token().stop_requested()?"Остановка":"Загрузка / проверка");
        return rows;
    }
    void refresh_task_activity(){
        if(!task_activity_visible()){KillTimer(hwnd,task_activity_timer);rendered_live_activities.clear();live_activity_rendered_valid=false;return;}
        if(!live_activity_rendered_valid||task_activity_snapshot()!=rendered_live_activities)build();
    }
    void cancel_task_activity(LiveActivityKind kind,std::stop_token expected){
        using K=LiveActivityKind;
        const auto current=task_activity_snapshot();auto row=std::find_if(current.begin(),current.end(),[&](const auto& value){return value.kind==kind&&!value.service&&value.stop_ticket==expected;});
        const auto member=task_operation_worker(kind);if(row==current.end()||!member||!expected.stop_possible()||expected.stop_requested()||task_operation_finished(kind))return;
        auto& worker=this->*member;if(!worker.joinable()||worker.get_stop_token()!=expected)return;
        if(kind==K::watch){if(watch_busy&&watch_inflight&&!watch_cancel_requested)(void)cancel_watch_exact({TaskWorkKind::watch,watch_inflight->target,watch_generation});return;}
        if(kind==K::source){source_scan_after_fetch=false;source_paused=false;}
        if(stop_matching_operation(expected,worker.get_stop_source()))build();
    }
    void open_task_activity(LiveActivityKind kind){
        using K=LiveActivityKind;const auto current=task_activity_snapshot();if(std::none_of(current.begin(),current.end(),[&](const auto& row){return row.kind==kind;})){build();return;}
        capture();if(kind==K::watch){root=2;state().page.clear();state().back.clear();state().filter="Расписание";state().scroll=0;build();return;}
        root=1;state().back.clear();state().scroll=0;scanner_context=false;
        switch(kind){
        case K::route:case K::route_check:state().page="tool:keys";break;
        case K::dpi:state().page="tool:dpi";dpi_section=0;break;
        case K::dpi_job:state().page="tool:dpi";dpi_section=1;break;
        case K::dns_service:state().page="tool:smartdns";dns_section=2;break;
        case K::dns_job:state().page=custom_dns_running?"dns-custom":"tool:smartdns";if(dns_registry_running)dns_section=1;break;
        case K::proxy:state().page="gateway";break;
        case K::tor:case K::i2p:state().page="tool:anon";break;
        case K::source:state().page="routing-sources";scanner_context=true;break;
        case K::scan:state().page="profile-scan";scanner_context=true;break;
        case K::subscription:state().page="gateway-import";break;
        case K::tv:state().page="tool:channels";break;
        case K::watch:break;
        }
        build();
    }
    float task_activity_panel(float w,float y,const std::vector<LiveActivityRow>& rows){
        section_heading("Активные службы и операции · "+std::to_string(rows.size()),0,y,w,25800);y+=29;
        label("Состояние собственных модулей и задач; доступ к сайтам здесь не измеряется.",0,y,w,26,12,false,true,palette.muted);y+=30;
        if(rows.empty()){auto empty=label("Нет активных служб и отдельных операций.",0,y,w,35,13,false,true,palette.muted);SetWindowLongPtrW(empty,GWLP_ID,25801);return y+42;}
        const float action=std::min(104.f,std::max(76.f,w*.24f));
        for(const auto& row:rows){const int id=25810+3*static_cast<int>(row.kind);const bool can_stop=!row.service&&task_operation_worker(row.kind)!=nullptr;const float actions_width=can_stop?2*action+6:action;panel(0,y,w,53);
            auto title=label(row.title,8,y+3,w-actions_width-25,22,14,true,true,palette.text);SetWindowLongPtrW(title,GWLP_ID,id);fit_text(title,row.title);
            auto status=label(std::string(row.service?"Служба · ":"Операция · ")+row.status,8,y+26,w-actions_width-25,23,12,false,true,palette.muted);SetWindowLongPtrW(status,GWLP_ID,id+1);fit_text(status,std::string(row.service?"Служба · ":"Операция · ")+row.status);
            auto action_ctl=dense_button("Открыть "+row.title,"Открыть",w-actions_width-8,y+10,action,32,[this,kind=row.kind]{open_task_activity(kind);},false,id+2);fit_text(action_ctl,"Открыть");
            if(can_stop){auto stop=dense_button("Остановить "+row.title,"Стоп",w-action-8,y+10,action,32,[this,kind=row.kind,ticket=row.stop_ticket]{cancel_task_activity(kind,ticket);},false,25900+static_cast<int>(row.kind));fit_text(stop,"Стоп");EnableWindow(stop,row.stop_ticket.stop_possible()&&!row.stop_ticket.stop_requested());}y+=59;
        }
        return y+3;
    }
    std::string task_row_identity(const Report& r)const{return r.title+" · №"+std::to_string(r.id);}
    std::string task_detail_identity(const Report& r)const{return "№"+std::to_string(r.id)+" · "+r.started;}
    std::string task_identity_tooltip(const Report& r)const{auto out=task_row_identity(r)+"\n"+task_result_title(r)+"\n"+r.started;if(r.target.starts_with("http://")||r.target.starts_with("https://")){try{out+="\n"+redact_url(r.target);}catch(...){}}return out;}
    float task_list(float w) {
        if(state().filter=="Расписание")return tasks_schedule_view(w);
        auto activities=task_activity_snapshot();rendered_live_activities=activities;live_activity_rendered_valid=true;const bool compact=w<730;auto display=history;
        if(running){auto r=snapshot();auto same=std::find_if(display.begin(),display.end(),[&](const auto& p){return p.id==r.id;});if(same==display.end())display.insert(display.begin(),r);else *same=r;}
        std::array<unsigned,3> counts{static_cast<unsigned>(activities.size()),0,0};for(const auto& r:display)if(r.parent_id==0&&r.result!="imported_history"){if(r.state==TaskState::running)++counts[0];else if(task_has_problem(r))++counts[2];else if(r.state==TaskState::completed)++counts[1];}
        float y=6;const auto tab=dashboard::cell(w,5,6);const char* filters[]={"Все","В работе","Завершены","С ошибкой","Расписание"};const int task_icons[]={9,5,21,23,9};
        for(int i=0;i<5;++i){auto f=std::string(filters[i]);auto ctl=dense_button(f,f,i*(tab+6),y,tab,32,[this,f]{state().filter=f;state().scroll=0;build();},state().filter==f,i==4?25290:0,12);if(!compact)tab_visual(ctl,f,task_icons[i],tab,14.f);fit_text(ctl,f);}y+=38;
        const float cw=dashboard::cell(w,3,8);const char* names[]={"В работе","Завершено","Ошибки"};for(int i=0;i<3;++i){const float x=i*(cw+8);panel(x,y,cw,40);auto summary=std::string(names[i])+" · "+std::to_string(counts[i]);fit_text(label(summary,x+8,y+4,cw-16,32,14,true,true,i==2&&counts[i]?palette.text:palette.accent),summary);}y+=47;
        if(state().filter=="В работе")y=task_activity_panel(w,y,activities);
        auto permitted=[&](const Report& r){if(r.parent_id>0||r.result=="imported_history")return false;if(state().filter=="В работе")return r.state==TaskState::running;if(state().filter=="Завершены")return r.state==TaskState::completed;if(state().filter=="С ошибкой")return task_has_problem(r);return true;};
        std::vector<Report> rows;std::vector<ProfileListRow> model;for(const auto& r:display)if(permitted(r)){rows.push_back(r);const auto progress=r.units_total?std::to_string(r.units_done)+"/"+std::to_string(r.units_total):r.state==TaskState::completed?std::to_string(r.facts.size())+" этапов":"—";model.push_back({std::to_string(r.id),{wide(task_row_identity(r)),wide(task_result_title(r)),wide(progress),wide(r.started),L"",L""}});}
        task_native_selected_id=std::to_string(state().selected);
        const auto table=compact?w:w*.60f-4,dx=compact?0.f:table+8,dw=compact?w:w-dx;
        SetWindowLongPtrW(label("Задачи и история запусков · "+std::to_string(rows.size()),0,y,table,25,15,true,true),GWLP_ID,5397);y+=29;
        const std::array<const wchar_t*,6> headings={L"Задача / ID",L"Состояние",compact?L"Этапы":L"Прогресс",L"Начало",L"",L""};
        const std::array<float,6> shares=compact?std::array<float,6>{.58f,.25f,.17f,0,0,0}:std::array<float,6>{.45f,.21f,.12f,.22f,0,0};
        const float list_h=compact?112.f:230.f;
        native_profile_table("tasks","Журнал задач",0,y,table,list_h,std::move(model),headings,shares);const float detail_y=compact?y+list_h+7:y;
        auto proof=native_profile_action_selection("tasks");std::optional<Report> selected;
        if(proof){auto found=std::find_if(rows.begin(),rows.end(),[&](const auto& r){return std::to_string(r.id)==proof->id;});if(found!=rows.end()){selected=*found;state().selected=found->id;}}
        const auto identity_current=[this](const ProfileListSelection& expected){const auto actual=native_profile_action_selection("tasks");return actual&&actual->id==expected.id&&actual->generation==expected.generation&&std::to_string(state().selected)==expected.id;};
        const float detail_h=compact?166.f:230.f;panel(dx,detail_y,dw,detail_h);section_heading(selected?selected->title:"Детали задачи",dx+8,detail_y+5,dw-16,5398);
        if(selected&&proof){const auto& r=*selected;const auto expected=*proof;auto identity=label(task_detail_identity(r),dx+8,detail_y+33,dw-16,26,12,false,true,palette.muted);SetWindowLongPtrW(identity,GWLP_ID,25303);full_tooltip(identity,task_identity_tooltip(r));
            const auto summary=task_result_title(r)+" · "+(r.units_total?std::to_string(r.units_done)+"/"+std::to_string(r.units_total):std::to_string(r.facts.size())+" этапов");fit_text(label(summary,dx+8,detail_y+60,dw-16,25,13,true,true,palette.accent),summary);
            if(!compact){std::string log;for(const auto& f:r.facts)log+=f.stage+" · "+f.detail+"\r\n";report_box(log.empty()?"Показаний пока нет.":log,dx+8,detail_y+91,dw-16,94);}
            const float action=(dw-24)/2;dense_button("Смотреть отчёт","Отчёт",dx+8,detail_y+detail_h-39,action,31,[this,id=r.id,expected,identity_current]{if(!identity_current(expected))throw std::runtime_error("Выбор задачи изменился");show_report(id);},true);
            if(running&&r.state==TaskState::running){auto cancel=report_cancel_action(r.id);dense_button("Остановить выбранную задачу","Остановить",dx+16+action,detail_y+detail_h-39,action,31,[expected,identity_current,cancel]{if(!identity_current(expected))throw std::runtime_error("Выбор задачи изменился");cancel();});}
            else if(task_replay(r).kind!=TaskReplayKind::unsupported){auto action_fn=replay_task_action(r);auto replay=dense_button("Повторить задачу (с новой целью при необходимости)","Повторить",dx+16+action,detail_y+detail_h-39,action,31,[expected,identity_current,action_fn]{if(!identity_current(expected))throw std::runtime_error("Выбор задачи изменился");action_fn();},false,25293);EnableWindow(replay,!running);}
        }else label(rows.empty()?"Нет задач по этому фильтру.":"Выберите точную задачу в таблице.",dx+8,detail_y+42,dw-16,50,13,false,true,palette.muted);
        y=std::max(y+list_h,detail_y+detail_h)+8;
        if(running&&(!selected||selected->state!=TaskState::running)){dense_button("Остановить текущую задачу","■ Остановить текущую",0,y,std::min(w,260.f),32,report_cancel_action());y+=39;}
        return y+10;
    }
    float report_view(float w,float available) {
        const auto r=selected_report();
        if(!r){label("Отчёт не найден.",0,8,w,48);return 80;}
        const float action=dashboard::cell(w,3,8);
        label(r->title,0,6,std::max(40.f,w-90),30,22,true);auto report_id_label=label("№"+std::to_string(r->id),std::max(40.f,w-88),6,std::max(1.f,std::min(88.f,w-40)),30,13,true,true,palette.muted);SetWindowLongPtrW(report_id_label,GWLP_ID,25306);
        panel(0,44,w,95);
        label(task_result_title(*r),15,56,w-30,30,20,true,true,task_has_problem(*r)?palette.text:palette.accent);
        label(r->target,15,91,w-30,36,13,false,true,palette.muted);
        if(r->state==TaskState::running)button("Остановить",0,151,action,36,report_cancel_action(r->id));
        else button("Экспорт HTML",0,151,action,36,[&]{export_html();});
        button(state().technical?"Краткий отчёт":"Технические детали",action+8,151,action,36,[&]{state().technical=!state().technical;build();},false,nullptr,407);
        if(r->state!=TaskState::running&&r->state!=TaskState::queued&&store&&!store->readonly())
            button("Удалить отчёт",2*(action+8),151,action,36,[&]{delete_selected_report();});
        float y=202;
        if(r->title=="Диагностика блокировок"&&r->state!=TaskState::running){panel(0,y,w,120);label("Что показала проверка",12,y+8,w-24,28,17,true,true);label(blocking_conclusion(*r),12,y+40,w-24,74,14,false,true,palette.muted);y+=132;}
        if(state().technical) {
            const float remaining=available-y-12.f;const float size=remaining>=160.f?std::min(remaining,440.f):200.f;
            report_box(report_text(*r),0,y,w,size);y+=size+12;
        }else{
            label("Этапы и результаты",0,y,w,26,16,true);y+=30;
            if(r->facts.empty()){label("Показаний пока нет.",0,y,w,35,14,false,false,palette.muted);y+=47;}
            const std::size_t limit=std::min<std::size_t>(r->facts.size(),32);
            for(std::size_t i=0;i<limit;++i){
                const auto& f=r->facts[i];
                const auto columns=dashboard::split(w,0.30f,170,260);
                panel(0,y,w,columns.two?72:102);
                const auto name=fact_title(f)+" · "+fact_status(f);
                label(name,13,y+10,columns.first-26,32,14,true,true);
                const std::string detail=f.detail+(f.elapsed_ms>0?" · "+std::to_string(f.elapsed_ms)+" мс":"");
                label(detail,columns.two?columns.second_x:13,y+(columns.two?10:43),columns.second-(columns.two?13:26),58,13,false,true,palette.muted);
                y+=columns.two?80:110;
            }
            if(r->facts.size()>limit){label("Остальные этапы доступны в технических деталях.",0,y,w,28);y+=38;}
        }
        if(store)for(auto& child:store->children(r->id)){
            const auto id=child.id;
            tile(std::to_string(child.batch_index)+" · "+child.target,task_result_title(child),0,y,w,60,[this,id]{show_report(id);});
            y+=70;
        }
        return y+6;
    }
    void export_project_metadata(std::int64_t id){
        if(!store)throw std::runtime_error("Локальная база недоступна");
        const auto bytes=store->project_export(id).dump(2);const auto preview=wide("Экспорт содержит только следующие метаданные. Имя проекта и адрес сайта сами могут быть чувствительными. Сохранённые пароли, профили, настройки, история, пути и параметры URL не включаются. Проверьте содержимое перед сохранением.\r\n\r\n"+bytes);
        if(MessageBoxW(hwnd,preview.c_str(),L"Предпросмотр экспорта проекта",MB_YESNO|MB_ICONINFORMATION)!=IDYES)return;
        auto path=file_dialog(true,L"Project metadata JSON\0*.json\0\0",L"json",L"Сохранение метаданных проекта",true);if(path.empty())return;
        const auto app_directory=bundled_xray().parent_path().parent_path().parent_path();if(!safe_project_export_destination(path,directory,app_directory))throw std::runtime_error("Выберите отдельный локальный JSON-файл вне файлов базы и модулей приложения.");
        auto temporary=path;temporary+=L".part-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
        HANDLE file=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY,nullptr);if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("Не удалось создать временный экспорт");
        DWORD written=0;const bool good=bytes.size()<=65536&&WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr)&&written==bytes.size()&&FlushFileBuffers(file);CloseHandle(file);
        if(!good||!safe_project_export_destination(path,directory,app_directory)||!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){DeleteFileW(temporary.c_str());throw std::runtime_error("Не удалось записать экспорт проекта");}
        data_export_feedback="Экспорт метаданных проекта #"+std::to_string(id)+" создан (без настроек, профилей и истории).";build();
    }
    std::optional<StoreSummary> data_summary(){if(!store)return {};try{return store->summary();}catch(...){return {};}}
    float data_summary_panel(float x,float y,float w){
        const auto summary=data_summary();panel(x,y,w,147);section_heading("Содержимое локальной базы",x+12,y+8,w-24);
        std::string projects="Проекты: —",reports="Записи отчётов: —",payload="Логический объём JSON: —";
        if(summary){projects="Проекты: "+std::to_string(summary->projects)+" · Windows "+std::to_string(summary->local_projects)+" · Android "+std::to_string(summary->imported_projects);
            reports="Записи отчётов: "+std::to_string(summary->report_rows)+" · верхний уровень "+std::to_string(summary->root_reports)+" · дочерние "+std::to_string(summary->batch_children)+" · импорт "+std::to_string(summary->imported_reports);
            payload="JSON отчётов "+std::to_string(summary->report_payload_bytes)+" Б · метаданные импорта проектов "+std::to_string(summary->project_payload_bytes)+" Б";}
        auto p=label(projects,x+12,y+39,w-24,29,13,true,true);SetWindowLongPtrW(p,GWLP_ID,25410);fit_text(p,projects);
        auto r=label(reports,x+12,y+70,w-24,29,13,true,true);SetWindowLongPtrW(r,GWLP_ID,25411);fit_text(r,reports);
        auto b=label(payload,x+12,y+101,w-24,34,12,false,true,palette.muted);SetWindowLongPtrW(b,GWLP_ID,25412);fit_text(b,payload);return y+155;
    }
    void storage_panel(float x,float y,float w) {
        const std::array<std::pair<const char*,const char*>,3> files={{{"contour.sqlite3","База данных"},{"contour.sqlite3-wal","Журнал SQLite"},{"contour.sqlite3-shm","Служебные данные"}}};
        std::array<std::optional<std::uintmax_t>,3> sizes{};std::uintmax_t total=0;bool known=true;
        for(std::size_t i=0;i<files.size();++i){std::error_code error;const auto path=directory/files[i].first;const auto exists=std::filesystem::exists(path,error);
            if(error){known=false;continue;}if(!exists){sizes[i]=0;continue;}const auto n=std::filesystem::file_size(path,error);if(error){known=false;continue;}sizes[i]=n;if(total>(std::numeric_limits<std::uintmax_t>::max)()-n)known=false;else total+=n;}
        const auto size_label=[](std::uintmax_t bytes){return std::to_string(bytes)+" Б";};
        panel(x,y,w,194);
        label("Хранилище",x+16,y+12,w-32,29,18,true,true);
        label(known?size_label(total):"Размер неизвестен",x+16,y+45,w-32,35,27,true,true,palette.accent);
        label("Физические файлы SQLite, не весь каталог",x+16,y+83,w-32,26,13,false,true,palette.muted);
        for(std::size_t i=0;i<files.size();++i)
            label(std::string(files[i].second)+" · "+(sizes[i]?size_label(*sizes[i]):"—"),x+16,y+113+21*static_cast<float>(i),w-32,22,13,false,true);
    }
    float data_view(float w) {
        if(state().filter=="Все")state().filter="Проекты";
        const bool compact=w<730;const auto summary=data_summary();float y=6;const auto tabs=dashboard::cell(w,4,6);const char* names[]={"Проекты","История","Отчёты","Хранилище"};const int icons[]={10,9,7,17};
        for(int i=0;i<4;++i){auto n=std::string(names[i]);auto ctl=dense_button(n,n,i*(tabs+6),y,tabs,31,[this,n]{state().filter=n;state().scroll=0;build();},state().filter==n);if(!compact)tab_visual(ctl,n,icons[i],tabs,15.f);fit_text(ctl,n);}y+=38;
        const auto valid=[this](const std::string& page,const ProfileListSelection& expected){auto actual=native_profile_action_selection(page);return actual&&actual->id==expected.id&&actual->generation==expected.generation;};
        if(state().filter=="Проекты"){
            const auto query=values()[target_id];auto rows=store?store->projects(50,state().project_page*50,query):std::vector<std::pair<std::int64_t,std::string>>{};const auto found=store?std::optional<std::int64_t>(store->project_count(query)):std::nullopt;
            auto field=edit(target_id,"Поиск по проектам",0,y,w*.60f,32);SendMessageW(field,EM_SETLIMITTEXT,128,0);dense_button("Поиск проекта","Найти",w*.61f,y,w*.25f,32,[&]{capture();state().project_page=0;state().scroll=0;build();},false,25010);dense_button("Сбросить поиск проекта","×",w*.88f,y,w*.12f,32,[&]{if(auto field=GetDlgItem(viewport,target_id))SetWindowTextW(field,L"");capture();values()[target_id].clear();state().project_page=0;build();},false,25011);y+=38;
            const auto aw=dashboard::cell(w,4,6);auto create=dense_button("Новый проект","+ Проект",0,y,aw,31,[&]{push("newproject");},true);EnableWindow(create,store&&!store->readonly());auto imp=dense_button("Импорт Android v14","Импорт",aw+6,y,aw,31,[&]{import_preview();});EnableWindow(imp,store&&!store->readonly());dense_button("Резервная копия","Копия базы",2*(aw+6),y,aw,31,[&]{backup();});dense_button("Каталог данных","Каталог",3*(aw+6),y,aw,31,[&]{choose_directory();});y+=38;
            const auto tw=compact?w:w*.60f-4,dx=compact?0.f:tw+8,dw=compact?w:w-dx;
            std::vector<ProfileListRow> model;for(const auto& [id,name]:rows)model.push_back({std::to_string(id),{wide(name+" · №"+std::to_string(id)),wide(store?store->project_origin(id):"—"),wide(std::to_string(id)),L"",L"",L""}});
            data_project_native_selected_id=std::to_string(state().selected_project);
            section_heading(found&&summary?"Проекты · "+std::to_string(*found)+" из "+std::to_string(summary->projects):"Проекты",0,y,tw,5399);y+=29;
            const std::array<const wchar_t*,6> headings={L"Название проекта",L"Источник",L"ID",L"",L"",L""};const auto shares=compact?std::array<float,6>{.75f,.25f,0,0,0,0}:std::array<float,6>{.63f,.25f,.12f,0,0,0};
            const float lh=compact?108.f:210.f;
            native_profile_table("data-projects","Локальные проекты",0,y,tw,lh,std::move(model),headings,shares);
            auto selected=native_profile_action_selection("data-projects");std::optional<std::int64_t> pid;
            if(selected){auto it=std::find_if(rows.begin(),rows.end(),[&](const auto& row){return std::to_string(row.first)==selected->id;});if(it!=rows.end()){pid=it->first;state().selected_project=*pid;}}
            const auto dy=compact?y+lh+6:y;const float dh=compact?117.f:210.f;panel(dx,dy,dw,dh);section_heading("Выбранный проект",dx+8,dy+4,dw-16,5400);
            if(pid&&selected&&store){const auto id=*pid;const auto proof=*selected;const auto name=store->project_name(id).value_or("Проект недоступен");auto identity=label(name+" · №"+std::to_string(id),dx+8,dy+31,dw-16,24,14,true,true,palette.accent);SetWindowLongPtrW(identity,GWLP_ID,25304);fit_text(identity,name+" · №"+std::to_string(id));const auto meta=store->project_metadata(id);const auto text="Источник: "+store->project_origin(id)+" · JSON "+(meta?std::to_string(meta->payload_bytes)+" Б":"—");fit_text(label(text,dx+8,dy+55,dw-16,25,12,false,true,palette.muted),text);
                if(!compact)label(store->project_details(id),dx+8,dy+82,dw-16,80,12,false,true,palette.muted);
                const auto action=(dw-24)/2;auto exact=[this,id,proof,valid]{if(!valid("data-projects",proof)||state().selected_project!=id||!store||!store->project_name(id))throw std::runtime_error("Выбор проекта изменился");};
                dense_button("Открыть проект","Открыть",dx+8,dy+dh-35,action,30,[this,id,exact]{exact();if(!store->readonly())store->set("selected-project",std::to_string(id));push("project");},true);
                dense_button("Экспорт метаданных проекта","Экспорт",dx+16+action,dy+dh-35,action,30,[this,id,exact]{exact();export_project_metadata(id);},false,25413);
            }else label(rows.empty()?"Нет проектов по этому запросу.":"Выберите точный проект.",dx+8,dy+33,dw-16,50,13,false,true,palette.muted);
            y=std::max(y+lh,dy+dh)+7;
            if(rows.empty()){SetWindowLongPtrW(label(query.empty()?"Создайте первый проект.":"Проекты по запросу не найдены.",0,y,w,25,13,false,true,palette.muted),GWLP_ID,25012);y+=29;}
            const bool more=found&&static_cast<std::int64_t>((state().project_page+1)*50)<*found;if(state().project_page||more){const auto half=(w-8)/2;if(state().project_page)dense_button("Предыдущие 50","Предыдущие 50",0,y,half,30,[&]{--state().project_page;state().scroll=0;build();});if(more)dense_button("Следующие 50","Следующие 50",half+8,y,half,30,[&]{++state().project_page;state().scroll=0;build();});y+=36;}
            if(!data_export_feedback.empty()){auto feedback=label(data_export_feedback,0,y,w,30,13,false,false,palette.accent);SetWindowLongPtrW(feedback,GWLP_ID,25415);y+=35;}y=data_summary_panel(0,y,w);
        }else if(state().filter=="История"||state().filter=="Отчёты"){
            const bool final=state().filter=="Отчёты";auto& index=final?state().report_page:state().history_page;const auto count=summary?std::optional<std::int64_t>(final?summary->final_reports:summary->report_rows):std::nullopt;
            section_heading(std::string(final?"Сохранённые отчёты":"История запусков")+(count?" · "+std::to_string(*count):""),0,y,w);y+=29;
            auto rows=store?store->reports(100,index*100,final?ReportList::final_top:ReportList::history):history;if(final&&!store)std::erase_if(rows,[](const auto& r){return r.parent_id>0||r.state==TaskState::running||r.state==TaskState::queued;});
            std::vector<ProfileListRow> model;for(const auto& r:rows)model.push_back({std::to_string(r.id),{wide((r.parent_id?"↳ ":"")+task_row_identity(r)),wide(task_result_title(r)),wide(r.started),L"",L"",L""}});
            data_report_native_selected_id=std::to_string(state().selected);const std::array<const wchar_t*,6> headings={L"Отчёт / ID",L"Состояние",L"Начало",L"",L"",L""};const auto shares=compact?std::array<float,6>{.65f,.35f,0,0,0,0}:std::array<float,6>{.50f,.25f,.25f,0,0,0};
            const float lh=compact?135.f:230.f;native_profile_table("data-reports","Сохранённые отчёты и история",0,y,w,lh,std::move(model),headings,shares);y+=lh+7;
            auto selected=native_profile_action_selection("data-reports");if(selected){auto row=std::find_if(rows.begin(),rows.end(),[&](const auto& r){return std::to_string(r.id)==selected->id;});if(row!=rows.end()){const auto id=row->id;const auto proof=*selected;state().selected=id;auto identity=label(task_detail_identity(*row),0,y,w,24,13,false,true,palette.muted);SetWindowLongPtrW(identity,GWLP_ID,25305);y+=28;button("Смотреть отчёт",0,y,w,32,[this,id,proof,valid]{if(!valid("data-reports",proof)||state().selected!=id)throw std::runtime_error("Выбор отчёта изменился");show_report(id);},true);y+=38;}}
            if(rows.empty()){label(final?"Завершённых отчётов пока нет.":"Запусков пока нет.",0,y,w,30);y+=35;}
            const auto half=(w-8)/2;if(index)button("Предыдущие 100",0,y,half,32,[this,final]{--(final?state().report_page:state().history_page);state().scroll=0;build();});if(count?static_cast<std::int64_t>((index+1)*100)<*count:rows.size()==100)button("Следующие 100",half+8,y,half,32,[this,final]{++(final?state().report_page:state().history_page);state().scroll=0;build();});y+=38;
        }else{storage_panel(0,y,std::min(w,520.0f));y+=207;y=data_summary_panel(0,y,w);label("Каталог данных: "+utf8(directory.wstring()),0,y,w,50,14,false,false,palette.muted);y+=56;}
        label("Локальные действия",0,y,w,26,15,true);y+=31;const auto n=compact?2:4;const auto cw=dashboard::cell(w,n,6);
        const std::array<std::pair<const char*,std::function<void()>>,4> actions={{{"Локальный плеер",[&]{push("media");}},{"Импорт Android v14",[&]{import_preview();}},{"Каталог данных",[&]{choose_directory();}},{"Резервная копия",[&]{backup();}}}};
        for(int i=0;i<4;++i){if(state().filter=="Проекты"&&i>0)continue;button(actions[i].first,(i%n)*(cw+6),y+(i/n)*39,cw,32,actions[i].second,false,nullptr,i==0?209:0);}
        y+=state().filter=="Проекты"?39:compact?78:39;const float half=(w-8)/2;dense_button("Серверы данных","Серверы",0,y,half,31,[&]{switch_routing_workspace("route-servers");});dense_button("Маршруты данных","Маршруты",half+8,y,half,31,[&]{open_section("keys");});y+=38;
        label(storage_error.empty()?"Проекты и история хранятся локально.":"Режим просмотра / сохранение недоступно: "+storage_error,0,y,w,40,13,false,false,palette.muted);return y+46;
    }
    void persist_visual_settings(){
        if(store&&!store->readonly()){store->set("theme",theme);store->set("zoom",std::to_string(zoom));}
        colors();build();
    }
    void resize_window(bool compact){
        MONITORINFO mi{sizeof(mi)};if(!GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi))return;auto wa=mi.rcWork;
        const int dpi=static_cast<int>(window_dpi_compatible(hwnd));
        const int width=compact?static_cast<int>(std::min<LONG>(MulDiv(660,dpi,96),wa.right-wa.left)):static_cast<int>((wa.right-wa.left)*0.88);
        const int height=compact?static_cast<int>(std::min<LONG>(MulDiv(520,dpi,96),wa.bottom-wa.top)):static_cast<int>((wa.bottom-wa.top)*0.86);
        if(!compact){ShowWindow(hwnd,SW_MAXIMIZE);return;}
        if(IsZoomed(hwnd))ShowWindow(hwnd,SW_RESTORE);
        SetWindowPos(hwnd,nullptr,wa.left+(wa.right-wa.left-width)/2,wa.top+(wa.bottom-wa.top-height)/2,width,height,SWP_NOZORDER);
    }
    int settings_section=0;std::jthread component_worker;std::mutex component_mutex;std::vector<std::pair<std::string,ComponentAuditReceipt>> component_receipts;bool component_busy=false;std::atomic_bool component_done{false};
    struct ComponentDisplay {std::string id,name,version,expected,capability;std::filesystem::path file;};
    std::vector<ComponentDisplay> component_displays(){
        const auto modules=bundled_xray().parent_path().parent_path();
        std::vector<ComponentDisplay> out;
        for(const auto& pin:built_component_pins){ComponentDisplay row;row.id=pin.id;row.version=pin.version;row.expected=pin.sha256;
            if(row.id=="xray"){row.name="Xray";row.file=bundled_xray();row.capability="Ядро прокси и маршрутизации";}
            else if(row.id=="sing-box"){row.name="sing-box";row.file=modules/L"sing-box"/L"sing-box.exe";row.capability="Альтернативное ядро прокси";}
            else if(row.id=="byedpi"){row.name="ByeDPI";row.file=bundled_dpi();row.capability=dpi_phase==GatewayPhase::listening?"Локальный SOCKS5 активен":"Локальный SOCKS5 по команде";}
            else if(row.id=="wintun"){row.name="Wintun";row.file=modules/L"xray"/L"wintun.dll";row.capability=route_phase==RouteHostPhase::ready?"Системный маршрут активен":"Системный туннель по подтверждению";}
            else if(row.id=="tor"){row.name="Tor";row.file=bundled_tor();row.capability=tor_phase==TorPhase::ready?"Локальное подключение готово":"Приватная сеть по команде";}
            else if(row.id=="i2pd"){row.name="I2P";row.file=bundled_i2p();row.capability=i2p_phase==GatewayPhase::listening?"Локальный слушатель активен":"Приватная сеть по команде";}
            out.push_back(std::move(row));
        }return out;
    }
    void start_component_audit(){
        if(component_busy)return;if(component_worker.joinable())component_worker.join();
        auto components=component_displays();{std::lock_guard lock(component_mutex);component_receipts.clear();}component_done=false;component_busy=true;
        try{component_worker=std::jthread([this,components=std::move(components),window=hwnd](std::stop_token stop){
            std::vector<std::pair<std::string,ComponentAuditReceipt>> observed;for(const auto& row:components){if(stop.stop_requested())break;observed.emplace_back(row.id,audit_component_file(row.file,row.expected,stop));}
            {std::lock_guard lock(component_mutex);component_receipts=std::move(observed);}component_done=true;PostMessageW(window,component_audit_message,0,0);
        });}catch(...){component_busy=false;throw;}
        build();
    }
    void finish_component_audit(){if(!component_busy||!component_done)return;if(component_worker.joinable())component_worker.join();component_busy=false;if(root==1&&state().page=="settings"&&IsWindowVisible(hwnd))build();}
    void expire_component_receipts(){
        if(root!=1||state().page!="settings"||settings_section!=0||!IsWindowVisible(hwnd)){KillTimer(hwnd,component_timer);return;}if(component_busy)return;
        const auto components=component_displays();bool changed=false;
        {std::lock_guard lock(component_mutex);for(auto& [id,receipt]:component_receipts){if(receipt.state==ComponentAuditState::changed)continue;auto row=std::find_if(components.begin(),components.end(),[&](const auto& x){return x.id==id;});if(row==components.end())continue;const auto current=component_file_identity(row->file);if(current!=receipt.identity){receipt.state=ComponentAuditState::changed;receipt.identity=current;receipt.observed_sha.clear();changed=true;}}}
        if(changed)build();
    }
    float components_panel(float x,float y,float w,bool full){
        const float rh=full?67.f:64.f;const float ph=64+7*rh+43;panel(x,y,w,ph);section_heading("Компоненты",x+12,y+8,w-24);
        std::vector<std::pair<std::string,ComponentAuditReceipt>> receipts;{std::lock_guard lock(component_mutex);receipts=component_receipts;}
        const auto components=component_displays();int n=0;
        for(const auto& row:components){const auto row_y=y+42+n*rh,yy=row_center(row_y,rh-3,60);const auto identity=component_file_identity(row.file);std::string status=identity?"Файл найден · не проверен":"Файл не подтверждён";unsigned tint=palette.muted;
            if(auto found=std::find_if(receipts.begin(),receipts.end(),[&](const auto& item){return item.first==row.id;});found!=receipts.end()){
                const auto& receipt=found->second;
                if(receipt.identity!=identity)status="Файл изменился · перепроверьте";
                else{status=component_audit_label(receipt.state);if(receipt.state==ComponentAuditState::matched)tint=palette.accent;}
                if(!receipt.observed_at.empty())status+=" · "+receipt.observed_at;
            }
            const auto head=row.name+" · комплект "+(row.version.empty()?"—":row.version);auto title=label(head,x+10,yy,w-20,22,readable_font(head,w-20,14.f),true,true);fit_text(title,head);
            label(row.capability,x+10,yy+22,w-20,18,readable_font(row.capability,w-20,11.f),false,true,palette.muted);auto ctl=label(status,x+10,yy+40,w-20,20,readable_font(status,w-20,12.f),true,true,tint);SetWindowLongPtrW(ctl,GWLP_ID,25421+n);
            auto detail=row.capability+" · "+status;auto found=std::find_if(receipts.begin(),receipts.end(),[&](const auto& item){return item.first==row.id;});if(found!=receipts.end()&&!found->second.observed_sha.empty())detail+=(found->second.identity==identity?" · SHA ":" · предыдущий SHA ")+found->second.observed_sha;
            if(DWORD_PTR style=0;GetWindowSubclass(ctl,skin_proc,1,&style))reinterpret_cast<Skin*>(style)->ellipsize=true;full_tooltip(ctl,detail);line(x+10,row_y+rh-3,w-20,1,palette.border);++n;
        }
        const float yy=y+42+n*rh;const auto runtime=browser_runtime_version();label("WebView2 · системный компонент",x+10,yy,w-20,22,14,true,true);const auto runtime_text=runtime?"Runtime "+*runtime:"Runtime не обнаружен или загрузчик не включён";auto runtime_ctl=label(runtime_text,x+10,yy+23,w-20,23,12,true,true,runtime?palette.accent:palette.muted);SetWindowLongPtrW(runtime_ctl,GWLP_ID,25427);fit_text(runtime_ctl,runtime_text);
        auto audit=dense_button(component_busy?"Проверка файлов…":"Проверить локальные файлы компонентов",component_busy?"Проверка файлов…":"Проверить SHA-256",x+10,y+ph-38,w-20,31,[&]{start_component_audit();},true,25420);EnableWindow(audit,!component_busy);if(!receipts.empty())SetTimer(hwnd,component_timer,3000,nullptr);return y+ph+9;
    }
    void settings(){capture();settings_section=0;root=1;state().page="settings";state().back.clear();state().scroll=0;build();}
    float settings_view(float w){
        const bool full=reference_body(w);const auto layout=dashboard::split(w,0.50f,330,330);const auto lw=layout.first;
        const float rx=layout.two?layout.second_x:0,rw=layout.two?layout.second:w;
        bool startup=false,startup_known=true;try{startup=registered_startup()==current_startup_command();}catch(...){startup_known=false;}
        const float y=48;
        const float tabs=dashboard::cell(w,5,6);
        const char* settings_tabs[]={"Общие","Интерфейс","Сеть","Безопасность","О программе"};
        const int settings_icons[]={11,7,3,4,9};for(int i=0;i<5;++i){auto ctl=dense_button(settings_tabs[i],settings_tabs[i],i*(tabs+6),6,tabs,31,[this,i]{settings_section=i;state().scroll=0;build();},settings_section==i,0,w>=730?13:11);tab_visual(ctl,settings_tabs[i],settings_icons[i],tabs,w>=1100?15.f:w>=730?13.f:11.f);}
        if(settings_section==2){panel(0,y,w,170);section_heading("Подключение",12,y+8,w-24);label("Остальной трафик: "+std::string(route_fallback=="direct"?"Напрямую":route_fallback=="block"?"Блокировать":"Через сервер")+" · "+route_dns_label(),12,y+40,w-24,40,14,true,true);dense_button("Настроить маршруты","Настроить маршруты",12,y+84,w-24,34,[&]{push("route-settings");},true);dense_button("Smart DNS","Smart DNS",12,y+126,w-24,33,[&]{open_section("smartdns");});return y+180;}
        if(settings_section==3){panel(0,y,w,202);section_heading("Локальная защита данных",12,y+9,w-24);label("Профили серверов и защищённые настройки хранятся локально. Туннель запускается только после системного подтверждения; при потере контрольной связи выполняется откат.",12,y+44,w-24,78,14,false,true,palette.muted);dense_button("Резервная копия","Резервная копия",12,y+132,w-24,36,[&]{backup();});return y+212;}
        if(settings_section==4){panel(0,y,w,190);section_heading("Contour Scope Pro · Windows",12,y+9,w-24);label("0.1.5-dev · портативная x64 сборка",12,y+44,w-24,28,15,true,true);label("Локальное приложение Win32. Встроенные компоненты поставляются в архиве; WebView2 используется при наличии в системе.",12,y+84,w-24,70,14,false,true,palette.muted);return y+200;}
        if(settings_section!=1){panel(0,y,lw,full?230.f:208.f);section_heading("Запуск и трей",12,y+9,lw-24,5401);
        auto autostart=button(startup_known?(startup?"Автозапуск Windows: вкл.":"Автозапуск Windows: выкл."):"Автозапуск: не удалось прочитать",12,y+43,lw-24,34,[&]{toggle_windows_startup();build();},startup,nullptr,5361);EnableWindow(autostart,startup_known&&store&&!store->readonly());switch_visual(autostart,startup_known?"Запускать при входе в систему":"Автозапуск недоступен",startup);
        auto close_pref=button(close_to_tray?"Закрытие в трей: да":"Закрытие в трей: нет",12,y+(full?94.f:84.f),lw-24,36,[&]{if(!store||store->readonly())return;close_to_tray=!close_to_tray;store->set("close-to-tray-v1",close_to_tray?"1":"0");build();},close_to_tray,nullptr,5418);EnableWindow(close_pref,store&&!store->readonly());switch_visual(close_pref,"Сворачивать в трей при закрытии окна",close_to_tray);
        auto restore=button(intent.restore?"Восстанавливать маршруты: да":"Восстанавливать маршруты: нет",12,y+(full?145.f:126.f),lw-24,34,[&]{intent.restore=!intent.restore;save_runtime_intent();build();},intent.restore,nullptr,5362);EnableWindow(restore,store&&!store->readonly());switch_visual(restore,"Запоминать активную маршрутизацию",intent.restore);
        if(full){line(12,y+86,lw-24,1,palette.border);line(12,y+137,lw-24,1,palette.border);line(12,y+181,lw-24,1,palette.border);}label(close_to_tray?"Закрытие окна оставляет приложение в трее.":"Закрытие завершает приложение и останавливает маршрутизацию.",12,y+(full?186.f:170.f),lw-24,37,12,false,true,palette.muted);}
        float ly=settings_section==1?y:y+(full?241.f:219.f);
        panel(0,ly,lw,full?275.f:209.f);section_heading("Внешний вид",12,ly+9,lw-24);
        const float third=(lw-36)/3;
        const char* themes[]={"Тёмная","Светлая","Системная"};const char* values[]={"dark","light","system"};
        for(int i=0;i<3;++i){auto value=std::string(values[i]);button(themes[i],12+i*(third+6),ly+43,third,30,[this,value]{theme=value;persist_visual_settings();},theme==value);}
        label("Масштаб интерфейса",12,ly+80,lw-24,23,13,true,true);
        const float quarter=(lw-42)/4;const double scales[]={0.80,0.90,1.00,1.15};
        for(int i=0;i<4;++i){const auto value=scales[i];button(std::to_string(static_cast<int>(value*100+0.5))+"%",12+i*(quarter+6),ly+106,quarter,30,[this,value]{zoom=value;persist_visual_settings();},std::abs(zoom-value)<0.001,nullptr,5363+i);}
        const float half=(lw-30)/2;
        button("Компактное окно",12,ly+147,half,30,[&]{resize_window(true);},false,nullptr,5367);
        button("Развернуть окно",18+half,ly+147,half,30,[&]{resize_window(false);},true,nullptr,5368);
        label("Оформление применяется сразу, сетевые маршруты не изменяются.",12,ly+180,lw-24,25,12,false,true,palette.muted);
        ly+=full?286.f:220.f;
        if(settings_section==1){dense_button("Сохранить","✓ Сохранить",0,ly,lw,34,[&]{persist_visual_settings();},true);return ly+44;}
        float ry=layout.two?y:ly;
        panel(rx,ry,rw,full?256.f:177.f);section_heading("Подключение",rx+12,ry+9,rw-24,5402);
        const auto fallback_title=std::string(route_fallback=="direct"?"Напрямую":route_fallback=="block"?"Блокировать":"Через сервер");
        if(full){const bool editable=store&&!store->readonly()&&!route_busy();const float fieldx=rx+rw*.43f,fieldw=rw*.57f-12;
            label("Остальной трафик",rx+12,row_center(ry+44,37,31),rw*.43f-20,31,14,true,true);auto fallback=dense_button("Настроить остаточный маршрут",fallback_title+" ▾",fieldx,ry+44,fieldw,37,[&]{if(route_busy()||!store||store->readonly())return;HMENU m=CreatePopupMenu();if(!m)return;const char* titles[]={"Напрямую","Блокировать","Через сервер"};const char* modes[]={"direct","block","server"};for(int i=0;i<3;++i)AppendMenuW(m,MF_STRING|(route_fallback==modes[i]?MF_CHECKED:0),i+1,wide(titles[i]).c_str());POINT p{};GetCursorPos(&p);auto cmd=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,hwnd,nullptr);DestroyMenu(m);if(cmd>0&&cmd<=3&&!route_busy()){route_fallback=modes[cmd-1];if(route_fallback!="direct"&&route_dns=="system")route_dns="auto";save_route_options();build();}},false,25020);icon_visual(fallback,15);EnableWindow(fallback,editable);
            label("Общий DNS",rx+12,row_center(ry+86,37,31),rw*.43f-20,31,14,true,true);auto dns=dense_button("Настроить общий DNS",route_dns_label()+" ▾",fieldx,ry+86,fieldw,37,[&]{if(route_busy()||!store||store->readonly())return;HMENU m=CreatePopupMenu();if(!m)return;const char* titles[]={"Авто","Системный DNS","Google DoH","Cloudflare DoH"};const char* modes[]={"auto","system","google","cloudflare"};for(int i=0;i<4;++i)AppendMenuW(m,MF_STRING|(route_dns==modes[i]?MF_CHECKED:0)|(i==1&&route_fallback!="direct"?MF_GRAYED:0),i+1,wide(titles[i]).c_str());POINT p{};GetCursorPos(&p);auto cmd=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY,p.x,p.y,0,hwnd,nullptr);DestroyMenu(m);if(cmd>0&&cmd<=4&&!route_busy()&&(cmd!=2||route_fallback=="direct")){route_dns=modes[cmd-1];save_route_options();build();}},false,25021);icon_visual(dns,3);fit_text(dns,route_dns_label());EnableWindow(dns,editable);
            auto routes=button("Настроить маршруты",rx+12,ry+130,rw-24,34,[&]{push("route-settings");},true);EnableWindow(routes,editable);auto smart=dense_button("Настроить Smart DNS","Настроить Smart DNS",rx+12,ry+172,rw-24,36,[&]{open_section("smartdns");},true);icon_visual(smart,3);label("Контроль и откат: "+route_status_text(),rx+12,ry+218,rw-24,32,12,false,true,palette.muted);
        }else{label("Остальной трафик: "+fallback_title,rx+12,ry+43,rw-24,27,14,true,true);label("Общий DNS: "+route_dns_label(),rx+12,ry+74,rw-24,27,14,false,true,palette.muted);auto routes=button("Настроить маршруты",rx+12,ry+106,rw-24,32,[&]{push("route-settings");},true);EnableWindow(routes,!route_busy());label("Для выбранных зон Smart DNS действует свой провайдер.",rx+12,ry+145,rw-24,30,12,false,true,palette.muted);}
        ry+=full?267.f:188.f;
        ry=components_panel(rx,ry,rw,full);
        const float end=std::max(ly,ry)+8;dense_button("Сохранить","✓ Сохранить",0,end,(w-8)/2,34,[&]{persist_visual_settings();},true);dense_button("Сбросить оформление","Сбросить оформление",(w+8)/2,end,(w-8)/2,34,[&]{theme="dark";zoom=.90;persist_visual_settings();});return end+44;
    }
    std::uint64_t ui_cpu_previous=0,ui_time_previous=0;std::string ui_cpu_display="—";
    std::string process_resource_text(){
        FILETIME created{},exited{},kernel{},user{};
        const auto now=GetTickCount64();
        if(GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user)){
            auto ticks=[](FILETIME ft){return (static_cast<std::uint64_t>(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;};
            const auto cpu=ticks(kernel)+ticks(user);
            if(ui_time_previous&&now>ui_time_previous+99&&cpu>=ui_cpu_previous){
                SYSTEM_INFO si{};GetSystemInfo(&si);
                const double pct=static_cast<double>(cpu-ui_cpu_previous)/(static_cast<double>(now-ui_time_previous)*100.0*std::max<DWORD>(1,si.dwNumberOfProcessors));
                ui_cpu_display=std::to_string(static_cast<unsigned>(std::clamp(pct,0.0,100.0)+0.5))+"%";
                ui_cpu_previous=cpu;ui_time_previous=now;
            }else if(!ui_time_previous){ui_cpu_previous=cpu;ui_time_previous=now;}
        }
        std::string ram="—";
        using QueryMemory=BOOL (WINAPI*)(HANDLE,PPROCESS_MEMORY_COUNTERS,DWORD);
        if(auto module=GetModuleHandleW(L"kernel32.dll"))if(auto fn=reinterpret_cast<QueryMemory>(GetProcAddress(module,"K32GetProcessMemoryInfo"))){
            PROCESS_MEMORY_COUNTERS counters{};counters.cb=sizeof(counters);
            if(fn(GetCurrentProcess(),&counters,sizeof(counters)))ram=std::to_string(counters.WorkingSetSize/(1024*1024))+" МБ";
        }
        return "CPU: "+ui_cpu_display+" · RAM: "+ram;
    }
    void build() {
        if(!hwnd||!viewport||rebuilding)return;
        if(rendered_root==1&&rendered_page=="onvif"&&(root!=1||state().page!="onvif")){
            if(root==1&&state().page=="camera-video")++camera_view_epoch;else camera_privacy_leave();
        }
        if(rendered_root==1&&rendered_page=="camera-video"&&(root!=1||state().page!="camera-video"))camera_video_leave();
        else if(camera_player&&!camera_video_page_visible())camera_player->request_stop();
        router_profile_view_guard();if(task_activity_visible())SetTimer(hwnd,task_activity_timer,750,nullptr);else{KillTimer(hwnd,task_activity_timer);rendered_live_activities.clear();live_activity_rendered_valid=false;}if(router_prepare_busy&&(root!=1||state().page!="tool:routers")&&router_prepare_worker.joinable())router_prepare_worker.request_stop();if(!network_scope_visible()){KillTimer(hwnd,network_scope_timer);network_scope_ui={};if(network_scope_worker.joinable())network_scope_worker.request_stop();}else{SetTimer(hwnd,network_scope_timer,1000,nullptr);request_network_scope();}if(root!=1||state().page!="route-app-sockets"){app_socket_monitor.select({});KillTimer(hwnd,app_socket_timer);}creating_caption=false;const bool navigation_changed=rendered_root!=root||rendered_page!=state().page;
        capture();dns_comparison_measurements.clear();if(rendered_page=="qr-scan"&&(rendered_root!=root||state().page!="qr-scan"))qr_leave();if(rendered_page=="media-mask"&&(rendered_root!=root||state().page!="media-mask"))mask_leave();rebuilding=true;survey_visible=false;if(survey_surface)ShowWindow(survey_surface,SW_HIDE);media_visible=false;browser_visible=false;vnc_visible=false;camera_video_visible=false;rdp_visible=false;if(rdp_surface)ShowWindow(rdp_surface,SW_HIDE);if(camera_surface)ShowWindow(camera_surface,SW_HIDE);if(vnc_surface)ShowWindow(vnc_surface,SW_HIDE);seek_drag=false;if(media_surface)ShowWindow(media_surface,SW_HIDE);if(browser_surface)ShowWindow(browser_surface,SW_HIDE);int focused_id=GetFocus()?GetDlgCtrlID(GetFocus()):0;input=nullptr;
        if(full_text_tooltips){DestroyWindow(full_text_tooltips);full_text_tooltips=nullptr;}tooltip_texts.clear();if(!native_profile_context_current()){persistent_shell.erase(25750);native_profile_list=nullptr;native_profile_page.clear();native_profile_pending.reset();native_profile_model.replace({});}if(root!=1||state().page!="routing-sources"||!source_catalog_first){persistent_shell.erase(25740);native_source_list=nullptr;native_source_ids.clear();native_source_rows.clear();} /* Catalog HWND cleanup does not mutate candidate identities or their locked structural revision. */ if(root!=1||state().page!="tool:dpi"||(dpi_section!=0&&dpi_section!=1)){persistent_shell.erase(25730);native_dpi_list=nullptr;native_dpi_draft.reset();native_dpi_ids.clear();native_dpi_rows.clear();}if(root!=1||state().page!="tool:smartdns"||dns_section!=1){persistent_shell.erase(25720);if(native_dns_list)ListView_SetImageList(native_dns_list,nullptr,LVSIL_SMALL);if(native_dns_images)ImageList_Destroy(native_dns_images);native_dns_images=nullptr;native_dns_icon_px=0;native_dns_list=nullptr;native_dns_ids.clear();native_dns_rows.clear();native_dns_row_transport.clear();native_dns_pending_id.clear();native_dns_pending_transport.clear();}if(root!=1||state().page!="tool:keys"){for(int id=25694;id<=25710;++id)persistent_shell.erase(id);persistent_shell.erase(5382);native_route_pending_edit.clear();native_route_list=nullptr;native_route_ids.clear();native_route_rows.clear();}for(auto c:widgets){const auto id=GetDlgCtrlID(c);auto keep=persistent_shell.find(id);if(keep==persistent_shell.end()||keep->second!=c)DestroyWindow(c);}widgets.clear();backdrops.clear();actions.clear();persistent_shell_geometry.clear();next_id=500;
        if(native_route_list)SendMessageW(native_route_list,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),FALSE);if(native_dns_list)SendMessageW(native_dns_list,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),FALSE);if(native_dpi_list)SendMessageW(native_dpi_list,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),FALSE);if(native_source_list)SendMessageW(native_source_list,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),FALSE);if(native_profile_list)SendMessageW(native_profile_list,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),FALSE);
        if(input_font)DeleteObject(input_font);
        RECT rc;GetClientRect(hwnd,&rc);const float caption=caption_logical();float w=rc.right/factor(),h=std::max(1.f,rc.bottom/factor()-caption);
        input_font=CreateFontW(-px(w>=1400&&h>=850?18.f:15.f),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        const float side=w>=900?188.f:155.f;
        const bool expanded=w>=900;const bool route_wide=w>=900;
        const bool routing_workspace=root==1&&routing_workspace_page(state().page);
        const bool route_home=root==1&&state().page=="tool:keys";
        const bool scanner_workspace=root==1&&scanner_workspace_page(state().page);
        const bool registry_home=route_home||scanner_workspace;
        const bool root_page=registry_home||state().page=="tool:smartdns"||state().page=="tool:dpi"||state().page=="tool:blocking"||state().page=="tool:devices"||state().page=="tool:anon"||state().page=="settings";
        const bool dns_workspace=root==1&&state().page=="tool:smartdns";
        const bool dpi_workspace=root==1&&state().page=="tool:dpi";
        const bool reference=w>=1400&&h>=720,tall_reference=h>=850;
        const float header=reference?(tall_reference?(route_home?88.f:(dns_workspace||dpi_workspace||scanner_workspace)?125.f:112.f):(route_home?88.f:(dns_workspace||dpi_workspace||scanner_workspace)?103.f:96.f)):expanded?67.f:46.f;const float footer_h=reference?(tall_reference?44.f:36.f):30.f;
        const float workspace_height=routing_workspace&&!route_home?((route_wide||scanner_workspace)?(reference?(tall_reference?50.f:45.f):36.f):70.f):dns_workspace?(reference?(tall_reference?50.f:45.f):expanded?36.f:68.f):dpi_workspace?(reference?(tall_reference?50.f:45.f):expanded?36.f:64.f):0.f;
        const float shell_height=header+footer_h+workspace_height;
        const float contentw=std::max(1.0f,w-side-30);
        MoveWindow(viewport,px(side+14),px(caption+header+workspace_height),px(contentw),std::max(1,px(h-shell_height)),TRUE);
        auto make_label=[&](const std::string& text,float x,float y,float width,float height,float font,bool bold,unsigned tint,unsigned bg=0,int fixed_id=0){
            auto ctl=widget(L"STATIC",text,fixed_id?fixed_id:next_id++,x,y,width,height,0,hwnd);skin(ctl,font,bold,false,false,bg?bg:palette.bg,tint);if(height<=34.f&&text.find('\n')==std::string::npos){DWORD_PTR d=0;if(GetWindowSubclass(ctl,skin_proc,1,&d))reinterpret_cast<Skin*>(d)->row_text_center=true;}return ctl;
        };
        auto shell_band=[&](float x,float y,float width,float height,unsigned rgb,int fixed_id){
            auto ctl=widget(L"STATIC","",fixed_id,x,y,width,height,0,hwnd);skin(ctl,13,false,false,false,rgb,palette.text);backdrops.push_back(ctl);
        };
        shell_band(0,0,side,h-footer_h,palette.sidebar,25680);shell_band(side,0,1,h-footer_h,palette.border,25681);
        shell_band(0,h-footer_h,w,footer_h,palette.footer,25682);shell_band(0,h-footer_h-1,w,1,palette.border,25683);
        auto logo=widget(L"STATIC","",25684,10.f,9.f,40.f,40.f,0,hwnd);skin(logo,15,false,false,false,palette.sidebar,palette.accent);DWORD_PTR brand_data=0;if(GetWindowSubclass(logo,skin_proc,1,&brand_data))reinterpret_cast<Skin*>(brand_data)->brand=true;
        make_label("CONTOUR",56,8,side-64,25,expanded?20.f:15.f,true,palette.accent,palette.sidebar,25685);
        make_label("SCOPE PRO",56,32,side-64,18,12,false,palette.text,palette.sidebar,25686);
        const bool diagnostic_report=diagnostic_report_context();
        const bool header_status=expanded&&(root==2||root==3||route_home||state().page=="tool:smartdns"||state().page=="tool:blocking"||state().page=="tool:anon"||state().page=="browser");
        const float header_right=header_status?std::min(dns_workspace?(reference?330.f:248.f):(reference?550.f:330.f),contentw*(dns_workspace?.35f:(reference?.44f:.36f))):0.f;
        const float titlew=contentw-header_right-(header_status?8.f:0.f);
        int header_icon=root==0?0:root==2?9:root==3?10:state().page=="settings"?11:scanner_workspace?1:(route_home||state().page=="route-traffic"||state().page=="route-app-sockets")?2:(state().page=="tool:smartdns"||state().page=="dns-custom"||state().page=="dns-catalog-assign")?3:state().page=="tool:dpi"?4:(state().page=="tool:blocking"||diagnostic_report)?5:state().page=="tool:devices"?6:(state().page=="tool:anon"||state().page=="browser"||state().page=="browser-bookmarks")?7:8;
        const auto heading_group=static_cast<UINT_PTR>(next_id);const float heading_y=route_home?8.f:reference?20.f:8.f,heading_h=route_home?34.f:reference?49.f:34.f,heading_icon_h=route_home?30.f:reference?44.f:34.f;auto heading_icon=widget(L"STATIC","",next_id++,side+14,row_center(heading_y,heading_h,heading_icon_h),reference?64.f:30.f,heading_icon_h,0,hwnd);SetPropW(heading_icon,L"Contour.RowCenter",reinterpret_cast<HANDLE>(heading_group));skin(heading_icon,15,false,false,false,palette.bg,palette.accent);DWORD_PTR hd=0;if(GetWindowSubclass(heading_icon,skin_proc,1,&hd)){auto* st=reinterpret_cast<Skin*>(hd);st->navigation=true;st->nav_icon=header_icon;st->active_tab=true;if(reference){st->nav_center=30.f;st->nav_scale=1.8f;}}
        auto heading=make_label(section_title(),side+(reference?90.f:49.f),heading_y,titlew-(reference?76.f:35.f),heading_h,route_home?25.f:reference?36.f:expanded?25.f:21.f,true,palette.text);SetWindowLongPtrW(heading,GWLP_ID,5370);SetPropW(heading,L"Contour.RowCenter",reinterpret_cast<HANDLE>(heading_group));if(DWORD_PTR d=0;GetWindowSubclass(heading,skin_proc,1,&d))reinterpret_cast<Skin*>(d)->row_text_center=true;
        if(expanded)make_label(section_description(),side+(reference?90.f:49.f),route_home?43.f:reference?(tall_reference?69.f:67.f):40.f,titlew-(reference?76.f:35.f),route_home?24.f:reference?(tall_reference?34.f:26.f):25.f,route_home?13.f:reference?16.f:12.f,false,palette.muted);
        if(header_status){
            const float hx=side+14+contentw-header_right;
            auto ctl=widget(L"STATIC","",next_id++,hx,route_home?6.f:reference?18.f:6.f,header_right,route_home&&reference?72.f:reference?(tall_reference?84.f:74.f):56.f,0,hwnd);skin(ctl,13,false,false,true,palette.bg,palette.text);backdrops.push_back(ctl);
            auto sample=route_monitor.snapshot();const auto rx=sample.active&&sample.rx_per_sec?traffic_bytes(*sample.rx_per_sec,true):"—";const auto tx=sample.active&&sample.tx_per_sec?traffic_bytes(*sample.tx_per_sec,true):"—";
            if(dns_workspace){load_dns_selection();const bool active=smart_dns_phase==SmartDnsGatewayPhase::listening,transition=smart_dns_phase==SmartDnsGatewayPhase::starting||smart_dns_phase==SmartDnsGatewayPhase::stopping;const std::string title=active?"Локальный Smart DNS: включён":transition?"Локальный Smart DNS: ожидание":smart_dns_phase==SmartDnsGatewayPhase::error?"Локальный Smart DNS: ошибка":"Локальный Smart DNS: выключен";auto toggle=button(title,hx+5,reference?22.f:9.f,header_right-10,reference?48.f:32.f,[this]{if(smart_dns_phase==SmartDnsGatewayPhase::listening)stop_smart_dns_gateway();else if(!smart_dns_busy()&&!dns_selected_id.empty())start_smart_dns_gateway(dns_selected_id);},false,hwnd,25200);switch_visual(toggle,active?"Smart DNS: включён":transition?"Smart DNS: ожидание":smart_dns_phase==SmartDnsGatewayPhase::error?"Smart DNS: ошибка":"Smart DNS: выключен",active);if(DWORD_PTR data=0;GetWindowSubclass(toggle,skin_proc,1,&data)){auto* st=reinterpret_cast<Skin*>(data);st->switch_right=true;st->large_switch=reference;st->font=reference?16.f:12.f;st->left_align=true;st->ellipsize=true;}EnableWindow(toggle,!transition&&!route_busy()&&!dns_running&&(active||!dns_selected_id.empty()));full_tooltip(toggle,"Локальный SOCKS5 через выбранный DNS транспорт; не меняет системную маршрутизацию. "+smart_dns_gateway_status());if(reference){const std::string note=active?"Локальный SOCKS5 · "+smart_dns_provider:"Только локальный SOCKS5 · DoH/DoT/DoQ";auto fact=make_label(note,hx+14,72,header_right-28,21,13,false,palette.muted,palette.panel);fit_text(fact,note);}}
            else if(reference&&root==3){std::uintmax_t bytes=0;for(const auto* name:{"contour.sqlite3","contour.sqlite3-wal","contour.sqlite3-shm"}){std::error_code ec;auto path=directory/name;if(std::filesystem::is_regular_file(path,ec)&&!ec){auto amount=std::filesystem::file_size(path,ec);if(!ec)bytes+=amount;}}make_label("Локальная база данных",hx+16,26,header_right-32,29,17,true,palette.accent,palette.panel);make_label("Использовано: "+std::to_string(bytes/1024)+" КБ · файлы SQLite",hx+16,62,header_right-32,29,16,false,palette.text,palette.panel);}
            else if(reference){const float left=header_right*.45f,spark=header_right*.21f;std::size_t total=0,enabled=0;try{if(store){const auto cards=routing_cards(*store);total=cards.size();enabled=std::count_if(cards.begin(),cards.end(),[](const auto& c){return c.enabled;});}}catch(...){}
                SetWindowLongPtrW(make_label(route_phase==RouteHostPhase::ready?"●  Туннель: активен":"○  Туннель: выключен",hx+13,route_home?9.f:24.f,left-18,24,16,true,route_phase==RouteHostPhase::ready?palette.accent:palette.muted,palette.panel),GWLP_ID,25005);
                route_header_dns="DNS: "+route_dns_label();route_header_count=std::to_string(enabled)+" / "+std::to_string(total);
                SetWindowLongPtrW(make_label(route_header_dns,hx+13,route_home?32.f:49.f,left-18,22,15,false,palette.muted,palette.panel),GWLP_ID,25006);
                SetWindowLongPtrW(make_label((route_phase==RouteHostPhase::ready?"Маршрутов: ":"Настроено: ")+route_header_count,hx+13,route_home?54.f:tall_reference?74.f:69.f,left-18,22,15,false,palette.muted,palette.panel),GWLP_ID,25007);
                auto chart=widget(L"STATIC","График измеренного RX/TX текущего туннеля",25003,hx+left+4,route_home?12.f:30.f,spark-10,route_home?50.f:58.f,SS_NOTIFY,hwnd);SetWindowSubclass(chart,route_spark_proc,23,reinterpret_cast<DWORD_PTR>(this));
                SetWindowLongPtrW(make_label("↓ "+rx,hx+left+spark,route_home?10.f:29.f,header_right-left-spark-14,28,18,true,palette.text,palette.panel),GWLP_ID,25001);SetWindowLongPtrW(make_label("↑ "+tx,hx+left+spark,route_home?43.f:tall_reference?65.f:61.f,header_right-left-spark-14,28,18,true,palette.text,palette.panel),GWLP_ID,25002);
            }else{SetWindowLongPtrW(make_label(route_phase==RouteHostPhase::ready?"●  Туннель: активен":"○  Туннель: выключен",hx+9,12,header_right-18,24,12,true,route_phase==RouteHostPhase::ready?palette.accent:palette.muted,palette.panel),GWLP_ID,25005);SetWindowLongPtrW(make_label("↓ "+rx+"   ↑ "+tx,hx+9,34,header_right-18,21,12,false,palette.text,palette.panel),GWLP_ID,25004);}
        }
        if(routing_workspace&&!route_home){
            struct Tab{const char* title;const char* page;int id;};
            const Tab tabs[]={{"Подключение","tool:keys",5301},{"Сканер","profile-scan",5302},{"Серверы","route-servers",5303},{"Источники","routing-sources",5304},{"Мониторинг","route-monitor",4677},{"Настройки","route-settings",5306},{"Локальный прокси","gateway",5307}};
            if(scanner_workspace){
                const int indices[]={1,2,3,4},icons[]={1,10,9,5};const auto width=(contentw-15)/4;
                for(int n=0;n<4;++n){const auto& t=tabs[indices[n]];auto ctl=button(n==0?"Сканирование":t.title,side+14+n*(width+5),header,width,reference?43.f:29.f,[this,page=std::string(t.page)]{switch_routing_workspace(page);},state().page==t.page,hwnd,t.id);tab_visual(ctl,n==0?"Сканирование":t.title,icons[n],width,reference?16.f:expanded?14.f:11.f);}
            }else for(int n=0;n<7;++n){
                const auto& t=tabs[n];const int columns=route_wide?7:n<4?4:3,column=route_wide?n:n<4?n:n-4;const auto width=(contentw-(columns-1)*5)/columns;
                const auto selected=state().page==t.page;
                auto ctl=button(t.title,side+14+column*(width+5),header+(route_wide||n<4?0:34),width,29,[this,page=std::string(t.page)]{switch_routing_workspace(page);},selected,hwnd,t.id);
                const int icons[]={2,1,10,9,5,11,4};tab_visual(ctl,t.title,icons[n],width,expanded?13.f:11.f);
            }
        }
        if(dns_workspace){
            struct DnsTab{const char* name;int section,id;};const DnsTab tabs[]={{"Каталог серверов",1,5323},{"Свой DNS",2,5324},{"Правила сервисов",3,5416},{"Журнал",4,5417},{"Подбор",0,5322}};
            const bool catalog=dns_section==1;for(int n=0;n<(catalog?4:5);++n){const int columns=expanded?(catalog?4:5):catalog?2:n<3?3:2,column=expanded?n:catalog?n%2:n<3?n:n-3;const float width=(contentw-(columns-1)*5)/columns;const auto t=tabs[n];const float ref_widths[]={contentw*.178f,contentw*.125f,contentw*.19f,contentw*.13f,contentw*.13f};float tx=side+14+column*(width+5),tw=width;if(reference&&!catalog){tx=side+14;for(int k=0;k<n;++k)tx+=ref_widths[k]+8;tw=ref_widths[n];if(n==4)tx=side+14+contentw-tw;}auto ctl=button(t.name,tx,header+(expanded||(catalog?n<2:n<3)?0:32),tw,reference?43.f:29.f,[this,t]{capture();dns_section=t.section;state().scroll=0;build();},dns_section==t.section,hwnd,t.id);const int icons[]={3,12,2,9,0};tab_visual(ctl,t.name,icons[n],tw,reference?16.f:expanded?14.f:11.f);}

        }
        if(dpi_workspace){
            const char* names[]={"Старт","Подбор","Стратегия","Приложения","Журнал"};
            for(int n=0;n<5;++n){const int columns=expanded?5:n<3?3:2,column=expanded?n:n<3?n:n-3;const auto width=(contentw-(columns-1)*5)/columns;
                auto ctl=button(names[n],side+14+column*(width+5),header+(expanded||n<3?0:32),width,reference?43.f:28.f,[this,n]{capture();dpi_section=n;state().scroll=0;build();},dpi_section==n,hwnd,5340+n);
                const int icons[]={4,0,20,7,9};tab_visual(ctl,names[n],icons[n],width,reference?16.f:expanded?14.f:11.f);}
        }
        const float nav_start=reference?81.f:55.f;
        const float row=std::clamp((h-(reference?155.f:122.f))/13.0f,19.0f,47.f);
        const float navh=row-2;
        struct Nav {const char* name;int tab;const char* tool;int id,icon;};
        const Nav entries[]={
            {"Обзор",0,"",100,0},
            {"Маршрутизация",1,"keys",182,2},
            {"Smart DNS",1,"smartdns",183,3},
            {"ByeDPI",1,"dpi",184,4},
            {"Серверы",1,"profile-scan",181,1},
            {"Диагностика",1,"blocking",185,5},
            {"Моя сеть",1,"devices",186,6},
            {"Инструменты",1,"",101,8},
            {"Журнал",1,"route-monitor",25690,9},
            {"Настройки",1,"settings",190,11},
            {"Браузер",1,"anon",187,7},
            {"Задачи",2,"",102,9},
            {"Данные",3,"",103,10}
        };
        int index=0;
        for(const auto& nav:entries){
            auto id=nav.id;auto tab=nav.tab;std::string tool=nav.tool;
            const auto page=state().page;
            auto contains=[&](const std::string& entry){return page==entry||std::find(state().back.begin(),state().back.end(),entry)!=state().back.end();};
            bool targeted=routing_workspace||page.starts_with("card-")||page=="settings"||diagnostic_report;
            for(const auto& other:entries)if(other.tab==1&&*other.tool&&contains(tool_page(other.tool)))targeted=true;
            const bool selected=tab==root&&(tool.empty()?(tab!=1||!targeted):tool=="keys"?((routing_workspace&&!scanner_workspace&&page!="route-monitor")||page.starts_with("card-")):tool=="route-monitor"?page=="route-monitor"&&!scanner_context:tool=="settings"?page=="settings":tool=="profile-scan"?scanner_workspace:tool=="blocking"?(diagnostic_report||contains(tool_page(tool))):contains(tool_page(tool)));
            if(index==10)make_label("Дополнительно",12,nav_start+index*row,side-24,16,11,false,palette.muted,palette.sidebar,25691);
            auto control=button(nav.name,8,nav_start+index*row+(index>=10?18.f:0.f),side-16,navh,[this,tab,tool]{if(tool.empty()){if(tab==1){capture();root=1;state().page.clear();state().back.clear();state().scroll=0;build();}else if(tab==2){capture();root=2;state().page.clear();state().back.clear();state().scroll=0;build();}else navigate(tab);}else if(tool=="route-monitor"){capture();root=1;scanner_context=false;state().page="route-monitor";state().back.clear();state().scroll=0;build();}else if(tool=="settings")settings();else open_section(tool);},selected,hwnd,id);
            DWORD_PTR skin_data=0;if(GetWindowSubclass(control,skin_proc,1,&skin_data)){
                auto* style=reinterpret_cast<Skin*>(skin_data);style->font=reference?14:w>=970?15:12;style->flat=true;style->palette.bg=palette.sidebar;style->palette.panel=palette.sidebar;style->palette.border=selected?palette.accent:palette.sidebar;style->navigation=true;style->nav_icon=nav.icon;if(reference){style->nav_center=17.f;style->nav_scale=1.1f;style->nav_text_x=34.f;}
            }full_tooltip(control,nav.id==25690?"Журнал маршрутов":nav.name);
            ++index;
        }
        const auto footer_group=static_cast<UINT_PTR>(next_id);const float footer_text_h=reference?30.f:20.f,footer_y=row_center(h-footer_h,footer_h,footer_text_h);auto center_footer=[&](HWND c){SetPropW(c,L"Contour.RowCenter",reinterpret_cast<HANDLE>(footer_group));return c;};{std::lock_guard lock(connection_mutex);auto footer=center_footer(make_label(connection,12,footer_y,expanded?w*.19f-16:w*.33f-16,footer_text_h,reference?15.f:12.f,false,palette.muted,palette.footer,227));}
        if(expanded){
            std::string local;try{auto scopes=local_lan_scopes();if(!scopes.empty())local="LAN: "+scopes.front().source+" · ";}catch(...){}
            center_footer(make_label(local+"DNS: "+route_dns_label(),w*.20f+8,footer_y,w*.31f-14,footer_text_h,reference?15.f:11.f,false,palette.muted,palette.footer,25687));
            center_footer(make_label(process_resource_text(),w*.79f,footer_y,w*.21f-7,footer_text_h,reference?15.f:11.f,false,palette.muted,palette.footer,25688));
        }else{for(int id:{25687,25688})if(auto it=persistent_shell.find(id);it!=persistent_shell.end())ShowWindow(it->second,SW_HIDE);}
        center_footer(make_label(route_phase==RouteHostPhase::ready?"Маршруты применены · доступ отдельно":(gateway_phase==GatewayPhase::listening||dpi_phase==GatewayPhase::listening||smart_dns_phase==SmartDnsGatewayPhase::listening||tor_phase==TorPhase::ready||i2p_phase==GatewayPhase::listening)?"Локальный шлюз работает":running?"Задача выполняется":"Туннель выключен",expanded?w*.52f:w*.35f,footer_y,expanded?w*.26f:w*.63f-6,footer_text_h,reference?15.f:11.f,false,route_phase==RouteHostPhase::ready?palette.accent:palette.muted,palette.footer,25689));
        flush_persistent_shell_geometry();
        float offset=0;auto page=state().page;
        if(!page.empty()&&(!root_page||!state().back.empty())){button("Назад",0,0,105,30,[&]{back();});offset=40;}
        // Put detail controls in a common translated content area without losing the viewport clip.
        const auto before=widgets.size();
        float end=0;
        if(page=="qr-scan")end=qr_view(contentw);
        else if(page=="stream-check")end=stream_check_view(contentw);
        else if(page=="media-mask")end=media_mask_view(contentw);
        else if(page=="dbip"||page.starts_with("dbip-"))end=dbip_view(contentw);
        else if(page=="card-editor")end=card_editor_view(contentw);
        else if(page=="card-process")end=card_process_view(contentw);
        else if(page=="card-browser")end=card_browser_view(contentw);
        else if(page=="card-server")end=card_server_view(contentw);
        else if(page=="card-reserves")end=card_reserves_view(contentw);
        else if(page=="blocking-results")end=blocking_results_view(contentw);
        else if(page=="blocking-help")end=blocking_help_view(contentw);
        else if(page=="settings")end=settings_view(contentw);
        else if(page=="route-settings")end=routing_settings_view(contentw);
        else if(page=="route-servers")end=routing_servers_view(contentw);
        else if(page=="route-server-add")end=routing_server_add_view(contentw);
        else if(page=="route-default-server")end=default_server_view(contentw);
        else if(page=="route-monitor")end=route_monitor_view(contentw);
        else if(page=="route-pools")end=route_pool_monitor_view(contentw);
        else if(page=="route-traffic")end=route_traffic_view(contentw);
        else if(page=="route-app-sockets")end=route_app_sockets_view(contentw);
        else if(page=="card-dns")end=card_dns_view(contentw);
        else if(page=="dns-catalog-assign")end=dns_catalog_assign_view(contentw);
        else if(page=="dns-custom")end=custom_dns_view(contentw);
        else if(page=="routing-sources")end=routing_sources_view(contentw);
        else if(page=="profile-scan")end=profile_scan_view(contentw);
        else if(page=="gateway")end=gateway_view(contentw);
        else if(page=="gateway-import")end=subscription_view(contentw);
        else if(page=="gateway-pool")end=gateway_pool_view(contentw);
        else if(page=="gateway-rating")end=gateway_rating_view(contentw);
        else if(page=="speed-servers")end=speed_servers_view(contentw);
        else if(page=="speed-custom")end=speed_custom_view(contentw);
        else if(page=="site-monitor")end=site_monitor_view(contentw);
        else if(page=="watch-editor")end=watch_editor_view(contentw);
        else if(page=="watch-detail")end=watch_detail_view(contentw);
        else if(page=="search-metrics")end=search_metrics_view(contentw);
        else if(page=="seo")end=seo_view(contentw);
        else if(page=="media")end=media_view(contentw);
        else if(page=="tv-guide")end=channel_guide_view(contentw);
        else if(page=="tv-record")end=record_view(contentw);
        else if(page=="tv-recordings")end=recordings_view(contentw);
        else if(page=="tv-multicast")end=multicast_view(contentw);
        else if(page=="lan-services")end=lan_services_view(contentw);
        else if(page=="radio")end=radio_view(contentw);
        else if(page=="radio-survey")end=radio_survey_view(contentw);
        else if(page=="webdav")end=dav_view(contentw);
        else if(page=="vnc")end=vnc_view(contentw);
        else if(page=="snmp")end=snmp_view(contentw);
        else if(page=="ssh")end=ssh_view(contentw);
        else if(page=="ftp")end=ftp_view(contentw);
        else if(page=="smb")end=smb_view(contentw);
        else if(page=="mqtt")end=mqtt_view(contentw);
        else if(page=="console")end=console_view(contentw);
        else if(page=="dlna")end=dlna_view(contentw);
        else if(page=="onvif")end=camera_view(contentw);
        else if(page=="camera-video")end=camera_video_view(contentw);
        else if(page=="rdp")end=rdp_view(contentw);
        else if(page=="browser")end=browser_view(contentw);
        else if(page=="browser-bookmarks")end=browser_bookmarks_view(contentw);
        else if(page=="report")end=report_view(contentw,h-shell_height-offset);
        else if(page=="probe")end=probe_form(contentw);
        else if(page=="batch")end=batch_form(contentw);
        else if(page=="import"){label("Предпросмотр импорта",0,8,contentw,36,22,true);report_box(preview_text,0,58,contentw,300);if(import_plan)button("Импортировать проекты и историю",0,374,contentw,44,[&]{apply_import();},true,nullptr,142);end=440;}
        else if(page=="project"){
            panel(0,8,contentw,110);label("ЛОКАЛЬНЫЕ ПРОЕКТЫ",16,20,contentw-32,21,13,true,true,palette.accent);
            auto name=store?store->project_name(state().selected_project):std::optional<std::string>{};
            label(name.value_or("Проект недоступен"),16,50,contentw-32,47,24,true,true);
            label("Сведения о проекте",0,133,contentw,28,17,true);
            if(name){const auto pid=state().selected_project;report_box(store->project_details(pid),0,169,contentw,158);const auto metadata=store->project_metadata(pid);label(metadata?"JSON метаданных импорта: "+std::to_string(metadata->payload_bytes)+" Б · связь с отчётами не хранится":"Метаданные недоступны",0,337,contentw,42,13,false,false,palette.muted);button("Экспорт метаданных проекта",0,385,contentw,38,[this,pid]{export_project_metadata(pid);},true,nullptr,25413);if(!data_export_feedback.empty())label(data_export_feedback,0,431,contentw,44,13,false,false,palette.accent);}
            end=name?482:180;
        }
        else if(page=="newproject") {
            label("Новый проект",0,8,contentw,36,22,true);edit(extra_id,"Название проекта",0,60,contentw,42);
            button("Создать проект",0,120,230,44,[&]{if(!store)throw std::runtime_error("Choose a writable data directory");state().selected_project=store->add_project(value(extra_id));store->set("selected-project",std::to_string(state().selected_project));back();state().inputs["newproject"][extra_id].clear();},true);end=190;
        }else if(page=="group")end=tool_group(contentw);
        else if(page.starts_with("tool:"))end=tool_view(contentw,page.substr(5));
        else if(root==0)end=overview(contentw);
        else if(root==1)end=tool_catalog(contentw);
        else if(root==2)end=task_list(contentw);
        else end=data_view(contentw);
        if(offset)for(std::size_t i=before;i<widgets.size();++i)if(GetParent(widgets[i])==viewport) {
            RECT control;GetWindowRect(widgets[i],&control);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&control),2);
            SetWindowPos(widgets[i],nullptr,control.left,control.top+px(offset),0,0,SWP_NOSIZE|SWP_NOZORDER);
        }
        for(auto backdrop:backdrops)SetWindowPos(backdrop,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        content_height=static_cast<int>(end+offset);
        const int visible=std::max(1,static_cast<int>(h-shell_height));
        const int clamped=std::clamp(state().scroll,0,std::max(0,content_height-visible));
        if(clamped!=state().scroll){const int delta=px(static_cast<float>(state().scroll-clamped));for(auto control:widgets)if(GetParent(control)==viewport){RECT bounds{};GetWindowRect(control,&bounds);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&bounds),2);SetWindowPos(control,nullptr,bounds.left,bounds.top+delta,0,0,SWP_NOSIZE|SWP_NOZORDER);}state().scroll=clamped;}
        SCROLLINFO scroll{sizeof(scroll),SIF_RANGE|SIF_PAGE|SIF_POS,0,std::max(0,content_height),static_cast<UINT>(std::max(1.0f,h-shell_height)),state().scroll,0};
        SetScrollInfo(hwnd,SB_VERT,&scroll,TRUE);paint_native_scrollbar();
        if(survey_visible&&survey_surface){MoveWindow(survey_surface,0,px(survey_y+offset-state().scroll),px(contentw),px(survey_height),TRUE);SetWindowPos(survey_surface,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);InvalidateRect(survey_surface,nullptr,FALSE);}
        if(media_visible){MoveWindow(media_surface,0,px(media_y+offset-state().scroll),px(contentw),px(media_height),TRUE);SetWindowPos(media_surface,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);refresh_media();}
        if(root!=1||state().page!="smb")smb_leave();
        if(root!=1||(state().page!="radio"&&state().page!="tool:radio"))radio_leave();
        if(root!=1||(state().page!="onvif"&&state().page!="camera-video")){if(camera_busy&&worker.joinable()){camera_discard=true;worker.request_stop();}clear_camera();}
        if(console&&(root!=1||state().page!="console")&&console->state().phase!=ConsoleState::Phase::off)console->stop();
        if(mqtt&&(root!=1||state().page!="mqtt")&&mqtt->state().phase!=MqttState::Phase::off)mqtt->stop();
        if(rdp_visible&&rdp_surface&&rdp_client){MoveWindow(rdp_surface,0,px(rdp_y+offset-state().scroll),px(contentw),px(rdp_h),TRUE);SetWindowPos(rdp_surface,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);rdp_client->resize();}else if(root!=1||state().page!="rdp"){if(rdp_client)rdp_stop();else rdp_draft_clear();}
        if(camera_video_visible&&camera_surface){MoveWindow(camera_surface,0,px(camera_video_y+offset-state().scroll),px(contentw),px(camera_video_h),TRUE);SetWindowPos(camera_surface,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);InvalidateRect(camera_surface,nullptr,FALSE);}
        refresh_camera_video();
        if(vnc_visible&&vnc_surface){MoveWindow(vnc_surface,0,px(vnc_y+offset-state().scroll),px(contentw),px(vnc_height),TRUE);SetWindowPos(vnc_surface,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);InvalidateRect(vnc_surface,nullptr,FALSE);}else if(vnc&&(root!=1||state().page!="vnc")){vnc->control(false);vnc->stop();vnc_pressed_keys.clear();}
        if(browser_visible){MoveWindow(browser_surface,0,px(browser_y+offset-state().scroll),px(browser_width),px(browser_height),TRUE);SetWindowPos(browser_surface,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);browser->resize(px(browser_width),px(browser_height));refresh_browser();}
        rendered_root=root;rendered_page=state().page;rebuilding=false;InvalidateRect(viewport,nullptr,FALSE);if(focused_id){auto focus=GetDlgItem(hwnd,focused_id);if(!focus)focus=GetDlgItem(viewport,focused_id);if(focus)SetFocus(focus);}InvalidateRect(hwnd,nullptr,FALSE);
        // Page switches publish a complete actual composition before returning; hidden startup stays hidden.
        if(navigation_changed&&IsWindowVisible(hwnd))RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    }
    // Paint only the native non-client scrollbar's documented geometry. Hit testing,
    // ScrollBar name/range/UIA, arrow buttons, keyboard, thumb tracking remain Windows-owned.
    void paint_native_scrollbar(HDC capture_dc=nullptr,HWND target_window=nullptr){
        if(!target_window)target_window=hwnd;if(!target_window||palette.bg>=0x808080)return;
        HIGHCONTRASTW contrast{sizeof(contrast),0,nullptr};if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0)&&(contrast.dwFlags&HCF_HIGHCONTRASTON))return;
        SCROLLBARINFO si{};si.cbSize=sizeof(si);if(!GetScrollBarInfo(target_window,OBJID_VSCROLL,&si)||(si.rgstate[0]&(STATE_SYSTEM_INVISIBLE|STATE_SYSTEM_OFFSCREEN)))return;
        RECT window{};GetWindowRect(target_window,&window);RECT r=si.rcScrollBar;OffsetRect(&r,-window.left,-window.top);if(r.right<=r.left||r.bottom<=r.top)return;
        HDC dc=capture_dc?capture_dc:GetWindowDC(target_window);if(!dc)return;auto rgb=[](unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);};
        auto fill=[&](RECT box,unsigned c){SetDCBrushColor(dc,rgb(c));FillRect(dc,&box,reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH)));};
        fill(r,palette.footer);RECT thumb{r.left+2,r.top+si.xyThumbTop,r.right-2,r.top+si.xyThumbBottom};if(thumb.bottom>thumb.top)fill(thumb,(si.rgstate[3]&STATE_SYSTEM_PRESSED)?palette.accent:palette.border);
        auto arrow=[&](bool down){int cx=(r.left+r.right)/2,cy=down?r.bottom-si.dxyLineButton/2:r.top+si.dxyLineButton/2;const int sign=down?1:-1;POINT points[]={{cx-4,cy-sign*2},{cx+4,cy-sign*2},{cx,cy+sign*3}};const auto state=si.rgstate[down?5:1];const unsigned tint=(state&STATE_SYSTEM_PRESSED)?palette.accent:(state&STATE_SYSTEM_UNAVAILABLE)?palette.border:palette.muted;SetDCBrushColor(dc,rgb(tint));SetDCPenColor(dc,rgb(tint));auto oldb=SelectObject(dc,GetStockObject(DC_BRUSH));auto oldp=SelectObject(dc,GetStockObject(DC_PEN));Polygon(dc,points,3);SelectObject(dc,oldb);SelectObject(dc,oldp);};
        if(si.dxyLineButton>=7){arrow(false);arrow(true);}if(!capture_dc)ReleaseDC(target_window,dc);
    }
    static LRESULT CALLBACK edit_scroll_proc(HWND control,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){
        auto* app=reinterpret_cast<App*>(data);if(msg==WM_NCDESTROY){RemoveWindowSubclass(control,edit_scroll_proc,id);return DefSubclassProc(control,msg,wp,lp);}
        auto result=DefSubclassProc(control,msg,wp,lp);
        if(msg==WM_NCPAINT||msg==WM_NCACTIVATE||msg==WM_PAINT||msg==WM_VSCROLL||msg==WM_MOUSEWHEEL||msg==WM_NCLBUTTONDOWN||msg==WM_KEYDOWN||msg==EM_LINESCROLL||msg==WM_SETTEXT)app->paint_native_scrollbar(nullptr,control);
        return result;
    }
    void scroll(int amount) {
        RECT r;GetClientRect(viewport,&r);int visible=static_cast<int>(r.bottom/factor());
        auto next=std::clamp(state().scroll+amount,0,std::max(0,content_height-visible));
        if(next==state().scroll)return;
        const int distance=px(static_cast<float>(state().scroll))-px(static_cast<float>(next));
        state().scroll=next;
        // Position clipped child controls without destroying them or moving keyboard focus.
        for(HWND child=GetWindow(viewport,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) {
            if(!IsWindowVisible(child))continue;
            RECT bounds{};GetWindowRect(child,&bounds);
            MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&bounds),2);
            SetWindowPos(child,nullptr,bounds.left,bounds.top+distance,0,0,
                         SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOREDRAW);
        }
        SetScrollPos(hwnd,SB_VERT,next,TRUE);paint_native_scrollbar();
        RedrawWindow(viewport,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    }
    void tray(bool remove=false) {
        NOTIFYICONDATAW data{sizeof(data)};data.hWnd=hwnd;data.uID=1;data.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP|NIF_SHOWTIP;
        data.uCallbackMessage=tray_message;data.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(contour_icon));if(!data.hIcon)data.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
        wcscpy_s(data.szTip,route_phase==RouteHostPhase::ready?L"Контур: системная маршрутизация включена":(gateway_phase==GatewayPhase::listening||dpi_phase==GatewayPhase::listening||smart_dns_phase==SmartDnsGatewayPhase::listening||tor_phase==TorPhase::ready||i2p_phase==GatewayPhase::listening)?L"Контур: локальный шлюз работает; VPN выключен":running?L"Контур: выполняется задача; туннель выключен":watch_busy?L"Контур: проверка сайта; туннель выключен":L"Контур: туннель выключен");
        if(remove){Shell_NotifyIconW(NIM_DELETE,&data);tray_registered=false;tray_v4=false;return;}
        if(!Shell_NotifyIconW(NIM_MODIFY,&data)){
            tray_registered=Shell_NotifyIconW(NIM_ADD,&data)!=FALSE;
            tray_v4=false;
            if(tray_registered){data.uVersion=NOTIFYICON_VERSION_4;tray_v4=Shell_NotifyIconW(NIM_SETVERSION,&data)!=FALSE;}
        }else tray_registered=true;
        if(!tray_registered&&!IsWindowVisible(hwnd)&&!exiting)ShowWindow(hwnd,SW_SHOWNORMAL);
    }
    void show_from_tray() {
        auto restore_view=[&]{build();if(IsWindowVisible(hwnd)&&!IsIconic(hwnd))RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW|RDW_FRAME);SetForegroundWindow(hwnd);};
        WINDOWPLACEMENT placement{sizeof(placement)};GetWindowPlacement(hwnd,&placement);if(IsZoomed(hwnd)||tray_restore_maximized||(placement.flags&WPF_RESTORETOMAXIMIZED)){ShowWindow(hwnd,SW_MAXIMIZE);tray_restore_maximized=true;restore_view();return;}
        if(!IsZoomed(hwnd)) {
            NOTIFYICONIDENTIFIER ident{sizeof(ident)};ident.hWnd=hwnd;ident.uID=1;RECT icon{};
            POINT cursor{};GetCursorPos(&cursor);
            auto monitor=SUCCEEDED(Shell_NotifyIconGetRect(&ident,&icon))?MonitorFromRect(&icon,MONITOR_DEFAULTTONEAREST):MonitorFromPoint(cursor,MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{sizeof(mi)};if(GetMonitorInfoW(monitor,&mi)){
                RECT bounds{};GetWindowRect(hwnd,&bounds);
                if(IsIconic(hwnd)){WINDOWPLACEMENT p{sizeof(p)};GetWindowPlacement(hwnd,&p);bounds=p.rcNormalPosition;}
                auto w=std::min<LONG>(bounds.right-bounds.left,mi.rcWork.right-mi.rcWork.left);
                auto h=std::min<LONG>(bounds.bottom-bounds.top,mi.rcWork.bottom-mi.rcWork.top);
                ShowWindow(hwnd,SW_RESTORE);
                SetWindowPos(hwnd,HWND_TOP,std::max(mi.rcWork.left,mi.rcWork.right-w-4),std::max(mi.rcWork.top,mi.rcWork.bottom-h-4),w,h,SWP_NOACTIVATE);
            }
        }
        ShowWindow(hwnd,SW_SHOW);restore_view();
    }
    void toggle_tray() {
        if(IsWindowVisible(hwnd)&&!IsIconic(hwnd)){if(tray_registered){tray_restore_maximized=IsZoomed(hwnd);camera_privacy_leave();mask_leave();qr_leave();clear_survey();radio_leave();smb_leave();if(rdp_client)rdp_stop();if(console)console->stop();if(mqtt)mqtt->stop();if(vnc){vnc->control(false);vnc->stop();}ShowWindow(hwnd,SW_HIDE);}}
        else show_from_tray();
    }
    void tray_command(int choice){if(choice==tray_open)show_from_tray();else if(choice==tray_stop)cancel();else if(choice==tray_route_stop)stop_route();else if(choice==tray_exit)shutdown();}
    void position() {
        MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi);
        auto work=mi.rcWork;auto dpi=static_cast<int>(window_dpi_compatible(hwnd));int width=std::min<LONG>(MulDiv(660,dpi,96),work.right-work.left),height=std::min<LONG>(MulDiv(520,dpi,96),work.bottom-work.top);
        int left=work.left+(work.right-work.left-width)/2,top=work.top+(work.bottom-work.top-height)/2;
        if(store)try {
            auto saved=store->get("placement-compact-v2");if(!saved.empty()){auto p=Json::parse(saved);auto f=window_dpi_compatible(hwnd)/96.0;
                width=std::clamp<LONG>(static_cast<int>(p.at("w").get<double>()*f),400,work.right-work.left);height=std::clamp<LONG>(static_cast<int>(p.at("h").get<double>()*f),360,work.bottom-work.top);
                left=std::clamp<LONG>(static_cast<int>(p.at("x").get<double>()*f),work.left,work.right-width);top=std::clamp<LONG>(static_cast<int>(p.at("y").get<double>()*f),work.top,work.bottom-height);}
        }catch(...){}
        SetWindowPos(hwnd,nullptr,left,top,width,height,SWP_NOZORDER);
    }
    void shutdown() {
        camera_privacy_leave();
        KillTimer(hwnd,component_timer);if(component_worker.joinable()){component_worker.request_stop();component_worker.join();}if(route_recovery_worker.joinable()){route_recovery_worker.request_stop();route_recovery_worker.join();}mask_leave();qr_leave();if(qr_worker.joinable())qr_worker.join();clear_qr_result(qr_pending_result);
        if(rdp_client)rdp_stop();
        clear_survey();radio_leave();smb_leave();
        if(console)console->stop();
        if(mqtt)mqtt->stop();
        if(vnc)vnc->stop();
        KillTimer(hwnd,restore_timer);cancel_route_waits();KillTimer(hwnd,watch_timer);if(watch_worker.joinable()){watch_worker.request_stop();watch_worker.join();}
        if(tv_worker.joinable()){tv_worker.request_stop();tv_worker.join();}
        exiting=true;smart_dns_core.request_stop();KillTimer(hwnd,smart_dns_timer);KillTimer(hwnd,browser_timer);if(browser)browser->close();route_pending=false;route_monitor.select({});route_host.wait_stop();if(route_attempted)finish_route_attempt();KillTimer(hwnd,route_timer);if(dpi_worker.joinable()){dpi_worker.request_stop();dpi_worker.join();}if(dns_worker.joinable()){dns_worker.request_stop();dns_worker.join();}KillTimer(hwnd,gateway_timer);KillTimer(hwnd,dpi_timer);KillTimer(hwnd,tor_timer);KillTimer(hwnd,i2p_timer);smart_dns_core.stop();reset_gateway_health();if(gateway_health_worker.joinable())gateway_health_worker.join();gateway.stop();dpi_core.stop();tor_core.stop();i2p_core.stop();if(source_worker.joinable()){source_worker.request_stop();source_worker.join();}if(scan_worker.joinable()){scan_worker.request_stop();scan_worker.join();}if(subscription_worker.joinable()){subscription_worker.request_stop();subscription_worker.join();}if(connection_worker.joinable()){connection_worker.request_stop();connection_worker.join();}if(worker.joinable()){worker.request_stop();worker.join();}
        clear_mask_hits(mask_pending);
        if(running){if(live_batch)checkpoint_batch();else{auto result=snapshot();if(camera_discard&&result.target=="local://camera"){result.state=TaskState::cancelled;result.result="onvif_cancelled";result.facts={{"ONVIF","error","Результат отозван при закрытии окна",0}};}persist(result);}running=false;}
        if(store&&!store->readonly())try {
            WINDOWPLACEMENT p{sizeof(p)};GetWindowPlacement(hwnd,&p);auto f=window_dpi_compatible(hwnd)/96.0;auto r=p.rcNormalPosition;
            store->set("placement-compact-v2",Json({{"x",r.left/f},{"y",r.top/f},{"w",(r.right-r.left)/f},{"h",(r.bottom-r.top)/f}}).dump());store->set("placement-maximized-v1",(IsZoomed(hwnd)||tray_restore_maximized||(p.flags&WPF_RESTORETOMAXIMIZED))?"1":"0");
        }catch(...){}
        KillTimer(hwnd,media_timer);media.reset();MSG pending{};while(PeekMessageW(&pending,hwnd,media_message,media_message,PM_REMOVE)){}
        tray(true);DestroyWindow(hwnd);
    }
    LRESULT message(UINT msg,WPARAM wp,LPARAM lp) {
        if(taskbar_created&&msg==taskbar_created){tray();return 0;}
        if(show_existing_message&&msg==show_existing_message){show_from_tray();return 0;}
        switch(msg) {
        case WM_CREATE:
            viewport=CreateWindowExW(WS_EX_CONTROLPARENT,L"ContourViewport",L"",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,0,0,1,1,hwnd,nullptr,instance,this);
            colors();position();build();tray();refresh_connection();if(!SetTimer(hwnd,watch_timer,30000,nullptr)){watches_bad=true;watch_feedback="Не удалось запустить таймер Windows";}return 0;
        case WM_PAINT:background.paint(hwnd);paint_native_scrollbar();return 0;
        case WM_NCPAINT:case WM_NCACTIVATE:{auto result=DefWindowProcW(hwnd,msg,wp,lp);paint_native_scrollbar();return result;}
        case WM_PRINT:{auto result=DefWindowProcW(hwnd,msg,wp,lp);if(lp&PRF_NONCLIENT)paint_native_scrollbar(reinterpret_cast<HDC>(wp));return result;}
        case WM_NCLBUTTONDOWN:case WM_NCLBUTTONUP:case WM_NCMOUSEMOVE:if(wp==HTVSCROLL){auto result=DefWindowProcW(hwnd,msg,wp,lp);paint_native_scrollbar();return result;}break;
        case WM_ERASEBKGND:return 1;
        case WM_SHOWWINDOW:if(!wp){camera_privacy_leave();qr_leave();invalidate_router_profile_operation();KillTimer(hwnd,task_activity_timer);rendered_live_activities.clear();live_activity_rendered_valid=false;}else{if(task_activity_page())SetTimer(hwnd,task_activity_timer,750,nullptr);PostMessageW(hwnd,qr_refresh_message,0,0);PostMessageW(hwnd,camera_video_message,0,0);}break;
        case WM_SIZE:if(wp==SIZE_MINIMIZED){camera_privacy_leave();qr_leave();invalidate_router_profile_operation();KillTimer(hwnd,task_activity_timer);rendered_live_activities.clear();live_activity_rendered_valid=false;WINDOWPLACEMENT p{sizeof(p)};GetWindowPlacement(hwnd,&p);tray_restore_maximized=tray_restore_maximized||(p.flags&WPF_RESTORETOMAXIMIZED)!=0;if(tray_registered)ShowWindow(hwnd,SW_HIDE);return 0;}if(wp==SIZE_MAXIMIZED)tray_restore_maximized=true;else if(wp==SIZE_RESTORED&&IsWindowVisible(hwnd))tray_restore_maximized=false;if(background.target)background.target->Resize(D2D1::SizeU(LOWORD(lp),HIWORD(lp)));build();return 0;
        case WM_DPICHANGED:{auto* rect=reinterpret_cast<RECT*>(lp);SetWindowPos(hwnd,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER);colors();build();return 0;}
        case WM_SETTINGCHANGE:refresh_caption_capability();colors();SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);build();return 0;
        case WM_GETMINMAXINFO:{DefWindowProcW(hwnd,msg,wp,lp);auto* limits=reinterpret_cast<MINMAXINFO*>(lp);limits->ptMinTrackSize={px(640),px(480)};return 0;}
        case media_message:if(media){media->native_event(static_cast<std::uint64_t>(wp),static_cast<DWORD>(lp));refresh_media();}return 0;
        case recovery_message:finish_route_recovery();return 0;
        case component_audit_message:finish_component_audit();return 0;
        case scan_message:finish_scan_update();return 0;
        case scanner_rating_message:finish_scanner_history();return 0;
        case network_scope_message:finish_network_scope();return 0;
        case router_prepare_message:finish_router_prepare();return 0;
        case route_check_message:finish_route_check();return 0;
        case source_message:finish_source_update();return 0;
        case dns_message:finish_dns_check();return 0;
        case dpi_scan_message:finish_dpi_scan();return 0;
        case browser_message:refresh_browser();return 0;
        case subscription_message:finish_subscription();return 0;
        case tv_message:finish_tv_download();return 0;
        case console_message:{console_posted=false;if(root==1&&state().page=="console"&&console){auto s=console->state();if(s.phase!=console_rendered)build();else if(auto view=GetDlgItem(viewport,400)){auto text=wide(console_log(s));SetWindowTextW(view,text.c_str());SendMessageW(view,EM_SETSEL,-1,-1);SendMessageW(view,EM_SCROLLCARET,0,0);}}return 0;}
        case mqtt_message:{mqtt_posted=false;if(root==1&&state().page=="mqtt"&&mqtt){auto s=mqtt->state();if(s.phase!=mqtt_rendered)build();else if(auto view=GetDlgItem(viewport,400)){auto text=wide(mqtt_log(s));SetWindowTextW(view,text.c_str());SendMessageW(view,EM_SETSEL,-1,-1);SendMessageW(view,EM_SCROLLCARET,0,0);}}return 0;}
        case camera_video_message:if(camera_onvif_visible())build();else refresh_camera_video();return 0;
        case vnc_message:{if(root==1&&state().page=="vnc"&&vnc){auto v=vnc->state();if(v.phase!=vnc_rendered_phase||bool(v.frame)!=vnc_rendered_frame)build();else{if(auto status=GetDlgItem(viewport,4501))SetWindowTextW(status,wide(v.note).c_str());if(vnc_surface)InvalidateRect(vnc_surface,nullptr,FALSE);}}return 0;}
        case gateway_health_message:finish_gateway_health();return 0;
        case qr_message:finish_qr();return 0;
        case qr_refresh_message:if(qr_page_visible())build();return 0;
        case dbip_message:if(auto ctl=GetDlgItem(viewport,4944);ctl&&(state().page=="dbip"||state().page.starts_with("dbip-"))){std::lock_guard lock(dbip_mutex);SetWindowTextW(ctl,wide(dbip_progress).c_str());InvalidateRect(ctl,nullptr,FALSE);}return 0;
        case radio_message:if(root==1&&(state().page=="radio"||state().page=="tool:radio")&&IsWindowVisible(hwnd))build();return 0;
        case wifi_message:if(root==1&&(state().page=="tool:wifi"||state().page=="webdav")&&IsWindowVisible(hwnd))build();return 0;
        case connection_message:{
            if(auto footer=GetDlgItem(hwnd,227)){std::lock_guard lock(connection_mutex);SetWindowTextW(footer,wide(connection).c_str());InvalidateRect(footer,nullptr,FALSE);}
            if(auto control=GetDlgItem(viewport,226);control&&root==0&&state().page.empty()){
                std::lock_guard lock(connection_mutex);SetWindowTextW(control,wide(connection).c_str());InvalidateRect(control,nullptr,FALSE);
            }
            return 0;
        }
        case WM_POWERBROADCAST:
            if(wp==PBT_APMSUSPEND){camera_privacy_leave();qr_leave();app_socket_monitor.select({});route_power_suspend();return TRUE;}
            if(wp==PBT_APMRESUMEAUTOMATIC||wp==PBT_APMRESUMESUSPEND){route_power_resume();PostMessageW(hwnd,qr_refresh_message,0,0);PostMessageW(hwnd,camera_video_message,0,0);return TRUE;}
            break;
        case WM_TIMER:
            if(wp==camera_video_timer){refresh_camera_video();return 0;}
            if(wp==task_activity_timer){refresh_task_activity();return 0;}
            if(wp==qr_camera_timer){qr_camera_tick();return 0;}
            if(wp==route_restore_wait_timer){tick_route_restore();return 0;}
            if(wp==route_resume_timer){tick_route_resume();return 0;}
            if(wp==dns_scope_edit_timer){KillTimer(hwnd,dns_scope_edit_timer);if(root==1&&state().page=="tool:smartdns"&&dns_section==0){DWORD start=0,end=0;auto field=GetDlgItem(viewport,extra_id);const bool focused=field&&GetFocus()==field;if(focused)SendMessageW(field,EM_GETSEL,reinterpret_cast<WPARAM>(&start),reinterpret_cast<LPARAM>(&end));build();if(focused)if(auto next=GetDlgItem(viewport,extra_id))SendMessageW(next,EM_SETSEL,start,end);}return 0;}
            if(wp==dns_observation_timer){dns_observation_tick();return 0;}
            if(wp==component_timer){expire_component_receipts();return 0;}
            if(wp==rdp_timer){rdp_tick();return 0;}
            if(wp==restore_timer){restore_runtime();return 0;}
            if(wp==watch_timer){watch_tick();return 0;}
            if(wp==gateway_timer){refresh_gateway();return 0;}
            if(wp==dpi_timer){refresh_dpi();return 0;}
            if(wp==smart_dns_timer){refresh_smart_dns_gateway();return 0;}
            if(wp==tor_timer){refresh_tor();return 0;}
            if(wp==i2p_timer){refresh_i2p();return 0;}
            if(wp==browser_timer){refresh_browser();return 0;}
            if(wp==route_timer){refresh_route();return 0;}
            if(wp==app_socket_timer){update_app_socket_widgets();return 0;}
            if(wp==network_scope_timer){network_scope_tick();return 0;}
            if(wp==media_timer){refresh_media();return 0;}
            if(wp==progress_timer){KillTimer(hwnd,progress_timer);progress_pending=false;if(running&&(root==2||(root==1&&state().page=="report")))build();return 0;}
            break;
        case WM_HSCROLL:if(media&&lp){auto control=reinterpret_cast<HWND>(lp);auto id=GetDlgCtrlID(control);if(id==223){media->volume(SendMessageW(control,TBM_GETPOS,0,0)/100.0);refresh_media();return 0;}if(id==222){auto code=LOWORD(wp);seek_drag=code==TB_THUMBTRACK;if(code!=TB_THUMBTRACK&&code!=TB_ENDTRACK){media->seek(SendMessageW(control,TBM_GETPOS,0,0)/1000.0*media->state().duration);}if(code==TB_ENDTRACK){seek_drag=false;media->seek(SendMessageW(control,TBM_GETPOS,0,0)/1000.0*media->state().duration);}refresh_media();return 0;}}break;
        case automation_invoke_message:{
            auto id=static_cast<int>(wp);auto control=GetDlgItem(viewport,id);if(!control)control=GetDlgItem(hwnd,id);
            if(!control||!IsWindowVisible(hwnd)||!IsWindowVisible(control)||!IsWindowEnabled(hwnd)||!IsWindowEnabled(control))return 0;
            auto current=GetPropW(control,automation_tag_name);
            // Inert, fixed file-picker commands retain their meaning during same-page redraw.
            // Never route reused dynamic IDs to a different control/object after a rebuild.
            bool stable_picker=(id==210&&state().page=="media")||((id==4592||id==4593)&&(state().page=="radio-survey"||state().page=="tool:survey"))||(id==4645&&state().page=="tool:satellite");
            if(!stable_picker&&(!current||current!=reinterpret_cast<HANDLE>(lp)))return 0;
            if(auto it=actions.find(id);it!=actions.end()){auto call=it->second;call();}
            return 0;
        }
        case WM_NOTIFY:if(lp&&reinterpret_cast<NMHDR*>(lp)->hwndFrom==native_route_list)return native_route_notice(reinterpret_cast<NMHDR*>(lp));if(lp&&reinterpret_cast<NMHDR*>(lp)->hwndFrom==native_dns_list)return native_dns_notice(reinterpret_cast<NMHDR*>(lp));if(lp&&reinterpret_cast<NMHDR*>(lp)->hwndFrom==native_dpi_list)return native_dpi_notice(reinterpret_cast<NMHDR*>(lp));if(lp&&reinterpret_cast<NMHDR*>(lp)->hwndFrom==native_source_list)return native_source_notice(reinterpret_cast<NMHDR*>(lp));if(lp&&reinterpret_cast<NMHDR*>(lp)->hwndFrom==native_profile_list)return native_profile_notice(reinterpret_cast<NMHDR*>(lp));break;
        case WM_COMMAND:
            if(lp==0&&LOWORD(wp)==25751){auto selection=std::exchange(native_profile_pending,std::nullopt);if(selection&&native_profile_context_current()&&native_profile_model.current(*selection)){auto row=ListView_GetNextItem(native_profile_list,-1,LVNI_SELECTED);auto actual=row>=0?native_profile_model.select(static_cast<std::size_t>(row)):std::nullopt;if(actual&&actual->id==selection->id){if(native_profile_page=="data-projects"){try{const auto id=std::stoll(selection->id);if(!store||!store->project_name(id))throw std::runtime_error("Проект больше не найден");if(!store->readonly())store->set("selected-project",std::to_string(id));state().selected_project=id;}catch(...){build();throw;}}else if(native_profile_page=="data-reports"){state().selected=std::stoll(selection->id);}else if(native_profile_page=="tasks"){const auto found=std::find_if(history.begin(),history.end(),[&](const auto& r){return std::to_string(r.id)==selection->id;});if(found!=history.end())state().selected=found->id;else if(running){const auto r=snapshot();if(std::to_string(r.id)==selection->id)state().selected=r.id;}}native_profile_selection()=selection->id;build();reveal_explicit_native_profile_selection(*selection);}}return 0;}
            if(lp==0&&LOWORD(wp)==25741){if(root==1&&state().page=="routing-sources"&&source_catalog_first)build();return 0;}
            if(lp==0&&LOWORD(wp)==25721){auto id=std::exchange(native_dns_pending_id,std::string{});auto transport=std::exchange(native_dns_pending_transport,std::string{});if(root==1&&state().page=="tool:smartdns"&&dns_section==1&&!dns_running&&transport==dns_transport&&std::find(native_dns_ids.begin(),native_dns_ids.end(),id)!=native_dns_ids.end())choose_dns_matrix_provider(id,transport);return 0;}
            if(lp==0&&(LOWORD(wp)==25701||LOWORD(wp)==25702)){if(root==1&&state().page=="tool:keys"){if(LOWORD(wp)==25701)build();else{auto id=std::exchange(native_route_pending_edit,std::string{});if(id==design_route_selected)native_route_edit();}}return 0;}
            if(lp==0&&HIWORD(wp)==0&&LOWORD(wp)>=tray_open&&LOWORD(wp)<=tray_route_stop){tray_command(LOWORD(wp));return 0;}
            if(HIWORD(wp)==EN_SETFOCUS||HIWORD(wp)==BN_SETFOCUS)PostMessageW(hwnd,focus_message,reinterpret_cast<WPARAM>(reinterpret_cast<HWND>(lp)),0);
            if(HIWORD(wp)==EN_CHANGE&&!rebuilding&&root==1&&state().page=="tool:smartdns"&&dns_section==0&&LOWORD(wp)==extra_id)dns_edit_scope_changed();
            if(HIWORD(wp)==EN_CHANGE&&!rebuilding&&root==1&&state().page=="dns-custom"&&LOWORD(wp)==code_id)if(auto note=GetDlgItem(viewport,25466)){SetWindowTextW(note,L"Адрес изменён · текущий замер не подтверждён");InvalidateRect(note,nullptr,FALSE);}
            if(HIWORD(wp)==EN_CHANGE&&!rebuilding&&!browser_syncing_address&&root==1&&state().page=="browser"&&LOWORD(wp)==target_id)browser_address_dirty=true;
            if(HIWORD(wp)==EN_CHANGE&&!rebuilding&&state().page=="tool:satellite"&&(LOWORD(wp)==target_id||LOWORD(wp)==code_id||LOWORD(wp)==marker_id)&&dish_geometry){dish_geometry.reset();if(auto c=GetDlgItem(viewport,4641)){SetWindowTextW(c,L"Координаты изменены. Рассчитайте направление заново.");InvalidateRect(c,nullptr,FALSE);}if(auto c=GetDlgItem(viewport,4642))InvalidateRect(c,nullptr,FALSE);}
            if(HIWORD(wp)==EN_CHANGE&&!rebuilding&&state().page=="media-mask"&&!mask_busy&&(LOWORD(wp)==target_id||LOWORD(wp)==code_id||LOWORD(wp)==marker_id||LOWORD(wp)==extra_id)){
                clear_mask_plan(mask_plan);ownership_confirmed()=false;if(auto consent=GetDlgItem(viewport,consent_id))SendMessageW(consent,BM_SETCHECK,BST_UNCHECKED,0);if(auto ctl=GetDlgItem(viewport,4931))EnableWindow(ctl,FALSE);
                if(auto status=GetDlgItem(viewport,4932)){mask_note="Маска изменена. Подготовьте варианты заново.";SetWindowTextW(status,wide(mask_note).c_str());InvalidateRect(status,nullptr,FALSE);}
            }
            if(HIWORD(wp)==EN_CHANGE&&!rebuilding&&state().page=="tool:external"&&(LOWORD(wp)==target_id||LOWORD(wp)==code_id)){ownership_confirmed()=false;if(auto consent=GetDlgItem(viewport,consent_id))SendMessageW(consent,BM_SETCHECK,BST_UNCHECKED,0);}
            if(HIWORD(wp)==EN_CHANGE&&LOWORD(wp)==target_id&&!rebuilding&&state().page=="tool:blocking"){blocking_report_id=0;ownership_confirmed()=false;if(auto consent=GetDlgItem(viewport,consent_id))SendMessageW(consent,BM_SETCHECK,BST_UNCHECKED,0);for(int id=5420;id<=5429;++id)if(auto ctl=GetDlgItem(viewport,id)){SetWindowTextW(ctl,(id<5428&&id%2==0)?L"Не проверено":L"Нет измерений");DWORD_PTR d=0;if(GetWindowSubclass(ctl,skin_proc,1,&d))reinterpret_cast<Skin*>(d)->palette.text=palette.muted;InvalidateRect(ctl,nullptr,FALSE);}if(auto ctl=GetDlgItem(viewport,25269)){SetWindowTextW(ctl,L"Нет измерений");InvalidateRect(ctl,nullptr,FALSE);}for(int n=0;n<5;++n){if(auto val=GetDlgItem(viewport,25270+n)){SetWindowTextW(val,L"—");InvalidateRect(val,nullptr,FALSE);}if(auto bar=GetDlgItem(viewport,25280+n))ShowWindow(bar,SW_HIDE);}if(auto ctl=GetDlgItem(viewport,5419)){SetWindowTextW(ctl,L"Выполните проверку DNS → TCP → TLS → HTTP. Результат относится к текущей сети.");InvalidateRect(ctl,nullptr,FALSE);}}
            if(HIWORD(wp)==EN_CHANGE&&LOWORD(wp)==target_id&&!rebuilding&&(state().page=="probe"||state().page=="batch"||state().page=="seo"||state().page=="watch-editor")){ownership_confirmed()=false;if(auto consent=GetDlgItem(viewport,consent_id))SendMessageW(consent,BM_SETCHECK,BST_UNCHECKED,0);}
            if(HIWORD(wp)==BN_CLICKED)if(auto it=actions.find(LOWORD(wp));it!=actions.end()){auto action=it->second;action();return 0;}break;
        case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:case WM_CTLCOLORBTN:{
            auto dc=reinterpret_cast<HDC>(wp);SetTextColor(dc,RGB((palette.text>>16)&255,(palette.text>>8)&255,palette.text&255));
            SetBkColor(dc,RGB((palette.panel>>16)&255,(palette.panel>>8)&255,palette.panel&255));
            SetDCBrushColor(dc,RGB((palette.panel>>16)&255,(palette.panel>>8)&255,palette.panel&255));return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));}
        case focus_message:{auto control=reinterpret_cast<HWND>(wp);if(IsWindow(control)&&GetParent(control)==viewport){RECT bounds{},area{};GetWindowRect(control,&bounds);MapWindowPoints(nullptr,viewport,reinterpret_cast<POINT*>(&bounds),2);GetClientRect(viewport,&area);if(bounds.top<0)scroll(static_cast<int>(bounds.top/factor())-8);else if(bounds.bottom>area.bottom)scroll(static_cast<int>((bounds.bottom-area.bottom)/factor())+8);}return 0;}
        case WM_MOUSEWHEEL:scroll(-GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA*60);return 0;
        case WM_VSCROLL:{int code=LOWORD(wp);if(code==SB_THUMBTRACK||code==SB_THUMBPOSITION){SCROLLINFO s{sizeof(s),SIF_TRACKPOS};GetScrollInfo(hwnd,SB_VERT,&s);scroll(s.nTrackPos-state().scroll);}else if(code==SB_LINEUP||code==SB_LINEDOWN||code==SB_PAGEUP||code==SB_PAGEDOWN)scroll(code==SB_LINEUP?-40:code==SB_LINEDOWN?40:code==SB_PAGEUP?-240:240);else if(code==SB_TOP)scroll(-content_height);else if(code==SB_BOTTOM)scroll(content_height);paint_native_scrollbar();return 0;}
        case progress_message:checkpoint_batch();if((root==2||(root==1&&state().page=="report"))&&!progress_pending){progress_pending=SetTimer(hwnd,progress_timer,160,nullptr)!=0;}return 0;
        case watch_message:finish_watch();return 0;
        case done_message:finish();return 0;
        case tray_message:{
            const auto event=tray_v4?LOWORD(lp):static_cast<UINT>(lp);
            if(event==WM_LBUTTONUP||(tray_v4&&(event==NIN_SELECT||event==NIN_KEYSELECT))){
                const auto now=GetTickCount64();
                if(!last_tray_activation||now-last_tray_activation>=250){last_tray_activation=now;toggle_tray();}
            }
            if((tray_v4&&event==WM_CONTEXTMENU)||(!tray_v4&&event==WM_RBUTTONUP)){
                auto menu=CreatePopupMenu();AppendMenuW(menu,MF_STRING,tray_open,L"Открыть Контур");if(running)AppendMenuW(menu,MF_STRING,tray_stop,L"Остановить задачу");if(route_busy()||route_restore_wait.pending()||route_resume_wait.pending())AppendMenuW(menu,MF_STRING,tray_route_stop,route_busy()?L"Отключить маршрутизацию":L"Отменить восстановление");AppendMenuW(menu,MF_STRING,tray_exit,L"Выход");
                POINT p;GetCursorPos(&p);SetForegroundWindow(hwnd);int chosen=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,0,hwnd,nullptr);DestroyMenu(menu);PostMessageW(hwnd,WM_NULL,0,0);tray_command(chosen);
            }return 0;}
        case WM_QUERYENDSESSION:camera_privacy_leave();qr_leave();cancel();return TRUE;
        case WM_ENDSESSION:if(wp)shutdown();else {PostMessageW(hwnd,qr_refresh_message,0,0);PostMessageW(hwnd,camera_video_message,0,0);}return 0;
        case WM_CLOSE:
            invalidate_router_profile_operation();
            if(tray_registered&&close_to_tray){tray_restore_maximized=IsZoomed(hwnd);camera_privacy_leave();mask_leave();qr_leave();clear_survey();radio_leave();smb_leave();if(rdp_client)rdp_stop();if(console)console->stop();if(mqtt)mqtt->stop();if(vnc){vnc->control(false);vnc->stop();}ShowWindow(hwnd,SW_HIDE);return 0;}
            shutdown();return 0;
        case WM_DESTROY:camera_privacy_leave();if(native_dns_images){if(native_dns_list)ListView_SetImageList(native_dns_list,nullptr,LVSIL_SMALL);ImageList_Destroy(native_dns_images);native_dns_images=nullptr;}PostQuitMessage(0);return 0;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
};
LRESULT CALLBACK window_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto* app=reinterpret_cast<App*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE){app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);app->hwnd=hwnd;SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));}
    if(app)try{return app->message(msg,wp,lp);}catch(const std::exception& e){app->rebuilding=false;app->creating_caption=false;MessageBoxW(hwnd,wide(e.what()).c_str(),L"Контур · действие не выполнено",MB_ICONERROR);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
LRESULT CALLBACK viewport_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_NCCREATE){auto* app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));}
    auto* app=reinterpret_cast<App*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(app&&msg==WM_PAINT){app->viewport_background.paint(hwnd);return 0;}
    if(app&&msg==WM_SIZE){if(app->viewport_background.target)app->viewport_background.target->Resize(D2D1::SizeU(LOWORD(lp),HIWORD(lp)));InvalidateRect(hwnd,nullptr,FALSE);}
    if(msg==WM_HSCROLL||msg==focus_message||msg==WM_NOTIFY||msg==WM_COMMAND||msg==WM_CTLCOLORSTATIC||msg==WM_CTLCOLOREDIT||msg==WM_CTLCOLORBTN||msg==WM_MOUSEWHEEL)return SendMessageW(GetParent(hwnd),msg,wp,lp);
    if(msg==WM_ERASEBKGND)return 1;
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int run_ui(HINSTANCE instance,int show,const std::filesystem::path& directory) {
    auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(initialized))return 2;
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_BAR_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&controls);
    if(FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,&factory))||
       FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),reinterpret_cast<IUnknown**>(&writer)))) {
        MessageBoxW(nullptr,L"Direct2D / DirectWrite недоступны.",L"Контур",MB_ICONERROR);release(factory);CoUninitialize();return 2;
    }
    int code=0;
    try {
        App app(instance,directory);
        WNDCLASSEXW wc{sizeof(wc)};wc.lpfnWndProc=window_proc;wc.hInstance=instance;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(contour_icon));if(!wc.hIcon)wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);wc.lpszClassName=L"ContourScopeProWindow";RegisterClassExW(&wc);
        wc.lpfnWndProc=viewport_proc;wc.lpszClassName=L"ContourViewport";RegisterClassExW(&wc);
        auto hwnd=CreateWindowExW(0,L"ContourScopeProWindow",L"Contour Scope Pro 0.1.5-dev (Windows)",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN|WS_VSCROLL,CW_USEDEFAULT,CW_USEDEFAULT,660,520,nullptr,nullptr,instance,&app);
        if(!hwnd)throw std::runtime_error("Window creation failed");
        // Explicit tray launch creates a hidden non-WS_VISIBLE window and never calls ShowWindow until the user opens it.
        if(show!=SW_HIDE||!app.tray_registered){const int initial=show==SW_HIDE?SW_SHOWNORMAL:(app.tray_restore_maximized&&show!=SW_SHOWMINIMIZED&&show!=SW_MINIMIZE?SW_MAXIMIZE:show);ShowWindow(hwnd,initial);UpdateWindow(hwnd);}SetTimer(hwnd,restore_timer,1500,nullptr);
        MSG msg{};
        while(GetMessageW(&msg,nullptr,0,0)>0) {
            if(msg.message==WM_KEYDOWN) {
                if(GetKeyState(VK_CONTROL)<0&&msg.wParam>='1'&&msg.wParam<='4'){app.navigate(static_cast<int>(msg.wParam-'1'));continue;}
                if(GetKeyState(VK_CONTROL)<0&&msg.wParam=='K'){if(app.input)SetFocus(app.input);continue;}
                if(msg.wParam==VK_ESCAPE&&!app.state().page.empty()){app.back();continue;}
                if(msg.wParam==VK_RETURN&&app.input&&GetFocus()==app.input) {
                    try{if(app.root==0)app.input_open();else if(app.root==1&&app.state().page.empty()){app.capture();app.build();}}
                    catch(const std::exception& e){MessageBoxW(hwnd,wide(e.what()).c_str(),L"Контур",MB_ICONERROR);}continue;
                }
                if((msg.wParam==VK_LEFT||msg.wParam==VK_RIGHT)&&GetDlgCtrlID(GetFocus())>=100&&GetDlgCtrlID(GetFocus())<=103) {
                    int tab=(GetDlgCtrlID(GetFocus())-100+(msg.wParam==VK_RIGHT?1:3))%4;app.navigate(tab);SetFocus(GetDlgItem(hwnd,100+tab));continue;
                }
            }
            if(!IsDialogMessageW(hwnd,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        }
        for(auto c:app.widgets)if(IsWindow(c))DestroyWindow(c);app.widgets.clear();
    }catch(const std::exception& e){MessageBoxW(nullptr,wide(e.what()).c_str(),L"Контур · ошибка запуска",MB_ICONERROR);code=2;}
    release(writer);release(factory);CoUninitialize();return code;
}
}
