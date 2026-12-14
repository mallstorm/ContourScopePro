#pragma once
#include "domain.hpp"
#include <functional>
namespace contour {
struct BatchPlan {
    std::vector<Url> targets;
    SiteRule rule;
    int total_budget_ms=90000;
    static BatchPlan parse_loopback(const std::string& lines,SiteRule rule={});
};
bool is_loopback_literal(const std::string& host);
struct BatchOutcome { Report aggregate; std::vector<Report> children; };
using BatchProbe=std::function<Report(const Url&,const SiteRule&,std::stop_token,int remaining_ms)>;
using BatchProgress=std::function<void(const BatchOutcome&)>;
BatchOutcome run_batch(const BatchPlan&,const BatchProbe&,std::stop_token={},BatchProgress={});
}
