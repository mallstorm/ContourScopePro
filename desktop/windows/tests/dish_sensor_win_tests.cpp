#include "contour/dish_sensor_win.hpp"
#include <iostream>
#include <stdexcept>
int main(){try{auto s=contour::read_dish_sensors();if((!s.compass_present&&(s.true_heading||s.magnetic_heading))||(!s.inclinometer_present&&(s.pitch||s.roll||s.yaw)))throw std::runtime_error("fabricated sensor reading");
 std::cout<<"PASS actual Windows compass/inclinometer API: compass="<<s.compass_present<<", inclinometer="<<s.inclinometer_present<<"; no hardware invented.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
