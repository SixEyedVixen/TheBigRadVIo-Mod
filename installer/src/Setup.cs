using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using Microsoft.Win32;

[assembly: AssemblyProduct("TheBigRadVIo Installer")]
[assembly: AssemblyTitle("TheBigRadVIo Installer")]
[assembly: AssemblyVersion("2.0.1.0")]
[assembly: AssemblyInformationalVersion(Brand.Version)]

sealed class Engine : IDisposable
{
    static readonly string[] Payload = {
        "node.exe", "NODE-LICENSE.txt", "VISE-LICENSE.txt", "RadioVolume-LICENSE.txt", "engine/Install.mjs", "engine/LICENSE", "engine/README.txt",
        "engine/audio-check.exe", "engine/audio-setup.mjs",
        "engine/assets/SpotifyStation.rgb", "engine/assets/YTMusicRadio.rgb", "engine/assets/LocalMusicRadio.rgb",
        "engine/mods/TheBigRadVIo.ini",
        "engine/mods/TheBigRadVIoMetadata.exe", "engine/mods/TheBigRadVIoAudio.exe",
        "engine/mods/zTheBigRadVIo.dll", "engine/mods/TheBigRadVIoVise.asi", "engine/tools/setup-transaction.mjs", "engine/tools/prepare-wktt-logo.mjs", "engine/tools/reencode-chunk.mjs"
    };
    string directory;

    void Extract()
    {
        if (directory != null) return;
        directory = Path.Combine(Path.GetTempPath(), "TheBigRadVIoSetup-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        try {
            using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("TheBigRadVIo.Payload"))
            using (var zip = new ZipArchive(stream, ZipArchiveMode.Read))
                foreach (var name in Payload) {
                    var entry = zip.GetEntry(name) ?? zip.GetEntry(name.Replace('/', '\\'));
                    if (entry == null) throw new InvalidDataException("Missing setup component: " + name);
                    var file = Path.Combine(directory, name);
                    Directory.CreateDirectory(Path.GetDirectoryName(file));
                    using (var input = entry.Open())
                    using (var output = new FileStream(file, FileMode.CreateNew, FileAccess.Write))
                        input.CopyTo(output);
                }
        } catch { Dispose(); throw; }
    }

    static string Quote(string value)
    {
        return "\"" + Regex.Replace(value, "(\\\\*)(\"|$)", m =>
            m.Groups[1].Value + m.Groups[1].Value + (m.Groups[2].Value == "\"" ? "\\\"" : "")) + "\"";
    }

    public string Run(string action, string root, string game, Action<string> progress)
    {
        return Run(action, root, game, progress, null);
    }

    public string Run(string action, string root, string game, Action<string> progress, string loader, bool allowRecoveredArtwork = false)
    {
        Extract();
        string script = Path.Combine(directory, "engine", "Install.mjs");
        var start = new ProcessStartInfo(Path.Combine(directory, "node.exe"),
            Quote(script) + " " + Quote(action) + " " + Quote(root) +
            (String.IsNullOrWhiteSpace(game) ? "" : " " + Quote(game)) +
            (String.IsNullOrWhiteSpace(loader) ? "" : " " + Quote("--loader=" + loader)) +
            (allowRecoveredArtwork ? " --allow-recovered-artwork" : "")) {
            WorkingDirectory = Path.GetDirectoryName(script), UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardOutput = true, RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8
        };
        start.EnvironmentVariables.Remove("NODE_OPTIONS");
        start.EnvironmentVariables.Remove("NODE_PATH");
        using (var installer = Process.GetCurrentProcess())
            start.EnvironmentVariables["BIGRADVIO_INSTALLER_PID"] = installer.Id.ToString(CultureInfo.InvariantCulture);
        var stdout = new StringBuilder();
        var stderr = new StringBuilder();
        using (var process = new Process {StartInfo = start}) {
            process.OutputDataReceived += (sender, e) => {
                if (e.Data == null) return;
                if (e.Data.StartsWith("@stage:", StringComparison.Ordinal)) {
                    if (progress != null) progress(e.Data.Substring(7));
                }
                else stdout.AppendLine(e.Data);
            };
            process.ErrorDataReceived += (sender, e) => { if (e.Data != null) stderr.AppendLine(e.Data); };
            process.Start();
            process.BeginOutputReadLine();
            process.BeginErrorReadLine();
            process.WaitForExit();
            if (process.ExitCode != 0) throw new InvalidOperationException((stdout.ToString() + stderr).Trim());
        }
        return stdout.ToString().Trim();
    }

    public static string Licenses()
    {
        using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("TheBigRadVIo.Payload"))
        using (var zip = new ZipArchive(stream, ZipArchiveMode.Read)) {
            var text = new StringBuilder();
            foreach (string name in new[]{"engine/LICENSE", "NODE-LICENSE.txt", "VISE-LICENSE.txt", "RadioVolume-LICENSE.txt"}) {
                var entry = zip.GetEntry(name) ?? zip.GetEntry(name.Replace('/', '\\'));
                using (var reader = new StreamReader(entry.Open(), Encoding.UTF8))
                    text.AppendLine(name).AppendLine().AppendLine(reader.ReadToEnd()).AppendLine();
            }
            return text.ToString().Replace("\r\n", "\n").Replace("\n", "\r\n");
        }
    }

    public void Dispose()
    {
        if (directory == null) return;
        var folders = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var name in Payload) {
            var file = Path.Combine(directory, name);
            try { File.Delete(file); } catch (IOException) {}
            for (var folder = Path.GetDirectoryName(file); folder != directory; folder = Path.GetDirectoryName(folder))
                folders.Add(folder);
        }
        foreach (var folder in folders.OrderByDescending(value => value.Length).Concat(new[]{directory}))
            try { Directory.Delete(folder, false); } catch (IOException) {}
        directory = null;
    }
}

sealed class LoaderStatus
{
    public bool installed { get; set; }
    public bool available { get; set; }
    public string reason { get; set; }
    public string mods { get; set; }
}

sealed class Layout
{
    public string root { get; set; }
    public string mods { get; set; }
    public string game { get; set; }
    public bool installed { get; set; }
    public bool legacy { get; set; } // installed by a version before 2.2.0, with the old file names
    public bool viceHook { get; set; }
    public bool vise { get; set; }
    public bool pending { get; set; }
    public string loader { get; set; }
    public bool installedLoaderAvailable { get; set; }
    public Dictionary<string, LoaderStatus> loaders { get; set; }
    public string sourceMode { get; set; }
    public string artworkMode { get; set; }
    public bool artworkOwnershipIncomplete { get; set; }
    public string musicFolder { get; set; }
    public bool ytmAutoplay { get; set; }
    public bool ytmPopups { get; set; }
    public int ytmMasterVolume { get; set; }
    public string[] legacyYtm { get; set; }
}

static class InstallerText
{
    internal static void Draw(Graphics graphics, string text, Font font, Rectangle bounds, Color color,
                              StringAlignment alignment, System.Drawing.Text.HotkeyPrefix mnemonic)
    {
        using (var brush = new SolidBrush(color))
        using (var format = new StringFormat {
            Alignment = alignment,
            LineAlignment = StringAlignment.Center,
            FormatFlags = StringFormatFlags.NoWrap,
            Trimming = StringTrimming.EllipsisCharacter,
            HotkeyPrefix = mnemonic
        }) graphics.DrawString(text, font, brush, bounds, format);
    }
}

sealed class InstallerButton : Button
{
    protected override void OnPaint(PaintEventArgs e)
    {
        if (Enabled) {
            base.OnPaint(e);
            return;
        }

        using (var fill = new SolidBrush(Setup.Card)) e.Graphics.FillRectangle(fill, ClientRectangle);
        ControlPaint.DrawBorder(e.Graphics, ClientRectangle, Setup.Border, ButtonBorderStyle.Solid);
        InstallerText.Draw(e.Graphics, Text, Font, ClientRectangle, Setup.DisabledText, StringAlignment.Center,
            UseMnemonic ? System.Drawing.Text.HotkeyPrefix.Hide : System.Drawing.Text.HotkeyPrefix.None);
    }
}

sealed class BrandRule : Control
{
    internal BrandRule()
    {
        Dock = DockStyle.Fill;
        Margin = Padding.Empty;
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        if (ClientSize.Width == 0 || ClientSize.Height == 0) return;
        using (var brush = new LinearGradientBrush(ClientRectangle, Brand.Pink, Brand.Turquoise, 0f)) {
            brush.InterpolationColors = new ColorBlend {
                Colors = new[]{Brand.Pink, Brand.Violet, Brand.Turquoise},
                Positions = new[]{0f, 0.52f, 1f}
            };
            e.Graphics.FillRectangle(brush, ClientRectangle);
        }
    }
}

sealed class Setup : Form
{
    static readonly Color Background = Brand.Background;
    internal static readonly Color Card = Brand.Surface;
    internal static readonly Color Border = Brand.Border;
    static readonly Color Foreground = Brand.Text;
    internal static readonly Color DisabledText = Color.FromArgb(0x85, 0x85, 0x85);
    internal static readonly Color Muted = Brand.Muted;
    static readonly Color Warning = Color.FromArgb(255, 189, 133);
    readonly Engine engine = new Engine();
    readonly Bitmap stationArtwork = Brand.LoadArtwork();
    readonly ComboBox language = new ComboBox();
    readonly ComboBox source = new ComboBox();
    readonly CheckBox ytmAutoplay = new CheckBox(), ytmPopups = new CheckBox();
    readonly TrackBar ytmVolume = new TrackBar {Minimum = 0, Maximum = 200};
    readonly TextBox root = new TextBox(), game = new TextBox(), details = new TextBox();
    readonly Label subtitle = new Label(), rootLabel = new Label(), gameLabel = new Label(),
        state = new Label(), audioTitle = new Label(), audioGuide = new Label(), status = new Label(),
        ytmVolumeTitle = new Label(), ytmVolumeValue = new Label();
    readonly Button browse = new InstallerButton(), browseGame = new InstallerButton(), detect = new InstallerButton(),
        install = new InstallerButton(), update = new InstallerButton(), uninstall = new InstallerButton(),
        mixer = new InstallerButton(), confirm = new InstallerButton(), verify = new InstallerButton(), setupAudio = new InstallerButton(),
        diagnose = new InstallerButton();
    readonly RadioButton loaderAuto = new RadioButton(), loaderVice = new RadioButton(), loaderVise = new RadioButton();
    readonly Label loaderAutoText = new Label(), loaderViceText = new Label(), loaderViseText = new Label();
    readonly Label loaderTitle = new Label(), loaderDetails = new Label(), loaderNotice = new Label();
    readonly ProgressBar progress = new ProgressBar();
    readonly LinkLabel legal = new LinkLabel();
    readonly LinkLabel musicFolder = new LinkLabel();
    readonly System.Windows.Forms.Timer refresh = new System.Windows.Forms.Timer();
    readonly float pixelScale;
    Layout layout;
    bool busy, changing, spanish, manualGame, changingYtmOptions;
    Dictionary<string, object> lastPreview;

    string T(string en, string es) { return spanish ? es : en; }

    public Setup()
    {
        Text = "TheBigRadVIo v" + Brand.Version;
        Icon = System.Drawing.Icon.ExtractAssociatedIcon(typeof(Setup).Assembly.Location);
        StartPosition = FormStartPosition.CenterScreen;
        SuspendLayout();
        AutoScaleMode = AutoScaleMode.None;
        using (var graphics = Graphics.FromHwnd(IntPtr.Zero)) pixelScale = graphics.DpiX / 96f;
        // These table rows are defined in code, so scale their fixed measurements once.
        var area = Screen.PrimaryScreen.WorkingArea;
        var clientHeight = Math.Min(Pixels(795), area.Height - (Height - ClientSize.Height));
        ClientSize = new Size(Pixels(840), clientHeight);
        MinimumSize = new Size(Pixels(760), Math.Min(Pixels(740), area.Height));
        if (clientHeight < Pixels(740)) {
            AutoScroll = true;
            AutoScrollMinSize = new Size(0, Pixels(740));
        }
        BackColor = Background;
        ForeColor = Foreground;
        Font = new Font("Segoe UI", 10);
        DoubleBuffered = true;
        BuildInterface();
        language.SelectedIndex = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "es" ? 1 : 0;
        Translate();
        refresh.Interval = 450;
        refresh.Tick += async (sender, e) => { refresh.Stop(); await Inspect(false); };
        root.TextChanged += (sender, e) => {
            if (changing) return;
            layout = null; manualGame = false; game.Clear(); ResetLoader(); UpdateButtons();
            refresh.Stop(); refresh.Start();
        };
        game.TextChanged += (sender, e) => { if (!changing) manualGame = true; };
        Shown += async (sender, e) => await RestorePathsOrDetect();
        FormClosing += (sender, e) => {
            if (busy) {
                e.Cancel = true;
                status.Text = T("Wait for the current operation to finish.", "Espera a que termine la operación en curso.");
            }
        };
        FormClosed += (sender, e) => engine.Dispose();
        ResumeLayout(true);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing && stationArtwork != null) stationArtwork.Dispose();
        base.Dispose(disposing);
    }

    int Pixels(int value) { return (int)Math.Round(value * pixelScale); }

    Padding Spacing(int left, int top, int right, int bottom)
    {
        return new Padding(Pixels(left), Pixels(top), Pixels(right), Pixels(bottom));
    }

    Label Caption(Label label, string text, float size, Color color)
    {
        label.Text = text;
        label.ForeColor = color;
        label.Font = new Font("Segoe UI", size);
        label.Dock = DockStyle.Fill;
        label.TextAlign = ContentAlignment.MiddleLeft;
        return label;
    }

    void Style(Button button, bool primary)
    {
        button.AutoSize = true;
        button.Padding = Spacing(10, 1, 10, 1);
        button.Height = Pixels(36);
        button.Margin = Spacing(0, 5, 8, 4);
        button.FlatStyle = FlatStyle.Flat;
        button.FlatAppearance.BorderColor = primary ? Brand.Pink : Border;
        button.FlatAppearance.MouseOverBackColor = primary ? Brand.Violet : Brand.VioletSurface;
        button.FlatAppearance.MouseDownBackColor = primary ? Brand.Turquoise : Border;
        button.BackColor = primary ? Brand.Pink : Card;
        button.ForeColor = primary ? Background : Foreground;
        button.UseVisualStyleBackColor = false;
        button.Cursor = Cursors.Hand;
    }

    void Field(TextBox box)
    {
        box.Dock = DockStyle.Fill;
        box.Margin = Spacing(0, 8, 10, 0);
        box.BackColor = Card;
        box.ForeColor = Foreground;
        box.BorderStyle = BorderStyle.FixedSingle;
    }

    static TableLayoutPanel Table(int columns)
    {
        return new TableLayoutPanel {ColumnCount = columns, Dock = DockStyle.Fill, Margin = Padding.Empty};
    }

    static FlowLayoutPanel Row(params Control[] controls)
    {
        var row = new FlowLayoutPanel {Dock = DockStyle.Fill, Margin = Padding.Empty, WrapContents = false};
        row.Controls.AddRange(controls);
        return row;
    }

    void Add(TableLayoutPanel panel, Control control, int height)
    {
        int row = panel.RowCount++;
        panel.RowStyles.Add(height == 0 ? new RowStyle(SizeType.Percent, 100) : new RowStyle(SizeType.Absolute, Pixels(height)));
        panel.Controls.Add(control, 0, row);
    }

    void BuildInterface()
    {
        var body = Table(1);
        body.Padding = Spacing(30, 22, 30, 20);
        Controls.Add(body);
        var header = Table(3);
        header.RowCount = 1;
        header.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
        header.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, Pixels(82)));
        header.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        header.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, Pixels(132)));
        var artwork = new PictureBox {
            Image = stationArtwork, SizeMode = PictureBoxSizeMode.Zoom, Dock = DockStyle.Fill,
            Margin = Spacing(0, 0, 14, 6), TabStop = false, AccessibleName = "TheBigRadVIo"
        };
        header.Controls.Add(artwork, 0, 0);
        var heading = Table(1);
        heading.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        var title = Caption(new Label(), "TheBigRadVIo", 27, Foreground);
        title.Font = new Font("Segoe UI Semibold", 27);
        title.Margin = subtitle.Margin = Padding.Empty;
        Add(heading, title, 44);
        Add(heading, Caption(subtitle, "", 10, Brand.Violet), 20);
        header.Controls.Add(heading, 1, 0);
        language.DropDownStyle = ComboBoxStyle.DropDownList;
        language.Items.AddRange(new object[]{"English", "Español"});
        language.Dock = DockStyle.Top;
        language.Margin = Spacing(0, 12, 0, 0);
        StyleChoice(language);
        language.SelectedIndexChanged += (sender, e) => { spanish = language.SelectedIndex == 1; Translate(); };
        header.Controls.Add(language, 2, 0);
        Add(body, header, 72);
        Add(body, new BrandRule(), 3);
        Add(body, Caption(rootLabel, "", 11, Foreground), 27);
        foreach (var button in new[]{browse, browseGame, detect, update, uninstall, mixer, confirm, verify, setupAudio, diagnose}) Style(button, false);
        Style(install, true);
        Field(root);
        Field(game);

        var pathRow = Table(2);
        pathRow.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        pathRow.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        pathRow.Controls.Add(root, 0, 0);
        var pathButtons = Row(browse, detect);
        pathButtons.AutoSize = true;
        pathRow.Controls.Add(pathButtons, 1, 0);
        Add(body, pathRow, 42);

        Add(body, Caption(gameLabel, "", 10, Muted), 25);
        var gameRow = Table(2);
        gameRow.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        gameRow.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        gameRow.Controls.Add(game, 0, 0);
        gameRow.Controls.Add(browseGame, 1, 0);
        Add(body, gameRow, 42);
        Add(body, Caption(state, "", 10, Muted), 26);
        Add(body, Caption(loaderTitle, "", 10, Foreground), 22);
        // Keep native radios in a single group and paint captions as ordinary labels.
        var loaderRow = Row(loaderAuto, loaderAutoText, loaderVice, loaderViceText, loaderVise, loaderViseText);
        loaderRow.BackColor = Background;
        StyleLoaderOption(loaderAuto, loaderAutoText);
        StyleLoaderOption(loaderVice, loaderViceText);
        StyleLoaderOption(loaderVise, loaderViseText);
        Add(body, loaderRow, 27);
        Add(body, Caption(loaderDetails, "", 9, Muted), 38);
        Add(body, Caption(loaderNotice, "", 9, Warning), 25);
        ResetLoader();
        Add(body, Row(install, update, uninstall), 45);

        var audio = Table(1);
        audio.Padding = Spacing(15, 7, 15, 8);
        audio.BackColor = Card;
        var audioHeader = Table(3);
        audioHeader.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        audioHeader.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        audioHeader.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        audioHeader.Controls.Add(Caption(audioTitle, "", 12, Brand.Violet), 0, 0);
        source.DropDownStyle = ComboBoxStyle.DropDownList;
        source.Width = Pixels(162);
        source.Anchor = AnchorStyles.Right;
        source.Margin = Spacing(0, 0, 12, 0);
        StyleChoice(source);
        audioHeader.Controls.Add(source, 1, 0);
        musicFolder.AutoSize = true;
        musicFolder.Anchor = AnchorStyles.Right;
        musicFolder.LinkColor = Brand.Turquoise;
        musicFolder.ActiveLinkColor = Brand.Pink;
        musicFolder.VisitedLinkColor = Brand.Turquoise;
        musicFolder.DisabledLinkColor = DisabledText;
        audioHeader.Controls.Add(musicFolder, 2, 0);
        Add(audio, audioHeader, 32);
        Add(audio, Caption(audioGuide, "", 10, Muted), 71);
        ytmAutoplay.AutoSize = ytmPopups.AutoSize = true;
        ytmAutoplay.ForeColor = ytmPopups.ForeColor = Foreground;
        ytmAutoplay.BackColor = ytmPopups.BackColor = Card;
        Add(audio, Row(ytmAutoplay, ytmPopups), 27);
        ytmVolume.Minimum = 0; ytmVolume.Maximum = 200; ytmVolume.TickFrequency = 25;
        ytmVolume.SmallChange = 5; ytmVolume.LargeChange = 10; ytmVolume.Width = Pixels(230);
        ytmVolume.Margin = Spacing(5, 0, 5, 0); ytmVolume.BackColor = Card;
        ytmVolumeTitle.AutoSize = ytmVolumeValue.AutoSize = true;
        ytmVolumeTitle.ForeColor = Foreground;
        ytmVolumeValue.ForeColor = Brand.Turquoise;
        var volumeRow = Row(ytmVolumeTitle, ytmVolume, ytmVolumeValue);
        volumeRow.Padding = Spacing(0, 0, 0, 0);
        Add(audio, volumeRow, 34);
        Add(audio, Row(setupAudio, mixer, confirm, verify, diagnose), 46);
        Add(body, audio, 225);

        Add(body, Caption(status, "", 10, Brand.Turquoise), 38);
        progress.Dock = DockStyle.Fill;
        progress.Visible = false;
        progress.Margin = Spacing(0, 3, 0, 4);
        Add(body, progress, 12);
        details.ReadOnly = true;
        details.Multiline = true;
        details.ScrollBars = ScrollBars.Vertical;
        details.AccessibleName = "Details / Detalles";
        Field(details);
        details.ForeColor = Muted;
        Add(body, details, 0);
        legal.Margin = Spacing(0, 6, 0, 0);
        legal.Dock = DockStyle.Fill;
        legal.LinkColor = Muted;
        legal.ActiveLinkColor = Brand.Pink;
        legal.LinkClicked += (sender, e) => ShowLicenses();
        Add(body, legal, 29);

        browse.Click += async (sender, e) => {
            var selected = BrowseRunner(root.Text);
            if (selected == null) return;
            SetRoot(selected);
            await Inspect(true);
        };
        browseGame.Click += (sender, e) => {
            var chosen = Browse(game.Text);
            if (chosen == null) return;
            game.Text = chosen;
            RememberPaths();
        };
        game.Validated += (sender, e) => { if (!changing && manualGame) RememberPaths(); };
        detect.Click += async (sender, e) => await Detect();
        install.Click += async (sender, e) => await Operate("install");
        update.Click += async (sender, e) => await Operate(layout != null && layout.pending ? "recover" : "update");
        uninstall.Click += async (sender, e) => await Operate("uninstall");
        mixer.Click += (sender, e) => {
            try { Process.Start("ms-settings:apps-volume"); }
            catch (Exception error) { ShowError(error); }
        };
        confirm.Click += async (sender, e) => await Operate("audio");
        verify.Click += async (sender, e) => await Operate("verify-audio");
        setupAudio.Click += async (sender, e) => await ScanAudio();
        source.SelectionChangeCommitted += async (sender, e) => await SwitchSource();
        ytmAutoplay.CheckedChanged += async (sender, e) => { if (!changingYtmOptions) await SaveYtmOptions(false); };
        ytmPopups.CheckedChanged += async (sender, e) => { if (!changingYtmOptions) await SaveYtmOptions(false); };
        ytmVolume.ValueChanged += (sender, e) => UpdateYtmVolumeLabel();
        ytmVolume.MouseUp += async (sender, e) => await SaveYtmOptions(true);
        ytmVolume.KeyUp += async (sender, e) => await SaveYtmOptions(true);
        musicFolder.LinkClicked += async (sender, e) => await ChooseMusicFolder();
        diagnose.Click += async (sender, e) => await ExportDiagnostics();
    }

    static void StyleChoice(ComboBox choice)
    {
        choice.BackColor = Card;
        choice.ForeColor = Foreground;
        choice.DrawMode = DrawMode.OwnerDrawFixed;
        choice.DrawItem += (sender, e) => {
            bool selected = (e.State & DrawItemState.Selected) == DrawItemState.Selected;
            using (var brush = new SolidBrush(selected && choice.Enabled ? Brand.VioletSurface : Card)) e.Graphics.FillRectangle(brush, e.Bounds);
            if (e.Index >= 0) TextRenderer.DrawText(e.Graphics, choice.Items[e.Index].ToString(), choice.Font,
                e.Bounds, choice.Enabled ? Foreground : DisabledText, TextFormatFlags.Left | TextFormatFlags.VerticalCenter);
            e.DrawFocusRectangle();
        };
    }

    void Translate()
    {
        subtitle.Text = T("Installer  ·  v", "Instalador  ·  v") + Brand.Version;
        rootLabel.Text = T("Runner folder", "Carpeta del runner");
        root.AccessibleName = rootLabel.Text;
        gameLabel.Text = T("Game folder  ·  optional if the runner already knows it", "Carpeta del juego  ·  opcional si el runner ya la conoce");
        game.AccessibleName = gameLabel.Text;
        browse.Text = browseGame.Text = T("Browse…", "Examinar…");
        detect.Text = T("Detect", "Detectar");
        install.Text = T("Install", "Instalar");
        update.Text = layout != null && layout.pending ? T("Recover", "Recuperar") : T("Update", "Actualizar");
        uninstall.Text = T("Uninstall", "Desinstalar");
        loaderTitle.Text = T("Mod loader", "Cargador de mods");
        audioTitle.Text = T("Audio source", "Fuente de audio");
        source.AccessibleName = audioTitle.Text;
        musicFolder.Text = T("Music folder…", "Carpeta de música…");
        setupAudio.Text = T("Set up audio", "Configurar audio");
        mixer.Text = T("Open volume mixer", "Abrir mezclador");
        confirm.Text = T("Confirm and test", "Confirmar y probar");
        verify.Text = T("Test again", "Repetir prueba");
        diagnose.Text = T("Diagnostics", "Diagnosticar");
        ytmAutoplay.Text = T("Play on first tune-in", "Reproducir al sintonizar por primera vez");
        ytmPopups.Text = T("YouTube Music popups", "Avisos de YouTube Music");
        ytmVolumeTitle.Text = T("YouTube Music volume", "Volumen de YouTube Music");
        UpdateYtmVolumeLabel();
        legal.Text = T("Licenses", "Licencias");
        status.Text = layout == null
            ? T("Choose your runner folder to begin.", "Elige la carpeta del runner para comenzar.")
            : T("Installation detected.", "Instalación detectada.");
        UpdateButtons();
    }

    void StyleLoaderOption(RadioButton option, Label caption)
    {
        option.AutoSize = false;
        option.Size = new Size(Pixels(17), Pixels(21));
        option.Margin = Spacing(0, 2, 0, 0);
        option.BackColor = Background;
        caption.AutoSize = true;
        caption.Margin = Spacing(0, 5, 18, 0);
        caption.BackColor = Background;
        caption.Click += (sender, e) => { if (option.Enabled) option.PerformClick(); };
        option.CheckedChanged += (sender, e) => UpdateButtons();
    }

    void UpdateLoaderCaption(RadioButton option, Label caption, string value)
    {
        option.AccessibleName = value;
        caption.Text = value;
        caption.ForeColor = !option.Enabled ? DisabledText :
            option.Checked ? Brand.Turquoise : Foreground;
    }

    void ResetLoader() { loaderAuto.Checked = true; }

    LoaderStatus Loader(string id)
    {
        LoaderStatus result;
        return layout != null && layout.loaders != null && layout.loaders.TryGetValue(id, out result) ? result : null;
    }

    string LoaderLabel(string id) { return id == "vise" ? "VISE" : "ViceHook"; }

    string LoaderSummary(string id)
    {
        var candidate = Loader(id);
        var label = LoaderLabel(id) + "  ";
        if (candidate == null || !candidate.installed) return label + T("not found", "no detectado");
        if (candidate.available) return label + T("installed and compatible", "instalado y compatible");
        switch (candidate.reason) {
            case "missingProxy": return label + T("detected · needs the VISE x64 xinput1_4.dll proxy", "detectado · requiere el proxy x64 xinput1_4.dll de VISE");
            case "invalidImage": return label + T("detected · a readable Windows x64 DLL is required", "detectado · requiere una DLL Windows x64 legible");
            case "redirected": return label + T("detected · the mods folder is redirected or invalid", "detectado · la carpeta de mods está redirigida o no es válida");
            default: return label + T("detected · requirements not met", "detectado · no cumple los requisitos");
        }
    }

    string RequestedLoader()
    {
        return loaderVice.Checked ? "vicehook" : loaderVise.Checked ? "vise" : "auto";
    }

    string SelectedLoader()
    {
        if (layout == null) return null;
        string choice = RequestedLoader();
        if (choice == "auto") {
            if (layout.viceHook == layout.vise) return null;
            choice = layout.vise ? "vise" : "vicehook";
            if (layout.installed && choice != layout.loader) return null;
        }
        var candidate = Loader(choice);
        if (candidate == null || !candidate.available) return null;
        return layout.installed && choice == layout.loader && !layout.installedLoaderAvailable ? null : choice;
    }

    void UpdateButtons()
    {
        root.Enabled = browse.Enabled = detect.Enabled =
            language.Enabled = mixer.Enabled = !busy;
        game.Enabled = browseGame.Enabled = !busy && (layout == null || !layout.installed);
        bool ready = !busy && layout != null;
        bool legacyYtm = layout != null && layout.legacyYtm != null && layout.legacyYtm.Length > 0;
        string selected = SelectedLoader();
        bool canSelect = ready && !layout.pending;
        loaderVice.Enabled = canSelect && layout.viceHook && (!layout.installed || layout.loader != "vicehook" || layout.installedLoaderAvailable);
        loaderVise.Enabled = canSelect && layout.vise && (!layout.installed || layout.loader != "vise" || layout.installedLoaderAvailable);
        loaderAuto.Enabled = canSelect && layout.viceHook != layout.vise &&
            (!layout.installed || ((layout.loader == "vise") == layout.vise && layout.installedLoaderAvailable));
        UpdateLoaderCaption(loaderAuto, loaderAutoText, T("Automatic detection", "Detección automática"));
        UpdateLoaderCaption(loaderVice, loaderViceText, "ViceHook");
        UpdateLoaderCaption(loaderVise, loaderViseText, "VISE");
        install.Enabled = canSelect && !layout.installed && selected != null && !legacyYtm;
        update.Enabled = ready && (layout.pending || (layout.installed && selected != null && !legacyYtm));
        update.Text = ready && layout.pending ? T("Recover", "Recuperar") :
            ready && layout.installed && selected != null && selected != layout.loader
                ? T("Change loader", "Cambiar cargador") : T("Update", "Actualizar");
        uninstall.Enabled = ready && layout.installed && !layout.pending;
        source.Enabled = musicFolder.Enabled = uninstall.Enabled && !layout.legacy;
        string mode = layout == null ? "app" : layout.sourceMode;
        bool audioDesktop = Same(mode, "app") || Same(mode, "ytmdesktop") || Same(mode, "ytmrs");
        ytmAutoplay.Enabled = ytmPopups.Enabled = ytmVolume.Enabled = source.Enabled &&
            (Same(mode, "ytmdesktop") || Same(mode, "ytmrs"));
        confirm.Enabled = verify.Enabled = source.Enabled && audioDesktop;
        setupAudio.Enabled = ready && audioDesktop;
        diagnose.Enabled = ready;
        UpdateSource();
        foreach (var button in new[]{install, update}) {
            button.BackColor = button.Enabled ? Brand.Pink : Card;
            button.ForeColor = button.Enabled ? Background : DisabledText;
            button.FlatAppearance.BorderColor = button.Enabled ? Brand.Pink : Border;
            button.FlatAppearance.MouseOverBackColor = Brand.Violet;
            button.FlatAppearance.MouseDownBackColor = Brand.Turquoise;
        }
        if (layout == null) {
            state.Text = T("Select the runner folder or its bin folder.",
                           "Selecciona la carpeta del runner o su carpeta bin.");
            state.ForeColor = Muted;
            loaderDetails.Text = loaderNotice.Text = "";
            return;
        }
        state.ForeColor = layout.viceHook || layout.vise ? Brand.Turquoise : Warning;
        state.Text = layout.installed ? T("TheBigRadVIo installed with ", "TheBigRadVIo instalado con ") + LoaderLabel(layout.loader)
            : T("TheBigRadVIo is not installed", "TheBigRadVIo sin instalar");
        loaderDetails.Text = LoaderSummary("vicehook") + Environment.NewLine + LoaderSummary("vise");
        if (layout.pending) loaderNotice.Text = T("Recover the interrupted operation before choosing a loader.", "Recupera la operación interrumpida antes de elegir un cargador.");
        else if (legacyYtm) loaderNotice.Text = T("A standalone YTMDesktop Spotify Radio variant is installed. Remove it with its original installer before installing this unified edition.",
            "Hay instalada una variante independiente de Spotify Radio para YTMDesktop. Elimínala con su instalador original antes de instalar esta edición unificada.");
        else if (layout.viceHook && layout.vise)
            loaderNotice.Text = RequestedLoader() == "auto"
                ? T("Both loaders are available. Select ViceHook or VISE.", "Ambos cargadores están disponibles. Elige ViceHook o VISE.")
                : T("Automatic detection requires exactly one compatible loader.", "La detección automática requiere un único cargador compatible.");
        else if (layout.installed && !layout.installedLoaderAvailable)
            loaderNotice.Text = T("The registered loader is unavailable at its installed path.", "El cargador registrado no está disponible en su ruta instalada.");
        else if (!layout.viceHook && !layout.vise)
            loaderNotice.Text = T("No compatible loader found in this folder.", "No se encontró un cargador compatible en esta carpeta.");
        else loaderNotice.Text = "";
    }

    static bool Same(string left, string right) { return String.Equals(left, right, StringComparison.OrdinalIgnoreCase); }

    static string AudioSourceName(string mode)
    {
        return Same(mode, "ytmdesktop") ? "YTMDesktop" : Same(mode, "ytmrs") ? "ytm-rs" : "Spotify";
    }

    void UpdateSource()
    {
        string mode = layout == null ? "app" : layout.sourceMode;
        string local = T("Local music", "Música local");
        bool external = Same(mode, "external");
        source.BeginUpdate();
        try {
            if (source.Items.Count != (external ? 5 : 4) || !Same(source.Items[1] as string, local)) {
                source.Items.Clear();
                source.Items.AddRange(new object[]{"Spotify", local, "YTMDesktop", "ytm-rs"});
                if (external) source.Items.Add(T("External app", "Aplicación externa"));
            }
            source.SelectedIndex = Same(mode, "app") ? 0 : Same(mode, "folder") ? 1 :
                Same(mode, "ytmdesktop") ? 2 : Same(mode, "ytmrs") ? 3 : external ? 4 : -1;
        changingYtmOptions = true;
        ytmAutoplay.Checked = layout != null && layout.ytmAutoplay;
        ytmPopups.Checked = layout != null && layout.ytmPopups;
        ytmVolume.Value = Math.Max(0, Math.Min(200, layout == null ? 100 : layout.ytmMasterVolume));
        changingYtmOptions = false;
        } finally { source.EndUpdate(); }

        if (Same(mode, "folder"))
            audioGuide.Text = T("Use Music folder to choose where to play your files from. To return to Spotify, close the runner and select Spotify above.",
                "Usa Carpeta de música para elegir de dónde reproducir tus archivos. Para volver a Spotify, cierra el runner y selecciona Spotify arriba.");
        else if (Same(mode, "ytmdesktop"))
            audioGuide.Text = T("YTMDesktop is selected. Keep it playing on an alternate output that is not your Windows default and cannot be heard. Do not mute the app. Confirm and test this source before opening the runner. Browser tabs are not supported.",
                "YTMDesktop está seleccionado. Déjalo reproduciendo en una salida alternativa que no sea la predeterminada de Windows y que no se escuche. No silencies la aplicación. Confirma y prueba esta fuente antes de abrir el runner. No se admiten pestañas del navegador.");
        else if (Same(mode, "ytmrs"))
            audioGuide.Text = T("ytm-rs is selected. Keep it playing on an alternate output that is not your Windows default and cannot be heard. Do not mute the app. Confirm and test this source before opening the runner. Browser tabs are not supported.",
                "ytm-rs está seleccionado. Déjalo reproduciendo en una salida alternativa que no sea la predeterminada de Windows y que no se escuche. No silencies la aplicación. Confirma y prueba esta fuente antes de abrir el runner. No se admiten pestañas del navegador.");
        else if (external)
            audioGuide.Text = T("An external app is selected in TheBigRadVIo.ini. Close the runner before changing the source.",
                "Hay una aplicación externa seleccionada en TheBigRadVIo.ini. Cierra el runner antes de cambiar de fuente.");
        else
            audioGuide.Text = T(
                "Close the runner and play Spotify on This computer. Check your outputs, then use the mixer to move only Spotify to a physically silent alternative. Keep the runner on your usual output. Confirm and listen to the short test before opening the runner.",
                "Cierra el runner y reproduce Spotify en Este equipo. Revisa tus salidas y usa el mezclador para asignar solo Spotify a una alternativa que no se oiga físicamente. Deja el runner en su salida habitual. Confirma y escucha la prueba breve antes de abrir el runner.");
    }

    string Browse(string current)
    {
        using (var dialog = new FolderBrowserDialog {
            ShowNewFolderButton = false,
            Description = T("Choose an existing folder.", "Elige una carpeta existente.")
        }) {
            if (Directory.Exists(current)) dialog.SelectedPath = current;
            return dialog.ShowDialog(this) == DialogResult.OK ? dialog.SelectedPath : null;
        }
    }

    // A folder dialog does not list files, so people looking for vodka.exe see an empty folder. Let them pick the program.
    string BrowseRunner(string current)
    {
        using (var dialog = new OpenFileDialog {
            Title = T("Choose your runner: vodka.exe, larp.exe or tequila.exe", "Elige tu runner: vodka.exe, larp.exe o tequila.exe"),
            Filter = T("Runner", "Runner") + "|vodka*.exe;larp*.exe;tequila*.exe;game_scarlett_master.exe|" +
                T("Programs", "Programas") + "|*.exe",
            CheckFileExists = true, DereferenceLinks = true
        }) {
            if (Directory.Exists(current)) dialog.InitialDirectory = current;
            return dialog.ShowDialog(this) == DialogResult.OK ? Path.GetDirectoryName(dialog.FileName) : null;
        }
    }

    async Task ChooseMusicFolder()
    {
        if (busy || layout == null || !layout.installed || layout.pending) return;
        string selected = Browse(layout.musicFolder ?? Environment.GetFolderPath(Environment.SpecialFolder.MyMusic));
        if (selected == null) { UpdateSource(); return; }
        await SaveSource("folder", selected, true);
    }

    async Task SwitchSource()
    {
        if (busy || layout == null || !layout.installed || layout.pending) return;
        int selection = source.SelectedIndex;
        if (selection < 0 || selection > 3) return;
        bool local = selection == 1;
        string mode = local ? "folder" : selection == 2 ? "ytmdesktop" : selection == 3 ? "ytmrs" : "app";
        if (local && String.IsNullOrEmpty(layout.musicFolder)) await ChooseMusicFolder();
        else if (!Same(layout.sourceMode, mode) || !Same(layout.artworkMode, mode)) await SaveSource("source", mode, local);
    }

    async Task SaveYtmOptions(bool changeVolume)
    {
        if (busy || layout == null || !layout.installed ||
            (!Same(layout.sourceMode, "ytmdesktop") && !Same(layout.sourceMode, "ytmrs"))) return;
        if (changeVolume && ytmVolume.Value == layout.ytmMasterVolume) return;
        string value = (ytmAutoplay.Checked ? "1" : "0") + "," + (ytmPopups.Checked ? "1" : "0");
        if (changeVolume) value += "," + ytmVolume.Value.ToString(CultureInfo.InvariantCulture);
        string sourceName = Same(layout.sourceMode, "ytmrs") ? "ytm-rs" : "YTMDesktop";
        Begin(T("Saving " + sourceName + " preferences…", "Guardando las preferencias de " + sourceName + "…"));
        try {
            await Task.Run(() => engine.Run("ytm-options", layout.root, value, null));
            await LoadLayout(false);
            status.Text = T(sourceName + " preferences saved.", "Se guardaron las preferencias de " + sourceName + ".");
        } catch (Exception error) { ShowError(error); }
        finally { End(); }
    }

    void UpdateYtmVolumeLabel()
    {
        ytmVolumeValue.Text = ytmVolume.Value.ToString(CultureInfo.InvariantCulture) + "%";
    }

    bool ConfirmRecoveredArtwork(string mode)
    {
        if (!layout.artworkOwnershipIncomplete || String.IsNullOrEmpty(mode) || Same(layout.artworkMode, mode)) return false;
        return MessageBox.Show(this,
            T("This game's owner list was recovered and only lists this runner. Apply the selected source logo only if no other runner uses this game folder. Both backups will be verified and kept.",
              "Se recuperó el registro de esta carpeta del juego y solo figura este runner. Aplica el logo de la fuente solo si ningún otro runner usa esta carpeta. Se verificarán y conservarán ambos respaldos."),
            T("Confirm station logo change", "Confirmar cambio de logo"), MessageBoxButtons.YesNo,
            MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) == DialogResult.Yes;
    }

    async Task SaveSource(string action, string value, bool local)
    {
        string runner = layout.root;
        bool allowRecoveredArtwork = ConfirmRecoveredArtwork(local ? "folder" : value);
        Begin(T("Saving audio source…", "Guardando la fuente de audio…"));
        try {
            string result = await Task.Run(() => engine.Run(action, runner, value, null, null, allowRecoveredArtwork));
            await LoadLayout(false);
            lastPreview = null;
            bool sharedArtwork = result.Contains("The source was saved. The shared game artwork was kept");
            details.Text = TranslateArtwork(result);
            if (result.Contains("Recovered the previous game transaction")) {
                status.Text = T("Recovery complete. Select the source again.", "Recuperación completada. Selecciona la fuente de nuevo.");
                return;
            }
            if (result.Contains("The artwork was kept because the game owner list was recovered")) {
                status.ForeColor = Warning;
                status.Text = T("Source saved. The current logo was kept.", "Fuente guardada. Se conservó el logo actual.");
                return;
            }
            if (sharedArtwork) {
                status.ForeColor = Warning;
                status.Text = T("Source saved. The logo is shared with other runners.",
                                "Fuente guardada. El logo se comparte con otros runners.");
                return;
            }
            status.Text = local
                ? T("Local music selected. You can open the runner.", "Música local seleccionada. Ya puedes abrir el runner.")
                : Same(value, "ytmdesktop")
                    ? T("YTMDesktop selected. Confirm and test its alternate output before opening the runner.", "YTMDesktop seleccionado. Confirma y prueba su salida alternativa antes de abrir el runner.")
                    : Same(value, "ytmrs")
                        ? T("ytm-rs selected. Confirm and test its alternate output before opening the runner.", "ytm-rs seleccionado. Confirma y prueba su salida alternativa antes de abrir el runner.")
                        : T("Spotify selected. You can check the output with Confirm and test.", "Spotify seleccionado. Puedes comprobar la salida con Confirmar y probar.");
        } catch (Exception error) { ShowError(error); }
        finally { End(); }
    }

    string TranslateArtwork(string text)
    {
        if (!spanish) return text;
        return text
            .Replace("Updated the station artwork and preserved the original backup.",
                     "Se actualizó el logo de la estación y se conservó el respaldo original.")
            .Replace("The source was saved. The shared game artwork was kept because other runners may use it.",
                     "Se guardó la fuente. Se conservó el logo compartido porque otros runners podrían usarlo.")
            .Replace("The artwork was kept because the game owner list was recovered and could be incomplete.",
                     "Se conservó el logo porque el registro de propietarios del juego se recuperó y podría estar incompleto.");
    }

    void SetRoot(string folder)
    {
        refresh.Stop();
        changing = true;
        root.Text = folder;
        game.Clear();
        changing = false;
        manualGame = false;
        layout = null;
        ResetLoader();
        lastPreview = null;
    }

    sealed class SavedPaths
    {
        public string Runner { get; set; }
        public string Game { get; set; }
    }

    static string PathsFile()
    {
        return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                            "TheBigRadVIo", "installer-paths.json");
    }

    static bool IsAbsoluteFolder(string input)
    {
        return !String.IsNullOrWhiteSpace(input) && Path.IsPathRooted(input) &&
               Same(Path.GetFullPath(input).TrimEnd('\\'),input.TrimEnd('\\'));
    }

    static string ValidGameFolder(string input)
    {
        if (!IsAbsoluteFolder(input)) return null;
        return File.Exists(Path.Combine(input,"data.rpf")) &&
               File.Exists(Path.Combine(input,"data","ttdb","ui","ttdb_ui.ttpf")) ? Path.GetFullPath(input) : null;
    }

    static SavedPaths ReadPaths(string filename)
    {
        try {
            var info = new FileInfo(filename);
            if (!info.Exists || info.Length > 16384) return null;
            var saved = new JavaScriptSerializer().Deserialize<SavedPaths>(File.ReadAllText(filename));
            if (saved == null || !IsAbsoluteFolder(saved.Runner)) return null;
            saved.Runner = FindRoot(saved.Runner);
            if (saved.Runner == null) return null;
            try { saved.Game = ValidGameFolder(saved.Game); }
            catch (ArgumentException) { saved.Game = null; }
            catch (NotSupportedException) { saved.Game = null; }
            catch (IOException) { saved.Game = null; }
            return saved;
        } catch (IOException) {} catch (UnauthorizedAccessException) {}
          catch (ArgumentException) {} catch (InvalidOperationException) {} catch (NotSupportedException) {}
        return null;
    }

    static void WritePaths(string filename, SavedPaths paths)
    {
        string directory = Path.GetDirectoryName(filename);
        Directory.CreateDirectory(directory);
        string pending = Path.Combine(directory, "paths-" + Guid.NewGuid().ToString("N") + ".tmp");
        try {
            File.WriteAllText(pending, new JavaScriptSerializer().Serialize(paths));
            if (File.Exists(filename)) File.Replace(pending,filename,null);
            else File.Move(pending,filename);
        } finally { File.Delete(pending); }
    }

    void RememberPaths()
    {
        try {
            string runner = FindRoot(root.Text.Trim());
            if (runner == null) return;
            string selectedGame = ValidGameFolder(game.Text.Trim());
            var prior = ReadPaths(PathsFile());
            if (prior != null && Same(prior.Runner,runner)) {
                if (selectedGame == null) selectedGame = prior.Game;
                if (Same(prior.Game,selectedGame)) return;
            }
            WritePaths(PathsFile(), new SavedPaths {Runner=runner,Game=selectedGame});
        } catch (IOException) {} catch (UnauthorizedAccessException) {}
          catch (ArgumentException) {} catch (NotSupportedException) {}
    }

    async Task RestorePathsOrDetect()
    {
        var saved = ReadPaths(PathsFile()) ?? ReadPaths(Path.Combine(Environment.GetFolderPath(
            Environment.SpecialFolder.LocalApplicationData), "SpotifyRadio", "installer-paths.json")); // before 2.2.0
        if (saved == null) {
            await Detect();
            return;
        }
        SetRoot(saved.Runner);
        if (saved.Game != null) game.Text = saved.Game;
        await Inspect(true);
    }

    // The second name is from before 2.2.0.
    static bool HasManifest(string folder)
    {
        return File.Exists(Path.Combine(folder, "TheBigRadVIo-install.json")) ||
               File.Exists(Path.Combine(folder, "SpotifyRadio-install.json"));
    }

    static string FindRoot(string input)
    {
        if (String.IsNullOrWhiteSpace(input) || !Directory.Exists(input)) return null;
        var folder = new DirectoryInfo(input);
        if (Same(folder.Name, "mods") && folder.Parent != null) folder = folder.Parent;
        if (Same(folder.Name, "bin") && folder.Parent != null && (RunnerIdentity.HasRunner(folder.FullName) ||
            HasManifest(folder.FullName) || HasManifest(folder.Parent.FullName)))
            folder = folder.Parent;
        return HasManifest(folder.FullName) || HasManifest(Path.Combine(folder.FullName, "bin")) ||
               RunnerIdentity.HasRunner(folder.FullName) ||
               RunnerIdentity.HasRunner(Path.Combine(folder.FullName, "bin")) ? folder.FullName : null;
    }

    static void ReadRegisteredRoots(List<string> candidates)
    {
        foreach (var hive in new[]{Registry.CurrentUser, Registry.LocalMachine})
            try {
                using (var uninstall = hive.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall")) {
                    if (uninstall == null) continue;
                    foreach (string name in uninstall.GetSubKeyNames())
                        using (var entry = uninstall.OpenSubKey(name)) {
                            if (entry == null) continue;
                            var title = entry.GetValue("DisplayName") as string;
                            if (Same(title, "LARP") || (title != null && title.StartsWith("LarpCity", StringComparison.OrdinalIgnoreCase)))
                                candidates.Add(entry.GetValue("InstallLocation") as string);
                        }
                }
            } catch (System.Security.SecurityException) {} catch (UnauthorizedAccessException) {}
    }

    static string[] FindInstallations()
    {
        var candidates = new List<string>();
        foreach (var process in Process.GetProcessesByName("larp"))
            using (process) {
                try { candidates.Add(Path.GetDirectoryName(process.MainModule.FileName)); }
                catch (System.ComponentModel.Win32Exception) {} catch (InvalidOperationException) {}
            }
        foreach (var start in new[]{Environment.CurrentDirectory, AppDomain.CurrentDomain.BaseDirectory}) {
            var parent = new DirectoryInfo(start);
            for (int level = 0; parent != null && level < 4; ++level, parent = parent.Parent)
                candidates.Add(parent.FullName);
        }
        ReadRegisteredRoots(candidates);
        string home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        var places = new List<string> {
            Path.Combine(home, "Downloads"), Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
            Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData)
        };
        foreach (var drive in DriveInfo.GetDrives())
            if (drive.DriveType == DriveType.Fixed) places.Add(Path.Combine(drive.Name, "Games"));
        foreach (var place in places.Where(Directory.Exists))
            try { candidates.AddRange(Directory.EnumerateDirectories(place).Where(folder => Regex.IsMatch(Path.GetFileName(folder), "^(larp|vodka|vise)", RegexOptions.IgnoreCase)).Take(60)); }
            catch (IOException) {} catch (UnauthorizedAccessException) {}
        return candidates.Select(FindRoot).Where(value => value != null).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
    }

    async Task Detect()
    {
        if (busy) return;
        Begin(T("Looking for runners…", "Buscando runners…"));
        try {
            var found = await Task.Run((Func<string[]>)FindInstallations);
            if (found.Length == 1) SetRoot(found[0]);
            else if (found.Length > 1) {
                string chosen = ChooseInstallation(found);
                if (chosen != null) SetRoot(chosen);
            } else {
                status.Text = T("No runner was detected. Select its folder using Browse.", "No se detectó ningún runner. Selecciona su carpeta con Examinar.");
                return;
            }
            await LoadLayout();
        } catch (Exception error) { ShowError(error); }
        finally { End(); }
    }

    string ChooseInstallation(string[] found)
    {
        using (var dialog = new Form { Text = rootLabel.Text, StartPosition = FormStartPosition.CenterParent,
                ClientSize = new Size(Pixels(620), Pixels(200)), BackColor = Background, ForeColor = Foreground, Font = Font,
                MinimizeBox = false, MaximizeBox = false, FormBorderStyle = FormBorderStyle.FixedDialog }) {
            var list = new ListBox {Dock = DockStyle.Fill, BackColor = Card, ForeColor = Foreground};
            list.Items.AddRange(found);
            list.SelectedIndex = 0;
            var accept = new InstallerButton {Text = T("Select", "Elegir"), DialogResult = DialogResult.OK, Dock = DockStyle.Bottom};
            Style(accept, true);
            dialog.Controls.Add(list);
            dialog.Controls.Add(accept);
            dialog.AcceptButton = accept;
            return dialog.ShowDialog(this) == DialogResult.OK ? list.SelectedItem as string : null;
        }
    }

    void ShowLicenses()
    {
        using (var dialog = new Form {Text = legal.Text, StartPosition = FormStartPosition.CenterParent,
                ClientSize = new Size(Pixels(640), Pixels(460)), BackColor = Card, ForeColor = Foreground,
                MinimizeBox = false, MaximizeBox = false}) {
            var text = new TextBox {Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical};
            Field(text);
            text.Text = Engine.Licenses();
            dialog.Controls.Add(text);
            dialog.ShowDialog(this);
        }
    }

    void Begin(string message)
    {
        busy = true;
        status.ForeColor = Brand.Turquoise;
        status.Text = message;
        details.Clear();
        progress.Style = ProgressBarStyle.Marquee;
        progress.Visible = true;
        UpdateButtons();
    }

    void End()
    {
        busy = false;
        progress.Style = ProgressBarStyle.Blocks;
        progress.Visible = false;
        UpdateButtons();
    }

    async Task Inspect(bool showInvalid)
    {
        if (busy) return;
        var selected = FindRoot(root.Text.Trim());
        if (selected == null) {
            if (showInvalid) ShowError(new InvalidOperationException("Runner executable was not found."));
            return;
        }
        Begin(T("Checking the installation…", "Comprobando la instalación…"));
        try { await LoadLayout(); }
        catch (Exception error) { ShowError(error); }
        finally { End(); }
    }

    async Task LoadLayout(bool report = true)
    {
        string selected = FindRoot(root.Text.Trim());
        if (selected == null) throw new InvalidOperationException("Runner executable was not found.");
        string result = await Task.Run(() => engine.Run("status", selected, null, stage => {}));
        layout = new JavaScriptSerializer().Deserialize<Layout>(result);
        changing = true;
        root.Text = layout.root;
        if (layout.installed || !manualGame) {
            var saved = String.IsNullOrWhiteSpace(layout.game) ? ReadPaths(PathsFile()) : null;
            game.Text = layout.game ?? "";
            if (saved != null && Same(saved.Runner,layout.root) && saved.Game != null) game.Text = saved.Game;
        }
        changing = false;
        RememberPaths();
        if (report) status.Text = layout.viceHook || layout.vise
            ? layout.legacy ? T("An older version is installed. Click Update to change it to TheBigRadVIo.",
                                "Hay una versión anterior instalada. Pulsa Actualizar para cambiarla a TheBigRadVIo.")
            : layout.installed ? T("Installation detected.", "Instalación detectada.")
            : String.IsNullOrWhiteSpace(game.Text)
                ? T("Runner found. Choose your GTA VI folder (the one with data.rpf), then click Install.",
                    "Runner encontrado. Elige la carpeta de GTA VI (la que contiene data.rpf) y pulsa Instalar.")
                : T("Runner found. Click Install.", "Runner encontrado. Pulsa Instalar.")
            : T("Install a compatible loader before installing or updating the mod.", "Instala un cargador compatible antes de instalar o actualizar el mod.");
    }

    async Task Operate(string action)
    {
        if (busy || layout == null) return;
        if (action == "uninstall" && MessageBox.Show(this,
            T("Remove TheBigRadVIo from this runner? Original resources are restored only if this is the last verified owner and both original backups are available.",
              "¿Desinstalar TheBigRadVIo de este runner? Los recursos originales se restauran solo si es el último propietario verificado y están disponibles los dos respaldos originales."),
            uninstall.Text, MessageBoxButtons.OKCancel, MessageBoxIcon.Question) != DialogResult.OK) return;
        string actionSource = AudioSourceName(layout == null ? "app" : layout.sourceMode);
        if (action == "audio" && MessageBox.Show(this,
            Same(layout.sourceMode, "ytmdesktop") || Same(layout.sourceMode, "ytmrs")
                ? T("Confirm only if " + actionSource + " is playing on a separate output that you cannot physically hear. Keep the app unmuted.",
                    "Confirma solo si " + actionSource + " reproduce en una salida separada que no se escucha físicamente. Mantén la aplicación sin silenciar.")
                : T("Confirm only if Spotify is playing on a separate output that you cannot physically hear.",
                    "Confirma solo si Spotify está reproduciendo en una salida separada que no se escucha físicamente."),
            confirm.Text, MessageBoxButtons.OKCancel, MessageBoxIcon.Question) != DialogResult.OK) return;
        bool changesLoader = action == "install" || action == "update";
        if (changesLoader && SelectedLoader() == null) { UpdateButtons(); return; }
        string loaderArgument = changesLoader ? RequestedLoader() : null;
        bool migrated = action == "update" && SelectedLoader() != layout.loader;
        string selected = layout.root;
        string gameFolder = action == "install" ? game.Text.Trim() : null;
        bool allowRecoveredArtwork = action == "update" && ConfirmRecoveredArtwork(layout.sourceMode);
        Begin(T("Preparing…", "Preparando…"));
        bool previewStarted = action == "verify-audio";
        if (action == "audio" || previewStarted) lastPreview = null;
        try {
            string result = await Task.Run(() => engine.Run(action, selected, gameFolder,
                stage => BeginInvoke((Action)(() => ShowStage(stage))), loaderArgument, allowRecoveredArtwork));
            if (action == "audio") {
                previewStarted = true;
                result += Environment.NewLine + await Task.Run(() => engine.Run(
                    "verify-audio", selected, null, stage => BeginInvoke((Action)(() => ShowStage(stage)))));
            }
            const string iniBackupPrefix = "Destination INI backup: ";
            bool backedUpIni = result.Contains(iniBackupPrefix);
            details.Text = TranslateArtwork(result).Replace(iniBackupPrefix, T(iniBackupPrefix, "Respaldo del INI de destino: "));
            if (spanish) details.Text = details.Text
                .Replace("The previous station artwork was kept because the original backup could not be verified.",
                         "Se conservó el logo anterior porque no se pudo verificar el respaldo original.");
            await LoadLayout(false);
            switch (action) {
                case "install": status.Text = T("Installed. Configure Spotify audio or choose a music folder.",
                                              "Instalado. Configura el audio de Spotify o elige una carpeta de música."); break;
                case "recover": status.Text = T("Recovery complete.", "Recuperación completada."); break;
                case "update": status.Text = result.Contains("Recovered this runner registration") ?
                    T("Runner registration recovered. Shared resources were kept.", "Se recuperó el registro del runner. Se conservaron los recursos compartidos.") :
                    migrated ? T("Loader changed. Your configuration was preserved.", "Se cambió el cargador y se conservó tu configuración.") :
                    T("Updated. Your configuration was preserved.", "Actualizado. Se conservó tu configuración."); break;
                case "uninstall": status.Text = result.Contains("Uninstalled this runner only") ?
                    T("Removed from this runner. Shared resources and backups were kept.", "Se quitó de este runner. Se conservaron los recursos compartidos y los respaldos.") :
                    T("Uninstalled. Personal settings were kept.", "Desinstalado. Se conservó la configuración personal."); break;
                default:
                    RememberPreview(result);
                    string heardSource = AudioSourceName(layout.sourceMode);
                    bool heard = MessageBox.Show(this,
                        Same(layout.sourceMode, "ytmdesktop") || Same(layout.sourceMode, "ytmrs")
                            ? T("Did you hear " + heardSource + " through your usual speakers or headphones?",
                                "¿Oíste " + heardSource + " por tus altavoces o auriculares habituales?")
                            : T("Did you hear your Spotify song through your usual speakers or headphones?", "¿Oíste tu canción de Spotify por tus altavoces o auriculares habituales?"),
                        verify.Text, MessageBoxButtons.YesNo, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) == DialogResult.Yes;
                    if (lastPreview != null) lastPreview["heard"] = heard;
                    status.ForeColor = heard ? Brand.Turquoise : Warning;
                    status.Text = heard ? T("Audio test passed. You can open the runner.", "Prueba de audio superada. Ya puedes abrir el runner.")
                                        : T("Check headphone or speaker volume and repeat the test.", "Revisa el volumen de tus auriculares o altavoces y repite la prueba.");
                    break;
            }
            if (backedUpIni) status.Text = T("Destination INI backed up. See the path below.",
                                             "Se respaldó el INI de destino. La ruta está en los detalles.");
        } catch (Exception error) {
            if (previewStarted) RememberPreview(error.Message);
            ShowError(error);
        }
        finally { End(); }
    }

    static MatchCollection AudioResults(string value) {
        return Regex.Matches(value, @"(?m)^AudioCheck status=([0-9]{1,3}) hr=([0-9A-Fa-f]{8}) played=([0-9]{1,16})\s*$");
    }

    void RememberPreview(string value) {
        var results = AudioResults(value);
        if (results.Count == 0) return;
        var result = results[results.Count - 1];
        lastPreview = new Dictionary<string, object> {
            {"status", Int32.Parse(result.Groups[1].Value, CultureInfo.InvariantCulture)},
            {"hresult", result.Groups[2].Value},
            {"samplesPlayed", Int64.Parse(result.Groups[3].Value, CultureInfo.InvariantCulture)},
        };
    }

    string AudioAdvice(int code)
    {
        string app = AudioSourceName(layout == null ? "app" : layout.sourceMode);
        switch (code) {
            case 0: return T(app + " is using the confirmed output. Run the playback test.", app + " usa la salida confirmada. Ejecuta la prueba de reproducción.");
            case 20: return T("Connect your usual speakers or headphones and select them in Windows Sound settings.", "Conecta tus altavoces o auriculares y selecciónalos como salida en Windows.");
            case 21: return T("Windows audio could not be inspected. Check that your outputs are connected and rescan.", "No se pudo consultar el audio de Windows. Comprueba las conexiones y vuelve a detectar.");
            case 22: return app != "Spotify"
                ? T("Open " + app + " and play a song locally.", "Abre " + app + " y reproduce una canción localmente.")
                : T("Open Spotify desktop and play a song on This computer.", "Abre Spotify de escritorio y reproduce una canción en Este equipo.");
            case 23: return T("Play a song and make sure " + app + " is not paused.", "Reproduce una canción y comprueba que " + app + " no esté en pausa.");
            case 24: return T("Assign only " + app + " to an alternate output in the mixer, then scan again.", "Asigna solo " + app + " a una salida alternativa en el mezclador y vuelve a detectar.");
            case 25: return T("Verify the alternate output is physically silent, then choose Confirm and test.", "Comprueba que la salida alternativa no se oiga físicamente y pulsa Confirmar y probar.");
            case 26: return T("Keep " + app + " on one silent alternate output and confirm it again.", "Deja " + app + " en una sola salida alternativa silenciosa y vuelve a confirmarla.");
            case 28: return T("Connect a separate silent output before setting up TheBigRadVIo.", "Conecta una salida alternativa silenciosa antes de configurar TheBigRadVIo.");
            case 30: return T(app + " capture failed. Check playback, Windows audio support and export diagnostics if it persists.", "Falló la captura de " + app + ". Comprueba la reproducción y el audio de Windows. Si persiste, exporta un diagnóstico.");
            case 31: return T("The playback device failed. Select your usual Windows output and retry.", "Falló la salida de reproducción. Selecciona tu salida habitual de Windows y reintenta.");
            case 32: return T("The audio route changed during the test. Rescan and repeat setup.", "La ruta de audio cambió durante la prueba. Vuelve a detectarla y configurar el audio.");
            case 33: return T(app + " was detected but capture was silent. Play a song and check " + app + "'s volume.",
                app + " se detectó, pero la captura fue silenciosa. Reproduce una canción y revisa su volumen.");
            case 34: return T(app + " was captured, but Windows did not play the test. Check the main output.",
                "Se capturó " + app + ", pero Windows no reprodujo la prueba. Revisa la salida principal.");
            case 35: return T("The TheBigRadVIo helper could not return to the main output. Check its assignment in the Windows mixer.",
                              "El auxiliar de TheBigRadVIo no pudo volver a la salida principal. Revisa su asignación en el mezclador de Windows.");
            default: return T("Audio check failed. See the details or export a diagnostic report.", "Falló la comprobación de audio. Revisa los detalles o exporta un diagnóstico.");
        }
    }

    async Task ScanAudio()
    {
        if (busy || layout == null) return;
        string selected = layout.root;
        string sourceName = AudioSourceName(layout.sourceMode);
        Begin(T("Detecting " + sourceName + " and Windows outputs…", "Detectando " + sourceName + " y las salidas de Windows…"));
        try {
            string result = await Task.Run(() => engine.Run("scan-audio", selected, null, null));
            var summary = new List<string>();
            foreach (var line in result.Split(new[]{'\n'}, StringSplitOptions.RemoveEmptyEntries)) {
                string[] device = line.TrimEnd('\r').Split(new[]{'\t'}, 4);
                if (device.Length != 4 || device[0] != "Device") continue;
                string role = device[1] == "main" ? T("Windows main output", "Salida principal de Windows")
                    : device[1] == "output" ? T("Mod playback output", "Salida del mod")
                    : device[1] == "alternate" ? T("Possible alternate", "Posible alternativa")
                    : T("Reserved by Windows", "Reservada por Windows");
                summary.Add(role + " · " + device[3] +
                    (device[2] == "1" ? " [" + sourceName + T(" is using this]", " usa esta salida]") : ""));
            }
            bool running = result.Contains("Route source=1 ") || result.Contains("Route spotify=1 ");
            summary.Insert(0, running ? sourceName + T(" is open.", " está abierto.")
                                       : sourceName + T(" is not detected.", " no está detectado."));
            details.Lines = summary.ToArray();
            var checks = AudioResults(result);
            int code = checks.Count == 0 ? 21 : Int32.Parse(checks[checks.Count-1].Groups[1].Value, CultureInfo.InvariantCulture);
            status.ForeColor = code == 0 ? Brand.Turquoise : Warning;
            status.Text = AudioAdvice(code);
        } catch (Exception error) { ShowError(error); }
        finally { End(); }
    }

    async Task ExportDiagnostics()
    {
        if (busy || layout == null) return;
        using (var dialog = new SaveFileDialog {
            Title = T("Save privacy-filtered diagnostics", "Guardar diagnóstico sin datos personales"),
            Filter = "JSON (*.json)|*.json", FileName = "TheBigRadVIo-diagnostics.json",
            RestoreDirectory = true
        }) {
            if (dialog.ShowDialog(this) != DialogResult.OK) return;
            string selected = layout.root;
            Begin(T("Collecting diagnostic signals…", "Recopilando señales de diagnóstico…"));
            try {
                string report = await Task.Run(() => engine.Run("diagnose", selected, null, null));
                // Node emits an allowlisted report. Add only the numeric outcome of this window's test.
                if (lastPreview != null)
                    report = report.TrimEnd().TrimEnd('}') + ",\n  \"setupPlayback\": " +
                        new JavaScriptSerializer().Serialize(lastPreview) + "\n}\n";
                new JavaScriptSerializer().DeserializeObject(report);
                File.WriteAllText(dialog.FileName, report, new UTF8Encoding(false));
                status.Text = T("Diagnostic report saved. You can share the JSON file.", "Diagnóstico guardado. Puedes compartir el archivo JSON.");
                details.Text = T("The report contains technical status and counters only.", "El informe contiene solo estados técnicos y contadores.");
            } catch (Exception error) { ShowError(error); }
            finally { End(); }
        }
    }

    void ShowStage(string stage)
    {
        switch (stage) {
            case "checks": status.Text = T("Checking files and backups…", "Verificando archivos y respaldos…"); break;
            case "resources": status.Text = T("Preparing game resource copies…", "Preparando copias de los recursos…"); break;
            case "files": status.Text = T("Updating mod files…", "Actualizando los archivos del mod…"); break;
            case "restore": status.Text = T("Restoring the originals…", "Restaurando los originales…"); break;
            case "audio": status.Text = T("Checking the selected media output…", "Comprobando la salida de la fuente seleccionada…"); break;
        }
    }

    void ShowError(Exception error)
    {
        details.Text = error.Message;
        status.ForeColor = Warning;
        string message = error.Message;
        var checks = AudioResults(message);
        if (checks.Count > 0) status.Text = AudioAdvice(Int32.Parse(checks[checks.Count-1].Groups[1].Value, CultureInfo.InvariantCulture));
        else if (message.Contains("Close the game runner")) status.Text = T("Close the runner and its helpers, then retry. You can leave Spotify open.", "Cierra el runner y sus auxiliares. Puedes dejar Spotify abierto.");
        else if (message.Contains("Choose an existing music folder"))
            status.Text = T("Select an existing music folder and try again.", "Elige una carpeta de música existente y vuelve a intentarlo.");
        else if (message.Contains("TheBigRadVIo.ini changed while saving"))
            status.Text = T("The INI changed while saving the source. Try again.", "El INI cambió al guardar la fuente. Vuelve a intentarlo.");
        else if (message.Contains("Choose ViceHook") || message.Contains("Choose the new mod loader"))
            status.Text = T("Select ViceHook or VISE to continue.", "Elige ViceHook o VISE para continuar.");
        else if (message.Contains("TheBigRadVIo.ini changed while preparing"))
            status.Text = T("The INI changed while preparing the migration. Try again.", "El INI cambió mientras se preparaba la migración. Vuelve a intentarlo.");
        else if (message.Contains("Update TheBigRadVIo first"))
            status.Text = T("Update TheBigRadVIo before removing the experimental helper.", "Actualiza TheBigRadVIo antes de retirar el auxiliar experimental.");
        else if (message.Contains("runner installation manifest is missing"))
            status.Text = T("The runner manifest is missing. Shared resources were kept.", "Falta el manifiesto del runner. Se conservaron los recursos compartidos.");
        else if (message.Contains("Selected mod loader") || message.Contains("registered mod loader") || message.Contains("No compatible mod loader"))
            status.Text = T("The selected loader does not meet the requirements. Check loader detection.", "El cargador seleccionado no cumple los requisitos. Revisa la detección.");
        else if (message.Contains("output") || message.Contains("Audio route")) {
            string failedSource = AudioSourceName(layout == null ? "app" : layout.sourceMode);
            status.Text = Same(layout == null ? "app" : layout.sourceMode, "ytmdesktop") || Same(layout == null ? "app" : layout.sourceMode, "ytmrs")
                ? T(failedSource + " output could not be verified. Check the mixer and try again.",
                    "No se pudo verificar la salida de " + failedSource + ". Revisa el mezclador y vuelve a intentar.")
                : T("Spotify output could not be verified. Check the mixer and try again.", "No se pudo verificar la salida de Spotify. Revisa el mezclador y vuelve a intentar.");
        }
        else if (message.Contains("Unsupported") || message.Contains("Original backup") || message.Contains("resource"))
            status.Text = T("The game resources or backups did not pass verification. See details.", "Los recursos del juego o sus respaldos no pasaron la verificación. Revisa los detalles.");
        else if (message.Contains("ViceHook.dll")) status.Text = T("ViceHook is missing from the selected mods folder.", "Falta ViceHook en la carpeta de mods seleccionada.");
        else if (message.Contains("Runner executable")) status.Text = T("Select the runner folder or its bin folder.", "Selecciona la carpeta del runner o su carpeta bin.");
        else if (message.Contains("game-dir.txt")) status.Text = T("Select the game folder and try again.", "Selecciona la carpeta del juego y vuelve a intentar.");
        else status.Text = T("The operation could not finish. See details below.", "La operación no se completó. Consulta los detalles.");
    }

    static void LoaderFixture(string filename)
    {
        var pe = new byte[128];
        BitConverter.GetBytes((ushort)0x5a4d).CopyTo(pe, 0);
        BitConverter.GetBytes((uint)64).CopyTo(pe, 60);
        BitConverter.GetBytes((uint)0x4550).CopyTo(pe, 64);
        BitConverter.GetBytes((ushort)0x8664).CopyTo(pe, 68);
        BitConverter.GetBytes((ushort)0x2000).CopyTo(pe, 86);
        BitConverter.GetBytes((ushort)0x20b).CopyTo(pe, 88);
        File.WriteAllBytes(filename, pe);
    }

    static int SelfTest()
    {
        using (var driver = new Engine())
        using (var form = new Setup()) {
            string path = Path.Combine(Path.GetTempPath(), "Spotify setup test " + Guid.NewGuid().ToString("N"));
            string bin = Path.Combine(path, "bin"), mods = Path.Combine(bin, "mods");
            string vice = Path.Combine(mods, "ViceHook.dll"), vise = Path.Combine(bin, "vise_core.dll");
            string proxy = Path.Combine(bin, "xinput1_4.dll"), runner = Path.Combine(bin, "larp.exe");
            string registered = Path.Combine(bin, "TheBigRadVIo-install.json"), renamed = Path.Combine(bin, "renamed-runner.exe");
            string paths = Path.Combine(path,"installer-paths.json"), game = Path.Combine(path,"Mi juego");
            string data = Path.Combine(game,"data"), ttdb = Path.Combine(data,"ttdb"), ui = Path.Combine(ttdb,"ui");
            string artwork = Path.Combine(ui,"ttdb_ui.ttpf"), dataRpf = Path.Combine(game,"data.rpf");
            Directory.CreateDirectory(mods);
            try {
                File.WriteAllText(runner, "");
                if (!Same(FindRoot(mods), path) || !Same(FindRoot(bin), path)) return 11;
                Directory.CreateDirectory(ui);
                File.WriteAllText(dataRpf,"fixture");
                File.WriteAllText(artwork,"fixture");
                WritePaths(paths,new SavedPaths {Runner=path,Game=game});
                var restored = ReadPaths(paths);
                if (restored==null || !Same(restored.Runner,path) || !Same(restored.Game,game)) return 23;
                File.Delete(artwork);
                restored=ReadPaths(paths);
                if (restored==null || restored.Game!=null) return 24;
                WritePaths(paths,new SavedPaths {Runner=Path.Combine(path,"missing"),Game=game});
                if (ReadPaths(paths)!=null) return 25;
                var serializer = new JavaScriptSerializer();
                Action refresh = () => {
                    form.layout = serializer.Deserialize<Layout>(driver.Run("status", path, null, null));
                    form.ResetLoader();
                    form.UpdateButtons();
                };
                refresh();
                if (!Same(form.layout.root, path) || form.install.Enabled || form.loaderVice.Enabled || form.loaderVise.Enabled) return 12;
                LoaderFixture(vice);
                refresh();
                if (!Same(form.layout.mods, mods) || !form.loaderAuto.Enabled || !form.install.Enabled || form.loaderVise.Enabled) return 14;
                LoaderFixture(vise);
                refresh();
                if (form.Loader("vise").reason != "missingProxy" || form.loaderVise.Enabled) return 15;
                LoaderFixture(proxy);
                refresh();
                if (form.loaderAuto.Enabled || form.install.Enabled || !form.loaderVice.Enabled || !form.loaderVise.Enabled) return 16;
                form.loaderVise.Checked = true;
                if (!form.install.Enabled || form.SelectedLoader() != "vise") return 17;
                form.loaderVice.Checked = true;
                if (!form.install.Enabled || form.SelectedLoader() != "vicehook") return 18;
                File.Delete(vice);
                refresh();
                if (!form.loaderAuto.Enabled || !form.install.Enabled || form.loaderVice.Enabled || form.SelectedLoader() != "vise") return 19;
                File.Move(runner, renamed);
                File.WriteAllText(registered, "{}");
                if (!Same(FindRoot(path), path) || !Same(FindRoot(bin), path)) return 20;
                form.layout.installed = true;
                form.layout.sourceMode = "folder";
                form.language.SelectedIndex = 1;
                form.UpdateButtons();
                if (!form.source.Enabled || form.source.SelectedIndex != 1 ||
                    (string)form.source.SelectedItem != "Música local" || form.confirm.Enabled || form.verify.Enabled ||
                    form.source.Items.Count != 4 || (string)form.source.Items[3] != "ytm-rs") return 21;
                form.layout.sourceMode = "app";
                form.language.SelectedIndex = 0;
                if (form.source.SelectedIndex != 0 || (string)form.source.Items[1] != "Local music" ||
                    !form.confirm.Enabled || !form.verify.Enabled) return 22;
                form.layout.sourceMode = "ytmrs";
                form.UpdateButtons();
                if (form.source.SelectedIndex != 3 || form.source.Items.Count != 4 ||
                    (string)form.source.Items[3] != "ytm-rs" || !form.confirm.Enabled || !form.verify.Enabled ||
                    !form.setupAudio.Enabled || !form.ytmAutoplay.Enabled || !form.ytmPopups.Enabled || !form.ytmVolume.Enabled) return 26;
                form.layout.sourceMode = "app";
                form.UpdateButtons();
            } finally {
                foreach (string file in new[]{vice, vise, proxy, runner, registered, renamed, paths, artwork, dataRpf})
                    if (File.Exists(file)) File.Delete(file);
                foreach (string directory in new[]{mods,bin,ui,ttdb,data,game})
                    if (Directory.Exists(directory)) Directory.Delete(directory);
                Directory.Delete(path);
            }
        }
        return 0;
    }

    [STAThread]
    public static int Main(string[] args)
    {
        if (args.Length == 1 && args[0] == "--self-test") {
            try { return SelfTest(); } catch (Exception error) {
                Console.Error.WriteLine(error);
                return 13;
            }
        }
        bool first;
        using (var instance = new Mutex(true, @"Local\TheBigRadVIoGraphicalSetup", out first)) {
            if (!first) return 0;
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new Setup());
        }
        return 0;
    }
}
