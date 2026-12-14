#pragma once
#include "domain.hpp"
namespace contour {
enum class QuickKind { http, network, profile };
struct QuickTarget { QuickKind kind; std::string value; };
QuickTarget parse_quick_target(const std::string& value);
bool task_has_problem(const Report& report);
std::string task_result_title(const Report& report);
std::string fact_title(const Fact& fact);
std::string fact_status(const Fact& fact);
}
