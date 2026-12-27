#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <limits>
#include <string_view>
#include <vector>
namespace contour {
// Use the original CNG streaming API (Server 2008+), not the Server 2016+
// one-shot BCryptHash export. The same SHA-256 bytes preserve profile IDs.
inline bool sha256_bytes_win(std::string_view input,std::array<unsigned char,32>& digest) noexcept {
    try {
        if(input.size()>(std::numeric_limits<ULONG>::max)())return false;
        struct Algorithm{BCRYPT_ALG_HANDLE h{};~Algorithm(){if(h)BCryptCloseAlgorithmProvider(h,0);}} alg;
        if(BCryptOpenAlgorithmProvider(&alg.h,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
        DWORD size=0,got=0;
        if(BCryptGetProperty(alg.h,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&size),sizeof(size),&got,0)<0||got!=sizeof(size)||!size||size>1024*1024)return false;
        std::vector<unsigned char> object(size);
        struct Wipe{std::vector<unsigned char>& bytes;~Wipe(){SecureZeroMemory(bytes.data(),bytes.size());}} wipe{object};
        struct Hash{BCRYPT_HASH_HANDLE h{};~Hash(){if(h)BCryptDestroyHash(h);}} hash;
        if(BCryptCreateHash(alg.h,&hash.h,object.data(),size,nullptr,0,0)<0)return false;
        if(!input.empty()&&BCryptHashData(hash.h,reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),static_cast<ULONG>(input.size()),0)<0)return false;
        std::array<unsigned char,32> result{};
        if(BCryptFinishHash(hash.h,result.data(),static_cast<ULONG>(result.size()),0)<0)return false;
        digest=result;return true;
    }catch(...){return false;}
}
}
