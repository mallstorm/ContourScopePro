#pragma once
#include "contour/domain.hpp"
#include <functional>
#include <string_view>
namespace contour {
enum class SearchMetricKind { pagespeed_mobile,pagespeed_desktop,search_console,yandex };
struct MetricRequest {Url endpoint;std::string method,body,credential_header;};
struct MetricResponse {int status{};Json body;};
using MetricFetch=std::function<MetricResponse(const MetricRequest&,std::string_view,std::stop_token)>;
std::string metric_kind_name(SearchMetricKind);
std::string validate_metric_target(SearchMetricKind,const std::string& raw);
void validate_metric_secret(SearchMetricKind,std::string_view secret);
bool valid_metric_request(const MetricRequest&);
std::string metric_percent_encode(std::string_view);
Report query_search_metrics(SearchMetricKind,const std::string& target,std::string_view credential,const std::string& route,const MetricFetch&,std::stop_token={},std::function<void(const Fact&)> progress={});
}
