using Microsoft.Extensions.DependencyInjection;
using Microsoft.UI.Xaml;
using Vanta.Core;
namespace Vanta.App;

public partial class App : Application
{
    Window? _window;
    public App() => InitializeComponent();

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        var file = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Vanta", "settings.json");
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
