#include "contour/runtime_intent.hpp"
#include <iostream>
using namespace contour;
int main(){try{
    auto check=[](bool value){if(!value)throw std::runtime_error("Runtime intent regression");};
    RuntimeIntent state;check(!state.start_dpi()&&!state.start_routing(false));
    state.user_dpi(true);state.user_routing(true);check(state.start_dpi()&&state.start_routing(false)&&!state.start_routing(true));
    state.restore=false;check(!state.start_dpi()&&!state.start_routing(false)&&state.dpi&&state.routing);
    state.restore=true;state.user_dpi(false);check(!state.start_dpi()&&state.start_routing(false));state.user_routing(false);check(!state.start_routing(false));
    check(startup_command(L"D:\\Portable Apps\\Contour.exe",L"D:\\Portable Apps\\Data")==L"\"D:\\Portable Apps\\Contour.exe\" --tray --data-dir \"D:\\Portable Apps\\Data\"");
    check(quote_windows_arg(L"D:\\Data\\")==L"\"D:\\Data\\\\\"");
    bool rejected=false;try{(void)startup_command(std::wstring(260,L'x'),L"D:\\Data");}catch(...){rejected=true;}check(rejected);
    std::cout<<"PASS independent manual intent, recovery guard, opt-in startup command quoting\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
