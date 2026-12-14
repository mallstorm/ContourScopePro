#include "contour/batch.hpp"
#include <algorithm>
#include <set>
#include <sstream>
#include <stdexcept>
namespace contour {
bool is_loopback_literal(const std::string& host) {
    try {
        if(host.find(':')==std::string::npos)return (Subnet4::ip(host)>>24)==127;
        const auto v=Subnet6::parse(host).address;
        return std::all_of(v.begin(),v.end()-1,[](auto x){return x==0;})&&v.back()==1;
    }catch(const std::exception&){return false;}
}
BatchPlan BatchPlan::parse_loopback(const std::string& lines,SiteRule rule) {
    if(lines.size()>65536)throw std::invalid_argument("Batch text limit: 64 KiB");
    BatchPlan plan;plan.rule=std::move(rule);std::istringstream input(lines);std::string line;std::set<std::string> seen;
    while(std::getline(input,line)) {
        line=trim(line);if(line.empty()||line.starts_with("#"))continue;
        auto url=Url::parse(line);
        if(!is_loopback_literal(url.host))throw std::invalid_argument("This batch mode accepts only 127.0.0.0/8 or [::1] literals");
        if(seen.insert(url.string()).second)plan.targets.push_back(std::move(url));
        if(plan.targets.size()>32)throw std::invalid_argument("Batch target limit: 32");
    }
    if(plan.targets.empty())throw std::invalid_argument("Batch has no targets");
    return plan;
}
BatchOutcome run_batch(const BatchPlan& plan,const BatchProbe& probe,std::stop_token stop,BatchProgress progress) {
    if(plan.targets.empty()||plan.targets.size()>32||plan.total_budget_ms<100||plan.total_budget_ms>90000||!probe)
        throw std::invalid_argument("Invalid batch budget");
    for(const auto& url:plan.targets)if(!is_loopback_literal(url.host))throw std::invalid_argument("Non-loopback batch target");
    BatchOutcome result;auto& parent=result.aggregate;
    parent.title="Пакетная проверка";parent.target="batch://loopback";parent.started=utc_now();parent.state=TaskState::running;
    parent.units_total=plan.targets.size();parent.dns="Numeric loopback targets; Windows resolver observation per child";
    auto start=std::chrono::steady_clock::now();bool budget=false,failed=false;
    for(std::size_t index=0;index<plan.targets.size();++index) {
        if(stop.stop_requested())break;
        auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
        auto remaining=static_cast<int>(plan.total_budget_ms-elapsed);
        if(remaining<100){budget=true;break;}
        Report child;
        try {child=probe(plan.targets[index],plan.rule,stop,remaining);}
        catch(...) {child.state=TaskState::failed;child.result="probe_exception";child.facts.push_back({"Diagnostic","error","Probe did not return a report; details omitted",0});}
        child.id=0;child.parent_id=0;child.batch_index=index+1;
        child.target=redact_url(plan.targets[index].string());child.source_key.clear();
        if(child.title.empty())child.title="Проверка сайта";
        if(child.started.empty())child.started=parent.started;
        if(child.finished.empty())child.finished=utc_now();
        if(child.state==TaskState::queued||child.state==TaskState::running){child.state=TaskState::interrupted;child.result="Probe returned an unfinished result";}
        result.children.push_back(child);
        if(child.state!=TaskState::cancelled)++parent.units_done;
        if(child.state!=TaskState::completed||child.result!="success")failed=true;
        parent.facts.push_back({"Target "+std::to_string(index+1),task_state_name(child.state),child.target+" · "+child.result,0});
        if(progress)progress(result);
        if(std::chrono::steady_clock::now()-start>=std::chrono::milliseconds(plan.total_budget_ms)){budget=true;break;}
        if(child.state==TaskState::cancelled)break;
    }
    if(stop.stop_requested()||(!result.children.empty()&&result.children.back().state==TaskState::cancelled)) {
        parent.state=TaskState::cancelled;parent.result="cancelled";
    }else if(budget||result.children.size()!=plan.targets.size()) {
        parent.state=TaskState::failed;parent.result="budget_exhausted";
    }else {parent.state=TaskState::completed;parent.result=failed?"partial_failure":"success";}
    parent.finished=utc_now();
    parent.facts.push_back({"Batch",task_state_name(parent.state),std::to_string(parent.units_done)+"/"+std::to_string(parent.units_total)+" measurements finished; sequential, at most one request active. Unstarted targets were not requested.",0});
    return result;
}
}
