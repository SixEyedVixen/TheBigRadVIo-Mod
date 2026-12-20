using System.Drawing;
using System.Reflection;

internal static class Brand
{
    internal const string Version = "2.1.0-ytmrs.1";
    internal static readonly Color Background = Color.FromArgb(19, 12, 28);
    internal static readonly Color Surface = Color.FromArgb(34, 23, 48);
    internal static readonly Color Border = Color.FromArgb(93, 65, 111);
    internal static readonly Color Text = Color.FromArgb(250, 246, 252);
    internal static readonly Color Muted = Color.FromArgb(202, 188, 215);
    internal static readonly Color Pink = Color.FromArgb(255, 105, 199);
    internal static readonly Color Turquoise = Color.FromArgb(72, 240, 230);
    internal static readonly Color Violet = Color.FromArgb(196, 154, 255);
    internal static readonly Color VioletSurface = Color.FromArgb(62, 37, 89);

    internal static Bitmap LoadArtwork()
    {
        using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("SpotifyRadio.BrandArtwork")) {
            if (stream == null) return null;
            using (var image = Image.FromStream(stream)) return new Bitmap(image);
        }
    }
}
