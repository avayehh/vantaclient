using Vareon.Core;
using Xunit;

public class CosmeticsTests
{
    [Fact]
    public void ReadsTheCatalogueThatShips()
    {
        var root = AppContext.BaseDirectory;
        while (!Directory.Exists(Path.Combine(root, "assets"))) root = Path.GetDirectoryName(root)!;
        var folder = Path.Combine(root, "assets", "cosmetics", "capes");
        var capes = Cosmetics.ParseCatalogue(File.ReadAllText(Path.Combine(folder, "catalogue.txt")));
        Assert.Contains(capes, c => c.Id == "vareon" && c.Owned);
        Assert.Contains(capes, c => !c.Owned);
        Assert.All(capes, c => Assert.Equal((64, 32), SkinPack.ReadSize(File.ReadAllBytes(Path.Combine(folder, c.File)))));
    }

    [Fact]
    public void RejectsBadCatalogueLines() =>
        Assert.Single(Cosmetics.ParseCatalogue("# c\na|A|a.png|1\r\nb|B|../b.png|1\nnone|N|n.png|1\nshort|x\n"));

    [Theory]
    [InlineData("1", "vareon")]
    [InlineData("0", "")]
    [InlineData("cape=crimson\nmovement=physics", "crimson")]
    public void ReadsOldAndNewState(string text, string cape) => Assert.Equal(cape, Cosmetics.ParseState(text).Cape);

    [Fact]
    public void SavesAndReloads()
    {
        var store = new CosmeticStore(Path.Combine(Path.GetTempPath(), Path.GetRandomFileName(), "cosmetics.txt"));
        Assert.Equal("vareon", store.Load(new("vareon", false)).Cape);
        store.Save(new("", true));
        Assert.Equal(new CosmeticState("", true), store.Load(new("vareon", false)));
    }
}
