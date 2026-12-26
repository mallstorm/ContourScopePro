#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdint>
#include <string>
#include <vector>
namespace contour {
inline bool verify_native_file(HANDLE file,const std::string& expected="ae822a90c80378365c4656b6606b3f226d36aa7cd4c1255c37fb8f031fcab3eb"){
    BCRYPT_ALG_HANDLE alg{};BCRYPT_HASH_HANDLE hash{};DWORD bytes=0,n=0;bool ok=false;
    std::array<unsigned char,32> digest{};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0&&BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&bytes),sizeof(bytes),&n,0)>=0&&bytes<=1024*1024){
        std::vector<unsigned char> object(bytes);
        if(BCryptCreateHash(alg,&hash,object.data(),bytes,nullptr,0,0)>=0){
            std::vector<unsigned char> buffer(65536);DWORD read=0;ok=true;std::uint64_t total=0;
            for(;;){if(!ReadFile(file,buffer.data(),static_cast<DWORD>(buffer.size()),&read,nullptr)){ok=false;break;}if(!read)break;total+=read;if(total>128*1024*1024||BCryptHashData(hash,buffer.data(),read,0)<0){ok=false;break;}}
            if(ok)ok=BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;
            BCryptDestroyHash(hash);hash=nullptr;
        }
    }
    if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);if(!ok)return false;
    std::string actual;for(auto x:digest){actual+="0123456789abcdef"[x>>4];actual+="0123456789abcdef"[x&15];}
    return actual==expected;
}
}
