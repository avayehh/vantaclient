using System.Runtime.InteropServices;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Vareon.Core;
namespace Vareon.App;

public sealed partial class MainWindow : Window
{
    readonly SettingsViewModel _vm;
    readonly MinecraftService _game;
    List<MinecraftInstall> _installs = [];
    [DllImport("user32.dll")] static extern uint GetDpiForWindow(nint hwnd);

    public MainWindow(SettingsViewModel vm, MinecraftService game)
    {
        _vm = vm;
        _game = game;
        InitializeComponent();
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(DragBar);
        var scale = GetDpiForWindow(WinRT.Interop.WindowNative.GetWindowHandle(this)) / 96.0;
        AppWindow.Resize(new((int)(1100 * scale), (int)(700 * scale)));
        if (AppWindow.Presenter is OverlappedPresenter p)
        {
            p.PreferredMinimumWidth = (int)(960 * scale);
            p.PreferredMinimumHeight = (int)(620 * scale);
            p.IsResizable = false;
            p.IsMaximizable = false;
            p.SetBorderAndTitleBar(false, false);
        }
        var brand = Path.Combine(AppContext.BaseDirectory, "vareon.ico");
        if (File.Exists(brand)) AppWindow.SetIcon(brand);
        var logo = Path.Combine(AppContext.BaseDirectory, "vareon-logo.png");
        if (File.Exists(logo)) PlayLogo.Source = new Microsoft.UI.Xaml.Media.Imaging.BitmapImage(new Uri(logo));
        RemoveFrame();
        LoadServers();
        MatchFrame();
        Round();
        AppWindow.Changed += (_, change) => { if (change.DidSizeChange) Round(); };
        var s = vm.Settings;
        ShowKey(ReadKey());
        Discord.IsOn = s.DiscordPresence; DiscordId.Text = s.DiscordAppId;
        GameDir.Text = s.GameDirectory;
        Args.Text = s.LaunchArguments;
        Minimize.IsOn = s.MinimizeAfterLaunch;
        CloseAfter.IsOn = s.CloseAfterLaunch;
        Inject.IsOn = s.InjectTestDll;
        Uncap.IsOn = s.FpsUncap;
        Refresh();
        foreach (var t in new[] { Minimize, CloseAfter, Inject, Uncap, Discord }) t.Toggled += (_, _) => Persist();
        foreach (var b in new[] { GameDir, Args, DiscordId }) b.TextChanged += (_, _) => Persist();
        _ = ShowSkinAsync();
    }

    [DllImport("gdi32.dll")] static extern nint CreateRoundRectRgn(int left, int top, int right, int bottom, int width, int height);
    [DllImport("user32.dll")] static extern int SetWindowRgn(nint window, nint region, bool redraw);
    [DllImport("user32.dll")] static extern bool SetWindowPos(nint window, nint after, int x, int y, int width, int height, uint flags);
    delegate nint SubclassProc(nint window, uint message, nint wParam, nint lParam, nuint id, nuint data);
    [DllImport("comctl32.dll")] static extern bool SetWindowSubclass(nint window, SubclassProc proc, nuint id, nuint data);
    [DllImport("comctl32.dll")] static extern nint DefSubclassProc(nint window, uint message, nint wParam, nint lParam);
    SubclassProc? _frame; // kept alive for as long as the window

    // Gives the whole window to the app, so Windows has no frame left to paint white
    void RemoveFrame()
    {
        var window = WinRT.Interop.WindowNative.GetWindowHandle(this);
        _frame = (w, message, wp, lp, _, _) => message == 0x0083 && wp != 0 ? 0 : DefSubclassProc(w, message, wp, lp);
        SetWindowSubclass(window, _frame, 1, 0);
        SetWindowPos(window, 0, 0, 0, 0, 0, 0x0027); // recalculate the frame without moving or resizing
    }

    void OnMinimize(object sender, RoutedEventArgs e) { if (AppWindow.Presenter is OverlappedPresenter p) p.Minimize(); }
    void OnClose(object sender, RoutedEventArgs e) => Close();

    // Windows 11 rounds windows itself; Windows 10 needs the window clipped
    void Round()
    {
        if (Environment.OSVersion.Version.Build >= 22000) return;
        var window = WinRT.Interop.WindowNative.GetWindowHandle(this);
        SetWindowRgn(window, CreateRoundRectRgn(0, 0, AppWindow.Size.Width + 1, AppWindow.Size.Height + 1, 20, 20), true);
    }

    [DllImport("dwmapi.dll")] static extern int DwmSetWindowAttribute(nint window, int attribute, ref int value, int size);

    // Paints the system frame in the launcher's background colour (COLORREF is 0x00BBGGRR)
    void MatchFrame()
    {
        var window = WinRT.Interop.WindowNative.GetWindowHandle(this);
        foreach (var (attribute, setting) in new[] { (20, 1), (34, 0x000F0E0E), (35, 0x000F0E0E) })
        {
            var value = setting;
            DwmSetWindowAttribute(window, attribute, ref value, 4);
        }
        var background = Windows.UI.Color.FromArgb(255, 14, 14, 15);
        AppWindow.TitleBar.ButtonBackgroundColor = background;
        AppWindow.TitleBar.ButtonInactiveBackgroundColor = background;
    }

    MinecraftInstall? Selected => Installs.SelectedIndex >= 0 ? _installs[Installs.SelectedIndex] : null;

    void Refresh()
    {
        var wanted = _vm.Settings.SelectedFamily;
        string? error = null;
        try { _installs = _game.Find(); }
        catch (Exception e) { _installs = []; error = "Couldn’t check for Minecraft: " + e.Message; }
        Installs.ItemsSource = _installs.Select(i => $"{i.Edition}  {i.Version}  (package {i.PackageVersion})\n{i.Folder}").ToList();
        Installs.SelectedIndex = _installs.Count == 0 ? -1 : Math.Max(0, _installs.FindIndex(i => i.FamilyName == wanted));
        VersionsStatus.Text = error ?? (_installs.Count == 0
            ? "Minecraft for Windows isn’t installed for this user. Install it from the Microsoft Store, then select Refresh."
            : "Installed versions");
        ShowSelected();
    }

    void ShowSelected()
    {
        GameText.Text = Selected is { } i ? $"{i.Edition} {i.Version}" : "Minecraft not found";
        GameDetail.Text = ClientState();
        LaunchButton.IsEnabled = Selected is not null;
        ListVersions();
    }

    // The arrow beside Launch: the same choice as the Versions page
    void ListVersions()
    {
        var menu = new MenuFlyout();
        for (var index = 0; index < _installs.Count; index++)
        {
            var choice = index;
            var item = new RadioMenuFlyoutItem { Text = $"{_installs[index].Edition} {_installs[index].Version}", GroupName = "version", IsChecked = index == Installs.SelectedIndex };
            item.Click += (_, _) => Installs.SelectedIndex = choice;
            menu.Items.Add(item);
        }
        VersionMenu.Flyout = menu;
        VersionMenu.IsEnabled = _installs.Count > 0;
    }

    string ClientState() =>
        !File.Exists(Path.Combine(AppContext.BaseDirectory, "Vareon.dll")) ? "Vareon.dll not built. Run build.cmd."
        : _vm.Settings.InjectTestDll ? "Vareon client ready" : "Vareon client is turned off in Settings";

    void OnSelect(object sender, SelectionChangedEventArgs e)
    {
        ShowSelected();
        if (Selected is not { } i || i.FamilyName == _vm.Settings.SelectedFamily) return;
        _vm.Settings.SelectedFamily = i.FamilyName;
        var result = _vm.Save();
        if (result != "Saved") VersionsStatus.Text = result;
    }

    void OnRefresh(object sender, RoutedEventArgs e) => Refresh();

    async void OnOpen(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string uri }) await Windows.System.Launcher.LaunchUriAsync(new Uri(uri));
    }

    async void OnLaunch(object sender, RoutedEventArgs e) => await StartGameAsync(null);

    // join is a server to connect to once the game is up
    async Task StartGameAsync(Server? join)
    {
        if (Selected is not { } install) { GameDetail.Text = "No Minecraft installation is selected"; return; }
        if (!LaunchButton.IsEnabled) return; // a launch is already in progress
        if (join is not null && GameWindow.Running(install))
        {
            try { await JoinAsync(install, join); }
            catch (Exception ex) { GameDetail.Text = "Couldn’t join: " + ex.Message; }
            return;
        }
        if (GameWindow.AlreadyInjected(install)) { GameDetail.Text = "Minecraft is already running with Vareon"; return; }
        LaunchButton.IsEnabled = false;
        try
        {
            var note = ApplyFpsUncap() + RemoveCrosshairPack();
            if (note != "") GameDetail.Text = note;
            if (!await _game.LaunchAsync(install)) GameDetail.Text = "Windows couldn’t start Minecraft. Try starting it from the Start menu.";
            else
            {
                GameDetail.Text = "Waiting for the Minecraft window…";
                if (_vm.Settings.MinimizeAfterLaunch && AppWindow.Presenter is OverlappedPresenter p) p.Minimize();
                GameDetail.Text = await GameWindow.PrepareAsync(install, _vm.Settings.InjectTestDll);
                if (join is not null && GameWindow.Running(install)) await JoinAsync(install, join);
                if (_vm.Settings.DiscordPresence) _ = DiscordPresence.RunAsync(_vm.Settings.DiscordAppId);
                if (_vm.Settings.CloseAfterLaunch) { Close(); return; }
            }
        }
        catch (Exception ex) { GameDetail.Text = "Launch failed: " + ex.Message; }
        LaunchButton.IsEnabled = true;
    }

    void OnNav(SelectorBar sender, SelectorBarSelectionChangedEventArgs e)
    {
        if (sender.SelectedItem?.Tag is string page) Show(page);
    }

    void OnSettings(object sender, RoutedEventArgs e)
    {
        Nav.SelectedItem = null;
        Show("Settings");
    }

    static readonly System.Net.Http.HttpClient NewsClient = new() { Timeout = TimeSpan.FromSeconds(10), MaxResponseContentBufferSize = 100_000 };

    // Plain text from NEWS.md on the main branch, fetched each time the page opens
    async void LoadNews()
    {
        NewsText.Text = "Loading...";
        try { NewsText.Text = await NewsClient.GetStringAsync("https://raw.githubusercontent.com/wintorss/vareonclient/main/NEWS.md"); }
        catch (Exception) { NewsText.Text = "News could not be loaded. Check your connection and try again."; }
    }

    void Show(string page)
    {
        if (CosmeticsPage is null || SkinsPage is null || Play is null || VersionsPage is null || SettingsPage is null || Pending is null) return; // XAML still loading
        Play.Visibility = page == "Play" ? Visibility.Visible : Visibility.Collapsed;
        SettingsPage.Visibility = page == "Settings" ? Visibility.Visible : Visibility.Collapsed;
        VersionsPage.Visibility = page == "Versions" ? Visibility.Visible : Visibility.Collapsed;
        SkinsPage.Visibility = page == "Skin Changer" ? Visibility.Visible : Visibility.Collapsed;
        CosmeticsPage.Visibility = page == "Cosmetics" ? Visibility.Visible : Visibility.Collapsed;
        NewsPage.Visibility = page == "News" ? Visibility.Visible : Visibility.Collapsed;
        if (page == "News") LoadNews();
        ShowCosmetics(page == "Cosmetics");
        Pending.Visibility = page is "Cosmetics" or "Skin Changer" or "Play" or "Versions" or "Settings" ? Visibility.Collapsed : Visibility.Visible;
        Pending.Text = page + " isn’t built yet";
    }

    void Persist()
    {
        var s = _vm.Settings;
        s.GameDirectory = GameDir.Text.Trim();
        s.LaunchArguments = Args.Text;
        s.DiscordPresence = Discord.IsOn; s.DiscordAppId = DiscordId.Text.Trim();
        s.MinimizeAfterLaunch = Minimize.IsOn;
        s.CloseAfterLaunch = CloseAfter.IsOn;
        s.FpsUncap = Uncap.IsOn;
        s.InjectTestDll = Inject.IsOn;
        if (LaunchButton.IsEnabled) GameDetail.Text = ClientState(); // not while a launch is in progress
        Status.Text = _vm.Save();
        if (s.GameDirectory != "" && !IsDataFolder(s.GameDirectory))
            Status.Text += ". That folder has no minecraftpe folder inside, so the default is used.";
    }
}
