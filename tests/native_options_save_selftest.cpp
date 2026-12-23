#include "../src/native_options_save.hpp"
#include <iostream>
#include <string_view>
namespace ns=dfo115::native_options_save;
static void require(bool v,const char* why){if(!v)throw std::runtime_error(why);}
template<class F> static void reject(F f){
    bool failed=false;try{f();}catch(const std::runtime_error&){failed=true;}
    require(failed,"malformed or unsupported option save accepted");
}
int main(int argc,char** argv){
    try{
        if(argc!=1 && !(argc==2 && std::string_view(argv[1])=="--self-test"))
            throw std::runtime_error("usage: native_options_save_selftest [--self-test]");
        // Source-derived candidate, NOT a captured native client vector.
        ns::Bytes p(24,0);
        for(std::size_t i=0;i<13;++i)p[i]=static_cast<ns::byte>(0x80+i);
        p[13]=1;p[14]=1;p[15]=1;p[19]=198;p[21]=1;
        const auto r=ns::decode_request(p);
        require(r.opaque_prefix[0]==128 && r.opaque_prefix[12]==140,"opaque13 retained");
        require(ns::guide_value(r)==1,"native source-shaped request value");
        const ns::Bytes expected{1,1,1,0,0,0,0,1,0,1,0,0,0,198,0,1,0,0,0};
        require(ns::guide_success(r)==expected,"source reader-consumption ACK layout");
        auto zero=r;zero.entries[0].value=0;
        auto a=ns::guide_success(zero);require(a.size()==19 && a[15]==0,"persisted zero echo");
        for(std::size_t n=0;n<p.size();++n)
            reject([&]{(void)ns::decode_request(std::span<const ns::byte>(p).first(n));});
        for(const auto off: {13u,14u,15u,16u,17u,18u,23u}){
            auto bad=p;bad[off]=0xff;reject([&]{(void)ns::decode_request(bad);});
        }
        auto bad=p;bad[19]=0x1e;bad[20]=1;reject([&]{(void)ns::decode_request(bad);});
        bad=p;bad[21]=2;auto nonboolean=ns::decode_request(bad);
        reject([&]{(void)ns::guide_success(nonboolean);});
        bad=p;bad[19]=197;auto unrelated=ns::decode_request(bad);
        reject([&]{(void)ns::guide_success(unrelated);});
        bad.resize(32,0);bad[15]=2;bad[23]=197;
        reject([&]{(void)ns::decode_request(bad);}); //duplicate197
        bad[23]=198;auto mixed=ns::decode_request(bad);
        require(mixed.entries.size()==2,"inspect multi-entry without authorizing");
        reject([&]{(void)ns::guide_success(mixed);});

        // Semantics transcribed from the parent's CRC-verified r12 seq51 log.
        // NOT a full captured cipher/plaintext fixture: opaque13 is synthetic.
        ns::Request live_shape;
        live_shape.entries={{3,2},{147,65535},{148,33023},{149,65045},{150,33023},
            {151,280},{152,32770},{153,16},{154,32768},{155,65281},{156,33023},
            {157,65056},{158,33023},{161,65152},{162,33023},{163,65089},
            {164,33023},{191,65025},{192,33279},{198,1},{230,1}};
        ns::validate_supported(live_shape);
        ns::Bytes batch_plain(104,0);
        for(std::size_t i=0;i<13;++i)batch_plain[i]=static_cast<ns::byte>(0xa0+i);
        batch_plain[13]=1;batch_plain[14]=1;batch_plain[15]=21;
        for(std::size_t i=0;i<live_shape.entries.size();++i){
            const auto e=live_shape.entries[i];const auto o=19+4*i;
            batch_plain[o]=static_cast<ns::byte>(e.index);
            batch_plain[o+1]=static_cast<ns::byte>(e.index>>8);
            batch_plain[o+2]=static_cast<ns::byte>(e.value);
            batch_plain[o+3]=static_cast<ns::byte>(e.value>>8);
        }
        const auto decoded_batch=ns::decode_request(batch_plain);
        const auto batch_ack=ns::success_ack(decoded_batch);
        require(batch_ack.size()==139,"21-item ACK exact13+6N width");
        const ns::Bytes prefix{1,1,1,0,0,0,0,1,0,21,0,0,0};
        require(std::equal(prefix.begin(),prefix.end(),batch_ack.begin()),"multi ACK header count/valid");
        for(std::size_t i=0;i<live_shape.entries.size();++i){
            const auto e=live_shape.entries[i];const auto o=13+6*i;
            require(ns::detail::u16(batch_ack,o)==e.index,"multi ACK index order");
            require(ns::detail::u16(batch_ack,o+2)==e.value,"opaque u16 exact echo");
            require(ns::detail::u16(batch_ack,o+4)==0,"ignored item tail normalized");
        }
        auto invalid=live_shape;invalid.entries.push_back({263,0});
        reject([&]{(void)ns::success_ack(invalid);});
        invalid=live_shape;invalid.entries.push_back(live_shape.entries.front());
        reject([&]{ns::validate_supported(invalid);});
        invalid=live_shape;invalid.entries.front().index=286;
        reject([&]{(void)ns::success_ack(invalid);});
        invalid=live_shape;invalid.entries[19].value=65535;
        reject([&]{(void)ns::success_ack(invalid);});
        reject([&]{(void)ns::success_ack(ns::Request{});});
        ns::Request maximum;
        for(std::uint16_t i=0;i<286;++i)
            if(i!=263)maximum.entries.push_back({i,static_cast<std::uint16_t>(i==198?1:65535)});
        const auto maximum_ack=ns::success_ack(maximum);
        require(maximum_ack.size()==1723 && ns::detail::u32(maximum_ack,9)==285,"maximum ordinary batch");
        auto oversized=maximum;oversized.entries.push_back({0,0});oversized.entries.push_back({1,0});
        reject([&]{ns::validate_supported(oversized);});
        batch_plain.back()=1;reject([&]{(void)ns::decode_request(batch_plain);});
        std::cout<<"native options save: group1 batch ACK, transcribed21 and bounds PASS\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
