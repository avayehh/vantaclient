using System.IO.Compression;
using System.Runtime.InteropServices;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Input;
using Windows.Storage.Pickers;
namespace Vareon.App;

public sealed partial class MainWindow
{
    [DllImport("user32.dll")] static extern uint MapVirtualKey(uint code, uint type);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetKeyNameText(int lParam, System.Text.StringBuilder name, int size);
    static string KeyFile => Path.Combine(Data, "menu-key.txt");
    bool _binding;

    static int ReadKey() => File.Exists(KeyFile) && int.TryParse(File.ReadAllText(KeyFile), out var k) ? k : 0xA1;

    void ShowKey(int key)
    {
        var scan = MapVirtualKey((uint)key, 4);
        var name = new System.Text.StringBuilder(64);
        GetKeyNameText((int)((scan & 0xFF) << 16) | ((scan & 0xE000) != 0 ? 1 << 24 : 0), name, 64);
        MenuKey.Content = "Open Vareon menu: " + name;
    }

    void OnBindKey(object sender, RoutedEventArgs e) { _binding = true; MenuKey.Content = "Press a key (Esc cancels)"; }

    void OnKey(object sender, KeyRoutedEventArgs e)
    {
        if (!_binding) return;
        e.Handled = true; _binding = false;
        // the scan code tells left and right Shift or Ctrl apart
        var key = (int)MapVirtualKey(e.KeyStatus.ScanCode | (e.KeyStatus.IsExtendedKey ? 0xE000u : 0), 3);
        if (key is 0 or 0x1B) { ShowKey(ReadKey()); return; }
        Directory.CreateDirectory(Data);
        File.WriteAllText(KeyFile, key.ToString());
        ShowKey(key);
    }

    // Earlier versions hid the crosshair with a resource pack. The client does it itself now, so take the pack out.
    string RemoveCrosshairPack()
    {
        try
        {
            const string id = "2d7c1f0e-93a4-4f7b-8a61-5c2e9b0d4a11";
            foreach (var folder in GameFolders())
            {
                var list = Path.Combine(folder, "minecraftpe", "global_resource_packs.json");
                if (File.Exists(list) && System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(list)) is System.Text.Json.Nodes.JsonArray packs)
                {
                    var before = packs.Count;
                    for (var i = packs.Count - 1; i >= 0; i--) if ((string?)packs[i]?["pack_id"] == id) packs.RemoveAt(i);
                    if (packs.Count != before) File.WriteAllText(list, packs.ToJsonString());
                }
                var ours = Path.Combine(folder, "resource_packs", "VareonNoCrosshair");
                if (Directory.Exists(ours)) Directory.Delete(ours, true);
            }
            return "";
        }
        catch (Exception e) { return " (Couldn’t remove the old crosshair pack: " + e.Message + ")"; }
    }

    T Picker<T>(T picker) { WinRT.Interop.InitializeWithWindow.Initialize(picker!, WinRT.Interop.WindowNative.GetWindowHandle(this)); return picker; }

    async void OnExport(object sender, RoutedEventArgs e)
    {
        try
        {
            var picker = Picker(new FileSavePicker { SuggestedFileName = "vareon-config" });
            picker.FileTypeChoices.Add("Vareon configuration", [".zip"]);
            if (await picker.PickSaveFileAsync() is not { } file) return;
            File.Delete(file.Path);
            ZipFile.CreateFromDirectory(Data, file.Path);
            Status.Text = "Exported";
        }
        catch (Exception ex) { Status.Text = ex.Message; }
    }

    async void OnImport(object sender, RoutedEventArgs e)
    {
        try
        {
            var picker = Picker(new FileOpenPicker());
            picker.FileTypeFilter.Add(".zip");
            if (await picker.PickSingleFileAsync() is not { } file) return;
            ZipFile.ExtractToDirectory(file.Path, Data, true);
            Status.Text = "Imported. Close and reopen Vareon to load it.";
        }
        catch (Exception ex) { Status.Text = ex.Message; }
    }

    // Old files are kept with a .old ending
    void OnReset(object sender, RoutedEventArgs e)
    {
        try
        {
            foreach (var name in new[] { "settings.json", "settings.json.bak", "client-v2.cfg", "menu-key.txt", "hotkeys.txt", "zoom.txt", "coords.txt", "hud-extra.txt", "crosshair-on.txt", "cosmetics.txt", "servers.json" })
                if (File.Exists(Path.Combine(Data, name))) File.Move(Path.Combine(Data, name), Path.Combine(Data, name + ".old"), true);
            Status.Text = "Reset. Close and reopen Vareon.";
        }
        catch (Exception ex) { Status.Text = ex.Message; }
    }
}
