using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
using Vareon.Core;
using Windows.Graphics.Imaging;
using Windows.Storage.Streams;
using Windows.Storage.Pickers;
namespace Vareon.App;

// The Cosmetics page: browse, preview on your character, equip
public sealed partial class MainWindow
{
    readonly CosmeticStore _cosmetics = new(Path.Combine(Data, "cosmetics.txt"));
    readonly WriteableBitmap _preview = new(SkinPreview.W, SkinPreview.H);
    readonly Dictionary<string, (SkinPreview[] Frames, List<int> Delays)> _capeImages = new();
    readonly WriteableBitmap _play = new(SkinPreview.W, SkinPreview.H);
    List<Cape> _capes = [];
    CosmeticState _state = new("", false);
    string _shown = "";      // what the preview wears; equipped only when you press Equip
    SkinPreview? _previewSkin;
    DispatcherTimer? _timer;
    (long Game, long Imported) _skinStamp;
    (SkinPreview?, float, float) _playDrawn;
    double _time;
    int _ticks;
    bool _listing, _cosmeticsLoaded;

    // The file as it is now, or what we last knew if it can't be read
    CosmeticState Saved()
    {
        try { return _cosmetics.Load(_state); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { CapeStatus.Text = e.Message; return _state; }
    }

    static string CustomCape => Path.Combine(Data, "cape.png");
    static string CapeFolder => Path.Combine(AppContext.BaseDirectory, "capes");
    static string GameSkin => Path.Combine(Data, "game-skin.raw");

    // The equipped cape, for the other previews
    SkinPreview? Worn => CapeNow(_state.Cape);

    // The frame an animated cape is on
    SkinPreview? CapeNow(string id) =>
        _capeImages.TryGetValue(id, out var cape) ? cape.Frames[CapeArt.FrameAt(cape.Delays, Environment.TickCount64)] : null;

    async Task LoadCosmeticsAsync()
    {
        try
        {
            var catalogue = Path.Combine(CapeFolder, "catalogue.txt");
            _capes = File.Exists(catalogue) ? Cosmetics.ParseCatalogue(File.ReadAllText(catalogue)) : [];
            if (File.Exists(CustomCape)) _capes.Add(new("custom", "Your cape", "cape.png", true));
            _capeImages.Clear();
            foreach (var cape in _capes.ToList())
            {
                try
                {
                    var path = cape.Id == "custom" ? CustomCape : Path.Combine(CapeFolder, cape.File);
                    var frames = await SkinPreview.LoadCapeAsync(path);
                    var timing = Path.ChangeExtension(path, ".anim");
                    _capeImages[cape.Id] = (frames, CapeArt.ParseDelays(File.Exists(timing) ? File.ReadAllText(timing) : "", frames.Length));
                }
                catch (Exception) { _capes.Remove(cape); } // unreadable image
            }
            // first run: carry over what the earlier launcher had equipped
            var old = !_vm.Settings.CapeEquipped ? "" : _vm.Settings.UseCustomCape && File.Exists(CustomCape) ? "custom" : "vareon";
            _state = _cosmetics.Load(new(old, false));
            _cosmeticsLoaded = true;
            _shown = _state.Cape;
            CapeImage.Source = _preview;
            ListCapes();
        }
        catch (Exception e) { CapeStatus.Text = "Couldn’t load capes: " + e.Message; }
    }

    // Called on every page change
    void ShowCosmetics(bool visible)
    {
        if (!visible) { DrawPlay(true); return; }
        if (_cosmeticsLoaded) _state = Saved(); // the game may have changed it
        _shown = _state.Cape;
        ListCapes();
    }

    // One timer for both previews: animated capes, the sway, and a newly worn skin
    void StartPreviews()
    {
        PlaySkin.Source = _play;
        RefreshSkin(true);
        if (_timer is not null) return;
        _timer = new() { Interval = TimeSpan.FromMilliseconds(50) };
        _timer.Tick += (_, _) =>
        {
            _time += 0.05;
            if (++_ticks % 40 == 0) // every two seconds: what the game may have changed
            {
                if (_cosmeticsLoaded) _state = Saved();
                RefreshSkin(false);
            }
            DrawCosmetics();
            DrawPlay(false);
        };
        _timer.Start();
    }

    // The newer of the imported skin and the one last worn in game
    void RefreshSkin(bool force)
    {
        try
        {
            var game = new FileInfo(GameSkin);
            var imported = new FileInfo(SkinFile);
            var stamp = (game.Exists ? game.LastWriteTimeUtc.Ticks : 0, imported.Exists ? imported.LastWriteTimeUtc.Ticks : 0);
            if (!force && stamp == _skinStamp) return;
            _previewSkin = game.Exists && game.Length == 64 * 64 * 4 && stamp.Item1 > stamp.Item2
                ? SkinPreview.FromGame(File.ReadAllBytes(GameSkin)) : null; // null: use the imported skin
            _skinStamp = stamp;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return; } // tried again shortly
        PlayPlaceholder.Visibility = _previewSkin is null && _model is null ? Visibility.Visible : Visibility.Collapsed;
        DrawPlay(true);
    }

    (SkinPreview Skin, bool Slim) CurrentSkin() =>
        _previewSkin is { } worn ? (worn, worn.LooksSlim) : (_model ?? SkinPreview.Blank(), Slim.IsOn);

    // Your skin and equipped cape on the Play page, seen from behind so the cape shows
    void DrawPlay(bool force)
    {
        if (Play is null || Play.Visibility != Visibility.Visible) return;
        var cape = Worn;
        if (!force && _playDrawn == (cape, _yaw, _pitch)) return;
        _playDrawn = (cape, _yaw, _pitch);
        var (skin, slim) = CurrentSkin();
        skin.Render(_play, _yaw + 2.0f, _pitch, slim, cape);
    }

    void DrawCosmetics()
    {
        if (CosmeticsPage.Visibility != Visibility.Visible) return;
        var (skin, slim) = CurrentSkin();
        // turned half way round, so the cape faces you to begin with
        skin.Render(_preview, _yaw + MathF.PI, _pitch, slim, CapeNow(_shown), 0.14f + 0.035f * (float)Math.Sin(_time * 1.6));
    }

    void ListCapes()
    {
        _listing = true;
        Capes.Items.Clear();
        foreach (var cape in _capes.Where(c => Category.SelectedIndex != 1 || c.Owned))
        {
            var card = new StackPanel { Width = 104, Spacing = 4, Padding = new Thickness(8), Tag = cape.Id };
            card.Children.Add(new Image { Source = _capeImages[cape.Id].Frames[0].CapeThumbnail(), Height = 96 });
            card.Children.Add(new TextBlock { Text = cape.Name, HorizontalAlignment = HorizontalAlignment.Center });
            card.Children.Add(new TextBlock
            {
                Text = cape.Id == _state.Cape ? "Equipped" : cape.Owned ? "Owned" : "Not owned", FontSize = 12,
                HorizontalAlignment = HorizontalAlignment.Center, Opacity = 0.6,
            });
            Capes.Items.Add(card);
            if (cape.Id == _shown) Capes.SelectedItem = card;
        }
        Movement.SelectedIndex = _state.Physics ? 1 : 0;
        _listing = false;
        ShowChoice();
    }

    void ShowChoice()
    {
        var cape = _capes.FirstOrDefault(c => c.Id == _shown);
        var equipped = _shown == _state.Cape;
        CapeName.Text = cape is null ? "No cape" : equipped ? cape.Name : "Previewing " + cape.Name;
        EquipCape.Content = cape is null ? "Equip" : !cape.Owned ? "Not owned" : equipped ? "Unequip" : "Equip";
        EquipCape.IsEnabled = cape is { Owned: true };
        ResetPreview.IsEnabled = !equipped;
        DrawCosmetics();
    }

    void Keep(CosmeticState state)
    {
        try { _cosmetics.Save(state); _state = state; CapeStatus.Text = ""; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { CapeStatus.Text = "Couldn’t save: " + e.Message; }
        ListCapes();
        Draw();
    }

    void OnPickCape(object sender, SelectionChangedEventArgs e)
    {
        if (_listing || Capes.SelectedItem is not FrameworkElement { Tag: string id }) return;
        _shown = id; // preview only
        ShowChoice();
    }
    void OnCategory(object sender, SelectionChangedEventArgs e) { if (Capes is not null && !_listing) ListCapes(); }
    void OnMovement(object sender, SelectionChangedEventArgs e)
    {
        if (_listing || Movement is null || Movement.SelectedIndex < 0) return;
        var physics = Movement.SelectedIndex == 1;
        if (physics != _state.Physics) Keep(Saved() with { Physics = physics });
    }
    void OnEquipCape(object sender, RoutedEventArgs e)
    {
        if (_capes.FirstOrDefault(c => c.Id == _shown) is not { Owned: true } cape) return;
        var now = Saved();
        Keep(now with { Cape = now.Cape == cape.Id ? "" : cape.Id });
        _shown = _state.Cape;
        ListCapes();
    }
    void OnResetPreview(object sender, RoutedEventArgs e) { _shown = _state.Cape; ListCapes(); }

    async void OnImportCape(object sender, RoutedEventArgs e)
    {
        try
        {
            var picker = Picker(new FileOpenPicker());
            foreach (var type in new[] { ".png", ".gif", ".jpg", ".jpeg" }) picker.FileTypeFilter.Add(type);
            if (await picker.PickSingleFileAsync() is not { } file) return;
            CapeStatus.Text = "Importing…";
            var (strip, delays) = CapeArt.Build(await DecodeAsync(file.Path));
            var png = await EncodeAsync(strip);
            Directory.CreateDirectory(Data);
            await File.WriteAllLinesAsync(Path.ChangeExtension(CustomCape, ".anim"), delays.Select(d => d.ToString()));
            await File.WriteAllBytesAsync(CustomCape + ".tmp", png);
            File.Move(CustomCape + ".tmp", CustomCape, true);
            await LoadCosmeticsAsync();
            _shown = "custom";
            ListCapes();
            CapeStatus.Text = delays.Count > 1 ? $"Cape imported with {delays.Count} frames" : "Cape imported";
        }
        catch (Exception ex) { CapeStatus.Text = "Couldn’t import that cape: " + ex.Message; }
    }

    static async Task<Picture> ReadAsync(IBitmapFrameWithSoftwareBitmap frame, uint width, uint height, int delay)
    {
        var data = await frame.GetPixelDataAsync(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Straight, new BitmapTransform(),
            ExifOrientationMode.IgnoreExifOrientation, ColorManagementMode.DoNotColorManage);
        return new(data.DetachPixelData(), (int)width, (int)height, delay);
    }

    static async Task<List<Picture>> DecodeAsync(string path)
    {
        using var file = File.OpenRead(path);
        var decoder = await BitmapDecoder.CreateAsync(file.AsRandomAccessStream());
        if ((long)decoder.PixelWidth * decoder.PixelHeight * Math.Max(1, decoder.FrameCount) > 64_000_000)
            throw new InvalidDataException("the image is too large or has too many frames.");
        if (decoder.FrameCount <= 1) return [await ReadAsync(decoder, decoder.PixelWidth, decoder.PixelHeight, 100)];

        var screen = await decoder.BitmapContainerProperties.GetPropertiesAsync(["/logscrdesc/Width", "/logscrdesc/Height"]);
        int width = Convert.ToInt32(screen["/logscrdesc/Width"].Value), height = Convert.ToInt32(screen["/logscrdesc/Height"].Value);
        var patches = new List<GifPatch>();
        for (uint i = 0; i < decoder.FrameCount; i++)
        {
            var frame = await decoder.GetFrameAsync(i);
            var found = await frame.BitmapProperties.GetPropertiesAsync(["/imgdesc/Left", "/imgdesc/Top", "/grctlext/Delay", "/grctlext/Disposal"]);
            int Get(string name) => found.TryGetValue(name, out var v) ? Convert.ToInt32(v.Value) : 0;
            var image = await ReadAsync(frame, frame.PixelWidth, frame.PixelHeight, Get("/grctlext/Delay") * 10);
            patches.Add(new(image, Get("/imgdesc/Left"), Get("/imgdesc/Top"), Get("/grctlext/Disposal")));
        }
        return CapeArt.Compose(width, height, patches);
    }

    static async Task<byte[]> EncodeAsync(Picture picture)
    {
        using var stream = new InMemoryRandomAccessStream();
        var encoder = await BitmapEncoder.CreateAsync(BitmapEncoder.PngEncoderId, stream);
        encoder.SetPixelData(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Straight, (uint)picture.Width, (uint)picture.Height, 96, 96, picture.Pixels);
        await encoder.FlushAsync();
        stream.Seek(0);
        var bytes = new MemoryStream();
        await stream.AsStreamForRead().CopyToAsync(bytes);
        return bytes.ToArray();
    }
}
