using System.Diagnostics;
using System.Text.Json;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
using Vareon.Core;
namespace Vareon.App;

// Quick launch: saved servers on the Play page, each with a button that starts the game and joins it
public sealed partial class MainWindow
{
    static string ServerFile => Path.Combine(Data, "servers.json");
    static string IconFolder => Path.Combine(Data, "server-icons");
    static readonly System.Net.Http.HttpClient IconClient = CreateIconClient();
    readonly Dictionary<string, string?> _icons = new(); // host -> picture on disk, null if it has none
    List<Server> _servers = [];

    static System.Net.Http.HttpClient CreateIconClient()
    {
        var client = new System.Net.Http.HttpClient { Timeout = TimeSpan.FromSeconds(10), MaxResponseContentBufferSize = 500_000 };
        client.DefaultRequestHeaders.UserAgent.ParseAdd("VareonClient/0.19pre");
        return client;
    }

    void LoadServers()
    {
        _servers = Servers.Load(ServerFile);
        ListServers();
    }

    void ListServers()
    {
        ServerList.Items.Clear();
        foreach (var server in _servers)
        {
            var card = new Grid { ColumnSpacing = 8, Padding = new Thickness(0, 4, 0, 4), Tag = server };
            foreach (var width in new[] { GridLength.Auto, GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto })
                card.ColumnDefinitions.Add(new() { Width = width });

            var play = new Button { Content = new FontIcon { Glyph = "\uE768", FontSize = 12 }, Padding = new Thickness(8), Tag = server };
            ToolTipService.SetToolTip(play, "Play on " + server.Name);
            play.Click += OnJoinServer;

            var picture = new Grid { Width = 32, Height = 32 };
            picture.Children.Add(new TextBlock { Text = server.Name[..1].ToUpperInvariant(), FontSize = 18, HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center });
            var image = new Image();
            picture.Children.Add(image);
            _ = ShowIconAsync(server.Host, image, picture);

            var text = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            text.Children.Add(new TextBlock { Text = server.Name, TextTrimming = Microsoft.UI.Xaml.TextTrimming.CharacterEllipsis });
            text.Children.Add(new TextBlock { Text = server.Address, FontSize = 11, Opacity = 0.6, TextTrimming = Microsoft.UI.Xaml.TextTrimming.CharacterEllipsis });

            var remove = new Button { Content = new FontIcon { Glyph = "\uE711", FontSize = 10 }, Padding = new Thickness(6), Tag = server };
            ToolTipService.SetToolTip(remove, "Remove");
            remove.Click += OnRemoveServer;

            var parts = new FrameworkElement[] { play, picture, text, remove };
            for (var i = 0; i < parts.Length; i++) { Grid.SetColumn(parts[i], i); card.Children.Add(parts[i]); }
            ServerList.Items.Add(card);
        }
        AddServer.IsEnabled = _servers.Count < Servers.Max;
        ServerNote.Text = _servers.Count == 0 ? "Add a server to join it straight from here." : $"{_servers.Count} of {Servers.Max}. Drag to reorder.";
    }

    void SaveServers()
    {
        try { Servers.Save(ServerFile, _servers); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { ServerNote.Text = "Couldn’t save: " + e.Message; }
    }

    void OnServersReordered(ListViewBase sender, DragItemsCompletedEventArgs args)
    {
        _servers = ServerList.Items.OfType<FrameworkElement>().Select(card => card.Tag).OfType<Server>().ToList();
        SaveServers();
    }

    void OnRemoveServer(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: Server server }) return;
        _servers.Remove(server);
        SaveServers();
        ListServers();
    }

    async void OnAddServer(object sender, RoutedEventArgs e)
    {
        var address = new TextBox { Header = "Address", PlaceholderText = "play.example.net or 1.2.3.4:19132" };
        var name = new TextBox { Header = "Name (optional)", MaxLength = 32 };
        var problem = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var panel = new StackPanel { Spacing = 12, Width = 300 };
        panel.Children.Add(address); panel.Children.Add(name); panel.Children.Add(problem);
        var dialog = new ContentDialog { Title = "Add server", Content = panel, PrimaryButtonText = "Add", CloseButtonText = "Cancel", XamlRoot = Content.XamlRoot };
        dialog.PrimaryButtonClick += (_, args) =>
        {
            if (Servers.Parse(address.Text, name.Text) is not null) return;
            args.Cancel = true; // keep the dialog open
            problem.Text = "That doesn’t look like a server address.";
        };
        try
        {
            if (await dialog.ShowAsync() != ContentDialogResult.Primary || Servers.Parse(address.Text, name.Text) is not { } server || _servers.Count >= Servers.Max) return;
            _servers.Add(server);
            SaveServers();
            ListServers();
        }
        catch (Exception ex) { ServerNote.Text = ex.Message; }
    }

    async void OnJoinServer(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: Server server }) await StartGameAsync(server);
    }

    async Task JoinAsync(MinecraftInstall install, Server server)
    {
        var link = server.ConnectLink(install.Edition.Contains("Preview"));
        var options = new Windows.System.LauncherOptions { TargetApplicationPackageFamilyName = install.FamilyName };
        var sent = false;
        try { sent = await Windows.System.Launcher.LaunchUriAsync(new Uri(link), options); }
        catch (Exception) { }
        if (!sent) Process.Start(new ProcessStartInfo(link) { UseShellExecute = true })?.Dispose();
        GameDetail.Text = "Joining " + server.Name;
    }

    // Bedrock servers don't send an icon. Use the one from the Java side of the same address if there
    // is one (api.mcsrvstat.us), otherwise the website's icon, otherwise the first letter.
    async Task ShowIconAsync(string host, Image image, Grid picture)
    {
        try
        {
            if (!_icons.TryGetValue(host, out var path)) _icons[host] = path = await FetchIconAsync(host);
            if (path is null) return;
            image.Source = new BitmapImage(new Uri(path));
            picture.Children[0].Visibility = Visibility.Collapsed;
        }
        catch (Exception) { } // the letter stays
    }

    static async Task<string?> FetchIconAsync(string host)
    {
        var cached = Path.Combine(IconFolder, host + ".png");
        if (File.Exists(cached)) return cached;
        if (Servers.IsPrivate(host)) return null; // never sent to another site
        byte[]? picture = null;
        try
        {
            using var status = JsonDocument.Parse(await IconClient.GetStringAsync("https://api.mcsrvstat.us/3/" + Uri.EscapeDataString(host)));
            if (status.RootElement.TryGetProperty("icon", out var icon) && icon.GetString() is { } data && data.StartsWith("data:image/png;base64,"))
                picture = Convert.FromBase64String(data[22..].Replace("\n", ""));
        }
        catch (Exception e) when (e is System.Net.Http.HttpRequestException or TaskCanceledException or JsonException or FormatException) { }
        if (picture is null && Servers.Domain(host) is { } domain)
            try { picture = await IconClient.GetByteArrayAsync($"https://www.google.com/s2/favicons?sz=64&domain={Uri.EscapeDataString(domain)}"); }
            catch (Exception e) when (e is System.Net.Http.HttpRequestException or TaskCanceledException) { }
        if (picture is null) return null;
        Directory.CreateDirectory(IconFolder);
        await File.WriteAllBytesAsync(cached, picture);
        return cached;
    }
}
