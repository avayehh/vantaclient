namespace Vareon.Core;

public sealed record Cape(string Id, string Name, string File, bool Owned);
public sealed record CosmeticState(string Cape, bool Physics); // an empty cape means none

// The catalogue and the equipped file, shared with the client.
// Keep in step with native/features/cosmetics_state.h.
public static class Cosmetics
{
    // catalogue.txt: id|name|file|owned
    public static List<Cape> ParseCatalogue(string text) =>
        text.Split('\n').Select(l => l.TrimEnd('\r', ' ')).Where(l => l != "" && !l.StartsWith('#'))
            .Select(l => l.Split('|'))
            .Where(f => f.Length >= 4 && f[0] is not ("" or "none") && f[2].IndexOfAny(['/', '\\', ':']) < 0)
            .Select(f => new Cape(f[0], f[1], f[2], f[3] == "1")).ToList();

    // Earlier builds wrote a single number: 0 for no cape, 1 for the Vareon cape
    public static CosmeticState ParseState(string text)
    {
        var cape = ""; var physics = false;
        foreach (var line in text.Split('\n').Select(l => l.TrimEnd('\r', ' ')))
        {
            if (line == "1") cape = "vareon";
            else if (line.StartsWith("cape=")) cape = line[5..] == "none" ? "" : line[5..];
            else if (line.StartsWith("movement=")) physics = line[9..] == "physics";
        }
        return new(cape, physics);
    }

    public static string Write(CosmeticState s) =>
        $"cape={(s.Cape == "" ? "none" : s.Cape)}\nmovement={(s.Physics ? "physics" : "static")}\n";
}

public sealed class CosmeticStore(string path)
{
    // firstRun is what to start with when there is no file yet
    public CosmeticState Load(CosmeticState firstRun)
    {
        if (File.Exists(path)) return Cosmetics.ParseState(File.ReadAllText(path));
        Save(firstRun);
        return firstRun;
    }

    // Replaced in one step, so the running game never reads half a file
    public void Save(CosmeticState state)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        var temp = path + ".launcher.tmp";
        File.WriteAllText(temp, Cosmetics.Write(state));
        File.Move(temp, path, true);
    }
}
