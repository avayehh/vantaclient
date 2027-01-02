using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using Vareon.Core;
namespace Vareon.App;

// Only ever touches Minecraft.Windows from the selected package, and only loads Vareon.dll
static class GameWindow
{
    public static async Task<string> PrepareAsync(MinecraftInstall install, bool inject)
    {
        Process? game = null;
        for (var i = 0; i < 60 && game is null; i++)
        {
            await Task.Delay(1000);
            game = Process.GetProcessesByName("Minecraft.Windows")
                .FirstOrDefault(p => p.MainWindowHandle != 0 && Family(p) == install.FamilyName);
        }
        if (game is null) return "Minecraft started, but its window wasn’t found";

        for (var i = 0; i < 15; i++) // the game can reset its title while loading
        {
            game.Refresh();
            if (game.HasExited) return "Minecraft closed during startup";
            SetWindowText(game.MainWindowHandle, $"Vareon {AppVersion} ({install.Version})");
            await Task.Delay(1000);
        }
        if (!inject) return "Minecraft is running";
        var dll = Path.Combine(AppContext.BaseDirectory, "Vareon.dll");
        if (!File.Exists(dll)) return "Vareon.dll not found in " + AppContext.BaseDirectory;
        return await Task.Run(() => Load(game.Id, dll)) ? "Vareon loaded. Press Right Shift in a world." : "Vareon failed to load";
    }

    static string AppVersion => typeof(GameWindow).Assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()!.InformationalVersion;

    public static bool Running(MinecraftInstall install) =>
        Process.GetProcessesByName("Minecraft.Windows").Any(p => p.MainWindowHandle != 0 && Family(p) == install.FamilyName);

    // True if the selected Minecraft is already running with Vareon loaded
    public static bool AlreadyInjected(MinecraftInstall install)
    {
        foreach (var p in Process.GetProcessesByName("Minecraft.Windows"))
        {
            if (Family(p) != install.FamilyName) continue;
            try
            {
                if (!p.Modules.Cast<ProcessModule>().Any(m => m.ModuleName.Equals("Vareon.dll", StringComparison.OrdinalIgnoreCase))) continue;
                SetForegroundWindow(p.MainWindowHandle);
                return true;
            }
            catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception) { }
        }
        return false;
    }

    [DllImport("user32.dll")] static extern bool SetForegroundWindow(nint window);

    static string Family(Process p)
    {
        try
        {
            var length = 256;
            var name = new StringBuilder(length);
            return GetPackageFamilyName(p.Handle, ref length, name) == 0 ? name.ToString() : "";
        }
        catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception) { return ""; }
    }

    static bool Load(int pid, string dll)
    {
        var process = OpenProcess(0x043A, false, pid);
        if (process == 0) return false;
        var bytes = Encoding.Unicode.GetBytes(dll + '\0');
        var memory = VirtualAllocEx(process, 0, (nuint)bytes.Length, 0x3000, 0x04);
        nint thread = 0;
        uint code = 0;
        var finished = false;
        if (memory != 0 && WriteProcessMemory(process, memory, bytes, (nuint)bytes.Length, 0))
        {
            var loadLibrary = NativeLibrary.GetExport(NativeLibrary.Load("kernel32.dll"), "LoadLibraryW");
            thread = CreateRemoteThread(process, 0, 0, loadLibrary, memory, 0, 0);
            if (thread != 0 && WaitForSingleObject(thread, 10000) == 0)
                finished = GetExitCodeThread(thread, out code);
        }
        // if the thread may still be running, it still needs the memory
        if (memory != 0 && (thread == 0 || finished)) VirtualFreeEx(process, memory, 0, 0x8000);
        if (thread != 0) CloseHandle(thread);
        CloseHandle(process);
        return finished && code != 0;
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool SetWindowText(nint window, string text);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern int GetPackageFamilyName(nint process, ref int length, StringBuilder name);
    [DllImport("kernel32.dll")] static extern nint OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll")] static extern nint VirtualAllocEx(nint process, nint address, nuint size, uint type, uint protect);
    [DllImport("kernel32.dll")] static extern bool VirtualFreeEx(nint process, nint address, nuint size, uint type);
    [DllImport("kernel32.dll")] static extern bool WriteProcessMemory(nint process, nint address, byte[] data, nuint size, nint written);
    [DllImport("kernel32.dll")] static extern nint CreateRemoteThread(nint process, nint attributes, nuint stack, nint start, nint parameter, uint flags, nint id);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(nint handle, uint milliseconds);
    [DllImport("kernel32.dll")] static extern bool GetExitCodeThread(nint thread, out uint code);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(nint handle);
}
