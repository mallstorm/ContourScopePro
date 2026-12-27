#pragma once
#include <string>
#include <string_view>
#include <vector>
namespace contour {
struct DishEntry{
    std::string name;double orbital=0;std::string channel,provider,tuning,access,kind;
    bool operator==(const DishEntry&)const=default;
};
struct DishCatalog{std::vector<DishEntry> rows;std::size_t skipped=0;};
std::string orbital_label(double orbital);
std::vector<DishEntry> dish_slots();
DishCatalog bundled_dish_slots();
DishCatalog parse_dish_text(std::string_view input);
DishCatalog parse_dish_xml(std::string_view input);
std::string dish_tuning(unsigned frequency_khz,unsigned symbol_rate,unsigned polarization);
}
