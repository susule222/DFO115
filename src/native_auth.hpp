#pragma once
#include "native_login_wire.hpp"
#include <optional>

namespace dfo115::native_login {
struct Credentials {
    std::string name,password;std::size_t opaque_tail_bytes;
    ~Credentials(){SecureZeroMemory(password.data(),password.size());}
};
struct WipePlain {Bytes& bytes;~WipePlain(){SecureZeroMemory(bytes.data(),bytes.size());}};
// Only the length-prefixed identity and password fields are established by the
// 2.38.8.22 synthetic capture. The remaining metadata is bounded, NOT interpreted
// as proof of device identity. This is an isolated compatibility endpoint only.
inline Credentials credentials(std::span<const byte> plain){
    if(plain.size()>1024 || plain.size()%8)throw std::runtime_error("CMD1 bounds");
    std::size_t cursor=0;
    auto field=[&](std::size_t maximum){
        if(cursor+4>plain.size())throw std::runtime_error("CMD1 missing length");
        const auto n=game_request::detail::u32le(plain.subspan(cursor,4));cursor+=4;
        if(!n || n>maximum || n>plain.size()-cursor)throw std::runtime_error("CMD1 field bounds");
        const auto bytes=plain.subspan(cursor,n);cursor+=n;
        for(auto b:bytes)if(b<0x21 || b>0x7e)throw std::runtime_error("CMD1 lab credential characters");
        return std::string(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    };
    auto name=field(64),password=field(128);
    const auto remaining=plain.size()-cursor;
    if(remaining<28 || remaining>64)throw std::runtime_error("CMD1 unknown metadata size");
    return {std::move(name),std::move(password),remaining};
}
class Authentication {
public:
    enum class Stage {precheck,login,authenticated,rejected};
private:
    Stage stage_=Stage::precheck;
    std::string identity_;
    std::optional<std::int64_t> account_;
public:
    Stage stage()const{return stage_;}
    std::optional<std::int64_t> account()const{return account_;}
    std::int64_t verified_account()const{
        if(stage_!=Stage::authenticated || !account_)throw std::runtime_error("native session not authenticated");
        return *account_;
    }
    void precheck(const game_request::Frame& f,std::span<const byte> plain){
        if(stage_!=Stage::precheck || f.kind!=1 || f.id!=1554 || f.sequence!=0){stage_=Stage::rejected;account_.reset();throw std::runtime_error("invalid precheck order");}
        try{identity_=precheck_name(plain);stage_=Stage::login;}catch(...){stage_=Stage::rejected;throw;}
    }
    template<class Verify>bool login(const game_request::Frame& f,std::span<const byte> plain,Verify verify){
        if(stage_!=Stage::login || f.kind!=1 || f.id!=1 || f.sequence!=1){stage_=Stage::rejected;account_.reset();throw std::runtime_error("invalid CMD1 order");}
        stage_=Stage::rejected;
        auto fields=credentials(plain);
        if(fields.name!=identity_)return false;
        account_=verify(fields.name,fields.password);
        SecureZeroMemory(fields.password.data(),fields.password.size());
        if(!account_)return false;
        stage_=Stage::authenticated;return true;
    }
};
inline Bytes login_success(std::uint32_t unix_seconds){
    Bytes ack(40,0);ack[0]=1;ack[1]=30;
    game_preface::detail::put_u32le(std::span<byte>(ack).subspan(5,4),unix_seconds);
    return ack;
}
}
