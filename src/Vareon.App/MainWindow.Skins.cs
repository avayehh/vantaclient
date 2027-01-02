using System.Security.Cryptography;
using System.Text.Json;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media.Imaging;
using Vareon.Core;
using Windows.Storage.Pickers;
namespace Vareon.App;

public sealed partial class MainWindow
{
    static readonly string Data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Vareon");
    static string SkinFile => Path.Combine(Data, "skin.png");
    static string Skins => Path.Combine(Data, "skins");
    readonly WriteableBitmap _bitmap = new(SkinPreview.W, SkinPreview.H);
    SkinPreview? _model;
    float _yaw = 0.5f, _pitch = -0.15f;
    Windows.Foundation.Point? _drag;

    void Draw()
    {
        _model?.Render(_bitmap, _yaw, _pitch, Slim.IsOn, Worn);
        DrawCosmetics();
        DrawPlay(true);
    }

    void OnSlim(object sender, RoutedEventArgs e) { Draw(); if (File.Exists(SkinFile)) AddToPack(); }
    void OnDragStart(object sender, PointerRoutedEventArgs e)
    {
        var image = (UIElement)sender; image.CapturePointer(e.Pointer); _drag = e.GetCurrentPoint(image).Position;
    }
    void OnDrag(object sender, PointerRoutedEventArgs e)
    {
        if (_drag is not { } last) return;
        var now = e.GetCurrentPoint((UIElement)sender).Position;
        _yaw += (float)(now.X - last.X) * 0.012f;
        _pitch = Math.Clamp(_pitch - (float)(now.Y - last.Y) * 0.008f, -0.8f, 0.8f);
        _drag = now; Draw();
    }
    void OnDragEnd(object sender, PointerRoutedEventArgs e) { _drag = null; ((UIElement)sender).ReleasePointerCapture(e.Pointer); }

    static bool IsDataFolder(string folder) => folder != "" && Directory.Exists(Path.Combine(folder, "minecraftpe"));

    // The custom data folder from Settings when it is valid, otherwise every user's own folder
    List<string> GameFolders()
    {
        if (IsDataFolder(_vm.Settings.GameDirectory)) return [_vm.Settings.GameDirectory];
        var users = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Minecraft Bedrock", "Users");
        return Directory.Exists(users)
            ? Directory.GetDirectories(users).Select(u => Path.Combine(u, "games", "com.mojang")).Where(Directory.Exists).ToList() : [];
    }

    // Preserve the player's existing Minecraft skin pack during the rename.
    static void MigrateLegacySkinPack(string target)
    {
        var oldPack = Path.Combine(target, "skin_packs", "Vanta");
        var newPack = Path.Combine(target, "skin_packs", "Vareon");
        if (Directory.Exists(oldPack) && !Directory.Exists(newPack)) Directory.Move(oldPack, newPack);
    }

    // Creates the empty Vareon pack on first start, so later skins only need adding
    void EnsurePack()
    {
        try
        {
            foreach (var target in GameFolders())
            {
                MigrateLegacySkinPack(target);
                var pack = Path.Combine(target, "skin_packs", "Vareon");
                if (!Directory.Exists(pack)) SkinPack.Write(pack, Skins, [], 0);
            }
        }
        catch (Exception e) { SkinStatus.Text = "Couldn’t create the Vareon skin pack: " + e.Message; }
    }

    async Task ShowSkinAsync()
    {
        EnsurePack();
        await LoadCosmeticsAsync();
        if (File.Exists(SkinFile))
            try
            {
                _model = await SkinPreview.LoadAsync(SkinFile);
                SkinImage.Source = _bitmap;
            }
            catch (Exception e) { SkinStatus.Text = "Couldn’t preview the skin: " + e.Message; }
        StartPreviews();
    }

    sealed record PackIndex(int Revision, List<SkinPack.Skin> Skins);

    async void OnImportSkin(object sender, RoutedEventArgs e)
    {
        try
        {
            var picker = new FileOpenPicker();
            picker.FileTypeFilter.Add(".png");
            WinRT.Interop.InitializeWithWindow.Initialize(picker, WinRT.Interop.WindowNative.GetWindowHandle(this));
            if (await picker.PickSingleFileAsync() is not { } file) return;
            var png = await File.ReadAllBytesAsync(file.Path);
            SkinPack.ReadSize(png);
            Directory.CreateDirectory(Data);
            await File.WriteAllBytesAsync(SkinFile, png);
            await ShowSkinAsync();
            AddToPack();
        }
        catch (Exception ex) { SkinStatus.Text = ex.Message; }
    }

    // Writes the Vareon pack straight into Minecraft's folders; the game is not opened
    void AddToPack()
    {
        try
        {
            var targets = GameFolders();
            if (targets.Count == 0) { SkinStatus.Text = "Minecraft’s data folder wasn’t found. Launch Minecraft once, then import again."; return; }
            var png = File.ReadAllBytes(SkinFile);
            var id = "skin_" + Convert.ToHexString(SHA256.HashData(png))[..10].ToLowerInvariant();
            Directory.CreateDirectory(Skins);
            File.WriteAllBytes(Path.Combine(Skins, id + ".png"), png);
            var index = Path.Combine(Data, "skin-pack.json");
            var saved = File.Exists(index) ? JsonSerializer.Deserialize<PackIndex>(File.ReadAllText(index))! : new PackIndex(0, []);
            var skins = saved.Skins.Where(k => k.Id != id).Append(new SkinPack.Skin(id, Slim.IsOn)).ToList();
            var next = new PackIndex(saved.Revision + 1, skins);
            foreach (var target in targets)
            {
                MigrateLegacySkinPack(target);
                SkinPack.Write(Path.Combine(target, "skin_packs", "Vareon"), Skins, skins, next.Revision);
            }
            File.WriteAllText(index, JsonSerializer.Serialize(next));
            SkinStatus.Text = $"Saved to the Vareon skin pack ({skins.Count} skins). Restart Minecraft, and turn off “Only Allow Trusted Skins” if it doesn’t show.";
        }
        catch (Exception ex) { SkinStatus.Text = "Couldn’t add the skin: " + ex.Message; }
    }
}
