#include "contour/dish_catalog.hpp"
#include "contour/device_xml_win.hpp"
#include <charconv>
#include <stdexcept>
#include <set>
namespace contour {
namespace{
template<class T>T num(const std::optional<std::string>& v){if(!v||v->empty())throw std::invalid_argument("DVB XML: поле отсутствует");T n{};auto [p,e]=std::from_chars(v->data(),v->data()+v->size(),n);if(e!=std::errc{}||p!=v->data()+v->size())throw std::invalid_argument("DVB XML: неверное число");return n;}
}
DishCatalog parse_dish_xml(std::string_view input){
    auto d=DeviceXml::parse(input,2*1024*1024);auto& root=d.root();if(root.name!="satellites"||!root.ns.empty())throw std::invalid_argument("Нужен satellites.xml");DishCatalog out;std::set<std::string> seen;
    auto add=[&](DishEntry row){auto key=row.name+"|"+std::to_string(row.orbital)+"|"+row.tuning;if(seen.insert(key).second)out.rows.push_back(std::move(row));else ++out.skipped;};
    for(auto si:root.children){auto& sat=d.node(si);if(sat.name!="sat"||!sat.ns.empty())continue;
        try{
            auto name=d.attribute(sat,"","name");auto pos=num<int>(d.attribute(sat,"","position"));if(!name||name->empty()||name->size()>256||pos< -1800||pos>1800)throw std::invalid_argument("DVB XML: неверный спутник");
            auto orbit=pos/10.;add({*name,orbit});
            for(auto ti:sat.children){auto& tp=d.node(ti);if(tp.name!="transponder"||!tp.ns.empty())continue;
                try{auto f=num<unsigned>(d.attribute(tp,"","frequency")),r=num<unsigned>(d.attribute(tp,"","symbol_rate")),p=num<unsigned>(d.attribute(tp,"","polarization"));add({*name,orbit,"","",dish_tuning(f,r,p)});}
                catch(const std::invalid_argument&){++out.skipped;}
            }
        }catch(const std::invalid_argument&){++out.skipped;}
    }if(out.rows.empty())throw std::invalid_argument("В satellites.xml нет корректных позиций");return out;
}
}
