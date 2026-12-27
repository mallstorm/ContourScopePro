#include "contour/device_links.hpp"
#include <cstdlib>
#include <iostream>
using namespace contour;
unsigned count=0;
void require(bool ok,const char* name){if(!ok){std::cerr<<"FAIL "<<name<<"\n";std::exit(1);}++count;}
template<class F>void reject(F f,const char* name){try{f();}catch(const std::invalid_argument&){++count;return;}require(false,name);}
int main(){
 auto base=local_device_url("http://192.168.1.2:8200/root/device.xml");require(base.origin()=="http://192.168.1.2:8200"&&base.target=="/root/device.xml","canonical LAN URL");
 require(related_device_url(base,"../ctl").string()=="http://192.168.1.2:8200/ctl","relative control");
 require(related_device_url(base,"http://192.168.1.2:9000/media?a=1").port==9000,"same host alternate port");
 require(related_device_url(base,"https://192.168.1.2/a").secure(),"upgrade");
 reject([&]{related_device_url(local_device_url("https://127.0.0.1/a"),"http://127.0.0.1/b");},"downgrade");
 reject([&]{related_device_url(base,"http://192.168.1.3/control");},"cross host");
 reject([&]{related_device_url(base,"//192.168.1.2/control");},"scheme-relative");
 reject([&]{local_device_url("http://010.1.2.3/");},"ambiguous IP");
 reject([&]{local_device_url("http://8.8.8.8/");},"public");
 reject([&]{local_device_url("http://user@192.168.1.2/");},"credentials");
 reject([&]{local_device_url("http://192.168.1.2/a/%2e%2e/b");},"encoded traversal");
 reject([&]{local_device_url("http://192.168.1.2/a%2fb");},"encoded separator");
 reject([&]{related_device_url(base,"../../../x");},"root escape");
 reject([&]{related_device_url(DeviceUrl{"http","127.0.0.1/forged","/",80},"/ctl");},"forged base struct");
 reject([&]{local_device_url("http://127.0.0.1/a%0d%0a");},"encoded CRLF");
 require(content_directory_service("urn:schemas-upnp-org:service:ContentDirectory:4")&&!content_directory_service("urn:schemas-upnp-org:service:ContentDirectory:8"),"service versions");
 auto body=dlna_browse_xml("urn:schemas-upnp-org:service:ContentDirectory:2","x<&",100,50);require(body.find("x&lt;&amp;")!=std::string::npos&&body.find("<StartingIndex>100</StartingIndex>")!=std::string::npos,"escaped object and pagination");
 reject([]{dlna_browse_xml("evil","0",0,100);},"invalid service");
 reject([]{dlna_browse_xml("urn:schemas-upnp-org:service:ContentDirectory:1","0",0,0);},"unbounded browse");
 std::string packet="HTTP/1.1 200 OK\r\nLOCATION: http://192.168.1.2:8200/desc.xml\r\nST: urn:schemas-upnp-org:service:ContentDirectory:1\r\nUSN: uuid:test\r\nSERVER: fixture\r\n\r\n";
 auto a=parse_ssdp_response(packet,"192.168.1.2");require(a&&a->location.port==8200&&a->server=="fixture","valid SSDP");require(!parse_ssdp_response(packet,"192.168.1.3"),"sender mismatch");
 require(!parse_ssdp_response("HTTP/1.1 200 OK\r\nLOCATION: http://127.0.0.1/\r\nLOCATION: http://127.0.0.1/a\r\nST: upnp:rootdevice\r\nUSN: x\r\n\r\n","127.0.0.1"),"duplicate location");
 require(!parse_ssdp_response(packet+"evil","192.168.1.2"),"trailing content");
 for(unsigned i=0;i<4096;++i){std::string malformed(20,static_cast<char>(i));parse_ssdp_response(malformed,"127.0.0.1");}
 std::cout<<count<<" device URL/SSDP/Browse checks +4096 malformed cases passed\n";
}
