#pragma once
#include <set>
#include <string>
#include <utility>
namespace contour {
// Source selections contain public registry IDs, not endpoint credentials.
inline bool source_selection_writable(bool active,bool have_store,bool readonly) noexcept{return !active&&have_store&&!readonly;}
template<class Save>
bool publish_source_selection(std::set<std::string>& current,std::set<std::string> desired,bool writable,Save&& persist){
    if(!writable)return false;
    // Save exact desired IDs first. A failing write never mutates the view state.
    std::forward<Save>(persist)(desired);current=std::move(desired);return true;
}
}
