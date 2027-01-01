namespace Vareon.Core;

public sealed record MinecraftInstall(string Edition, string FamilyName, string Version, string PackageVersion, string Folder);

public static class GameVersion
{
    // Bedrock packs patch and revision into one number: 1.21.2003.0 is game version 1.21.20.3
    public static string FromPackage(int major, int minor, int build) => $"{major}.{minor}.{build / 100}.{build % 100}";
}
