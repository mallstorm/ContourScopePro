#include "contour/stream_probe.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
namespace {
using B=std::vector<unsigned char>;
std::uint32_t crc(std::span<const unsigned char> d){std::uint32_t c=0xffffffff;for(auto b:d){c^=std::uint32_t(b)<<24;for(int i=0;i<8;++i)c=(c&0x80000000u)?(c<<1)^0x04c11db7u:c<<1;}return c;}
void add_packet(B& out,unsigned pid,B section){
    auto c=crc(section);for(int n:{24,16,8,0})section.push_back(static_cast<unsigned char>(c>>n));
    if(section.size()>183)throw std::runtime_error("test section too large");out.push_back(0x47);out.push_back(static_cast<unsigned char>(0x40|(pid>>8)));out.push_back(static_cast<unsigned char>(pid));out.push_back(0x10);out.push_back(0);out.insert(out.end(),section.begin(),section.end());while(out.size()%188)out.push_back(0xff);
}
B fixture(){
    B ts;add_packet(ts,0,{0,0xb0,0x0d,0,1,0xc1,0,0,0,1,0xe1,0});
    add_packet(ts,256,{2,0xb0,0x17,0,1,0xc1,0,0,0xe1,1,0xf0,0,0x1b,0xe1,1,0xf0,0,0x0f,0xe1,2,0xf0,0});
    B s={0x42,0xf0,0,0,1,0xc1,0,0,0,1,0xff,0,1,0xfc,0x80,0x0a,0x48,8,1,0,5,'O','W','N','E','D'};s[2]=static_cast<unsigned char>(s.size()+4-3);add_packet(ts,17,std::move(s));return ts;
}
}
int main(){int n=0;auto check=[&](bool ok,const char* why){++n;if(!ok)throw std::runtime_error(why);};auto rejects=[&](auto fn,const char* why){bool bad=false;try{fn();}catch(...){bad=true;}check(bad,why);};try{
    auto master=parse_hls_manifest("#EXTM3U\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"stereo\",URI=\"audio.m3u8\"\n#EXT-X-STREAM-INF:BANDWIDTH=100000,RESOLUTION=640x360,CODECS=\"avc1.4d401e,mp4a.40.2\"\nlow.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1920x1080,CODECS=\"hvc1.1,ac-3\"\n../high.m3u8?token=x\n");
    check(master.master&&master.variants.size()==2&&master.external_audio,"Master variants and external audio");
    check(master.variants[1].bandwidth==2000000&&master.variants[1].resolution=="1920x1080","Advertised bandwidth and resolution");
    auto [v,a]=hls_codec_names(master.variants[0].codecs);check(v=="H.264"&&a=="AAC","Quoted CODECS list");
    auto media=parse_hls_manifest("#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-MEDIA-SEQUENCE:42\n#EXT-X-KEY:METHOD=AES-128,URI=\"key\"\n#EXTINF:6.0,\nfirst.ts\n#EXT-X-KEY:METHOD=NONE\n#EXT-X-MAP:URI=\"init.mp4\"\n#EXT-X-BYTERANGE:50@0\n#EXTINF:5.5,\nsecond.m4s\n#EXT-X-GAP\n#EXTINF:6,\nthird.ts\n#EXT-X-ENDLIST\n");
    check(!media.master&&!media.live&&media.sequence==42&&media.segments.size()==3,"VOD media sequence");
    check(media.encrypted&&media.segments[0].encrypted&&!media.segments[1].encrypted&&media.segments[1].has_map&&media.segments[1].byte_range&&media.segments[2].gap,"Encryption per segment, map, range and gap");
    auto lowlat=parse_hls_manifest("#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-PART:DURATION=0.5,URI=\"part.m4s\"\n");check(lowlat.has_parts&&lowlat.live&&lowlat.segments.empty(),"LL-HLS manifest without complete segment");
    rejects([]{parse_hls_manifest("#EXTM3U\n#EXTINF:-1,Channel\nhttps://example.test/live\n");},"Extended M3U is not HLS");
    rejects([]{parse_hls_manifest("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1,BANDWIDTH=2\nfoo\n");},"Duplicate attribute");
    rejects([]{parse_hls_manifest("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=10\n");},"Missing variant URI");
    rejects([]{parse_hls_manifest("#EXTM3U\n#EXT-X-TARGETDURATION:3\n#EXTINF:3,\nfile:///tmp/example\n#EXTINF:3,\n");},"Incomplete segment");
    auto base=Url::parse("https://example.test/path/deep/master.m3u8?secret=old");
    auto ref=same_origin_stream_ref(base,"../high.m3u8?token=new");check(ref&&ref->path=="/path/high.m3u8?token=new","Relative URI, no inherited secret query");
    ref=same_origin_stream_ref(base,"?token=next");check(ref&&ref->path=="/path/deep/master.m3u8?token=next","Query-only reference");
    check(!same_origin_stream_ref(base,"https://other.test/x")&&!same_origin_stream_ref(base,"http://example.test/x")&&!same_origin_stream_ref(base,"//other.test/x"),"Cross origin and TLS downgrade rejected");
    check(!same_origin_stream_ref(base,"/%2e%2e/x")&&!same_origin_stream_ref(base,"../../../x")&&!same_origin_stream_ref(base,"#fragment"),"Unsafe path rejected");
    auto ts=fixture();auto info=inspect_ts(ts);check(info.sync&&info.pat&&info.pmt&&info.video=="H.264"&&info.audio=="AAC","CRC-valid PAT and PMT codecs");
    check(info.service=="OWNED","SDT service descriptor");check(stream_sample_container(ts)=="MPEG-TS","MPEG-TS sample signature");
    ts[10]^=1;auto corrupt=inspect_ts(ts);check(corrupt.sync&&!corrupt.pat&&!corrupt.pmt,"CRC damage does not produce fake codec");
    check(stream_sample_container(B{0,0,0,8,'m','o','o','f'})=="MP4/fMP4","Fragmented MP4 signature");
    check(stream_sample_container(B{'<','h','t','m','l','>'}).empty(),"HTML not media");
    auto clear=fixture();check(complete_clear_ts(clear),"Complete clear MPEG-TS packets");
    auto bad=clear;bad[3]|=0x80;check(!complete_clear_ts(bad),"Scrambled TS rejected");
    bad=clear;bad[188+1]|=0x80;check(!complete_clear_ts(bad),"Transport error rejected");bad=clear;bad.pop_back();check(!complete_clear_ts(bad),"Truncated TS rejected");
    bad=clear;bad[3]=0x30;bad[4]=183;check(!complete_clear_ts(bad),"Invalid adaptation field rejected");
    auto rec=parse_hls_manifest("#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-MEDIA-SEQUENCE:5\n#EXTINF:6,\na.ts\n#EXTINF:6,\na.ts\n");validate_record_manifest(rec);
    check(first_unrecorded_segment(rec,{})==0&&first_unrecorded_segment(rec,6)==1&&first_unrecorded_segment(rec,7)==2,"Dedup by sequence, not repeated URI");
    rejects([&]{first_unrecorded_segment(rec,4);},"Live gap");rejects([&]{first_unrecorded_segment(rec,8);},"Live sequence reset");
    rejects([&]{validate_record_manifest(master);},"External audio forbidden");rejects([&]{validate_record_manifest(media);},"Encryption/mapping/gap forbidden");
    for(const auto& tag:{"#EXT-X-DISCONTINUITY","#EXT-X-DISCONTINUITY-SEQUENCE:1","#EXT-X-SKIP:SKIPPED-SEGMENTS=1","#EXT-X-MAP:URI=\"init.mp4\"","#EXT-X-BYTERANGE:100@0","#EXT-X-GAP"})
        rejects([&]{validate_record_manifest(parse_hls_manifest(std::string("#EXTM3U\n#EXT-X-TARGETDURATION:5\n")+tag+"\n#EXTINF:5,\nseg.ts\n"));},"Unsupported HLS recording tag");
    rejects([]{validate_record_manifest(parse_hls_manifest("#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXT-X-MEDIA-SEQUENCE:18446744073709551615\n#EXTINF:5,\nseg.ts\n"));},"Overflowing media sequence");
    auto continuity=parse_hls_manifest("#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXT-X-DISCONTINUITY-SEQUENCE:0\n#EXTINF:5,\nseg.ts\n#EXT-X-ENDLIST\n");validate_record_manifest(continuity);
    std::cout<<n<<" stream HLS/TS checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
