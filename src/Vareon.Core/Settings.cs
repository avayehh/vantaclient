using System.Text.Json;
namespace Vareon.Core;

public sealed class LauncherSettings
{
    public int SchemaVersion { get; set; } = 1;
    public string GameDirectory { get; set; } = "";
    public bool MinimizeAfterLaunch { get; set; } = true;
    public bool CloseAfterLaunch { get; set; }
    public string SelectedFamily { get; set; } = "";
    public bool InjectTestDll { get; set; }
    public bool CapeEquipped { get; set; } = true;
    public bool UseCustomCape { get; set; }
    public bool FpsUncap { get; set; }
    public Dictionary<string, string> PreviousVideo { get; set; } = new();
    public bool DiscordPresence { get; set; }
    public string DiscordAppId { get; set; } = "";
    public string MenuKey { get; set; } = "RightShift";
    public string LaunchArguments { get; set; } = "";
}

public sealed class SettingsStore(string path)
{
    public LauncherSettings Load()
    {
        if (TryRead(path) is { } settings) return settings;
        if (TryRead(path + ".bak") is not { } backup) return new();
        File.Copy(path + ".bak", path, true); // so the next save can't overwrite the good backup
        return backup;
    }

    public void Save(LauncherSettings settings)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        var temp = path + ".tmp";
        File.WriteAllText(temp, JsonSerializer.Serialize(settings, new JsonSerializerOptions { WriteIndented = true }));
        if (File.Exists(path)) File.Replace(temp, path, path + ".bak");
        else File.Move(temp, path);
    }

    static LauncherSettings? TryRead(string file)
    {
        try { return JsonSerializer.Deserialize<LauncherSettings>(File.ReadAllText(file)); }
        catch (Exception e) when (e is IOException or JsonException) { return null; }
    }
}
