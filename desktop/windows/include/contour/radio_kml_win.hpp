#pragma once
#include "contour/radio_survey.hpp"
namespace contour {
RadioImport<SurveySample> parse_android_survey_kml(std::string_view xml);
}
