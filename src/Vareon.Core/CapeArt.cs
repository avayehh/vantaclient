namespace Vareon.Core;

// A picture as straight-alpha BGRA, shown for Delay milliseconds
public sealed record Picture(byte[] Pixels, int Width, int Height, int Delay = 100);

// One GIF frame as stored: a patch at (Left, Top) on the canvas
public sealed record GifPatch(Picture Image, int Left, int Top, int Disposal);

// Turns any picture or GIF into the one format the game reads: a PNG with the frames stacked
// downwards, each in the 2:1 cape layout, plus a text file of delays.
public static class CapeArt
{
    public const int MaxWidth = 256, MaxFrames = 48;

    // GIF frames only hold what changed, so each is painted over what came before
    public static List<Picture> Compose(int width, int height, IEnumerable<GifPatch> patches)
    {
        var canvas = new byte[width * height * 4];
        var frames = new List<Picture>();
        foreach (var patch in patches)
        {
            var before = patch.Disposal == 3 ? (byte[])canvas.Clone() : null;
            var image = patch.Image;
            for (var y = 0; y < image.Height; y++)
            for (var x = 0; x < image.Width; x++)
            {
                int cx = patch.Left + x, cy = patch.Top + y, from = (y * image.Width + x) * 4;
                if (cx < 0 || cy < 0 || cx >= width || cy >= height || image.Pixels[from + 3] < 128) continue;
                Array.Copy(image.Pixels, from, canvas, (cy * width + cx) * 4, 4);
            }
            frames.Add(new((byte[])canvas.Clone(), width, height, image.Delay));
            if (patch.Disposal == 2)
                for (var y = Math.Max(0, patch.Top); y < Math.Min(height, patch.Top + image.Height); y++)
                for (var x = Math.Max(0, patch.Left); x < Math.Min(width, patch.Left + image.Width); x++)
                    Array.Clear(canvas, (y * width + x) * 4, 4);
            else if (before is not null) canvas = before;
        }
        return frames;
    }

    // Already a cape texture (64x32 or a multiple of it), rather than artwork to put on one
    public static bool IsLayout(int width, int height) => width == height * 2 && width % 64 == 0;

    public static (Picture Strip, List<int> Delays) Build(IReadOnlyList<Picture> frames)
    {
        if (frames.Count == 0) throw new InvalidDataException("That cape image has nothing in it.");
        var first = frames[0];
        var width = IsLayout(first.Width, first.Height) ? Math.Min(MaxWidth, first.Width / 64 * 64) : MaxWidth;
        while (width is not (64 or 128 or 256)) width -= 64;
        var count = Math.Min(MaxFrames, frames.Count);
        var strip = new byte[width * width / 2 * count * 4];
        var delays = new List<int>();
        for (var i = 0; i < count; i++)
        {
            // long animations drop frames evenly and keep their length
            int from = i * frames.Count / count, to = (i + 1) * frames.Count / count;
            var frame = Lay(frames[from], width);
            Array.Copy(frame, 0, strip, i * frame.Length, frame.Length);
            delays.Add(Math.Clamp(frames.Skip(from).Take(to - from).Sum(f => f.Delay is < 20 ? 100 : f.Delay), 20, 60000));
        }
        return (new(strip, width, width / 2 * count), delays);
    }

    static byte[] Lay(Picture p, int width)
    {
        var result = new byte[width * width / 2 * 4];
        void Copy(int x, int y, int sx, int sy) =>
            Array.Copy(p.Pixels, (Math.Clamp(sy, 0, p.Height - 1) * p.Width + Math.Clamp(sx, 0, p.Width - 1)) * 4, result, (y * width + x) * 4, 4);
        if (IsLayout(p.Width, p.Height))
        {
            for (var y = 0; y < width / 2; y++) for (var x = 0; x < width; x++) Copy(x, y, x * p.Width / width, y * p.Height / (width / 2));
            return result;
        }
        // Artwork: the middle of the picture, cropped to the cape's 10:16, on both sides and the edges
        int unit = width / 64;
        double cropWidth = Math.Min(p.Width, p.Height * 10.0 / 16), cropHeight = cropWidth * 16 / 10;
        double left = (p.Width - cropWidth) / 2, top = (p.Height - cropHeight) / 2;
        void Region(int x0, int y0, int w, int h)
        {
            for (var y = 0; y < h * unit; y++) for (var x = 0; x < w * unit; x++)
                Copy(x0 * unit + x, y0 * unit + y, (int)(left + (x + .5) * cropWidth / (w * unit)), (int)(top + (y + .5) * cropHeight / (h * unit)));
        }
        Region(1, 1, 10, 16); Region(12, 1, 10, 16);
        Region(0, 1, 1, 16); Region(11, 1, 1, 16); Region(1, 0, 10, 1); Region(11, 0, 10, 1);
        return result;
    }

    // A strip is a whole number of 2:1 frames
    public static int FrameCount(int width, int height) =>
        width is 64 or 128 or 256 or 512 && height >= width / 2 && height % (width / 2) == 0 && height / (width / 2) <= 64
            ? height / (width / 2) : 0;

    public static List<int> ParseDelays(string text, int frames)
    {
        var lines = text.Split('\n');
        return Enumerable.Range(0, frames)
            .Select(i => i < lines.Length && int.TryParse(lines[i].Trim(), out var ms) ? Math.Clamp(ms, 20, 60000) : 100).ToList();
    }

    public static int FrameAt(IReadOnlyList<int> delays, long ms)
    {
        var total = delays.Sum(d => (long)d);
        if (total <= 0) return 0;
        ms %= total;
        for (var i = 0; i < delays.Count; i++) { if (ms < delays[i]) return i; ms -= delays[i]; }
        return 0;
    }
}
