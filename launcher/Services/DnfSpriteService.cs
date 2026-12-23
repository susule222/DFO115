using System.Drawing;
using System.Drawing.Imaging;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using DFO115USLauncher.Models;

namespace DFO115USLauncher.Services;

/// <summary>
/// Pure C# read-only DNF NPK + IMG (v2 / v4 / v5 incl. DDS DXT1/3/5 & rotate / v6 multi-palette)
/// decoder and multi-layer avatar compositor with Z-Order rendering and bounded LRU caches.
/// </summary>
public sealed class DnfSpriteService
{
    private const int FMT_ARGB1555 = 14;
    private const int FMT_ARGB4444 = 15;
    private const int FMT_ARGB8888 = 16;
    private const int FMT_LINK = 17;
    private const int FMT_DXT1 = 18;
    private const int FMT_DXT3 = 19;
    private const int FMT_DXT5 = 20;

    private const int COMP_NONE = 5;
    private const int COMP_ZLIB = 6;
    private const int COMP_DDS = 7;

    private const int CanvasSize = 240;
    private const int MaxPngCacheEntries = 420;
    private const int MaxDecodedImgEntries = 64;

    private static readonly byte[] NpkXorKey = BuildNpkXorKey();
    private static readonly byte[] NpkMagic = "NeoplePack_Bill\0"u8.ToArray();
    private static readonly byte[] ImgMagic = "Neople Img File\0"u8.ToArray();
    private static readonly Encoding Cp949;

    static DnfSpriteService()
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        Cp949 = Encoding.GetEncoding(949);
    }

    public sealed record JobDef(string Id, string DisplayName, string NpkJob, string EquipFolder, string Prefix, string DefaultSkinCode);

    public static readonly JobDef[] AllJobs =
    [
        new("swordman", "男鬼剑士", "swordman", "equipment", "sm", "0000"),
        new("atswordman", "女鬼剑士", "swordman", "atequipment", "sg", "0000"),
        new("fighter", "女格斗家", "fighter", "equipment", "ft", "0000"),
        new("atfighter", "男格斗家", "fighter", "atequipment", "fm", "0000"),
        new("gunner", "男神枪手", "gunner", "equipment", "gn", "0000"),
        new("atgunner", "女神枪手", "gunner", "atequipment", "gg", "0000"),
        new("mage", "女魔法师", "mage", "equipment", "mg", "0000"),
        new("atmage", "男魔法师", "mage", "atequipment", "mm", "0000"),
        new("priest", "男圣职者", "priest", "equipment", "pr", "0000"),
        new("atpriest", "女圣职者", "priest", "atequipment", "pg", "0000"),
        new("thief", "暗夜使者", "thief", "equipment", "th", "0000"),
        new("knight", "守护者", "knight", "equipment", "kn", "0000"),
        new("demoniclancer", "魔枪士", "demoniclancer", "equipment", "dl", "0000"),
        new("gunblader", "枪剑士", "gunblader", "equipment", "gb", "0000"),
        new("archer", "弓箭手", "archer", "equipment", "ac", "0000"),
        new("imperialknight", "帝国骑士", "imperialknight", "equipment", "ik", "0000")
    ];

    public static readonly string[] AllSlots = ["skin", "hair", "cap", "face", "neck", "coat", "pants", "belt", "shoes", "weapon", "aura"];

    public static readonly Dictionary<string, string> SlotLabels = new(StringComparer.OrdinalIgnoreCase)
    {
        ["skin"] = "皮肤",
        ["hair"] = "头发",
        ["cap"] = "帽子",
        ["face"] = "脸部",
        ["neck"] = "胸部",
        ["coat"] = "上衣",
        ["pants"] = "下装",
        ["belt"] = "腰部",
        ["shoes"] = "鞋子",
        ["weapon"] = "武器装扮",
        ["aura"] = "光环"
    };

    private static readonly Dictionary<string, JobDef> JobMap = AllJobs.ToDictionary(j => j.Id, StringComparer.OrdinalIgnoreCase);

    private sealed record NpkEntry(string Name, uint Offset, uint Size);

    private sealed class CachedNpk
    {
        public string FilePath = "";
        public DateTime LastWriteUtc;
        public List<NpkEntry> Entries = new();
        public Dictionary<string, NpkEntry> ByName = new(StringComparer.OrdinalIgnoreCase);
        public Dictionary<string, List<AvatarPartInfo>> PartGroups = new(StringComparer.OrdinalIgnoreCase);
        public Dictionary<string, Dictionary<string, List<(string Layer, string EntryName)>>> PartLayerEntries = new(StringComparer.OrdinalIgnoreCase);
    }

    private sealed class DdsEntry
    {
        public int Fmt;
        public int CompLen;
        public int RawLen;
        public int W;
        public int H;
        public byte[] Blob = [];
    }

    private sealed class FrameEntry
    {
        public int Kind;
        public int Comp;
        public int LinkTo = -1;
        public int W;
        public int H;
        public int DataLen;
        public int X;
        public int Y;
        public int MaxW;
        public int MaxH;
        public byte[] RawBlob = [];
        public int DdsIdx;
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
        public int RotateFlag;

        public bool IsLink => Kind == FMT_LINK;
        public bool IsDds => Kind != FMT_LINK && Comp == COMP_DDS;
        public bool IsRaw => Kind != FMT_LINK && (Comp == COMP_NONE || Comp == COMP_ZLIB);
    }

    private sealed class DecodedImg
    {
        public int Version;
        public List<byte[]> Palettes = new();
        public List<DdsEntry> DdsEntries = new();
        public List<FrameEntry> Frames = new();
        public Dictionary<int, RgbaBuffer> DdsCache = new();
        public object Sync = new();

        public int ResolveIndex(int index)
        {
            if (Frames.Count == 0) return -1;
            int cur = Math.Clamp(index, 0, Frames.Count - 1);
            var seen = new HashSet<int>();
            while (cur >= 0 && cur < Frames.Count && seen.Add(cur))
            {
                if (!Frames[cur].IsLink) return cur;
                cur = Frames[cur].LinkTo;
            }
            return -1;
        }
    }

    private sealed class RgbaBuffer
    {
        public int W;
        public int H;
        public byte[] Bgra; // premultiplied? No, straight BGRA8888

        public RgbaBuffer(int w, int h, byte[] bgra)
        {
            W = Math.Max(0, w);
            H = Math.Max(0, h);
            Bgra = bgra;
        }
    }

    private sealed class LruCache<TValue>
    {
        private readonly int _capacity;
        private readonly object _lock = new();
        private readonly Dictionary<string, LinkedListNode<(string Key, TValue Value)>> _map = new(StringComparer.Ordinal);
        private readonly LinkedList<(string Key, TValue Value)> _list = new();

        public LruCache(int capacity) => _capacity = capacity;

        public bool TryGet(string key, out TValue value)
        {
            lock (_lock)
            {
                if (_map.TryGetValue(key, out var node))
                {
                    _list.Remove(node);
                    _list.AddFirst(node);
                    value = node.Value.Value;
                    return true;
                }
            }
            value = default!;
            return false;
        }

        public void Set(string key, TValue value)
        {
            lock (_lock)
            {
                if (_map.TryGetValue(key, out var existing))
                {
                    existing.Value = (key, value);
                    _list.Remove(existing);
                    _list.AddFirst(existing);
                    return;
                }
                var node = _list.AddFirst((key, value));
                _map[key] = node;
                while (_list.Count > _capacity && _list.Last != null)
                {
                    var tail = _list.Last;
                    _list.RemoveLast();
                    _map.Remove(tail.Value.Key);
                }
            }
        }
    }

    private sealed record NpkIndexLoc(string NpkRelPath, uint Offset, uint Size);

    private readonly object _npkLock = new();
    private readonly Dictionary<string, CachedNpk> _npkCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, Dictionary<string, NpkIndexLoc>> _npkIndexCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, List<AvatarPartInfo>> _auraPartsCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, Dictionary<string, List<(string Kind, bool Additive, string NpkPath, NpkEntry Entry)>>> _auraEntriesCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, List<AvatarPartInfo>> _weaponPartsCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, Dictionary<string, List<(string Layer, string NpkPath, NpkEntry Entry)>>> _weaponEntriesCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, (int AnchorX, int AnchorY, int FrameCount)> _anchorCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly LruCache<DecodedImg> _imgCache = new(MaxDecodedImgEntries);
    private readonly LruCache<byte[]> _pngCache = new(MaxPngCacheEntries);
    private static readonly byte[] EmptyTransparentPng = CreateEmptyPng(1, 1);

    private Dictionary<string, NpkIndexLoc> GetOrLoadNpkIndex(string clientDir)
    {
        lock (_npkLock)
        {
            if (_npkIndexCache.TryGetValue(clientDir, out var hit)) return hit;
        }

        var map = new Dictionary<string, NpkIndexLoc>(StringComparer.OrdinalIgnoreCase);
        var idxPath = Path.Combine(clientDir, "ImagePacks2", "NpkIndex.etc");
        if (File.Exists(idxPath))
        {
            try
            {
                var raw = File.ReadAllBytes(idxPath);
                if (raw.Length > 8)
                {
                    uint compLen = BitConverter.ToUInt32(raw, 4);
                    if (8 + compLen <= raw.Length)
                    {
                        var enc = new byte[compLen];
                        Buffer.BlockCopy(raw, 8, enc, 0, (int)compLen);
                        var dec = ModManagerService.DecryptNpkIndexBytes(enc);
                        var plain = ZlibDecompress(dec);
                        int pos = 0;
                        while (pos + 8 <= plain.Length)
                        {
                            uint cnt = BitConverter.ToUInt32(plain, pos);
                            uint nlen = BitConverter.ToUInt32(plain, pos + 4);
                            pos += 8;
                            if (pos + nlen > plain.Length) break;
                            var relNpk = Encoding.Latin1.GetString(plain, pos, (int)nlen).Replace('/', Path.DirectorySeparatorChar);
                            pos += (int)nlen;
                            for (uint i = 0; i < cnt && pos + 4 <= plain.Length; i++)
                            {
                                uint ilen = BitConverter.ToUInt32(plain, pos);
                                pos += 4;
                                if (pos + ilen + 8 > plain.Length) break;
                                var imgName = Cp949.GetString(plain, pos, (int)ilen).ToLowerInvariant();
                                pos += (int)ilen;
                                uint off = BitConverter.ToUInt32(plain, pos);
                                uint sz = BitConverter.ToUInt32(plain, pos + 4);
                                pos += 8;
                                // Keep item icons, aura sprites, and character weapon sprites for instant lookup
                                if (imgName.StartsWith("sprite/item/", StringComparison.Ordinal) ||
                                    imgName.StartsWith("sprite/character/common/aura/", StringComparison.Ordinal) ||
                                    imgName.StartsWith("sprite/character/aura/", StringComparison.Ordinal) ||
                                    imgName.Contains("/weapon/", StringComparison.Ordinal))
                                {
                                    map.TryAdd(imgName, new NpkIndexLoc(relNpk, off, sz));
                                }
                            }
                        }
                    }
                }
            }
            catch { }
        }

        lock (_npkLock)
        {
            _npkIndexCache[clientDir] = map;
        }
        return map;
    }

    public byte[] RenderItemIconPng(string clientDir, string iconPath, int frameIdx = 0)
    {
        if (string.IsNullOrWhiteSpace(clientDir) || string.IsNullOrWhiteSpace(iconPath))
            return EmptyTransparentPng;

        var norm = iconPath.Trim().Replace('\\', '/').TrimStart('/').ToLowerInvariant();
        if (!norm.StartsWith("sprite/", StringComparison.Ordinal))
            norm = "sprite/" + norm;

        var cacheKey = $"icon|{clientDir}|{norm}|{frameIdx}";
        if (_pngCache.TryGet(cacheKey, out var cached)) return cached;

        try
        {
            var idx = GetOrLoadNpkIndex(clientDir);
            if (!idx.TryGetValue(norm, out var loc))
            {
                _pngCache.Set(cacheKey, EmptyTransparentPng);
                return EmptyTransparentPng;
            }

            var npkFull = Path.Combine(clientDir, loc.NpkRelPath);
            if (!File.Exists(npkFull)) return EmptyTransparentPng;

            var img = LoadDecodedImgDirect(npkFull, norm, loc.Offset, loc.Size);
            if (img == null || img.Frames.Count == 0) return EmptyTransparentPng;

            int resolved = img.ResolveIndex(Math.Max(0, frameIdx));
            if (resolved < 0) return EmptyTransparentPng;
            var f = img.Frames[resolved];
            var buf = DecodeFrameCropped(img, resolved, 0);
            if (buf == null || buf.W <= 0 || buf.H <= 0) return EmptyTransparentPng;

            // Composite onto frame canvas if small icon inside standard 28x28 slot
            byte[] png;
            if (f.MaxW is >= 16 and <= 64 && f.MaxH is >= 16 and <= 64 && (f.W != f.MaxW || f.H != f.MaxH))
            {
                var canvas = new byte[f.MaxW * f.MaxH * 4];
                AlphaBlit(canvas, f.MaxW, f.MaxH, buf, f.X, f.Y);
                png = EncodePng(canvas, f.MaxW, f.MaxH);
            }
            else
            {
                png = EncodePng(buf.Bgra, buf.W, buf.H);
            }

            _pngCache.Set(cacheKey, png);
            return png;
        }
        catch
        {
            return EmptyTransparentPng;
        }
    }

    private DecodedImg? LoadDecodedImgDirect(string npkFullPath, string entryKey, uint offset, uint size)
    {
        var key = $"{npkFullPath}|{entryKey}";
        if (_imgCache.TryGet(key, out var cached)) return cached;
        byte[] data;
        using (var fs = new FileStream(npkFullPath, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            if (offset + size > fs.Length) return null;
            fs.Position = offset;
            data = new byte[size];
            fs.ReadExactly(data);
        }
        var img = ParseImg(data);
        if (img != null) _imgCache.Set(key, img);
        return img;
    }

    private (List<AvatarPartInfo> Parts, Dictionary<string, List<(string Kind, bool Additive, string NpkPath, NpkEntry Entry)>> Entries) EnsureAuraIndex(string clientDir)
    {
        lock (_npkLock)
        {
            if (_auraPartsCache.TryGetValue(clientDir, out var p) && _auraEntriesCache.TryGetValue(clientDir, out var e))
                return (p, e);
        }

        var parts = new List<AvatarPartInfo>();
        var entryMap = new Dictionary<string, List<(string Kind, bool Additive, string NpkPath, NpkEntry Entry)>>(StringComparer.OrdinalIgnoreCase);
        var imgDir = Path.Combine(clientDir, "ImagePacks2");
        if (Directory.Exists(imgDir))
        {
            var auraSet = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var p in Directory.GetFiles(imgDir, "sprite_character_common_aura*.NPK", SearchOption.TopDirectoryOnly))
                auraSet.Add(p);
            foreach (var p in Directory.GetFiles(imgDir, "sprite_character_aura*.NPK", SearchOption.TopDirectoryOnly))
                auraSet.Add(p);
            var auraNpks = auraSet.OrderBy(Path.GetFileName, StringComparer.OrdinalIgnoreCase);
            var rx = new Regex(@"^(.+?)_(front|back)(?:_(dodge|normal|effect|eff|\d+))?\.img$", RegexOptions.IgnoreCase);
            foreach (var npkPath in auraNpks)
            {
                try
                {
                    foreach (var rec in ReadNpkRecords(npkPath))
                    {
                        var leaf = rec.Name;
                        int sl = leaf.LastIndexOf('/');
                        if (sl >= 0) leaf = leaf[(sl + 1)..];
                        if (!leaf.EndsWith(".img", StringComparison.OrdinalIgnoreCase)) continue;
                        var m = rx.Match(leaf);
                        string baseKey;
                        string kind;
                        bool additive;
                        if (m.Success)
                        {
                            baseKey = m.Groups[1].Value.ToLowerInvariant();
                            kind = m.Groups[2].Value.ToLowerInvariant();
                            additive = leaf.Contains("dodge", StringComparison.OrdinalIgnoreCase);
                        }
                        else
                        {
                            baseKey = Path.GetFileNameWithoutExtension(leaf).ToLowerInvariant();
                            kind = leaf.Contains("back", StringComparison.OrdinalIgnoreCase) ? "back" : "front";
                            additive = leaf.Contains("dodge", StringComparison.OrdinalIgnoreCase);
                        }

                        if (!entryMap.TryGetValue(baseKey, out var list))
                        {
                            list = new List<(string, bool, string, NpkEntry)>();
                            entryMap[baseKey] = list;
                        }
                        list.Add((kind, additive, npkPath, rec));
                    }
                }
                catch { }
            }

            foreach (var (k, list) in entryMap.OrderBy(x => x.Key, StringComparer.Ordinal))
            {
                parts.Add(new AvatarPartInfo
                {
                    Code = k,
                    DisplayName = $"光环 · {k}",
                    Slot = "aura",
                    PaletteCount = 1,
                    LayerCount = list.Count,
                    Layers = list.Select(x => x.Kind).Distinct().ToList()
                });
            }
        }

        lock (_npkLock)
        {
            _auraPartsCache[clientDir] = parts;
            _auraEntriesCache[clientDir] = entryMap;
        }
        return (parts, entryMap);
    }

    private List<(string Kind, bool Additive, string NpkPath, NpkEntry Entry)>? ResolveAuraEntries(string clientDir, string rawCode)
    {
        if (string.IsNullOrWhiteSpace(rawCode)) return null;
        var (_, entryMap) = EnsureAuraIndex(clientDir);
        var trimmed = rawCode.Trim();
        if (entryMap.TryGetValue(trimmed, out var exact) && exact.Count > 0) return exact;

        var norm = trimmed.ToLowerInvariant().Trim('_', ' ');
        if (norm.Length == 0) return null;
        if (entryMap.TryGetValue(norm, out var exactNorm) && exactNorm.Count > 0) return exactNorm;

        // Fuzzy match: suffix match > contains match > key contained in norm (length >= 4)
        string? bestKey = null;
        int bestScore = int.MaxValue;
        foreach (var k in entryMap.Keys)
        {
            var kl = k.ToLowerInvariant();
            int score;
            if (kl.EndsWith("_" + norm, StringComparison.Ordinal)) score = 1000 + kl.Length;
            else if (kl.Contains(norm, StringComparison.Ordinal)) score = 2000 + kl.Length;
            else if (kl.Length >= 4 && norm.Contains(kl, StringComparison.Ordinal)) score = 3000 - kl.Length;
            else continue;

            if (score < bestScore)
            {
                bestScore = score;
                bestKey = k;
            }
        }
        return bestKey != null && entryMap.TryGetValue(bestKey, out var fuzzy) && fuzzy.Count > 0 ? fuzzy : null;
    }

    private static readonly Dictionary<string, string[]> WeaponTypeAliases = new(StringComparer.OrdinalIgnoreCase)
    {
        ["hsword"] = ["lswd"],
        ["ssword"] = ["sswd"],
        ["beamsword"] = ["beamswd"],
        ["lkatana"] = ["lkatana", "katana"],
        ["automatic"] = ["auto"],
        ["autogun"] = ["auto"],
        ["hcannon"] = ["hcan"],
        ["handcannon"] = ["hcan"],
        ["handcanon"] = ["hcan"],
        ["revolver"] = ["rev"],
        ["bglove"] = ["boxglove", "glove", "arm"],
        ["boxglove"] = ["boxglove", "glove", "arm"],
        ["glove"] = ["glove", "boxglove", "knuckle", "arm"],
        ["knuckle"] = ["knuckle", "glove", "arm"],
        ["gauntlet"] = ["gauntlet", "arm"],
        ["claw"] = ["claw", "boneclaw", "arm"],
        ["twinsword"] = ["twinswd"],
        ["chakram"] = ["chakraweapon"],
        ["battleaxe"] = ["axe"],
        ["coreblade"] = ["coreswd"]
    };

    private static readonly string[] WeaponJobPrefixes =
    [
        "at_", "sg_", "sm_", "ac_", "ik_", "fm_", "ft_", "gn_", "gg_",
        "mg_", "mm_", "pr_", "pg_", "th_", "kn_", "dl_", "gb_"
    ];

    private (List<AvatarPartInfo> Parts, Dictionary<string, List<(string Layer, string NpkPath, NpkEntry Entry)>> Entries) EnsureWeaponIndex(string clientDir, JobDef job)
    {
        var cacheKey = $"{clientDir}|{job.Id}";
        lock (_npkLock)
        {
            if (_weaponPartsCache.TryGetValue(cacheKey, out var p) && _weaponEntriesCache.TryGetValue(cacheKey, out var e))
                return (p, e);
        }

        var parts = new List<AvatarPartInfo>();
        var entryMap = new Dictionary<string, List<(string Layer, string NpkPath, NpkEntry Entry)>>(StringComparer.OrdinalIgnoreCase);
        var mergedByKey = new Dictionary<string, Dictionary<string, (bool Tagged, string Layer, string NpkPath, NpkEntry Entry)>>(StringComparer.OrdinalIgnoreCase);
        var imgDir = Path.Combine(clientDir, "ImagePacks2");
        if (Directory.Exists(imgDir))
        {
            var pattern = $"sprite_character_{job.NpkJob}_{job.EquipFolder}_weapon_*.NPK";
            var npks = Directory.GetFiles(imgDir, pattern, SearchOption.TopDirectoryOnly)
                .OrderBy(Path.GetFileName, StringComparer.OrdinalIgnoreCase);
            var rx = new Regex(@"^(\([^)]*\))?(?<pfx>[a-z][a-z0-9_]*?)(?<digits>\d{4,})(?<layer>[a-z]\d*)?\.img$", RegexOptions.IgnoreCase);

            foreach (var npkPath in npks)
            {
                var fn = Path.GetFileNameWithoutExtension(npkPath);
                var wType = fn[(fn.LastIndexOf("_weapon_", StringComparison.OrdinalIgnoreCase) + 8)..].ToLowerInvariant();
                var wTypeNorm = wType.EndsWith("_teen", StringComparison.Ordinal) ? wType[..^5] : wType;
                try
                {
                    foreach (var rec in ReadNpkRecords(npkPath))
                    {
                        var leaf = rec.Name;
                        int sl = leaf.LastIndexOf('/');
                        if (sl >= 0) leaf = leaf[(sl + 1)..];
                        if (leaf.Contains("_mask", StringComparison.OrdinalIgnoreCase) || !leaf.EndsWith(".img", StringComparison.OrdinalIgnoreCase)) continue;
                        var m = rx.Match(leaf);
                        if (!m.Success) continue;
                        var tag = m.Groups[1].Value;
                        var digits = m.Groups["digits"].Value;
                        var layer = m.Groups["layer"].Value.ToLowerInvariant();
                        var layerKey = string.IsNullOrEmpty(layer) ? "a" : layer;
                        bool isTagged = !string.IsNullOrEmpty(tag);
                        var key = $"{wTypeNorm}:{digits}";
                        if (!mergedByKey.TryGetValue(key, out var layerMap))
                        {
                            layerMap = new Dictionary<string, (bool, string, string, NpkEntry)>(StringComparer.OrdinalIgnoreCase);
                            mergedByKey[key] = layerMap;
                        }
                        // Prefer non-tagged entry over (tn)/(chn) for the same layer token
                        if (!layerMap.TryGetValue(layerKey, out var existing) || (existing.Tagged && !isTagged))
                        {
                            layerMap[layerKey] = (isTagged, layer, npkPath, rec);
                        }
                    }
                }
                catch { }
            }

            foreach (var (k, layerMap) in mergedByKey.OrderBy(x => x.Key, StringComparer.Ordinal))
            {
                var list = layerMap.Values.Select(v => (v.Layer, v.NpkPath, v.Entry)).ToList();
                entryMap[k] = list;
                var colon = k.IndexOf(':');
                var wType = colon > 0 ? k[..colon] : "";
                var rest = colon > 0 ? k[(colon + 1)..] : k;
                parts.Add(new AvatarPartInfo
                {
                    Code = k,
                    TagPrefix = wType,
                    DisplayName = $"{wType} · {rest}",
                    Slot = "weapon",
                    PaletteCount = 1,
                    LayerCount = list.Count,
                    Layers = list.Select(x => string.IsNullOrEmpty(x.Layer) ? "a" : x.Layer).Distinct().OrderBy(x => x).ToList()
                });
            }
        }

        lock (_npkLock)
        {
            _weaponPartsCache[cacheKey] = parts;
            _weaponEntriesCache[cacheKey] = entryMap;
        }
        return (parts, entryMap);
    }

    private (List<(string Layer, string NpkPath, NpkEntry Entry)>? Entries, int ImpliedPalette) ResolveWeaponEntries(string clientDir, JobDef job, string rawCode)
    {
        if (string.IsNullOrWhiteSpace(rawCode)) return (null, 0);
        var (_, entryMap) = EnsureWeaponIndex(clientDir, job);
        var trimmed = rawCode.Trim();
        if (entryMap.TryGetValue(trimmed, out var direct) && direct.Count > 0) return (direct, 0);

        var lower = trimmed.ToLowerInvariant();
        string leftType = "";
        string rightToken = lower;
        int colon = lower.IndexOf(':');
        if (colon >= 0)
        {
            leftType = lower[..colon].Trim();
            rightToken = lower[(colon + 1)..].Trim();
        }
        // Strip leading (tag)
        if (rightToken.StartsWith('('))
        {
            int close = rightToken.IndexOf(')');
            if (close >= 0) rightToken = rightToken[(close + 1)..];
        }

        var dm = Regex.Match(rightToken, @"(\d{4,})$");
        if (!dm.Success) dm = Regex.Match(rightToken, @"(\d{2,})$");
        if (!dm.Success) return (null, 0);

        var digits = dm.Groups[1].Value;
        var rawPrefix = rightToken[..dm.Index].TrimEnd('_');
        var rightType = rawPrefix;
        foreach (var jp in WeaponJobPrefixes)
        {
            if (rightType.StartsWith(jp, StringComparison.Ordinal))
            {
                rightType = rightType[jp.Length..];
                break;
            }
        }

        var typeCandidates = new List<string>();
        void AddType(string t)
        {
            if (string.IsNullOrWhiteSpace(t)) return;
            if (!typeCandidates.Contains(t, StringComparer.OrdinalIgnoreCase))
                typeCandidates.Add(t);
            if (WeaponTypeAliases.TryGetValue(t, out var aliases))
            {
                foreach (var a in aliases)
                {
                    if (!typeCandidates.Contains(a, StringComparer.OrdinalIgnoreCase))
                        typeCandidates.Add(a);
                }
            }
        }
        AddType(rightType);
        AddType(leftType);

        List<(string Layer, string NpkPath, NpkEntry Entry)>? TryByDigits(string d)
        {
            var digitCandidates = new List<string> { d };
            var stripped = d.TrimStart('0');
            var padded4 = stripped.PadLeft(4, '0');
            if (!digitCandidates.Contains(padded4, StringComparer.Ordinal)) digitCandidates.Add(padded4);
            if (d.Length > 4 && stripped.Length > 0 && !digitCandidates.Contains(stripped, StringComparer.Ordinal))
                digitCandidates.Add(stripped);

            foreach (var ct in typeCandidates)
            {
                foreach (var cd in digitCandidates)
                {
                    if (entryMap.TryGetValue($"{ct}:{cd}", out var hit) && hit.Count > 0)
                        return hit;
                }
            }

            // Final fallback: any weapon NPK of this job matching the trailing digits
            foreach (var cd in digitCandidates)
            {
                var suffix = ":" + cd;
                foreach (var kv in entryMap)
                {
                    if (kv.Key.EndsWith(suffix, StringComparison.OrdinalIgnoreCase) && kv.Value.Count > 0)
                        return kv.Value;
                }
            }
            return null;
        }

        var exact = TryByDigits(digits);
        if (exact != null) return (exact, 0);

        if (digits.Length >= 4 && int.TryParse(digits[^2..], out var palIdx) && palIdx > 0)
        {
            var baseHit = TryByDigits(digits[..^2] + "00");
            if (baseHit != null) return (baseHit, palIdx);
        }
        return (null, 0);
    }

    private static (List<(string Layer, string EntryName)>? Entries, int ImpliedPalette) ResolveSlotEntries(CachedNpk npk, string slot, string rawCode)
    {
        if (string.IsNullOrWhiteSpace(rawCode) || !npk.PartLayerEntries.TryGetValue(slot, out var byCode))
            return (null, 0);

        var trimmed = rawCode.Trim();
        var bare = trimmed;
        if (bare.StartsWith('('))
        {
            int close = bare.IndexOf(')');
            if (close >= 0) bare = bare[(close + 1)..];
        }

        static List<(string Layer, string EntryName)>? TryLookupSlot(
            Dictionary<string, List<(string Layer, string EntryName)>> dict,
            string? exactKey,
            string bareCode)
        {
            var digitForms = new List<string> { bareCode };
            if (bareCode.Length > 0 && bareCode.All(char.IsDigit))
            {
                var noZero = bareCode.TrimStart('0');
                var pad4 = noZero.PadLeft(4, '0');
                if (!digitForms.Contains(pad4, StringComparer.OrdinalIgnoreCase)) digitForms.Add(pad4);
                if (bareCode.Length > 5 && noZero.Length > 0 && !digitForms.Contains(noZero, StringComparer.OrdinalIgnoreCase))
                    digitForms.Add(noZero);
            }

            var candidateKeys = new List<string>();
            if (!string.IsNullOrWhiteSpace(exactKey)) candidateKeys.Add(exactKey);
            string[] tags = ["", "(tn)", "(chn)", "(jpn)", "(usa)"];
            foreach (var d in digitForms)
            {
                foreach (var t in tags)
                {
                    var k = t + d;
                    if (!candidateKeys.Contains(k, StringComparer.OrdinalIgnoreCase))
                        candidateKeys.Add(k);
                }
            }

            var seenLayers = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var merged = new List<(string Layer, string EntryName)>();
            foreach (var k in candidateKeys)
            {
                if (!dict.TryGetValue(k, out var layers) || layers.Count == 0) continue;
                foreach (var (layer, entryName) in layers)
                {
                    var lKey = string.IsNullOrEmpty(layer) ? "a" : layer;
                    if (seenLayers.Add(lKey))
                        merged.Add((layer, entryName));
                }
            }
            return merged.Count > 0 ? merged : null;
        }

        var direct = TryLookupSlot(byCode, trimmed, bare);
        if (direct != null) return (direct, 0);

        if (bare.Length >= 4 && bare.All(char.IsDigit) && int.TryParse(bare[^2..], out var palIdx) && palIdx > 0)
        {
            var baseHit = TryLookupSlot(byCode, null, bare[..^2] + "00");
            if (baseHit != null) return (baseHit, palIdx);
        }
        return (null, 0);
    }

    private static byte[] BuildNpkXorKey()
    {
        var prefix = Encoding.ASCII.GetBytes("puchikon@neople dungeon and fighter ");
        var key = new byte[256];
        Array.Copy(prefix, key, prefix.Length);
        var dnf = Encoding.ASCII.GetBytes("DNF");
        for (int i = prefix.Length; i < 255; i++)
            key[i] = dnf[(i - prefix.Length) % 3];
        key[255] = 0;
        return key;
    }

    private static string GetNpkPath(string clientDir, JobDef job, string slot)
        => Path.Combine(clientDir, "ImagePacks2", $"sprite_character_{job.NpkJob}_{job.EquipFolder}_avatar_{slot}.NPK");

    public static JobDef ResolveJob(string? jobId)
    {
        if (!string.IsNullOrWhiteSpace(jobId) && JobMap.TryGetValue(jobId.Trim(), out var def))
            return def;
        return AllJobs[0];
    }

    public List<AvatarJobInfo> GetJobs(string clientDir)
    {
        var list = new List<AvatarJobInfo>(AllJobs.Length);
        foreach (var j in AllJobs)
        {
            var skinNpk = GetNpkPath(clientDir, j, "skin");
            bool exists = !string.IsNullOrWhiteSpace(clientDir) && File.Exists(skinNpk);
            int frameCount = 179;
            string defaultCode = j.DefaultSkinCode;
            if (exists)
            {
                try
                {
                    var parts = ListParts(clientDir, j.Id, "skin", "", 1, 1);
                    if (parts.Parts.Count > 0)
                        defaultCode = parts.Parts[0].Code;
                    var (_, _, fc) = GetJobAnchor(clientDir, j, defaultCode);
                    if (fc > 0) frameCount = fc;
                }
                catch { }
            }
            list.Add(new AvatarJobInfo
            {
                Id = j.Id,
                DisplayName = j.DisplayName,
                EquipFolder = j.EquipFolder,
                Prefix = j.Prefix,
                Available = exists,
                FrameCount = frameCount,
                DefaultSkinCode = defaultCode
            });
        }
        return list;
    }

    private static readonly Dictionary<string, (int[] Frames, int[] Delays)[]> BuiltInJobAnims = new(StringComparer.OrdinalIgnoreCase)
    {
        // Order per job: [0]=rest (城镇站立), [1]=stay (战斗待机), [2]=move (行走), [3]=dash (奔跑), [4]=attack (攻击)
        // Extracted directly from DFO 115US Script.pvf (.chr -> .ani)
        ["swordman"] = [
            ([94, 95, 96, 97], [600, 150, 150, 150]),
            ([39, 40, 41, 42, 43, 44], [120, 120, 120, 120, 120, 120]),
            ([98, 99, 100, 101, 102, 103, 104, 105], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([51, 52, 53, 54, 55, 56, 57, 58], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([0, 1, 2, 3, 4, 5, 6, 6, 6, 6], [50, 50, 50, 50, 50, 50, 50, 50, 50, 150])
        ],
        ["atswordman"] = [
            ([0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 4, 5, 6, 7, 8, 7, 6, 5, 4], [800, 200, 300, 200, 800, 200, 300, 200, 800, 200, 300, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200]),
            ([9, 10, 11, 12], [800, 200, 300, 200]),
            ([13, 14, 15, 16, 17, 18, 19, 20, 21, 22], [80, 80, 80, 80, 80, 80, 80, 80, 80, 80]),
            ([151, 152, 153, 154, 155, 156, 157, 158], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([48, 49, 50, 51, 52, 53, 54, 55, 56, 57], [80, 80, 80, 80, 210, 70, 70, 70, 70, 185])
        ],
        ["fighter"] = [
            ([0, 1, 2, 3], [800, 240, 240, 240]),
            ([4, 5, 6, 7, 8], [120, 120, 120, 120, 120]),
            ([9, 10, 11, 12, 13, 14, 15, 16], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([17, 18, 19, 20, 21, 22, 23, 24], [70, 70, 70, 70, 70, 70, 70, 70]),
            ([52, 53, 56, 58, 59, 60], [100, 300, 80, 80, 80, 240])
        ],
        ["atfighter"] = [
            ([0, 1, 2, 3, 0, 1, 2, 3, 0, 128, 129, 130, 131, 132, 129, 130, 131, 132, 133, 3], [200, 200, 200, 200, 800, 200, 200, 200, 800, 150, 150, 150, 150, 150, 150, 150, 150, 150, 150, 600]),
            ([12, 13, 14, 15], [200, 200, 200, 200]),
            ([4, 5, 6, 7, 8, 9, 10, 11], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([136, 137, 138, 139, 140, 141, 142, 143], [90, 90, 90, 90, 90, 90, 90, 90]),
            ([16, 17, 16, 16, 12, 29], [80, 80, 40, 40, 250, 40])
        ],
        ["gunner"] = [
            ([0, 1, 2, 3, 0, 1, 2, 3, 0, 4, 5, 6, 7, 8, 9, 10, 11, 12], [600, 150, 150, 150, 600, 150, 150, 150, 600, 150, 150, 150, 150, 150, 150, 150, 150, 150]),
            ([13, 14, 15, 16, 13, 14, 15, 16, 13, 17, 18, 19, 20, 21, 22], [600, 150, 150, 150, 600, 150, 150, 150, 600, 150, 150, 150, 150, 500, 150]),
            ([55, 56, 57, 58, 59, 60, 61, 62], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([103, 104, 105, 106, 107, 108, 109, 110], [80, 80, 80, 80, 80, 80, 80, 80]),
            ([23, 24, 24, 28, 29, 30, 31, 32, 33, 34], [100, 100, 800, 100, 200, 50, 50, 50, 50, 800])
        ],
        ["atgunner"] = [
            ([0, 1, 2, 3, 0, 1, 2, 3, 0, 4, 5, 6, 7, 6, 8, 9, 5, 4], [600, 150, 150, 150, 600, 150, 150, 150, 600, 150, 150, 150, 150, 150, 150, 150, 150, 150]),
            ([14, 15, 16, 17, 14, 15, 16, 17, 14, 18, 19, 20, 19, 18], [600, 150, 150, 150, 600, 150, 150, 150, 600, 150, 150, 150, 150, 150]),
            ([68, 69, 70, 71, 72, 73, 74, 75], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([76, 77, 78, 79, 80, 81], [80, 80, 80, 80, 80, 80]),
            ([21, 22, 22, 25, 25, 26, 27, 28, 29], [100, 100, 800, 100, 200, 50, 50, 50, 800])
        ],
        ["mage"] = [
            ([10, 11, 12, 13], [250, 250, 250, 250]),
            ([14, 15, 16, 17], [180, 180, 800, 180]),
            ([0, 1, 2, 3, 4, 5, 6, 7, 8, 9], [100, 100, 100, 100, 100, 100, 100, 100, 100, 100]),
            ([18, 19, 20, 21], [70, 70, 70, 70]),
            ([109, 110, 111, 112, 113, 114, 115, 116, 117, 118], [130, 130, 80, 180, 200, 160, 100, 80, 150, 250])
        ],
        ["atmage"] = [
            ([0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 4, 5, 6, 7, 6, 5], [300, 300, 300, 300, 300, 300, 300, 300, 300, 300, 300, 300, 200, 200, 200, 500, 200, 200]),
            ([8, 8, 9, 10, 11, 10, 9, 8, 9, 10, 11, 10, 9, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17], [120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120, 120]),
            ([18, 19, 20, 21, 22, 23, 24, 25, 26, 27], [100, 100, 100, 100, 100, 100, 100, 100, 100, 100]),
            ([28, 29, 30, 29, 30, 31, 32, 33, 34, 33, 34, 35], [60, 80, 80, 250, 80, 60, 60, 60, 80, 250, 80, 60]),
            ([60, 61, 62, 63, 63, 64, 64, 65, 66, 67], [80, 80, 80, 100, 200, 80, 80, 80, 80, 200])
        ],
        ["priest"] = [
            ([0, 1, 2, 3, 0, 1, 2, 3, 169, 170, 171, 172, 171, 172, 170, 169], [800, 150, 150, 150, 800, 150, 150, 150, 150, 150, 150, 300, 150, 300, 150, 150]),
            ([4, 5, 6, 7], [180, 180, 180, 180]),
            ([65, 66, 67, 68, 69, 70, 71, 72], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([73, 74, 75, 76, 77, 78], [100, 100, 100, 100, 100, 100]),
            ([8, 9, 10, 11, 12, 13, 14, 15], [170, 70, 170, 70, 70, 70, 140, 170])
        ],
        ["atpriest"] = [
            ([0, 1, 2, 3, 0, 1, 2, 3, 4, 6, 7, 8, 7, 6, 4], [800, 220, 220, 220, 800, 220, 220, 220, 150, 150, 150, 800, 150, 150, 150]),
            ([9, 10, 11, 12], [180, 180, 180, 180]),
            ([13, 14, 15, 16, 17, 18, 19, 20], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([21, 22, 23, 24, 25, 26, 27, 28], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([29, 30, 31, 32, 33, 34, 35, 36, 37, 38], [60, 60, 60, 300, 80, 70, 70, 70, 50, 300])
        ],
        ["thief"] = [
            ([0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11], [150, 150, 150, 150, 150, 150, 150, 150, 150, 150, 150, 150, 250, 150, 200, 150, 150, 400, 150, 150]),
            ([12, 13, 14, 15, 16, 17], [150, 150, 150, 150, 150, 150]),
            ([18, 19, 20, 21, 22, 23, 24, 25], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([61, 62, 63, 64, 65, 66], [80, 80, 80, 80, 80, 80]),
            ([67, 68, 69, 70, 71, 72], [80, 70, 70, 70, 40, 240])
        ],
        ["knight"] = [
            ([0, 1, 2, 3, 4, 5], [150, 150, 200, 150, 150, 200]),
            ([6, 7, 8, 9, 10, 11], [150, 200, 150, 150, 150, 150]),
            ([12, 13, 14, 15, 16, 17, 18, 19, 20, 21], [80, 80, 80, 80, 80, 80, 80, 80, 80, 80]),
            ([22, 23, 24, 25, 26, 27, 28, 29], [90, 90, 90, 90, 90, 90, 90, 90]),
            ([148, 149, 150, 151, 152, 153, 154, 155, 156], [40, 40, 40, 40, 40, 50, 50, 50, 180])
        ],
        ["demoniclancer"] = [
            ([0, 1, 2, 3], [800, 200, 300, 200]),
            ([4, 5, 6, 7], [800, 200, 300, 200]),
            ([8, 9, 10, 11, 12, 13, 14, 15, 16], [80, 100, 100, 100, 100, 100, 100, 100, 100]),
            ([17, 18, 19, 20, 21, 22, 23, 24], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([62, 63, 64, 65, 66, 68, 69, 70, 71, 72], [80, 80, 80, 80, 310, 70, 70, 70, 70, 300])
        ],
        ["gunblader"] = [
            ([0, 1, 2, 3, 0, 1, 2, 3, 0, 4, 5, 6, 7, 8, 9, 8, 7, 6, 5, 4], [800, 150, 150, 150, 800, 150, 150, 150, 800, 80, 80, 80, 80, 80, 800, 600, 80, 80, 80, 80]),
            ([11, 10, 12, 13, 14, 12, 11], [300, 300, 300, 300, 800, 300, 300]),
            ([15, 16, 17, 18, 19, 20, 21, 22], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([23, 24, 25, 26, 27, 28, 29, 30], [100, 100, 100, 100, 100, 100, 100, 100]),
            ([56, 57, 58, 59, 60, 61], [40, 40, 40, 60, 60, 300])
        ],
        ["archer"] = [
            ([229, 230, 231, 232, 229, 230, 231, 232, 229, 230, 231, 232, 229, 230, 231, 232, 131, 132, 133, 134, 135, 133, 229, 230, 231, 232], [240, 240, 240, 720, 240, 240, 240, 720, 240, 240, 240, 720, 240, 240, 240, 720, 240, 60, 60, 60, 420, 60, 240, 240, 240, 720]),
            ([20, 21, 22, 23], [200, 200, 300, 200]),
            ([4, 5, 6, 7, 8, 9, 10, 11], [80, 80, 80, 80, 80, 80, 80, 80]),
            ([12, 13, 14, 15, 16, 17, 18, 19], [80, 80, 80, 80, 80, 80, 80, 80]),
            ([37, 38, 39, 42, 43, 44, 45], [78, 78, 78, 78, 156, 78, 78])
        ],
        ["imperialknight"] = [
            ([3, 3, 3, 0, 1, 2, 3, 3, 3], [150, 150, 150, 150, 150, 150, 150, 150, 150]),
            ([4, 5, 6, 7, 8, 9], [150, 150, 150, 150, 150, 150]),
            ([10, 11, 12, 13, 14, 15, 16], [100, 100, 100, 100, 100, 100, 100]),
            ([18, 19, 20, 21, 22, 23, 24], [100, 100, 100, 100, 100, 100, 100]),
            ([26, 27, 28, 29, 30, 31], [72, 72, 72, 72, 72, 240])
        ]
    };

    public static int GetDefaultAnchorFrame(string jobId)
    {
        if (BuiltInJobAnims.TryGetValue(jobId ?? "", out var rows) && rows.Length > 0 && rows[0].Frames.Length > 0)
            return rows[0].Frames[0];
        return 0;
    }

    public List<AvatarAnimationPreset> GetDefaultAnimations(string jobId, int frameCount)
    {
        int maxF = Math.Max(0, frameCount - 1);

        var key = !string.IsNullOrWhiteSpace(jobId) && BuiltInJobAnims.ContainsKey(jobId) ? jobId : "swordman";
        var rows = BuiltInJobAnims[key];
        (string Action, string Label, int Idx)[] defs =
        [
            ("rest", "站立", 0),
            ("stay", "待机", 1),
            ("move", "行走", 2),
            ("dash", "奔跑", 3),
            ("attack", "攻击", 4)
        ];

        var list = new List<AvatarAnimationPreset>(6);
        foreach (var (action, label, idx) in defs)
        {
            var (rawF, rawD) = rows[idx];
            var frames = new List<int>(rawF.Length);
            var delays = new List<int>(rawD.Length);
            for (int i = 0; i < rawF.Length; i++)
            {
                if (rawF[i] >= 0 && rawF[i] <= maxF)
                {
                    frames.Add(rawF[i]);
                    delays.Add(i < rawD.Length ? rawD[i] : 100);
                }
            }
            if (frames.Count > 0)
                list.Add(new AvatarAnimationPreset { Action = action, Label = label, Frames = frames, Delays = delays });
        }

        list.Add(new AvatarAnimationPreset
        {
            Action = "all",
            Label = "全帧",
            Frames = Enumerable.Range(0, Math.Max(1, frameCount)).ToList(),
            Delays = Enumerable.Repeat(90, Math.Max(1, frameCount)).ToList()
        });
        return list;
    }

    public AvatarPartListResult ListParts(string clientDir, string jobId, string slot, string keyword = "", int page = 1, int pageSize = 48)
    {
        slot = NormalizeSlot(slot);
        var job = ResolveJob(jobId);
        page = Math.Max(1, page);
        pageSize = Math.Clamp(pageSize, 1, 200);

        var npkPath = GetNpkPath(clientDir, job, slot);
        if (slot == "aura")
        {
            var (allAura, _) = EnsureAuraIndex(clientDir);
            var q = string.IsNullOrWhiteSpace(keyword)
                ? allAura
                : allAura.Where(p => p.Code.Contains(keyword.Trim(), StringComparison.OrdinalIgnoreCase) ||
                                     p.DisplayName.Contains(keyword.Trim(), StringComparison.OrdinalIgnoreCase)).ToList();
            return new AvatarPartListResult
            {
                Job = job.Id,
                Slot = "aura",
                Total = q.Count,
                Page = page,
                PageSize = pageSize,
                Parts = q.Skip((page - 1) * pageSize).Take(pageSize).ToList()
            };
        }

        if (slot == "weapon")
        {
            var (allW, _) = EnsureWeaponIndex(clientDir, job);
            var q = string.IsNullOrWhiteSpace(keyword)
                ? allW
                : allW.Where(p => p.Code.Contains(keyword.Trim(), StringComparison.OrdinalIgnoreCase) ||
                                  p.DisplayName.Contains(keyword.Trim(), StringComparison.OrdinalIgnoreCase) ||
                                  p.TagPrefix.Contains(keyword.Trim(), StringComparison.OrdinalIgnoreCase)).ToList();
            return new AvatarPartListResult
            {
                Job = job.Id,
                Slot = "weapon",
                Total = q.Count,
                Page = page,
                PageSize = pageSize,
                Parts = q.Skip((page - 1) * pageSize).Take(pageSize).ToList()
            };
        }

        if (string.IsNullOrWhiteSpace(clientDir) || !File.Exists(npkPath))
        {
            return new AvatarPartListResult { Job = job.Id, Slot = slot, Page = page, PageSize = pageSize };
        }

        var cached = LoadOrIndexNpk(npkPath, job, slot);
        if (!cached.PartGroups.TryGetValue(slot, out var allParts))
        {
            return new AvatarPartListResult { Job = job.Id, Slot = slot, Page = page, PageSize = pageSize };
        }

        IEnumerable<AvatarPartInfo> filtered = allParts;
        if (!string.IsNullOrWhiteSpace(keyword))
        {
            var kw = keyword.Trim();
            filtered = allParts.Where(p =>
                p.Code.Contains(kw, StringComparison.OrdinalIgnoreCase) ||
                p.DisplayName.Contains(kw, StringComparison.OrdinalIgnoreCase) ||
                p.TagPrefix.Contains(kw, StringComparison.OrdinalIgnoreCase));
        }

        var list = filtered.ToList();
        var items = list.Skip((page - 1) * pageSize).Take(pageSize).ToList();
        // Lazy-fill palette counts only for the current page so scanning 3000+ entries stays <80ms
        foreach (var item in items)
        {
            if (item.PaletteCount <= 0)
            {
                item.PaletteCount = ProbePaletteCount(cached, slot, item.Code);
            }
        }

        return new AvatarPartListResult
        {
            Job = job.Id,
            Slot = slot,
            Total = list.Count,
            Page = page,
            PageSize = pageSize,
            Parts = items
        };
    }

    public byte[] RenderPartThumbPng(string clientDir, string jobId, string slot, string code, int palette = 0, string? fallbackIconPath = null, int fallbackIconFrame = 0)
    {
        slot = NormalizeSlot(slot);
        var job = ResolveJob(jobId);
        code = (code ?? "").Trim();
        var cacheKey = $"thumb|{clientDir}|{job.Id}|{slot}|{code}|{palette}";
        byte[] result = EmptyTransparentPng;
        if (_pngCache.TryGet(cacheKey, out var cachedPng) && cachedPng.Length > EmptyTransparentPng.Length)
            return cachedPng;

        try
        {
            if (slot == "aura")
                result = RenderAuraThumbPng(clientDir, code, cacheKey);
            else if (slot == "weapon")
                result = RenderWeaponThumbPng(clientDir, job, code, cacheKey);
            else
            {
                var npkPath = GetNpkPath(clientDir, job, slot);
                if (File.Exists(npkPath))
                {
                    var npk = LoadOrIndexNpk(npkPath, job, slot);
                    var (layers, impliedPal) = ResolveSlotEntries(npk, slot, code);
                    if (layers != null && layers.Count > 0)
                    {
                        int effPal = palette > 0 ? palette : impliedPal;
                        const int thumbSize = 84;
                        var canvas = new byte[thumbSize * thumbSize * 4];
                        var ordered = OrderPartLayers(slot, layers);

                        // Probe candidate frames until at least one non-empty layer is decoded
                        int[] probeFrames = [0, GetDefaultAnchorFrame(job.Id), 1, 2, 10, 20, 40];
                        var decoded = new List<(RgbaBuffer Buf, int X, int Y, int MaxW, int MaxH)>();
                        int minX = int.MaxValue, minY = int.MaxValue, maxX = int.MinValue, maxY = int.MinValue;
                        foreach (var pf in probeFrames.Distinct())
                        {
                            decoded.Clear();
                            minX = int.MaxValue; minY = int.MaxValue; maxX = int.MinValue; maxY = int.MinValue;
                            foreach (var (_, entryName) in ordered)
                            {
                                var img = LoadDecodedImg(npk, entryName);
                                if (img == null || img.Frames.Count == 0) continue;
                                int idx = Math.Clamp(pf, 0, img.Frames.Count - 1);
                                int resolved = img.ResolveIndex(idx);
                                if (resolved < 0) continue;
                                var f = img.Frames[resolved];
                                if (f.W <= 1 && f.H <= 1) continue;
                                var buf = DecodeFrameCropped(img, resolved, effPal);
                                if (buf == null) continue;
                                decoded.Add((buf, f.X, f.Y, f.MaxW, f.MaxH));
                                minX = Math.Min(minX, f.X);
                                minY = Math.Min(minY, f.Y);
                                maxX = Math.Max(maxX, f.X + f.W);
                                maxY = Math.Max(maxY, f.Y + f.H);
                            }
                            if (decoded.Count > 0 && minX < maxX && minY < maxY) break;
                        }

                        if (decoded.Count > 0 && minX < maxX && minY < maxY)
                        {
                            int bw = maxX - minX;
                            int bh = maxY - minY;
                            var tight = new byte[bw * bh * 4];
                            foreach (var (buf, fx, fy, _, _) in decoded)
                                AlphaBlit(tight, bw, bh, buf, fx - minX, fy - minY);

                            int pad = 6;
                            int maxDim = thumbSize - pad * 2;
                            double scale = Math.Min((double)maxDim / bw, (double)maxDim / bh);
                            scale = Math.Min(scale, 2.2);
                            int dw = Math.Max(1, (int)Math.Round(bw * scale));
                            int dh = Math.Max(1, (int)Math.Round(bh * scale));
                            int ox = (thumbSize - dw) / 2;
                            int oy = (thumbSize - dh) / 2;

                            BlitScaledNearest(canvas, thumbSize, thumbSize, tight, bw, bh, ox, oy, dw, dh);
                            result = EncodePng(canvas, thumbSize, thumbSize);
                            _pngCache.Set(cacheKey, result);
                        }
                    }
                }
            }
        }
        catch
        {
            result = EmptyTransparentPng;
        }

        if (result.Length <= EmptyTransparentPng.Length && !string.IsNullOrWhiteSpace(fallbackIconPath))
        {
            var iconPng = RenderItemIconPng(clientDir, fallbackIconPath, fallbackIconFrame);
            if (iconPng.Length > EmptyTransparentPng.Length)
                return iconPng;
        }
        return result;
    }

    private byte[] RenderAuraThumbPng(string clientDir, string code, string cacheKey)
    {
        var list = ResolveAuraEntries(clientDir, code);
        if (list == null || list.Count == 0) return EmptyTransparentPng;
        const int sz = 84;
        var canvas = new byte[sz * sz * 4];
        int minX = int.MaxValue, minY = int.MaxValue, maxX = int.MinValue, maxY = int.MinValue;
        var decoded = new List<(RgbaBuffer Buf, int X, int Y, bool Add, bool IsFront)>();
        foreach (var (kind, add, npkPath, rec) in list.OrderBy(x => x.Kind == "back" ? 0 : 1))
        {
            var img = LoadDecodedImgDirect(npkPath, rec.Name, rec.Offset, rec.Size);
            if (img == null || img.Frames.Count == 0) continue;
            int fi = Math.Min(img.Frames.Count - 1, img.Frames.Count > 2 ? 2 : 0);
            int res = img.ResolveIndex(fi);
            if (res < 0) continue;
            var f = img.Frames[res];
            if (f.W <= 1 && f.H <= 1) continue;
            var buf = DecodeFrameCropped(img, res, 0);
            if (buf == null) continue;
            decoded.Add((buf, f.X, f.Y, add, kind != "back"));
            minX = Math.Min(minX, f.X); minY = Math.Min(minY, f.Y);
            maxX = Math.Max(maxX, f.X + f.W); maxY = Math.Max(maxY, f.Y + f.H);
        }
        if (decoded.Count == 0 || minX >= maxX || minY >= maxY) return EmptyTransparentPng;
        int bw = maxX - minX, bh = maxY - minY;
        var tight = new byte[bw * bh * 4];
        foreach (var (buf, fx, fy, add, _) in decoded)
            AlphaBlit(tight, bw, bh, buf, fx - minX, fy - minY, add);
        double scale = Math.Min((sz - 8.0) / bw, (sz - 8.0) / bh);
        int dw = Math.Max(1, (int)Math.Round(bw * scale));
        int dh = Math.Max(1, (int)Math.Round(bh * scale));
        BlitScaledNearest(canvas, sz, sz, tight, bw, bh, (sz - dw) / 2, (sz - dh) / 2, dw, dh);
        var png = EncodePng(canvas, sz, sz);
        _pngCache.Set(cacheKey, png);
        return png;
    }

    private byte[] RenderWeaponThumbPng(string clientDir, JobDef job, string code, string cacheKey)
    {
        var (list, impliedPal) = ResolveWeaponEntries(clientDir, job, code);
        if (list == null || list.Count == 0) return EmptyTransparentPng;
        const int sz = 84;
        var canvas = new byte[sz * sz * 4];
        int anchorFrame = Math.Clamp(GetDefaultAnchorFrame(job.Id), 0, 200);
        int[] probeFrames = [anchorFrame, 0, 1, 2, 10, 13, 20, 40, 60];
        var ordered = list.OrderBy(x => GetLayerZOrder("weapon", x.Layer)).ToList();
        var decoded = new List<(RgbaBuffer Buf, int X, int Y)>();
        int minX = int.MaxValue, minY = int.MaxValue, maxX = int.MinValue, maxY = int.MinValue;

        foreach (var pf in probeFrames.Distinct())
        {
            decoded.Clear();
            minX = int.MaxValue; minY = int.MaxValue; maxX = int.MinValue; maxY = int.MinValue;
            foreach (var (_, npkPath, rec) in ordered)
            {
                var img = LoadDecodedImgDirect(npkPath, rec.Name, rec.Offset, rec.Size);
                if (img == null || img.Frames.Count == 0) continue;
                int res = img.ResolveIndex(Math.Min(pf, img.Frames.Count - 1));
                if (res < 0) continue;
                var f = img.Frames[res];
                if (f.W <= 1 && f.H <= 1) continue;
                var buf = DecodeFrameCropped(img, res, impliedPal);
                if (buf == null) continue;
                decoded.Add((buf, f.X, f.Y));
                minX = Math.Min(minX, f.X); minY = Math.Min(minY, f.Y);
                maxX = Math.Max(maxX, f.X + f.W); maxY = Math.Max(maxY, f.Y + f.H);
            }
            if (decoded.Count > 0 && minX < maxX && minY < maxY) break;
        }
        if (decoded.Count == 0 || minX >= maxX || minY >= maxY) return EmptyTransparentPng;
        int bw = maxX - minX, bh = maxY - minY;
        var tight = new byte[bw * bh * 4];
        foreach (var (buf, fx, fy) in decoded)
            AlphaBlit(tight, bw, bh, buf, fx - minX, fy - minY);
        double scale = Math.Min((sz - 10.0) / bw, (sz - 10.0) / bh);
        scale = Math.Min(scale, 2.0);
        int dw = Math.Max(1, (int)Math.Round(bw * scale));
        int dh = Math.Max(1, (int)Math.Round(bh * scale));
        BlitScaledNearest(canvas, sz, sz, tight, bw, bh, (sz - dw) / 2, (sz - dh) / 2, dw, dh);
        var png = EncodePng(canvas, sz, sz);
        _pngCache.Set(cacheKey, png);
        return png;
    }

    public byte[] RenderCompositeFramePng(string clientDir, string jobId, int frameIdx, IReadOnlyList<AvatarLayerSpec> layers, int animStep = 0)
    {
        var job = ResolveJob(jobId);
        var normLayers = (layers ?? [])
            .Where(l => !string.IsNullOrWhiteSpace(l.Slot) && !string.IsNullOrWhiteSpace(l.Code))
            .Select(l => new AvatarLayerSpec { Slot = NormalizeSlot(l.Slot), Code = l.Code.Trim(), Palette = Math.Max(0, l.Palette) })
            .OrderBy(l => l.Slot, StringComparer.Ordinal)
            .ToList();

        // Ensure skin layer exists if caller omitted it
        if (!normLayers.Any(l => l.Slot == "skin"))
        {
            var skinInfo = ListParts(clientDir, job.Id, "skin", "", 1, 1);
            var skinCode = skinInfo.Parts.Count > 0 ? skinInfo.Parts[0].Code : job.DefaultSkinCode;
            normLayers.Add(new AvatarLayerSpec { Slot = "skin", Code = skinCode, Palette = 0 });
        }

        bool hasAura = normLayers.Any(l => l.Slot == "aura");
        var keySb = new StringBuilder();
        keySb.Append("comp|").Append(clientDir).Append('|').Append(job.Id).Append('|').Append(frameIdx);
        if (hasAura) keySb.Append("|s").Append(animStep);
        foreach (var l in normLayers)
            keySb.Append('|').Append(l.Slot).Append(':').Append(l.Code).Append(':').Append(l.Palette);
        var cacheKey = keySb.ToString();

        if (_pngCache.TryGet(cacheKey, out var cachedPng)) return cachedPng;

        try
        {
            var skinSpec = normLayers.First(l => l.Slot == "skin");
            var (anchorX, anchorY, _) = GetJobAnchor(clientDir, job, skinSpec.Code);

            // Gather all layer images ordered by official DNF 115US Script.pvf [layer variation] Z-order
            var drawQueue = new List<(int Bucket, RgbaBuffer Buf, int X, int Y, bool Additive)>();
            int offsetX = CanvasSize / 2 - anchorX;
            int offsetY = CanvasSize / 2 + 64 - anchorY; // anchor feet near lower-center

            foreach (var spec in normLayers)
            {
                if (spec.Slot == "aura")
                {
                    var auraList = ResolveAuraEntries(clientDir, spec.Code);
                    if (auraList == null) continue;
                    foreach (var (kind, add, npkPath, rec) in auraList)
                    {
                        var img = LoadDecodedImgDirect(npkPath, rec.Name, rec.Offset, rec.Size);
                        if (img == null || img.Frames.Count == 0) continue;
                        int ai = Math.Abs(animStep) % img.Frames.Count;
                        int res = img.ResolveIndex(ai);
                        if (res < 0) continue;
                        var f = img.Frames[res];
                        if (f.W <= 1 && f.H <= 1) continue;
                        var buf = DecodeFrameCropped(img, res, 0);
                        if (buf == null) continue;
                        int cw = Math.Max(f.MaxW, f.W);
                        int ch = Math.Max(f.MaxH, f.H);
                        // Center aura canvas horizontally on character feet anchor
                        int ax = CanvasSize / 2 - cw / 2 + f.X - offsetX;
                        int ay = (CanvasSize / 2 + 64) - ch / 2 - 10 + f.Y - offsetY;
                        drawQueue.Add((kind == "back" ? 10 : 2950, buf, ax, ay, add));
                    }
                    continue;
                }

                if (spec.Slot == "weapon")
                {
                    var (wList, wImpliedPal) = ResolveWeaponEntries(clientDir, job, spec.Code);
                    if (wList == null) continue;
                    int wEffPal = spec.Palette > 0 ? spec.Palette : wImpliedPal;
                    foreach (var (layer, npkPath, rec) in wList)
                    {
                        var img = LoadDecodedImgDirect(npkPath, rec.Name, rec.Offset, rec.Size);
                        if (img == null || img.Frames.Count == 0) continue;
                        int res = img.ResolveIndex(frameIdx);
                        if (res < 0) continue;
                        var f = img.Frames[res];
                        if (f.W <= 1 && f.H <= 1) continue;
                        var buf = DecodeFrameCropped(img, res, wEffPal);
                        if (buf == null) continue;
                        drawQueue.Add((GetLayerZOrder("weapon", layer), buf, f.X, f.Y, false));
                    }
                    continue;
                }

                var npkPath2 = GetNpkPath(clientDir, job, spec.Slot);
                if (!File.Exists(npkPath2)) continue;
                var npk = LoadOrIndexNpk(npkPath2, job, spec.Slot);
                var (entries, impliedPal) = ResolveSlotEntries(npk, spec.Slot, spec.Code);
                if (entries == null || entries.Count == 0)
                    continue;

                int effPal = spec.Palette > 0 ? spec.Palette : impliedPal;
                foreach (var (layerLetter, entryName) in entries)
                {
                    var img = LoadDecodedImg(npk, entryName);
                    if (img == null || img.Frames.Count == 0) continue;
                    int resolved = img.ResolveIndex(frameIdx);
                    if (resolved < 0) continue;
                    var f = img.Frames[resolved];
                    if (f.W <= 1 && f.H <= 1) continue;
                    var buf = DecodeFrameCropped(img, resolved, effPal);
                    if (buf == null) continue;

                    drawQueue.Add((GetLayerZOrder(spec.Slot, layerLetter), buf, f.X, f.Y, false));
                }
            }

            var canvas = new byte[CanvasSize * CanvasSize * 4];
            foreach (var item in drawQueue.OrderBy(d => d.Bucket))
            {
                AlphaBlit(canvas, CanvasSize, CanvasSize, item.Buf, item.X + offsetX, item.Y + offsetY, item.Additive);
            }

            var png = EncodePng(canvas, CanvasSize, CanvasSize);
            _pngCache.Set(cacheKey, png);
            return png;
        }
        catch
        {
            return EmptyTransparentPng;
        }
    }

    private (int AnchorX, int AnchorY, int FrameCount) GetJobAnchor(string clientDir, JobDef job, string skinCode)
    {
        var key = $"{clientDir}|{job.Id}|{skinCode}";
        lock (_npkLock)
        {
            if (_anchorCache.TryGetValue(key, out var hit)) return hit;
        }

        int ax = 235, ay = 338, fc = 179;
        var npkPath = GetNpkPath(clientDir, job, "skin");
        if (File.Exists(npkPath))
        {
            var npk = LoadOrIndexNpk(npkPath, job, "skin");
            if (npk.PartLayerEntries.TryGetValue("skin", out var byCode))
            {
                var (entries, _) = ResolveSlotEntries(npk, "skin", skinCode);
                if ((entries == null || entries.Count == 0) && byCode.Count > 0)
                    entries = byCode.Values.First();
                if (entries is { Count: > 0 })
                {
                    var img = LoadDecodedImg(npk, entries[0].EntryName);
                    if (img != null && img.Frames.Count > 0)
                    {
                        fc = img.Frames.Count;
                        int anchorIdx = Math.Clamp(GetDefaultAnchorFrame(job.Id), 0, fc - 1);
                        int r0 = img.ResolveIndex(anchorIdx);
                        if (r0 < 0) r0 = img.ResolveIndex(0);
                        if (r0 >= 0)
                        {
                            var f0 = img.Frames[r0];
                            if (f0.W > 1 && f0.H > 1)
                            {
                                ax = f0.X + f0.W / 2;
                                ay = f0.Y + f0.H; // bottom of feet
                            }
                        }
                    }
                }
            }
        }

        lock (_npkLock)
        {
            _anchorCache[key] = (ax, ay, fc);
        }
        return (ax, ay, fc);
    }

    private static string NormalizeSlot(string slot)
    {
        var s = (slot ?? "coat").Trim().ToLowerInvariant();
        return AllSlots.Contains(s) ? s : "coat";
    }

    private static int GetLayerZOrder(string slot, string layer)
    {
        var l = (layer ?? "").Trim().ToLowerInvariant();
        switch (slot)
        {
            case "skin":
                return l switch
                {
                    "d" => 510,
                    "h" => 926,
                    "a" => 1899,
                    _ => 1050
                };
            case "hair":
                return l switch
                {
                    "f1" => 20,
                    "d" => 400,
                    "d1" => 405,
                    "b" => 800,
                    "a" or "" => 2000,
                    "f" => 2820,
                    _ => 2000
                };
            case "cap":
                return l switch
                {
                    "k" => 88,
                    "d" => 300,
                    "dh" => 320,
                    "b" => 700,
                    "h" => 750,
                    "a" or "" => 2100,
                    "g" => 2125,
                    "af" => 2145,
                    "c" => 2500,
                    "cg" => 2510,
                    "e" => 2808,
                    "f" => 2810,
                    _ => 2100
                };
            case "face":
                return l switch
                {
                    "b" => 1915,
                    "h" => 1920,
                    "c" => 1925,
                    "x" => 1962,
                    "a" or "" => 2700,
                    "g" => 2750,
                    _ => 1925
                };
            case "neck":
                return l switch
                {
                    "p" => 179,
                    "k" => 290,
                    "kf" => 292,
                    "kh" => 293,
                    "d" => 545,
                    "h" => 550,
                    "df" => 601,
                    "b" => 1000,
                    "a" or "" => 1900,
                    "z" => 1963,
                    "x" => 1975,
                    "xf" => 1976,
                    "c" => 2200,
                    "cf" => 2201,
                    "e" => 2793,
                    "ef" => 2794,
                    "eg" => 2803,
                    _ => 1900
                };
            case "coat":
                return l switch
                {
                    "d" => 500,
                    "dh" => 515,
                    "m" => 672,
                    "b" => 900,
                    "b1" => 905,
                    "h" => 925,
                    "a" or "" => 1800,
                    "a1" => 1805,
                    "g" => 1850,
                    "af" => 1860,
                    "x" => 1960,
                    "x1" => 1961,
                    "xg" => 1962,
                    "c" => 2300,
                    "cg" => 2310,
                    "f" => 2850,
                    _ => 1800
                };
            case "pants":
                return l switch
                {
                    "d" => 1150,
                    "h" => 1151,
                    "b" => 1300,
                    "a" or "" => 1500,
                    "g" => 1501,
                    "f" => 1505,
                    _ => 1500
                };
            case "belt":
                return l switch
                {
                    "d" => 850,
                    "h" => 851,
                    "d1" => 852,
                    "b" => 1100,
                    "b1" => 1101,
                    "a" or "" => 1700,
                    "c" => 1950,
                    "g" => 1951,
                    "f" => 1952,
                    "c1" => 1953,
                    "e" => 2804,
                    _ => 1950
                };
            case "shoes":
                return l switch
                {
                    "h" => 825,
                    "d" => 1130,
                    "b" => 1200,
                    "a" or "" => 1400,
                    "c" => 1600,
                    "f" => 1605,
                    _ => 1400
                };
            case "weapon":
                {
                    int sub = l.EndsWith('2') ? 10 : l.EndsWith('1') ? 5 : 0;
                    int baseOrd = l.Length == 0 ? 2050 : l[0] switch
                    {
                        'd' => 200,
                        'b' => 650,
                        'x' => 1350,
                        'a' => 2050,
                        'c' => 2790,
                        _ => 2050
                    };
                    return baseOrd + sub;
                }
            case "aura":
                return l == "back" ? 10 : 2950;
            default:
                return 1800;
        }
    }

    private static List<(string Layer, string EntryName)> OrderPartLayers(string slot, List<(string Layer, string EntryName)> layers)
        => layers.OrderBy(x => GetLayerZOrder(slot, x.Layer)).ToList();

    private CachedNpk LoadOrIndexNpk(string npkPath, JobDef job, string slot)
    {
        var mtime = File.GetLastWriteTimeUtc(npkPath);
        lock (_npkLock)
        {
            if (_npkCache.TryGetValue(npkPath, out var existing) && existing.LastWriteUtc == mtime)
                return existing;
        }

        var entries = ReadNpkRecords(npkPath);
        var cached = new CachedNpk
        {
            FilePath = npkPath,
            LastWriteUtc = mtime,
            Entries = entries
        };
        foreach (var e in entries)
            cached.ByName.TryAdd(e.Name, e);

        // Parse part grouping
        // Supports optional (tn) / (chn) prefixes, optional digits (for gn_body.img), and multi-char layer suffixes (a/b/c/d/dh/df/cg/xg/b1/f1/etc.)
        var rx = new Regex(@"^(\([^)]*\))?[a-z0-9_]+_(?:body|hair|cap|face|neck|coat|pants|belt|shoes)(\d*)([a-z][a-z0-9]*)?\.img$", RegexOptions.IgnoreCase);
        var grouped = new Dictionary<string, (string Tag, string Digits, List<(string Layer, string EntryName)> Layers)>(StringComparer.OrdinalIgnoreCase);

        foreach (var e in entries)
        {
            var leaf = e.Name;
            var slash = leaf.LastIndexOf('/');
            if (slash >= 0) leaf = leaf[(slash + 1)..];
            if (leaf.Contains("_mask", StringComparison.OrdinalIgnoreCase)) continue;
            if (!leaf.EndsWith(".img", StringComparison.OrdinalIgnoreCase)) continue;

            var m = rx.Match(leaf);
            if (!m.Success) continue;

            var tag = m.Groups[1].Value;
            var digits = string.IsNullOrEmpty(m.Groups[2].Value) ? "0000" : m.Groups[2].Value;
            var layer = m.Groups[3].Value.ToLowerInvariant();
            var groupKey = tag + digits;

            if (!grouped.TryGetValue(groupKey, out var info))
            {
                info = (tag, digits, new List<(string, string)>());
                grouped[groupKey] = info;
            }
            info.Layers.Add((layer, e.Name));
        }

        var partInfos = new List<AvatarPartInfo>(grouped.Count);
        var layerDict = new Dictionary<string, List<(string Layer, string EntryName)>>(StringComparer.OrdinalIgnoreCase);
        var slotLabel = SlotLabels.TryGetValue(slot, out var sl) ? sl : slot;

        foreach (var (groupKey, info) in grouped.OrderBy(k => k.Value.Tag.Length).ThenBy(k => k.Value.Digits.PadLeft(8, '0'), StringComparer.Ordinal))
        {
            layerDict[groupKey] = info.Layers;
            partInfos.Add(new AvatarPartInfo
            {
                Code = groupKey,
                TagPrefix = info.Tag,
                DisplayName = string.IsNullOrEmpty(info.Tag) ? $"{slotLabel} #{info.Digits}" : $"{info.Tag} {slotLabel} #{info.Digits}",
                Slot = slot,
                PaletteCount = 0, // Lazy probed per page
                LayerCount = info.Layers.Count,
                Layers = info.Layers.Select(x => string.IsNullOrEmpty(x.Layer) ? "a" : x.Layer).Distinct().OrderBy(x => x).ToList()
            });
        }

        cached.PartGroups[slot] = partInfos;
        cached.PartLayerEntries[slot] = layerDict;

        lock (_npkLock)
        {
            _npkCache[npkPath] = cached;
        }
        return cached;
    }

    public int ProbePartPaletteCount(string clientDir, string jobId, string slot, string code)
    {
        try
        {
            slot = NormalizeSlot(slot);
            if (slot is "aura" or "weapon" || string.IsNullOrWhiteSpace(code) || string.IsNullOrWhiteSpace(clientDir))
                return 1;
            var job = ResolveJob(jobId);
            var npkPath = GetNpkPath(clientDir, job, slot);
            if (!File.Exists(npkPath)) return 1;
            var npk = LoadOrIndexNpk(npkPath, job, slot);
            return ProbePaletteCount(npk, slot, code.Trim());
        }
        catch { return 1; }
    }

    public string SamplePartSwatchHex(string clientDir, string jobId, string slot, string code, int palette = 0)
    {
        var fallback = "#d4a843";
        try
        {
            slot = NormalizeSlot(slot);
            if (slot is "aura" or "weapon" || string.IsNullOrWhiteSpace(code) || string.IsNullOrWhiteSpace(clientDir))
                return fallback;

            var cacheKey = $"swatch|{clientDir}|{jobId}|{slot}|{code}|{palette}";
            if (_swatchCache.TryGet(cacheKey, out var cachedHex)) return cachedHex;

            var job = ResolveJob(jobId);
            var npkPath = GetNpkPath(clientDir, job, slot);
            if (!File.Exists(npkPath)) return fallback;
            var npk = LoadOrIndexNpk(npkPath, job, slot);
            var (layers, impliedPal) = ResolveSlotEntries(npk, slot, code.Trim());
            if (layers == null || layers.Count == 0)
                return fallback;

            int effPal = palette > 0 ? palette : impliedPal;
            var main = layers.FirstOrDefault(x => x.Layer == "a" || x.Layer == "").EntryName ?? layers[0].EntryName;
            var img = LoadDecodedImg(npk, main);
            if (img == null || img.Frames.Count == 0) return fallback;
            int frameRef = Math.Clamp(GetDefaultAnchorFrame(job.Id), 0, img.Frames.Count - 1);
            int res = img.ResolveIndex(frameRef);
            if (res < 0) res = img.ResolveIndex(0);
            if (res < 0) return fallback;
            var buf = DecodeFrameCropped(img, res, effPal);
            if (buf == null || buf.Bgra.Length < 4) return fallback;

            long sumR = 0, sumG = 0, sumB = 0, cnt = 0;
            long sumRAll = 0, sumGAll = 0, sumBAll = 0, cntAll = 0;
            int step = Math.Max(4, (buf.Bgra.Length / 4 / 240) * 4);
            for (int i = 0; i + 3 < buf.Bgra.Length; i += step)
            {
                int a = buf.Bgra[i + 3];
                if (a < 180) continue;
                int b = buf.Bgra[i + 0], g = buf.Bgra[i + 1], r = buf.Bgra[i + 2];
                sumRAll += r; sumGAll += g; sumBAll += b; cntAll++;
                int max = Math.Max(r, Math.Max(g, b));
                int min = Math.Min(r, Math.Min(g, b));
                int lum = (r * 3 + g * 6 + b) / 10;
                // Prefer mid-bright saturated garment pixels over black outlines or pure white highlights
                if (lum >= 35 && lum <= 225 && (max - min >= 22))
                {
                    sumR += r; sumG += g; sumB += b; cnt++;
                }
            }

            string hex;
            if (cnt >= 4)
                hex = $"#{sumR / cnt:X2}{sumG / cnt:X2}{sumB / cnt:X2}";
            else if (cntAll > 0)
                hex = $"#{sumRAll / cntAll:X2}{sumGAll / cntAll:X2}{sumBAll / cntAll:X2}";
            else
                hex = fallback;

            _swatchCache.Set(cacheKey, hex);
            return hex;
        }
        catch { return fallback; }
    }

    private readonly LruCache<string> _swatchCache = new(600);

    private int ProbePaletteCount(CachedNpk npk, string slot, string code)
    {
        try
        {
            var (entries, _) = ResolveSlotEntries(npk, slot, code);
            if (entries == null || entries.Count == 0)
                return 1;
            var main = entries.FirstOrDefault(x => x.Layer == "a" || x.Layer == "").EntryName ?? entries[0].EntryName;
            if (!npk.ByName.TryGetValue(main, out var rec)) return 1;
            if (rec.Size < 36) return 1;

            using var fs = new FileStream(npk.FilePath, FileMode.Open, FileAccess.Read, FileShare.Read);
            fs.Position = rec.Offset;
            Span<byte> hdr = stackalloc byte[36];
            int read = fs.Read(hdr);
            if (read < 36 || !hdr[..16].SequenceEqual(ImgMagic)) return 1;
            uint version = BitConverter.ToUInt32(hdr.Slice(24, 4));
            if (version == 6)
            {
                uint palCnt = BitConverter.ToUInt32(hdr.Slice(32, 4));
                return Math.Clamp((int)palCnt, 1, 64);
            }
            return 1;
        }
        catch
        {
            return 1;
        }
    }

    private static List<NpkEntry> ReadNpkRecords(string path)
    {
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        var fileLen = fs.Length;
        if (fileLen < 20) return [];
        using var br = new BinaryReader(fs, Encoding.Latin1, leaveOpen: true);
        var magic = br.ReadBytes(16);
        if (!magic.AsSpan().SequenceEqual(NpkMagic)) return [];
        uint count = br.ReadUInt32();
        long tableEnd = 20L + count * 264L;
        if (count > 200000 || tableEnd > fileLen) return [];

        var table = br.ReadBytes((int)(count * 264));
        var list = new List<NpkEntry>((int)count);
        var nameBuf = new byte[256];
        for (int i = 0; i < count; i++)
        {
            int b = i * 264;
            uint off = BitConverter.ToUInt32(table, b);
            uint sz = BitConverter.ToUInt32(table, b + 4);
            if (off < tableEnd || (long)off + sz > fileLen) continue;
            int nul = 256;
            for (int j = 0; j < 256; j++)
            {
                byte dec = (byte)(table[b + 8 + j] ^ NpkXorKey[j]);
                if (dec == 0) { nul = j; break; }
                nameBuf[j] = dec;
            }
            var name = Cp949.GetString(nameBuf, 0, nul).ToLowerInvariant();
            list.Add(new NpkEntry(name, off, sz));
        }
        return list;
    }

    private DecodedImg? LoadDecodedImg(CachedNpk npk, string entryName)
    {
        var imgKey = $"{npk.FilePath}|{entryName}";
        if (_imgCache.TryGet(imgKey, out var cached)) return cached;

        if (!npk.ByName.TryGetValue(entryName, out var rec)) return null;
        byte[] data;
        using (var fs = new FileStream(npk.FilePath, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            fs.Position = rec.Offset;
            data = new byte[rec.Size];
            fs.ReadExactly(data);
        }

        var img = ParseImg(data);
        if (img != null) _imgCache.Set(imgKey, img);
        return img;
    }

    public static bool TryDecodeImgFirstFramePng(byte[] imgBytes, int paletteIdx, out byte[] pngBytes, out int version, out int frameCount)
    {
        pngBytes = EmptyTransparentPng;
        version = 0;
        frameCount = 0;
        var img = ParseImg(imgBytes);
        if (img == null) return false;
        version = img.Version;
        frameCount = img.Frames.Count;
        if (frameCount == 0) return false;
        int r0 = img.ResolveIndex(0);
        if (r0 < 0) return false;
        var buf = DecodeFrameCropped(img, r0, paletteIdx);
        if (buf == null || buf.W <= 0 || buf.H <= 0) return false;
        pngBytes = EncodePng(buf.Bgra, buf.W, buf.H);
        return true;
    }

    private static DecodedImg? ParseImg(byte[] data)
    {
        if (data.Length < 32 || !data.AsSpan(0, 16).SequenceEqual(ImgMagic)) return null;
        int tblLen = BitConverter.ToInt32(data, 16);
        // reserved at 20
        int version = BitConverter.ToInt32(data, 24);
        int imgCnt = BitConverter.ToInt32(data, 28);
        if (imgCnt < 0 || imgCnt > 20000) return null;

        var img = new DecodedImg { Version = version };
        int pos = 32;

        if (version == 2)
        {
            if (pos + tblLen > data.Length) return null;
            for (int i = 0; i < imgCnt; i++)
            {
                if (pos + 8 > data.Length) return null;
                int kind = BitConverter.ToInt32(data, pos);
                int comp = BitConverter.ToInt32(data, pos + 4);
                if (kind == FMT_LINK)
                {
                    img.Frames.Add(new FrameEntry { Kind = kind, Comp = comp, LinkTo = comp });
                    pos += 8;
                }
                else
                {
                    if (pos + 36 > data.Length) return null;
                    img.Frames.Add(ReadRawFrameHeader(data, pos, kind, comp));
                    pos += 36;
                }
            }
            ReadRawFramePayloads(data, img.Frames, pos);
            return img;
        }

        if (version is 4 or 6)
        {
            int palCnt = 1;
            if (version == 6)
            {
                if (pos + 4 > data.Length) return null;
                palCnt = BitConverter.ToInt32(data, pos);
                pos += 4;
            }
            if (palCnt < 0 || palCnt > 512) return null;
            for (int p = 0; p < palCnt; p++)
            {
                if (pos + 4 > data.Length) return null;
                int ncol = BitConverter.ToInt32(data, pos);
                pos += 4;
                if (ncol < 0 || ncol > 256 || pos + ncol * 4 > data.Length) return null;
                var pal = new byte[ncol * 4];
                Buffer.BlockCopy(data, pos, pal, 0, pal.Length);
                img.Palettes.Add(pal);
                pos += pal.Length;
            }
            if (pos + tblLen > data.Length) return null;
            for (int i = 0; i < imgCnt; i++)
            {
                if (pos + 8 > data.Length) return null;
                int kind = BitConverter.ToInt32(data, pos);
                int comp = BitConverter.ToInt32(data, pos + 4);
                if (kind == FMT_LINK)
                {
                    img.Frames.Add(new FrameEntry { Kind = kind, Comp = comp, LinkTo = comp });
                    pos += 8;
                }
                else
                {
                    if (pos + 36 > data.Length) return null;
                    img.Frames.Add(ReadRawFrameHeader(data, pos, kind, comp));
                    pos += 36;
                }
            }
            ReadRawFramePayloads(data, img.Frames, pos);
            return img;
        }

        if (version == 5)
        {
            if (data.Length < 44) return null;
            int ddsCnt = BitConverter.ToInt32(data, 32);
            // fileSz at 36
            int palCnt = BitConverter.ToInt32(data, 40);
            pos = 44;
            if (palCnt > 0)
            {
                if (palCnt > 512 || pos + palCnt * 4 > data.Length) return null;
                var pal = new byte[palCnt * 4];
                Buffer.BlockCopy(data, pos, pal, 0, pal.Length);
                img.Palettes.Add(pal);
                pos += pal.Length;
            }
            if (ddsCnt < 0 || ddsCnt > 2048 || pos + ddsCnt * 28 > data.Length) return null;
            var ddsMeta = new (int Fmt, int CompLen, int RawLen, int W, int H)[ddsCnt];
            for (int d = 0; d < ddsCnt; d++)
            {
                ddsMeta[d] = (
                    BitConverter.ToInt32(data, pos + 4),
                    BitConverter.ToInt32(data, pos + 12),
                    BitConverter.ToInt32(data, pos + 16),
                    BitConverter.ToInt32(data, pos + 20),
                    BitConverter.ToInt32(data, pos + 24));
                pos += 28;
            }
            int expectedEnd = pos + tblLen;
            if (expectedEnd > data.Length) return null;
            for (int i = 0; i < imgCnt; i++)
            {
                if (pos + 8 > data.Length) return null;
                int kind = BitConverter.ToInt32(data, pos);
                int comp = BitConverter.ToInt32(data, pos + 4);
                if (kind == FMT_LINK)
                {
                    img.Frames.Add(new FrameEntry { Kind = kind, Comp = comp, LinkTo = comp });
                    pos += 8;
                }
                else if (comp == COMP_DDS)
                {
                    if (pos + 64 > data.Length) return null;
                    var fe = ReadRawFrameHeader(data, pos, kind, comp);
                    fe.DdsIdx = BitConverter.ToInt32(data, pos + 40);
                    fe.Left = BitConverter.ToInt32(data, pos + 44);
                    fe.Top = BitConverter.ToInt32(data, pos + 48);
                    fe.Right = BitConverter.ToInt32(data, pos + 52);
                    fe.Bottom = BitConverter.ToInt32(data, pos + 56);
                    fe.RotateFlag = BitConverter.ToInt32(data, pos + 60);
                    img.Frames.Add(fe);
                    pos += 64;
                }
                else
                {
                    if (pos + 36 > data.Length) return null;
                    img.Frames.Add(ReadRawFrameHeader(data, pos, kind, comp));
                    pos += 36;
                }
            }
            pos = expectedEnd;
            for (int d = 0; d < ddsCnt; d++)
            {
                var dm = ddsMeta[d];
                if (dm.CompLen < 0 || pos + dm.CompLen > data.Length) return null;
                var blob = new byte[dm.CompLen];
                Buffer.BlockCopy(data, pos, blob, 0, dm.CompLen);
                img.DdsEntries.Add(new DdsEntry { Fmt = dm.Fmt, CompLen = dm.CompLen, RawLen = dm.RawLen, W = dm.W, H = dm.H, Blob = blob });
                pos += dm.CompLen;
            }
            ReadRawFramePayloads(data, img.Frames, pos);
            return img;
        }

        return null;
    }

    private static FrameEntry ReadRawFrameHeader(byte[] data, int pos, int kind, int comp) => new()
    {
        Kind = kind,
        Comp = comp,
        W = BitConverter.ToInt32(data, pos + 8),
        H = BitConverter.ToInt32(data, pos + 12),
        DataLen = BitConverter.ToInt32(data, pos + 16),
        X = BitConverter.ToInt32(data, pos + 20),
        Y = BitConverter.ToInt32(data, pos + 24),
        MaxW = BitConverter.ToInt32(data, pos + 28),
        MaxH = BitConverter.ToInt32(data, pos + 32)
    };

    private static void ReadRawFramePayloads(byte[] data, List<FrameEntry> frames, int pos)
    {
        foreach (var f in frames)
        {
            if (!f.IsRaw) continue;
            if (f.DataLen <= 0 || pos + f.DataLen > data.Length)
            {
                pos += Math.Max(0, f.DataLen);
                continue;
            }
            f.RawBlob = new byte[f.DataLen];
            Buffer.BlockCopy(data, pos, f.RawBlob, 0, f.DataLen);
            pos += f.DataLen;
        }
    }

    private static RgbaBuffer? DecodeFrameCropped(DecodedImg img, int resolvedIdx, int paletteIdx)
    {
        var f = img.Frames[resolvedIdx];
        if (f.W <= 0 || f.H <= 0) return null;

        if (f.IsDds)
        {
            if (f.DdsIdx < 0 || f.DdsIdx >= img.DdsEntries.Count) return null;
            RgbaBuffer? sheet;
            lock (img.Sync)
            {
                if (!img.DdsCache.TryGetValue(f.DdsIdx, out sheet))
                {
                    var d = img.DdsEntries[f.DdsIdx];
                    byte[] raw = d.Blob;
                    if (d.CompLen != d.RawLen || (d.Blob.Length > 0 && d.Blob[0] == 0x78))
                    {
                        try
                        {
                            raw = ZlibDecompress(d.Blob);
                        }
                        catch
                        {
                            raw = d.Blob;
                        }
                        if (d.RawLen > 0 && raw.Length != d.RawLen && d.Blob.Length == d.RawLen)
                            raw = d.Blob;
                    }
                    sheet = DecodeDdsToBgra(raw, d.Fmt, d.W, d.H);
                    if (sheet == null) return null;
                    img.DdsCache[f.DdsIdx] = sheet;
                }
            }
            return CropAndRotate(sheet, f.Left, f.Top, f.Right, f.Bottom, f.W, f.H, f.RotateFlag);
        }

        if (f.RawBlob.Length == 0) return null;
        byte[] pixels;
        if (f.Comp == COMP_ZLIB)
        {
            try { pixels = ZlibDecompress(f.RawBlob); }
            catch { return null; }
        }
        else if (f.Comp == COMP_NONE)
        {
            pixels = f.RawBlob;
        }
        else return null;

        if (img.Version is 4 or 6 && img.Palettes.Count > 0)
        {
            var pal = img.Palettes[Math.Abs(paletteIdx) % img.Palettes.Count];
            int palCount = pal.Length / 4;
            if (pixels.Length != f.W * f.H || palCount == 0) return null;
            var bgra = new byte[f.W * f.H * 4];
            for (int i = 0; i < pixels.Length; i++)
            {
                int ci = pixels[i];
                if (ci >= palCount) ci = 0;
                int p = ci * 4;
                int o = i * 4;
                // DNF palette bytes are RGBA -> convert to BGRA
                bgra[o + 0] = pal[p + 2];
                bgra[o + 1] = pal[p + 1];
                bgra[o + 2] = pal[p + 0];
                bgra[o + 3] = pal[p + 3];
            }
            return new RgbaBuffer(f.W, f.H, bgra);
        }

        return DecodeRawBgra(pixels, f.Kind, f.W, f.H);
    }

    private static byte[] ZlibDecompress(byte[] compressed)
    {
        using var msIn = new MemoryStream(compressed);
        using var zs = new ZLibStream(msIn, CompressionMode.Decompress);
        using var msOut = new MemoryStream();
        zs.CopyTo(msOut);
        return msOut.ToArray();
    }

    private static RgbaBuffer? DecodeRawBgra(byte[] raw, int fmt, int w, int h)
    {
        if (fmt == FMT_ARGB8888)
        {
            if (raw.Length < w * h * 4) return null;
            var outBuf = new byte[w * h * 4];
            Buffer.BlockCopy(raw, 0, outBuf, 0, outBuf.Length);
            return new RgbaBuffer(w, h, outBuf);
        }
        if (fmt == FMT_ARGB1555)
        {
            if (raw.Length < w * h * 2) return null;
            var outBuf = new byte[w * h * 4];
            for (int i = 0; i < w * h; i++)
            {
                ushort v = BitConverter.ToUInt16(raw, i * 2);
                byte a = (byte)(((v >> 15) & 1) * 255);
                byte r = (byte)(((v >> 10) & 31) * 255 / 31);
                byte g = (byte)(((v >> 5) & 31) * 255 / 31);
                byte b = (byte)((v & 31) * 255 / 31);
                int o = i * 4;
                outBuf[o + 0] = b; outBuf[o + 1] = g; outBuf[o + 2] = r; outBuf[o + 3] = a;
            }
            return new RgbaBuffer(w, h, outBuf);
        }
        if (fmt == FMT_ARGB4444)
        {
            if (raw.Length < w * h * 2) return null;
            var outBuf = new byte[w * h * 4];
            for (int i = 0; i < w * h; i++)
            {
                ushort v = BitConverter.ToUInt16(raw, i * 2);
                byte a = (byte)(((v >> 12) & 15) * 17);
                byte r = (byte)(((v >> 8) & 15) * 17);
                byte g = (byte)(((v >> 4) & 15) * 17);
                byte b = (byte)((v & 15) * 17);
                int o = i * 4;
                outBuf[o + 0] = b; outBuf[o + 1] = g; outBuf[o + 2] = r; outBuf[o + 3] = a;
            }
            return new RgbaBuffer(w, h, outBuf);
        }
        return null;
    }

    private static RgbaBuffer? DecodeDdsToBgra(byte[] raw, int fmt, int w, int h)
    {
        int offset = 0;
        if (raw.Length >= 128 && raw[0] == 'D' && raw[1] == 'D' && raw[2] == 'S' && raw[3] == ' ')
        {
            int hdrSz = BitConverter.ToInt32(raw, 4);
            if (hdrSz == 124)
            {
                int dwH = BitConverter.ToInt32(raw, 12);
                int dwW = BitConverter.ToInt32(raw, 16);
                string fourcc = Encoding.ASCII.GetString(raw, 84, 4);
                offset = 128;
                if (fourcc == "DXT1") fmt = FMT_DXT1;
                else if (fourcc == "DXT3") fmt = FMT_DXT3;
                else if (fourcc == "DXT5") fmt = FMT_DXT5;
                if (dwW > 0 && dwH > 0) { w = dwW; h = dwH; }
            }
        }

        if (fmt is FMT_ARGB8888 or FMT_ARGB1555 or FMT_ARGB4444)
        {
            var slice = offset > 0 ? raw[offset..] : raw;
            return DecodeRawBgra(slice, fmt, w, h);
        }

        int bw = Math.Max(1, (w + 3) / 4);
        int bh = Math.Max(1, (h + 3) / 4);
        int blockSize = fmt == FMT_DXT1 ? 8 : 16;
        if (fmt is not (FMT_DXT1 or FMT_DXT3 or FMT_DXT5)) return null;
        if (raw.Length - offset < bw * bh * blockSize) return null;

        var bgra = new byte[w * h * 4];
        Span<byte> rPal = stackalloc byte[4];
        Span<byte> gPal = stackalloc byte[4];
        Span<byte> bPal = stackalloc byte[4];
        Span<byte> aPal = stackalloc byte[8];

        int pos = offset;
        for (int by = 0; by < bh; by++)
        {
            for (int bx = 0; bx < bw; bx++)
            {
                int alphaOff = pos;
                int colorOff = fmt == FMT_DXT1 ? pos : pos + 8;

                ushort c0 = BitConverter.ToUInt16(raw, colorOff);
                ushort c1 = BitConverter.ToUInt16(raw, colorOff + 2);
                Rgb565(c0, out rPal[0], out gPal[0], out bPal[0]);
                Rgb565(c1, out rPal[1], out gPal[1], out bPal[1]);

                bool gt = c0 > c1;
                if (fmt == FMT_DXT1 && !gt)
                {
                    rPal[2] = (byte)((rPal[0] + rPal[1]) / 2);
                    gPal[2] = (byte)((gPal[0] + gPal[1]) / 2);
                    bPal[2] = (byte)((bPal[0] + bPal[1]) / 2);
                    rPal[3] = gPal[3] = bPal[3] = 0;
                }
                else
                {
                    rPal[2] = (byte)((2 * rPal[0] + rPal[1] + 1) / 3);
                    gPal[2] = (byte)((2 * gPal[0] + gPal[1] + 1) / 3);
                    bPal[2] = (byte)((2 * bPal[0] + bPal[1] + 1) / 3);
                    rPal[3] = (byte)((rPal[0] + 2 * rPal[1] + 1) / 3);
                    gPal[3] = (byte)((gPal[0] + 2 * gPal[1] + 1) / 3);
                    bPal[3] = (byte)((bPal[0] + 2 * bPal[1] + 1) / 3);
                }

                uint cBits = BitConverter.ToUInt32(raw, colorOff + 4);
                ulong aBits5 = 0;
                if (fmt == FMT_DXT5)
                {
                    byte a0 = raw[alphaOff];
                    byte a1 = raw[alphaOff + 1];
                    aPal[0] = a0; aPal[1] = a1;
                    if (a0 > a1)
                    {
                        aPal[2] = (byte)((6 * a0 + 1 * a1) / 7);
                        aPal[3] = (byte)((5 * a0 + 2 * a1) / 7);
                        aPal[4] = (byte)((4 * a0 + 3 * a1) / 7);
                        aPal[5] = (byte)((3 * a0 + 4 * a1) / 7);
                        aPal[6] = (byte)((2 * a0 + 5 * a1) / 7);
                        aPal[7] = (byte)((1 * a0 + 6 * a1) / 7);
                    }
                    else
                    {
                        aPal[2] = (byte)((4 * a0 + 1 * a1) / 5);
                        aPal[3] = (byte)((3 * a0 + 2 * a1) / 5);
                        aPal[4] = (byte)((2 * a0 + 3 * a1) / 5);
                        aPal[5] = (byte)((1 * a0 + 4 * a1) / 5);
                        aPal[6] = 0;
                        aPal[7] = 255;
                    }
                    for (int k = 0; k < 6; k++)
                        aBits5 |= ((ulong)raw[alphaOff + 2 + k]) << (k * 8);
                }

                for (int py = 0; py < 4; py++)
                {
                    int y = by * 4 + py;
                    if (y >= h) continue;
                    for (int px = 0; px < 4; px++)
                    {
                        int x = bx * 4 + px;
                        if (x >= w) continue;
                        int pi = py * 4 + px;
                        int ci = (int)((cBits >> (pi * 2)) & 3);
                        byte a = 255;
                        if (fmt == FMT_DXT1)
                        {
                            if (!gt && ci == 3) a = 0;
                        }
                        else if (fmt == FMT_DXT3)
                        {
                            byte ab = raw[alphaOff + (pi >> 1)];
                            a = (byte)(((pi & 1) == 0 ? (ab & 0xF) : (ab >> 4)) * 17);
                        }
                        else if (fmt == FMT_DXT5)
                        {
                            int ai = (int)((aBits5 >> (pi * 3)) & 7);
                            a = aPal[ai];
                        }
                        int o = (y * w + x) * 4;
                        bgra[o + 0] = bPal[ci];
                        bgra[o + 1] = gPal[ci];
                        bgra[o + 2] = rPal[ci];
                        bgra[o + 3] = a;
                    }
                }

                pos += blockSize;
            }
        }
        return new RgbaBuffer(w, h, bgra);
    }

    private static void Rgb565(ushort c, out byte r, out byte g, out byte b)
    {
        int r5 = (c >> 11) & 0x1F;
        int g6 = (c >> 5) & 0x3F;
        int b5 = c & 0x1F;
        r = (byte)((r5 << 3) | (r5 >> 2));
        g = (byte)((g6 << 2) | (g6 >> 4));
        b = (byte)((b5 << 3) | (b5 >> 2));
    }

    private static RgbaBuffer? CropAndRotate(RgbaBuffer sheet, int left, int top, int right, int bottom, int targetW, int targetH, int rotateFlag)
    {
        int cw = right - left;
        int ch = bottom - top;
        if (cw <= 0 || ch <= 0 || left < 0 || top < 0 || right > sheet.W || bottom > sheet.H) return null;

        var cropped = new byte[cw * ch * 4];
        for (int y = 0; y < ch; y++)
        {
            Buffer.BlockCopy(sheet.Bgra, ((top + y) * sheet.W + left) * 4, cropped, y * cw * 4, cw * 4);
        }

        bool rotate90Ccw = rotateFlag != 0 && (cw == targetH && ch == targetW && targetW != targetH || rotateFlag == 1);
        if (rotate90Ccw)
        {
            // Rotate 90 degrees CCW (matches PIL Image.Transpose.ROTATE_90)
            int nw = ch;
            int nh = cw;
            var rotated = new byte[nw * nh * 4];
            for (int y = 0; y < ch; y++)
            {
                for (int x = 0; x < cw; x++)
                {
                    int nx = y;
                    int ny = cw - 1 - x;
                    int src = (y * cw + x) * 4;
                    int dst = (ny * nw + nx) * 4;
                    rotated[dst + 0] = cropped[src + 0];
                    rotated[dst + 1] = cropped[src + 1];
                    rotated[dst + 2] = cropped[src + 2];
                    rotated[dst + 3] = cropped[src + 3];
                }
            }
            return new RgbaBuffer(nw, nh, rotated);
        }
        return new RgbaBuffer(cw, ch, cropped);
    }

    private static void AlphaBlit(byte[] dst, int dstW, int dstH, RgbaBuffer src, int ox, int oy, bool additive = false)
    {
        for (int sy = 0; sy < src.H; sy++)
        {
            int dy = oy + sy;
            if ((uint)dy >= (uint)dstH) continue;
            for (int sx = 0; sx < src.W; sx++)
            {
                int dx = ox + sx;
                if ((uint)dx >= (uint)dstW) continue;
                int si = (sy * src.W + sx) * 4;
                int sa = src.Bgra[si + 3];
                if (sa == 0) continue;

                int di = (dy * dstW + dx) * 4;
                if (additive)
                {
                    dst[di + 0] = (byte)Math.Min(255, dst[di + 0] + src.Bgra[si + 0] * sa / 255);
                    dst[di + 1] = (byte)Math.Min(255, dst[di + 1] + src.Bgra[si + 1] * sa / 255);
                    dst[di + 2] = (byte)Math.Min(255, dst[di + 2] + src.Bgra[si + 2] * sa / 255);
                    dst[di + 3] = (byte)Math.Min(255, dst[di + 3] + sa);
                }
                else if (sa == 255)
                {
                    dst[di + 0] = src.Bgra[si + 0];
                    dst[di + 1] = src.Bgra[si + 1];
                    dst[di + 2] = src.Bgra[si + 2];
                    dst[di + 3] = 255;
                }
                else
                {
                    int da = dst[di + 3];
                    int invSa = 255 - sa;
                    int outA = sa + (da * invSa + 127) / 255;
                    if (outA == 0) continue;
                    dst[di + 0] = (byte)((src.Bgra[si + 0] * sa + dst[di + 0] * da * invSa / 255 + outA / 2) / outA);
                    dst[di + 1] = (byte)((src.Bgra[si + 1] * sa + dst[di + 1] * da * invSa / 255 + outA / 2) / outA);
                    dst[di + 2] = (byte)((src.Bgra[si + 2] * sa + dst[di + 2] * da * invSa / 255 + outA / 2) / outA);
                    dst[di + 3] = (byte)outA;
                }
            }
        }
    }

    private static void BlitScaledNearest(byte[] dst, int dstW, int dstH, byte[] src, int srcW, int srcH, int ox, int oy, int dw, int dh)
    {
        for (int y = 0; y < dh; y++)
        {
            int dy = oy + y;
            if ((uint)dy >= (uint)dstH) continue;
            int sy = Math.Min(srcH - 1, (int)((long)y * srcH / dh));
            for (int x = 0; x < dw; x++)
            {
                int dx = ox + x;
                if ((uint)dx >= (uint)dstW) continue;
                int sx = Math.Min(srcW - 1, (int)((long)x * srcW / dw));
                int si = (sy * srcW + sx) * 4;
                int di = (dy * dstW + dx) * 4;
                dst[di + 0] = src[si + 0];
                dst[di + 1] = src[si + 1];
                dst[di + 2] = src[si + 2];
                dst[di + 3] = src[si + 3];
            }
        }
    }

    private static byte[] EncodePng(byte[] bgra, int width, int height)
    {
        using var bmp = new Bitmap(width, height, PixelFormat.Format32bppArgb);
        var data = bmp.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
        try
        {
            if (data.Stride == width * 4)
            {
                Marshal.Copy(bgra, 0, data.Scan0, bgra.Length);
            }
            else
            {
                for (int y = 0; y < height; y++)
                    Marshal.Copy(bgra, y * width * 4, data.Scan0 + y * data.Stride, width * 4);
            }
        }
        finally
        {
            bmp.UnlockBits(data);
        }
        using var ms = new MemoryStream();
        bmp.Save(ms, ImageFormat.Png);
        return ms.ToArray();
    }

    private static byte[] CreateEmptyPng(int w, int h)
        => EncodePng(new byte[w * h * 4], w, h);
}
