#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>
namespace contour {
// View-only immutable row model: no URI, credentials, outbound JSON or profile object.
struct ProfileListRow {
    std::string id;
    std::array<std::wstring,6> cells;
    bool operator==(const ProfileListRow&)const=default;
};
struct ProfileListSelection {std::string id;std::uint64_t generation=0;};
class ProfileListSnapshot {
    std::vector<ProfileListRow> rows_;
    std::uint64_t generation_=0;
public:
    static constexpr std::size_t capacity=60000;
    bool replace(std::vector<ProfileListRow> rows){
        if(rows.size()>capacity)throw std::length_error("Profile view capacity");
        // Exact previously validated snapshot needs no duplicate-index rebuild.
        if(rows_==rows)return false;
        std::unordered_set<std::string> ids;ids.reserve(rows.size());
        for(const auto& row:rows)if(row.id.empty()||!ids.insert(row.id).second)throw std::invalid_argument("Duplicate or missing profile identity");
        rows_=std::move(rows);++generation_;return true;
    }
    std::size_t size()const noexcept{return rows_.size();}
    std::uint64_t generation()const noexcept{return generation_;}
    const ProfileListRow* row(std::size_t n)const noexcept{return n<rows_.size()?&rows_[n]:nullptr;}
    std::optional<std::size_t> index(const std::string& id)const{
        auto it=std::find_if(rows_.begin(),rows_.end(),[&](const auto& row){return row.id==id;});
        if(it==rows_.end())return {};return static_cast<std::size_t>(it-rows_.begin());
    }
    std::optional<ProfileListSelection> select(std::size_t n)const{const auto* item=row(n);if(!item)return {};return ProfileListSelection{item->id,generation_};}
    bool current(const ProfileListSelection& selection)const{return selection.generation==generation_&&index(selection.id).has_value();}
};
}
