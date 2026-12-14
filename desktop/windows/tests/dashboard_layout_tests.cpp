#include "contour/dashboard_layout.hpp"
#include <cstdlib>
#include <cmath>
#include <iostream>
using namespace contour::dashboard;
static void require(bool good) { if(!good) std::abort(); }
int main() {
    for(float width:{320.f,480.f,560.f,630.f,648.f,740.f,800.f,944.f,1000.f,1300.f}) {
        for(float ratio:{.50f,.56f,.63f,.65f}) {
            const auto l=split(width,ratio);
            if(l.two) {
                require(l.first>=360 && l.second>=272);
                require(l.second_x>=l.first+gap);
                require(std::fabs(l.second_x+l.second-width)<.01f);
            } else require(l.first==width && l.second==width && l.second_x==0);
        }
        for(int n:{2,4,5})require(std::fabs(n*cell(width,n)+(n-1)*12-width)<.01f);
        require(edit_width(width)+12+128==width);
    }
    require(split(1000,.63f).two && !split(580,.63f).two);
    require(split(620,.5f,288,288).two);
    require(progress(7,10)>.69f && progress(15,10)==1 && progress(2,0)==0);
    std::cout<<"Dashboard geometry passed: 10 widths, 4 pane ratios and compact fallback.\n";
}
