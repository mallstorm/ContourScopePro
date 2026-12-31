#pragma once
#include "contour/ssh_safety.hpp"
#include "contour/lan_plan.hpp"
#include <functional>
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
// One scoped, revocable socket. The owner callback must be thread-safe/nonblocking
// (UI publishes only an immutable ticket/atomic generation). No credential storage.
struct SshScopedReceipt {std::string source,peer;unsigned short port=0,source_port=0;unsigned interface_index=0;};
class SshScopeLease {
    struct Impl;std::unique_ptr<Impl> impl_;
    explicit SshScopeLease(std::unique_ptr<Impl>);
    friend class SshClient;
public:
    ~SshScopeLease();SshScopeLease(const SshScopeLease&)=delete;SshScopeLease& operator=(const SshScopeLease&)=delete;
    static std::shared_ptr<SshScopeLease> for_lan(const LanScope&,std::string peer,unsigned short port,std::string scope_digest,std::string route_digest,std::function<bool()> owner);
    // Owned loopback tests only. Never called by UI or production LAN discovery.
    static std::shared_ptr<SshScopeLease> loopback_fixture(unsigned short port,std::function<bool()> owner);
    void revoke()noexcept;bool revoked()const noexcept;
    // Historical exact socket observation; does not confer permission to reuse.
    std::optional<SshScopedReceipt> receipt()const;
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
    static SshHostKey probe_scoped(std::shared_ptr<SshScopeLease>,std::stop_token);
    // Credential provider is invoked once, only after same-socket key pin and
    // fresh owner checks, and must return promptly (no blocking UI or I/O).
    static std::shared_ptr<SshClient> connect_scoped(std::shared_ptr<SshScopeLease>,std::string fingerprint,std::function<SshAuth()> release_auth,std::stop_token);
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
