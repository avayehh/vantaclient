using Vareon.Core;
using Xunit;

public class ServerTests
{
    [Theory]
    [InlineData("Play.Example.NET", "play.example.net", 19132)]
    [InlineData(" mc.example.org:25000 ", "mc.example.org", 25000)]
    [InlineData("192.168.1.5", "192.168.1.5", 19132)]
    public void ReadsAddresses(string text, string host, int port)
    {
        var server = Servers.Parse(text)!;
        Assert.Equal((host, port), (server.Host, server.Port));
    }

    [Theory]
    [InlineData("")]
    [InlineData("hello")]
    [InlineData("a.com:0")]
    [InlineData("a.com:70000")]
    [InlineData("a.com&x=1")]
    [InlineData("http://a.com")]
    public void RejectsBadAddresses(string text) => Assert.Null(Servers.Parse(text));

    [Fact]
    public void BuildsLinksAndDomains()
    {
        Assert.Equal("minecraft://connect/?serverUrl=a.example.com&serverPort=19132", Servers.Parse("a.example.com")!.ConnectLink(false));
        Assert.Equal("example.com", Servers.Domain("play.eu.example.com"));
        Assert.Equal("example.co.uk", Servers.Domain("mc.example.co.uk"));
        Assert.Null(Servers.Domain("10.0.0.1"));
        Assert.True(Servers.IsPrivate("172.20.0.1"));
        Assert.False(Servers.IsPrivate("play.example.com"));
    }

    [Fact]
    public void KeepsTenInOrder()
    {
        var path = Path.Combine(Path.GetTempPath(), Path.GetRandomFileName(), "servers.json");
        Servers.Save(path, Enumerable.Range(0, 12).Select(i => Servers.Parse($"s{i}.example.com", "Server " + i)!));
        var loaded = Servers.Load(path);
        Assert.Equal(10, loaded.Count);
        Assert.Equal("Server 0", loaded[0].Name);
        File.WriteAllText(path, "not json");
        Assert.Empty(Servers.Load(path));
    }
}
