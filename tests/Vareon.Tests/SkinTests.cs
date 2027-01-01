using Vareon.Core;
using Xunit;

public class SkinTests
{
    [Fact]
    public void RejectsNonPng() => Assert.Throws<InvalidDataException>(() => SkinPack.ReadSize(new byte[30]));
}
