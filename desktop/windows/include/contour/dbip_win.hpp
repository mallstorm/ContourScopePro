#pragma once
#include "contour/dbip_store.hpp"
namespace contour {
// Explicit local CSV or CSV.GZ. The live data file is not modified until validated staging is complete.
DbIpStatus install_dbip_file(const std::filesystem::path& data_dir,DbIpKind,const std::filesystem::path& csv,std::stop_token={},DbIpProgress={});
struct DbIpDownload {DbIpStatus status;bool changed=false;};
DbIpDownload download_dbip_latest(const std::filesystem::path& data_dir,DbIpKind,std::stop_token={},DbIpProgress={});
// Fixture only: authenticated TLS loopback on a disposable hosted GitHub Windows runner.
DbIpDownload download_dbip_fixture(const std::filesystem::path& data_dir,DbIpKind,unsigned short port,std::stop_token={},DbIpProgress={});
std::filesystem::path dbip_path(const std::filesystem::path& data_dir,DbIpKind);
}
