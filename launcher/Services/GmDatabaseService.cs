using System.Security.Cryptography;
using System.Text;
using Microsoft.Data.Sqlite;
using DFO115USLauncher.Models;

namespace DFO115USLauncher.Services;

public sealed class GmDatabaseService
{
    public const int ExpectedAppId = 0x44463135; // 'DF15' = 1145450805
    public const int DefaultPbkdf2Rounds = 600000;
    public const long MaxExp115 = 17387361028L;
    private static readonly long[] FullThresholds115 =
    [
        1000L, 2035L, 3315L, 5066L,
        7982L, 12820L, 20524L, 32229L,
        48311L, 70849L, 101449L, 141896L,
        194154L, 276807L, 469546L, 675290L,
        881496L, 1116059L, 1359609L, 1614832L,
        1888805L, 2183231L, 2500586L, 2911042L,
        3323131L, 3769133L, 4289216L, 4873070L,
        5629049L, 6493138L, 7405525L, 8351244L,
        9396237L, 10497742L, 11673307L, 12973162L,
        14434030L, 16010357L, 17670921L, 19472549L,
        21419681L, 23437096L, 25477242L, 27642806L,
        29902632L, 32380011L, 37307246L, 42483778L,
        47927020L, 55378177L, 63187798L, 71080160L,
        79227832L, 87716998L, 96437482L, 105267928L,
        114451060L, 123978133L, 134143501L, 144733118L,
        155590190L, 167054833L, 183481206L, 200235714L,
        218276954L, 236717466L, 256734939L, 277519783L,
        299037384L, 321451190L, 344148159L, 367497466L,
        391737629L, 417271797L, 456776356L, 498209871L,
        540451396L, 590028120L, 642628550L, 699497663L,
        766915096L, 834545909L, 905829162L, 979098496L,
        1052681128L, 1131567279L, 1221274854L, 1312857883L,
        1405126671L, 1497791827L, 1598192016L, 1704971560L,
        1825461476L, 2023885158L, 2328013582L, 2673696644L,
        3031374450L, 3415959739L, 3849658345L, 4307695522L,
        4819922141L, 5333885702L, 5863322634L, 6524095539L,
        7220819756L, 7918547853L, 8687264711L, 9654911433L,
        10785378357L, 12028891973L, 13309710998L, 14628954594L,
        15987775497L, 17387361028L
    ];
    private static readonly int[] SpPerLevel115 =
    [
        0, 30, 30, 30, 30, 30, 30, 30, 30, 30, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60,
        90, 90, 90, 90, 90, 90, 90, 90, 90, 90, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120,
        120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 150, 150, 150, 150, 150, 150, 150, 150, 150, 150,
        180, 180, 180, 180, 180, 180, 180, 180, 180, 180, 210, 210, 210, 210, 210, 210, 210, 210, 210, 210,
        240, 240, 240, 240, 240, 240, 240, 240, 240, 240, 270, 270, 270, 270, 270, 270, 270, 270, 270, 270,
        300, 300, 300, 300, 300, 300, 300, 300, 300, 300, 330, 330, 330, 330, 330
    ];

    public static long MinExpForLevel(int level)
    {
        if (level <= 1) return 0L;
        if (level >= 115) return MaxExp115;
        return FullThresholds115[level - 2];
    }

    public static int LevelForExp(long totalExp)
    {
        int lv = 1;
        while (lv < 115 && (lv - 1) < FullThresholds115.Length && totalExp >= FullThresholds115[lv - 1])
            lv++;
        return lv;
    }

    public static long ClampExpForLevel(int level, long exp)
    {
        int lv = Math.Clamp(level, 1, 115);
        if (lv >= 115) return MaxExp115;
        long lo = MinExpForLevel(lv);
        long hi = FullThresholds115[lv - 1] - 1L;
        return Math.Clamp(exp, lo, hi);
    }

    private static int CumulativeSpForLevel(int level)
    {
        int cap = Math.Clamp(level, 1, 115);
        int sum = 0;
        for (int lv = 1; lv <= cap; lv++) sum += SpPerLevel115[lv - 1];
        return Math.Clamp(sum, 0, 65535);
    }

    private static void SyncGuildMemberLevel(SqliteConnection conn, SqliteTransaction tx, long roleId, int level, int job)
    {
        using var check = conn.CreateCommand();
        check.Transaction = tx;
        check.CommandText = "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_guild_members'";
        if (Convert.ToInt64(check.ExecuteScalar() ?? 0) == 0) return;
        using var upd = conn.CreateCommand();
        upd.Transaction = tx;
        upd.CommandText = "UPDATE native_guild_members SET level=$lv, job=$job WHERE character_id=$r";
        upd.Parameters.AddWithValue("$lv", Math.Clamp(level, 1, 115));
        upd.Parameters.AddWithValue("$job", job);
        upd.Parameters.AddWithValue("$r", roleId);
        upd.ExecuteNonQuery();
    }

    private readonly ConfigService _config;

    public GmDatabaseService(ConfigService config)
    {
        _config = config;
    }

    public static byte[] DerivePbkdf2Sha256(string password, byte[] salt, int rounds = DefaultPbkdf2Rounds)
    {
        var passwordBytes = Encoding.UTF8.GetBytes(password);
        return Rfc2898DeriveBytes.Pbkdf2(passwordBytes, salt, rounds, HashAlgorithmName.SHA256, 32);
    }

    public static string ComputeFileSha256(string path)
    {
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        var hash = SHA256.HashData(fs);
        return Convert.ToHexString(hash).ToLowerInvariant();
    }

    private static SqliteConnection OpenConnection(string dbPath, bool readOnly)
    {
        var cs = new SqliteConnectionStringBuilder
        {
            DataSource = dbPath,
            Mode = readOnly ? SqliteOpenMode.ReadOnly : SqliteOpenMode.ReadWrite,
            ForeignKeys = true,
            DefaultTimeout = 5,
            Pooling = false
        }.ToString();
        var conn = new SqliteConnection(cs);
        conn.Open();
        using var cmd = conn.CreateCommand();
        cmd.CommandText = "PRAGMA busy_timeout=5000; PRAGMA foreign_keys=ON;";
        cmd.ExecuteNonQuery();
        return conn;
    }

    private static long QueryLong(SqliteConnection conn, string sql)
    {
        using var cmd = conn.CreateCommand();
        cmd.CommandText = sql;
        var val = cmd.ExecuteScalar();
        return val is null or DBNull ? 0 : Convert.ToInt64(val);
    }

    private static string QueryString(SqliteConnection conn, string sql)
    {
        using var cmd = conn.CreateCommand();
        cmd.CommandText = sql;
        return Convert.ToString(cmd.ExecuteScalar()) ?? "";
    }

    private static HashSet<string> GetTables(SqliteConnection conn)
    {
        var set = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        using var cmd = conn.CreateCommand();
        cmd.CommandText = "SELECT name FROM sqlite_master WHERE type='table' ORDER BY name";
        using var reader = cmd.ExecuteReader();
        while (reader.Read()) set.Add(reader.GetString(0));
        return set;
    }

    public DbBackupEntry BackupDatabase(string dbPath, string? reasonTag = null)
    {
        if (!File.Exists(dbPath))
            throw new FileNotFoundException("数据库文件不存在", dbPath);

        var stem = Path.GetFileNameWithoutExtension(dbPath);
        var stamp = DateTime.Now.ToString("yyyyMMdd_HHmmss_fff");
        var suffix = string.IsNullOrWhiteSpace(reasonTag) ? "" : $"_{reasonTag}";
        var fileName = $"{stem}_{stamp}{suffix}.sqlite";
        var destPath = Path.Combine(_config.DbBackupDir, fileName);

        using (var src = OpenConnection(dbPath, readOnly: true))
        using (var dst = new SqliteConnection(new SqliteConnectionStringBuilder
        {
            DataSource = destPath,
            Mode = SqliteOpenMode.ReadWriteCreate,
            Pooling = false
        }.ToString()))
        {
            dst.Open();
            src.BackupDatabase(dst);
        }

        var fi = new FileInfo(destPath);
        return new DbBackupEntry
        {
            FileName = fileName,
            Path = destPath,
            SizeBytes = fi.Length,
            CreatedAt = fi.LastWriteTime.ToString("yyyy-MM-dd HH:mm:ss"),
            Sha256 = ComputeFileSha256(destPath)
        };
    }

    private void EnsureWritableDb(string dbPath)
    {
        if (_config.IsProtectedSeedSnapshot(dbPath))
        {
            throw new InvalidOperationException("runtime/native/native-lab.sqlite 为只读稳定快照，原生服务端实际运行在 local-host.sqlite，请先切换到宿主机直连工作库后再执行 GM 修改。");
        }
    }

    public void RestoreBackup(string backupPath, string targetDbPath)
    {
        if (!File.Exists(backupPath))
            throw new FileNotFoundException("备份文件不存在", backupPath);

        EnsureWritableDb(targetDbPath);

        if (File.Exists(targetDbPath))
        {
            BackupDatabase(targetDbPath, "pre_restore");
        }

        using (var src = OpenConnection(backupPath, readOnly: true))
        using (var dst = new SqliteConnection(new SqliteConnectionStringBuilder
        {
            DataSource = targetDbPath,
            Mode = SqliteOpenMode.ReadWriteCreate,
            Pooling = false
        }.ToString()))
        {
            dst.Open();
            src.BackupDatabase(dst);
        }
    }

    private void AutoBackupIfEnabled(string dbPath, string reason)
    {
        EnsureWritableDb(dbPath);
        if (_config.Current.AutoBackupBeforeGmWrite && File.Exists(dbPath))
        {
            BackupDatabase(dbPath, reason);
        }
    }

    public List<DbBackupEntry> ListBackups()
    {
        var result = new List<DbBackupEntry>();
        if (!Directory.Exists(_config.DbBackupDir)) return result;
        foreach (var file in Directory.GetFiles(_config.DbBackupDir, "*.sqlite")
            .OrderByDescending(File.GetLastWriteTimeUtc)
            .Take(30))
        {
            var fi = new FileInfo(file);
            result.Add(new DbBackupEntry
            {
                FileName = fi.Name,
                Path = fi.FullName,
                SizeBytes = fi.Length,
                CreatedAt = fi.LastWriteTime.ToString("yyyy-MM-dd HH:mm:ss"),
                Sha256 = ComputeFileSha256(fi.FullName)
            });
        }
        return result;
    }

    private static readonly (int QuestId, string Title, int MinLevel, long ExpReward, long GoldReward)[] BuiltInQuests =
    [
        (3145, "拜访赛丽亚的房间", 1, 500, 5000),
        (3146, "返回艾尔文防线", 1, 1200, 10000),
        (3147, "拜访公会大厅", 2, 2500, 15000),
        (3148, "前往赫顿玛尔", 5, 5000, 25000),
        (3149, "副职业入门", 10, 12000, 50000)
    ];

    private static bool TableHasColumn(SqliteConnection conn, string table, string column, SqliteTransaction? tx = null)
    {
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = $"PRAGMA table_info({table})";
        using var r = cmd.ExecuteReader();
        while (r.Read())
        {
            if (string.Equals(r.GetString(1), column, StringComparison.OrdinalIgnoreCase))
                return true;
        }
        return false;
    }

    private static void EnsureExtendedProfileTables(SqliteConnection conn, SqliteTransaction? tx = null)
    {
        using (var cmd = conn.CreateCommand())
        {
            cmd.Transaction = tx;
            cmd.CommandText = """
                CREATE TABLE IF NOT EXISTS native_character_profile(
                    role INTEGER PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,
                    job INTEGER NOT NULL DEFAULT 0,
                    grow_type INTEGER NOT NULL DEFAULT 0,
                    level INTEGER NOT NULL DEFAULT 1,
                    exp INTEGER NOT NULL DEFAULT 0,
                    gold INTEGER NOT NULL DEFAULT 100000,
                    cera INTEGER NOT NULL DEFAULT 0,
                    fame INTEGER NOT NULL DEFAULT 0,
                    fatigue_used INTEGER NOT NULL DEFAULT 0,
                    fatigue_max INTEGER NOT NULL DEFAULT 156,
                    active_skill_tree INTEGER NOT NULL DEFAULT 0
                );
                CREATE TABLE IF NOT EXISTS native_skill_profiles(
                    role INTEGER PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,
                    job INTEGER NOT NULL CHECK(job BETWEEN 0 AND 17),
                    adv INTEGER NOT NULL CHECK(adv BETWEEN 0 AND 5),
                    awakening INTEGER NOT NULL CHECK(awakening BETWEEN 0 AND 3)
                );
                CREATE TABLE IF NOT EXISTS native_skill_trees(
                    role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,
                    bank INTEGER NOT NULL CHECK(bank IN(0,1)),
                    sp INTEGER NOT NULL CHECK(sp BETWEEN 0 AND 65535),
                    tp INTEGER NOT NULL CHECK(tp BETWEEN 0 AND 65535),
                    revision INTEGER NOT NULL CHECK(revision>0),
                    PRIMARY KEY(role,bank)
                );
                CREATE TABLE IF NOT EXISTS native_character_stats(
                    role INTEGER PRIMARY KEY REFERENCES characters(id) ON DELETE CASCADE,
                    enabled INTEGER NOT NULL DEFAULT 0,
                    hp_max INTEGER NOT NULL DEFAULT 5200,
                    mp_max INTEGER NOT NULL DEFAULT 4800,
                    str INTEGER NOT NULL DEFAULT 1015,
                    intl INTEGER NOT NULL DEFAULT 1015,
                    vit INTEGER NOT NULL DEFAULT 985,
                    spr INTEGER NOT NULL DEFAULT 985,
                    elem_fire INTEGER NOT NULL DEFAULT 0,
                    elem_water INTEGER NOT NULL DEFAULT 0,
                    elem_light INTEGER NOT NULL DEFAULT 200,
                    elem_dark INTEGER NOT NULL DEFAULT -200,
                    move_speed INTEGER NOT NULL DEFAULT 8500,
                    attack_speed INTEGER NOT NULL DEFAULT 8500,
                    cast_speed INTEGER NOT NULL DEFAULT 7000,
                    hit_recovery INTEGER NOT NULL DEFAULT 6000,
                    jump_power INTEGER NOT NULL DEFAULT 4300,
                    inventory_limit INTEGER NOT NULL DEFAULT 480000
                );
                CREATE TABLE IF NOT EXISTS native_quests(
                    role INTEGER NOT NULL REFERENCES characters(id) ON DELETE CASCADE,
                    quest_id INTEGER NOT NULL CHECK(quest_id BETWEEN 1 AND 65534),
                    status TEXT NOT NULL CHECK(status IN('active','completed')),
                    progress INTEGER NOT NULL DEFAULT 0,
                    updated_utc_ms INTEGER NOT NULL DEFAULT 0,
                    PRIMARY KEY(role,quest_id)
                );
                """;
            cmd.ExecuteNonQuery();
        }

        if (!TableHasColumn(conn, "native_character_profile", "cera", tx))
        {
            using var alter = conn.CreateCommand();
            alter.Transaction = tx;
            alter.CommandText = "ALTER TABLE native_character_profile ADD COLUMN cera INTEGER NOT NULL DEFAULT 0;";
            alter.ExecuteNonQuery();
        }
        if (!TableHasColumn(conn, "native_character_profile", "max_fame", tx))
        {
            using var alter = conn.CreateCommand();
            alter.Transaction = tx;
            alter.CommandText = "ALTER TABLE native_character_profile ADD COLUMN max_fame INTEGER NOT NULL DEFAULT 0;";
            alter.ExecuteNonQuery();
        }
    }

    public GmDatabaseSnapshot InspectDatabase(string dbPath)
    {
        var snap = new GmDatabaseSnapshot
        {
            DbPath = dbPath,
            Exists = File.Exists(dbPath),
            Backups = ListBackups()
        };
        if (!snap.Exists) return snap;

        snap.Sha256 = ComputeFileSha256(dbPath);
        using var conn = OpenConnection(dbPath, readOnly: true);

        snap.AppId = (int)QueryLong(conn, "PRAGMA application_id");
        snap.AppIdHex = $"0x{snap.AppId:X8}";
        snap.SchemaVersion = (int)QueryLong(conn, "PRAGMA user_version");
        snap.IntegrityCheck = QueryString(conn, "PRAGMA integrity_check");
        snap.IsSupported115Us = snap.AppId == ExpectedAppId && snap.SchemaVersion is >= 1 and <= 9;

        var tables = GetTables(conn);
        snap.Tables = tables.OrderBy(t => t).ToList();

        if (!tables.Contains("accounts")) return snap;

        var accountNames = new Dictionary<long, string>();
        using (var cmd = conn.CreateCommand())
        {
            cmd.CommandText = "SELECT id, name, rounds FROM accounts ORDER BY id";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                var acc = new GmAccount
                {
                    Id = r.GetInt64(0),
                    Name = r.GetString(1),
                    Rounds = r.GetInt64(2)
                };
                accountNames[acc.Id] = acc.Name;
                snap.Accounts.Add(acc);
            }
        }

        if (tables.Contains("native_account_options"))
        {
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT account, option198 FROM native_account_options";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                var accId = r.GetInt64(0);
                var val = r.GetInt32(1);
                var acc = snap.Accounts.FirstOrDefault(a => a.Id == accId);
                if (acc != null) acc.Option198 = val;
            }
        }

        if (tables.Contains("native_account_u16_options"))
        {
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT account, \"index\", value, revision FROM native_account_u16_options ORDER BY account, \"index\"";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                snap.Options.Add(new GmOptionItem
                {
                    AccountId = r.GetInt64(0),
                    Index = r.GetInt32(1),
                    Value = r.GetInt32(2),
                    Revision = r.GetInt64(3)
                });
            }
            foreach (var acc in snap.Accounts)
            {
                acc.OptionCount = snap.Options.Count(o => o.AccountId == acc.Id);
            }
        }

        if (tables.Contains("characters"))
        {
            var posMap = new Dictionary<long, (int town, int area, int x, int y, long rev)>();
            if (tables.Contains("native_positions"))
            {
                using var cmd = conn.CreateCommand();
                cmd.CommandText = "SELECT role, town, area, x, y, revision FROM native_positions";
                using var r = cmd.ExecuteReader();
                while (r.Read())
                {
                    posMap[r.GetInt64(0)] = (r.GetInt32(1), r.GetInt32(2), r.GetInt32(3), r.GetInt32(4), r.GetInt64(5));
                }
            }

            var vitalsMap = new Dictionary<long, GmVitals>();
            if (tables.Contains("native_vitals"))
            {
                using var cmd = conn.CreateCommand();
                cmd.CommandText = "SELECT role, hp, hp_max, mp, mp_max, revision, ruleset FROM native_vitals";
                using var r = cmd.ExecuteReader();
                while (r.Read())
                {
                    vitalsMap[r.GetInt64(0)] = new GmVitals
                    {
                        Hp = r.GetInt64(1),
                        HpMax = r.GetInt64(2),
                        Mp = r.GetInt64(3),
                        MpMax = r.GetInt64(4),
                        Revision = r.GetInt64(5),
                        Ruleset = r.GetString(6)
                    };
                }
            }

            var birthMap = new Dictionary<long, GmBirth>();
            if (tables.Contains("native_birth"))
            {
                using var cmd = conn.CreateCommand();
                cmd.CommandText = "SELECT role, route, stage, attempts, revision, attempt_id, clear_event_id FROM native_birth";
                using var r = cmd.ExecuteReader();
                while (r.Read())
                {
                    birthMap[r.GetInt64(0)] = new GmBirth
                    {
                        Route = r.GetInt32(1),
                        Stage = r.GetInt32(2),
                        Attempts = r.GetInt64(3),
                        Revision = r.GetInt64(4),
                        AttemptId = r.GetString(5),
                        ClearEventId = r.GetString(6)
                    };
                }
            }

            var profMap = new Dictionary<long, GmCharacterProfile>();
            if (tables.Contains("native_character_profile"))
            {
                bool hasCera = TableHasColumn(conn, "native_character_profile", "cera");
                using var cmd = conn.CreateCommand();
                cmd.CommandText = hasCera
                    ? "SELECT role, job, grow_type, level, exp, gold, fame, fatigue_used, fatigue_max, active_skill_tree, cera FROM native_character_profile"
                    : "SELECT role, job, grow_type, level, exp, gold, fame, fatigue_used, fatigue_max, active_skill_tree, 0 FROM native_character_profile";
                using var r = cmd.ExecuteReader();
                while (r.Read())
                {
                    var gt = r.GetInt32(2);
                    var adv = gt & 0x0F;
                    var awak = (gt >> 4) & 0x03;
                    profMap[r.GetInt64(0)] = new GmCharacterProfile
                    {
                        Job = r.GetInt32(1),
                        GrowType = gt,
                        Adv = adv > 5 ? 0 : adv,
                        Awakening = awak > 3 ? 0 : awak,
                        Level = Math.Clamp(r.GetInt32(3), 1, 115),
                        Exp = Math.Max(0, r.GetInt64(4)),
                        Gold = Math.Max(0, r.GetInt64(5)),
                        Fame = Math.Max(0, r.GetInt64(6)),
                        FatigueUsed = Math.Clamp(r.GetInt32(7), 0, 65535),
                        FatigueMax = Math.Clamp(r.GetInt32(8), 0, 65535),
                        ActiveSkillTree = r.GetInt32(9) != 0 ? 1 : 0,
                        Cera = Math.Max(0, r.GetInt64(10))
                    };
                }
            }

            if (tables.Contains("native_skill_profiles"))
            {
                using var cmd = conn.CreateCommand();
                cmd.CommandText = "SELECT role, job, adv, awakening FROM native_skill_profiles";
                using var r = cmd.ExecuteReader();
                while (r.Read())
                {
                    var rid = r.GetInt64(0);
                    if (!profMap.TryGetValue(rid, out var p))
                        profMap[rid] = p = new GmCharacterProfile();
                    p.Job = r.GetInt32(1);
                    p.Adv = r.GetInt32(2);
                    p.Awakening = r.GetInt32(3);
                }
            }

            var skillTreeMap = new Dictionary<(long Role, int Bank), (int Sp, int Tp)>();
            if (tables.Contains("native_skill_trees"))
            {
                using var cmd = conn.CreateCommand();
                cmd.CommandText = "SELECT role, bank, sp, tp FROM native_skill_trees";
                using var r = cmd.ExecuteReader();
                while (r.Read())
                    skillTreeMap[(r.GetInt64(0), r.GetInt32(1))] = (r.GetInt32(2), r.GetInt32(3));
            }

            var statsMap = new Dictionary<long, GmCharacterStats>();
            if (tables.Contains("native_character_stats"))
            {
                using var cmd = conn.CreateCommand();
                cmd.CommandText = """
                    SELECT role, enabled, hp_max, mp_max, str, intl, vit, spr,
                           elem_fire, elem_water, elem_light, elem_dark,
                           move_speed, attack_speed, cast_speed, hit_recovery, jump_power, inventory_limit
                    FROM native_character_stats
                    """;
                using var r = cmd.ExecuteReader();
                while (r.Read())
                {
                    statsMap[r.GetInt64(0)] = new GmCharacterStats
                    {
                        Enabled = r.GetInt32(1) != 0,
                        HpMax = Math.Max(1, r.GetInt64(2)),
                        MpMax = Math.Max(1, r.GetInt64(3)),
                        Str = r.GetInt32(4),
                        Intl = r.GetInt32(5),
                        Vit = r.GetInt32(6),
                        Spr = r.GetInt32(7),
                        ElemFire = r.GetInt32(8),
                        ElemWater = r.GetInt32(9),
                        ElemLight = r.GetInt32(10),
                        ElemDark = r.GetInt32(11),
                        MoveSpeed = r.GetInt32(12),
                        AttackSpeed = r.GetInt32(13),
                        CastSpeed = r.GetInt32(14),
                        HitRecovery = r.GetInt32(15),
                        JumpPower = r.GetInt32(16),
                        InventoryLimit = r.GetInt32(17)
                    };
                }
            }

            using (var cmd = conn.CreateCommand())
            {
                cmd.CommandText = "SELECT id, account, name, level, x, y FROM characters ORDER BY id";
                using var r = cmd.ExecuteReader();
                while (r.Read())
                {
                    var roleId = r.GetInt64(0);
                    var accId = r.GetInt64(1);
                    var ch = new GmCharacter
                    {
                        Id = roleId,
                        AccountId = accId,
                        AccountName = accountNames.TryGetValue(accId, out var an) ? an : $"#{accId}",
                        Name = r.GetString(2),
                        Level = r.GetInt32(3),
                        X = r.GetInt32(4),
                        Y = r.GetInt32(5)
                    };
                    if (posMap.TryGetValue(roleId, out var p))
                    {
                        ch.Town = p.town;
                        ch.Area = p.area;
                        ch.NativeX = p.x;
                        ch.NativeY = p.y;
                        ch.PosRevision = p.rev;
                    }
                    if (vitalsMap.TryGetValue(roleId, out var v)) ch.Vitals = v;
                    if (birthMap.TryGetValue(roleId, out var b)) ch.Birth = b;
                    if (profMap.TryGetValue(roleId, out var pr))
                    {
                        if (skillTreeMap.TryGetValue((roleId, pr.ActiveSkillTree), out var st) ||
                            skillTreeMap.TryGetValue((roleId, 0), out st))
                        {
                            pr.Sp = st.Sp;
                            pr.Tp = st.Tp;
                        }
                        ch.Profile = pr;
                        ch.Level = pr.Level;
                    }
                    else
                    {
                        ch.Profile = new GmCharacterProfile { Level = Math.Clamp(ch.Level, 1, 115) };
                    }
                    ch.Stats = statsMap.TryGetValue(roleId, out var cs)
                        ? cs
                        : new GmCharacterStats
                        {
                            HpMax = ch.Vitals?.HpMax ?? 5200,
                            MpMax = ch.Vitals?.MpMax ?? 4800
                        };
                    snap.Characters.Add(ch);
                }
            }

            foreach (var acc in snap.Accounts)
            {
                acc.CharacterCount = snap.Characters.Count(c => c.AccountId == acc.Id);
            }
        }

        if (tables.Contains("native_inventory"))
        {
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT role, slot, template_id, data, durability, revision FROM native_inventory ORDER BY role, slot";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                snap.Inventory.Add(new GmInventoryItem
                {
                    RoleId = r.GetInt64(0),
                    Slot = r.GetInt32(1),
                    TemplateId = r.GetInt64(2),
                    Data = r.GetInt64(3),
                    Durability = r.GetInt32(4),
                    Revision = r.GetInt64(5),
                    Space = "bag"
                });
            }
        }

        if (tables.Contains("native_equipment"))
        {
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT role, slot, template_id, data, durability, revision FROM native_equipment ORDER BY role, slot";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                snap.Equipment.Add(new GmInventoryItem
                {
                    RoleId = r.GetInt64(0),
                    Slot = r.GetInt32(1),
                    TemplateId = r.GetInt64(2),
                    Data = r.GetInt64(3),
                    Durability = r.GetInt32(4),
                    Revision = r.GetInt64(5),
                    Space = "equip"
                });
            }
        }

        if (tables.Contains("native_equipment_any"))
        {
            var seenEquip = snap.Equipment.Select(e => (e.RoleId, e.Slot)).ToHashSet();
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT role, slot, template_id, data, durability, revision FROM native_equipment_any ORDER BY role, slot";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                var key = (r.GetInt64(0), r.GetInt32(1));
                if (!seenEquip.Add(key)) continue;
                snap.Equipment.Add(new GmInventoryItem
                {
                    RoleId = key.Item1,
                    Slot = key.Item2,
                    TemplateId = r.GetInt64(2),
                    Data = r.GetInt64(3),
                    Durability = r.GetInt32(4),
                    Revision = r.GetInt64(5),
                    Space = "equip"
                });
            }
        }

        if (tables.Contains("native_avatar_inventory"))
        {
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT role_id, slot, template_id, option_val, revision FROM native_avatar_inventory ORDER BY role_id, slot";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                snap.AvatarInventory.Add(new GmInventoryItem
                {
                    RoleId = r.GetInt64(0),
                    Slot = r.GetInt32(1),
                    TemplateId = r.GetInt64(2),
                    Data = 1,
                    Durability = 0,
                    Revision = r.GetInt64(4),
                    Space = "avatar"
                });
            }
        }

        if (tables.Contains("native_worn_avatars"))
        {
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT role_id, slot, template_id, option_val, revision FROM native_worn_avatars ORDER BY role_id, slot";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                snap.Equipment.Add(new GmInventoryItem
                {
                    RoleId = r.GetInt64(0),
                    Slot = r.GetInt32(1),
                    TemplateId = r.GetInt64(2),
                    Data = 1,
                    Durability = 0,
                    Revision = r.GetInt64(4),
                    Space = "worn_avatar"
                });
            }
        }

        if (tables.Contains("native_tutorials"))
        {
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT role, guide_index, completed FROM native_tutorials ORDER BY role, guide_index";
            using var r = cmd.ExecuteReader();
            while (r.Read())
            {
                snap.Tutorials.Add(new GmTutorialFlag
                {
                    RoleId = r.GetInt64(0),
                    GuideIndex = r.GetInt32(1),
                    Completed = r.GetInt32(2) != 0
                });
            }
        }

        var questByRole = new Dictionary<(long Role, int QuestId), (string Status, long Progress, long Updated)>();
        if (tables.Contains("native_quests"))
        {
            using var cmd = conn.CreateCommand();
            cmd.CommandText = "SELECT role, quest_id, status, progress, updated_utc_ms FROM native_quests ORDER BY role, quest_id";
            using var r = cmd.ExecuteReader();
            while (r.Read())
                questByRole[(r.GetInt64(0), r.GetInt32(1))] = (r.GetString(2), r.GetInt64(3), r.GetInt64(4));
        }

        var builtInIds = BuiltInQuests.Select(q => q.QuestId).ToHashSet();
        foreach (var ch in snap.Characters)
        {
            foreach (var bq in BuiltInQuests)
            {
                var found = questByRole.TryGetValue((ch.Id, bq.QuestId), out var row);
                snap.Quests.Add(new GmQuestEntry
                {
                    RoleId = ch.Id,
                    QuestId = bq.QuestId,
                    Title = bq.Title,
                    MinLevel = bq.MinLevel,
                    ExpReward = bq.ExpReward,
                    GoldReward = bq.GoldReward,
                    Status = found ? row.Status : "available",
                    Progress = found ? row.Progress : 0,
                    UpdatedUtcMs = found ? row.Updated : 0
                });
            }
            foreach (var ((rid, qid), row) in questByRole.Where(kv => kv.Key.Role == ch.Id && !builtInIds.Contains(kv.Key.QuestId)).OrderBy(kv => kv.Key.QuestId))
            {
                snap.Quests.Add(new GmQuestEntry
                {
                    RoleId = rid,
                    QuestId = qid,
                    Title = $"自定义任务 #{qid}",
                    MinLevel = 1,
                    Status = row.Status,
                    Progress = row.Progress,
                    UpdatedUtcMs = row.Updated
                });
            }
        }

        return snap;
    }

    private static void ValidateUsername(string username)
    {
        if (string.IsNullOrWhiteSpace(username) || username.Length < 3 || username.Length > 24 ||
            !username.All(c => (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
            throw new ArgumentException("账号名必须为 3–24 位 ASCII 字母、数字或下划线");
    }

    private static void ValidatePassword(string password)
    {
        var len = Encoding.UTF8.GetByteCount(password ?? "");
        if (len < 12 || len > 128)
            throw new ArgumentException("密码长度必须为 12–128 字节（与 115US C++ 服务端规范一致）");
    }

    public long CreateAccount(string dbPath, string username, string password)
    {
        ValidateUsername(username);
        ValidatePassword(password);
        AutoBackupIfEnabled(dbPath, "create_account");

        var salt = RandomNumberGenerator.GetBytes(16);
        var verifier = DerivePbkdf2Sha256(password, salt, DefaultPbkdf2Rounds);

        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = "INSERT INTO accounts(name, salt, verifier, rounds) VALUES($n, $s, $v, $r); SELECT last_insert_rowid();";
        cmd.Parameters.AddWithValue("$n", username);
        cmd.Parameters.AddWithValue("$s", salt);
        cmd.Parameters.AddWithValue("$v", verifier);
        cmd.Parameters.AddWithValue("$r", DefaultPbkdf2Rounds);
        var id = Convert.ToInt64(cmd.ExecuteScalar());
        tx.Commit();
        return id;
    }

    public void ResetPassword(string dbPath, long accountId, string newPassword)
    {
        ValidatePassword(newPassword);
        AutoBackupIfEnabled(dbPath, "reset_pwd");

        var salt = RandomNumberGenerator.GetBytes(16);
        var verifier = DerivePbkdf2Sha256(newPassword, salt, DefaultPbkdf2Rounds);

        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = "UPDATE accounts SET salt=$s, verifier=$v, rounds=$r WHERE id=$id";
        cmd.Parameters.AddWithValue("$s", salt);
        cmd.Parameters.AddWithValue("$v", verifier);
        cmd.Parameters.AddWithValue("$r", DefaultPbkdf2Rounds);
        cmd.Parameters.AddWithValue("$id", accountId);
        if (cmd.ExecuteNonQuery() != 1)
            throw new InvalidOperationException($"未找到账号 ID={accountId}");
        tx.Commit();
    }

    public bool VerifyAccountPassword(string dbPath, string username, string password)
    {
        using var conn = OpenConnection(dbPath, readOnly: true);
        using var cmd = conn.CreateCommand();
        cmd.CommandText = "SELECT salt, verifier, rounds FROM accounts WHERE name=$n COLLATE NOCASE";
        cmd.Parameters.AddWithValue("$n", username);
        using var r = cmd.ExecuteReader();
        if (!r.Read()) return false;
        var salt = (byte[])r["salt"];
        var verifier = (byte[])r["verifier"];
        var rounds = Convert.ToInt32(r["rounds"]);
        if (salt.Length != 16 || verifier.Length != 32 || rounds < 600000 || rounds > 2000000) return false;
        var derived = DerivePbkdf2Sha256(password, salt, rounds);
        return CryptographicOperations.FixedTimeEquals(derived, verifier);
    }

    public long CreateCharacter(string dbPath, long accountId, string name, bool initPrologue7115)
    {
        if (string.IsNullOrWhiteSpace(name) || name.Length < 2 || name.Length > 16)
            throw new ArgumentException("角色名必须为 2–16 个字符");

        AutoBackupIfEnabled(dbPath, "create_role");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        using var tx = conn.BeginTransaction();

        using (var cnt = conn.CreateCommand())
        {
            cnt.Transaction = tx;
            cnt.CommandText = "SELECT count(*) FROM characters WHERE account=$a";
            cnt.Parameters.AddWithValue("$a", accountId);
            if (Convert.ToInt64(cnt.ExecuteScalar()) >= 16)
                throw new InvalidOperationException("该账号角色数已达上限（16）");
        }

        long roleId;
        using (var ins = conn.CreateCommand())
        {
            ins.Transaction = tx;
            ins.CommandText = "INSERT INTO characters(account, name) VALUES($a, $n); SELECT last_insert_rowid();";
            ins.Parameters.AddWithValue("$a", accountId);
            ins.Parameters.AddWithValue("$n", name);
            roleId = Convert.ToInt64(ins.ExecuteScalar());
        }

        if (initPrologue7115 && tables.Contains("native_birth"))
        {
            using var b = conn.CreateCommand();
            b.Transaction = tx;
            b.CommandText = "INSERT INTO native_birth(role, route, stage, attempts, revision, attempt_id, clear_event_id) VALUES($r, 7115, 0, 0, 1, '', '')";
            b.Parameters.AddWithValue("$r", roleId);
            b.ExecuteNonQuery();
        }

        tx.Commit();
        return roleId;
    }

    public void UpdatePosition(string dbPath, long roleId, int town, int area, int x, int y)
    {
        if (town < 1 || town > 65535 || area < 0 || area > 65535 || x < 0 || x > 4096 || y < 0 || y > 4096)
            throw new ArgumentException("坐标越界（town: 1..65535, area: 0..65535, x/y: 0..4096）");

        AutoBackupIfEnabled(dbPath, "teleport");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        using var tx = conn.BeginTransaction();

        using (var c = conn.CreateCommand())
        {
            c.Transaction = tx;
            c.CommandText = "UPDATE characters SET x=$x, y=$y WHERE id=$id";
            c.Parameters.AddWithValue("$x", x);
            c.Parameters.AddWithValue("$y", y);
            c.Parameters.AddWithValue("$id", roleId);
            if (c.ExecuteNonQuery() != 1) throw new InvalidOperationException($"未找到角色 ID={roleId}");
        }

        if (tables.Contains("native_positions"))
        {
            using var p = conn.CreateCommand();
            p.Transaction = tx;
            p.CommandText = """
                INSERT INTO native_positions(role, town, area, x, y, revision)
                VALUES($r, $t, $a, $x, $y, 1)
                ON CONFLICT(role) DO UPDATE SET
                    town=excluded.town,
                    area=excluded.area,
                    x=excluded.x,
                    y=excluded.y,
                    revision=native_positions.revision + 1
                """;
            p.Parameters.AddWithValue("$r", roleId);
            p.Parameters.AddWithValue("$t", town);
            p.Parameters.AddWithValue("$a", area);
            p.Parameters.AddWithValue("$x", x);
            p.Parameters.AddWithValue("$y", y);
            p.ExecuteNonQuery();
        }

        tx.Commit();
    }

    public void UpsertInventoryItem(string dbPath, long roleId, int slot, long templateId, long data, int durability)
    {
        if (slot < 1 || slot > 32767 || templateId < 1 || templateId > 4294967295L ||
            data < 0 || data > 4294967295L || durability < 0 || durability > 65535)
            throw new ArgumentException("物品字段越界（slot: 1..32767, templateId: 1..4294967295, durability: 0..65535）");

        AutoBackupIfEnabled(dbPath, "gm_item");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        if (!tables.Contains("native_inventory"))
            throw new InvalidOperationException("当前数据库 schema 不包含 native_inventory 表（需要 schema >= 5）");

        using var tx = conn.BeginTransaction();
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = """
            INSERT INTO native_inventory(role, slot, template_id, data, durability, revision)
            VALUES($r, $s, $t, $d, $u, 1)
            ON CONFLICT(role, slot) DO UPDATE SET
                template_id=excluded.template_id,
                data=excluded.data,
                durability=excluded.durability,
                revision=native_inventory.revision + 1
            """;
        cmd.Parameters.AddWithValue("$r", roleId);
        cmd.Parameters.AddWithValue("$s", slot);
        cmd.Parameters.AddWithValue("$t", templateId);
        cmd.Parameters.AddWithValue("$d", data);
        cmd.Parameters.AddWithValue("$u", durability);
        cmd.ExecuteNonQuery();
        tx.Commit();
    }

    public void DeleteInventoryItem(string dbPath, long roleId, int slot)
    {
        AutoBackupIfEnabled(dbPath, "del_item");
        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = "DELETE FROM native_inventory WHERE role=$r AND slot=$s";
        cmd.Parameters.AddWithValue("$r", roleId);
        cmd.Parameters.AddWithValue("$s", slot);
        cmd.ExecuteNonQuery();
        tx.Commit();
    }

    public int GrantItemAutoSlot(string dbPath, long roleId, long templateId, long data, int durability,
        int? explicitSlot = null, int rangeMin = 9, int rangeMax = 48)
    {
        if (templateId < 1 || templateId > 4294967295L || data < 0 || data > 4294967295L || durability < 0 || durability > 65535)
            throw new ArgumentException("物品字段越界（templateId: 1..4294967295, durability: 0..65535）");

        if (explicitSlot.HasValue)
        {
            UpsertInventoryItem(dbPath, roleId, explicitSlot.Value, templateId, data, durability);
            return explicitSlot.Value;
        }

        if (rangeMin < 1 || rangeMax < rangeMin || rangeMax > 32767)
            throw new ArgumentException($"槽位搜索范围非法: {rangeMin}..{rangeMax}");

        AutoBackupIfEnabled(dbPath, "grant_item");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        if (!tables.Contains("native_inventory"))
            throw new InvalidOperationException("当前数据库 schema 不包含 native_inventory 表（需要 schema >= 5）");

        using var tx = conn.BeginTransaction();
        var used = new HashSet<int>();
        using (var q = conn.CreateCommand())
        {
            q.Transaction = tx;
            q.CommandText = "SELECT slot FROM native_inventory WHERE role=$r AND slot >= $min AND slot <= $max";
            q.Parameters.AddWithValue("$r", roleId);
            q.Parameters.AddWithValue("$min", rangeMin);
            q.Parameters.AddWithValue("$max", rangeMax);
            using var r = q.ExecuteReader();
            while (r.Read()) used.Add(r.GetInt32(0));
        }

        int targetSlot = -1;
        for (int s = rangeMin; s <= rangeMax; s++)
        {
            if (!used.Contains(s)) { targetSlot = s; break; }
        }
        if (targetSlot < 0)
            throw new InvalidOperationException($"目标背包页 ({rangeMin}..{rangeMax}) 已无空槽位");

        using (var cmd = conn.CreateCommand())
        {
            cmd.Transaction = tx;
            cmd.CommandText = """
                INSERT INTO native_inventory(role, slot, template_id, data, durability, revision)
                VALUES($r, $s, $t, $d, $u, 1)
                """;
            cmd.Parameters.AddWithValue("$r", roleId);
            cmd.Parameters.AddWithValue("$s", targetSlot);
            cmd.Parameters.AddWithValue("$t", templateId);
            cmd.Parameters.AddWithValue("$d", data);
            cmd.Parameters.AddWithValue("$u", durability);
            cmd.ExecuteNonQuery();
        }
        tx.Commit();
        return targetSlot;
    }

    public List<int> BatchGrantItems(string dbPath, long roleId, IReadOnlyList<GrantItemRequest> items)
    {
        if (items == null || items.Count == 0)
            throw new ArgumentException("待发放物品列表为空");

        AutoBackupIfEnabled(dbPath, "batch_grant");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        if (!tables.Contains("native_inventory"))
            throw new InvalidOperationException("当前数据库 schema 不包含 native_inventory 表（需要 schema >= 5）");

        var assignedSlots = new List<int>(items.Count);
        using var tx = conn.BeginTransaction();

        var used = new HashSet<int>();
        using (var q = conn.CreateCommand())
        {
            q.Transaction = tx;
            q.CommandText = "SELECT slot FROM native_inventory WHERE role=$r";
            q.Parameters.AddWithValue("$r", roleId);
            using var r = q.ExecuteReader();
            while (r.Read()) used.Add(r.GetInt32(0));
        }

        foreach (var item in items)
        {
            if (item.TemplateId < 1 || item.TemplateId > 4294967295L || item.Data < 0 || item.Data > 4294967295L || item.Durability < 0 || item.Durability > 65535)
                throw new ArgumentException($"物品 #{item.TemplateId} 字段越界");

            int slot;
            if (item.ExplicitSlot.HasValue)
            {
                slot = item.ExplicitSlot.Value;
            }
            else
            {
                int rMin = Math.Max(1, item.RangeMin);
                int rMax = Math.Clamp(item.RangeMax, rMin, 32767);
                slot = -1;
                for (int s = rMin; s <= rMax; s++)
                {
                    if (!used.Contains(s)) { slot = s; break; }
                }
                if (slot < 0)
                    throw new InvalidOperationException($"槽位区间 ({rMin}..{rMax}) 已满，无法发放物品 #{item.TemplateId}");
            }

            using var cmd = conn.CreateCommand();
            cmd.Transaction = tx;
            cmd.CommandText = """
                INSERT INTO native_inventory(role, slot, template_id, data, durability, revision)
                VALUES($r, $s, $t, $d, $u, 1)
                ON CONFLICT(role, slot) DO UPDATE SET
                    template_id=excluded.template_id,
                    data=excluded.data,
                    durability=excluded.durability,
                    revision=native_inventory.revision + 1
                """;
            cmd.Parameters.AddWithValue("$r", roleId);
            cmd.Parameters.AddWithValue("$s", slot);
            cmd.Parameters.AddWithValue("$t", item.TemplateId);
            cmd.Parameters.AddWithValue("$d", item.Data);
            cmd.Parameters.AddWithValue("$u", item.Durability);
            cmd.ExecuteNonQuery();

            used.Add(slot);
            assignedSlots.Add(slot);
        }

        tx.Commit();
        return assignedSlots;
    }

    private static void EnsureAvatarInventoryTable(SqliteConnection conn, SqliteTransaction? tx = null)
    {
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = """
            CREATE TABLE IF NOT EXISTS native_avatar_inventory(
                account_id INTEGER NOT NULL,
                role_id INTEGER NOT NULL,
                slot INTEGER NOT NULL,
                template_id INTEGER NOT NULL,
                option_val INTEGER NOT NULL DEFAULT 0,
                expire_unix INTEGER NOT NULL DEFAULT 0,
                revision INTEGER NOT NULL DEFAULT 1,
                PRIMARY KEY(account_id,role_id,slot)
            );
            """;
        cmd.ExecuteNonQuery();
    }

    private static long LookupRoleAccount(SqliteConnection conn, SqliteTransaction tx, long roleId)
    {
        using var q = conn.CreateCommand();
        q.Transaction = tx;
        q.CommandText = "SELECT account FROM characters WHERE id=$r";
        q.Parameters.AddWithValue("$r", roleId);
        var val = q.ExecuteScalar() ?? throw new InvalidOperationException($"未找到角色 ID={roleId}");
        return Convert.ToInt64(val);
    }

    private static void EnsureCreatureInventoryTable(SqliteConnection conn, SqliteTransaction? tx = null)
    {
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = """
            CREATE TABLE IF NOT EXISTS native_creature_inventory(
                account_id INTEGER NOT NULL,
                role_id INTEGER NOT NULL,
                slot INTEGER NOT NULL,
                template_id INTEGER NOT NULL,
                nickname TEXT NOT NULL DEFAULT '',
                hunger INTEGER NOT NULL DEFAULT 100,
                level INTEGER NOT NULL DEFAULT 1,
                exp INTEGER NOT NULL DEFAULT 0,
                artifact_red INTEGER NOT NULL DEFAULT 0,
                artifact_blue INTEGER NOT NULL DEFAULT 0,
                artifact_green INTEGER NOT NULL DEFAULT 0,
                revision INTEGER NOT NULL DEFAULT 1,
                PRIMARY KEY(account_id,role_id,slot)
            );
            """;
        cmd.ExecuteNonQuery();
    }

    public void UpsertCreatureItem(string dbPath, long roleId, int slot, long templateId, string nickname = "")
    {
        if (slot < 1 || slot > 255 || templateId < 1 || templateId > 4294967295L)
            throw new ArgumentException("宠物字段越界（slot: 1..255, templateId: 1..4294967295）");

        AutoBackupIfEnabled(dbPath, "gm_creature");
        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        EnsureCreatureInventoryTable(conn, tx);
        long accId = LookupRoleAccount(conn, tx, roleId);

        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = """
            INSERT INTO native_creature_inventory(account_id, role_id, slot, template_id, nickname, hunger, level, exp, artifact_red, artifact_blue, artifact_green, revision)
            VALUES($a, $r, $s, $t, $n, 100, 1, 0, 0, 0, 0, 1)
            ON CONFLICT(account_id, role_id, slot) DO UPDATE SET
                template_id=excluded.template_id,
                nickname=excluded.nickname,
                revision=native_creature_inventory.revision + 1
            """;
        cmd.Parameters.AddWithValue("$a", accId);
        cmd.Parameters.AddWithValue("$r", roleId);
        cmd.Parameters.AddWithValue("$s", slot);
        cmd.Parameters.AddWithValue("$t", templateId);
        cmd.Parameters.AddWithValue("$n", nickname ?? "");
        cmd.ExecuteNonQuery();
        tx.Commit();
    }

    public void DeleteCreatureItem(string dbPath, long roleId, int slot)
    {
        AutoBackupIfEnabled(dbPath, "del_creature");
        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        if (!GetTables(conn).Contains("native_creature_inventory")) { tx.Commit(); return; }
        long accId = LookupRoleAccount(conn, tx, roleId);
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = "DELETE FROM native_creature_inventory WHERE account_id=$a AND role_id=$r AND slot=$s";
        cmd.Parameters.AddWithValue("$a", accId);
        cmd.Parameters.AddWithValue("$r", roleId);
        cmd.Parameters.AddWithValue("$s", slot);
        cmd.ExecuteNonQuery();
        tx.Commit();
    }

    public void UpsertAvatarItem(string dbPath, long roleId, int slot, long templateId, long optionVal = 0)
    {
        if (slot < 1 || slot > 511 || templateId < 1 || templateId > 4294967295L)
            throw new ArgumentException("装扮字段越界（slot: 1..511, templateId: 1..4294967295）");

        AutoBackupIfEnabled(dbPath, "gm_avatar");
        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        EnsureAvatarInventoryTable(conn, tx);
        long accId = LookupRoleAccount(conn, tx, roleId);

        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = """
            INSERT INTO native_avatar_inventory(account_id, role_id, slot, template_id, option_val, expire_unix, revision)
            VALUES($a, $r, $s, $t, $o, 0, 1)
            ON CONFLICT(account_id, role_id, slot) DO UPDATE SET
                template_id=excluded.template_id,
                option_val=excluded.option_val,
                revision=native_avatar_inventory.revision + 1
            """;
        cmd.Parameters.AddWithValue("$a", accId);
        cmd.Parameters.AddWithValue("$r", roleId);
        cmd.Parameters.AddWithValue("$s", slot);
        cmd.Parameters.AddWithValue("$t", templateId);
        cmd.Parameters.AddWithValue("$o", optionVal);
        cmd.ExecuteNonQuery();
        tx.Commit();
    }

    public void DeleteAvatarItem(string dbPath, long roleId, int slot)
    {
        AutoBackupIfEnabled(dbPath, "del_avatar");
        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        if (!GetTables(conn).Contains("native_avatar_inventory")) { tx.Commit(); return; }
        long accId = LookupRoleAccount(conn, tx, roleId);
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = "DELETE FROM native_avatar_inventory WHERE account_id=$a AND role_id=$r AND slot=$s";
        cmd.Parameters.AddWithValue("$a", accId);
        cmd.Parameters.AddWithValue("$r", roleId);
        cmd.Parameters.AddWithValue("$s", slot);
        cmd.ExecuteNonQuery();
        tx.Commit();
    }

    public (int AssignedSlot, string Space, string BagTab, string TabLabel) GrantItemRouted(
        string dbPath, long roleId, long templateId, long data, int durability,
        ItemPlacementRoute route, int? explicitSlot = null, string? explicitSpace = null)
    {
        if (templateId < 1 || templateId > 4294967295L || data < 0 || data > 4294967295L || durability < 0 || durability > 65535)
            throw new ArgumentException("物品字段越界（templateId: 1..4294967295, durability: 0..65535）");

        string targetSpace = !string.IsNullOrWhiteSpace(explicitSpace)
            ? explicitSpace.Trim().ToLowerInvariant()
            : route.Space;

        if (!explicitSlot.HasValue && targetSpace == "unsupported")
            throw new InvalidOperationException(string.IsNullOrWhiteSpace(route.RejectReason)
                ? "该物品属于独立空间，当前原生服务端尚未支持发放"
                : route.RejectReason);

        if (targetSpace == "creature")
        {
            AutoBackupIfEnabled(dbPath, "grant_creature");
            using var conn = OpenConnection(dbPath, readOnly: false);
            using var tx = conn.BeginTransaction();
            EnsureCreatureInventoryTable(conn, tx);
            long accId = LookupRoleAccount(conn, tx, roleId);

            int slot;
            if (explicitSlot.HasValue)
            {
                if (explicitSlot.Value is < 1 or > 255)
                    throw new ArgumentException("宠物栏槽位必须在 1..255 范围内");
                slot = explicitSlot.Value;
            }
            else
            {
                var used = new HashSet<int>();
                using (var q = conn.CreateCommand())
                {
                    q.Transaction = tx;
                    q.CommandText = "SELECT slot FROM native_creature_inventory WHERE account_id=$a AND role_id=$r";
                    q.Parameters.AddWithValue("$a", accId);
                    q.Parameters.AddWithValue("$r", roleId);
                    using var r = q.ExecuteReader();
                    while (r.Read()) used.Add(r.GetInt32(0));
                }
                slot = -1;
                for (int s = 1; s <= 255; s++)
                {
                    if (!used.Contains(s)) { slot = s; break; }
                }
                if (slot < 0) throw new InvalidOperationException("宠物栏 (1..255) 已满");
            }

            using (var cmd = conn.CreateCommand())
            {
                cmd.Transaction = tx;
                cmd.CommandText = """
                    INSERT INTO native_creature_inventory(account_id, role_id, slot, template_id, nickname, hunger, level, exp, artifact_red, artifact_blue, artifact_green, revision)
                    VALUES($a, $r, $s, $t, '', 100, 1, 0, 0, 0, 0, 1)
                    ON CONFLICT(account_id, role_id, slot) DO UPDATE SET
                        template_id=excluded.template_id,
                        revision=native_creature_inventory.revision + 1
                    """;
                cmd.Parameters.AddWithValue("$a", accId);
                cmd.Parameters.AddWithValue("$r", roleId);
                cmd.Parameters.AddWithValue("$s", slot);
                cmd.Parameters.AddWithValue("$t", templateId);
                cmd.ExecuteNonQuery();
            }
            tx.Commit();
            return (slot, "creature", "creature", "宠物栏");
        }

        if (targetSpace == "avatar")
        {
            AutoBackupIfEnabled(dbPath, "grant_avatar");
            using var conn = OpenConnection(dbPath, readOnly: false);
            using var tx = conn.BeginTransaction();
            EnsureAvatarInventoryTable(conn, tx);
            long accId = LookupRoleAccount(conn, tx, roleId);

            int slot;
            if (explicitSlot.HasValue)
            {
                if (explicitSlot.Value is < 1 or > 511)
                    throw new ArgumentException("装扮栏槽位必须在 1..511 范围内");
                slot = explicitSlot.Value;
            }
            else
            {
                var used = new HashSet<int>();
                using (var q = conn.CreateCommand())
                {
                    q.Transaction = tx;
                    q.CommandText = "SELECT slot FROM native_avatar_inventory WHERE account_id=$a AND role_id=$r";
                    q.Parameters.AddWithValue("$a", accId);
                    q.Parameters.AddWithValue("$r", roleId);
                    using var r = q.ExecuteReader();
                    while (r.Read()) used.Add(r.GetInt32(0));
                }
                slot = -1;
                for (int s = 1; s <= 511; s++)
                {
                    if (!used.Contains(s)) { slot = s; break; }
                }
                if (slot < 0) throw new InvalidOperationException("装扮栏 (1..511) 已满");
            }

            using (var cmd = conn.CreateCommand())
            {
                cmd.Transaction = tx;
                cmd.CommandText = """
                    INSERT INTO native_avatar_inventory(account_id, role_id, slot, template_id, option_val, expire_unix, revision)
                    VALUES($a, $r, $s, $t, 0, 0, 1)
                    ON CONFLICT(account_id, role_id, slot) DO UPDATE SET
                        template_id=excluded.template_id,
                        revision=native_avatar_inventory.revision + 1
                    """;
                cmd.Parameters.AddWithValue("$a", accId);
                cmd.Parameters.AddWithValue("$r", roleId);
                cmd.Parameters.AddWithValue("$s", slot);
                cmd.Parameters.AddWithValue("$t", templateId);
                cmd.ExecuteNonQuery();
            }
            tx.Commit();
            return (slot, "avatar", "avatar", "装扮栏");
        }

        long normData = route.Stackable ? Math.Max(1L, data) : 0L;
        int normDur = route.Stackable ? 0 : (durability > 0 ? durability : route.DefaultDurability);

        int rMin = Math.Max(1, route.SlotMin > 0 ? route.SlotMin : 9);
        int rMax = Math.Max(rMin, route.SlotMax > 0 ? route.SlotMax : 48);
        int assigned = GrantItemAutoSlot(dbPath, roleId, templateId, normData, normDur, explicitSlot, rMin, rMax);
        string bTab = route.BagTab is "unsupported" or "" ? (route.Stackable ? "consumable" : "equip") : route.BagTab;
        string tLabel = string.IsNullOrWhiteSpace(route.TabLabel) ? (route.Stackable ? "消耗品" : "装备栏") : route.TabLabel;
        return (assigned, "bag", bTab, tLabel);
    }

    public (List<int> AssignedSlots, string PrimaryBagTab, int BagCount, int AvatarCount) BatchGrantItemsRouted(
        string dbPath, long roleId, IReadOnlyList<GrantItemRequest> items, Func<long, ItemPlacementRoute> routeResolver)
    {
        if (items == null || items.Count == 0)
            throw new ArgumentException("待发放物品列表为空");

        AutoBackupIfEnabled(dbPath, "batch_grant");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        if (!tables.Contains("native_inventory"))
            throw new InvalidOperationException("当前数据库 schema 不包含 native_inventory 表（需要 schema >= 5）");

        using var tx = conn.BeginTransaction();
        EnsureAvatarInventoryTable(conn, tx);
        long accId = LookupRoleAccount(conn, tx, roleId);

        var usedBag = new HashSet<int>();
        using (var q = conn.CreateCommand())
        {
            q.Transaction = tx;
            q.CommandText = "SELECT slot FROM native_inventory WHERE role=$r";
            q.Parameters.AddWithValue("$r", roleId);
            using var r = q.ExecuteReader();
            while (r.Read()) usedBag.Add(r.GetInt32(0));
        }

        var usedAv = new HashSet<int>();
        using (var q = conn.CreateCommand())
        {
            q.Transaction = tx;
            q.CommandText = "SELECT slot FROM native_avatar_inventory WHERE account_id=$a AND role_id=$r";
            q.Parameters.AddWithValue("$a", accId);
            q.Parameters.AddWithValue("$r", roleId);
            using var r = q.ExecuteReader();
            while (r.Read()) usedAv.Add(r.GetInt32(0));
        }

        var assignedSlots = new List<int>(items.Count);
        int bagCount = 0, avCount = 0;
        string primaryTab = "avatar";

        foreach (var item in items)
        {
            if (item.TemplateId < 1 || item.TemplateId > 4294967295L || item.Data < 0 || item.Data > 4294967295L || item.Durability < 0 || item.Durability > 65535)
                throw new ArgumentException($"物品 #{item.TemplateId} 字段越界");

            var route = routeResolver(item.TemplateId);
            if (!item.ExplicitSlot.HasValue && route.Space == "unsupported")
                throw new InvalidOperationException($"物品 #{item.TemplateId}: {route.RejectReason}");

            if (route.Space == "avatar" || string.Equals(item.Space, "avatar", StringComparison.OrdinalIgnoreCase))
            {
                int slot = item.ExplicitSlot ?? -1;
                if (slot < 0)
                {
                    for (int s = 1; s <= 255; s++)
                    {
                        if (!usedAv.Contains(s)) { slot = s; break; }
                    }
                }
                if (slot is < 1 or > 255)
                    throw new InvalidOperationException($"装扮栏已满，无法发放物品 #{item.TemplateId}");

                using var cmd = conn.CreateCommand();
                cmd.Transaction = tx;
                cmd.CommandText = """
                    INSERT INTO native_avatar_inventory(account_id, role_id, slot, template_id, option_val, expire_unix, revision)
                    VALUES($a, $r, $s, $t, 0, 0, 1)
                    ON CONFLICT(account_id, role_id, slot) DO UPDATE SET
                        template_id=excluded.template_id,
                        revision=native_avatar_inventory.revision + 1
                    """;
                cmd.Parameters.AddWithValue("$a", accId);
                cmd.Parameters.AddWithValue("$r", roleId);
                cmd.Parameters.AddWithValue("$s", slot);
                cmd.Parameters.AddWithValue("$t", item.TemplateId);
                cmd.ExecuteNonQuery();

                usedAv.Add(slot);
                assignedSlots.Add(slot);
                avCount++;
                primaryTab = "avatar";
            }
            else
            {
                long normData = route.Stackable ? Math.Max(1L, item.Data) : 0L;
                int normDur = route.Stackable ? 0 : (item.Durability > 0 ? item.Durability : route.DefaultDurability);
                int rMin = Math.Max(1, route.SlotMin > 0 ? route.SlotMin : 9);
                int rMax = Math.Max(rMin, route.SlotMax > 0 ? route.SlotMax : 48);
                int slot = item.ExplicitSlot ?? -1;
                if (slot < 0)
                {
                    for (int s = rMin; s <= rMax; s++)
                    {
                        if (!usedBag.Contains(s)) { slot = s; break; }
                    }
                }
                if (slot < 0)
                    throw new InvalidOperationException($"{route.TabLabel} ({rMin}..{rMax}) 已满，无法发放物品 #{item.TemplateId}");

                using var cmd = conn.CreateCommand();
                cmd.Transaction = tx;
                cmd.CommandText = """
                    INSERT INTO native_inventory(role, slot, template_id, data, durability, revision)
                    VALUES($r, $s, $t, $d, $u, 1)
                    ON CONFLICT(role, slot) DO UPDATE SET
                        template_id=excluded.template_id,
                        data=excluded.data,
                        durability=excluded.durability,
                        revision=native_inventory.revision + 1
                    """;
                cmd.Parameters.AddWithValue("$r", roleId);
                cmd.Parameters.AddWithValue("$s", slot);
                cmd.Parameters.AddWithValue("$t", item.TemplateId);
                cmd.Parameters.AddWithValue("$d", normData);
                cmd.Parameters.AddWithValue("$u", normDur);
                cmd.ExecuteNonQuery();

                usedBag.Add(slot);
                assignedSlots.Add(slot);
                bagCount++;
                if (avCount == 0) primaryTab = route.BagTab;
            }
        }

        tx.Commit();
        return (assignedSlots, primaryTab, bagCount, avCount);
    }

    public (int MovedToAvatar, int RelocatedInBag, int Normalized) RepairMisplacedItems(
        string dbPath, long roleId, Func<long, ItemPlacementRoute> routeResolver)
    {
        EnsureWritableDb(dbPath);
        int movedToAvatar = 0, relocatedInBag = 0, normalized = 0;

        // First scan read-only to avoid creating unnecessary backups if everything is clean
        var rows = new List<(int Slot, long TemplateId, long Data, int Durability, ItemPlacementRoute Route)>();
        using (var probe = OpenConnection(dbPath, readOnly: true))
        {
            if (!GetTables(probe).Contains("native_inventory")) return (0, 0, 0);
            using var q = probe.CreateCommand();
            q.CommandText = "SELECT slot, template_id, data, durability FROM native_inventory WHERE role=$r ORDER BY slot";
            q.Parameters.AddWithValue("$r", roleId);
            using var r = q.ExecuteReader();
            while (r.Read())
            {
                int slot = r.GetInt32(0);
                long tpl = r.GetInt64(1);
                long data = r.GetInt64(2);
                int dur = r.GetInt32(3);
                rows.Add((slot, tpl, data, dur, routeResolver(tpl)));
            }
        }

        bool anyWork = rows.Any(x =>
            x.Route.Space == "avatar" ||
            (x.Route.Space == "bag" && (x.Slot < x.Route.SlotMin || x.Slot > x.Route.SlotMax ||
                (x.Route.Stackable ? x.Durability != 0 : x.Data != 0))));
        if (!anyWork) return (0, 0, 0);

        AutoBackupIfEnabled(dbPath, "repair_bag");

        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        EnsureAvatarInventoryTable(conn, tx);
        long accId = LookupRoleAccount(conn, tx, roleId);

        var usedBag = new HashSet<int>(rows.Select(x => x.Slot));
        var usedAv = new HashSet<int>();
        using (var q = conn.CreateCommand())
        {
            q.Transaction = tx;
            q.CommandText = "SELECT slot FROM native_avatar_inventory WHERE account_id=$a AND role_id=$r";
            q.Parameters.AddWithValue("$a", accId);
            q.Parameters.AddWithValue("$r", roleId);
            using var r = q.ExecuteReader();
            while (r.Read()) usedAv.Add(r.GetInt32(0));
        }

        foreach (var row in rows)
        {
            if (row.Route.Space == "avatar")
            {
                int dst = -1;
                for (int s = 1; s <= 255; s++)
                {
                    if (!usedAv.Contains(s)) { dst = s; break; }
                }
                if (dst < 0) continue;

                using (var del = conn.CreateCommand())
                {
                    del.Transaction = tx;
                    del.CommandText = "DELETE FROM native_inventory WHERE role=$r AND slot=$s";
                    del.Parameters.AddWithValue("$r", roleId);
                    del.Parameters.AddWithValue("$s", row.Slot);
                    del.ExecuteNonQuery();
                }
                using (var ins = conn.CreateCommand())
                {
                    ins.Transaction = tx;
                    ins.CommandText = """
                        INSERT INTO native_avatar_inventory(account_id, role_id, slot, template_id, option_val, expire_unix, revision)
                        VALUES($a, $r, $s, $t, 0, 0, 1)
                        """;
                    ins.Parameters.AddWithValue("$a", accId);
                    ins.Parameters.AddWithValue("$r", roleId);
                    ins.Parameters.AddWithValue("$s", dst);
                    ins.Parameters.AddWithValue("$t", row.TemplateId);
                    ins.ExecuteNonQuery();
                }
                usedBag.Remove(row.Slot);
                usedAv.Add(dst);
                movedToAvatar++;
            }
            else if (row.Route.Space == "bag")
            {
                long normData = row.Route.Stackable ? Math.Max(1L, row.Data) : 0L;
                int normDur = row.Route.Stackable ? 0 : (row.Durability > 0 ? row.Durability : row.Route.DefaultDurability);
                bool outOfRange = row.Slot < row.Route.SlotMin || row.Slot > row.Route.SlotMax;

                if (outOfRange)
                {
                    int dst = -1;
                    for (int s = row.Route.SlotMin; s <= row.Route.SlotMax; s++)
                    {
                        if (!usedBag.Contains(s)) { dst = s; break; }
                    }
                    if (dst < 0) continue;

                    using (var del = conn.CreateCommand())
                    {
                        del.Transaction = tx;
                        del.CommandText = "DELETE FROM native_inventory WHERE role=$r AND slot=$s";
                        del.Parameters.AddWithValue("$r", roleId);
                        del.Parameters.AddWithValue("$s", row.Slot);
                        del.ExecuteNonQuery();
                    }
                    using (var ins = conn.CreateCommand())
                    {
                        ins.Transaction = tx;
                        ins.CommandText = """
                            INSERT INTO native_inventory(role, slot, template_id, data, durability, revision)
                            VALUES($r, $s, $t, $d, $u, 1)
                            """;
                        ins.Parameters.AddWithValue("$r", roleId);
                        ins.Parameters.AddWithValue("$s", dst);
                        ins.Parameters.AddWithValue("$t", row.TemplateId);
                        ins.Parameters.AddWithValue("$d", normData);
                        ins.Parameters.AddWithValue("$u", normDur);
                        ins.ExecuteNonQuery();
                    }
                    usedBag.Remove(row.Slot);
                    usedBag.Add(dst);
                    relocatedInBag++;
                }
                else if (normData != row.Data || normDur != row.Durability)
                {
                    using (var upd = conn.CreateCommand())
                    {
                        upd.Transaction = tx;
                        upd.CommandText = "UPDATE native_inventory SET data=$d, durability=$u, revision=revision+1 WHERE role=$r AND slot=$s";
                        upd.Parameters.AddWithValue("$r", roleId);
                        upd.Parameters.AddWithValue("$s", row.Slot);
                        upd.Parameters.AddWithValue("$d", normData);
                        upd.Parameters.AddWithValue("$u", normDur);
                        upd.ExecuteNonQuery();
                    }
                    normalized++;
                }
            }
        }

        tx.Commit();
        return (movedToAvatar, relocatedInBag, normalized);
    }

    public void ToggleCoat10400(string dbPath, long roleId, int bagSlot, bool equip)
    {
        if (bagSlot < 9 || bagSlot > 48)
            throw new ArgumentException("10400 测试上衣背包槽位必须在 9..48 范围内");

        AutoBackupIfEnabled(dbPath, equip ? "equip_10400" : "unequip_10400");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var ver = (int)QueryLong(conn, "PRAGMA user_version");
        if (ver < 7)
            throw new InvalidOperationException("穿戴/卸下 10400 上衣需要 schema >= 7（slot14）");

        var srcTable = equip ? "native_inventory" : "native_equipment";
        var dstTable = equip ? "native_equipment" : "native_inventory";
        var srcSlot = equip ? bagSlot : 14;
        var dstSlot = equip ? 14 : bagSlot;

        using var tx = conn.BeginTransaction();

        long templateId, data, revision;
        int durability;
        using (var q = conn.CreateCommand())
        {
            q.Transaction = tx;
            q.CommandText = $"SELECT template_id, data, durability, revision FROM {srcTable} WHERE role=$r AND slot=$s";
            q.Parameters.AddWithValue("$r", roleId);
            q.Parameters.AddWithValue("$s", srcSlot);
            using var r = q.ExecuteReader();
            if (!r.Read()) throw new InvalidOperationException($"源槽位 ({srcTable} slot={srcSlot}) 不存在物品");
            templateId = r.GetInt64(0);
            data = r.GetInt64(1);
            durability = r.GetInt32(2);
            revision = r.GetInt64(3);
        }

        if (templateId != 10400 || data != 0 || durability < 1 || durability > 60)
            throw new InvalidOperationException("当前槽位不是已核实的 10400 上衣（template=10400, data=0, durability=1..60）");

        using (var chk = conn.CreateCommand())
        {
            chk.Transaction = tx;
            chk.CommandText = $"SELECT 1 FROM {dstTable} WHERE role=$r AND slot=$s";
            chk.Parameters.AddWithValue("$r", roleId);
            chk.Parameters.AddWithValue("$s", dstSlot);
            if (chk.ExecuteScalar() != null)
                throw new InvalidOperationException($"目标槽位 ({dstTable} slot={dstSlot}) 已被占用");
        }

        using (var ins = conn.CreateCommand())
        {
            ins.Transaction = tx;
            ins.CommandText = $"INSERT INTO {dstTable}(role, slot, template_id, data, durability, revision) VALUES($r, $s, $t, $d, $u, $v)";
            ins.Parameters.AddWithValue("$r", roleId);
            ins.Parameters.AddWithValue("$s", dstSlot);
            ins.Parameters.AddWithValue("$t", templateId);
            ins.Parameters.AddWithValue("$d", data);
            ins.Parameters.AddWithValue("$u", durability);
            ins.Parameters.AddWithValue("$v", revision + 1);
            ins.ExecuteNonQuery();
        }

        using (var del = conn.CreateCommand())
        {
            del.Transaction = tx;
            del.CommandText = $"DELETE FROM {srcTable} WHERE role=$r AND slot=$s AND revision=$v";
            del.Parameters.AddWithValue("$r", roleId);
            del.Parameters.AddWithValue("$s", srcSlot);
            del.Parameters.AddWithValue("$v", revision);
            if (del.ExecuteNonQuery() != 1) throw new InvalidOperationException("移除源物品失败");
        }

        tx.Commit();
    }

    public void SetOption198(string dbPath, long accountId, int value)
    {
        if (value is not (0 or 1)) throw new ArgumentException("option198 只能为 0 或 1");
        AutoBackupIfEnabled(dbPath, "option198");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        if (!tables.Contains("native_account_options"))
            throw new InvalidOperationException("当前数据库 schema 不包含 native_account_options（需要 schema >= 3）");

        using var tx = conn.BeginTransaction();
        long nextRev = 1;
        using (var q = conn.CreateCommand())
        {
            q.Transaction = tx;
            q.CommandText = "SELECT revision FROM native_account_options WHERE account=$a";
            q.Parameters.AddWithValue("$a", accountId);
            var existing = q.ExecuteScalar();
            if (existing != null && existing != DBNull.Value) nextRev = Convert.ToInt64(existing) + 1;
        }

        using (var up = conn.CreateCommand())
        {
            up.Transaction = tx;
            up.CommandText = """
                INSERT INTO native_account_options(account, option198, revision)
                VALUES($a, $v, $rev)
                ON CONFLICT(account) DO UPDATE SET option198=excluded.option198, revision=excluded.revision
                """;
            up.Parameters.AddWithValue("$a", accountId);
            up.Parameters.AddWithValue("$v", value);
            up.Parameters.AddWithValue("$rev", nextRev);
            up.ExecuteNonQuery();
        }

        if (tables.Contains("native_account_u16_options"))
        {
            using var up2 = conn.CreateCommand();
            up2.Transaction = tx;
            up2.CommandText = """
                INSERT INTO native_account_u16_options(account, "index", value, revision)
                VALUES($a, 198, $v, $rev)
                ON CONFLICT(account, "index") DO UPDATE SET value=excluded.value, revision=excluded.revision
                """;
            up2.Parameters.AddWithValue("$a", accountId);
            up2.Parameters.AddWithValue("$v", value);
            up2.Parameters.AddWithValue("$rev", nextRev);
            up2.ExecuteNonQuery();
        }

        tx.Commit();
    }

    public void SetTutorialFlag(string dbPath, long roleId, int guideIndex, bool completed)
    {
        if (guideIndex < 0 || guideIndex > 100) throw new ArgumentException("guide_index 必须在 0..100 范围内");
        AutoBackupIfEnabled(dbPath, "tutorial");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        if (!tables.Contains("native_tutorials"))
            throw new InvalidOperationException("当前数据库 schema 不包含 native_tutorials（需要 schema >= 2）");

        using var tx = conn.BeginTransaction();
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = """
            INSERT INTO native_tutorials(role, guide_index, completed)
            VALUES($r, $g, $c)
            ON CONFLICT(role, guide_index) DO UPDATE SET completed=excluded.completed
            """;
        cmd.Parameters.AddWithValue("$r", roleId);
        cmd.Parameters.AddWithValue("$g", guideIndex);
        cmd.Parameters.AddWithValue("$c", completed ? 1 : 0);
        cmd.ExecuteNonQuery();
        tx.Commit();
    }

    public void UpdateVitals(string dbPath, long roleId, long hp, long hpMax, long mp, long mpMax)
    {
        if (hpMax <= 0 || mpMax <= 0 || hp < 0 || hp > hpMax || mp < 0 || mp > mpMax)
            throw new ArgumentException("HP/MP 数值非法");

        AutoBackupIfEnabled(dbPath, "vitals");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        if (!tables.Contains("native_vitals"))
            throw new InvalidOperationException("当前数据库 schema 不包含 native_vitals（需要 schema >= 8）");

        var nowMs = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        using var tx = conn.BeginTransaction();
        using var cmd = conn.CreateCommand();
        cmd.Transaction = tx;
        cmd.CommandText = """
            INSERT INTO native_vitals(role, hp, hp_max, mp, mp_max, ruleset, revision, last_utc_ms)
            VALUES($r, $hp, $hpm, $mp, $mpm, 'gm_launcher', 1, $now)
            ON CONFLICT(role) DO UPDATE SET
                hp=excluded.hp,
                hp_max=excluded.hp_max,
                mp=excluded.mp,
                mp_max=excluded.mp_max,
                revision=native_vitals.revision + 1,
                last_utc_ms=MAX(native_vitals.last_utc_ms, excluded.last_utc_ms)
            """;
        cmd.Parameters.AddWithValue("$r", roleId);
        cmd.Parameters.AddWithValue("$hp", hp);
        cmd.Parameters.AddWithValue("$hpm", hpMax);
        cmd.Parameters.AddWithValue("$mp", mp);
        cmd.Parameters.AddWithValue("$mpm", mpMax);
        cmd.Parameters.AddWithValue("$now", nowMs);
        cmd.ExecuteNonQuery();
        tx.Commit();
    }

    public void UpdateCharacterProfile(
        string dbPath, long roleId, int job, int adv, int awakening,
        int level, long exp, long gold, long cera, long fame,
        int fatigueUsed, int fatigueMax, int? sp = null, int? tp = null)
    {
        if (job is < 0 or > 17) throw new ArgumentException("职业编号必须在 0..17 范围内");
        if (adv is < 0 or > 5) throw new ArgumentException("转职分支必须在 0..5 范围内");
        if (awakening is < 0 or > 3) throw new ArgumentException("觉醒阶段必须在 0..3 范围内");
        if (level is < 1 or > 115) throw new ArgumentException("等级必须在 1..115 范围内");
        if (exp < 0) throw new ArgumentException("经验值不能为负数");
        if (gold is < 0 or > 4294967295L) throw new ArgumentException("金币范围必须为 0..4294967295");
        if (cera is < 0 or > 4294967295L) throw new ArgumentException("点券范围必须为 0..4294967295");
        if (fame is < 0 or > 4294967295L) throw new ArgumentException("名望范围必须为 0..4294967295");
        if (fatigueUsed is < 0 or > 65535 || fatigueMax is < 0 or > 65535) throw new ArgumentException("疲劳值范围必须为 0..65535");

        AutoBackupIfEnabled(dbPath, "profile");

        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        EnsureExtendedProfileTables(conn, tx);

        using (var chk = conn.CreateCommand())
        {
            chk.Transaction = tx;
            chk.CommandText = "SELECT 1 FROM characters WHERE id=$r";
            chk.Parameters.AddWithValue("$r", roleId);
            if (chk.ExecuteScalar() == null) throw new InvalidOperationException($"未找到角色 ID={roleId}");
        }

        int prevLevel = 1;
        bool hadPrevProfile = false;
        using (var pq = conn.CreateCommand())
        {
            pq.Transaction = tx;
            pq.CommandText = "SELECT level FROM native_character_profile WHERE role=$r";
            pq.Parameters.AddWithValue("$r", roleId);
            var pv = pq.ExecuteScalar();
            if (pv is not null and not DBNull)
            {
                hadPrevProfile = true;
                prevLevel = Math.Clamp(Convert.ToInt32(pv), 1, 115);
            }
        }
        long syncedExp = ClampExpForLevel(level, exp);

        int growType = adv == 0 ? 0 : adv + (awakening * 16);
        bool hasFatigueDay = TableHasColumn(conn, "native_character_profile", "fatigue_reset_day", tx);
        bool hasMaxFame = TableHasColumn(conn, "native_character_profile", "max_fame", tx);
        long fatigueDay = (DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 8 * 3600 - 6 * 3600) / 86400;
        using (var cmd = conn.CreateCommand())
        {
            cmd.Transaction = tx;
            string maxFameCol = hasMaxFame ? ", max_fame" : "";
            string maxFameVal = hasMaxFame ? ", $fame" : "";
            string maxFameUpd = hasMaxFame ? ",\n                        max_fame=MAX(COALESCE(native_character_profile.max_fame, 0), excluded.fame)" : "";
            string fdayCol = hasFatigueDay ? ", fatigue_reset_day" : "";
            string fdayVal = hasFatigueDay ? ", $fday" : "";
            string fdayUpd = hasFatigueDay ? ",\n                        fatigue_reset_day=excluded.fatigue_reset_day" : "";
            cmd.CommandText = $"""
                INSERT INTO native_character_profile(role, job, grow_type, level, exp, gold, cera, fame, fatigue_used, fatigue_max, active_skill_tree{fdayCol}{maxFameCol})
                VALUES($r, $job, $gt, $lv, $exp, $gold, $cera, $fame, $fu, $fm, 0{fdayVal}{maxFameVal})
                ON CONFLICT(role) DO UPDATE SET
                    job=excluded.job,
                    grow_type=excluded.grow_type,
                    level=excluded.level,
                    exp=excluded.exp,
                    gold=excluded.gold,
                    cera=excluded.cera,
                    fame=excluded.fame,
                    fatigue_used=excluded.fatigue_used,
                    fatigue_max=excluded.fatigue_max{fdayUpd}{maxFameUpd}
                """;
            cmd.Parameters.AddWithValue("$r", roleId);
            cmd.Parameters.AddWithValue("$job", job);
            cmd.Parameters.AddWithValue("$gt", growType);
            cmd.Parameters.AddWithValue("$lv", level);
            cmd.Parameters.AddWithValue("$exp", syncedExp);
            cmd.Parameters.AddWithValue("$gold", gold);
            cmd.Parameters.AddWithValue("$cera", cera);
            cmd.Parameters.AddWithValue("$fame", fame);
            cmd.Parameters.AddWithValue("$fu", fatigueUsed);
            cmd.Parameters.AddWithValue("$fm", fatigueMax);
            if (hasFatigueDay) cmd.Parameters.AddWithValue("$fday", fatigueDay);
            cmd.ExecuteNonQuery();
        }
        SyncGuildMemberLevel(conn, tx, roleId, level, job);

        using (var spCmd = conn.CreateCommand())
        {
            spCmd.Transaction = tx;
            spCmd.CommandText = """
                INSERT INTO native_skill_profiles(role, job, adv, awakening)
                VALUES($r, $job, $adv, $awak)
                ON CONFLICT(role) DO UPDATE SET job=excluded.job, adv=excluded.adv, awakening=excluded.awakening
                """;
            spCmd.Parameters.AddWithValue("$r", roleId);
            spCmd.Parameters.AddWithValue("$job", job);
            spCmd.Parameters.AddWithValue("$adv", adv);
            spCmd.Parameters.AddWithValue("$awak", awakening);
            spCmd.ExecuteNonQuery();
        }

        if (sp.HasValue || tp.HasValue)
        {
            int sv = Math.Clamp(sp ?? 0, 0, 65535);
            int tv = Math.Clamp(tp ?? 0, 0, 65535);
            for (int bank = 0; bank <= 1; bank++)
            {
                using var tCmd = conn.CreateCommand();
                tCmd.Transaction = tx;
                tCmd.CommandText = """
                    INSERT INTO native_skill_trees(role, bank, sp, tp, revision)
                    VALUES($r, $b, $sp, $tp, 1)
                    ON CONFLICT(role, bank) DO UPDATE SET
                        sp = CASE WHEN $hasSp = 1 THEN excluded.sp ELSE native_skill_trees.sp END,
                        tp = CASE WHEN $hasTp = 1 THEN excluded.tp ELSE native_skill_trees.tp END,
                        revision = native_skill_trees.revision + 1
                    """;
                tCmd.Parameters.AddWithValue("$r", roleId);
                tCmd.Parameters.AddWithValue("$b", bank);
                tCmd.Parameters.AddWithValue("$sp", sv);
                tCmd.Parameters.AddWithValue("$tp", tv);
                tCmd.Parameters.AddWithValue("$hasSp", sp.HasValue ? 1 : 0);
                tCmd.Parameters.AddWithValue("$hasTp", tp.HasValue ? 1 : 0);
                tCmd.ExecuteNonQuery();
            }
        }
        else if (hadPrevProfile && level != prevLevel)
        {
            int targetSp = CumulativeSpForLevel(level);
            using var chkSp = conn.CreateCommand();
            chkSp.Transaction = tx;
            chkSp.CommandText = "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='native_skill_trees'";
            if (Convert.ToInt64(chkSp.ExecuteScalar() ?? 0) > 0)
            {
                using var uSp = conn.CreateCommand();
                uSp.Transaction = tx;
                uSp.CommandText = """
                    UPDATE native_skill_trees
                    SET sp = CASE
                        WHEN $newLv > $oldLv THEN MIN(65535, sp + $delta)
                        ELSE MIN(sp, $capSp)
                    END,
                    revision = revision + 1
                    WHERE role=$r
                    """;
                uSp.Parameters.AddWithValue("$newLv", level);
                uSp.Parameters.AddWithValue("$oldLv", prevLevel);
                uSp.Parameters.AddWithValue("$delta", Math.Max(0, CumulativeSpForLevel(level) - CumulativeSpForLevel(prevLevel)));
                uSp.Parameters.AddWithValue("$capSp", targetSp);
                uSp.Parameters.AddWithValue("$r", roleId);
                uSp.ExecuteNonQuery();
            }
        }

        tx.Commit();
    }

    public void UpdateCharacterStats(string dbPath, long roleId, GmCharacterStats s, bool syncVitals = true)
    {
        if (s.HpMax is < 1 or > 99999999 || s.MpMax is < 1 or > 99999999)
            throw new ArgumentException("HP/MP 上限范围必须为 1..99999999");
        if (s.Str is < 0 or > 65535 || s.Intl is < 0 or > 65535 || s.Vit is < 0 or > 65535 || s.Spr is < 0 or > 65535)
            throw new ArgumentException("四维属性范围必须为 0..65535");
        if (s.MoveSpeed is < 0 or > 100000 || s.AttackSpeed is < 0 or > 65535 || s.CastSpeed is < 0 or > 65535)
            throw new ArgumentException("三速数值越界");
        if (s.ElemFire is < -30000 or > 30000 || s.ElemWater is < -30000 or > 30000 ||
            s.ElemLight is < -30000 or > 30000 || s.ElemDark is < -30000 or > 30000)
            throw new ArgumentException("属强数值范围必须为 -30000..30000");

        AutoBackupIfEnabled(dbPath, "stats");

        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        using var tx = conn.BeginTransaction();
        EnsureExtendedProfileTables(conn, tx);

        using (var chk = conn.CreateCommand())
        {
            chk.Transaction = tx;
            chk.CommandText = "SELECT 1 FROM characters WHERE id=$r";
            chk.Parameters.AddWithValue("$r", roleId);
            if (chk.ExecuteScalar() == null) throw new InvalidOperationException($"未找到角色 ID={roleId}");
        }

        using (var cmd = conn.CreateCommand())
        {
            cmd.Transaction = tx;
            cmd.CommandText = """
                INSERT INTO native_character_stats(
                    role, enabled, hp_max, mp_max, str, intl, vit, spr,
                    elem_fire, elem_water, elem_light, elem_dark,
                    move_speed, attack_speed, cast_speed, hit_recovery, jump_power, inventory_limit
                ) VALUES(
                    $r, $en, $hp, $mp, $str, $intl, $vit, $spr,
                    $ef, $ew, $el, $ed,
                    $ms, $as, $cs, $hr, $jp, $inv
                )
                ON CONFLICT(role) DO UPDATE SET
                    enabled=excluded.enabled, hp_max=excluded.hp_max, mp_max=excluded.mp_max,
                    str=excluded.str, intl=excluded.intl, vit=excluded.vit, spr=excluded.spr,
                    elem_fire=excluded.elem_fire, elem_water=excluded.elem_water,
                    elem_light=excluded.elem_light, elem_dark=excluded.elem_dark,
                    move_speed=excluded.move_speed, attack_speed=excluded.attack_speed, cast_speed=excluded.cast_speed,
                    hit_recovery=excluded.hit_recovery, jump_power=excluded.jump_power,
                    inventory_limit=excluded.inventory_limit
                """;
            cmd.Parameters.AddWithValue("$r", roleId);
            cmd.Parameters.AddWithValue("$en", s.Enabled ? 1 : 0);
            cmd.Parameters.AddWithValue("$hp", s.HpMax);
            cmd.Parameters.AddWithValue("$mp", s.MpMax);
            cmd.Parameters.AddWithValue("$str", s.Str);
            cmd.Parameters.AddWithValue("$intl", s.Intl);
            cmd.Parameters.AddWithValue("$vit", s.Vit);
            cmd.Parameters.AddWithValue("$spr", s.Spr);
            cmd.Parameters.AddWithValue("$ef", s.ElemFire);
            cmd.Parameters.AddWithValue("$ew", s.ElemWater);
            cmd.Parameters.AddWithValue("$el", s.ElemLight);
            cmd.Parameters.AddWithValue("$ed", s.ElemDark);
            cmd.Parameters.AddWithValue("$ms", s.MoveSpeed);
            cmd.Parameters.AddWithValue("$as", s.AttackSpeed);
            cmd.Parameters.AddWithValue("$cs", s.CastSpeed);
            cmd.Parameters.AddWithValue("$hr", Math.Clamp(s.HitRecovery, 0, 30000));
            cmd.Parameters.AddWithValue("$jp", Math.Clamp(s.JumpPower, 0, 30000));
            cmd.Parameters.AddWithValue("$inv", Math.Clamp(s.InventoryLimit, 0, 999999999));
            cmd.ExecuteNonQuery();
        }

        if (syncVitals && tables.Contains("native_vitals"))
        {
            var nowMs = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
            using var vCmd = conn.CreateCommand();
            vCmd.Transaction = tx;
            vCmd.CommandText = """
                INSERT INTO native_vitals(role, hp, hp_max, mp, mp_max, ruleset, revision, last_utc_ms)
                VALUES($r, $hp, $hp, $mp, $mp, 'gm_launcher', 1, $now)
                ON CONFLICT(role) DO UPDATE SET
                    hp=excluded.hp, hp_max=excluded.hp_max,
                    mp=excluded.mp, mp_max=excluded.mp_max,
                    revision=native_vitals.revision + 1,
                    last_utc_ms=MAX(native_vitals.last_utc_ms, excluded.last_utc_ms)
                """;
            vCmd.Parameters.AddWithValue("$r", roleId);
            vCmd.Parameters.AddWithValue("$hp", s.HpMax);
            vCmd.Parameters.AddWithValue("$mp", s.MpMax);
            vCmd.Parameters.AddWithValue("$now", nowMs);
            vCmd.ExecuteNonQuery();
        }

        tx.Commit();
    }

    public void SetQuestStatus(string dbPath, long roleId, int questId, string status, long progress = 1, bool grantRewards = false)
    {
        if (questId is < 1 or > 65534) throw new ArgumentException("任务 ID 必须在 1..65534 范围内");
        status = (status ?? "").Trim().ToLowerInvariant();
        if (status is not ("active" or "completed" or "reset"))
            throw new ArgumentException("任务状态必须为 active / completed / reset");

        AutoBackupIfEnabled(dbPath, "quest");

        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        EnsureExtendedProfileTables(conn, tx);

        if (status == "reset")
        {
            using var del = conn.CreateCommand();
            del.Transaction = tx;
            del.CommandText = "DELETE FROM native_quests WHERE role=$r AND quest_id=$q";
            del.Parameters.AddWithValue("$r", roleId);
            del.Parameters.AddWithValue("$q", questId);
            del.ExecuteNonQuery();
            tx.Commit();
            return;
        }

        bool wasCompleted = false;
        using (var chk = conn.CreateCommand())
        {
            chk.Transaction = tx;
            chk.CommandText = "SELECT status FROM native_quests WHERE role=$r AND quest_id=$q";
            chk.Parameters.AddWithValue("$r", roleId);
            chk.Parameters.AddWithValue("$q", questId);
            wasCompleted = string.Equals(Convert.ToString(chk.ExecuteScalar()), "completed", StringComparison.OrdinalIgnoreCase);
        }

        var nowMs = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        using (var up = conn.CreateCommand())
        {
            up.Transaction = tx;
            up.CommandText = """
                INSERT INTO native_quests(role, quest_id, status, progress, updated_utc_ms)
                VALUES($r, $q, $s, $p, $t)
                ON CONFLICT(role, quest_id) DO UPDATE SET
                    status=excluded.status,
                    progress=excluded.progress,
                    updated_utc_ms=excluded.updated_utc_ms
                """;
            up.Parameters.AddWithValue("$r", roleId);
            up.Parameters.AddWithValue("$q", questId);
            up.Parameters.AddWithValue("$s", status);
            up.Parameters.AddWithValue("$p", status == "completed" ? Math.Max(1, progress) : Math.Max(0, progress));
            up.Parameters.AddWithValue("$t", nowMs);
            up.ExecuteNonQuery();
        }

        if (status == "completed" && grantRewards && !wasCompleted)
        {
            var bq = BuiltInQuests.FirstOrDefault(x => x.QuestId == questId);
            if (bq.QuestId == questId)
            {
                int curLv = 1, curJob = 0;
                long curExp = 0;
                using (var pq = conn.CreateCommand())
                {
                    pq.Transaction = tx;
                    pq.CommandText = "SELECT level, exp, job FROM native_character_profile WHERE role=$r";
                    pq.Parameters.AddWithValue("$r", roleId);
                    using var pr = pq.ExecuteReader();
                    if (pr.Read())
                    {
                        curLv = Math.Clamp(pr.GetInt32(0), 1, 115);
                        curExp = Math.Max(0L, pr.GetInt64(1));
                        curJob = Math.Max(0, pr.GetInt32(2));
                    }
                }
                long baseExp = Math.Max(curExp, MinExpForLevel(curLv));
                long newExp = curLv >= 115 ? MaxExp115 : Math.Min(MaxExp115, baseExp + bq.ExpReward);
                int newLv = Math.Max(curLv, LevelForExp(newExp));
                using var rCmd = conn.CreateCommand();
                rCmd.Transaction = tx;
                rCmd.CommandText = """
                    INSERT INTO native_character_profile(role, level, exp, gold)
                    VALUES($r, $lv, $exp, 100000 + $gold)
                    ON CONFLICT(role) DO UPDATE SET
                        level = excluded.level,
                        exp = excluded.exp,
                        gold = MIN(4294967295, native_character_profile.gold + $gold)
                    """;
                rCmd.Parameters.AddWithValue("$r", roleId);
                rCmd.Parameters.AddWithValue("$lv", newLv);
                rCmd.Parameters.AddWithValue("$exp", newExp);
                rCmd.Parameters.AddWithValue("$gold", bq.GoldReward);
                rCmd.ExecuteNonQuery();
                if (newLv != curLv) SyncGuildMemberLevel(conn, tx, roleId, newLv, curJob);
            }
        }

        tx.Commit();
    }

    public int CompleteAllQuests(string dbPath, long roleId, bool includeCatalog = true, bool grantRewards = false)
    {
        AutoBackupIfEnabled(dbPath, "quest_all");

        using var conn = OpenConnection(dbPath, readOnly: false);
        using var tx = conn.BeginTransaction();
        EnsureExtendedProfileTables(conn, tx);

        var toComplete = new HashSet<int>();
        var alreadyCompleted = new HashSet<int>();
        using (var q = conn.CreateCommand())
        {
            q.Transaction = tx;
            q.CommandText = "SELECT quest_id, status FROM native_quests WHERE role=$r";
            q.Parameters.AddWithValue("$r", roleId);
            using var r = q.ExecuteReader();
            while (r.Read())
            {
                int qid = r.GetInt32(0);
                if (string.Equals(r.GetString(1), "completed", StringComparison.OrdinalIgnoreCase))
                    alreadyCompleted.Add(qid);
                else
                    toComplete.Add(qid);
            }
        }

        if (includeCatalog)
        {
            foreach (var bq in BuiltInQuests)
            {
                if (!alreadyCompleted.Contains(bq.QuestId))
                    toComplete.Add(bq.QuestId);
            }
        }

        var nowMs = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        long addExp = 0, addGold = 0;
        foreach (var qid in toComplete)
        {
            using var up = conn.CreateCommand();
            up.Transaction = tx;
            up.CommandText = """
                INSERT INTO native_quests(role, quest_id, status, progress, updated_utc_ms)
                VALUES($r, $q, 'completed', 1, $t)
                ON CONFLICT(role, quest_id) DO UPDATE SET status='completed', progress=1, updated_utc_ms=excluded.updated_utc_ms
                """;
            up.Parameters.AddWithValue("$r", roleId);
            up.Parameters.AddWithValue("$q", qid);
            up.Parameters.AddWithValue("$t", nowMs);
            up.ExecuteNonQuery();

            if (grantRewards && !alreadyCompleted.Contains(qid))
            {
                var bq = BuiltInQuests.FirstOrDefault(x => x.QuestId == qid);
                if (bq.QuestId == qid)
                {
                    addExp += bq.ExpReward;
                    addGold += bq.GoldReward;
                }
            }
        }

        if (grantRewards && (addExp > 0 || addGold > 0))
        {
            int curLv = 1, curJob = 0;
            long curExp = 0;
            using (var pq = conn.CreateCommand())
            {
                pq.Transaction = tx;
                pq.CommandText = "SELECT level, exp, job FROM native_character_profile WHERE role=$r";
                pq.Parameters.AddWithValue("$r", roleId);
                using var pr = pq.ExecuteReader();
                if (pr.Read())
                {
                    curLv = Math.Clamp(pr.GetInt32(0), 1, 115);
                    curExp = Math.Max(0L, pr.GetInt64(1));
                    curJob = Math.Max(0, pr.GetInt32(2));
                }
            }
            long baseExp = Math.Max(curExp, MinExpForLevel(curLv));
            long newExp = curLv >= 115 ? MaxExp115 : Math.Min(MaxExp115, baseExp + addExp);
            int newLv = Math.Max(curLv, LevelForExp(newExp));
            using var rCmd = conn.CreateCommand();
            rCmd.Transaction = tx;
            rCmd.CommandText = """
                INSERT INTO native_character_profile(role, level, exp, gold)
                VALUES($r, $lv, $exp, 100000 + $gold)
                ON CONFLICT(role) DO UPDATE SET
                    level = excluded.level,
                    exp = excluded.exp,
                    gold = MIN(4294967295, native_character_profile.gold + $gold)
                """;
            rCmd.Parameters.AddWithValue("$r", roleId);
            rCmd.Parameters.AddWithValue("$lv", newLv);
            rCmd.Parameters.AddWithValue("$exp", newExp);
            rCmd.Parameters.AddWithValue("$gold", addGold);
            rCmd.ExecuteNonQuery();
            if (newLv != curLv) SyncGuildMemberLevel(conn, tx, roleId, newLv, curJob);
        }

        tx.Commit();
        return toComplete.Count;
    }

    public void CompleteAllTutorials(string dbPath, long roleId)
    {
        AutoBackupIfEnabled(dbPath, "tut_all");
        using var conn = OpenConnection(dbPath, readOnly: false);
        var tables = GetTables(conn);
        if (!tables.Contains("native_tutorials"))
            throw new InvalidOperationException("当前数据库 schema 不包含 native_tutorials（需要 schema >= 2）");

        int[] guides = [1, 2, 3, 4, 5, 10, 20, 30, 31, 36];
        using var tx = conn.BeginTransaction();
        foreach (var g in guides)
        {
            using var cmd = conn.CreateCommand();
            cmd.Transaction = tx;
            cmd.CommandText = """
                INSERT INTO native_tutorials(role, guide_index, completed)
                VALUES($r, $g, 1)
                ON CONFLICT(role, guide_index) DO UPDATE SET completed=1
                """;
            cmd.Parameters.AddWithValue("$r", roleId);
            cmd.Parameters.AddWithValue("$g", g);
            cmd.ExecuteNonQuery();
        }
        tx.Commit();
    }
}
