#pragma once
#include <filesystem>
#include <fstream>
#include <vector>
// Owned silent PCM fixture: 8 seconds, mono, 8 kHz, 16-bit. No third-party assets.
inline void media_wav_fixture(const std::filesystem::path& path){
 std::ofstream f(path,std::ios::binary);auto u16=[&](unsigned x){f.put(static_cast<char>(x));f.put(static_cast<char>(x>>8));};auto u32=[&](unsigned x){u16(x);u16(x>>16);};
 constexpr unsigned bytes=8*8000*2;f.write("RIFF",4);u32(36+bytes);f.write("WAVEfmt ",8);u32(16);u16(1);u16(1);u32(8000);u32(16000);u16(2);u16(16);f.write("data",4);u32(bytes);std::vector<char> silence(bytes);f.write(silence.data(),silence.size());if(!f)throw std::runtime_error("WAV fixture write failed");
}
