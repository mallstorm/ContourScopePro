#include "contour/video_pixels.hpp"
#include <iostream>
#include <cstdlib>
using namespace contour;
unsigned count=0;
void require(bool v,const char* reason){if(!v){std::cerr<<"FAIL "<<reason<<"\n";std::exit(1);}++count;}
template<class F>void reject(F f,const char* why){try{f();}catch(const std::exception&){++count;return;}require(false,why);}
int main(){
 std::vector<std::uint8_t> black{16,16,16,16,128,128};auto b=nv12_bgra(black,2,2,2,{},YuvMatrix::bt601,false);require(b.width==2&&b.height==2&&b.bgra==std::vector<std::uint8_t>({0,0,0,255,0,0,0,255,0,0,0,255,0,0,0,255}),"limited black");
 std::vector<std::uint8_t> white{235,235,235,235,128,128};b=nv12_bgra(white,2,2,2,{},YuvMatrix::bt709,false);require(b.bgra[0]==255&&b.bgra[1]==255&&b.bgra[2]==255,"limited white");
 std::vector<std::uint8_t> red{81,81,81,81,90,240};b=nv12_bgra(red,2,2,2,{},YuvMatrix::bt601,false);require(b.bgra[0]<3&&b.bgra[1]<3&&b.bgra[2]>250,"limited red");
 std::vector<std::uint8_t> full{0,255,0,255,128,128};b=nv12_bgra(full,2,2,2,{},YuvMatrix::bt709,true);require(b.bgra[0]==0&&b.bgra[4]==255&&b.bgra[5]==255,"full range");
 std::vector<std::uint8_t> padded(6*4+6*2,128);for(unsigned y=0;y<4;++y){padded[y*6+0]=16;padded[y*6+1]=16;padded[y*6+2]=235;padded[y*6+3]=235;}
 b=nv12_bgra(padded,4,4,6,{2,2,2,2},YuvMatrix::bt601,false);require(b.width==2&&b.height==2&&b.bgra[0]==255&&b.bgra[12]==255,"stride crop");
 reject([&]{nv12_bgra(black,3,2,4,{},YuvMatrix::bt601,false);},"odd size");
 reject([&]{nv12_bgra(black,2,2,2,{1,0,2,2},YuvMatrix::bt601,false);},"crop bounds");
 reject([&]{nv12_bgra(std::span(black).first(5),2,2,2,{},YuvMatrix::bt601,false);},"short NV12");
 reject([&]{nv12_bgra(black,2,2,1,{},YuvMatrix::bt601,false);},"bad stride");
 std::cout<<count<<" bounded NV12 color/stride/crop checks passed\n";
}
