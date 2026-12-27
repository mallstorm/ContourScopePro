#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace contour {
struct RadioPoint{double lat=0,lon=0;};
struct SurveySample{
    std::int64_t time=0;std::string sim,rat,mcc,mnc;std::optional<bool> serving;
    std::optional<std::uint64_t> area,cid;std::optional<int> dbm;
    std::optional<RadioPoint> point;std::optional<double> accuracy;
};
struct CellTower{
    std::string rat,mcc,mnc,name;std::uint64_t area=0,cid=0;
    std::optional<int> pci,channel,accuracy,bearing;std::optional<RadioPoint> point;
};
template<class T> struct RadioImport{std::vector<T> rows;std::size_t skipped=0;};
RadioImport<SurveySample> parse_android_survey_csv(std::string_view);
RadioImport<CellTower> parse_android_clf(std::string_view);
std::int64_t android_survey_timestamp(std::string_view iso8601);
std::string radio_data_class(std::uint32_t bits);
std::string radio_registration(int state);
std::string radio_connectivity(int state);
std::optional<unsigned> radio_signal_bars(unsigned raw);
bool survey_matches(const SurveySample&,const CellTower&);
struct RadioMapPoint{double x=0,y=0;std::optional<int> dbm;bool station=false;std::size_t index=0;};
struct RadioMapProjection{
    std::vector<RadioMapPoint> points;double center_lat=0,center_lon=0,width_km=0,height_km=0;
};
RadioMapProjection project_radio_map(const std::vector<SurveySample>&,const std::vector<CellTower>&,bool include_neighbor=false);
}
