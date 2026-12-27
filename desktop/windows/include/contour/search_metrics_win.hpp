#pragma once
#include "contour/search_metrics.hpp"
namespace contour {
MetricResponse native_metrics_request(const MetricRequest&,std::string_view credential,std::stop_token);
// Owned TLS fixture only: requires exact loopback destination and a synthetic credential.
MetricResponse fixture_metrics_request(const MetricRequest&,std::string_view synthetic_credential,const Url& loopback,std::stop_token={});
}
