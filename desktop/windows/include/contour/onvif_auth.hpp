#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <span>
#include <functional>
namespace contour {
enum class CameraHash{md5,sha1,sha256};
using CameraBytes=std::vector<std::uint8_t>;
using CameraHasher=std::function<CameraBytes(CameraHash,std::span<const std::uint8_t>)>;
struct DigestChallenge {std::string realm,nonce,opaque,algorithm;CameraHash hash=CameraHash::md5;bool session=false,qop=false,utf8=false;};
DigestChallenge parse_camera_digest(std::string_view challenge);
std::string camera_digest_header(const DigestChallenge&,std::string_view method,std::string_view target,std::string_view user,std::string_view password,std::string_view cnonce,const CameraHasher&,unsigned nonce_count=1);
std::string camera_username_token(std::string_view user,std::string_view password,std::span<const std::uint8_t> nonce,std::string_view created,const CameraHasher&);
std::string camera_xml_escape(std::string_view);
std::string camera_hex(std::span<const std::uint8_t>);
}
