#pragma once
#include "contour/dish_catalog.hpp"
#include <stop_token>
namespace contour {
DishCatalog download_dish_catalog(std::stop_token={},std::string* raw=nullptr);
DishCatalog download_dish_catalog_fixture(unsigned short port,std::stop_token={});
}
