#include "contour/onvif_crypto_win.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdio>
#include <stdexcept>
namespace contour {
namespace{
struct Algorithm {BCRYPT_ALG_HANDLE h{};~Algorithm(){if(h)BCryptCloseAlgorithmProvider(h,0);}};
struct Hash{BCRYPT_HASH_HANDLE h{};~Hash(){if(h)BCryptDestroyHash(h);}};
struct Secret{CameraBytes& b;~Secret(){if(!b.empty())SecureZeroMemory(b.data(),b.size());}};
void check(NTSTATUS status){if(status<0)throw std::runtime_error("ONVIF: Windows CNG недоступен");}
DWORD prop(BCRYPT_ALG_HANDLE h,LPCWSTR key){DWORD value=0,got=0;check(BCryptGetProperty(h,key,reinterpret_cast<PUCHAR>(&value),sizeof(value),&got,0));if(got!=sizeof(value)||!value)throw std::runtime_error("ONVIF: неверное свойство CNG");return value;}
}
CameraBytes camera_cng_hash(CameraHash hash,std::span<const std::uint8_t> data){
    if(data.size()>65536)throw std::invalid_argument("ONVIF: превышен предел хеша");
    auto name=hash==CameraHash::sha256?BCRYPT_SHA256_ALGORITHM:hash==CameraHash::sha1?BCRYPT_SHA1_ALGORITHM:BCRYPT_MD5_ALGORITHM;
    Algorithm algorithm;check(BCryptOpenAlgorithmProvider(&algorithm.h,name,nullptr,0));
    auto object_size=prop(algorithm.h,BCRYPT_OBJECT_LENGTH),size=prop(algorithm.h,BCRYPT_HASH_LENGTH);if(object_size>65536||size>64)throw std::runtime_error("ONVIF: неверный параметр CNG");
    CameraBytes object(object_size);Secret wipe{object};Hash h;check(BCryptCreateHash(algorithm.h,&h.h,object.data(),static_cast<ULONG>(object.size()),nullptr,0,0));
    if(!data.empty())check(BCryptHashData(h.h,const_cast<PUCHAR>(data.data()),static_cast<ULONG>(data.size()),0));
    CameraBytes out(size);check(BCryptFinishHash(h.h,out.data(),static_cast<ULONG>(out.size()),0));return out;
}
CameraBytes camera_nonce(){CameraBytes out(16);check(BCryptGenRandom(nullptr,out.data(),static_cast<ULONG>(out.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG));return out;}
std::string camera_utc(){SYSTEMTIME t{};GetSystemTime(&t);char buffer[32]{};auto n=std::snprintf(buffer,sizeof(buffer),"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",static_cast<unsigned>(t.wYear),static_cast<unsigned>(t.wMonth),static_cast<unsigned>(t.wDay),static_cast<unsigned>(t.wHour),static_cast<unsigned>(t.wMinute),static_cast<unsigned>(t.wSecond),static_cast<unsigned>(t.wMilliseconds));if(n!=24)throw std::runtime_error("ONVIF: системное время недоступно");return buffer;}
}
