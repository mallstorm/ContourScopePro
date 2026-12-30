#pragma once
#include "contour/router_win.hpp"
#include "contour/store.hpp"
namespace contour {
// Protected library metadata only. No username, secret or credential blob is returned.
struct RouterProfileMetadata { std::string id; RouterPinnedIdentity identity; };
struct RouterProfileIndex {std::string revision;std::vector<RouterProfileMetadata> profiles;};
RouterProfileIndex saved_router_profiles(const Store&);
// Exact normalized PEM digest or system trust, without TLS or credential release.
bool router_profile_trust_matches(const RouterProfileMetadata&,const std::string& trusted_pem) noexcept;
// Store connection is owned by the calling thread/worker; separate connections for
// independent workers, never share a connection across CAS transaction boundaries.
// These explicit operations require the caller's owner confirmation and a live
// approval guard; no automatic read, fallback, or generic router write.
RouterProfileMetadata save_router_profile(Store&,const std::string& expected_revision,const RouterEndpoint&,const RouterScopeEvidence& approved_scope,const std::string& trusted_pem,const std::string& user,const std::string& secret,bool confirmed,std::stop_token stop,std::function<bool()> approval_current);
Report read_saved_router_profile(const Store&,const std::string& expected_revision,const std::string& id,const RouterScopeEvidence& approved_scope,const std::string& trusted_pem,bool confirmed,std::stop_token stop,std::function<bool()> approval_current);
void delete_router_profile(Store&,const std::string& expected_revision,const std::string& id,bool confirmed);
}
