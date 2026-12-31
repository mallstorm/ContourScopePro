#pragma once
#include <cstdint>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>
#include <functional>
#include <memory>
#include <optional>
namespace contour {
using SnmpOid=std::vector<std::uint32_t>;
struct SnmpValue {SnmpOid oid;std::string value,type;bool end=false;};
SnmpOid snmp_oid(std::string_view text);
std::string snmp_oid_text(const SnmpOid& oid);
bool snmp_in_branch(const SnmpOid& root,const SnmpOid& value);
std::vector<std::uint8_t> snmp_query(std::string_view community,std::uint32_t id,const SnmpOid& oid,bool next);
SnmpValue snmp_response(std::span<const std::uint8_t> packet,std::string_view community,std::uint32_t id);
// Stricter selected-device interpretation. Exceptions must echo the exact
// queried OID and be legal for the actual GET or GETNEXT PDU. No silent value
// truncation or unknown type. Ordinary GETNEXT successor must be monotone.
SnmpValue snmp_scoped_response(std::span<const std::uint8_t> packet,std::string_view community,std::uint32_t id,const SnmpOid& requested,bool walk);

#ifdef _WIN32
struct LanScope;
struct SnmpScan {std::vector<SnmpValue> rows;std::string note;bool cancelled=false,complete=false,capped=false;};
struct SnmpScopedReceipt {std::string source,peer;unsigned short port=0,source_port=0;unsigned interface_index=0;};
class SnmpScopeLease {
    struct Impl;std::unique_ptr<Impl> impl_;
    explicit SnmpScopeLease(std::unique_ptr<Impl>);
public:
    ~SnmpScopeLease();SnmpScopeLease(const SnmpScopeLease&)=delete;SnmpScopeLease& operator=(const SnmpScopeLease&)=delete;
    // The owner callback is nonblocking and thread-safe. No UI or network work.
    static std::shared_ptr<SnmpScopeLease> for_lan(const LanScope&,std::string peer,unsigned short port,std::string scope_digest,std::string route_digest,std::function<bool()> owner);
    // Owned exact loopback fixture only; never used by production editor.
    static std::shared_ptr<SnmpScopeLease> loopback_fixture(unsigned short port,std::function<bool()> owner);
    void revoke()noexcept;bool revoked()const noexcept;
    std::optional<SnmpScopedReceipt> receipt()const;
    // Single-use explicit read. Provider only after actual same bound socket
    // and fresh physical owner; may already be in progress when revoked.
    // No response/request follows the completed revoke; an already submitted
    // datagram cannot be recalled. No fallback or automatic retry.
    SnmpScan read(std::function<std::string()> release_community,SnmpOid root,bool walk,std::stop_token);
};
void clear_snmp_rows(SnmpScan&)noexcept;
SnmpScan snmp_read(std::string host,unsigned short port,std::string community,SnmpOid root,bool walk,std::stop_token stop);
#endif
}
