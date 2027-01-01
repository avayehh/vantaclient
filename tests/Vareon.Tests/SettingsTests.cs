using Vareon.Core;
using Xunit;

public class SettingsTests
{
    [Fact]
    public void SavesAndRecoversFromBackup()
    {
        var path = Path.Combine(Path.GetTempPath(), Path.GetRandomFileName(), "settings.json");
        var store = new SettingsStore(path);
        store.Save(new() { MenuKey = "Insert" });
        store.Save(new() { MenuKey = "Home" });
        Assert.Equal("Home", store.Load().MenuKey);
        File.WriteAllText(path, "broken");
        Assert.Equal("Insert", store.Load().MenuKey);
    }
}
