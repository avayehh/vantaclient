using System.Diagnostics;
using System.IO.Pipes;
using System.Text.Json;
namespace Vareon.App;

// Talks to the local Discord client; the status lasts while both the launcher and Minecraft are open
static class DiscordPresence
{
    public static async Task RunAsync(string appId)
    {
        if (appId.Length == 0) return;
        try
        {
            using var pipe = new NamedPipeClientStream(".", "discord-ipc-0", PipeDirection.InOut, PipeOptions.Asynchronous);
            await pipe.ConnectAsync(3000);
            async Task Send(int op, object body)
            {
                var json = JsonSerializer.SerializeToUtf8Bytes(body);
                var packet = BitConverter.GetBytes(op).Concat(BitConverter.GetBytes(json.Length)).Concat(json).ToArray();
                await pipe.WriteAsync(packet);
                _ = await pipe.ReadAsync(new byte[4096]);
            }
            await Send(0, new { v = 1, client_id = appId });
            await Send(1, new { cmd = "SET_ACTIVITY", nonce = "1", args = new { pid = Environment.ProcessId,
                activity = new { details = "Playing Minecraft", state = "with Vareon",
                    timestamps = new { start = DateTimeOffset.UtcNow.ToUnixTimeSeconds() } } } });
            while (Process.GetProcessesByName("Minecraft.Windows").Length > 0) await Task.Delay(5000);
        }
        catch (Exception e) when (e is IOException or TimeoutException or UnauthorizedAccessException) { }
    }
}
