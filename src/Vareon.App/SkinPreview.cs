using System.Numerics;
using System.Runtime.InteropServices.WindowsRuntime;
using Microsoft.UI.Xaml.Media.Imaging;
using Vareon.Core;
using Windows.Graphics.Imaging;
namespace Vareon.App;

// Small software renderer for the 3D skin model: orthographic, depth tested, hard pixel edges
sealed class SkinPreview(byte[] data, int width, int height)
{
    public const int W = 360, H = 570;
    readonly byte[] _pixels = data; readonly int _width = width;

    // A plain grey figure, used until a skin has been imported
    public static SkinPreview Blank()
    {
        var grey = new byte[64 * 64 * 4];
        for (var y = 0; y < 64; y++) for (var x = 0; x < 64; x++)
        {
            var i = (y * 64 + x) * 4;
            var baseLayer = y < 16 ? x < 32 : y < 32 || (y >= 48 && x >= 16 && x < 48);
            if (baseLayer) { grey[i] = grey[i + 1] = grey[i + 2] = 96; grey[i + 3] = 255; }
        }
        return new(grey, 64, 64);
    }
    public static async Task<SkinPreview> LoadAsync(string path)
    {
        using var file = File.OpenRead(path);
        var d = await BitmapDecoder.CreateAsync(file.AsRandomAccessStream());
        var pixels = (await d.GetPixelDataAsync(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Straight, new BitmapTransform(),
            ExifOrientationMode.IgnoreExifOrientation, ColorManagementMode.DoNotColorManage)).DetachPixelData();
        return new(pixels, (int)d.PixelWidth, (int)d.PixelHeight);
    }

    // A cape: one 2:1 picture, or several stacked downwards for an animation
    public static async Task<SkinPreview[]> LoadCapeAsync(string path)
    {
        var strip = await LoadAsync(path);
        var count = CapeArt.FrameCount(strip._width, strip._pixels.Length / 4 / strip._width);
        if (count == 0) throw new InvalidDataException("Not a cape image.");
        var size = strip._pixels.Length / count;
        return Enumerable.Range(0, count).Select(i => new SkinPreview(strip._pixels[(i * size)..((i + 1) * size)], strip._width, strip._width / 2)).ToArray();
    }
    // The 64x64 skin the client saves from the game, stored as RGBA
    public static SkinPreview FromGame(byte[] rgba)
    {
        var bgra = (byte[])rgba.Clone();
        for (var i = 0; i < bgra.Length; i += 4) (bgra[i], bgra[i + 2]) = (bgra[i + 2], bgra[i]);
        return new(bgra, 64, 64);
    }
    // Slim skins leave the fourth arm column clear
    public bool LooksSlim => height == _width && _pixels[(20 * (_width / 64) * _width + 54 * (_width / 64)) * 4 + 3] < 128;
    // The back of a cape, enlarged without smoothing
    public WriteableBitmap CapeThumbnail()
    {
        const int Zoom = 5;
        var bitmap = new WriteableBitmap(10 * Zoom, 16 * Zoom);
        var canvas = new byte[10 * Zoom * 16 * Zoom * 4];
        int unit = _width / 64;
        for (var y = 0; y < 16 * Zoom; y++) for (var x = 0; x < 10 * Zoom; x++)
            Array.Copy(_pixels, ((unit + y * unit / Zoom) * _width + unit + x * unit / Zoom) * 4, canvas, (y * 10 * Zoom + x) * 4, 4);
        canvas.CopyTo(bitmap.PixelBuffer);
        return bitmap;
    }

    // swing is how far the cape's hem hangs behind the shoulders, as a part of its length
    public void Render(WriteableBitmap target, float yaw, float pitch, bool slim, SkinPreview? cape = null, float swing = .14f)
    {
        var canvas = new byte[W * H * 4];
        var source = _pixels; var stride = _width;
        var depth = new float[W * H]; Array.Fill(depth, float.MinValue);
        var turn = Matrix4x4.CreateRotationY(yaw) * Matrix4x4.CreateRotationX(pitch);
        int unit = _width / 64; bool old = height * 2 == _width; float arm = slim ? 3 : 4;
        Vector3 Point(Vector3 p) => Vector3.Transform(p - new Vector3(0, 16, 0), turn) * new Vector3(15, 15, 15) + new Vector3(W / 2, H / 2, 0);

        void Face(Vector3 o, Vector3 u, Vector3 v, int tx, int ty, int tw, int th, bool mirror)
        {
            var a = Point(o); var b = Point(o + u) - a; var c = Point(o + v) - a;
            float det = b.X * c.Y - b.Y * c.X;
            if (MathF.Abs(det) < 1) return;
            int x0 = Math.Max(0, (int)(a.X + MathF.Min(0, b.X) + MathF.Min(0, c.X))), x1 = Math.Min(W - 1, (int)(a.X + MathF.Max(0, b.X) + MathF.Max(0, c.X)) + 1);
            int y0 = Math.Max(0, (int)(a.Y + MathF.Min(0, b.Y) + MathF.Min(0, c.Y))), y1 = Math.Min(H - 1, (int)(a.Y + MathF.Max(0, b.Y) + MathF.Max(0, c.Y)) + 1);
            for (var y = y0; y <= y1; y++)
            for (var x = x0; x <= x1; x++)
            {
                float px = x + .5f - a.X, py = y + .5f - a.Y, s = (px * c.Y - py * c.X) / det, t = (py * b.X - px * b.Y) / det;
                if (s < 0 || s >= 1 || t < 0 || t >= 1) continue;
                float z = a.Z + s * b.Z + t * c.Z; var i = y * W + x;
                if (z <= depth[i]) continue;
                var sx = (int)((mirror ? 1 - s : s) * tw * unit); sx = Math.Min(sx, tw * unit - 1);
                var from = ((ty * unit + (int)(t * th * unit)) * stride + tx * unit + sx) * 4;
                if (source[from + 3] < 128) continue;
                depth[i] = z; Array.Copy(source, from, canvas, i * 4, 3); canvas[i * 4 + 3] = 255;
            }
        }

        void Box(float x, float y, float z, int w, int h, int d, int tu, int tv, float grow = 0, bool mirror = false)
        {
            float l = x - grow, t = y - grow, k = z - grow, bw = w + 2 * grow, bh = h + 2 * grow, bd = d + 2 * grow;
            Vector3 right = new(bw, 0, 0), down = new(0, bh, 0), fwd = new(0, 0, bd);
            Face(new(l, t, k + bd), right, down, tu + d, tv + d, w, h, mirror);
            Face(new(l + bw, t, k), -right, down, tu + 2 * d + w, tv + d, w, h, mirror);
            Face(new(l, t, k), fwd, down, mirror ? tu + d + w : tu, tv + d, d, h, mirror);
            Face(new(l + bw, t, k + bd), -fwd, down, mirror ? tu : tu + d + w, tv + d, d, h, mirror);
            Face(new(l, t, k), right, fwd, tu + d, tv, w, d, mirror);
            Face(new(l, t + bh, k + bd), right, -fwd, tu + d + w, tv, w, d, mirror);
        }

        int a = (int)arm;
        Box(-4, 0, -4, 8, 8, 8, 0, 0); Box(-4, 0, -4, 8, 8, 8, 32, 0, .5f);
        Box(-4, 8, -2, 8, 12, 4, 16, 16);
        Box(-4 - arm, 8, -2, a, 12, 4, 40, 16); Box(-4, 20, -2, 4, 12, 4, 0, 16);
        if (old) { Box(4, 8, -2, a, 12, 4, 40, 16, 0, true); Box(0, 20, -2, 4, 12, 4, 0, 16, 0, true); }
        else
        {
            Box(4, 8, -2, a, 12, 4, 32, 48); Box(0, 20, -2, 4, 12, 4, 16, 48);
            Box(-4, 8, -2, 8, 12, 4, 16, 32, .25f);
            Box(-4 - arm, 8, -2, a, 12, 4, 40, 32, .25f); Box(4, 8, -2, a, 12, 4, 48, 48, .25f);
            Box(-4, 20, -2, 4, 12, 4, 0, 32, .25f); Box(0, 20, -2, 4, 12, 4, 0, 48, .25f);
        }
        if (cape != null)
        {
            source = cape._pixels; stride = cape._width; unit = cape._width / 64;
            Vector3 fall = new(0, 16, -16 * swing);
            Face(new(5, 8, -3), new(-10, 0, 0), fall, 1, 1, 10, 16, false);   // outer side
            Face(new(-5, 8, -2), new(10, 0, 0), fall, 12, 1, 10, 16, false);  // inner side
            Face(new(-5, 8, -3), new(0, 0, 1), fall, 0, 1, 1, 16, false);
            Face(new(5, 8, -2), new(0, 0, -1), fall, 11, 1, 1, 16, false);
            Face(new(-5, 8, -3), new(10, 0, 0), new(0, 0, 1), 1, 0, 10, 1, false);
        }
        canvas.CopyTo(target.PixelBuffer);
        target.Invalidate();
    }
}
