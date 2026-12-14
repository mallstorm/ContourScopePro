#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace contour::dashboard {
constexpr float gap=16.0f;
struct Split {
    bool two;
    float first, second, second_x;
};
inline Split split(float width,float fraction,float minimum_first=360,float minimum_second=272) {
    width=std::max(1.0f,width);
    const float room=width-gap;
    if(room<minimum_first+minimum_second)return {false,width,width,0};
    const float left=std::clamp(room*fraction,minimum_first,room-minimum_second);
    return {true,left,room-left,left+gap};
}
inline float cell(float width,int columns,float gutter=12.0f) {
    return std::max(1.0f,(width-(std::max(1,columns)-1)*gutter)/std::max(1,columns));
}
inline float progress(std::size_t done,std::size_t total) {
    if(!total)return 0.0f;
    return static_cast<float>(std::min(done,total))/static_cast<float>(total);
}
inline float edit_width(float width,float action=128.0f) {return std::max(1.0f,width-action-12.0f);}
}
