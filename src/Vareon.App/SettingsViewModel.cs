using Vareon.Core;
namespace Vareon.App;

public sealed class SettingsViewModel(SettingsStore store)
{
    public LauncherSettings Settings { get; } = store.Load();
    public string Save()
    {
        try { store.Save(Settings); return "Saved"; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return "Couldn’t save: " + e.Message; }
    }
}
