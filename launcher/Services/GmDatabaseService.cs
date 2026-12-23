using System.Security.Cryptography;
using System.Text;
using Microsoft.Data.Sqlite;
using DFO115USLauncher.Models;

namespace DFO115USLauncher.Services;

public sealed class GmDatabaseService
{
    public const int ExpectedAppId = 0x44463135; // 'DF15' = 1145450805
    public const int DefaultPbkdf2Rounds = 600000;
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
        using var fs = File.OpenRead(path);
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
            Pooling = false
        }.ToString();
        var conn = new SqliteConnection(cs);
        conn.Open();
        using var cmd = conn.CreateCommand();
        cmd.CommandText = "PRAGMA busy_timeout=3000; PRAGMA foreign_keys=ON;";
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

    public void RestoreBackup(string backupPath, string targetDbPath)
    {
        if (!File.Exists(backupPath))
            throw new FileNotFoundException("备份文件不存在", backupPath);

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
}
