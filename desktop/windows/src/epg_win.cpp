#include "contour/epg_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <objbase.h>
#include <objidl.h>
#include <xmllite.h>
#include <algorithm>
#include <stdexcept>
namespace contour {
namespace {
template<class T>struct Com{T* p{};~Com(){if(p)p->Release();}Com()=default;Com(const Com&)=delete;};
void checked(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Некорректный XMLTV");}
std::wstring_view name(IXmlReader* reader){const wchar_t* p=nullptr;UINT n=0;checked(reader->GetLocalName(&p,&n));return {p,n};}
std::string value(IXmlReader* reader,std::size_t limit){const wchar_t* p=nullptr;UINT n=0;checked(reader->GetValue(&p,&n));if(n>limit)throw std::runtime_error("Слишком длинное поле XMLTV");return utf8(std::wstring(p,n));}
std::string attr(IXmlReader* reader,const wchar_t* key){auto hr=reader->MoveToAttributeByName(key,nullptr);if(hr==S_FALSE)return {};checked(hr);auto s=value(reader,512);checked(reader->MoveToElement());return s;}
}
Guide parse_xmltv(const std::string& xml){
    if(xml.empty()||xml.size()>4*1024*1024)throw std::invalid_argument("XMLTV: предел 4 МБ");
    Com<IStream> stream;checked(CreateStreamOnHGlobal(nullptr,TRUE,&stream.p));ULONG written=0;checked(stream.p->Write(xml.data(),static_cast<ULONG>(xml.size()),&written));if(written!=xml.size())throw std::runtime_error("XMLTV: чтение не завершено");LARGE_INTEGER zero{};checked(stream.p->Seek(zero,STREAM_SEEK_SET,nullptr));
    Com<IXmlReader> reader;checked(CreateXmlReader(__uuidof(IXmlReader),reinterpret_cast<void**>(&reader.p),nullptr));checked(reader.p->SetProperty(XmlReaderProperty_DtdProcessing,DtdProcessing_Prohibit));checked(reader.p->SetProperty(XmlReaderProperty_MaxElementDepth,16));checked(reader.p->SetInput(stream.p));
    Guide guide;XmlNodeType type{};HRESULT hr=S_OK;bool root=false,active=false,valid=false,title=false;TvProgram item;
    auto finish=[&]{if(!active)return;active=false;title=false;for(auto& ch:item.title)if(ch=='\r'||ch=='\n'||ch=='\t')ch=' ';item.title=trim(item.title);if(valid){try{item=tv_program_from_json(tv_program_json(item));}catch(...){valid=false;}}if(valid&&!item.title.empty()){if(guide.programs.size()>=15000)throw std::runtime_error("XMLTV: предел 15000 передач");guide.programs.push_back(std::move(item));}else ++guide.skipped;item={};};
    while((hr=reader.p->Read(&type))==S_OK){
        UINT depth=0;checked(reader.p->GetDepth(&depth));if(type==XmlNodeType_Element){
            auto local=name(reader.p);
            if(depth==0){if(root||local!=L"tv")throw std::invalid_argument("XMLTV: нужен корень tv");root=true;}
            else if(depth==1&&local==L"programme"){
                if(active)finish();active=true;valid=false;item={};
                try{item.channel=attr(reader.p,L"channel");item.start=xmltv_time(attr(reader.p,L"start"));item.end=xmltv_time(attr(reader.p,L"stop"));valid=!item.channel.empty()&&item.channel.size()<=240&&item.end>item.start&&item.end-item.start<=7*86400;}catch(...){valid=false;}
                if(reader.p->IsEmptyElement())finish();
            }else if(active&&depth==2&&local==L"title"&&item.title.empty()){title=!reader.p->IsEmptyElement();}
        }else if(type==XmlNodeType_EndElement){
            // XmlLite reports EndElement depth BEFORE consuming the end tag.
            if(depth==3&&name(reader.p)==L"title")title=false;
            if(depth==2&&name(reader.p)==L"programme")finish();
        }else if(active&&title&&depth==3&&(type==XmlNodeType_Text||type==XmlNodeType_CDATA||type==XmlNodeType_Whitespace)){
            auto s=value(reader.p,512);if(item.title.size()+s.size()>512)valid=false;else item.title+=s;
        }
    }
    checked(hr);if(!root||active||guide.programs.empty())throw std::invalid_argument("XMLTV: нет передач с корректным временем и названием");
    return guide;
}
}
