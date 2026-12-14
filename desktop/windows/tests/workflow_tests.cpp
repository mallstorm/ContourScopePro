#include "contour/workflow.hpp"
#include <cstdlib>
#include <iostream>
using namespace contour;
void require(bool ok){if(!ok)std::abort();}
bool rejected(const std::string& value){try{(void)parse_quick_target(value);return false;}catch(const std::invalid_argument&){return true;}}
int main(){
    require(parse_quick_target(" example.com/test ").value=="https://example.com/test");
    require(parse_quick_target("HTTPS://ExAmple.com/a#b").value=="https://example.com/a");
    require(parse_quick_target("localhost:8443/path").kind==QuickKind::http);
    require(parse_quick_target("http://[::1]:8000/index").kind==QuickKind::http);
    require(parse_quick_target("192.0.2.5/24").kind==QuickKind::network);
    require(parse_quick_target("192.0.2.5").kind==QuickKind::network);
    require(parse_quick_target("[::1]").value=="::1");
    require(parse_quick_target("2001:db8::1/64").kind==QuickKind::network);
    auto profile=parse_quick_target("vless://some-secret@example.com:443");
    require(profile.kind==QuickKind::profile&&profile.value.empty());
    require(rejected("")&&rejected("example .com")&&rejected("ivan:pass@example.com"));
    require(rejected("http://foo..example")&&rejected("999.0.0.1")&&rejected("-foo.example"));
    Report report;report.state=TaskState::completed;report.result="access_denied";
    require(task_has_problem(report)&&task_result_title(report)=="Сайт ответил: доступ ограничен");
    report.result="rate_limited";require(task_has_problem(report)&&task_result_title(report)=="Сайт ответил: лимит запросов");
    report.result="passive_snapshot";require(!task_has_problem(report)&&task_result_title(report)=="Сведения о сети получены");
    report.state=TaskState::running;require(!task_has_problem(report)&&task_result_title(report)=="Проверка идёт");
    require(fact_title({"TCP","ok","",20})=="Соединение");
    require(fact_status({"HTTP","response","Final response at this hop: 403",20})=="Есть ответ");
    std::cout<<"17 workflow checks passed\n";
}
