#include "contour/sitemap_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <objbase.h>
#include <objidl.h>
#include <xmllite.h>
#include <stdexcept>
namespace contour {
namespace {
template<class T>struct Com{T* p{};~Com(){if(p)p->Release();}Com()=default;Com(const Com&)=delete;};
void require(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Некорректный XML Sitemap");}
std::wstring_view local(IXmlReader* r){const wchar_t* p=nullptr;UINT n=0;require(r->GetLocalName(&p,&n));return {p,n};}
}
SitemapDocument parse_sitemap_xml(const std::string& xml){
    if(xml.empty()||xml.size()>2*1024*1024)throw std::invalid_argument("Sitemap: предел 2 МБ");
    Com<IStream> stream;require(CreateStreamOnHGlobal(nullptr,TRUE,&stream.p));ULONG written=0;require(stream.p->Write(xml.data(),static_cast<ULONG>(xml.size()),&written));if(written!=xml.size())throw std::runtime_error("Sitemap: неполный поток");LARGE_INTEGER zero{};require(stream.p->Seek(zero,STREAM_SEEK_SET,nullptr));
    Com<IXmlReader> reader;require(CreateXmlReader(__uuidof(IXmlReader),reinterpret_cast<void**>(&reader.p),nullptr));require(reader.p->SetProperty(XmlReaderProperty_DtdProcessing,DtdProcessing_Prohibit));require(reader.p->SetProperty(XmlReaderProperty_MaxElementDepth,12));require(reader.p->SetInput(stream.p));
    SitemapDocument out;bool root=false,entry=false,loc=false;std::string text;XmlNodeType type{};HRESULT hr=S_OK;
    auto finish_loc=[&]{if(!loc)return;loc=false;auto url=trim(text);if(!url.empty()&&url.size()<=2048&&out.locations.size()<1000)out.locations.push_back(std::move(url));text.clear();};
    while((hr=reader.p->Read(&type))==S_OK){UINT depth=0;require(reader.p->GetDepth(&depth));
        if(type==XmlNodeType_Element){auto name=local(reader.p);
            if(depth==0){if(root||(name!=L"urlset"&&name!=L"sitemapindex"))throw std::invalid_argument("Sitemap: неверный корень");root=true;out.index=name==L"sitemapindex";}
            else if(depth==1){entry=name==(out.index?L"sitemap":L"url")&&!reader.p->IsEmptyElement();}
            else if(entry&&depth==2&&name==L"loc"&&!reader.p->IsEmptyElement()){loc=true;text.clear();}
        }else if(type==XmlNodeType_EndElement){
            if(depth==3&&loc&&local(reader.p)==L"loc")finish_loc();
            if(depth==2){entry=false;loc=false;text.clear();}
        }else if(entry&&loc&&depth==3&&(type==XmlNodeType_Text||type==XmlNodeType_CDATA||type==XmlNodeType_Whitespace)){
            const wchar_t* p=nullptr;UINT n=0;require(reader.p->GetValue(&p,&n));if(n>2048||text.size()>2048)throw std::invalid_argument("Sitemap: слишком длинный loc");text+=utf8(std::wstring(p,n));if(text.size()>2048)throw std::invalid_argument("Sitemap: слишком длинный loc");
        }
    }
    require(hr);if(!root||entry||loc)throw std::invalid_argument("Sitemap: XML не завершён");return out;
}
}
