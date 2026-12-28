using System.Text.Json;
using System.Text.Json.Serialization;

namespace DFO115USLauncher.Models;

public sealed class LauncherConfig
{
    public string ServerRootDir { get; set; } = @"D:\DNF project\service\115US服务端";
    public string ClientDir { get; set; } = @"D:\DNF\client\115US\DFO115US";
    public string ActiveDbPath { get; set; } = "";
    public string LaunchMode { get; set; } = "direct"; // direct | sandbox_replay | sandbox_resident | http_core
    public string GraphicsApi { get; set; } = "dx11"; // dx11 | dx9
    public string CloseAction { get; set; } = "minimize"; // minimize | exit
    public bool ShowMainWindowOnGameExit { get; set; } = true;
    public bool AutoStopServerOnGameExit { get; set; } = true;
    public bool AutoBackupBeforeGmWrite { get; set; } = true;
    public int HttpPort { get; set; } = 11580;
    public LaunchArgsConfig LaunchArgs { get; set; } = new();
}

public sealed class LaunchArgsConfig
{
    public string AppUniqueId { get; set; } = "9";
    public string ChannelServerIp { get; set; } = "127.0.0.1";
    public int ChannelServerPort { get; set; } = 31155;
    public string UserId { get; set; } = "LAB115_ACCOUNT";
    public string UserPassword { get; set; } = "Lab115-Only-Test-9";
    public string ScreenMode { get; set; } = "0";
    public string SiteType { get; set; } = "0";
    public string UserAge { get; set; } = "0";
    public string UserSex { get; set; } = "0";
    public string IsUseMouseSecurity { get; set; } = "0";
    public string BuildInfo { get; set; } = "2";
    public string ServiceId { get; set; } = "0";
    public string ChannelingCode { get; set; } = "0";
    public string VarArg1 { get; set; } = "0";
    public string VarArg2 { get; set; } = "0";
}

public sealed class DbCandidate
{
    public string Label { get; set; } = "";
    public string Path { get; set; } = "";
    public string Category { get; set; } = "";
    public long SizeBytes { get; set; }
    public string LastModified { get; set; } = "";
    public bool IsProtectedSnapshot { get; set; }
}

public sealed class GmAccount
{
    public long Id { get; set; }
    public string Name { get; set; } = "";
    public long Rounds { get; set; }
    public int CharacterCount { get; set; }
    public int? Option198 { get; set; }
    public int OptionCount { get; set; }
}

public sealed class GmCharacter
{
    public long Id { get; set; }
    public long AccountId { get; set; }
    public string AccountName { get; set; } = "";
    public string Name { get; set; } = "";
    public int Level { get; set; }
    public int X { get; set; }
    public int Y { get; set; }
    public int? Town { get; set; }
    public int? Area { get; set; }
    public int? NativeX { get; set; }
    public int? NativeY { get; set; }
    public long? PosRevision { get; set; }
    public GmVitals? Vitals { get; set; }
    public GmBirth? Birth { get; set; }
    public GmCharacterProfile? Profile { get; set; }
    public GmCharacterStats? Stats { get; set; }
}

public sealed class GmCharacterProfile
{
    public int Job { get; set; }
    public int GrowType { get; set; }
    public int Adv { get; set; }
    public int Awakening { get; set; }
    public int Level { get; set; } = 1;
    public long Exp { get; set; }
    public long Gold { get; set; } = 100000;
    public long Cera { get; set; }
    public long Fame { get; set; }
    public int FatigueUsed { get; set; }
    public int FatigueMax { get; set; } = 156;
    public int ActiveSkillTree { get; set; }
    public int Sp { get; set; }
    public int Tp { get; set; }
}

public sealed class GmCharacterStats
{
    public bool Enabled { get; set; }
    public long HpMax { get; set; } = 5200;
    public long MpMax { get; set; } = 4800;
    public int Str { get; set; } = 1015;
    public int Intl { get; set; } = 1015;
    public int Vit { get; set; } = 985;
    public int Spr { get; set; } = 985;
    public int ElemFire { get; set; }
    public int ElemWater { get; set; }
    public int ElemLight { get; set; } = 200;
    public int ElemDark { get; set; } = -200;
    public int MoveSpeed { get; set; } = 8500;
    public int AttackSpeed { get; set; } = 8500;
    public int CastSpeed { get; set; } = 7000;
    public int HitRecovery { get; set; } = 6000;
    public int JumpPower { get; set; } = 4300;
    public int InventoryLimit { get; set; } = 480000;
}

public sealed class LiveGmSyncResult
{
    public bool Attempted { get; set; }
    public bool Online { get; set; }
    public bool Pushed { get; set; }
    public long ActiveRoleId { get; set; }
    public string Scope { get; set; } = "";
    public List<string> Packets { get; set; } = [];
    public string Note { get; set; } = "";
    public string Message { get; set; } = "";
}

public sealed class GmQuestEntry
{
    public long RoleId { get; set; }
    public int QuestId { get; set; }
    public string Title { get; set; } = "";
    public int MinLevel { get; set; } = 1;
    public long ExpReward { get; set; }
    public long GoldReward { get; set; }
    public string Status { get; set; } = "available"; // available | active | completed
    public long Progress { get; set; }
    public long UpdatedUtcMs { get; set; }
}

public sealed class GmVitals
{
    public long Hp { get; set; }
    public long HpMax { get; set; }
    public long Mp { get; set; }
    public long MpMax { get; set; }
    public long Revision { get; set; }
    public string Ruleset { get; set; } = "";
}

public sealed class GmBirth
{
    public int Route { get; set; }
    public int Stage { get; set; }
    public long Attempts { get; set; }
    public long Revision { get; set; }
    public string AttemptId { get; set; } = "";
    public string ClearEventId { get; set; } = "";
}

public sealed class GmInventoryItem
{
    public long RoleId { get; set; }
    public int Slot { get; set; }
    public long TemplateId { get; set; }
    public long Data { get; set; }
    public int Durability { get; set; }
    public long Revision { get; set; }
    public string Space { get; set; } = "bag"; // bag | equip
}

public sealed class GmTutorialFlag
{
    public long RoleId { get; set; }
    public int GuideIndex { get; set; }
    public bool Completed { get; set; }
}

public sealed class GmOptionItem
{
    public long AccountId { get; set; }
    public int Index { get; set; }
    public int Value { get; set; }
    public long Revision { get; set; }
}

public sealed class DbBackupEntry
{
    public string FileName { get; set; } = "";
    public string Path { get; set; } = "";
    public long SizeBytes { get; set; }
    public string CreatedAt { get; set; } = "";
    public string Sha256 { get; set; } = "";
}

public sealed class GmDatabaseSnapshot
{
    public string DbPath { get; set; } = "";
    public bool Exists { get; set; }
    public int AppId { get; set; }
    public string AppIdHex { get; set; } = "";
    public int SchemaVersion { get; set; }
    public string IntegrityCheck { get; set; } = "";
    public bool IsSupported115Us { get; set; }
    public string Sha256 { get; set; } = "";
    public List<string> Tables { get; set; } = new();
    public List<GmAccount> Accounts { get; set; } = new();
    public List<GmCharacter> Characters { get; set; } = new();
    public List<GmInventoryItem> Inventory { get; set; } = new();
    public List<GmInventoryItem> AvatarInventory { get; set; } = new();
    public List<GmInventoryItem> Equipment { get; set; } = new();
    public int MisplacedItemCount { get; set; }
    public List<GmTutorialFlag> Tutorials { get; set; } = new();
    public List<GmQuestEntry> Quests { get; set; } = new();
    public List<GmOptionItem> Options { get; set; } = new();
    public List<DbBackupEntry> Backups { get; set; } = new();
}

public sealed class ModFileMapping
{
    public string SourceRelPath { get; set; } = "";
    public string TargetRelPath { get; set; } = ""; // Relative to ClientDir
    public string ModFileSha256 { get; set; } = "";
    public string? BackupRelPath { get; set; }
    public string? OriginalSha256 { get; set; }
    public bool ExistedBefore { get; set; }
}

public sealed class ModEntry
{
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string Category { get; set; } = "npk"; // npk | sound | plugin | patch
    public string Version { get; set; } = "1.0";
    public string Description { get; set; } = "";
    public bool Enabled { get; set; }
    public int Priority { get; set; } = 100;
    public string ImportedAt { get; set; } = "";
    public long TotalBytes { get; set; }
    public string StorageDir { get; set; } = "";
    public List<ModFileMapping> Files { get; set; } = new();
    public List<string> Conflicts { get; set; } = new();
}

public sealed class ModManifest
{
    public int FormatVersion { get; set; } = 1;
    public List<ModEntry> Mods { get; set; } = new();
}

public sealed class ClientModScan
{
    public string ClientDir { get; set; } = "";
    public bool ClientValid { get; set; }
    public int ImagePacks2Count { get; set; }
    public int SoundPacksCount { get; set; }
    public int PluginsCount { get; set; }
    public List<ClientPluginFile> Plugins { get; set; } = new();
    public NgsStubConfig NgsStub { get; set; } = new();
    public List<ModEntry> ManagedMods { get; set; } = new();
    public List<ModConflict> Conflicts { get; set; } = new();
    public List<ClientCoreFileStatus> CoreFiles { get; set; } = new();
}

public sealed class ClientPluginFile
{
    public string Name { get; set; } = "";
    public string FullPath { get; set; } = "";
    public bool Enabled { get; set; }
    public long SizeBytes { get; set; }
    public string Sha256 { get; set; } = "";
}

public sealed class ModConflict
{
    public string TargetRelPath { get; set; } = "";
    public List<string> ModNames { get; set; } = new();
}

public sealed class ClientCoreFileStatus
{
    public string Name { get; set; } = "";
    public bool Exists { get; set; }
    public long SizeBytes { get; set; }
    public string Sha256 { get; set; } = "";
    public string Note { get; set; } = "";
}

public sealed class NgsStubConfig
{
    public bool Exists { get; set; }
    public string FilePath { get; set; } = "";
    public bool NgClientAesExists { get; set; }
    public bool NgClientStubDeployed { get; set; }
    public bool NgClientOrigBackupExists { get; set; }
    public long NgClientAesSize { get; set; }
    public string NgClientAesSha256 { get; set; } = "";
    public string Flag5 { get; set; } = "0";
    public bool NetIsolate { get; set; } = true;
    public bool FastChannelSelect { get; set; } = true;
    public bool ImeFix { get; set; } = true;
    public bool HighDpi { get; set; } = true;
    public bool PluginsEnabled { get; set; } = true;
    public string PluginsDir { get; set; } = "plugins";
    public string RawContent { get; set; } = "";
}

public sealed class PreflightItem
{
    public string Key { get; set; } = "";
    public string Title { get; set; } = "";
    public string Status { get; set; } = "ok"; // ok | warn | fail
    public string Detail { get; set; } = "";
}

public sealed class ServiceStatusSnapshot
{
    public bool HttpCoreRunning { get; set; }
    public int? HttpCorePid { get; set; }
    public int HttpPort { get; set; }
    public string HttpHealthJson { get; set; } = "";
    public bool NativeServiceRunning { get; set; }
    public int? NativeServicePid { get; set; }
    public bool DfoProcessRunning { get; set; }
    public int? DfoPid { get; set; }
    public bool Port31155Open { get; set; }
    public bool Port31156Open { get; set; }
    public bool Port31165Open { get; set; }
    public bool Port31166Open { get; set; }
    public List<SandboxInstanceInfo> Sandboxes { get; set; } = new();
    public List<PreflightItem> Preflight { get; set; } = new();
    public string LaunchCommandPreview { get; set; } = "";
    public string LiveNativeDbPath { get; set; } = "";
}

public sealed class SandboxInstanceInfo
{
    public string Id { get; set; } = "";
    public string Status { get; set; } = "";
    public string Created { get; set; } = "";
}

public sealed class BridgeRequest
{
    public string Id { get; set; } = "";
    public string Action { get; set; } = "";
    public JsonElement Payload { get; set; }
}

public sealed class BridgeResponse
{
    public string Id { get; set; } = "";
    public bool Ok { get; set; }
    public object? Data { get; set; }
    public string? Error { get; set; }
}

public static class JsonDefaults
{
    public static readonly JsonSerializerOptions Options = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true,
        WriteIndented = true,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
    };
}

// ==================== Item Catalog & Granting Models ====================

public sealed class CatalogStatus
{
    public bool Ready { get; set; }
    public bool IndexedFromPvf { get; set; }
    public bool PvfAvailable { get; set; }
    public int TotalItems { get; set; }
    public int VerifiedCount { get; set; }
    public string LastIndexedAt { get; set; } = "";
    public Dictionary<string, int> CategoryCounts { get; set; } = new();
    public string CatalogDbPath { get; set; } = "";
}

public sealed class CatalogItem
{
    public long Id { get; set; }
    public string Name { get; set; } = "";
    public string Explain { get; set; } = "";
    public string Category { get; set; } = "other"; // consumable | weapon | armor | accessory | special | avatar | title | creature | other
    public string SubCategory { get; set; } = "";
    public string ItemSlot { get; set; } = "";
    public string ItemType { get; set; } = "";
    public string Job { get; set; } = "common";
    public string PvfPath { get; set; } = "";
    public bool Verified { get; set; }
    public int SlotMin { get; set; } = 9;
    public int SlotMax { get; set; } = 48;
    public long DefaultData { get; set; } = 0;
    public int DefaultDurability { get; set; } = 0;
    public int Rarity { get; set; } = 0; // 0..8
    public int Grade { get; set; } = 0;
    public int MinLevel { get; set; } = 0;
    public int PartSetIndex { get; set; } = 0;
    public string SetName { get; set; } = "";
    public string IconPath { get; set; } = "";
    public int IconFrame { get; set; } = 0;
    public string VariationCode { get; set; } = "";
    public string AvatarSlot { get; set; } = "";
    public string TargetSpace { get; set; } = "bag"; // bag | avatar | unsupported
    public string BagTab { get; set; } = "equip"; // equip | consumable | material | quest | profession | emblem | avatar | unsupported
}

public sealed class ItemPlacementRoute
{
    public string Space { get; set; } = "bag"; // bag | avatar | unsupported
    public string BagTab { get; set; } = "equip"; // equip | consumable | material | quest | profession | emblem | avatar | unsupported
    public string TabLabel { get; set; } = "装备栏";
    public int SlotMin { get; set; } = 9;
    public int SlotMax { get; set; } = 48;
    public bool Stackable { get; set; }
    public int DefaultDurability { get; set; }
    public char ServerCode { get; set; } = '?';
    public string RejectReason { get; set; } = "";
}

public sealed class CatalogItemBrief
{
    public long Id { get; set; }
    public string Name { get; set; } = "";
    public int Rarity { get; set; }
    public string IconPath { get; set; } = "";
    public int IconFrame { get; set; }
    public string Category { get; set; } = "other";
    public int MinLevel { get; set; }
}

public sealed class CatalogQueryRequest
{
    public string Keyword { get; set; } = "";
    public string Category { get; set; } = "verified"; // verified | all | consumable | weapon | armor | accessory | special | avatar | title | creature | other
    public string SubCategory { get; set; } = "";
    public string Slot { get; set; } = "";
    public string ItemType { get; set; } = "";
    public string Job { get; set; } = "";
    public bool OnlyVerified { get; set; }
    public int Rarity { get; set; } = -1; // -1 = all
    public int MinLevel { get; set; } = 0;
    public int MaxLevel { get; set; } = 0; // 0 = unlimited
    public int PartSetIndex { get; set; } = 0;
    public string SortBy { get; set; } = "default"; // default | rarity_desc | level_desc | id_asc
    public int Page { get; set; } = 1;
    public int PageSize { get; set; } = 24;
}

public sealed class CatalogQueryResult
{
    public int Total { get; set; }
    public int Page { get; set; }
    public int PageSize { get; set; }
    public List<CatalogItem> Items { get; set; } = new();
    public List<string> SubCategories { get; set; } = new();
    public List<string> Slots { get; set; } = new();
    public List<string> ItemTypes { get; set; } = new();
}

public sealed class GrantItemRequest
{
    public long TemplateId { get; set; }
    public long Data { get; set; }
    public int Durability { get; set; }
    public int? ExplicitSlot { get; set; }
    public int RangeMin { get; set; } = 9;
    public int RangeMax { get; set; } = 48;
    public string? Space { get; set; }
}

// ==================== Avatar Dynamic Preview Models ====================

public sealed class AvatarJobInfo
{
    public string Id { get; set; } = "";
    public string DisplayName { get; set; } = "";
    public string EquipFolder { get; set; } = "equipment";
    public string Prefix { get; set; } = "";
    public bool Available { get; set; }
    public int FrameCount { get; set; }
    public string DefaultSkinCode { get; set; } = "0000";
}

public sealed class AvatarPartInfo
{
    public string Code { get; set; } = "";
    public string TagPrefix { get; set; } = "";
    public string DisplayName { get; set; } = "";
    public string Slot { get; set; } = "";
    public int PaletteCount { get; set; } = 1;
    public int LayerCount { get; set; } = 1;
    public List<string> Layers { get; set; } = new();
    public long? TemplateId { get; set; }
    public int Rarity { get; set; } = -1; // -1 = unknown (NPK-only)
    public int Grade { get; set; } = 0;
    public int MinLevel { get; set; } = 0;
    public int PartSetIndex { get; set; } = 0;
    public string SetName { get; set; } = "";
    public string IconPath { get; set; } = "";
    public int IconFrame { get; set; } = 0;
}

public sealed class AvatarSetSummary
{
    public int PartSetIndex { get; set; }
    public string SetName { get; set; } = "";
    public int PieceCount { get; set; }
    public int Rarity { get; set; }
    public int MinLevel { get; set; }
}

public sealed class AvatarSetColorVariant
{
    public string Key { get; set; } = ""; // "v:00" (variation suffix) or "p:0" (v6 palette index)
    public string Suffix { get; set; } = "";
    public int PaletteIndex { get; set; }
    public string Label { get; set; } = "";
    public string SwatchHex { get; set; } = "#e5a31a";
    public int PieceCount { get; set; }
    public List<AvatarPartInfo> Pieces { get; set; } = new();
}

public sealed class AvatarCatalogQueryRequest
{
    public string Job { get; set; } = "swordman";
    public string Slot { get; set; } = "coat";
    public string Keyword { get; set; } = "";
    public int Rarity { get; set; } = -1;
    public int MinLevel { get; set; } = 0;
    public int MaxLevel { get; set; } = 0;
    public int PartSetIndex { get; set; } = 0;
    public string ColorSuffix { get; set; } = "";
    public int Page { get; set; } = 1;
    public int PageSize { get; set; } = 48;
}

public sealed class AvatarPartListResult
{
    public string Job { get; set; } = "";
    public string Slot { get; set; } = "";
    public int Total { get; set; }
    public int Page { get; set; }
    public int PageSize { get; set; }
    public bool FromCatalog { get; set; }
    public List<AvatarPartInfo> Parts { get; set; } = new();
    public List<AvatarSetSummary> Sets { get; set; } = new();
}

public sealed class AvatarAnimationPreset
{
    public string Action { get; set; } = "";
    public string Label { get; set; } = "";
    public List<int> Frames { get; set; } = new();
    public List<int> Delays { get; set; } = new();
}

public sealed class AvatarLayerSpec
{
    public string Slot { get; set; } = "";
    public string Code { get; set; } = "";
    public int Palette { get; set; }
}
