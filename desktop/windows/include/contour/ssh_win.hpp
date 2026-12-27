#pragma once
#include "contour/ssh_safety.hpp"
#include <filesystem>
#include <memory>
#include <optional>
#include <stop_token>
#include <vector>
namespace contour {
struct SshHostKey {std::string fingerprint,algorithm;};
struct SshAuth {
    std::string user,secret;
    std::filesystem::path private_key;
    SshAuth()=default;~SshAuth();
    SshAuth(const SshAuth&)=delete;SshAuth& operator=(const SshAuth&)=delete;
    SshAuth(SshAuth&&)=default;SshAuth& operator=(SshAuth&&)=default;
};
struct SshExec {std::string output;std::optional<int> exit_status;};
struct SftpEntry {std::string name,path;bool directory=false;std::optional<std::uint64_t> bytes;};
struct SftpList {std::string root,path;std::vector<SftpEntry> entries;unsigned skipped=0;};
class SshClient {
    struct Impl;std::unique_ptr<Impl> impl_;
    explicit SshClient(std::unique_ptr<Impl>);
public:
    ~SshClient();SshClient(const SshClient&)=delete;SshClient& operator=(const SshClient&)=delete;
    static SshHostKey probe(std::string host,unsigned short port,std::stop_token stop={});
    static std::shared_ptr<SshClient> connect(std::string host,unsigned short port,std::string fingerprint,SshAuth auth,std::stop_token stop={});
    bool connected()const;
    SshHostKey key()const;
    SshExec exec(std::string command,std::stop_token stop={});
    SftpList open_files(std::optional<std::string> root={},std::stop_token stop={});
    SftpList list(std::string path,std::stop_token stop={});
    std::uint64_t download(const SftpEntry& entry,const std::filesystem::path& target,std::stop_token stop={});
    std::uint64_t upload(std::string directory,const std::filesystem::path& local,std::stop_token stop={});
    void mkdir(std::string directory,std::string name,std::stop_token stop={});
    void rename(const SftpEntry& entry,std::string name,std::stop_token stop={});
    void remove(const SftpEntry& entry,std::stop_token stop={});
};
}
