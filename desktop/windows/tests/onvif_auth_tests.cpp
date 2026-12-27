#include "contour/onvif_auth.hpp"
#ifdef _WIN32
#include "contour/onvif_crypto_win.hpp"
#else
#include <openssl/evp.h>
#endif
#include <iostream>
#include <cstdlib>
#include <stdexcept>
using namespace contour;
CameraBytes hash(CameraHash algo,std::span<const std::uint8_t> b){
#ifdef _WIN32
    return camera_cng_hash(algo,b);
#else
    const EVP_MD* md=algo==CameraHash::sha256?EVP_sha256():algo==CameraHash::sha1?EVP_sha1():EVP_md5();
    CameraBytes out(EVP_MAX_MD_SIZE);unsigned n=0;if(!EVP_Digest(b.data(),b.size(),out.data(),&n,md,nullptr))throw std::runtime_error("Independent digest failure");out.resize(n);return out;
#endif
}
unsigned count=0;
void require(bool v,const char* s){if(!v){std::cerr<<"FAIL "<<s<<"\n";std::exit(1);}++count;}
template<class F>void reject(F f,const char* why){try{f();}catch(const std::invalid_argument&){++count;return;}require(false,why);}
int main(){
 auto d=parse_camera_digest("Digest realm=\"camera\", nonce=\"nonce\", algorithm=SHA-256, qop=\"auth,auth-int\", opaque=\"opaque\"");
 auto auth=camera_digest_header(d,"POST","/onvif/device_service?x=1","fixture","secret","0123456789abcdef",hash);
 require(auth.find("response=\"9a3a018b4545c371fd084ad4017d3d177ead2355b030d2532d61b9bdf0fbfbda\"")!=std::string::npos&&auth.find("nc=00000001")!=std::string::npos&&auth.find("opaque=\"opaque\"")!=std::string::npos,"SHA256 auth");
 auto rtsp=camera_digest_header(d,"DESCRIBE","rtsp://127.0.0.1:8554/live","fixture","secret","0123456789abcdef",hash,2);require(rtsp.find("82dc728522cbf5b6cc5ab47b2c42a03c787d255147ec5da916a2f8ab555bc743")!=std::string::npos&&rtsp.find("nc=00000002")!=std::string::npos,"RTSP digest absolute URI and nonce count");
 reject([&]{camera_digest_header(d,"RECORD","rtsp://127.0.0.1/live","fixture","secret","0123456789abcdef",hash,2);},"RTSP record forbidden");
 d=parse_camera_digest("Digest realm=\"camera\", nonce=\"nonce\", algorithm=MD5-sess,qop=auth");auth=camera_digest_header(d,"POST","/onvif/device_service?x=1","fixture","secret","0123456789abcdef",hash);require(auth.find("3e6f1b4faa46aff0705efa4c367030c6")!=std::string::npos,"MD5-sess");
 d=parse_camera_digest("Digest realm=\"camera\",nonce=\"nonce\"");auth=camera_digest_header(d,"POST","/onvif/device_service?x=1","fixture","secret","0123456789abcdef",hash);require(auth.find("eb075c617fc8659f7a6f8e4e2c4d61b5")!=std::string::npos&&auth.find("qop=")==std::string::npos,"legacy no-qop");
 CameraBytes nonce(16);for(unsigned i=0;i<nonce.size();++i)nonce[i]=static_cast<std::uint8_t>(i);
 auto token=camera_username_token("fixture<&","secret",nonce,"2026-12-27T03:56:00.000Z",hash);
 require(token.find("Kv4I55EX+A67z88xzcCdfdHr9+M=")!=std::string::npos&&token.find("AAECAwQFBgcICQoLDA0ODw==")!=std::string::npos&&token.find("fixture&lt;&amp;")!=std::string::npos&&token.find("secret")==std::string::npos,"WS Security independent digest");
 require(camera_username_token("","",nonce,"2026-12-27T03:56:00.000Z",hash).empty(),"anonymous");
 reject([]{parse_camera_digest("Basic realm=\"x\"");},"Basic forbidden");
 reject([]{parse_camera_digest("Digest realm=x,nonce=y,nonce=z");},"duplicate nonce");
 reject([]{parse_camera_digest("Digest realm=x");},"missing nonce");
 reject([]{parse_camera_digest("Digest realm=x,nonce=y,qop=auth-int");},"auth-int unsupported");
 reject([]{parse_camera_digest("Digest realm=x,nonce=y,algorithm=SHA-512");},"unsupported algorithm");
 reject([]{parse_camera_digest("Digest realm=x,nonce=y,userhash=true");},"userhash unsupported");
 reject([]{parse_camera_digest("Digest realm=x,nonce=y\r\nInjected: yes");},"CRLF denied");
 reject([]{parse_camera_digest("Digest realm=\"x,nonce=y");},"malformed quote");
 reject([&]{camera_digest_header(d,"POST","/x","u:ser","p","0123456789abcdef",hash);},"ambiguous username");
 reject([&]{camera_username_token("u","p",nonce,"bad-time",hash);},"bad timestamp");
 reject([&]{camera_username_token("u\n","p",nonce,"2026-12-27T03:56:00.000Z",hash);},"xml control");
#ifdef _WIN32
 auto a=camera_nonce(),b=camera_nonce();require(a.size()==16&&a!=b&&camera_utc().size()==24,"CNG randomness/time");
#endif
 std::cout<<count<<" ONVIF Digest and UsernameToken checks passed\n";
}
