using System.Buffers.Binary;
using System.Text.Json;
using System.Text.Json.Nodes;
namespace Vareon.Core;

public static class SkinPack
{
    public static (int Width, int Height) ReadSize(byte[] png)
    {
        if (png.Length < 24 || !png.AsSpan(0, 8).SequenceEqual(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 }))
            throw new InvalidDataException("That file isn’t a PNG image.");
        var size = (Width: BinaryPrimitives.ReadInt32BigEndian(png.AsSpan(16)), Height: BinaryPrimitives.ReadInt32BigEndian(png.AsSpan(20)));
        if (size is not ((64, 32) or (64, 64) or (128, 128)))
            throw new InvalidDataException("A skin must be 64×32, 64×64 or 128×128 pixels.");
        return size;
    }

    public sealed record Skin(string Id, bool Slim);

    // One fixed pack holding every skin; revision must rise each time or Minecraft rejects the import
    public static void Write(string packPath, string folder, IReadOnlyList<Skin> skins, int revision)
    {
        if (File.Exists(packPath)) File.Move(packPath, packPath + ".bak-" + Guid.NewGuid().ToString("N")[..6]); // a stray file, kept
        Directory.CreateDirectory(packPath);
        // Keep whatever an existing pack already has: its identity and its other skins
        JsonNode? Read(string name)
        {
            try { return JsonNode.Parse(File.ReadAllText(Path.Combine(packPath, name))); }
            catch (Exception e) when (e is IOException or JsonException) { return null; }
        }
        var oldManifest = Read("manifest.json");
        var headerId = (string?)oldManifest?["header"]?["uuid"] ?? "6f1c2a52-7b1e-4d43-9a55-2f0f3c1b8e10";
        var moduleId = (string?)oldManifest?["modules"]?[0]?["uuid"] ?? "b93d7e0a-4c58-4a1f-8d2e-91a6f4c7d235";
        var patch = (int?)oldManifest?["header"]?["version"]?[2] ?? 0;
        var version = new[] { 1, 0, Math.Max(revision, patch + 1) };
        var kept = (Read("skins.json")?["skins"] as JsonArray)?.OfType<JsonObject>()
            .Where(o => !skins.Any(k => k.Id == (string?)o["localization_name"])).Select(o => o.DeepClone()).ToList() ?? [];
        void Add(string entry, byte[] data)
        {
            var target = Path.Combine(packPath, entry);
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.WriteAllBytes(target, data);
        }
        void Json(string entry, object value) => Add(entry, JsonSerializer.SerializeToUtf8Bytes(value));
        Json("manifest.json", new { format_version = 1,
            header = new { name = "pack.name", uuid = headerId, version },
            modules = new[] { new { type = "skin_pack", uuid = moduleId, version } } });
        Json("skins.json", new { serialize_name = "vareon", localization_name = "vareon", skins = kept.Cast<object>().Concat(skins.Select(k => new {
            localization_name = k.Id, geometry = k.Slim ? "geometry.humanoid.customSlim" : "geometry.humanoid.custom",
            texture = k.Id + ".png", type = "free" })).ToArray() });
        var lang = "pack.name=Vareon\nskinpack.vareon=Vareon\n" + string.Concat(skins.Select((k, i) => $"skin.vareon.{k.Id}=Vareon skin {i + 1}\n"));
        Add("texts/en_US.lang", System.Text.Encoding.UTF8.GetBytes(lang));
        Json("texts/languages.json", new[] { "en_US" });
        foreach (var k in skins) Add(k.Id + ".png", File.ReadAllBytes(Path.Combine(folder, k.Id + ".png")));
    }
}
