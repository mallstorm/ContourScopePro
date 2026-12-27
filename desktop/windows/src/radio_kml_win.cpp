#include "contour/radio_kml_win.hpp"
#include "contour/device_xml_win.hpp"
#include <charconv>
#include <cmath>
#include <stdexcept>
namespace contour {
namespace {
constexpr std::string_view kml="http://www.opengis.net/kml/2.2";
std::string_view trim(std::string_view v){while(!v.empty()&&(v.front()==' '||v.front()=='\r'||v.front()=='\n'||v.front()=='\t'))v.remove_prefix(1);while(!v.empty()&&(v.back()==' '||v.back()=='\r'||v.back()=='\n'||v.back()=='\t'))v.remove_suffix(1);return v;}
double coordinate(std::string_view v){v=trim(v);double n=0;auto [p,e]=std::from_chars(v.data(),v.data()+v.size(),n);if(e!=std::errc{}||p!=v.data()+v.size()||!std::isfinite(n))throw std::invalid_argument("Неверная координата KML");return n;}
const DeviceXmlNode& one(const DeviceXml& d,const DeviceXmlNode& parent,std::string_view name){auto p=d.child(parent,kml,name);if(!p)throw std::invalid_argument("Отсутствует поле KML");return *p;}
}
RadioImport<SurveySample> parse_android_survey_kml(std::string_view xml){
    auto d=DeviceXml::parse(xml,2*1024*1024);auto& root=d.root();if(root.ns!=kml||root.name!="kml")throw std::invalid_argument("Нужен KML 2.2 из экспорта ContourScope");
    auto& doc=one(d,root,"Document");RadioImport<SurveySample> out;
    for(auto idx:doc.children){auto& placemark=d.node(idx);if(placemark.ns!=kml||placemark.name!="Placemark")continue;
        try{
            SurveySample x;auto coords=trim(one(d,one(d,placemark,"Point"),"coordinates").text);auto sep=coords.find(',');if(sep==std::string_view::npos||coords.find(',',sep+1)!=std::string_view::npos)throw std::invalid_argument("Неверная точка KML");
            auto lon=coordinate(coords.substr(0,sep)),lat=coordinate(coords.substr(sep+1));if(lon< -180||lon>180||lat< -90||lat>90)throw std::invalid_argument("Координаты вне диапазона");
            x.point=RadioPoint{lat,lon};x.time=android_survey_timestamp(trim(one(d,one(d,placemark,"TimeStamp"),"when").text));x.rat="KML";
            if(auto n=d.child(placemark,kml,"name")){
                auto name=trim(n->text);if(name.size()>512)throw std::invalid_argument("Длинное имя KML");
                constexpr std::string_view sep=" · ";auto tail=name.rfind(sep);if(tail!=std::string_view::npos&&name.ends_with(" dBm")){
                    auto val=trim(name.substr(tail+sep.size(),name.size()-tail-sep.size()-4));int dbm=0;auto [end,ec]=std::from_chars(val.data(),val.data()+val.size(),dbm);if(ec==std::errc{}&&end==val.data()+val.size()&&dbm>=-180&&dbm<=-1){x.dbm=dbm;name=name.substr(0,tail);}
                }
                auto part=name.rfind(sep);if(part!=std::string_view::npos){auto rat=name.substr(part+sep.size());if(rat=="LTE"||rat=="NR"||rat=="GSM"||rat=="WCDMA"||rat=="TD-SCDMA"||rat=="CDMA"||rat=="Wi-Fi"){x.rat=rat;auto sim=name.substr(0,part);if(sim.size()<=256){x.sim=sim;for(auto& c:x.sim)if(static_cast<unsigned char>(c)<32||c==127)c=' ';}}}
                // KML does not provide authoritative cell identifiers or serving flag.
            }
            out.rows.push_back(std::move(x));
        }catch(const std::invalid_argument&){++out.skipped;}
    }if(out.rows.empty())throw std::invalid_argument("В KML нет корректных точек ContourScope");return out;
}
}
