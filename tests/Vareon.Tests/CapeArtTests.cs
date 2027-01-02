using Vareon.Core;
using Xunit;

public class CapeArtTests
{
    static Picture Solid(int w, int h, byte value, int delay = 100)
    {
        var p = new byte[w * h * 4];
        for (var i = 0; i < p.Length; i += 4) { p[i] = value; p[i + 3] = 255; }
        return new(p, w, h, delay);
    }

    [Theory]
    [InlineData(64, 32, 64)]
    [InlineData(128, 64, 128)]
    [InlineData(512, 256, 256)]
    [InlineData(100, 160, 256)]
    [InlineData(44, 22, 256)]
    public void BuildsAStripTheGameAccepts(int w, int h, int width)
    {
        var (strip, delays) = CapeArt.Build([Solid(w, h, 9, 50), Solid(w, h, 200, 0)]);
        Assert.Equal((width, width), (strip.Width, strip.Height));
        Assert.Equal(2, CapeArt.FrameCount(strip.Width, strip.Height));
        Assert.Equal(new List<int> { 50, 100 }, delays);
        var face = (width / 64 * 1 * width + width / 64 * 1) * 4; // first texel of the outer side
        Assert.Equal((byte)9, strip.Pixels[face]);
        Assert.Equal((byte)200, strip.Pixels[face + strip.Pixels.Length / 2]);
    }

    [Fact]
    public void LongAnimationsKeepTheirLength()
    {
        var (strip, delays) = CapeArt.Build(Enumerable.Range(0, 120).Select(_ => Solid(64, 32, 1, 30)).ToList());
        Assert.Equal(CapeArt.MaxFrames, CapeArt.FrameCount(strip.Width, strip.Height));
        Assert.Equal(3600, delays.Sum());
    }

    [Fact]
    public void ComposesGifPatches()
    {
        var frames = CapeArt.Compose(4, 4, [new(Solid(4, 4, 1), 0, 0, 1), new(Solid(2, 2, 2), 1, 1, 2), new(Solid(1, 1, 3), 0, 0, 3), new(Solid(1, 1, 4), 3, 3, 1)]);
        byte At(int frame, int x, int y) => frames[frame].Pixels[(y * 4 + x) * 4];
        Assert.Equal((byte)2, At(1, 1, 1));
        Assert.Equal((byte)1, At(1, 0, 0));
        Assert.Equal((byte)0, At(2, 1, 1)); // cleared after the second frame
        Assert.Equal((byte)1, At(3, 0, 0)); // restored after the third
        Assert.Equal((byte)4, At(3, 3, 3));
    }

    [Fact]
    public void TimesFramesAsTheGameDoes()
    {
        var delays = CapeArt.ParseDelays("50\r\n200\njunk\n5\n", 4);
        Assert.Equal(new List<int> { 50, 200, 100, 20 }, delays);
        Assert.Equal(1, CapeArt.FrameAt(delays, 50));
        Assert.Equal(0, CapeArt.FrameAt(delays, 370));
    }
}
