#include "contour/video_pixels.hpp"
#include <algorithm>
#include <stdexcept>
namespace contour {
namespace{
std::uint8_t clamp(int v){return static_cast<std::uint8_t>(std::clamp(v,0,255));}
}
CameraFrame nv12_bgra(std::span<const std::uint8_t> input,unsigned width,unsigned height,unsigned stride,VideoCrop crop,YuvMatrix matrix,bool full_range){
    if(width<2||height<2||width>1920||height>1088||(width&1)||(height&1)||stride<width||stride>4096||(stride&1))
        throw std::invalid_argument("NV12: неверный размер или stride");
    if(!crop.width||!crop.height)crop={0,0,width,height};
    if(crop.x>width||crop.y>height||crop.width>width-crop.x||crop.height>height-crop.y||(crop.x&1)||(crop.y&1)||(crop.width&1)||(crop.height&1))
        throw std::invalid_argument("NV12: неверная область кадра");
    const auto y_size=std::size_t(stride)*height;
    if(input.size()<y_size+y_size/2)throw std::invalid_argument("NV12: неполный кадр");
    CameraFrame result;result.width=crop.width;result.height=crop.height;result.bgra.resize(std::size_t(crop.width)*crop.height*4);
    const bool hd=matrix==YuvMatrix::bt709;
    const int ym=full_range?256:298,rv=full_range?(hd?403:359):(hd?459:409),gu=full_range?(hd?48:88):(hd?55:100),gv=full_range?(hd?120:183):(hd?136:208),bu=full_range?(hd?475:454):(hd?541:516);
    for(unsigned y=0;y<crop.height;++y){
        auto row=std::size_t(crop.y+y)*stride+crop.x;
        auto uv=y_size+std::size_t((crop.y+y)/2)*stride+crop.x;
        for(unsigned x=0;x<crop.width;++x){
            int a=(int(input[row+x])-(full_range?0:16))*ym;int u=int(input[uv+(x&~1u)])-128,v=int(input[uv+(x&~1u)+1])-128;
            auto off=(std::size_t(y)*crop.width+x)*4;
            result.bgra[off]=clamp((a+bu*u+128)>>8);result.bgra[off+1]=clamp((a-gu*u-gv*v+128)>>8);result.bgra[off+2]=clamp((a+rv*v+128)>>8);result.bgra[off+3]=255;
        }
    }return result;
}
}
