#include "http.hpp"
#include "store.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <optional>
#include <stdexcept>

namespace {
using namespace dfo;
using Clock = std::chrono::steady_clock;
constexpr auto session_ttl = std::chrono::minutes(30);
constexpr std::size_t max_sessions = 256;
constexpr std::string_view zone = "development-room";
struct Session {
    std::int64_t account;
    Clock::time_point expires;
    std::optional<std::int64_t> role;
};

bool local_name(std::string_view s, std::size_t min, std::size_t max) {
    return s.size() >= min && s.size() <= max && std::all_of(s.begin(),s.end(),[](char c) {
        return (c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') || c=='_';
    });
}
std::string_view required(const Fields& fields, std::string_view key) {
    const auto it = fields.find(key);
    if (it == fields.end()) throw HttpError{400,"missing_field"};
    return it->second;
}
template <class N> N integer(std::string_view val, N low, N high) {
    N number{};
    const auto* end = val.data() + val.size();
    const auto result = std::from_chars(val.data(),end,number);
    if (result.ec != std::errc{} || result.ptr != end || number < low || number > high)
        throw HttpError{400,"invalid_number"};
    return number;
}
std::string format(const LocalRole& role, int level_override = -1) {
    const int eff_level = level_override > 0 ? level_override : role.level;
    return "{\"id\":" + std::to_string(role.id) + ",\"name\":" + quote(role.name) +
        ",\"level\":" + std::to_string(eff_level) + ",\"zone\":" + quote(zone) +
        ",\"x\":" + std::to_string(role.x) + ",\"y\":" + std::to_string(role.y) + "}";
}
class Gateway final {
public:
    explicit Gateway(const std::filesystem::path& db): store_(db) {}
    Response route(const Request& q) {
        if (q.method=="GET" && q.path=="/health")
            return {200,R"({"status":"ready","service":"dfo115us-local","core":"C++20","target_build":"2.38.8.22","api":"local-dev-api/1","native_dfo":false,"catalog":"development_fixture","store":"sqlite"})"};
        if (q.path=="/v1/native") throw HttpError{501,"native_adapter_unverified"};
        if (q.method=="POST" && (q.path=="/v1/accounts" || q.path=="/v1/session"))
            return account_api(q);
        if (q.method=="GET" && q.path=="/v1/channels") {
            (void)session(q);
            return {200,R"({"channels":[{"id":1,"name":"Local Development","native_dfo":false}]})"};
        }
        if (q.path=="/v1/characters") return characters(q);
        if (q.method=="POST" && q.path=="/v1/enter") {
            const auto s = session(q);
            const auto fields = parse_form(q);
            if (fields.size() != 2) throw HttpError{400,"expected_channel_and_character"};
            const auto channel = integer(required(fields,"channel"),1,65535);
            const auto id = integer<std::int64_t>(required(fields,"character"),1,INT64_MAX);
            if (channel != 1) throw HttpError{404,"channel_not_found"};
            const auto role = store_.role(s.account,id);
            if (!role) throw HttpError{404,"character_not_found"};
            {
                const std::scoped_lock lock(mu_);
                const auto it = sessions_.find(token(q));
                if (it == sessions_.end() || it->second.expires <= Clock::now())
                    throw HttpError{401,"session_expired"};
                it->second.role = id;
            }
            return {200,format(*role)};
        }
        if (q.path=="/v1/world") {
            const auto s = session(q);
            if (!s.role) throw HttpError{409,"character_not_selected"};
            if (q.method=="GET") {
                const auto role = store_.role(s.account,*s.role);
                if (!role) throw HttpError{404,"character_not_found"};
                int eff_level = role->level;
                try { eff_level = store_.load_character_profile(s.account, role->id).level; } catch (...) {}
                return {200,format(*role, eff_level)};
            }
            const auto fields = parse_form(q);
            if (fields.size() != 2) throw HttpError{400,"expected_xy"};
            const auto role = store_.checkpoint(s.account,*s.role,
                integer(required(fields,"x"),-4096,4096),integer(required(fields,"y"),-4096,4096));
            if (!role) throw HttpError{404,"character_not_found"};
            int eff_level = role->level;
            try { eff_level = store_.load_character_profile(s.account, role->id).level; } catch (...) {}
            return {200,format(*role, eff_level)};
        }
        if (q.method=="POST" && q.path=="/v1/logout") {
            const std::scoped_lock lock(mu_);
            sessions_.erase(token(q));
            return {200,R"({"logged_out":true})"};
        }
        throw HttpError{404,"not_found"};
    }
private:
    Store store_;
    std::mutex mu_;
    std::map<std::string,Session,std::less<>> sessions_;

    static std::string token(const Request& q) {
        const auto it = q.headers.find("authorization");
        if (it == q.headers.end() || it->second.size()!=71 || !it->second.starts_with("Bearer "))
            throw HttpError{401,"bearer_required"};
        return it->second.substr(7);
    }
    Session session(const Request& q) {
        const std::scoped_lock lock(mu_);
        const auto it = sessions_.find(token(q));
        if (it == sessions_.end() || it->second.expires <= Clock::now())
            throw HttpError{401,"invalid_session"};
        return it->second;
    }
    Response account_api(const Request& q) {
        const auto args = parse_form(q);
        if (args.size() != 2) throw HttpError{400,"expected_username_and_password"};
        const auto name = required(args,"username");
        const auto password = required(args,"password");
        if (!local_name(name,3,24) || password.size() < 12 || password.size() > 128)
            throw HttpError{400,"invalid_credentials_format"};
        if (q.path=="/v1/accounts") {
            try {
                const auto id = store_.register_account(name,password);
                return {201,"{\"account\":" + std::to_string(id) + "}"};
            } catch (const Conflict&) { throw HttpError{409,"account_exists"}; }
        }
        const auto id = store_.authenticate(name,password);
        if (!id) throw HttpError{401,"invalid_credentials"};
        const auto key = secure_token();
        {
            const std::scoped_lock lock(mu_);
            const auto now = Clock::now();
            std::erase_if(sessions_,[now](const auto& pair){return pair.second.expires <= now;});
            if (sessions_.size() >= max_sessions) throw HttpError{503,"session_limit"};
            if (!sessions_.emplace(key,Session{*id,now+session_ttl,{}}).second)
                throw std::runtime_error("session identity collision");
        }
        return {200,"{\"token\":" + quote(key) + ",\"expires_in\":1800}"};
    }
    Response characters(const Request& q) {
        const auto s = session(q);
        if (q.method=="POST") {
            const auto fields = parse_form(q);
            if (fields.size()!=1) throw HttpError{400,"expected_character_name"};
            const auto name = required(fields,"name");
            if (!local_name(name,2,16)) throw HttpError{400,"invalid_character_name"};
            try {
                const auto id = store_.create_role(s.account,name);
                return {201,"{\"id\":" + std::to_string(id) + "}"};
            } catch (const Conflict&) { throw HttpError{409,"name_exists_or_character_limit"}; }
        }
        const auto roles = store_.roles(s.account);
        std::string json = "{\"characters\":[";
        for (std::size_t i=0; i<roles.size(); ++i) {
            if (i) json += ',';
            int eff_level = roles[i].level;
            try { eff_level = store_.load_character_profile(s.account, roles[i].id).level; } catch (...) {}
            json += format(roles[i], eff_level);
        }
        return {200,json+"]}"};
    }
};
}

int wmain(int argc, wchar_t** argv) {
    try {
        std::filesystem::path runtime=L"runtime";
        std::uint16_t port=11580;
        bool runtime_seen=false, port_seen=false;
        for (int i=1; i<argc; ++i) {
            const std::wstring_view arg(argv[i]);
            if (arg==L"--help" && argc==2) {
                std::cout << "dfo115us [--runtime PATH] [--port 11580|0]\nOnly listens on 127.0.0.1; development API, not native game wire.\n";
                return 0;
            }
            if (arg==L"--runtime" && !runtime_seen && i+1<argc) {
                runtime=argv[++i];
                runtime_seen=true;
            } else if (arg==L"--port" && !port_seen && i+1<argc) {
                const std::wstring_view p(argv[++i]);
                if (p.empty() || p.size()>5 ||
                    !std::all_of(p.begin(),p.end(),[](wchar_t c){return c>=L'0' && c<=L'9';}))
                    throw std::runtime_error("invalid port");
                const auto n=std::stoul(std::wstring(p));
                if (n>65535) throw std::runtime_error("invalid port");
                port=static_cast<std::uint16_t>(n);
                port_seen=true;
            } else throw std::runtime_error("invalid command line, use --help");
        }
        if (runtime.empty()) throw std::runtime_error("invalid runtime path");
        std::filesystem::create_directories(runtime);
        Gateway gateway(runtime/"dfo115us.sqlite");
        serve(port,[&](const dfo::Request& request){return gateway.route(request);});
        return 0;
    } catch(const std::exception& e) {
        std::cerr << "START/STOP ERROR: " << e.what() << '\n';
        return 1;
    }
}
