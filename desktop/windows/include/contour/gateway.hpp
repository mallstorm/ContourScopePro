#pragma once
#include "domain.hpp"
namespace contour {
struct GatewayProfile {
    std::string protocol,host,user,password,sni,flow;
    unsigned short port=0;
    static GatewayProfile parse(std::string input);
    Json outbound() const;
};
Json gateway_config(const GatewayProfile& profile,unsigned short port,const std::string& local_user,const std::string& local_password);
}
