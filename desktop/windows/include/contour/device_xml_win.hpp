#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <optional>
namespace contour {
struct DeviceXmlAttribute {std::string ns,name,value;};
struct DeviceXmlNode {std::string ns,name,text;std::vector<DeviceXmlAttribute> attributes;std::vector<std::size_t> children;};
class DeviceXml {
    std::vector<DeviceXmlNode> nodes_;
public:
    static DeviceXml parse(std::string_view xml,std::size_t max_bytes=2*1024*1024);
    const DeviceXmlNode& root()const{return nodes_.at(0);}
    const DeviceXmlNode& node(std::size_t n)const{return nodes_.at(n);}
    const DeviceXmlNode* child(const DeviceXmlNode&,std::string_view ns,std::string_view name)const;
    const DeviceXmlNode* child_schema(const DeviceXmlNode&,std::string_view ns,std::string_view name)const;
    std::optional<std::string> attribute(const DeviceXmlNode&,std::string_view ns,std::string_view name)const;
};
}
