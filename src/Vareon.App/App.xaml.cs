using Microsoft.Extensions.DependencyInjection;
using Microsoft.UI.Xaml;
using Vareon.Core;
namespace Vareon.App;

public partial class App : Application
{
    Window? _window;
    public App() => InitializeComponent();

    static void MigrateLegacyData()
    {
        var root = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        var legacy = Path.Combine(root, "Vanta");
        var current = Path.Combine(root, "Vareon");
        Directory.CreateDirectory(current);
        if (!Directory.Exists(legacy)) return;
        try
        {
            foreach (var source in Directory.EnumerateFiles(legacy, "*", SearchOption.AllDirectories))
            {
                var destination = Path.Combine(current, Path.GetRelativePath(legacy, source));
                if (File.Exists(destination)) continue;
                Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
                File.Copy(source, destination);
            }
        }
        catch (IOException) { /* Preserve legacy data and retry next launch. */ }
        catch (UnauthorizedAccessException) { /* Preserve legacy data and retry next launch. */ }
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        MigrateLegacyData();
        var file = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Vareon", "settings.json");
        var services = new ServiceCollection()
            .AddSingleton(new SettingsStore(file))
            .AddSingleton<SettingsViewModel>()
            .AddSingleton<MinecraftService>()
            .AddSingleton<MainWindow>()
            .BuildServiceProvider();
        _window = services.GetRequiredService<MainWindow>();
        _window.Activate();
    }
}
