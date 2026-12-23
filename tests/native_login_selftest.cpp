#include "../src/native_login_wire.hpp"
#include <iostream>
namespace nl=dfo115::native_login;
void require(bool b){if(!b)throw std::runtime_error("native login selftest mismatch");}
template<class F>void reject(F f){bool failed=false;try{f();}catch(const std::runtime_error&){failed=true;}require(failed);}
int main(){try{
    dfo115::game_preface::Seed seed{};
    for(std::size_t i=0;i<seed.size();++i)seed[i]=static_cast<nl::byte>(i%127+1);
    for(const std::uint16_t id:{std::uint16_t(1),std::uint16_t(1554),std::uint16_t(2),std::uint16_t(8),std::uint16_t(848),std::uint16_t(5),std::uint16_t(684),std::uint16_t(4),std::uint16_t(24),std::uint16_t(433),std::uint16_t(143),std::uint16_t(35),std::uint16_t(623),std::uint16_t(124),std::uint16_t(2826),std::uint16_t(2377),std::uint16_t(13),std::uint16_t(19),std::uint16_t(14),std::uint16_t(15)}){
        for(std::size_t size=1;size<=127;++size){
            nl::Bytes plain(size);for(std::size_t i=0;i<size;++i)plain[i]=static_cast<nl::byte>(i);
            const auto cipher=nl::crypt(seed,id,plain,true);
            plain.resize(cipher.size());require(nl::crypt(seed,id,cipher,false)==plain);
            const auto frame=nl::response(seed,id,plain);
            require(frame[0]==1 && frame[11]==dfo115::game_preface::checksum(std::span<const nl::byte>(frame).subspan(16)));
            nl::Bytes request(13,0);request[0]=1;request[1]=static_cast<nl::byte>(id);request[2]=static_cast<nl::byte>(id>>8);
            request[11]=3;request.insert(request.end(),cipher.begin(),cipher.end());
            dfo115::game_preface::detail::put_u32le(std::span<nl::byte>(request).subspan(3,4),static_cast<std::uint32_t>(request.size()));
            nl::Bytes check{3,0};check.insert(check.end(),plain.begin(),plain.end());request[7]=dfo115::game_preface::checksum(check);
            require(nl::request(seed,dfo115::game_request::parse_frame(request))==plain);
            request[7]^=1;reject([&]{nl::request(seed,dfo115::game_request::parse_frame(request));});
        }
    }
    const nl::Bytes p{3,0,0,0,'l','a','b',0,0,0,0,0,0,0,0,0};
    require(nl::crypt(seed,39,p,true)==nl::crypt(seed,2377,p,true));
    for(const auto id:{3u,45u})require(nl::crypt(seed,static_cast<std::uint16_t>(id),p,true)==nl::crypt(seed,143,p,true));
    require(nl::crypt(seed,38,std::span(p).first(7),true)==nl::crypt(seed,24,std::span(p).first(7),true));
    require(nl::crypt(seed,38,std::span(p).first(3),true).size()==4);
    require(nl::crypt(seed,30,std::span(p).first(5),true)==nl::crypt(seed,2,std::span(p).first(5),true));
    require(nl::crypt(seed,28,std::span<const nl::byte>(p).first(8),true).size()==16);
    { // Independent block vector, including decrypt and the byte order.
      std::array<nl::byte,16> k{},b{},out{},back{};
      for(unsigned i=0;i<16;++i){k[i]=static_cast<nl::byte>(i);b[i]=static_cast<nl::byte>(i*7);}
      const std::array<nl::byte,16> expected{0x8c,0xd9,0x6b,0x83,0x44,0xfc,0x13,0x31,0x9f,0x3a,0xe3,0x48,0xc9,0x37,0x88,0x89};
      dfo115::area::Cipher c(k);c.encrypt(b,out);require(out==expected);c.decrypt(expected,back);require(back==b);
    }
    for(const auto& [opcode,known,fields] : std::array<std::array<std::uint16_t,3>,3>{{{27,13,36},{28,14,41},{29,15,107}}}){
        nl::Bytes canary(fields);for(std::size_t i=0;i<canary.size();++i)canary[i]=static_cast<nl::byte>((i+1)*7);
        const auto frame=nl::response(seed,opcode,canary,0);
        const auto ciphertext=std::span<const nl::byte>(frame).subspan(16);
        require(frame[0]==0&&frame[1]==opcode&&frame[2]==0&&frame[11]==dfo115::game_preface::checksum(ciphertext));
        const auto by_known_slot=nl::crypt(seed,known,canary,true);
        require(std::equal(ciphertext.begin(),ciphertext.end(),by_known_slot.begin(),by_known_slot.end()));
        require(ciphertext.size()==((fields+std::size_t{7})/8)*8);
        canary.resize(ciphertext.size());require(nl::crypt(seed,opcode,ciphertext,false)==canary);
    }
    require(nl::precheck_name(p)=="lab");
    auto bad=p;bad[0]=64;reject([&]{nl::precheck_name(bad);});
    // Full 14-slot id % 14 cipher dispatch (including Twofish slot 3, KASUMI slot 6, Multi2 slot 13);
    // command admission is enforced by NativeSession.
    require(nl::crypt(seed,17,p,true)==nl::crypt(seed,3,p,true));
    require(nl::crypt(seed,31,p,true)==nl::crypt(seed,3,p,true));
    require(nl::crypt(seed,59,p,true)==nl::crypt(seed,3,p,true));
    require(nl::crypt(seed,475,p,true)==nl::crypt(seed,13,p,true));
    {
        const auto k6=nl::crypt(seed,6,p,true);
        require(k6.size()==p.size()&&nl::crypt(seed,6,k6,false)==p);
    }
    reject([&]{nl::crypt(seed,1,std::span<const nl::byte>(p).first(7),false);});
    std::cout<<"{\"self_test\":true,\"roundtrips\":2540,\"bad_checksum_rejected\":true,\"account_authenticated\":false}\n";
    return 0;
}catch(const std::exception&e){std::cerr<<e.what();return 1;}}
