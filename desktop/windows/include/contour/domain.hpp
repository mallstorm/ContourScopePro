#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
namespace contour {
using Json = nlohmann::json;
std::string trim(std::string value);
std::string utc_now();
std::string redact_url(const std::string& value);
std::string html_escape(const std::string& value);
struct Url {
    std::string scheme, host, path;
    unsigned short port{};
    static Url parse(const std::string& value);
    std::string origin() const;
    std::string string() const;
    bool secure() const { return scheme == "https"; }
};
enum class PageStatus { success, redirect, access_denied, not_found, rate_limited,
    client_error, server_error, unexpected_code, marker_not_found, no_content, no_http };
PageStatus page_status(int code);
std::string status_name(PageStatus status);
struct SiteRule {
    std::optional<int> expected_code;
    std::string marker;
    static SiteRule parse(std::string code, std::string marker);
    PageStatus evaluate(int code, const std::string& body, bool body_read) const;
};
struct Subnet4 {
    std::uint32_t address{};
    int prefix{};
    static Subnet4 parse(std::string input);
    static std::uint32_t ip(const std::string& text);
    static std::string text(std::uint32_t address);
    std::uint32_t mask() const;
    std::uint32_t network() const { return address & mask(); }
    std::uint32_t broadcast() const { return network() | ~mask(); }
    std::uint64_t total() const { return std::uint64_t{1} << (32-prefix); }
    std::uint64_t usable() const { return prefix >= 31 ? total() : total()-2; }
    std::uint32_t first() const { return network() + (prefix < 31 ? 1 : 0); }
    std::uint32_t last() const { return broadcast() - (prefix < 31 ? 1 : 0); }
    bool contains(std::uint32_t v) const { return (v & mask()) == network(); }
    std::string cidr() const;
    std::vector<Subnet4> split(int new_prefix, std::size_t limit=1024) const;
};
struct Allocation { std::string name; int needed{}; std::optional<Subnet4> network; };
std::vector<Allocation> vlsm(Subnet4 net, const std::vector<std::pair<std::string,int>>& needs);
struct Subnet6 {
    std::array<unsigned char,16> address{}, network{}, last{};
    int prefix{};
    static Subnet6 parse(std::string input);
    static std::string text(const std::array<unsigned char,16>& value);
    std::string count() const;
};
struct DishAngles { std::optional<double> azimuth; double elevation{}; std::optional<double> skew; double range_km{}; };
DishAngles dish_angles(double lat, double lon, double orbital);
enum class TaskState { queued, running, completed, failed, cancelled, interrupted };
std::string task_state_name(TaskState state);
TaskState task_state_from(const std::string& state);
struct Fact {
    std::string stage, state, detail;
    std::int64_t elapsed_ms{};
};
struct Report {
    std::int64_t id{},parent_id{};
    std::size_t batch_index{},units_done{},units_total{};
    std::string source_key;
    std::string title, target, started, finished;
    std::string route="direct", dns="Windows resolver", interface_name="not selected";
    TaskState state=TaskState::queued;
    std::string result;
    std::vector<Fact> facts;
};
enum class TaskWorkKind {report,watch};
struct TaskRunIdentity {TaskWorkKind kind=TaskWorkKind::report;std::string key;std::uint64_t generation=0;};
// Shared exact cancellation gate for independent workers; a stale or unrelated identity is never stopped.
bool stop_matching_job(const TaskRunIdentity& live,const TaskRunIdentity& requested,std::stop_source source) noexcept;
// A jthread stop-state is an opaque generation, independent of its visible title.
bool stop_matching_operation(std::stop_token expected,std::stop_source live) noexcept;
// UI completion is a separate commit boundary: an exact stopped or replaced ticket never publishes queued success.
bool operation_completion_current(std::stop_token expected,std::stop_token live) noexcept;
enum class TaskReplayKind {unsupported,local,site,blocking};
struct TaskReplay {TaskReplayKind kind=TaskReplayKind::unsupported;std::string origin;};
TaskReplay task_replay(const Report& report);
// Timing aggregates actual reported samples; TLS here is WinHTTP HTTPS send, not an isolated handshake.
struct DiagnosticTiming {std::string stage,label;std::int64_t elapsed_ms=0;unsigned samples=0,failed=0;};
std::array<DiagnosticTiming,5> diagnostic_timings(const Report& report);
// Interprets observed facts only; a suspected failure stage is not proof of censorship.
std::string blocking_conclusion(const Report& report);
void to_json(Json& j, const Fact& fact);
void from_json(const Json& j, Fact& fact);
void to_json(Json& j, const Report& report);
void from_json(const Json& j, Report& report);
std::string report_text(const Report& report, bool redact=false);
std::string report_html(const Report& report);
struct ImportPreview {
    int schema{};
    std::vector<std::pair<std::string,std::size_t>> sections;
    std::vector<std::string> warnings;
    Json payload;
};
ImportPreview preview_android_backup(const std::string& bytes);
struct Tool { std::string id, title, group, category, state, reason; };
const std::vector<Tool>& tools();
std::string tool_page(const std::string& id);
std::string tool_state_label(const std::string& state);
}
