using Vareon.Core;
using Windows.ApplicationModel;
using Windows.Management.Deployment;
namespace Vareon.App;

public sealed class MinecraftService
{
    static readonly (string Edition, string Family)[] Known =
    [
        ("Minecraft", "Microsoft.MinecraftUWP_8wekyb3d8bbwe"),
        ("Minecraft Preview", "Microsoft.MinecraftWindowsBeta_8wekyb3d8bbwe")
    ];

    public List<MinecraftInstall> Find()
    {
        var found = new List<MinecraftInstall>();
        var manager = new PackageManager();
        foreach (var (edition, family) in Known)
            foreach (Package p in manager.FindPackagesForUser(string.Empty, family))
            {
                var v = p.Id.Version;
                string folder;
                try { folder = p.InstalledLocation.Path; }
                catch (Exception) { folder = "Folder not readable"; }
                found.Add(new(edition, family, GameVersion.FromPackage(v.Major, v.Minor, v.Build),
                    $"{v.Major}.{v.Minor}.{v.Build}.{v.Revision}", folder));
            }
        return found;
    }

    public async Task<bool> LaunchAsync(MinecraftInstall install)
    {
        foreach (Package p in new PackageManager().FindPackagesForUser(string.Empty, install.FamilyName))
        {
            var entries = await p.GetAppListEntriesAsync();
            if (entries.Count > 0) return await entries[0].LaunchAsync();
        }
        return false;
    }
}
