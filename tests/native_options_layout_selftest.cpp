#include "../src/native_options_layout.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string_view>

namespace no = dfo115::native_options;
static void require(bool value, const char* why) {
    if (!value) throw std::runtime_error(why);
}
int main(int argc, char** argv) {
    try {
        if (argc != 1 && !(argc == 2 && std::string_view(argv[1]) == "--self-test"))
            throw std::runtime_error("usage: native_options_layout_selftest [--self-test]");
        const auto fixture_path = std::filesystem::path(reinterpret_cast<const char8_t*>(__FILE__)).parent_path() /
            "fixtures" / "native-account-options115.bin";
        std::ifstream file(fixture_path, std::ios::binary);
        require(file.good(), "original115 read-only fixture missing");
        const no::Bytes fixture((std::istreambuf_iterator<char>(file)), {});
        const auto p = no::account_options();
        require(p.size() == 3648, "NOTI2826 native fixed width");
        require(p == fixture, "static constructor differs from original115 RPM fixture");
        require(std::count(p.begin(), p.end(), no::byte{0xff}) == 1472,
                "native sentinel count");
        require(std::count(p.begin(), p.end(), no::byte{0}) == 2176,
                "native zero count");
        require(p[0] == 0 && p[574+198] == 0 && p[398] == 255 && p[399] == 255,
                "baseline does not silently disable guide");
        for (const auto value : std::array<std::uint16_t,2>{0, 1}) {
            const auto q = no::account_options(value);
            require(q.size() == p.size() && q[0] == 1 && q[772] == 1 &&
                q[398] == value && q[399] == 0, "sparse stored option198 encoding");
            for (std::size_t i = 0; i < p.size(); ++i)
                if (i != 0 && i != 398 && i != 399 && i != 772)
                    require(q[i] == p[i], "override changed unrelated option bytes");
        }
        for (const auto bad : std::array<std::uint16_t,3>{2, 198, 65535}) {
            bool rejected = false;
            try { (void)no::account_options(bad); }
            catch (const std::runtime_error&) { rejected = true; }
            require(rejected, "non-boolean preference accepted");
        }
        const std::vector<std::pair<unsigned,unsigned>> multi{{147,65535},{198,1},{230,1},{285,33023}};
        const auto packed=no::account_options(multi);
        require(packed[0]==1,"batch validity");
        std::array<bool,3648> changed{};changed[0]=true;
        for(const auto& [index,value]:multi){
            require((unsigned(packed[2+index*2])|(unsigned(packed[3+index*2])<<8))==value&&packed[574+index]==1,"batch exact u16 value and presence");
            changed[2+index*2]=changed[3+index*2]=changed[574+index]=true;
        }
        for(std::size_t i=0;i<p.size();++i)if(!changed[i])require(p[i]==packed[i],"sparse batch preserves all other bytes");
        for(const auto& invalid:std::vector<std::vector<std::pair<unsigned,unsigned>>>{{{263,1}},{{286,1}},{{198,2}},{{1,0},{1,1}}}){
            bool rejected=false;try{(void)no::account_options(invalid);}catch(const std::runtime_error&){rejected=true;}require(rejected,"invalid batch rejected");
        }
        std::cout << "native options: original115 constructor fixture, sparse198 and validation PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n'; return 1;
    }
}
