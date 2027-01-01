using Vareon.Core;
using Xunit;

public class OptionsTests
{
    [Fact]
    public void ReplacesOnlyExistingKeys()
    {
        var lines = new List<string> { "gfx_vsync:1" };
        Assert.Equal("1", GameOptions.Set(lines, "gfx_vsync", "0"));
        Assert.Null(GameOptions.Set(lines, "missing", "0"));
        Assert.Equal(["gfx_vsync:0"], lines);
    }
}
