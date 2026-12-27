#include "contour/mqtt_win.hpp"
#include <iostream>
#include <stdexcept>
#include <cstdlib>
using namespace contour;
using namespace std::chrono_literals;
void check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
int main(int argc,char** argv){
    try{
        if(argc!=4)return 2;auto port=static_cast<unsigned short>(std::stoi(argv[1]));bool tls=std::string(argv[2])=="tls",reject=std::string(argv[3])=="reject";std::stop_source stop;
        if(reject){try{MqttClient c("127.0.0.1",port,tls,"fixture-client","fixture-user","fixture-password",stop.get_token());}catch(const std::exception& e){std::cout<<"Rejected before MQTT auth: "<<e.what()<<"\n";return 0;}return 1;}
        MqttClient c("127.0.0.1",port,tls,"fixture-client","fixture-user","fixture-password",stop.get_token());
        auto id=c.subscribe("owned/+",stop.get_token());bool subscribed=false,message=false,ping=false,unsubscribed=false;auto deadline=std::chrono::steady_clock::now()+30s;
        while(!subscribed||!message){
            check(std::chrono::steady_clock::now()<deadline,"message timeout");auto e=c.poll(stop.get_token(),200ms);if(!e)continue;
            if(e->kind==MqttEvent::Kind::subscribed){check(e->id==id,"SUBACK ID");subscribed=true;}
            else if(e->kind==MqttEvent::Kind::message){check(e->message&&e->message->topic=="owned/data"&&e->message->payload==mqtt::Bytes({0,13,255,'x'})&&e->message->retained,"packet bytes");message=true;}
        }
        c.publish("owned/output",mqtt::Bytes({0,'p',255}),true,stop.get_token());auto uid=c.unsubscribe("owned/+",stop.get_token());
        while(!unsubscribed||!ping){check(std::chrono::steady_clock::now()<deadline,"unsubscribe/ping timeout");if(auto e=c.poll(stop.get_token(),200ms)){if(e->kind==MqttEvent::Kind::unsubscribed){check(e->id==uid,"UNSUBACK ID");unsubscribed=true;}if(e->kind==MqttEvent::Kind::ping)ping=true;}}
        c.close(stop.get_token());std::cout<<"Native MQTT: "<<(tls?"TLS":"plain")<<" subscription, fragmented binary payload, retain, unsubscribe and keepalive verified\n";return 0;
    }catch(const std::exception& e){std::cerr<<"MQTT fixture failure: "<<e.what()<<"\n";return 1;}
}
