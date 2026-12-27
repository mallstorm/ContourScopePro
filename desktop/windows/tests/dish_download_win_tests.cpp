#include "contour/dish_download_win.hpp"
#include <iostream>
#include <stdexcept>
int main(int argc,char** argv){if(argc!=3)return 2;try{
 auto port=static_cast<unsigned short>(std::stoi(argv[1]));bool reject=std::string_view(argv[2])=="reject";
 if(reject){try{(void)contour::download_dish_catalog_fixture(port);}catch(const std::exception&){std::cout<<"PASS refused invalid HTTPS catalog\n";return 0;}throw std::runtime_error("Invalid source accepted");}
 auto result=contour::download_dish_catalog_fixture(port);if(result.rows.size()!=1||result.rows[0].channel!="Owned DVB fixture"||result.rows[0].orbital!=36)throw std::runtime_error("Downloaded metadata mismatch");
 std::stop_source stop;stop.request_stop();bool cancelled=false;try{(void)contour::download_dish_catalog_fixture(port,stop.get_token());}catch(...){cancelled=true;}if(!cancelled)throw std::runtime_error("Cancel not observed");
 std::cout<<"PASS real WinHTTP TLS owned DVB metadata download + cancellation\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
