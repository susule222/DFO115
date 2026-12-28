using System.Collections;
using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Microsoft.Data.Sqlite;
using DFO115USLauncher.Models;

namespace DFO115USLauncher.Services;

/// <summary>
/// Maintains a local SQLite cache of 115US items (Chinese names, categories, job, slot bounds)
/// and per-job animation frame sequences extracted from Script.pvf via PvfCode.Services.dll.
/// Gracefully seeds verified built-in items when PVF indexing has not yet run.
/// </summary>
public sealed class ItemCatalogService
{
    private const int PvfKeyWindow = 4096;
    private const int PvfSegment = 10 * 1024 * 1024;
    private const long PvfKeyOffset = 0xb5798c0;

    private readonly ConfigService _config;
    private readonly string _dbPath;
    private readonly object _initLock = new();
    private readonly object _tsvLock = new();
    private Dictionary<long, (char Code, int Durability, int StackLimit)>? _tsvMap;
    private bool _initialized;

    public ItemCatalogService(ConfigService config)
    {
        _config = config;
        _dbPath = Path.Combine(config.DataDir, "item_catalog_115us.sqlite");
    }

    public string CatalogDbPath => _dbPath;

    private SqliteConnection OpenDb()
    {
        var cs = new SqliteConnectionStringBuilder
        {
            DataSource = _dbPath,
            Mode = SqliteOpenMode.ReadWriteCreate,
            Pooling = false
        }.ToString();
        var conn = new SqliteConnection(cs);
        conn.Open();
        using var cmd = conn.CreateCommand();
        cmd.CommandText = "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA busy_timeout=5000;";
        cmd.ExecuteNonQuery();
        return conn;
    }

    public void EnsureInitialized()
    {
        if (_initialized) return;
        lock (_initLock)
        {
            if (_initialized) return;
            using var conn = OpenDb();
            using var cmd = conn.CreateCommand();
            cmd.CommandText = """
                CREATE TABLE IF NOT EXISTS meta(
                    key TEXT PRIMARY KEY,
                    value TEXT NOT NULL
                );
                CREATE TABLE IF NOT EXISTS items(
                    id INTEGER PRIMARY KEY,
                    name TEXT NOT NULL,
                    explain TEXT NOT NULL DEFAULT '',
                    category TEXT NOT NULL,
                    sub_category TEXT NOT NULL DEFAULT '',
                    item_slot TEXT NOT NULL DEFAULT '',
                    item_type TEXT NOT NULL DEFAULT '',
                    job TEXT NOT NULL DEFAULT 'common',
                    pvf_path TEXT NOT NULL DEFAULT '',
                    verified INTEGER NOT NULL DEFAULT 0,
                    slot_min INTEGER NOT NULL DEFAULT 9,
                    slot_max INTEGER NOT NULL DEFAULT 48,
                    default_data INTEGER NOT NULL DEFAULT 0,
                    default_durability INTEGER NOT NULL DEFAULT 0,
                    rarity INTEGER NOT NULL DEFAULT 0,
                    grade INTEGER NOT NULL DEFAULT 0,
                    min_level INTEGER NOT NULL DEFAULT 0,
                    part_set_index INTEGER NOT NULL DEFAULT 0,
                    set_name TEXT NOT NULL DEFAULT '',
                    icon_path TEXT NOT NULL DEFAULT '',
                    icon_frame INTEGER NOT NULL DEFAULT 0,
                    variation_code TEXT NOT NULL DEFAULT '',
                    avatar_slot TEXT NOT NULL DEFAULT '',
                    target_space TEXT NOT NULL DEFAULT 'bag',
                    bag_tab TEXT NOT NULL DEFAULT 'equip'
                );
                CREATE INDEX IF NOT EXISTS idx_items_cat ON items(category, job, sub_category);
                CREATE INDEX IF NOT EXISTS idx_items_name ON items(name);
                CREATE TABLE IF NOT EXISTS job_animations(
                    job TEXT NOT NULL,
                    action TEXT NOT NULL,
                    frames_json TEXT NOT NULL,
                    delays_json TEXT NOT NULL,
                    PRIMARY KEY(job, action)
                );
                """;
            cmd.ExecuteNonQuery();

            EnsureColumnsMigrated(conn);
            MigrateItemRoutingFromTsv(conn);
            SeedBuiltInVerifiedItems(conn, existingTx: null);
            _initialized = true;
        }
    }

    private static void EnsureColumnsMigrated(SqliteConnection conn)
    {
        var cols = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        using (var pragma = conn.CreateCommand())
        {
            pragma.CommandText = "PRAGMA table_info(items)";
            using var r = pragma.ExecuteReader();
            while (r.Read()) cols.Add(r.GetString(1));
        }

        (string Name, string Def)[] required =
        [
            ("rarity", "INTEGER NOT NULL DEFAULT 0"),
            ("grade", "INTEGER NOT NULL DEFAULT 0"),
            ("min_level", "INTEGER NOT NULL DEFAULT 0"),
            ("part_set_index", "INTEGER NOT NULL DEFAULT 0"),
            ("set_name", "TEXT NOT NULL DEFAULT ''"),
            ("icon_path", "TEXT NOT NULL DEFAULT ''"),
            ("icon_frame", "INTEGER NOT NULL DEFAULT 0"),
            ("variation_code", "TEXT NOT NULL DEFAULT ''"),
            ("avatar_slot", "TEXT NOT NULL DEFAULT ''"),
            ("item_slot", "TEXT NOT NULL DEFAULT ''"),
            ("item_type", "TEXT NOT NULL DEFAULT ''"),
            ("target_space", "TEXT NOT NULL DEFAULT 'bag'"),
            ("bag_tab", "TEXT NOT NULL DEFAULT 'equip'")
        ];

        foreach (var (name, def) in required)
        {
            if (cols.Contains(name)) continue;
            using var alter = conn.CreateCommand();
            alter.CommandText = $"ALTER TABLE items ADD COLUMN {name} {def};";
            alter.ExecuteNonQuery();
        }

        using var idx = conn.CreateCommand();
        idx.CommandText = """
            CREATE INDEX IF NOT EXISTS idx_items_rarity_lvl ON items(category, rarity, min_level);
            CREATE INDEX IF NOT EXISTS idx_items_avatar_set ON items(job, avatar_slot, part_set_index);
            CREATE INDEX IF NOT EXISTS idx_items_slot_type ON items(category, job, item_slot, item_type);
            """;
        idx.ExecuteNonQuery();

        MigrateWeaponSubCategories(conn);
        MigrateSlotAndTypeColumns(conn);
    }

    private Dictionary<long, (char Code, int Durability, int StackLimit)> GetServerTsvMap()
    {
        if (_tsvMap != null) return _tsvMap;
        lock (_tsvLock)
        {
            if (_tsvMap != null) return _tsvMap;
            var map = new Dictionary<long, (char Code, int Durability, int StackLimit)>(400000);
            var tsvPath = Path.Combine(_config.Current.ServerRootDir, "runtime", "native", "items_115us.tsv");
            if (File.Exists(tsvPath))
            {
                using var fs = new FileStream(tsvPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                using var sr = new StreamReader(fs, Encoding.UTF8);
                string? line;
                while ((line = sr.ReadLine()) != null)
                {
                    if (line.Length < 4) continue;
                    int t1 = line.IndexOf('\t');
                    if (t1 <= 0) continue;
                    int t2 = line.IndexOf('\t', t1 + 1);
                    if (t2 <= t1 + 1) continue;
                    int t3 = line.IndexOf('\t', t2 + 1);
                    if (t3 <= t2 + 1) continue;
                    if (!long.TryParse(line.AsSpan(0, t1), out var id) || id <= 0) continue;
                    char code = line[t1 + 1];
                    int.TryParse(line.AsSpan(t2 + 1, t3 - t2 - 1), out var dur);
                    int t4 = line.IndexOf('\t', t3 + 1);
                    var stkSpan = t4 > t3 ? line.AsSpan(t3 + 1, t4 - t3 - 1) : line.AsSpan(t3 + 1);
                    int.TryParse(stkSpan, out var stk);
                    map[id] = (code, Math.Clamp(dur, 0, 65535), Math.Max(1, stk));
                }
            }
            _tsvMap = map;
            return map;
        }
    }

    private static ItemPlacementRoute BuildRoute(char code, string category, int tsvDur)
    {
        if (string.Equals(category, "avatar", StringComparison.OrdinalIgnoreCase) || code == 'A')
        {
            return new ItemPlacementRoute
            {
                Space = "avatar",
                BagTab = "avatar",
                TabLabel = "装扮栏",
                SlotMin = 1,
                SlotMax = 511,
                Stackable = false,
                DefaultDurability = 0,
                ServerCode = code
            };
        }
        if (string.Equals(category, "creature", StringComparison.OrdinalIgnoreCase) || code == 'R')
        {
            return new ItemPlacementRoute
            {
                Space = "creature",
                BagTab = "creature",
                TabLabel = "宠物栏",
                SlotMin = 1,
                SlotMax = 100,
                Stackable = false,
                DefaultDurability = 0,
                ServerCode = code
            };
        }

        return code switch
        {
            'E' => new ItemPlacementRoute
            {
                Space = "bag", BagTab = "equip", TabLabel = "装备栏",
                SlotMin = 9, SlotMax = 48, Stackable = false,
                DefaultDurability = tsvDur, ServerCode = 'E'
            },
            'C' => new ItemPlacementRoute
            {
                Space = "bag", BagTab = "consumable", TabLabel = "消耗品",
                SlotMin = 65, SlotMax = 104, Stackable = true,
                DefaultDurability = 0, ServerCode = 'C'
            },
            'M' => new ItemPlacementRoute
            {
                Space = "bag", BagTab = "material", TabLabel = "材料",
                SlotMin = 121, SlotMax = 160, Stackable = true,
                DefaultDurability = 0, ServerCode = 'M'
            },
            'Q' => new ItemPlacementRoute
            {
                Space = "bag", BagTab = "quest", TabLabel = "任务",
                SlotMin = 177, SlotMax = 216, Stackable = true,
                DefaultDurability = 0, ServerCode = 'Q'
            },
            'P' => new ItemPlacementRoute
            {
                Space = "bag", BagTab = "profession", TabLabel = "副职业",
                SlotMin = 233, SlotMax = 272, Stackable = true,
                DefaultDurability = 0, ServerCode = 'P'
            },
            'B' => new ItemPlacementRoute
            {
                Space = "bag", BagTab = "emblem", TabLabel = "徽章",
                SlotMin = 289, SlotMax = 360, Stackable = true,
                DefaultDurability = 0, ServerCode = 'B'
            },
            'X' => new ItemPlacementRoute
            {
                Space = "unsupported", BagTab = "unsupported", TabLabel = "独立空间",
                SlotMin = 0, SlotMax = 0, Stackable = false,
                DefaultDurability = 0, ServerCode = 'X',
                RejectReason = $"该物品属于独立空间（{category} / 非普通背包），当前原生服务端尚未实现对应空间协议，无法发放到普通背包或装扮栏"
            },
            _ => string.Equals(category, "consumable", StringComparison.OrdinalIgnoreCase)
                ? new ItemPlacementRoute
                {
                    Space = "bag", BagTab = "consumable", TabLabel = "消耗品",
                    SlotMin = 65, SlotMax = 104, Stackable = true,
                    DefaultDurability = 0, ServerCode = 'C'
                }
                : new ItemPlacementRoute
                {
                    Space = "bag", BagTab = "equip", TabLabel = "装备栏",
                    SlotMin = 9, SlotMax = 48, Stackable = false,
                    DefaultDurability = tsvDur, ServerCode = 'E'
                }
        };
    }

    public ItemPlacementRoute ResolvePlacementRoute(long templateId)
    {
        EnsureInitialized();
        string category = "";
        int dbDur = 0;
        using (var conn = OpenDb())
        using (var cmd = conn.CreateCommand())
        {
            cmd.CommandText = "SELECT category, default_durability FROM items WHERE id = $id";
            cmd.Parameters.AddWithValue("$id", templateId);
            using var r = cmd.ExecuteReader();
            if (r.Read())
            {
                category = r.GetString(0);
                dbDur = r.GetInt32(1);
            }
        }

        var tsv = GetServerTsvMap();
        if (tsv.TryGetValue(templateId, out var info))
            return BuildRoute(info.Code, category, info.Durability > 0 ? info.Durability : dbDur);

        return BuildRoute('?', category, dbDur);
    }

    private void MigrateItemRoutingFromTsv(SqliteConnection conn)
    {
        using (var chk = conn.CreateCommand())
        {
            chk.CommandText = "SELECT value FROM meta WHERE key = 'item_routing_migrated_v2'";
            if (Convert.ToString(chk.ExecuteScalar()) == "1") return;
        }

        var tsv = GetServerTsvMap();
        using var tx = conn.BeginTransaction();
        using (var baseCmd = conn.CreateCommand())
        {
            baseCmd.Transaction = tx;
            baseCmd.CommandText = """
                UPDATE items SET target_space='avatar', bag_tab='avatar', slot_min=1, slot_max=511, default_data=1, default_durability=0
                WHERE category = 'avatar';

                UPDATE items SET target_space='creature', bag_tab='creature', slot_min=1, slot_max=100, default_data=100, default_durability=0
                WHERE category = 'creature';

                UPDATE items SET target_space='bag', bag_tab='consumable', slot_min=65, slot_max=104, default_data=10, default_durability=0
                WHERE category = 'consumable';

                UPDATE items SET target_space='bag', bag_tab='equip', slot_min=9, slot_max=48, default_data=0
                WHERE category NOT IN ('avatar', 'creature', 'consumable');
                """;
            baseCmd.ExecuteNonQuery();
        }

        if (tsv.Count > 0)
        {
            var updates = new List<(long Id, string Space, string Tab, int SMin, int SMax, int DData, int DDur)>();
            using (var sel = conn.CreateCommand())
            {
                sel.Transaction = tx;
                sel.CommandText = "SELECT id, category, default_durability FROM items WHERE category <> 'avatar'";
                using var r = sel.ExecuteReader();
                while (r.Read())
                {
                    var id = r.GetInt64(0);
                    var cat = r.GetString(1);
                    var curDur = r.GetInt32(2);
                    if (!tsv.TryGetValue(id, out var info)) continue;
                    var route = BuildRoute(info.Code, cat, info.Durability > 0 ? info.Durability : curDur);

                    // Skip rows that already match the bulk category defaults above
                    if (cat == "consumable" && route.BagTab == "consumable") continue;
                    if (cat != "consumable" && route.BagTab == "equip" && route.DefaultDurability == curDur) continue;

                    int dData = route.Space == "bag"
                        ? (route.Stackable ? (route.BagTab == "quest" ? 1 : 10) : 0)
                        : 0;
                    updates.Add((id, route.Space, route.BagTab, route.SlotMin, route.SlotMax, dData, route.DefaultDurability));
                }
            }

            if (updates.Count > 0)
            {
                using var upd = conn.CreateCommand();
                upd.Transaction = tx;
                upd.CommandText = """
                    UPDATE items SET target_space=$sp, bag_tab=$bt, slot_min=$mn, slot_max=$mx, default_data=$dd, default_durability=$du
                    WHERE id=$id
                    """;
                var pId = upd.Parameters.Add("$id", SqliteType.Integer);
                var pSp = upd.Parameters.Add("$sp", SqliteType.Text);
                var pBt = upd.Parameters.Add("$bt", SqliteType.Text);
                var pMn = upd.Parameters.Add("$mn", SqliteType.Integer);
                var pMx = upd.Parameters.Add("$mx", SqliteType.Integer);
                var pDd = upd.Parameters.Add("$dd", SqliteType.Integer);
                var pDu = upd.Parameters.Add("$du", SqliteType.Integer);
                foreach (var u in updates)
                {
                    pId.Value = u.Id;
                    pSp.Value = u.Space;
                    pBt.Value = u.Tab;
                    pMn.Value = u.SMin;
                    pMx.Value = u.SMax;
                    pDd.Value = u.DData;
                    pDu.Value = u.DDur;
                    upd.ExecuteNonQuery();
                }
            }

            using var m = conn.CreateCommand();
            m.Transaction = tx;
            m.CommandText = "INSERT OR REPLACE INTO meta(key, value) VALUES('item_routing_migrated_v2', '1');";
            m.ExecuteNonQuery();
        }

        tx.Commit();
    }

    private static readonly (string Folder, string Label)[] WeaponSubCategoryMap =
    [
        // 鬼剑士 / 守护者
        ("katana", "太刀"),
        ("ssword", "短剑"),
        ("hsword", "巨剑"),
        ("club", "钝器"),
        ("beamsword", "光剑"),
        ("shield", "盾牌"),
        // 格斗家
        ("knuckle", "手套"),
        ("gauntlet", "臂铠"),
        ("claw", "爪"),
        ("boxglove", "拳套"),
        ("tonfa", "东方棍"),
        // 神枪手
        ("revolver", "左轮枪"),
        ("automatic", "自动手枪"),
        ("musket", "步枪"),
        ("hcannon", "手炮"),
        ("bowgun", "手弩"),
        // 魔法师
        ("spear", "矛"),
        ("pole", "棍棒"),
        ("rod", "魔杖"),
        ("staff", "法杖"),
        ("broom", "扫把"),
        // 圣职者
        ("cross", "十字架"),
        ("rosary", "念珠"),
        ("totem", "图腾"),
        ("scythe", "镰刀"),
        ("axe", "战斧"),
        // 暗夜使者
        ("dagger", "匕首"),
        ("twinsword", "双剑"),
        ("wand", "权杖"),
        ("chakraweapon", "苦无"),
        // 魔枪士
        ("pike", "长枪"),
        ("halberd", "战戟"),
        ("beamspear", "光枪"),
        ("javelin", "暗矛"),
        // 枪剑士
        ("lblade", "长刀"),
        ("sblade", "小太刀"),
        ("mswd", "重剑"),
        ("coreswd", "源力剑"),
        // 弓箭手
        ("lbow", "长弓"),
        ("sbow", "神弦弓"),
        ("cbow", "玄机弓"),
        ("ebow", "妖影弓"),
        ("pbow", "潜影弓"),
        // 帝国骑士
        ("anchor", "铁锚")
    ];

    private static string ClassifyWeaponSubCategory(string lowPath)
    {
        foreach (var (folder, label) in WeaponSubCategoryMap)
        {
            if (lowPath.Contains($"/weapon/{folder}/", StringComparison.Ordinal))
                return label;
        }
        return "武器";
    }

    private static string[] ExpandWeaponJobs(string job) => job.ToLowerInvariant() switch
    {
        "atswordman" => ["atswordman", "swordman"],
        "atfighter" => ["atfighter", "fighter"],
        "atgunner" => ["atgunner", "gunner"],
        "atmage" => ["atmage", "mage"],
        "atpriest" => ["atpriest", "priest"],
        "knight" => ["knight", "swordman"],
        _ => [job.ToLowerInvariant()]
    };

    private static void MigrateWeaponSubCategories(SqliteConnection conn)
    {
        using (var probe = conn.CreateCommand())
        {
            probe.CommandText = "SELECT 1 FROM items WHERE category = 'weapon' AND (sub_category = '' OR sub_category = '武器') LIMIT 1";
            if (probe.ExecuteScalar() == null) return;
        }

        using var tx = conn.BeginTransaction();
        using var upd = conn.CreateCommand();
        upd.Transaction = tx;
        upd.CommandText = """
            UPDATE items
            SET sub_category = $label
            WHERE category = 'weapon' AND (sub_category = '' OR sub_category = '武器') AND lower(pvf_path) LIKE $pat
            """;
        var pLabel = upd.Parameters.Add("$label", SqliteType.Text);
        var pPat = upd.Parameters.Add("$pat", SqliteType.Text);
        foreach (var (folder, label) in WeaponSubCategoryMap)
        {
            pLabel.Value = label;
            pPat.Value = $"%/weapon/{folder}/%";
            upd.ExecuteNonQuery();
        }
        tx.Commit();
    }

    private static string ClassifyArmorType(string lowPath)
    {
        if (lowPath.Contains("/cloth/", StringComparison.Ordinal)) return "布甲";
        if (lowPath.Contains("/leather/", StringComparison.Ordinal)) return "皮甲";
        if (lowPath.Contains("/larmor/", StringComparison.Ordinal)) return "轻甲";
        if (lowPath.Contains("/harmor/", StringComparison.Ordinal)) return "重甲";
        if (lowPath.Contains("/plate/", StringComparison.Ordinal)) return "板甲";
        return "防具";
    }

    private static string ClassifyConsumableType(string lowPath)
    {
        if (lowPath.Contains("/rune/", StringComparison.Ordinal)) return "符文";
        if (lowPath.Contains("/cash/", StringComparison.Ordinal)) return "商城/礼盒";
        if (lowPath.Contains("/recipe/", StringComparison.Ordinal)) return "设计图";
        if (lowPath.Contains("/epicpiece/", StringComparison.Ordinal)) return "史诗碎片";
        if (lowPath.Contains("/event/", StringComparison.Ordinal)) return "活动道具";
        if (lowPath.Contains("/material/", StringComparison.Ordinal)) return "材料";
        if (lowPath.Contains("/recover", StringComparison.Ordinal) || lowPath.Contains("/potion", StringComparison.Ordinal) ||
            lowPath.Contains("/food", StringComparison.Ordinal) || lowPath.Contains("/hp", StringComparison.Ordinal) ||
            lowPath.Contains("/mp", StringComparison.Ordinal))
            return "恢复药剂";
        return "消耗品";
    }

    private static void MigrateSlotAndTypeColumns(SqliteConnection conn)
    {
        using (var chk = conn.CreateCommand())
        {
            chk.CommandText = "SELECT value FROM meta WHERE key = 'slot_type_migrated_v1'";
            if (Convert.ToString(chk.ExecuteScalar()) == "1") return;
        }

        using var tx = conn.BeginTransaction();
        using (var cmd = conn.CreateCommand())
        {
            cmd.Transaction = tx;
            cmd.CommandText = """
                UPDATE items SET
                    item_slot = '武器',
                    item_type = CASE WHEN sub_category <> '' AND sub_category <> '武器' THEN sub_category ELSE '武器' END
                WHERE category = 'weapon';

                UPDATE items SET
                    item_slot = CASE
                        WHEN sub_category IN ('上衣','下装','头肩','腰带','鞋') THEN sub_category
                        WHEN lower(pvf_path) LIKE '%/jacket/%' OR lower(pvf_path) LIKE '%/coat/%' THEN '上衣'
                        WHEN lower(pvf_path) LIKE '%/pants/%' THEN '下装'
                        WHEN lower(pvf_path) LIKE '%/shoulder/%' THEN '头肩'
                        WHEN lower(pvf_path) LIKE '%/waist/%' OR lower(pvf_path) LIKE '%/belt/%' THEN '腰带'
                        WHEN lower(pvf_path) LIKE '%/shoes/%' THEN '鞋'
                        ELSE sub_category
                    END,
                    item_type = CASE
                        WHEN lower(pvf_path) LIKE '%/cloth/%' THEN '布甲'
                        WHEN lower(pvf_path) LIKE '%/leather/%' THEN '皮甲'
                        WHEN lower(pvf_path) LIKE '%/larmor/%' THEN '轻甲'
                        WHEN lower(pvf_path) LIKE '%/harmor/%' THEN '重甲'
                        WHEN lower(pvf_path) LIKE '%/plate/%' THEN '板甲'
                        ELSE '防具'
                    END
                WHERE category = 'armor';

                UPDATE items SET item_slot = sub_category, item_type = '首饰' WHERE category = 'accessory';
                UPDATE items SET item_slot = sub_category, item_type = '特殊装备' WHERE category = 'special';

                UPDATE items SET
                    item_slot = CASE
                        WHEN avatar_slot = 'weapon' THEN '武器装扮'
                        WHEN avatar_slot = 'aura' THEN '光环'
                        WHEN sub_category <> '' THEN sub_category
                        ELSE '时装'
                    END,
                    item_type = CASE
                        WHEN avatar_slot = 'weapon' THEN '武器装扮'
                        WHEN avatar_slot = 'aura' THEN '光环'
                        ELSE '时装'
                    END
                WHERE category = 'avatar';

                UPDATE items SET item_slot = '称号', item_type = '称号' WHERE category = 'title';
                UPDATE items SET item_slot = '宠物', item_type = '宠物' WHERE category = 'creature';

                UPDATE items SET
                    item_slot = '',
                    item_type = CASE
                        WHEN lower(pvf_path) LIKE '%/rune/%' THEN '符文'
                        WHEN lower(pvf_path) LIKE '%/cash/%' THEN '商城/礼盒'
                        WHEN lower(pvf_path) LIKE '%/recipe/%' THEN '设计图'
                        WHEN lower(pvf_path) LIKE '%/epicpiece/%' THEN '史诗碎片'
                        WHEN lower(pvf_path) LIKE '%/event/%' THEN '活动道具'
                        WHEN lower(pvf_path) LIKE '%/material/%' THEN '材料'
                        WHEN lower(pvf_path) LIKE '%/recover%' OR lower(pvf_path) LIKE '%/potion%' OR
                             lower(pvf_path) LIKE '%/food%' OR lower(pvf_path) LIKE '%/hp%' OR
                             lower(pvf_path) LIKE '%/mp%' THEN '恢复药剂'
                        ELSE '消耗品'
                    END
                WHERE category = 'consumable';

                UPDATE items SET
                    item_slot = CASE
                        WHEN lower(pvf_path) LIKE '%/talisman/%' THEN '护石'
                        WHEN lower(pvf_path) LIKE '%/flag/%' THEN '勋章'
                        WHEN lower(pvf_path) LIKE '%/charm/%' THEN '护符'
                        WHEN lower(pvf_path) LIKE '%/oath/%' THEN '誓约'
                        ELSE ''
                    END,
                    item_type = CASE
                        WHEN lower(pvf_path) LIKE '%/talisman/%' THEN '护石'
                        WHEN lower(pvf_path) LIKE '%/flag/%' THEN '勋章'
                        WHEN lower(pvf_path) LIKE '%/charm/%' THEN '护符'
                        WHEN lower(pvf_path) LIKE '%/oath/%' THEN '誓约'
                        WHEN lower(pvf_path) LIKE '%/primer/%' THEN '胚子/强化'
                        ELSE '其他装备'
                    END
                WHERE category = 'other';

                INSERT OR REPLACE INTO meta(key, value) VALUES('slot_type_migrated_v1', '1');
                """;
            cmd.ExecuteNonQuery();
        }
        tx.Commit();
    }

    private static readonly string[] PreferredSlotOrder =
    [
        "武器", "武器装扮",
        "头肩", "上衣", "下装", "腰带", "鞋",
        "手镯", "项链", "戒指",
        "辅助装备", "魔法石", "耳环",
        "帽子", "头发", "脸部", "胸部", "腰部", "鞋子", "皮肤", "光环",
        "称号", "宠物", "护石", "勋章", "护符", "誓约"
    ];

    private static readonly string[] PreferredTypeOrder =
    [
        "布甲", "皮甲", "轻甲", "重甲", "板甲", "防具",
        "首饰", "特殊装备", "时装", "武器装扮", "光环", "称号", "宠物",
        "恢复药剂", "材料", "符文", "设计图", "史诗碎片", "商城/礼盒", "活动道具", "消耗品",
        "护石", "勋章", "护符", "誓约", "胚子/强化", "其他装备"
    ];

    private static List<string> SortOrdered(IEnumerable<string> values, string[] preferred)
    {
        var rank = new Dictionary<string, int>(StringComparer.Ordinal);
        for (int i = 0; i < preferred.Length; i++) rank[preferred[i]] = i;
        return values
            .OrderBy(v => rank.TryGetValue(v, out var r) ? r : 1000)
            .ThenBy(v => v, StringComparer.CurrentCulture)
            .ToList();
    }

    private static void SeedBuiltInVerifiedItems(SqliteConnection conn, SqliteTransaction? existingTx = null)
    {
        var seeds = new[]
        {
            new CatalogItem
            {
                Id = 1000, Name = "草莓", Explain = "已核实消耗品（支持 CMD19/ACK19 移动与恢复测试）",
                Category = "consumable", SubCategory = "恢复药剂", ItemSlot = "", ItemType = "恢复药剂", Job = "common",
                PvfPath = "stackable/recover/strawberry.stk", Verified = true,
                SlotMin = 65, SlotMax = 104, DefaultData = 10, DefaultDurability = 0,
                TargetSpace = "bag", BagTab = "consumable",
                Rarity = 0, MinLevel = 1, IconPath = "sprite/item/stackable/recover.img", IconFrame = 0
            },
            new CatalogItem
            {
                Id = 10400, Name = "残破的牛皮背心", Explain = "已核实测试上衣（支持 Schema 7+ 穿戴至装备槽 Slot 14）",
                Category = "armor", SubCategory = "上衣", ItemSlot = "上衣", ItemType = "布甲", Job = "common",
                PvfPath = "equipment/character/common/jacket/cloth/vest_owool.equ", Verified = true,
                SlotMin = 9, SlotMax = 48, DefaultData = 0, DefaultDurability = 60,
                TargetSpace = "bag", BagTab = "equip",
                Rarity = 0, Grade = 20, MinLevel = 1, IconPath = "sprite/item/iconarmor.img", IconFrame = 21
            },
            new CatalogItem
            {
                Id = 1, Name = "复活币", Explain = "常见消耗品模板",
                Category = "consumable", SubCategory = "消耗品", ItemSlot = "", ItemType = "消耗品", Job = "common",
                PvfPath = "stackable/coin.stk", Verified = false,
                SlotMin = 65, SlotMax = 104, DefaultData = 10, DefaultDurability = 0,
                TargetSpace = "bag", BagTab = "consumable",
                Rarity = 2, MinLevel = 1
            },
            new CatalogItem
            {
                Id = 8, Name = "雷米的援助", Explain = "常见恢复药剂",
                Category = "consumable", SubCategory = "恢复药剂", ItemSlot = "", ItemType = "恢复药剂", Job = "common",
                PvfPath = "stackable/cash/hands_remy.stk", Verified = false,
                SlotMin = 65, SlotMax = 104, DefaultData = 20, DefaultDurability = 0,
                TargetSpace = "bag", BagTab = "consumable",
                Rarity = 1, MinLevel = 1
            }
        };

        var ownsTx = existingTx == null;
        var tx = existingTx ?? conn.BeginTransaction();
        try
        {
            foreach (var s in seeds)
            {
                using var up = conn.CreateCommand();
                up.Transaction = tx;
                up.CommandText = """
                    INSERT INTO items(id, name, explain, category, sub_category, item_slot, item_type, job, pvf_path, verified, slot_min, slot_max, default_data, default_durability, target_space, bag_tab, rarity, grade, min_level, icon_path, icon_frame)
                    VALUES($id, $name, $exp, $cat, $sub, $islot, $itype, $job, $path, $ver, $smin, $smax, $data, $dura, $tsp, $btab, $rar, $grd, $lvl, $icon, $ifrm)
                    ON CONFLICT(id) DO UPDATE SET
                        verified = MAX(items.verified, excluded.verified),
                        name = CASE WHEN excluded.verified = 1 THEN excluded.name ELSE items.name END,
                        explain = CASE WHEN excluded.verified = 1 THEN excluded.explain ELSE items.explain END,
                        item_slot = CASE WHEN excluded.verified = 1 OR items.item_slot = '' THEN excluded.item_slot ELSE items.item_slot END,
                        item_type = CASE WHEN excluded.verified = 1 OR items.item_type = '' THEN excluded.item_type ELSE items.item_type END,
                        slot_min = excluded.slot_min,
                        slot_max = excluded.slot_max,
                        target_space = excluded.target_space,
                        bag_tab = excluded.bag_tab,
                        icon_path = CASE WHEN items.icon_path = '' THEN excluded.icon_path ELSE items.icon_path END,
                        icon_frame = CASE WHEN items.icon_path = '' THEN excluded.icon_frame ELSE items.icon_frame END
                    """;
                up.Parameters.AddWithValue("$id", s.Id);
                up.Parameters.AddWithValue("$name", s.Name);
                up.Parameters.AddWithValue("$exp", s.Explain);
                up.Parameters.AddWithValue("$cat", s.Category);
                up.Parameters.AddWithValue("$sub", s.SubCategory);
                up.Parameters.AddWithValue("$islot", s.ItemSlot);
                up.Parameters.AddWithValue("$itype", s.ItemType);
                up.Parameters.AddWithValue("$job", s.Job);
                up.Parameters.AddWithValue("$path", s.PvfPath);
                up.Parameters.AddWithValue("$ver", s.Verified ? 1 : 0);
                up.Parameters.AddWithValue("$smin", s.SlotMin);
                up.Parameters.AddWithValue("$smax", s.SlotMax);
                up.Parameters.AddWithValue("$data", s.DefaultData);
                up.Parameters.AddWithValue("$dura", s.DefaultDurability);
                up.Parameters.AddWithValue("$tsp", s.TargetSpace);
                up.Parameters.AddWithValue("$btab", s.BagTab);
                up.Parameters.AddWithValue("$rar", s.Rarity);
                up.Parameters.AddWithValue("$grd", s.Grade);
                up.Parameters.AddWithValue("$lvl", s.MinLevel);
                up.Parameters.AddWithValue("$icon", s.IconPath);
                up.Parameters.AddWithValue("$ifrm", s.IconFrame);
                up.ExecuteNonQuery();
            }
            if (ownsTx) tx.Commit();
        }
        finally
        {
            if (ownsTx) tx.Dispose();
        }
    }

    public bool IsPvfToolAvailable(string serverRootDir, string clientDir)
    {
        var lib = Path.Combine(serverRootDir, "build", "115us-isolation", "pvfut-libs", "PvfCode.Services.dll");
        return File.Exists(lib) &&
               File.Exists(Path.Combine(clientDir, "DFO.exe")) &&
               File.Exists(Path.Combine(clientDir, "Script.pvf")) &&
               File.Exists(Path.Combine(clientDir, "sk.dat"));
    }

    public CatalogStatus GetStatus()
    {
        EnsureInitialized();
        var status = new CatalogStatus
        {
            Ready = true,
            CatalogDbPath = _dbPath,
            PvfAvailable = IsPvfToolAvailable(_config.Current.ServerRootDir, _config.Current.ClientDir)
        };

        using var conn = OpenDb();
        using (var cmd = conn.CreateCommand())
        {
            cmd.CommandText = "SELECT key, value FROM meta";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                var k = r.GetString(0);
                var v = r.GetString(1);
                if (k == "last_indexed_at") status.LastIndexedAt = v;
                if (k == "indexed_from_pvf") status.IndexedFromPvf = v == "1";
            }
        }

        using (var cmd = conn.CreateCommand())
        {
            cmd.CommandText = "SELECT category, COUNT(*), SUM(verified) FROM items GROUP BY category";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                var cat = r.GetString(0);
                var cnt = r.GetInt32(1);
                var ver = r.IsDBNull(2) ? 0 : r.GetInt32(2);
                status.CategoryCounts[cat] = cnt;
                status.TotalItems += cnt;
                status.VerifiedCount += ver;
            }
        }

        return status;
    }

    public CatalogQueryResult Query(CatalogQueryRequest req)
    {
        EnsureInitialized();
        var page = Math.Max(1, req.Page);
        var pageSize = Math.Clamp(req.PageSize, 1, 100);
        var kw = (req.Keyword ?? "").Trim();
        var cat = (req.Category ?? "verified").Trim().ToLowerInvariant();
        var sub = (req.SubCategory ?? "").Trim();
        var slot = (req.Slot ?? "").Trim();
        var itemType = (req.ItemType ?? "").Trim();
        var job = (req.Job ?? "").Trim().ToLowerInvariant();

        using var conn = OpenDb();

        var where = new List<string>();
        var parms = new List<(string, object)>();

        if (req.OnlyVerified || cat == "verified")
        {
            where.Add("verified = 1");
        }
        else if (cat != "all" && !string.IsNullOrEmpty(cat))
        {
            where.Add("category = $cat");
            parms.Add(("$cat", cat));
        }

        if (!string.IsNullOrEmpty(sub))
        {
            where.Add("sub_category = $sub");
            parms.Add(("$sub", sub));
        }

        if (!string.IsNullOrEmpty(slot))
        {
            where.Add("item_slot = $islot");
            parms.Add(("$islot", slot));
        }

        if (!string.IsNullOrEmpty(itemType))
        {
            where.Add("item_type = $itype");
            parms.Add(("$itype", itemType));
        }

        if (!string.IsNullOrEmpty(job) && job != "all")
        {
            if (cat == "weapon")
            {
                var jobs = ExpandWeaponJobs(job);
                var phs = jobs.Select((_, i) => $"$wj{i}").ToArray();
                where.Add($"(job IN ({string.Join(",", phs)}) OR job = 'common')");
                for (int i = 0; i < jobs.Length; i++) parms.Add((phs[i], jobs[i]));
            }
            else
            {
                where.Add("(job = $job OR job = 'common')");
                parms.Add(("$job", job));
            }
        }

        if (req.Rarity >= 0)
        {
            where.Add("rarity = $rar");
            parms.Add(("$rar", req.Rarity));
        }

        if (req.MinLevel > 0)
        {
            where.Add("min_level >= $minLvl");
            parms.Add(("$minLvl", req.MinLevel));
        }

        if (req.MaxLevel > 0)
        {
            where.Add("min_level <= $maxLvl");
            parms.Add(("$maxLvl", req.MaxLevel));
        }

        if (req.PartSetIndex > 0)
        {
            where.Add("part_set_index = $psi");
            parms.Add(("$psi", req.PartSetIndex));
        }

        long? exactId = null;
        if (!string.IsNullOrEmpty(kw))
        {
            if (long.TryParse(kw, out var parsedId))
            {
                exactId = parsedId;
                where.Add("(id = $eid OR CAST(id AS TEXT) LIKE $kwLike OR name LIKE $kwLike OR pvf_path LIKE $kwLike)");
                parms.Add(("$eid", parsedId));
                parms.Add(("$kwLike", $"%{kw}%"));
            }
            else
            {
                where.Add("(name LIKE $kwLike OR pvf_path LIKE $kwLike OR sub_category LIKE $kwLike OR item_slot LIKE $kwLike OR item_type LIKE $kwLike OR set_name LIKE $kwLike)");
                parms.Add(("$kwLike", $"%{kw}%"));
            }
        }

        var whereSql = where.Count > 0 ? "WHERE " + string.Join(" AND ", where) : "";

        // Fetch available orthogonal slots and types under current category/job scope
        var baseFilterWhere = new List<string>();
        var baseFilterParms = new List<(string, object)>();
        if (req.OnlyVerified || cat == "verified")
        {
            baseFilterWhere.Add("verified = 1");
        }
        else if (cat is not ("all" or ""))
        {
            baseFilterWhere.Add("category = $fCat");
            baseFilterParms.Add(("$fCat", cat));
        }
        if (!string.IsNullOrEmpty(job) && job != "all")
        {
            var sJobs = cat == "weapon" ? ExpandWeaponJobs(job) : [job];
            var phs = sJobs.Select((_, i) => $"$fj{i}").ToArray();
            baseFilterWhere.Add($"(job IN ({string.Join(",", phs)}) OR job = 'common')");
            for (int i = 0; i < sJobs.Length; i++) baseFilterParms.Add((phs[i], sJobs[i]));
        }

        var rawSubs = new List<string>();
        var rawSlots = new List<string>();
        var rawTypes = new List<string>();
        var baseWhereSql = baseFilterWhere.Count > 0 ? "WHERE " + string.Join(" AND ", baseFilterWhere) : "";
        {
            using var sc = conn.CreateCommand();
            sc.CommandText = $"SELECT DISTINCT sub_category FROM items {baseWhereSql} ORDER BY sub_category LIMIT 100";
            foreach (var (k, v) in baseFilterParms) sc.Parameters.AddWithValue(k, v);
            using var sr = sc.ExecuteReader();
            while (sr.Read())
            {
                var sv = sr.GetString(0);
                if (!string.IsNullOrEmpty(sv)) rawSubs.Add(sv);
            }
        }
        {
            var slotConds = new List<string>(baseFilterWhere) { "item_slot <> ''" };
            using var sc = conn.CreateCommand();
            sc.CommandText = $"SELECT DISTINCT item_slot FROM items WHERE {string.Join(" AND ", slotConds)} LIMIT 100";
            foreach (var (k, v) in baseFilterParms) sc.Parameters.AddWithValue(k, v);
            using var sr = sc.ExecuteReader();
            while (sr.Read())
            {
                var sv = sr.GetString(0);
                if (!string.IsNullOrEmpty(sv)) rawSlots.Add(sv);
            }
        }
        {
            var typeConds = new List<string>(baseFilterWhere) { "item_type <> ''" };
            using var sc = conn.CreateCommand();
            foreach (var (k, v) in baseFilterParms) sc.Parameters.AddWithValue(k, v);
            if (!string.IsNullOrEmpty(slot))
            {
                typeConds.Add("item_slot = $ftSlot");
                sc.Parameters.AddWithValue("$ftSlot", slot);
            }
            sc.CommandText = $"SELECT DISTINCT item_type FROM items WHERE {string.Join(" AND ", typeConds)} LIMIT 100";
            using var sr = sc.ExecuteReader();
            while (sr.Read())
            {
                var sv = sr.GetString(0);
                if (!string.IsNullOrEmpty(sv)) rawTypes.Add(sv);
            }
        }
        var slotList = SortOrdered(rawSlots, PreferredSlotOrder);
        var typeList = SortOrdered(rawTypes, PreferredTypeOrder);
        var subList = rawSubs;

        int total;
        using (var cntCmd = conn.CreateCommand())
        {
            cntCmd.CommandText = $"SELECT COUNT(*) FROM items {whereSql}";
            foreach (var (k, v) in parms) cntCmd.Parameters.AddWithValue(k, v);
            total = Convert.ToInt32(cntCmd.ExecuteScalar());
        }

        var sortTail = (req.SortBy ?? "default").ToLowerInvariant() switch
        {
            "rarity_desc" => "rarity DESC, min_level DESC, id ASC",
            "level_desc" => "min_level DESC, rarity DESC, id ASC",
            "id_asc" => "id ASC",
            _ => "verified DESC, id ASC"
        };
        var orderSql = exactId.HasValue
            ? $"ORDER BY CASE WHEN id = $eid THEN 0 ELSE 1 END, {sortTail}"
            : $"ORDER BY {sortTail}";

        var items = new List<CatalogItem>();
        using (var q = conn.CreateCommand())
        {
            q.CommandText = $"""
                SELECT id, name, explain, category, sub_category, item_slot, item_type, job, pvf_path, verified, slot_min, slot_max, default_data, default_durability,
                       target_space, bag_tab, rarity, grade, min_level, part_set_index, set_name, icon_path, icon_frame, variation_code, avatar_slot
                FROM items
                {whereSql}
                {orderSql}
                LIMIT $limit OFFSET $offset
                """;
            foreach (var (k, v) in parms) q.Parameters.AddWithValue(k, v);
            q.Parameters.AddWithValue("$limit", pageSize);
            q.Parameters.AddWithValue("$offset", (page - 1) * pageSize);

            using var r = q.ExecuteReader();
            while (r.Read())
            {
                items.Add(new CatalogItem
                {
                    Id = r.GetInt64(0),
                    Name = r.GetString(1),
                    Explain = r.GetString(2),
                    Category = r.GetString(3),
                    SubCategory = r.GetString(4),
                    ItemSlot = r.GetString(5),
                    ItemType = r.GetString(6),
                    Job = r.GetString(7),
                    PvfPath = r.GetString(8),
                    Verified = r.GetInt32(9) != 0,
                    SlotMin = r.GetInt32(10),
                    SlotMax = r.GetInt32(11),
                    DefaultData = r.GetInt64(12),
                    DefaultDurability = r.GetInt32(13),
                    TargetSpace = r.GetString(14),
                    BagTab = r.GetString(15),
                    Rarity = r.GetInt32(16),
                    Grade = r.GetInt32(17),
                    MinLevel = r.GetInt32(18),
                    PartSetIndex = r.GetInt32(19),
                    SetName = r.GetString(20),
                    IconPath = r.GetString(21),
                    IconFrame = r.GetInt32(22),
                    VariationCode = r.GetString(23),
                    AvatarSlot = r.GetString(24)
                });
            }
        }

        return new CatalogQueryResult
        {
            Total = total,
            Page = page,
            PageSize = pageSize,
            Items = items,
            SubCategories = subList,
            Slots = slotList,
            ItemTypes = typeList
        };
    }

    public Dictionary<string, CatalogItemBrief> ResolveItems(IEnumerable<long> ids)
    {
        EnsureInitialized();
        var list = ids.Distinct().Where(x => x > 0).ToList();
        var map = new Dictionary<string, CatalogItemBrief>();
        if (list.Count == 0) return map;

        using var conn = OpenDb();
        for (int i = 0; i < list.Count; i += 200)
        {
            var chunk = list.Skip(i).Take(200).ToList();
            var placeholders = string.Join(",", chunk.Select((_, idx) => $"$p{idx}"));
            using var cmd = conn.CreateCommand();
            cmd.CommandText = $"SELECT id, name, rarity, icon_path, icon_frame, category, min_level FROM items WHERE id IN ({placeholders})";
            for (int j = 0; j < chunk.Count; j++)
                cmd.Parameters.AddWithValue($"$p{j}", chunk[j]);
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                var id = r.GetInt64(0);
                map[id.ToString()] = new CatalogItemBrief
                {
                    Id = id,
                    Name = r.GetString(1),
                    Rarity = r.GetInt32(2),
                    IconPath = r.GetString(3),
                    IconFrame = r.GetInt32(4),
                    Category = r.GetString(5),
                    MinLevel = r.GetInt32(6)
                };
            }
        }
        return map;
    }

    public List<AvatarSetSummary> GetAvatarSets(string jobId, int rarity = -1)
    {
        EnsureInitialized();
        var list = new List<AvatarSetSummary>();
        using var conn = OpenDb();
        using var cmd = conn.CreateCommand();
        var rarSql = rarity >= 0 ? "AND rarity = $rar" : "";
        cmd.CommandText = $"""
            SELECT part_set_index,
                   MAX(CASE WHEN set_name <> '' AND set_name NOT LIKE '套装 #%' THEN set_name ELSE '' END) AS real_sname,
                   MIN(CASE WHEN name NOT LIKE '%(#%' AND name <> '' THEN name END) AS sample_name,
                   COUNT(DISTINCT CASE WHEN avatar_slot <> '' THEN avatar_slot END) AS slot_cnt,
                   COUNT(*) AS cnt,
                   MAX(rarity) AS rar,
                   MAX(min_level) AS lvl
            FROM items
            WHERE category = 'avatar' AND part_set_index > 0 AND (job = $job OR job = 'common') {rarSql}
            GROUP BY part_set_index
            HAVING cnt >= 2
            ORDER BY slot_cnt DESC, rar DESC, cnt DESC, part_set_index ASC
            LIMIT 400
            """;
        cmd.Parameters.AddWithValue("$job", (jobId ?? "swordman").ToLowerInvariant());
        if (rarity >= 0) cmd.Parameters.AddWithValue("$rar", rarity);
        using var r = cmd.ExecuteReader();
        while (r.Read())
        {
            var psi = r.GetInt32(0);
            var realSetName = r.IsDBNull(1) ? "" : r.GetString(1);
            var sampleName = r.IsDBNull(2) ? "" : r.GetString(2);
            var slotCnt = r.GetInt32(3);
            var cnt = r.GetInt32(4);
            var rar = r.GetInt32(5);
            var lvl = r.GetInt32(6);

            string displayName = psi switch
            {
                1 => "普通装扮套装 (#1)",
                2 => "高级装扮套装 (#2)",
                3 => "稀有装扮 / 天空套装 (#3)",
                _ when !string.IsNullOrWhiteSpace(realSetName) => realSetName,
                _ when !string.IsNullOrWhiteSpace(sampleName) =>
                    $"#{psi} · {(sampleName.Length > 22 ? sampleName[..22] + "…" : sampleName)}",
                _ => $"套装 #{psi}"
            };

            list.Add(new AvatarSetSummary
            {
                PartSetIndex = psi,
                SetName = displayName,
                PieceCount = slotCnt > 0 ? slotCnt : cnt,
                Rarity = rar,
                MinLevel = lvl
            });
        }
        return list;
    }

    public List<AvatarPartInfo> GetAvatarSetPieces(string jobId, int partSetIndex)
    {
        EnsureInitialized();
        var list = new List<AvatarPartInfo>();
        using var conn = OpenDb();
        using var cmd = conn.CreateCommand();
        cmd.CommandText = """
            SELECT id, name, avatar_slot, variation_code, rarity, grade, min_level, part_set_index, set_name, icon_path, icon_frame
            FROM items
            WHERE category = 'avatar' AND part_set_index = $psi AND (job = $job OR job = 'common')
                  AND avatar_slot <> '' AND variation_code <> ''
            ORDER BY CASE WHEN name NOT LIKE '%(#%' THEN 0 ELSE 1 END, id ASC
            """;
        cmd.Parameters.AddWithValue("$psi", partSetIndex);
        cmd.Parameters.AddWithValue("$job", (jobId ?? "swordman").ToLowerInvariant());
        var seenSlots = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        using var r = cmd.ExecuteReader();
        while (r.Read())
        {
            var slot = r.GetString(2);
            if (!seenSlots.Add(slot)) continue;
            list.Add(new AvatarPartInfo
            {
                TemplateId = r.GetInt64(0),
                DisplayName = r.GetString(1),
                Slot = slot,
                Code = r.GetString(3),
                Rarity = r.GetInt32(4),
                Grade = r.GetInt32(5),
                MinLevel = r.GetInt32(6),
                PartSetIndex = r.GetInt32(7),
                SetName = r.GetString(8),
                IconPath = r.GetString(9),
                IconFrame = r.GetInt32(10),
                PaletteCount = 1
            });
        }
        return list;
    }

    public List<AvatarSetColorVariant> GetAvatarSetVariants(string jobId, int partSetIndex, DnfSpriteService sprites, string clientDir)
    {
        EnsureInitialized();
        var job = (jobId ?? "swordman").ToLowerInvariant();
        var rawPieces = new List<AvatarPartInfo>();
        using (var conn = OpenDb())
        using (var cmd = conn.CreateCommand())
        {
            cmd.CommandText = """
                SELECT id, name, avatar_slot, variation_code, rarity, grade, min_level, part_set_index, set_name, icon_path, icon_frame
                FROM items
                WHERE category = 'avatar' AND part_set_index = $psi AND (job = $job OR job = 'common')
                      AND avatar_slot <> '' AND variation_code <> ''
                ORDER BY CASE WHEN name NOT LIKE '%(#%' THEN 0 ELSE 1 END, id ASC
                """;
            cmd.Parameters.AddWithValue("$psi", partSetIndex);
            cmd.Parameters.AddWithValue("$job", job);
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                rawPieces.Add(new AvatarPartInfo
                {
                    TemplateId = r.GetInt64(0),
                    DisplayName = r.GetString(1),
                    Slot = r.GetString(2),
                    Code = r.GetString(3),
                    Rarity = r.GetInt32(4),
                    Grade = r.GetInt32(5),
                    MinLevel = r.GetInt32(6),
                    PartSetIndex = r.GetInt32(7),
                    SetName = r.GetString(8),
                    IconPath = r.GetString(9),
                    IconFrame = r.GetInt32(10),
                    PaletteCount = 1
                });
            }
        }

        if (rawPieces.Count == 0) return [];

        static string ExtractSuffix(string code)
        {
            if (code.Length >= 4 && code.All(char.IsDigit))
                return code[^2..];
            return "00";
        }

        // Group pieces by variation suffix (00, 01, 02, 03...)
        var bySuffix = new Dictionary<string, Dictionary<string, AvatarPartInfo>>(StringComparer.Ordinal);
        foreach (var p in rawPieces)
        {
            var suf = ExtractSuffix(p.Code);
            if (!bySuffix.TryGetValue(suf, out var slotMap))
            {
                slotMap = new Dictionary<string, AvatarPartInfo>(StringComparer.OrdinalIgnoreCase);
                bySuffix[suf] = slotMap;
            }
            if (!slotMap.ContainsKey(p.Slot))
                slotMap[p.Slot] = p;
        }

        // Keep suffixes covering >= 2 slots when multiple exist (avoids lone odd variants cluttering the bar)
        var candidateSuffixes = bySuffix
            .Where(kv => kv.Value.Count >= 2)
            .Select(kv => kv.Key)
            .OrderBy(s => s, StringComparer.Ordinal)
            .ToList();
        if (candidateSuffixes.Count == 0)
            candidateSuffixes = bySuffix.Keys.OrderBy(s => s, StringComparer.Ordinal).ToList();

        // Fallback base map (prefer "00", else first suffix) for any missing slot in a color variant
        var baseMap = bySuffix.TryGetValue("00", out var bm) ? bm : bySuffix[candidateSuffixes[0]];
        var allSlots = new HashSet<string>(rawPieces.Select(p => p.Slot), StringComparer.OrdinalIgnoreCase);

        // If only 1 variation suffix exists, check if the coat/first piece has IMG v6 multi-palettes
        if (candidateSuffixes.Count == 1)
        {
            var onlySuf = candidateSuffixes[0];
            var map = bySuffix[onlySuf];
            var rep = map.TryGetValue("coat", out var c0) ? c0 : map.Values.First();
            var palCount = sprites.ProbePartPaletteCount(clientDir, job, rep.Slot, rep.Code);
            if (palCount > 1)
            {
                var palVariants = new List<AvatarSetColorVariant>(Math.Min(palCount, 12));
                var orderedPieces = map.Values.ToList();
                for (int pi = 0; pi < Math.Min(palCount, 12); pi++)
                {
                    palVariants.Add(new AvatarSetColorVariant
                    {
                        Key = $"p:{pi}",
                        Suffix = onlySuf,
                        PaletteIndex = pi,
                        Label = $"配色 {pi + 1}",
                        SwatchHex = sprites.SamplePartSwatchHex(clientDir, job, rep.Slot, rep.Code, pi),
                        PieceCount = orderedPieces.Count,
                        Pieces = orderedPieces
                    });
                }
                return palVariants;
            }
        }

        // Build multi-variant color options (A款 / B款 / C款 / D款 ...)
        var result = new List<AvatarSetColorVariant>(Math.Min(candidateSuffixes.Count, 16));
        foreach (var suf in candidateSuffixes.Take(16))
        {
            var map = bySuffix[suf];
            var merged = new List<AvatarPartInfo>();
            foreach (var slot in allSlots)
            {
                if (map.TryGetValue(slot, out var hit)) merged.Add(hit);
                else if (baseMap.TryGetValue(slot, out var fb)) merged.Add(fb);
            }

            // Pick coat (or first visual part) for real swatch sampling
            var rep = map.TryGetValue("coat", out var coat) ? coat
                : map.TryGetValue("pants", out var pants) ? pants
                : map.TryGetValue("hair", out var hair) ? hair
                : map.Values.First();

            string label = FormatVariantLabel(suf, map.Values);
            result.Add(new AvatarSetColorVariant
            {
                Key = $"v:{suf}",
                Suffix = suf,
                PaletteIndex = 0,
                Label = label,
                SwatchHex = sprites.SamplePartSwatchHex(clientDir, job, rep.Slot, rep.Code, 0),
                PieceCount = map.Count,
                Pieces = merged
            });
        }
        return result;
    }

    private static string FormatVariantLabel(string suffix, IEnumerable<AvatarPartInfo> pieces)
    {
        foreach (var p in pieces)
        {
            var m = Regex.Match(p.DisplayName ?? "", @"\[Type\s*([A-Z0-9]+)\]", RegexOptions.IgnoreCase);
            if (m.Success) return $"{m.Groups[1].Value.ToUpperInvariant()}款";
        }
        if (int.TryParse(suffix, out var idx) && idx is >= 0 and <= 25)
            return $"{(char)('A' + idx)}款";
        return $"款{suffix}";
    }

    public AvatarPartListResult QueryAvatarCatalog(AvatarCatalogQueryRequest req)
    {
        EnsureInitialized();
        var page = Math.Max(1, req.Page);
        var pageSize = Math.Clamp(req.PageSize, 1, 120);
        var job = (req.Job ?? "swordman").ToLowerInvariant();
        var slot = (req.Slot ?? "coat").ToLowerInvariant();
        var kw = (req.Keyword ?? "").Trim();

        using var conn = OpenDb();
        var where = new List<string> { "category = 'avatar'", "avatar_slot = $slot", "(job = $job OR job = 'common')", "(variation_code <> '' OR icon_path <> '')" };
        var parms = new List<(string, object)> { ("$slot", slot), ("$job", job) };

        if (req.Rarity >= 0) { where.Add("rarity = $rar"); parms.Add(("$rar", req.Rarity)); }
        if (req.MinLevel > 0) { where.Add("min_level >= $minLvl"); parms.Add(("$minLvl", req.MinLevel)); }
        if (req.MaxLevel > 0) { where.Add("min_level <= $maxLvl"); parms.Add(("$maxLvl", req.MaxLevel)); }
        if (req.PartSetIndex > 0) { where.Add("part_set_index = $psi"); parms.Add(("$psi", req.PartSetIndex)); }
        if (!string.IsNullOrWhiteSpace(req.ColorSuffix)) { where.Add("variation_code LIKE $csuf"); parms.Add(("$csuf", $"%{req.ColorSuffix.Trim()}")); }
        if (!string.IsNullOrEmpty(kw))
        {
            where.Add("(name LIKE $kw OR variation_code LIKE $kw OR CAST(id AS TEXT) LIKE $kw OR set_name LIKE $kw)");
            parms.Add(("$kw", $"%{kw}%"));
        }

        var whereSql = "WHERE " + string.Join(" AND ", where);
        int total;
        using (var cnt = conn.CreateCommand())
        {
            cnt.CommandText = $"SELECT COUNT(*) FROM items {whereSql}";
            foreach (var (k, v) in parms) cnt.Parameters.AddWithValue(k, v);
            total = Convert.ToInt32(cnt.ExecuteScalar());
        }

        var parts = new List<AvatarPartInfo>();
        using (var cmd = conn.CreateCommand())
        {
            cmd.CommandText = $"""
                SELECT id, name, avatar_slot, variation_code, rarity, grade, min_level, part_set_index, set_name, icon_path, icon_frame
                FROM items
                {whereSql}
                ORDER BY CASE WHEN variation_code <> '' THEN 0 ELSE 1 END, rarity DESC, part_set_index DESC, id ASC
                LIMIT $limit OFFSET $offset
                """;
            foreach (var (k, v) in parms) cmd.Parameters.AddWithValue(k, v);
            cmd.Parameters.AddWithValue("$limit", pageSize);
            cmd.Parameters.AddWithValue("$offset", (page - 1) * pageSize);
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                parts.Add(new AvatarPartInfo
                {
                    TemplateId = r.GetInt64(0),
                    DisplayName = r.GetString(1),
                    Slot = r.GetString(2),
                    Code = r.GetString(3),
                    Rarity = r.GetInt32(4),
                    Grade = r.GetInt32(5),
                    MinLevel = r.GetInt32(6),
                    PartSetIndex = r.GetInt32(7),
                    SetName = r.GetString(8),
                    IconPath = r.GetString(9),
                    IconFrame = r.GetInt32(10),
                    PaletteCount = 1
                });
            }
        }

        return new AvatarPartListResult
        {
            Job = job,
            Slot = slot,
            Total = total,
            Page = page,
            PageSize = pageSize,
            FromCatalog = total > 0,
            Parts = parts
        };
    }

    public Dictionary<string, string> ResolveNames(IEnumerable<long> ids)
    {
        EnsureInitialized();
        var list = ids.Distinct().Where(x => x > 0).ToList();
        var map = new Dictionary<string, string>();
        if (list.Count == 0) return map;

        using var conn = OpenDb();
        // Query in chunks of 200 to stay comfortably within SQLite variable limits
        for (int i = 0; i < list.Count; i += 200)
        {
            var chunk = list.Skip(i).Take(200).ToList();
            var placeholders = string.Join(",", chunk.Select((_, idx) => $"$p{idx}"));
            using var cmd = conn.CreateCommand();
            cmd.CommandText = $"SELECT id, name FROM items WHERE id IN ({placeholders})";
            for (int j = 0; j < chunk.Count; j++)
                cmd.Parameters.AddWithValue($"$p{j}", chunk[j]);
            using var r = cmd.ExecuteReader();
            while (r.Read())
                map[r.GetInt64(0).ToString()] = r.GetString(1);
        }
        return map;
    }

    public List<AvatarAnimationPreset> GetJobAnimations(string jobId, int frameCount)
    {
        EnsureInitialized();
        var fallback = new DnfSpriteService().GetDefaultAnimations(jobId, frameCount);
        var result = new List<AvatarAnimationPreset>();

        try
        {
            using var conn = OpenDb();
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT action, frames_json, delays_json FROM job_animations WHERE job = $j";
            cmd.Parameters.AddWithValue("$j", jobId.ToLowerInvariant());
            var dbMap = new Dictionary<string, (List<int> Frames, List<int> Delays)>(StringComparer.OrdinalIgnoreCase);
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                var action = r.GetString(0);
                var frames = JsonSerializer.Deserialize<List<int>>(r.GetString(1)) ?? [];
                var delays = JsonSerializer.Deserialize<List<int>>(r.GetString(2)) ?? [];
                if (frames.Count > 0) dbMap[action] = (frames, delays);
            }

            foreach (var preset in fallback)
            {
                if (dbMap.TryGetValue(preset.Action, out var saved))
                {
                    var valid = saved.Frames.Where(f => f >= 0 && f < frameCount).ToList();
                    if (valid.Count > 0)
                    {
                        var dls = saved.Delays.Count == saved.Frames.Count
                            ? saved.Delays.Take(valid.Count).Select(d => Math.Clamp(d, 40, 800)).ToList()
                            : Enumerable.Repeat(100, valid.Count).ToList();
                        result.Add(new AvatarAnimationPreset
                        {
                            Action = preset.Action,
                            Label = preset.Label,
                            Frames = valid,
                            Delays = dls
                        });
                        continue;
                    }
                }
                result.Add(preset);
            }
            return result;
        }
        catch
        {
            return fallback;
        }
    }

    public async Task<CatalogStatus> BuildFromPvfAsync(Action<int, string>? onProgress = null)
    {
        EnsureInitialized();
        return await Task.Run(() =>
        {
            var serverRoot = _config.Current.ServerRootDir;
            var clientDir = _config.Current.ClientDir;
            var libDir = Path.Combine(serverRoot, "build", "115us-isolation", "pvfut-libs");
            var serviceDll = Path.Combine(libDir, "PvfCode.Services.dll");
            var exe = Path.Combine(clientDir, "DFO.exe");
            var pvf = Path.Combine(clientDir, "Script.pvf");
            var sidecar = Path.Combine(clientDir, "sk.dat");

            if (!File.Exists(serviceDll))
                throw new FileNotFoundException("未找到 PVF 读取组件 PvfCode.Services.dll（请确保 build/115us-isolation/pvfut-libs 完整）", serviceDll);
            if (!File.Exists(exe) || !File.Exists(pvf) || !File.Exists(sidecar))
                throw new FileNotFoundException("客户端缺少 DFO.exe / Script.pvf / sk.dat");

            onProgress?.Invoke(5, "正在加载 115US PVF 读取器并派生密钥...");

            var alc = new PvfIsolatedLoadContext(libDir);
            byte[][]? keys = null;
            try
            {
                Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
                var asm = alc.LoadFromAssemblyPath(serviceDll);
                var outer = asm.GetType("Cn100Outer.Cn100", true)!;
                var archive = asm.GetType("PvfCode.Services.PvfNkpi.NewNkpiArchive", true)!;
                var codec = asm.GetType("PvfCode.Services.PvfNkpi.NewNkpiScriptCodec", true)!;

                var target = new byte[PvfKeyWindow];
                using (var f = File.OpenRead(exe))
                {
                    f.Position = PvfKeyOffset;
                    f.ReadExactly(target);
                }
                var endMarker = "-----END PRIVATE KEY-----"u8;
                var finish = target.AsSpan().IndexOf(endMarker);
                if (finish <= 0 || finish + endMarker.Length > 928)
                    throw new InvalidDataException("DFO.exe 密钥资源段布局不匹配");

                var side = File.ReadAllBytes(sidecar);
                var companion = Convert.FromHexString(Encoding.ASCII.GetString(target, 928, 64));
                var pem = Encoding.ASCII.GetString(target, 0, finish + endMarker.Length);
                try
                {
                    keys = (byte[][]?)outer.GetMethod("DeriveKeys")!.Invoke(null, [side, pem, companion])
                        ?? throw new InvalidDataException("PVF 密钥派生失败");
                }
                finally
                {
                    CryptographicOperations.ZeroMemory(target);
                    CryptographicOperations.ZeroMemory(side);
                    CryptographicOperations.ZeroMemory(companion);
                }

                var needed = (new FileInfo(pvf).Length + PvfSegment - 1) / PvfSegment;
                var check = outer.GetMethod("HeadUnwrapsToNkpi", BindingFlags.NonPublic | BindingFlags.Static)!;
                if (keys.Length < needed || check.Invoke(null, [pvf, keys]) is not true)
                    throw new InvalidDataException("PVF 密钥头部校验失败");

                BindingFlags flags = BindingFlags.NonPublic | BindingFlags.Static;
                outer.GetField("_keys", flags)!.SetValue(null, keys);
                outer.GetField("_keyDir", flags)!.SetValue(null, Path.GetDirectoryName(pvf));

                onProgress?.Invoke(15, "正在打开 Script.pvf 索引表...");
                var opened = archive.GetMethod("Open")!.Invoke(null, [pvf])
                    ?? throw new InvalidDataException("无法打开 Script.pvf");

                static object GetProp(object obj, string prop) => obj.GetType().GetProperty(prop)!.GetValue(obj)!;
                var pool = GetProp(opened, "StringPool");
                var entries = (IList)GetProp(opened, "Entries");
                var combine = archive.GetMethod("CombinePath")!;
                var read = archive.GetMethod("GetFileRawData")!;
                var decode = codec.GetMethod("DecompileNewScript")!;

                // Wanted bulk files in a single pass
                var wanted = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
                {
                    "list/equipment.lst",
                    "list/stackable.lst",
                    "string/equipment.uv.str",
                    "string/equipment.translate.str",
                    "string/stackable.uv.str",
                    "string/stackable.translate.str"
                };

                // Resolve exact .ani paths via each job's .chr definition
                var chrDefs = new (string JobId, string NpkJob, string ChrPath)[]
                {
                    ("swordman", "swordman", "character/swordman/swordman.chr"),
                    ("atswordman", "swordman", "character/swordman/atswordman.chr"),
                    ("fighter", "fighter", "character/fighter/fighter.chr"),
                    ("atfighter", "fighter", "character/fighter/atfighter.chr"),
                    ("gunner", "gunner", "character/gunner/gunner.chr"),
                    ("atgunner", "gunner", "character/gunner/atgunner.chr"),
                    ("mage", "mage", "character/mage/mage.chr"),
                    ("atmage", "mage", "character/mage/atmage.chr"),
                    ("priest", "priest", "character/priest/priest.chr"),
                    ("atpriest", "priest", "character/priest/atpriest.chr"),
                    ("thief", "thief", "character/thief/thief.chr"),
                    ("knight", "knight", "character/knight/knight.chr"),
                    ("demoniclancer", "demoniclancer", "character/demoniclancer/demoniclancer.chr"),
                    ("gunblader", "gunblader", "character/gunblader/gunblader.chr"),
                    ("archer", "archer", "character/archer/archer.chr"),
                    ("imperialknight", "imperialknight", "character/imperialknight/imperialknight.chr")
                };
                var chrPathMap = chrDefs.ToDictionary(c => c.ChrPath, StringComparer.OrdinalIgnoreCase);

                var fileTexts = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                var chrTexts = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                var aniEntries = new Dictionary<string, object>(StringComparer.OrdinalIgnoreCase);

                onProgress?.Invoke(25, "正在单遍扫描 PVF 条目（装备/消耗品/角色定义）...");
                foreach (object? e in entries)
                {
                    if (e == null) continue;
                    var path = (string)combine.Invoke(null, [GetProp(e, "Path"), GetProp(e, "Name")])!;
                    bool isBulk = wanted.Contains(path);
                    bool isChr = chrPathMap.ContainsKey(path);
                    if (!isBulk && !isChr)
                    {
                        if (path.StartsWith("character/", StringComparison.OrdinalIgnoreCase) &&
                            path.EndsWith(".ani", StringComparison.OrdinalIgnoreCase))
                        {
                            aniEntries[path] = e;
                        }
                        continue;
                    }

                    var kind = (int)GetProp(e, "DataType");
                    var bytes = (byte[])read.Invoke(opened, [e])!;
                    string? txt = kind == 3 ? Encoding.Unicode.GetString(bytes)
                        : kind == 1 ? (string)decode.Invoke(null, [bytes, pool])!
                        : null;
                    if (string.IsNullOrEmpty(txt)) continue;

                    if (isBulk) fileTexts[path] = txt;
                    else if (isChr) chrTexts[path] = txt;
                }

                // Resolve and read exact .ani files referenced by each .chr
                var aniTexts = new Dictionary<(string JobId, string Action), string>();
                var motionTags = new (string Action, string Tag)[]
                {
                    ("rest", "rest motion"),
                    ("stay", "waiting motion"),
                    ("move", "move motion"),
                    ("dash", "dash motion"),
                    ("attack", "attack motion")
                };
                foreach (var def in chrDefs)
                {
                    if (!chrTexts.TryGetValue(def.ChrPath, out var cTxt)) continue;
                    foreach (var (action, tag) in motionTags)
                    {
                        var rel = ExtractFirstAniPathFromChr(cTxt, tag);
                        if (string.IsNullOrEmpty(rel)) continue;
                        var full = $"character/{def.NpkJob}/{rel.TrimStart('/')}";
                        if (!aniEntries.TryGetValue(full, out var ae) && !aniEntries.TryGetValue(rel, out ae)) continue;
                        var kind = (int)GetProp(ae, "DataType");
                        var bytes = (byte[])read.Invoke(opened, [ae])!;
                        string? txt = kind == 3 ? Encoding.Unicode.GetString(bytes)
                            : kind == 1 ? (string)decode.Invoke(null, [bytes, pool])!
                            : null;
                        if (!string.IsNullOrEmpty(txt)) aniTexts[(def.JobId, action)] = txt;
                    }
                }

                onProgress?.Invoke(50, "正在解析中英文名称表...");
                var eqNames = new Dictionary<long, string>();
                var stkNames = new Dictionary<long, string>();

                if (fileTexts.TryGetValue("string/equipment.translate.str", out var eqEn))
                    ParseNameStr(eqEn, eqNames, overwriteOnlyIfEmpty: false);
                if (fileTexts.TryGetValue("string/equipment.uv.str", out var eqZh))
                    ParseNameStr(eqZh, eqNames, overwriteOnlyIfEmpty: true);

                if (fileTexts.TryGetValue("string/stackable.translate.str", out var stkEn))
                    ParseNameStr(stkEn, stkNames, overwriteOnlyIfEmpty: false);
                if (fileTexts.TryGetValue("string/stackable.uv.str", out var stkZh))
                    ParseNameStr(stkZh, stkNames, overwriteOnlyIfEmpty: true);

                onProgress?.Invoke(65, "正在解析物品元数据（稀有度/等级/套装/图标）并写入缓存...");
                using var conn = OpenDb();
                using var tx = conn.BeginTransaction();

                using (var del = conn.CreateCommand())
                {
                    del.Transaction = tx;
                    del.CommandText = "DELETE FROM items WHERE verified = 0; DELETE FROM job_animations;";
                    del.ExecuteNonQuery();
                }

                // Map path -> entry object for fast metadata extraction on .equ / .stk
                var pvfEntryMap = new Dictionary<string, object>(StringComparer.OrdinalIgnoreCase);
                var auraAniMap = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                foreach (object? e in entries)
                {
                    if (e == null) continue;
                    var path = (string)combine.Invoke(null, [GetProp(e, "Path"), GetProp(e, "Name")])!;
                    if (path.EndsWith(".equ", StringComparison.OrdinalIgnoreCase) || path.EndsWith(".stk", StringComparison.OrdinalIgnoreCase))
                        pvfEntryMap[path] = e;
                    else if (path.StartsWith("character/common/animation/aura/", StringComparison.OrdinalIgnoreCase) &&
                             path.EndsWith(".ani", StringComparison.OrdinalIgnoreCase))
                    {
                        try
                        {
                            var k = (int)GetProp(e, "DataType");
                            var bs = (byte[])read.Invoke(opened, [e])!;
                            var at = k == 3 ? Encoding.Unicode.GetString(bs) : k == 1 ? (string)decode.Invoke(null, [bs, pool])! : "";
                            var imgP = ExtractAuraImgBase(at);
                            if (!string.IsNullOrEmpty(imgP)) auraAniMap[path] = imgP;
                        }
                        catch { }
                    }
                }

                int inserted = 0;
                using (var ins = conn.CreateCommand())
                {
                    ins.Transaction = tx;
                    ins.CommandText = """
                        INSERT INTO items(
                            id, name, explain, category, sub_category, item_slot, item_type, job, pvf_path, verified,
                            slot_min, slot_max, default_data, default_durability, target_space, bag_tab,
                            rarity, grade, min_level, part_set_index, set_name, icon_path, icon_frame, variation_code, avatar_slot
                        )
                        VALUES(
                            $id, $name, '', $cat, $sub, $islot, $itype, $job, $path, 0,
                            $smin, $smax, $data, $dura, $tsp, $btab,
                            $rar, $grd, $lvl, $psi, $sname, $icon, $ifrm, $vcode, $aslot
                        )
                        ON CONFLICT(id) DO UPDATE SET
                            name = CASE WHEN items.verified = 1 THEN items.name ELSE excluded.name END,
                            category = CASE WHEN items.verified = 1 THEN items.category ELSE excluded.category END,
                            sub_category = CASE WHEN items.verified = 1 THEN items.sub_category ELSE excluded.sub_category END,
                            item_slot = CASE WHEN items.verified = 1 THEN items.item_slot ELSE excluded.item_slot END,
                            item_type = CASE WHEN items.verified = 1 THEN items.item_type ELSE excluded.item_type END,
                            job = CASE WHEN items.verified = 1 THEN items.job ELSE excluded.job END,
                            pvf_path = excluded.pvf_path,
                            slot_min = excluded.slot_min,
                            slot_max = excluded.slot_max,
                            target_space = excluded.target_space,
                            bag_tab = excluded.bag_tab,
                            rarity = excluded.rarity,
                            grade = excluded.grade,
                            min_level = excluded.min_level,
                            part_set_index = excluded.part_set_index,
                            set_name = excluded.set_name,
                            icon_path = excluded.icon_path,
                            icon_frame = excluded.icon_frame,
                            variation_code = excluded.variation_code,
                            avatar_slot = excluded.avatar_slot
                        """;
                    var pId = ins.Parameters.Add("$id", SqliteType.Integer);
                    var pName = ins.Parameters.Add("$name", SqliteType.Text);
                    var pCat = ins.Parameters.Add("$cat", SqliteType.Text);
                    var pSub = ins.Parameters.Add("$sub", SqliteType.Text);
                    var pISlot = ins.Parameters.Add("$islot", SqliteType.Text);
                    var pIType = ins.Parameters.Add("$itype", SqliteType.Text);
                    var pJob = ins.Parameters.Add("$job", SqliteType.Text);
                    var pPath = ins.Parameters.Add("$path", SqliteType.Text);
                    var pSMin = ins.Parameters.Add("$smin", SqliteType.Integer);
                    var pSMax = ins.Parameters.Add("$smax", SqliteType.Integer);
                    var pData = ins.Parameters.Add("$data", SqliteType.Integer);
                    var pDura = ins.Parameters.Add("$dura", SqliteType.Integer);
                    var pTSp = ins.Parameters.Add("$tsp", SqliteType.Text);
                    var pBTab = ins.Parameters.Add("$btab", SqliteType.Text);
                    var pRar = ins.Parameters.Add("$rar", SqliteType.Integer);
                    var tsvRouting = GetServerTsvMap();
                    var pGrd = ins.Parameters.Add("$grd", SqliteType.Integer);
                    var pLvl = ins.Parameters.Add("$lvl", SqliteType.Integer);
                    var pPsi = ins.Parameters.Add("$psi", SqliteType.Integer);
                    var pSName = ins.Parameters.Add("$sname", SqliteType.Text);
                    var pIcon = ins.Parameters.Add("$icon", SqliteType.Text);
                    var pIFrm = ins.Parameters.Add("$ifrm", SqliteType.Integer);
                    var pVCode = ins.Parameters.Add("$vcode", SqliteType.Text);
                    var pASlot = ins.Parameters.Add("$aslot", SqliteType.Text);

                    void WriteLst(string lstText, bool isEquipment, Dictionary<long, string> names, bool parseMeta)
                    {
                        var lines = lstText.Split('\n');
                        int totalLines = lines.Length;
                        int step = 0;
                        foreach (var raw in lines)
                        {
                            step++;
                            var line = raw.Trim();
                            if (line.Length < 4 || line[0] == '#') continue;
                            int tab = line.IndexOf('\t');
                            if (tab <= 0) continue;
                            if (!long.TryParse(line.AsSpan(0, tab), out var id) || id <= 0) continue;
                            var pathPart = line[(tab + 1)..].Trim().Trim('`', '"', '\'').Replace('\\', '/');
                            if (string.IsNullOrEmpty(pathPart)) continue;

                            names.TryGetValue(id, out var displayName);
                            if (string.IsNullOrWhiteSpace(displayName))
                            {
                                var leaf = Path.GetFileNameWithoutExtension(pathPart);
                                displayName = $"{leaf} (#{id})";
                            }

                            var (cat, sub, itemSlot, itemType, job, avatarSlot) = ClassifyItem(pathPart, isEquipment);
                            int rarity = 0, grade = 0, minLevel = 0, partSetIdx = 0, iconFrame = 0;
                            string iconPath = "", varCode = "", setName = "";

                            // Parse detailed PVF script metadata for key visual items (all avatars/auras/weapons/armor/consumables)
                            if (parseMeta && pvfEntryMap.TryGetValue(pathPart, out var entryObj))
                            {
                                try
                                {
                                    var kind = (int)GetProp(entryObj, "DataType");
                                    if (kind == 1)
                                    {
                                        var bs = (byte[])read.Invoke(opened, [entryObj])!;
                                        var script = (string)decode.Invoke(null, [bs, pool])!;
                                        if (!string.IsNullOrEmpty(script))
                                        {
                                            ParseItemScriptMeta(script, cat, avatarSlot, auraAniMap,
                                                out rarity, out grade, out minLevel, out partSetIdx,
                                                out iconPath, out iconFrame, out varCode);
                                        }
                                    }
                                }
                                catch { }
                            }

                            if (partSetIdx > 0 && string.IsNullOrEmpty(setName))
                                setName = $"套装 #{partSetIdx}";

                            pId.Value = id;
                            pName.Value = displayName;
                            pCat.Value = cat;
                            pSub.Value = sub;
                            pISlot.Value = itemSlot;
                            pIType.Value = itemType;
                            pJob.Value = job;
                            pPath.Value = pathPart;
                            var route = tsvRouting.TryGetValue(id, out var ti)
                                ? BuildRoute(ti.Code, cat, ti.Durability)
                                : BuildRoute(isEquipment ? 'E' : 'C', cat, isEquipment ? 30 : 0);
                            pSMin.Value = route.SlotMin;
                            pSMax.Value = route.SlotMax;
                            pData.Value = route.Space == "avatar" ? 1 : (route.Stackable ? (route.BagTab == "quest" ? 1 : 10) : 0);
                            pDura.Value = route.DefaultDurability;
                            pTSp.Value = route.Space;
                            pBTab.Value = route.BagTab;
                            pRar.Value = rarity;
                            pGrd.Value = grade;
                            pLvl.Value = minLevel;
                            pPsi.Value = partSetIdx;
                            pSName.Value = setName;
                            pIcon.Value = iconPath;
                            pIFrm.Value = iconFrame;
                            pVCode.Value = varCode;
                            pASlot.Value = avatarSlot;
                            ins.ExecuteNonQuery();
                            inserted++;

                            if (inserted % 20000 == 0)
                            {
                                int pct = isEquipment ? 65 + (int)(22.0 * step / Math.Max(1, totalLines)) : 87 + (int)(10.0 * step / Math.Max(1, totalLines));
                                onProgress?.Invoke(Math.Min(97, pct), $"已收录 {inserted:N0} 条（含稀有度/等级/套装/图标）...");
                            }
                        }
                    }

                    if (fileTexts.TryGetValue("list/equipment.lst", out var eqLst))
                        WriteLst(eqLst, true, eqNames, parseMeta: true);
                    if (fileTexts.TryGetValue("list/stackable.lst", out var stkLst))
                        WriteLst(stkLst, false, stkNames, parseMeta: true);
                }

                // Store parsed job animations
                foreach (var ((jobId, action), aniText) in aniTexts)
                {
                    var (frames, delays) = ParseAniFile(aniText);
                    if (frames.Count == 0) continue;
                    using var aCmd = conn.CreateCommand();
                    aCmd.Transaction = tx;
                    aCmd.CommandText = """
                        INSERT OR REPLACE INTO job_animations(job, action, frames_json, delays_json)
                        VALUES($j, $a, $f, $d)
                        """;
                    aCmd.Parameters.AddWithValue("$j", jobId);
                    aCmd.Parameters.AddWithValue("$a", action);
                    aCmd.Parameters.AddWithValue("$f", JsonSerializer.Serialize(frames));
                    aCmd.Parameters.AddWithValue("$d", JsonSerializer.Serialize(delays));
                    aCmd.ExecuteNonQuery();
                }

                // Fix: pass active transaction instead of starting a nested transaction!
                SeedBuiltInVerifiedItems(conn, existingTx: tx);

                using (var mCmd = conn.CreateCommand())
                {
                    mCmd.Transaction = tx;
                    mCmd.CommandText = """
                        INSERT OR REPLACE INTO meta(key, value) VALUES('indexed_from_pvf', '1');
                        INSERT OR REPLACE INTO meta(key, value) VALUES('slot_type_migrated_v1', '1');
                        INSERT OR REPLACE INTO meta(key, value) VALUES('last_indexed_at', $ts);
                        INSERT OR REPLACE INTO meta(key, value) VALUES('item_count', $cnt);
                        """;
                    mCmd.Parameters.AddWithValue("$ts", DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss"));
                    mCmd.Parameters.AddWithValue("$cnt", inserted.ToString());
                    mCmd.ExecuteNonQuery();
                }

                tx.Commit();
                onProgress?.Invoke(100, $"索引完成！共收录 {inserted:N0} 个 115US 物品");
            }
            finally
            {
                if (keys != null)
                {
                    foreach (var k in keys) CryptographicOperations.ZeroMemory(k);
                }
                alc.Unload();
                GC.Collect();
            }

            return GetStatus();
        });
    }

    private static void ParseNameStr(string strContent, Dictionary<long, string> target, bool overwriteOnlyIfEmpty)
    {
        var lines = strContent.Split('\n');
        foreach (var raw in lines)
        {
            if (!raw.StartsWith("name_", StringComparison.OrdinalIgnoreCase)) continue;
            int gt = raw.IndexOf('>');
            if (gt <= 5) continue;
            if (!long.TryParse(raw.AsSpan(5, gt - 5), out var id)) continue;
            var val = raw[(gt + 1)..].Trim('\r', ' ', '\t');
            if (string.IsNullOrEmpty(val)) continue;
            if (overwriteOnlyIfEmpty || !target.ContainsKey(id))
                target[id] = val;
        }
    }

    private static string ExtractFirstAniPathFromChr(string chrText, string tag)
    {
        var lines = chrText.Split('\n');
        bool inTag = false;
        foreach (var raw in lines)
        {
            var line = raw.Trim();
            if (string.IsNullOrEmpty(line)) continue;
            if (line.Equals($"[{tag}]", StringComparison.OrdinalIgnoreCase)) { inTag = true; continue; }
            if (line.Equals($"[/{tag}]", StringComparison.OrdinalIgnoreCase)) break;
            if (!inTag) continue;
            if (line.StartsWith('[') && !line.StartsWith("[/")) break;
            var parts = line.Split('`', StringSplitOptions.RemoveEmptyEntries);
            foreach (var p in parts)
            {
                var clean = p.Trim().Replace('\\', '/');
                if (clean.EndsWith(".ani", StringComparison.OrdinalIgnoreCase))
                    return clean;
            }
        }
        return "";
    }

    private static (List<int> Frames, List<int> Delays) ParseAniFile(string aniText)
    {
        var frames = new List<int>();
        var delays = new List<int>();
        var lines = aniText.Split('\n');
        int currentDelay = 100;
        int? pendingFrame = null;
        bool inImageEx = false;
        bool inImage = false;
        bool inDelay = false;

        foreach (var raw in lines)
        {
            var line = raw.Trim();
            if (string.IsNullOrEmpty(line)) continue;
            if (line.StartsWith("[FRAME", StringComparison.OrdinalIgnoreCase) && !line.Contains("MAX", StringComparison.OrdinalIgnoreCase))
            {
                if (pendingFrame.HasValue)
                {
                    frames.Add(pendingFrame.Value);
                    delays.Add(Math.Clamp(currentDelay, 40, 800));
                }
                pendingFrame = null;
                currentDelay = 100;
                inImageEx = inImage = inDelay = false;
                continue;
            }
            if (line.Equals("[IMAGE EX]", StringComparison.OrdinalIgnoreCase))
            {
                inImageEx = true; inImage = inDelay = false; continue;
            }
            if (line.Equals("[IMAGE]", StringComparison.OrdinalIgnoreCase))
            {
                inImage = true; inImageEx = inDelay = false; continue;
            }
            if (line.Equals("[DELAY]", StringComparison.OrdinalIgnoreCase))
            {
                inDelay = true; inImageEx = inImage = false; continue;
            }
            if (line.StartsWith('['))
            {
                inImageEx = inImage = inDelay = false; continue;
            }
            if (inImageEx)
            {
                var parts = line.Split(['\t', ' '], StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length >= 2 && int.TryParse(parts[0], out var pi) && int.TryParse(parts[1], out var fi) && pi == 0)
                    pendingFrame = fi;
                else if (parts.Length == 1 && int.TryParse(parts[0], out var fi2))
                    pendingFrame = fi2;
                inImageEx = false;
            }
            else if (inImage)
            {
                if (line.StartsWith('`')) continue;
                var parts = line.Split(['\t', ' '], StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length >= 1 && int.TryParse(parts[0], out var fi))
                {
                    pendingFrame = fi;
                    inImage = false;
                }
            }
            else if (inDelay)
            {
                var parts = line.Split(['\t', ' '], StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length >= 1 && int.TryParse(parts[0], out var d))
                    currentDelay = d;
                inDelay = false;
            }
        }
        if (pendingFrame.HasValue)
        {
            frames.Add(pendingFrame.Value);
            delays.Add(Math.Clamp(currentDelay, 40, 800));
        }
        return (frames, delays);
    }

    private static string ExtractAuraImgBase(string aniText)
    {
        if (string.IsNullOrEmpty(aniText)) return "";
        foreach (var raw in aniText.Split('\n'))
        {
            var line = raw.Trim();
            if (!line.Contains(".img", StringComparison.OrdinalIgnoreCase)) continue;
            var clean = line.Trim('`', '"', '\t', ' ').Replace('\\', '/');
            if (!clean.EndsWith(".img", StringComparison.OrdinalIgnoreCase)) continue;
            var leaf = Path.GetFileNameWithoutExtension(clean).ToLowerInvariant();
            var m = Regex.Match(leaf, @"^(.+?)_(front|back)(?:_(dodge|normal|effect|eff|\d+))?$");
            return m.Success ? m.Groups[1].Value : leaf;
        }
        return "";
    }

    private static void ParseItemScriptMeta(
        string script, string category, string avatarSlot, Dictionary<string, string> auraAniMap,
        out int rarity, out int grade, out int minLevel, out int partSetIndex,
        out string iconPath, out int iconFrame, out string variationCode)
    {
        rarity = -1; grade = 0; minLevel = 0; partSetIndex = 0; iconFrame = 0;
        iconPath = ""; variationCode = "";
        int varA = -1, varB = 0;
        string expandPath = "", layerPrefix = "";

        var lines = script.Split('\n');
        for (int i = 0; i < lines.Length; i++)
        {
            var line = lines[i].Trim();
            if (line.Length < 4 || line[0] != '[') continue;

            if (line.Equals("[rarity]", StringComparison.OrdinalIgnoreCase) && i + 1 < lines.Length)
            {
                if (int.TryParse(FirstToken(lines[i + 1]), out var rv)) rarity = Math.Clamp(rv, 0, 8);
            }
            else if (line.Equals("[grade]", StringComparison.OrdinalIgnoreCase) && i + 1 < lines.Length)
            {
                if (int.TryParse(FirstToken(lines[i + 1]), out var gv)) grade = gv;
            }
            else if (line.Equals("[minimum level]", StringComparison.OrdinalIgnoreCase) && i + 1 < lines.Length)
            {
                if (int.TryParse(FirstToken(lines[i + 1]), out var lv)) minLevel = Math.Max(0, lv);
            }
            else if (line.Equals("[part set index]", StringComparison.OrdinalIgnoreCase) && i + 1 < lines.Length)
            {
                if (int.TryParse(FirstToken(lines[i + 1]), out var pv)) partSetIndex = Math.Max(0, pv);
            }
            else if (line.Equals("[icon]", StringComparison.OrdinalIgnoreCase) && i + 2 < lines.Length)
            {
                var p = lines[i + 1].Trim().Trim('`', '"').Replace('\\', '/');
                if (p.EndsWith(".img", StringComparison.OrdinalIgnoreCase))
                {
                    iconPath = p.StartsWith("sprite/", StringComparison.OrdinalIgnoreCase) ? p : "sprite/" + p;
                    if (int.TryParse(FirstToken(lines[i + 2]), out var fv)) iconFrame = Math.Max(0, fv);
                }
            }
            else if (line.Equals("[variation]", StringComparison.OrdinalIgnoreCase) && i + 1 < lines.Length && varA < 0)
            {
                var toks = lines[i + 1].Trim().Split(['\t', ' '], StringSplitOptions.RemoveEmptyEntries);
                if (toks.Length >= 1 && int.TryParse(toks[0], out var va)) varA = va;
                if (toks.Length >= 2 && int.TryParse(toks[1], out var vb)) varB = vb;
            }
            else if (line.Equals("[expand path]", StringComparison.OrdinalIgnoreCase) && i + 1 < lines.Length && string.IsNullOrEmpty(expandPath))
            {
                expandPath = lines[i + 1].Trim().Trim('`', '"').Replace('\\', '/').TrimEnd('/');
            }
            else if (line.Equals("[layer variation]", StringComparison.OrdinalIgnoreCase) && i + 1 < lines.Length && string.IsNullOrEmpty(layerPrefix))
            {
                var toks = lines[i + 1].Trim().Split(['\t', ' '], StringSplitOptions.RemoveEmptyEntries);
                if (toks.Length >= 2) layerPrefix = toks[1].Trim('`', '"').ToLowerInvariant();
            }
            else if (avatarSlot == "aura" && line.Equals("[aurora graphic effects]", StringComparison.OrdinalIgnoreCase) && string.IsNullOrEmpty(variationCode))
            {
                for (int j = i + 1; j < Math.Min(lines.Length, i + 8); j++)
                {
                    var al = lines[j].Trim();
                    if (al.StartsWith("[/")) break;
                    var tick = al.IndexOf('`');
                    if (tick >= 0)
                    {
                        var ap = al[tick..].Trim('`', ' ', '\t').Replace('\\', '/');
                        if (auraAniMap.TryGetValue(ap, out var baseName))
                        {
                            variationCode = baseName;
                            break;
                        }
                    }
                }
            }
        }

        if (rarity < 0)
        {
            rarity = category == "avatar"
                ? (grade >= 4 ? 3 : grade >= 3 ? 2 : grade >= 2 ? 1 : 0)
                : 0;
        }

        if (string.IsNullOrEmpty(variationCode) && varA >= 0)
        {
            if (avatarSlot == "weapon")
            {
                var wType = !string.IsNullOrEmpty(expandPath) ? Path.GetFileName(expandPath).ToLowerInvariant() : "";
                var pfx = layerPrefix.Length > 1 ? layerPrefix[..^1] : layerPrefix;
                variationCode = $"{wType}:{pfx}{varA:D2}{varB:D2}";
            }
            else
            {
                variationCode = varA >= 100 ? $"{varA}{varB:D2}" : $"{varA:D2}{varB:D2}";
            }
        }
    }

    private static string FirstToken(string line)
    {
        var s = line.Trim();
        int sp = s.IndexOfAny(['\t', ' ']);
        return sp > 0 ? s[..sp] : s;
    }

    private static (string Category, string SubCategory, string ItemSlot, string ItemType, string Job, string AvatarSlot) ClassifyItem(string path, bool isEquipment)
    {
        var low = path.ToLowerInvariant();
        if (!isEquipment)
        {
            var ctype = ClassifyConsumableType(low);
            return ("consumable", ctype, "", ctype, "common", "");
        }

        string job = "common";
        bool isAt = low.Contains("/at_avatar/") || low.Contains("/at_weapon/") || low.Contains("/atequipment/");
        if (low.Contains("/swordman/")) job = isAt ? "atswordman" : "swordman";
        else if (low.Contains("/fighter/")) job = isAt ? "atfighter" : "fighter";
        else if (low.Contains("/gunner/")) job = isAt ? "atgunner" : "gunner";
        else if (low.Contains("/mage/")) job = isAt ? "atmage" : "mage";
        else if (low.Contains("/priest/")) job = isAt ? "atpriest" : "priest";
        else if (low.Contains("/thief/")) job = "thief";
        else if (low.Contains("/knight/")) job = "knight";
        else if (low.Contains("/demoniclancer/")) job = "demoniclancer";
        else if (low.Contains("/gunblader/")) job = "gunblader";
        else if (low.Contains("/archer/")) job = "archer";
        else if (low.Contains("/imperialknight/")) job = "imperialknight";

        if (low.Contains("/creature/")) return ("creature", "宠物", "宠物", "宠物", "common", "");
        if (low.Contains("/title/")) return ("title", "称号", "称号", "称号", "common", "");

        if (low.Contains("/avatar/") || low.Contains("/at_avatar/"))
        {
            var (sub, aslot) = low switch
            {
                _ when low.Contains("/cap/") => ("帽子", "cap"),
                _ when low.Contains("/hair/") => ("头发", "hair"),
                _ when low.Contains("/face/") => ("脸部", "face"),
                _ when low.Contains("/neck/") => ("胸部", "neck"),
                _ when low.Contains("/coat/") => ("上衣", "coat"),
                _ when low.Contains("/pants/") => ("下装", "pants"),
                _ when low.Contains("/belt/") => ("腰部", "belt"),
                _ when low.Contains("/shoes/") => ("鞋子", "shoes"),
                _ when low.Contains("/skin/") => ("皮肤", "skin"),
                _ when low.Contains("/aura/") => ("光环", "aura"),
                _ when low.Contains("/weapon/") => ("武器装扮", "weapon"),
                _ => ("时装", "")
            };
            var atype = aslot == "weapon" ? "武器装扮" : aslot == "aura" ? "光环" : "时装";
            return ("avatar", sub, sub, atype, job, aslot);
        }

        if (low.Contains("/weapon/"))
        {
            var wtype = ClassifyWeaponSubCategory(low);
            return ("weapon", wtype, "武器", wtype, job, "");
        }
        if (low.Contains("/jacket/") || low.Contains("/coat/")) return ("armor", "上衣", "上衣", ClassifyArmorType(low), job, "");
        if (low.Contains("/pants/")) return ("armor", "下装", "下装", ClassifyArmorType(low), job, "");
        if (low.Contains("/shoulder/")) return ("armor", "头肩", "头肩", ClassifyArmorType(low), job, "");
        if (low.Contains("/waist/") || low.Contains("/belt/")) return ("armor", "腰带", "腰带", ClassifyArmorType(low), job, "");
        if (low.Contains("/shoes/")) return ("armor", "鞋", "鞋", ClassifyArmorType(low), job, "");
        if (low.Contains("/amulet/") || low.Contains("/necklace/")) return ("accessory", "项链", "项链", "首饰", "common", "");
        if (low.Contains("/wrist/") || low.Contains("/bracelet/")) return ("accessory", "手镯", "手镯", "首饰", "common", "");
        if (low.Contains("/ring/")) return ("accessory", "戒指", "戒指", "首饰", "common", "");
        if (low.Contains("/support/")) return ("special", "辅助装备", "辅助装备", "特殊装备", "common", "");
        if (low.Contains("/magicstone/") || low.Contains("/magic_stone/")) return ("special", "魔法石", "魔法石", "特殊装备", "common", "");
        if (low.Contains("/earring/")) return ("special", "耳环", "耳环", "特殊装备", "common", "");
        if (low.Contains("/talisman/")) return ("other", "护石", "护石", "护石", job, "");
        if (low.Contains("/flag/")) return ("other", "勋章", "勋章", "勋章", job, "");
        if (low.Contains("/charm/")) return ("other", "护符", "护符", "护符", job, "");
        if (low.Contains("/oath/")) return ("other", "誓约", "誓约", "誓约", job, "");
        if (low.Contains("/primer/")) return ("other", "胚子/强化", "", "胚子/强化", job, "");
        return ("other", "其他装备", "", "其他装备", job, "");
    }

    private sealed class PvfIsolatedLoadContext : AssemblyLoadContext
    {
        private readonly string _libDir;
        public PvfIsolatedLoadContext(string libDir) : base("PvfCatalog115", isCollectible: true)
            => _libDir = libDir;

        protected override Assembly? Load(AssemblyName assemblyName)
        {
            var path = Path.Combine(_libDir, assemblyName.Name + ".dll");
            return File.Exists(path) ? LoadFromAssemblyPath(path) : null;
        }
    }
}
