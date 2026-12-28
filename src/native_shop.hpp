#pragma once
// DFO 115US (2.38.8.22) Cash Shop, Mileage Shop, NPC Shop, Buyback, and Booster Box
// catalog & binary wire codecs. Every opcode layout verified against DFO.exe 2.38.8.22.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "native_inventory_layout.hpp"

namespace dfo115::native_shop {
using byte = std::uint8_t;
using Bytes = std::vector<byte>;

namespace detail {
inline void put16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<byte>(v));
    out.push_back(static_cast<byte>(v >> 8));
}
inline void put32(Bytes& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
inline void put64(Bytes& out, std::uint64_t v) {
    for (unsigned i = 0; i < 8; ++i) out.push_back(static_cast<byte>(v >> (8 * i)));
}
inline std::uint16_t get16(std::span<const byte> p, std::size_t at) {
    return static_cast<std::uint16_t>(p[at] | (static_cast<std::uint16_t>(p[at + 1]) << 8));
}
inline std::uint32_t get32(std::span<const byte> p, std::size_t at) {
    return static_cast<std::uint32_t>(p[at]) |
           (static_cast<std::uint32_t>(p[at + 1]) << 8) |
           (static_cast<std::uint32_t>(p[at + 2]) << 16) |
           (static_cast<std::uint32_t>(p[at + 3]) << 24);
}
inline std::uint32_t parse_u32(std::string_view sv) {
    std::uint32_t v = 0;
    for (char c : sv) {
        if (c < '0' || c > '9') return 0;
        v = v * 10u + static_cast<std::uint32_t>(c - '0');
    }
    return v;
}
inline std::vector<std::string_view> split_tsv(std::string_view line) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    while (start <= line.size()) {
        const auto tab = line.find('\t', start);
        if (tab == std::string_view::npos) {
            out.push_back(line.substr(start));
            break;
        }
        out.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return out;
}
} // namespace detail

struct CashProduct {
    std::uint8_t kind{}; // 0 = CERA/Gold/Event/Avatar, 1 = Mileage Shop
    std::uint32_t goods_no{};
    std::uint32_t item_id{};
    std::uint32_t count{1};
    std::uint32_t cera_price{};
    std::uint32_t gold_price{};
    std::uint32_t mileage_price{};
    std::uint32_t bonus_mileage{};
    bool is_avatar{};
    std::uint32_t limit_type{};
    std::uint32_t limit_count{};
    std::string section;
};

struct NpcPrice {
    std::uint32_t buy_price{};
    std::uint32_t sell_price{};
    char category{'S'}; // 'S' stackable, 'E' equipment
};

struct BoosterReward {
    std::uint32_t item_id{};
    std::uint32_t count{1};
};

struct BoosterDef {
    std::uint32_t box_item_id{};
    std::string mode; // "pkg", "bst", "sel", "rnd"
    std::uint32_t select_num{};
    std::vector<BoosterReward> rewards;
};

struct ContractDef {
    std::uint32_t item_id{};
    std::uint8_t contract_type{};
    std::uint64_t duration_seconds{};
};

class Catalog {
public:
    bool load_cashshop(const std::filesystem::path& path) {
        std::ifstream f(path);
        if (!f) return false;
        std::string line;
        std::size_t loaded = 0;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            const auto cols = detail::split_tsv(line);
            if (cols.size() < 11) continue;
            CashProduct p;
            p.kind = static_cast<std::uint8_t>(detail::parse_u32(cols[0]) != 0 ? 1 : 0);
            p.goods_no = detail::parse_u32(cols[1]);
            p.item_id = detail::parse_u32(cols[2]);
            p.count = std::max<std::uint32_t>(1u, detail::parse_u32(cols[3]));
            p.cera_price = detail::parse_u32(cols[4]);
            p.gold_price = detail::parse_u32(cols[5]);
            p.mileage_price = detail::parse_u32(cols[6]);
            p.bonus_mileage = detail::parse_u32(cols[7]);
            p.is_avatar = detail::parse_u32(cols[8]) != 0;
            p.limit_type = detail::parse_u32(cols[9]);
            p.limit_count = detail::parse_u32(cols[10]);
            if (cols.size() >= 12) p.section.assign(cols[11]);
            if (p.goods_no == 0 || p.item_id == 0) continue;
            cash_by_key_[make_key(p.kind, p.goods_no)] = std::move(p);
            ++loaded;
        }
        return loaded > 0;
    }

    bool load_npcshops(const std::filesystem::path& path) {
        std::ifstream f(path);
        if (!f) return false;
        std::string line;
        std::size_t loaded = 0;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            const auto cols = detail::split_tsv(line);
            if (cols.size() < 3) continue;
            const auto id = detail::parse_u32(cols[0]);
            if (id == 0) continue;
            NpcPrice np;
            np.buy_price = detail::parse_u32(cols[1]);
            np.sell_price = detail::parse_u32(cols[2]);
            if (cols.size() >= 4 && !cols[3].empty()) np.category = cols[3][0];
            npc_prices_[id] = np;
            ++loaded;
        }
        return loaded > 0;
    }

    bool load_boosters(const std::filesystem::path& path) {
        std::ifstream f(path);
        if (!f) return false;
        std::string line;
        std::size_t loaded = 0;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            const auto cols = detail::split_tsv(line);
            if (cols.size() < 4) continue;
            BoosterDef b;
            b.box_item_id = detail::parse_u32(cols[0]);
            b.mode.assign(cols[1]);
            b.select_num = detail::parse_u32(cols[2]);
            std::string_view spec = cols[3];
            std::size_t pos = 0;
            while (pos < spec.size()) {
                const auto comma = spec.find(',', pos);
                const auto tok = (comma == std::string_view::npos) ? spec.substr(pos) : spec.substr(pos, comma - pos);
                const auto colon = tok.find(':');
                if (colon != std::string_view::npos) {
                    const auto iid = detail::parse_u32(tok.substr(0, colon));
                    const auto cnt = std::max<std::uint32_t>(1u, detail::parse_u32(tok.substr(colon + 1)));
                    if (iid > 0) b.rewards.push_back({iid, cnt});
                }
                if (comma == std::string_view::npos) break;
                pos = comma + 1;
            }
            if (b.box_item_id > 0 && !b.rewards.empty()) {
                boosters_[b.box_item_id] = std::move(b);
                ++loaded;
            }
        }
        return loaded > 0;
    }

    bool load_contracts(const std::filesystem::path& path) {
        std::ifstream f(path);
        if (!f) return false;
        std::string line;
        std::size_t loaded = 0;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            const auto cols = detail::split_tsv(line);
            if (cols.size() < 3) continue;
            ContractDef c;
            c.item_id = detail::parse_u32(cols[0]);
            const auto ct = detail::parse_u32(cols[1]);
            std::uint64_t dur = 0;
            bool dur_ok = !cols[2].empty();
            for (char ch : cols[2]) {
                if (ch < '0' || ch > '9') { dur_ok = false; break; }
                dur = dur * 10ull + static_cast<std::uint64_t>(ch - '0');
            }
            if (!dur_ok || c.item_id == 0 || ct == 0 || ct > 135u || dur == 0) continue;
            c.contract_type = static_cast<std::uint8_t>(ct);
            c.duration_seconds = dur;
            contracts_[c.item_id] = c;
            ++loaded;
        }
        return loaded > 0;
    }

    const CashProduct* find_cash_product(std::uint8_t kind, std::uint32_t goods_no) const {
        if (auto it = cash_by_key_.find(make_key(kind, goods_no)); it != cash_by_key_.end())
            return &it->second;
        const std::uint8_t other = kind ? 0 : 1;
        if (auto it = cash_by_key_.find(make_key(other, goods_no)); it != cash_by_key_.end())
            return &it->second;
        return nullptr;
    }

    std::optional<NpcPrice> find_npc_price(std::uint32_t item_id) const {
        if (auto it = npc_prices_.find(item_id); it != npc_prices_.end())
            return it->second;
        return std::nullopt;
    }

    const BoosterDef* find_booster(std::uint32_t box_item_id) const {
        if (auto it = boosters_.find(box_item_id); it != boosters_.end())
            return &it->second;
        return nullptr;
    }

    const ContractDef* find_contract(std::uint32_t item_id) const {
        if (auto it = contracts_.find(item_id); it != contracts_.end())
            return &it->second;
        return nullptr;
    }

    void add_cash_product_for_test(CashProduct p) {
        cash_by_key_[make_key(p.kind, p.goods_no)] = std::move(p);
    }
    void add_npc_price_for_test(std::uint32_t item_id, NpcPrice np) {
        npc_prices_[item_id] = np;
    }
    void add_booster_for_test(BoosterDef b) {
        boosters_[b.box_item_id] = std::move(b);
    }
    void add_contract_for_test(ContractDef c) {
        contracts_[c.item_id] = c;
    }

    std::size_t cash_count() const { return cash_by_key_.size(); }
    std::size_t npc_count() const { return npc_prices_.size(); }
    std::size_t booster_count() const { return boosters_.size(); }
    std::size_t contract_count() const { return contracts_.size(); }

private:
    static std::uint64_t make_key(std::uint8_t kind, std::uint32_t goods_no) {
        return (static_cast<std::uint64_t>(kind) << 32) | goods_no;
    }
    std::unordered_map<std::uint64_t, CashProduct> cash_by_key_;
    std::unordered_map<std::uint32_t, NpcPrice> npc_prices_;
    std::unordered_map<std::uint32_t, BoosterDef> boosters_;
    std::unordered_map<std::uint32_t, ContractDef> contracts_;
};

// --- Cash Shop / Mileage Shop Requests & Responses ---

struct CeraBuyOption {
    std::uint32_t id{};
    std::uint8_t value{};
};

struct CeraBuyEmblem {
    std::uint32_t id{};
    std::uint16_t x{};
    std::uint16_t y{};
};

struct CeraBuyItem {
    std::uint8_t pay_type{};
    std::uint8_t sub_flag{};
    std::uint32_t goods_no{};
    std::uint32_t quantity{1};
    std::vector<CeraBuyOption> options;
    std::vector<CeraBuyEmblem> emblems;
};

struct CeraBuyRequest {
    std::uint8_t is_mileage{};
    std::uint8_t is_gift{};
    std::string recipient;
    std::uint8_t gift_flag{};
    std::vector<CeraBuyItem> items;
};

// Compatible with BOTH 115US CMD 64 (0x40) sender formats:
//  1) Standard/cart/gift (0x14093b9e0): u8 is_mileage, u8 is_gift, [gift str+u8], u8 count,
//     count * (u8 pay_type, u8 sub_flag, u32 goods_no, u32 qty, u8 opt_n, opts, u8 emb_n, embs)
//  2) Quick single-buy (0x1447e54c8): 11B padded to 16B:
//     u8(0), u8(0), u8(1), u8(0), u8(0), u32 goods_no, u8(0), u8(0)
inline std::optional<CeraBuyRequest> decode_cera_buy_request(std::span<const byte> raw) {
    if (raw.size() < 11) return std::nullopt;
    CeraBuyRequest req;
    std::size_t off = 0;
    req.is_mileage = raw[off++];
    req.is_gift = raw[off++];
    if (req.is_gift == 1) {
        if (off + 4 > raw.size()) return std::nullopt;
        const std::uint32_t slen = detail::get32(raw, off);
        off += 4;
        if (slen > 128 || off + slen + 1 > raw.size()) return std::nullopt;
        req.recipient.assign(reinterpret_cast<const char*>(raw.data() + off), slen);
        off += slen;
        req.gift_flag = raw[off++];
    } else if (req.is_gift != 0) {
        return std::nullopt;
    }
    if (off >= raw.size()) return std::nullopt;
    const std::uint8_t count = raw[off++];
    if (count == 0 || count > 64) return std::nullopt;

    // Detect 11-byte quick-buy format (possibly zero-padded to 16 bytes)
    if (req.is_gift == 0 && count == 1 && raw.size() <= 16 && off + 8 <= raw.size()) {
        const bool tail_all_zero = std::all_of(raw.begin() + static_cast<std::ptrdiff_t>(off + 6), raw.end(),
                                               [](byte b) { return b == 0; });
        if (raw.size() == 11 || tail_all_zero) {
            CeraBuyItem it;
            it.pay_type = raw[off];
            it.sub_flag = raw[off + 1];
            it.goods_no = detail::get32(raw, off + 2);
            it.quantity = 1;
            if (it.goods_no == 0) return std::nullopt;
            req.items.push_back(std::move(it));
            return req;
        }
    }

    req.items.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        if (off + 12 > raw.size()) return std::nullopt;
        CeraBuyItem it;
        it.pay_type = raw[off++];
        it.sub_flag = raw[off++];
        it.goods_no = detail::get32(raw, off);
        off += 4;
        it.quantity = detail::get32(raw, off);
        off += 4;
        if (it.quantity == 0) it.quantity = 1;
        if (it.quantity > 999) it.quantity = 999;
        if (it.goods_no == 0) return std::nullopt;

        const std::uint8_t opt_n = raw[off++];
        if (opt_n > 32 || off + static_cast<std::size_t>(opt_n) * 5u > raw.size()) return std::nullopt;
        for (std::uint8_t j = 0; j < opt_n; ++j) {
            const auto oid = detail::get32(raw, off);
            const auto oval = raw[off + 4];
            off += 5;
            it.options.push_back({oid, oval});
        }
        if (off >= raw.size()) return std::nullopt;
        const std::uint8_t emb_n = raw[off++];
        if (emb_n > 32 || off + static_cast<std::size_t>(emb_n) * 8u > raw.size()) return std::nullopt;
        for (std::uint8_t j = 0; j < emb_n; ++j) {
            const auto eid = detail::get32(raw, off);
            const auto ex = detail::get16(raw, off + 4);
            const auto ey = detail::get16(raw, off + 6);
            off += 8;
            it.emblems.push_back({eid, ex, ey});
        }
        req.items.push_back(std::move(it));
    }
    return req;
}

// ACK 64 (0x40, handler 0x1453586c0) success
inline Bytes encode_cera_buy_ack(std::uint32_t shop_mode, std::uint32_t goods_no,
                                 std::uint32_t batch_idx, std::uint32_t batch_total,
                                 std::uint32_t price, std::uint32_t qty,
                                 std::uint32_t pay_type = 0, std::uint8_t flag = 0,
                                 std::uint8_t receipt_flag = 0) {
    Bytes out;
    out.push_back(1); // ok
    out.push_back(flag);
    detail::put32(out, shop_mode);   // [rbp-0x78]
    detail::put32(out, goods_no);    // [rsp+0x70]
    detail::put32(out, batch_idx);   // [rbp-0x80]
    detail::put32(out, batch_total); // [rsp+0x54]
    detail::put32(out, 0);           // [rsp+0x78] reserved
    detail::put16(out, 0);           // sub_count = 0
    if (batch_idx == batch_total) {
        detail::put32(out, 0xffffffffu); // bonus_item = none
        detail::put32(out, 0u);          // bonus_count
    }
    detail::put32(out, pay_type);    // [rsp+0x5c]
    detail::put32(out, price);       // [rbp-0x68]
    detail::put32(out, 0);           // [rsp+0x64] extra
    detail::put32(out, qty);         // [rsp+0x60] bought_qty
    out.push_back(receipt_flag);     // [rsp+0x51]
    return out;
}

// ACK 64 failure: u8(0), u16 error_code (closes UI 0xb3b)
inline Bytes encode_cera_buy_refused(std::uint16_t error_code) {
    Bytes out{0};
    detail::put16(out, error_code);
    return out;
}

// NOTI 53 (0x35, handler 0x1453ef620): sync CERA balance (global 0x14f20e6a0, CostType 4)
// Third u32 sets CashShopWindow+0x31b4c via 0x1447dad00 (0 = privilege blocked, 1 = allowed).
inline Bytes encode_noti53_cera_balance(std::uint32_t cera, bool silent = true, std::uint32_t account_privilege = 1u) {
    Bytes out;
    out.push_back(silent ? 1 : 0);
    detail::put32(out, cera);
    detail::put32(out, account_privilege);
    return out;
}

// NOTI 413 (0x19d, handler 0x1453cad30): sync Mileage M balance (global 0x14f20e6a8, CostType 5)
inline Bytes encode_noti413_mileage_balance(std::uint32_t mileage, std::uint8_t flag = 0) {
    Bytes out;
    out.push_back(flag);
    detail::put32(out, mileage);
    detail::put32(out, mileage);
    return out;
}

// NOTI 524 (0x20c, handler 0x1453dd010): mileage gain popup notification
inline Bytes encode_noti524_mileage_gain(std::uint32_t old_mileage, std::uint32_t new_mileage, std::uint8_t reason = 0) {
    Bytes out;
    out.push_back(reason);
    detail::put32(out, old_mileage);
    detail::put32(out, new_mileage);
    detail::put32(out, new_mileage);
    return out;
}

// NOTI 693 (0x2b5, handler 0x1453b72d0): cash shop purchase limit counts
inline Bytes encode_noti693_buy_limits(std::uint8_t mode,
                                       const std::vector<std::pair<std::uint32_t, std::uint32_t>>& counts) {
    Bytes out;
    out.push_back(mode);
    const std::size_t n = std::min<std::size_t>(counts.size(), 255);
    out.push_back(static_cast<byte>(n));
    for (std::size_t i = 0; i < n; ++i) {
        detail::put32(out, counts[i].first);
        detail::put32(out, counts[i].second);
    }
    return out;
}

// NOTI 68 (0x44, handler 0x1453ef800): sold-out / hidden goods list
inline Bytes encode_noti68_soldout_list(bool reset, const std::vector<std::uint32_t>& goods_nos) {
    Bytes out;
    out.push_back(reset ? 1 : 0);
    const std::size_t n = std::min<std::size_t>(goods_nos.size(), 65535);
    detail::put16(out, static_cast<std::uint16_t>(n));
    for (std::size_t i = 0; i < n; ++i) detail::put32(out, goods_nos[i]);
    return out;
}

// ACK 200 (0xc8, handler 0x14535d3a0): cash shop extra points
inline Bytes encode_ack200_cera_point(std::uint32_t val_a = 0, std::uint32_t val_b = 0) {
    Bytes out{1};
    detail::put32(out, val_a);
    detail::put32(out, val_b);
    return out;
}

// ACK 252 (0xfc, handler 0x145359450): pre-buy check ok (closes 0xb3b)
inline Bytes encode_ack252_prebuy_ok(std::uint32_t a = 0, std::uint32_t b = 0, std::uint32_t c = 0) {
    Bytes out{1};
    detail::put32(out, a);
    detail::put32(out, b);
    detail::put32(out, c);
    return out;
}

// ACK 2122 (0x84a, handler 0x145391be0): u8 ok(1) + u32 byte_len + bytes
inline Bytes encode_ack2122_shop_url(std::string_view url = "") {
    Bytes out{1};
    detail::put32(out, static_cast<std::uint32_t>(url.size()));
    out.insert(out.end(), url.begin(), url.end());
    return out;
}

// NOTI 13 space=1 (handler 0x1453c65dd): avatar inventory snapshot
// Verified 115US 2.38.8.22: each space=1 record is 181B + 12B avatar trailer
// (u32 Trailer1 @ 0x1453c71bc, u32 Trailer2 @ 0x1453c71da, u32 extra @ 0x1453c71fb).
inline Bytes encode_noti13_avatar_bag(std::span<const native_inventory::OrdinaryItem> items,
                                      std::uint16_t expanded_slots = 0,
                                      std::span<const std::uint32_t> option_vals = {},
                                      std::span<const std::int64_t> expire_unix = {}) {
    Bytes out;
    out.push_back(1); // space = 1 (avatar)
    detail::put16(out, expanded_slots);
    const std::size_t n = std::min<std::size_t>(items.size(), 256);
    detail::put16(out, static_cast<std::uint16_t>(n));
    out.reserve(5 + n * (native_inventory::ordinary_record_size + 12));
    for (std::size_t i = 0; i < n; ++i) {
        const auto row = native_inventory::ordinary_record(items[i]);
        out.insert(out.end(), row.begin(), row.end());
        const std::uint32_t opt = (i < option_vals.size()) ? option_vals[i] : 0u;
        const std::uint32_t exp = (i < expire_unix.size() && expire_unix[i] > 0 && expire_unix[i] <= 0x7fffffffll)
            ? static_cast<std::uint32_t>(expire_unix[i]) : 0u;
        detail::put32(out, opt);
        detail::put32(out, exp);
        detail::put32(out, 0u);
    }
    return out;
}

// NOTI 14 (handler 0x1453da1f0): incremental item update for space 0, 1, or 0x21
inline Bytes encode_noti14_items(std::uint8_t space, std::span<const native_inventory::OrdinaryItem> items) {
    Bytes out;
    out.push_back(space);
    const std::size_t n = std::min<std::size_t>(items.size(), 256);
    detail::put16(out, static_cast<std::uint16_t>(n));
    const bool has_avatar_trailer = (space == 1 || space == 0x21);
    out.reserve(3 + n * (native_inventory::ordinary_record_size + (has_avatar_trailer ? 12 : 0)));
    for (std::size_t i = 0; i < n; ++i) {
        const auto row = native_inventory::ordinary_record(items[i]);
        out.insert(out.end(), row.begin(), row.end());
        if (has_avatar_trailer) out.insert(out.end(), 12, 0);
    }
    return out;
}

// --- NPC Shop Requests & Responses (115US 2.38.8.22 verified) ---

struct NpcBuyRequest {
    std::uint32_t item_template{};
    std::uint32_t quantity{};
    std::uint32_t shop_id{};
    std::uint32_t npc_id{};
    std::uint8_t tab_index{};
    std::uint32_t extra{};
};

inline std::optional<NpcBuyRequest> decode_npc_buy_request(std::span<const byte> raw) {
    if (raw.size() < 17) return std::nullopt;
    NpcBuyRequest r;
    r.item_template = detail::get32(raw, 0);
    r.quantity = detail::get32(raw, 4);
    r.shop_id = detail::get32(raw, 8);
    r.npc_id = detail::get32(raw, 12);
    r.tab_index = raw[16];
    if (raw.size() >= 21) r.extra = detail::get32(raw, 17);
    if (r.item_template == 0 || r.quantity == 0) return std::nullopt;
    return r;
}

// ACK 21 (0x15, handler 0x1453599e0): 5 * u32 + 181B row + u8 mat_cnt + mats + u16 extra_cnt(0)
inline Bytes encode_npc_buy_ack(std::uint32_t gold, const native_inventory::OrdinaryItem& item,
                                const std::vector<std::pair<std::uint32_t, std::uint32_t>>& materials = {},
                                std::uint32_t gold2 = 0, std::uint32_t point = 0) {
    Bytes out{1};
    detail::put32(out, gold);
    detail::put32(out, gold2);
    detail::put32(out, 0); // reserved
    detail::put32(out, point);
    detail::put32(out, 0); // extra (5th u32 verified in 2.38.8.22)
    const auto row = native_inventory::ordinary_record(item);
    out.insert(out.end(), row.begin(), row.end());
    const std::size_t mn = std::min<std::size_t>(materials.size(), 255);
    out.push_back(static_cast<byte>(mn));
    for (std::size_t i = 0; i < mn; ++i) {
        detail::put32(out, materials[i].first);
        detail::put32(out, materials[i].second);
    }
    detail::put16(out, 0); // extra_count = 0
    return out;
}

inline Bytes encode_npc_buy_refused(std::uint16_t error_code) {
    Bytes out{0};
    detail::put16(out, error_code);
    return out;
}

struct NpcSellItem {
    std::uint8_t space{};
    std::uint16_t slot{};
    std::uint32_t amount{};
    std::uint32_t tag{};
};

struct NpcSellRequest {
    std::uint32_t npc_id{};
    std::uint32_t shop_id{};
    std::vector<NpcSellItem> items;
};

inline std::optional<NpcSellRequest> decode_npc_sell_request(std::span<const byte> raw) {
    if (raw.size() < 9) return std::nullopt;
    NpcSellRequest r;
    r.npc_id = detail::get32(raw, 0);
    r.shop_id = detail::get32(raw, 4);
    const std::uint8_t count = raw[8];
    if (count == 0 || raw.size() < 9 + static_cast<std::size_t>(count) * 11u) return std::nullopt;
    r.items.reserve(count);
    std::size_t off = 9;
    for (std::uint8_t i = 0; i < count; ++i) {
        NpcSellItem it;
        it.space = raw[off];
        it.slot = detail::get16(raw, off + 1);
        it.amount = detail::get32(raw, off + 3);
        it.tag = detail::get32(raw, off + 7);
        off += 11;
        if (it.slot == 0 || it.amount == 0) return std::nullopt;
        r.items.push_back(it);
    }
    return r;
}

struct NpcSoldItem {
    std::uint8_t space{};
    std::uint16_t slot{};
    std::uint32_t amount{};
};

inline Bytes encode_npc_sell_ack(std::uint32_t new_gold, const std::vector<NpcSoldItem>& sold) {
    Bytes out{1};
    detail::put32(out, new_gold);
    detail::put32(out, static_cast<std::uint32_t>(sold.size()));
    for (const auto& s : sold) {
        out.push_back(s.space);
        detail::put16(out, s.slot);
        detail::put32(out, s.amount);
    }
    return out;
}

inline Bytes encode_npc_sell_refused(std::uint16_t error_code) {
    Bytes out{0};
    detail::put16(out, error_code);
    return out;
}

struct BuybackEntry {
    std::uint32_t price{};
    native_inventory::OrdinaryItem item{};
};

// NOTI 292 (0x124, handler 0x1453cfed0): u8 count, count * (u32 price, 181B row)
inline Bytes encode_noti292_buyback_list(const std::vector<BuybackEntry>& entries) {
    Bytes out;
    const std::size_t n = std::min<std::size_t>(entries.size(), 255);
    out.push_back(static_cast<byte>(n));
    out.reserve(1 + n * (4 + native_inventory::ordinary_record_size));
    for (std::size_t i = 0; i < n; ++i) {
        detail::put32(out, entries[i].price);
        const auto row = native_inventory::ordinary_record(entries[i].item);
        out.insert(out.end(), row.begin(), row.end());
    }
    return out;
}

struct NpcBuybackRequest {
    std::uint8_t index{};
    std::uint32_t npc_id{};
};

inline std::optional<NpcBuybackRequest> decode_npc_buyback_request(std::span<const byte> raw) {
    if (raw.size() < 5) return std::nullopt;
    return NpcBuybackRequest{raw[0], detail::get32(raw, 1)};
}

// ACK 310 (0x136, handler 0x1453797e0): u8(1), 181B row
inline Bytes encode_npc_buyback_ack(const native_inventory::OrdinaryItem& item) {
    Bytes out{1};
    const auto row = native_inventory::ordinary_record(item);
    out.insert(out.end(), row.begin(), row.end());
    return out;
}

inline Bytes encode_npc_buyback_refused(std::uint16_t error_code) {
    Bytes out{0};
    detail::put16(out, error_code);
    return out;
}

// ACK 707 (0x2c3, handler 0x145388790): 4 lists with (3, 2, 3, 2) u32s per entry
inline Bytes encode_ack707_npc_limits(
    const std::vector<std::pair<std::uint32_t, std::uint32_t>>& char_periodic = {},
    const std::vector<std::pair<std::uint32_t, std::uint32_t>>& char_accum = {},
    const std::vector<std::pair<std::uint32_t, std::uint32_t>>& acct_periodic = {},
    const std::vector<std::pair<std::uint32_t, std::uint32_t>>& acct_accum = {}) {
    Bytes out{1};
    detail::put32(out, static_cast<std::uint32_t>(char_periodic.size()));
    for (const auto& [tmpl, cnt] : char_periodic) {
        detail::put32(out, tmpl);
        detail::put32(out, cnt);
        detail::put32(out, 0);
    }
    detail::put32(out, static_cast<std::uint32_t>(char_accum.size()));
    for (const auto& [tmpl, cnt] : char_accum) {
        detail::put32(out, tmpl);
        detail::put32(out, cnt);
    }
    detail::put32(out, static_cast<std::uint32_t>(acct_periodic.size()));
    for (const auto& [tmpl, cnt] : acct_periodic) {
        detail::put32(out, tmpl);
        detail::put32(out, cnt);
        detail::put32(out, 0);
    }
    detail::put32(out, static_cast<std::uint32_t>(acct_accum.size()));
    for (const auto& [tmpl, cnt] : acct_accum) {
        detail::put32(out, tmpl);
        detail::put32(out, cnt);
    }
    return out;
}

// --- Booster / Package Open (CMD 160 / CMD 510) ---

struct BoosterOpen160Request {
    std::uint16_t slot{};
    std::uint32_t item_id{};
    std::uint8_t count{1};
    std::vector<std::uint32_t> chosen_ids;
};

inline std::optional<BoosterOpen160Request> decode_booster_open_160(std::span<const byte> raw) {
    if (raw.size() < 8) return std::nullopt;
    BoosterOpen160Request r;
    r.slot = detail::get16(raw, 0);
    r.item_id = detail::get32(raw, 2);
    r.count = raw[6];
    const std::uint8_t sel = raw[7];
    if (r.slot == 0 || r.item_id == 0) return std::nullopt;
    if (r.count == 0) r.count = 1;
    std::size_t off = 8;
    if (off + static_cast<std::size_t>(sel) * 4u > raw.size()) return std::nullopt;
    for (std::uint8_t i = 0; i < sel; ++i) {
        r.chosen_ids.push_back(detail::get32(raw, off));
        off += 4;
    }
    return r;
}

// ACK 160 (0xa0, handler 0x14538d770) success
inline Bytes encode_booster_open_160_ack(std::uint16_t slot, std::uint32_t box_item_id,
                                         std::uint16_t open_count,
                                         const std::vector<BoosterReward>& results) {
    Bytes out{1};
    detail::put16(out, slot);
    detail::put32(out, box_item_id);
    detail::put16(out, open_count);
    detail::put32(out, 0); // extra0
    const std::size_t n = std::min<std::size_t>(results.size(), 65535);
    detail::put16(out, static_cast<std::uint16_t>(n));
    for (std::size_t i = 0; i < n; ++i) {
        detail::put32(out, results[i].item_id);
        detail::put32(out, results[i].count);
        out.push_back(0); // flag0
        out.push_back(0); // flag1
        detail::put32(out, 0); // extra1
        out.push_back(0); // flag2
    }
    return out;
}

inline Bytes encode_booster_open_160_refused(std::uint16_t error_code) {
    Bytes out{0};
    detail::put16(out, error_code);
    return out;
}

struct PackageOpen510Request {
    std::uint16_t slot{};
    std::vector<std::pair<std::uint32_t, std::uint8_t>> choices;
};

inline std::optional<PackageOpen510Request> decode_package_open_510(std::span<const byte> raw) {
    if (raw.size() < 3) return std::nullopt;
    PackageOpen510Request r;
    r.slot = detail::get16(raw, 0);
    const std::uint8_t n = raw[2];
    if (r.slot == 0) return std::nullopt;
    std::size_t off = 3;
    if (off + static_cast<std::size_t>(n) * 5u > raw.size()) return std::nullopt;
    for (std::uint8_t i = 0; i < n; ++i) {
        const auto iid = detail::get32(raw, off);
        const auto opt = raw[off + 4];
        off += 5;
        r.choices.push_back({iid, opt});
    }
    return r;
}

// Binary-verified 115US Character Slot Expansion items (Script.pvf):
// Direct Cash Shop [etc] kits expand immediately on CMD 64 purchase without entering bag.
inline bool is_direct_char_slot_kit(std::uint32_t item_id) {
    return item_id == 2660239u || item_id == 590701111u;
}
// Usable tickets (event [booster] tickets + legacy direct kits already in bag).
inline bool is_usable_char_slot_ticket(std::uint32_t item_id) {
    return is_direct_char_slot_kit(item_id) ||
           item_id == 50023686u || item_id == 50024322u || item_id == 50007066u;
}

// NOTI 66 (0x42, handler 0x1453b75f0 -> subtype 8 @ 0x1453b7df1):
// Updates g_total_slots (0x14e896800) and g_purchased_slots = total - 23 (0x14e896810).
inline Bytes encode_noti66_char_slot_limit(std::uint8_t total_slots) {
    return Bytes{0x08, 0x00, total_slots};
}

// NOTI 66 (0x42, handler 0x1453b75f0 -> subtype 2 @ 0x1453b774e):
// 11-byte contract/premium activation sync: u16(2), u8 contract_type, u64 remaining_seconds.
inline Bytes encode_noti66_contract(std::uint8_t contract_type, std::uint64_t remaining_seconds) {
    Bytes out;
    out.reserve(11);
    detail::put16(out, 2u);
    out.push_back(contract_type);
    detail::put64(out, remaining_seconds);
    return out;
}

} // namespace dfo115::native_shop
