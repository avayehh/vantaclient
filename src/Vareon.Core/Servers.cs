using System.Net;
using System.Text.Json;
namespace Vareon.Core;

public sealed record Server(string Name, string Host, int Port = 19132)
{
    public string Address => Port == 19132 ? Host : $"{Host}:{Port}";
    // Microsoft's deep link: joins the server as soon as the game is ready
    public string ConnectLink(bool preview) =>
        $"{(preview ? "minecraft-preview" : "minecraft")}://connect/?serverUrl={Uri.EscapeDataString(Host)}&serverPort={Port}";
}

public static class Servers
{
    public const int Max = 10;

    // "host" or "host:port". Only ordinary host names and IPv4 addresses are accepted.
    public static Server? Parse(string address, string name = "")
    {
        var parts = address.Trim().Split(':');
        var host = parts[0].ToLowerInvariant();
        var port = 19132;
        if (parts.Length > 2 || (parts.Length == 2 && (!int.TryParse(parts[1], out port) || port is < 1 or > 65535))) return null;
        if (host.Length is 0 or > 253 || Uri.CheckHostName(host) is not (UriHostNameType.Dns or UriHostNameType.IPv4)) return null;
        if (!host.Contains('.') && host != "localhost") return null;
        name = name.Trim();
        return new(name == "" ? host : name[..Math.Min(name.Length, 32)], host, port);
    }

    // The website's domain, whose icon stands in for a server without one. Null for addresses that have no website.
    public static string? Domain(string host)
    {
        if (IPAddress.TryParse(host, out _) || !host.Contains('.') || host.EndsWith(".local")) return null;
        var labels = host.TrimEnd('.').Split('.');
        var take = labels.Length > 2 && labels[^1].Length == 2 && labels[^2] is "co" or "com" or "net" or "org" ? 3 : 2;
        return string.Join('.', labels.TakeLast(take));
    }

    public static bool IsPrivate(string host) =>
        host == "localhost" || host.EndsWith(".local") ||
        (IPAddress.TryParse(host, out var ip) && ip.GetAddressBytes() is var b &&
            (b[0] is 10 or 127 || (b[0] == 192 && b[1] == 168) || (b[0] == 172 && b[1] is >= 16 and <= 31)));

    public static List<Server> Load(string path)
    {
        try
        {
            if (!File.Exists(path)) return [];
            var saved = JsonSerializer.Deserialize<List<Server>>(File.ReadAllText(path)) ?? [];
            return saved.Select(s => s is { Host: not null } ? Parse($"{s.Host}:{s.Port}", s.Name ?? "") : null).OfType<Server>().Take(Max).ToList();
        }
        catch (Exception e) when (e is IOException or JsonException or UnauthorizedAccessException) { return []; }
    }

    public static void Save(string path, IEnumerable<Server> servers)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        File.WriteAllText(path + ".tmp", JsonSerializer.Serialize(servers.Take(Max)));
        File.Move(path + ".tmp", path, true);
    }
}
