#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include "contour/qr_scan_win.hpp"
#include <ReadBarcode.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
namespace contour {
namespace {
template<class T>struct Com {T* p=nullptr;~Com(){if(p)p->Release();}T** put(){return &p;}T* operator->()const{return p;}};
struct File {HANDLE handle=INVALID_HANDLE_VALUE;~File(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}};
struct Apartment {HRESULT status=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~Apartment(){if(SUCCEEDED(status))CoUninitialize();}};
struct Wipe {std::vector<std::uint8_t>& bytes;~Wipe(){if(!bytes.empty())SecureZeroMemory(bytes.data(),bytes.size());}};
struct WipeText {std::string& text;~WipeText(){if(!text.empty())SecureZeroMemory(text.data(),text.size());}};
void require(HRESULT hr,const char* note){if(FAILED(hr))throw std::runtime_error(note);}
void stopped(std::stop_token token){if(token.stop_requested())throw std::runtime_error("Распознавание отменено");}
bool text_ok(const std::string& value){
    if(value.empty()||value.size()>16384)return false;
    if(std::any_of(value.begin(),value.end(),[](unsigned char c){return c==0x7f||(c<32&&c!='\r'&&c!='\n'&&c!='\t');}))return false;
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(value.size()),nullptr,0)>0;
}
}
void clear_qr_result(QrScanResult& result)noexcept{
    for(auto& hit:result.hits)if(!hit.text.empty())SecureZeroMemory(hit.text.data(),hit.text.size());
    result.hits.clear();result.skipped=0;
}
QrScanResult scan_qr_image(const std::filesystem::path& path,std::stop_token stop){
    stopped(stop);constexpr size_t encoded_limit=16*1024*1024,pixel_limit=16*1024*1024;
    if(!path.is_absolute()||path.root_name().native().size()!=2)throw std::runtime_error("Выберите локальный файл PNG, JPEG или BMP");
    const auto drive=GetDriveTypeW(path.root_path().c_str());
    if(drive!=DRIVE_FIXED&&drive!=DRIVE_REMOVABLE&&drive!=DRIVE_CDROM&&drive!=DRIVE_RAMDISK)throw std::runtime_error("Выберите файл на локальном диске");
    File file;file.handle=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    BY_HANDLE_FILE_INFORMATION before{};if(file.handle==INVALID_HANDLE_VALUE||GetFileType(file.handle)!=FILE_TYPE_DISK||!GetFileInformationByHandle(file.handle,&before)||
        (before.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||before.nFileSizeHigh||before.nFileSizeLow<8||before.nFileSizeLow>encoded_limit)throw std::runtime_error("Файл недоступен, не является обычным изображением или больше 16 МБ");
    std::vector<std::uint8_t> bytes(before.nFileSizeLow);Wipe wipe_bytes{bytes};
    for(size_t offset=0;offset<bytes.size();){stopped(stop);DWORD count=0,want=static_cast<DWORD>(std::min<size_t>(bytes.size()-offset,65536));
        if(!ReadFile(file.handle,bytes.data()+offset,want,&count,nullptr)||!count||count>want)throw std::runtime_error("Не удалось прочитать изображение");offset+=count;}
    BY_HANDLE_FILE_INFORMATION after{};if(!GetFileInformationByHandle(file.handle,&after)||after.dwVolumeSerialNumber!=before.dwVolumeSerialNumber||
        after.nFileIndexHigh!=before.nFileIndexHigh||after.nFileIndexLow!=before.nFileIndexLow||after.nFileSizeHigh!=before.nFileSizeHigh||after.nFileSizeLow!=before.nFileSizeLow||
        CompareFileTime(&after.ftLastWriteTime,&before.ftLastWriteTime)!=0||(after.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))throw std::runtime_error("Изображение изменилось во время чтения");
    stopped(stop);
    const CLSID* decoder_id=nullptr;
    constexpr std::array<std::uint8_t,8> png={137,80,78,71,13,10,26,10};
    if(std::equal(png.begin(),png.end(),bytes.begin()))decoder_id=&CLSID_WICPngDecoder;
    else if(bytes[0]==0xff&&bytes[1]==0xd8&&bytes[2]==0xff)decoder_id=&CLSID_WICJpegDecoder;
    else if(bytes[0]=='B'&&bytes[1]=='M')decoder_id=&CLSID_WICBmpDecoder;
    if(!decoder_id)throw std::runtime_error("Поддерживаются только файлы PNG, JPEG и BMP");
    Apartment apartment;if(FAILED(apartment.status)&&apartment.status!=RPC_E_CHANGED_MODE)throw std::runtime_error("Windows Imaging Component недоступен");
    Com<IWICImagingFactory> factory;require(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(factory.put())),"Windows Imaging Component недоступен");
    Com<IWICStream> stream;require(factory->CreateStream(stream.put()),"Не удалось создать поток изображения");
    require(stream->InitializeFromMemory(bytes.data(),static_cast<DWORD>(bytes.size())),"Не удалось открыть поток изображения");
    // Use only the named Windows inbox decoder for the checked signature.
    Com<IWICBitmapDecoder> decoder;require(CoCreateInstance(*decoder_id,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(decoder.put())),"Декодер изображения недоступен");
    require(decoder->Initialize(stream.p,WICDecodeMetadataCacheOnDemand),"Повреждённое изображение");
    UINT frames=0;require(decoder->GetFrameCount(&frames),"Не читаются кадры изображения");if(frames!=1)throw std::runtime_error("Выберите одиночное изображение");
    Com<IWICBitmapFrameDecode> frame;require(decoder->GetFrame(0,frame.put()),"Не читается первый кадр");
    UINT width=0,height=0;require(frame->GetSize(&width,&height),"Не читается размер изображения");
    if(!width||!height||width>8192||height>8192||static_cast<std::uint64_t>(width)*height>pixel_limit)throw std::runtime_error("Изображение слишком большое (до 16 мегапикселей)");
    stopped(stop);Com<IWICFormatConverter> convert;require(factory->CreateFormatConverter(convert.put()),"Конвертация изображения недоступна");
    require(convert->Initialize(frame.p,GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom),"Неподдерживаемый цветовой формат");
    const auto pixels=static_cast<size_t>(width)*height;std::vector<std::uint8_t> bgra(pixels*4);Wipe wipe_bgra{bgra};
    require(convert->CopyPixels(nullptr,width*4,static_cast<UINT>(bgra.size()),bgra.data()),"Не удалось прочитать пиксели изображения");
    std::vector<std::uint8_t> gray(pixels);Wipe wipe_gray{gray};
    for(size_t i=0;i<pixels;++i){if((i&65535)==0)stopped(stop);const auto* p=&bgra[i*4];unsigned a=p[3],g=(306u*p[2]+601u*p[1]+117u*p[0]+512u)>>10;gray[i]=static_cast<std::uint8_t>((g*a+255u*(255u-a)+127u)/255u);}
    return decode_qr_luminance(gray,width,height,stop);
}
QrScanResult decode_qr_luminance(std::span<const std::uint8_t> gray,unsigned width,unsigned height,std::stop_token stop){
    stopped(stop);
    if(!width||!height||width>8192||height>8192||static_cast<std::uint64_t>(width)*height>16ull*1024*1024||gray.size()!=static_cast<std::uint64_t>(width)*height)throw std::runtime_error("Неверный размер пикселей");
    ZXing::ReaderOptions options;options.setFormats(ZXing::BarcodeFormat::QRCode|ZXing::BarcodeFormat::DataMatrix|ZXing::BarcodeFormat::Aztec).setTextMode(ZXing::TextMode::Plain).setMaxNumberOfSymbols(16).setReturnErrors(false);
    const auto symbols=ZXing::ReadBarcodes(ZXing::ImageView(gray.data(),static_cast<int>(gray.size()),static_cast<int>(width),static_cast<int>(height),ZXing::ImageFormat::Lum),options);
    stopped(stop);QrScanResult result;struct Pending{QrScanResult& result;bool publish=false;~Pending(){if(!publish)clear_qr_result(result);}} pending{result};
    for(const auto& symbol:symbols){
        auto value=symbol.text(ZXing::TextMode::Plain);WipeText wipe_value{value};
        if(!symbol.isValid()||symbol.isPartOfSequence()||symbol.contentType()!=ZXing::ContentType::Text||!text_ok(value)){++result.skipped;if(!value.empty())SecureZeroMemory(value.data(),value.size());continue;}
        if(std::none_of(result.hits.begin(),result.hits.end(),[&](const auto& hit){return hit.text==value;}))result.hits.push_back({ZXing::ToString(symbol.format()),std::move(value)});
        if(!value.empty())SecureZeroMemory(value.data(),value.size());
    }
    stopped(stop);pending.publish=true;return result;
}
}
