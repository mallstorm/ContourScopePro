#pragma once
#include <optional>
#include <string>
namespace contour {
struct DishSensorSnapshot{
    bool compass_api=false,inclinometer_api=false,compass_present=false,inclinometer_present=false;
    std::optional<double> true_heading,magnetic_heading,pitch,roll,yaw;std::string note;
};
DishSensorSnapshot read_dish_sensors();
}
