using Vareon.Core;
using Xunit;

public class VersionTests
{
    [Fact]
    public void DecodesPackageVersion() => Assert.Equal("1.21.20.3", GameVersion.FromPackage(1, 21, 2003));
}
