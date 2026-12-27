#include "contour/device_xml_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <objbase.h>
#include <objidl.h>
#include <xmllite.h>
#include <algorithm>
#include <stdexcept>
namespace contour {
namespace {
template<class T>struct Com{T* p=nullptr;~Com(){if(p)p->Release();}};
void check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Некорректный XML устройства");}
template<class F>std::string xml_text(F getter,std::size_t limit){
    const wchar_t* v=nullptr;UINT n=0;check(getter(&v,&n));if(n>limit)throw std::runtime_error("XML устройства: поле превышает предел");
    return n?utf8(std::wstring(v,n)):std::string{};
}
std::string name(IXmlReader* r){return xml_text([&](auto v,auto n){return r->GetLocalName(v,n);},256);}
std::string ns(IXmlReader* r){return xml_text([&](auto v,auto n){return r->GetNamespaceUri(v,n);},1024);}
std::string value(IXmlReader* r,std::size_t cap){return xml_text([&](auto v,auto n){return r->GetValue(v,n);},cap);}
}
DeviceXml DeviceXml::parse(std::string_view xml,std::size_t max_bytes){
    if(xml.empty()||xml.size()>max_bytes||max_bytes>2*1024*1024)throw std::runtime_error("XML устройства: превышен предел");
    Com<IStream> stream;check(CreateStreamOnHGlobal(nullptr,TRUE,&stream.p));ULONG written=0;
    check(stream.p->Write(xml.data(),static_cast<ULONG>(xml.size()),&written));if(written!=xml.size())throw std::runtime_error("Неполный XML");
    LARGE_INTEGER zero{};check(stream.p->Seek(zero,STREAM_SEEK_SET,nullptr));
    Com<IXmlReader> rd;check(CreateXmlReader(__uuidof(IXmlReader),reinterpret_cast<void**>(&rd.p),nullptr));
    check(rd.p->SetProperty(XmlReaderProperty_DtdProcessing,DtdProcessing_Prohibit));check(rd.p->SetProperty(XmlReaderProperty_MaxElementDepth,32));check(rd.p->SetInput(stream.p));
    DeviceXml result;std::vector<std::size_t> stack;std::size_t text_bytes=0;XmlNodeType kind{};HRESULT hr;
    while((hr=rd.p->Read(&kind))==S_OK){
        if(kind==XmlNodeType_Element){
            if(result.nodes_.size()>=8192||stack.size()>=32)throw std::runtime_error("XML устройства: слишком много элементов");
            if(stack.empty()&&!result.nodes_.empty())throw std::runtime_error("XML устройства: несколько корней");
            auto idx=result.nodes_.size();DeviceXmlNode n;n.name=name(rd.p);n.ns=ns(rd.p);bool empty=rd.p->IsEmptyElement()!=FALSE;
            UINT attrs=0;check(rd.p->GetAttributeCount(&attrs));if(attrs>32)throw std::runtime_error("XML устройства: слишком много атрибутов");
            if(attrs){
                auto a=rd.p->MoveToFirstAttribute();while(a==S_OK){
                    DeviceXmlAttribute x{ns(rd.p),name(rd.p),value(rd.p,4096)};
                    text_bytes+=x.value.size();if(text_bytes>max_bytes)throw std::runtime_error("XML устройства: слишком много текста");
                    n.attributes.push_back(std::move(x));a=rd.p->MoveToNextAttribute();
                }check(a);check(rd.p->MoveToElement());
            }
            result.nodes_.push_back(std::move(n));
            if(!stack.empty())result.nodes_[stack.back()].children.push_back(idx);
            if(!empty)stack.push_back(idx);
        }else if(kind==XmlNodeType_EndElement){
            if(stack.empty()||result.nodes_[stack.back()].name!=name(rd.p)||result.nodes_[stack.back()].ns!=ns(rd.p))throw std::runtime_error("XML устройства: неверный закрывающий тег");stack.pop_back();
        }else if(kind==XmlNodeType_Text||kind==XmlNodeType_CDATA||kind==XmlNodeType_Whitespace){
            if(!stack.empty()){auto v=value(rd.p,max_bytes);text_bytes+=v.size();if(text_bytes>max_bytes)throw std::runtime_error("XML устройства: слишком много текста");result.nodes_[stack.back()].text+=v;}
        }else if(kind==XmlNodeType_DocumentType)throw std::runtime_error("DTD и внешние сущности запрещены");
    }
    check(hr);if(hr!=S_FALSE||!stack.empty()||result.nodes_.empty())throw std::runtime_error("XML устройства не завершён");return result;
}
const DeviceXmlNode* DeviceXml::child(const DeviceXmlNode& parent,std::string_view ns,std::string_view name)const{
    const DeviceXmlNode* result=nullptr;for(auto idx:parent.children){auto& n=node(idx);if(n.ns==ns&&n.name==name){if(result)throw std::runtime_error("XML устройства: неоднозначное поле");result=&n;}}return result;
}
const DeviceXmlNode* DeviceXml::child_schema(const DeviceXmlNode& parent,std::string_view ns,std::string_view name)const{
    const DeviceXmlNode* result=nullptr;for(auto idx:parent.children){auto& n=node(idx);if((n.ns==ns||n.ns.empty())&&n.name==name){if(result)throw std::runtime_error("XML устройства: неоднозначное поле");result=&n;}}return result;
}
std::optional<std::string> DeviceXml::attribute(const DeviceXmlNode& n,std::string_view ns,std::string_view name)const{
    std::optional<std::string> result;for(auto& a:n.attributes)if(a.ns==ns&&a.name==name){if(result)throw std::runtime_error("XML устройства: неоднозначный атрибут");result=a.value;}return result;
}
}
