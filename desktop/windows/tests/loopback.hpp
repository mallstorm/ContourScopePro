#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>
struct LoopbackFixture {
    SOCKET listener=INVALID_SOCKET;
    unsigned short port{};
    std::atomic<unsigned> requests{0},accepted{0},seo_forbidden{0},gated_requests{0};std::atomic_bool release_gated{false};
    std::jthread thread;
    LoopbackFixture() {
        WSADATA data{};if(WSAStartup(MAKEWORD(2,2),&data))throw std::runtime_error("fixture WSAStartup");
        listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(listener==INVALID_SOCKET)throw std::runtime_error("fixture socket");
        sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        if(bind(listener,reinterpret_cast<sockaddr*>(&address),sizeof(address))||listen(listener,16))throw std::runtime_error("fixture bind/listen");
        int bytes=sizeof(address);getsockname(listener,reinterpret_cast<sockaddr*>(&address),&bytes);port=ntohs(address.sin_port);
        thread=std::jthread([this](std::stop_token stop) {
            while(!stop.stop_requested()) {
                fd_set ready;FD_ZERO(&ready);FD_SET(listener,&ready);timeval timeout{0,50000};
                if(select(0,&ready,nullptr,nullptr,&timeout)<=0)continue;
                SOCKET client=accept(listener,nullptr,nullptr);if(client==INVALID_SOCKET)continue;++accepted;
                DWORD bound=500;setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&bound),sizeof(bound));setsockopt(client,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<char*>(&bound),sizeof(bound));
                // TCP is a stream: headers may arrive in many fragments, especially
                // through a real split strategy. Never answer a partial request.
                char request[2048]{};std::string text;
                auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
                while(text.size()<8192&&std::chrono::steady_clock::now()<deadline&&!stop.stop_requested()){
                    int n=recv(client,request,sizeof(request),0);if(n<=0)break;text.append(request,static_cast<std::size_t>(n));
                    if(text.find("\r\n\r\n")!=std::string::npos)break;
                }
                if(text.size()<=8192&&text.find("\r\n\r\n")!=std::string::npos) {
                    ++requests;
                    int code=200;std::string body="status: ready.*",extra,type="text/plain";
                    auto first=text.find(' '),end=text.find(' ',first+1);auto path=text.substr(first+1,end-first-1);
                    if(path=="/robots.txt")body="User-agent: *\nDisallow: /seo-forbidden\nSitemap: "+url("/sitemap.xml")+"\n";
                    else if(path=="/sitemap.xml"){type="application/xml";body="<sitemapindex><sitemap><loc>"+url("/seo-sub-sitemap.xml")+"</loc></sitemap><sitemap><loc>https://example.com/sitemap.xml</loc></sitemap></sitemapindex>";}
                    else if(path=="/seo-sub-sitemap.xml"){type="application/xml";body="<urlset><url><loc>"+url("/seo-sitemap-only")+"</loc></url><url><loc>"+url("/seo-child")+"</loc></url></urlset>";}
                    else if(path=="/seo-sitemap-only"){type="text/html";body="<html><title>Unique sitemap-only test page</title><h1>Found via sitemap</h1></html>";}
                    else if(path=="/seo"){type="text/html";body="<html lang='en'><title>Owned fixture page title for testing</title><h1>Root</h1><a href='/seo-child'>Child</a><a href='/seo-missing'>Broken</a><a href='/seo-forbidden'>Blocked</a><a href='/seo-cross'>Cross</a><a href='/secret?key=test'>Ignore query</a></html>";}
                    else if(path=="/seo-child"){type="text/html";body="<html><title>Owned fixture page title for testing</title><h1>Child</h1><a href='/seo'>Loop</a></html>";}
                    else if(path=="/seo-missing")code=404;
                    else if(path=="/seo-forbidden"||path=="/secret?key=test"){++seo_forbidden;code=403;}
                    else if(path=="/seo-cross"){code=302;extra="Location: http://localhost:"+std::to_string(port)+"/seo-forbidden\r\n";}
                    else if(path=="/403")code=403;else if(path=="/451")code=451;else if(path=="/404")code=404;else if(path=="/429")code=429;else if(path=="/503")code=503;
                    else if(path=="/redirect"){code=302;extra="Location: /200\r\n";}
                    else if(path=="/cross"){code=302;extra="Location: http://localhost:"+std::to_string(port)+"/200\r\n";}
                    else if(path=="/loop"){code=302;extra="Location: /loop\r\n";}
                    else if(path=="/large")body=std::string(8192,'x');
                    else if(path=="/slow")for(int i=0;i<150&&!stop.stop_requested();++i)std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    else if(path=="/gated"){++gated_requests;const auto gate_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);while(!release_gated.load()&&!stop.stop_requested()&&std::chrono::steady_clock::now()<gate_deadline)std::this_thread::sleep_for(std::chrono::milliseconds(10));if(!release_gated.load()){closesocket(client);continue;}}
                    std::string response="HTTP/1.1 "+std::to_string(code)+" Fixture\r\nConnection: close\r\nContent-Type: "+type+"\r\n"+extra+"Content-Length: "+std::to_string(body.size())+"\r\n\r\n"+body;
                    std::size_t offset=0;
                    while(offset<response.size()&&!stop.stop_requested()){int sent=send(client,response.data()+offset,static_cast<int>(response.size()-offset),0);if(sent<=0)break;offset+=sent;}
                }
                closesocket(client);
            }
        });
    }
    ~LoopbackFixture(){thread.request_stop();if(thread.joinable())thread.join();if(listener!=INVALID_SOCKET)closesocket(listener);WSACleanup();}
    std::string url(const std::string& path="/200")const{return "http://127.0.0.1:"+std::to_string(port)+path;}
};
