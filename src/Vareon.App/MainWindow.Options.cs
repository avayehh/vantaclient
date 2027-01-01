using Vareon.Core;
namespace Vareon.App;

public sealed partial class MainWindow
{
    // Runs before launch while the game is closed, because Minecraft rewrites options.txt on exit
    string ApplyFpsUncap()
    {
        if (System.Diagnostics.Process.GetProcessesByName("Minecraft.Windows").Length > 0) return "";
        var changed = 0;
        foreach (var folder in GameFolders())
        {
            var file = Path.Combine(folder, "minecraftpe", "options.txt");
            if (!File.Exists(file)) continue;
            var lines = File.ReadAllLines(file).ToList();
            var saved = _vm.Settings.PreviousVideo;
            var before = saved.GetValueOrDefault(file, "");
            if (_vm.Settings.FpsUncap)
            {
                var rate = GameOptions.Set(lines, "gfx_max_framerate", "0");
                var vsync = GameOptions.Set(lines, "gfx_vsync", "0");
                if (before == "") saved[file] = $"{rate}|{vsync}"; // remember the player's own values once
            }
            else if (before != "")
            {
                var old = before.Split('|');
                if (old[0] != "") GameOptions.Set(lines, "gfx_max_framerate", old[0]);
                if (old[1] != "") GameOptions.Set(lines, "gfx_vsync", old[1]);
                saved.Remove(file);
            }
            else continue;
            if (!File.Exists(file + ".vareon-backup")) File.Copy(file, file + ".vareon-backup");
            File.WriteAllLines(file, lines);
            changed++;
        }
        if (changed > 0) _vm.Save();
        return _vm.Settings.FpsUncap && changed == 0 ? " (FPS uncap: no options file found)" : "";
    }
}
