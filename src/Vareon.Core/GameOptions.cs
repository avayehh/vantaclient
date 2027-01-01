namespace Vareon.Core;

public static class GameOptions
{
    // Sets a "key:value" line in Minecraft's options.txt and returns the value it had before
    public static string? Set(List<string> lines, string key, string value)
    {
        var i = lines.FindIndex(l => l.StartsWith(key + ":", StringComparison.Ordinal));
        if (i < 0) return null; // unknown to this game version: leave the file alone
        var before = lines[i][(key.Length + 1)..];
        lines[i] = key + ":" + value;
        return before;
    }
}
