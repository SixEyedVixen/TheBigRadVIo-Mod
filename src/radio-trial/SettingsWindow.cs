// SPDX-License-Identifier: GPL-3.0-or-later
// SettingsWindow.cs  --  the tray icon and settings window of TheBigRadVIoMetadata.exe.
//
// The window edits TheBigRadVIo.ini. The plugin and both helpers notice the change and apply it while the game runs;
// the few settings marked * are read once when the game starts. Unknown keys and comments in the file are kept.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Forms;

internal sealed class SettingsTray : IDisposable {
    readonly NotifyIcon icon;
    readonly string folder;
    readonly Action saved;
    SettingsWindow window;

    internal SettingsTray(string folder, Action saved) {
        this.folder=folder;
        this.saved=saved;
        var menu=new ContextMenuStrip();
        menu.Items.Add("Settings…",null,(s,e)=>Open());
        menu.Items.Add("Open TheBigRadVIo.ini",null,(s,e)=>Launch(Path.Combine(folder,"TheBigRadVIo.ini")));
        menu.Items.Add("Open mods folder",null,(s,e)=>Launch(folder));
        icon=new NotifyIcon {
            Text="TheBigRadVIo "+Brand.Version,
            ContextMenuStrip=menu,
            Visible=true,
        };
        try { icon.Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath); }
        catch(Exception) { icon.Icon=SystemIcons.Application; }
        icon.MouseClick+=(s,e)=>{ if(e.Button==MouseButtons.Left)Open(); };
    }

    void Open() {
        if(window!=null && !window.IsDisposed) {
            if(window.WindowState==FormWindowState.Minimized)window.WindowState=FormWindowState.Normal;
            window.Activate();
            return;
        }
        window=new SettingsWindow(folder,saved);
        window.Show();
        window.Activate();
    }

    static void Launch(string path) {
        try { Process.Start(new ProcessStartInfo(path) {UseShellExecute=true}); } catch(Exception) {}
    }

    public void Dispose() {
        if(window!=null && !window.IsDisposed)window.Close();
        icon.Visible=false;
        icon.Dispose();
    }
}

// The Win32 profile functions store text in the PC's ANSI code page unless the file starts with a UTF-16 mark, which
// turns other characters in folder and station names into "?". Install.mjs converts the file the same way.
internal static class IniEncoding {
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode)]
    static extern bool WritePrivateProfileString(string section,string key,string value,string path);

    internal static bool EnsureUnicode(string ini) {
        var writing=ini+".writing";
        try {
            WritePrivateProfileString(null,null,null,ini); // finish cached writes before reading the file
            if(!File.Exists(ini)) { File.WriteAllBytes(ini,Encoding.Unicode.GetPreamble()); return true; }
            var bytes=File.ReadAllBytes(ini);
            if(bytes.Length>=2 && bytes[0]==0xff && bytes[1]==0xfe)return true;
            string text;
            if(bytes.Length>=2 && bytes[0]==0xfe && bytes[1]==0xff)text=Encoding.BigEndianUnicode.GetString(bytes,2,bytes.Length-2);
            else {
                int skip=bytes.Length>=3 && bytes[0]==0xef && bytes[1]==0xbb && bytes[2]==0xbf ? 3 : 0;
                try { text=new UTF8Encoding(false,true).GetString(bytes,skip,bytes.Length-skip); }
                catch(DecoderFallbackException) { text=Encoding.Default.GetString(bytes); }
            }
            File.WriteAllText(writing,text,Encoding.Unicode); // little endian, with its mark
            File.Replace(writing,ini,null);
            return true;
        } catch(IOException) { return false; }
          catch(UnauthorizedAccessException) { return false; }
    }
}

internal sealed class SettingsWindow : Form {
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode)]
    static extern bool WritePrivateProfileString(string section,string key,string value,string path);

    enum Kind { Choice, Flag, Whole, Number, Text, Folder, Flags }

    sealed class Field {
        internal string Tab, Label, Section, Key, Fallback, Note;
        internal Kind Kind;
        internal string[] Values, Names;  // Choice and Flags: values stored in the file and their names
        internal decimal Min, Max, Scale=1;
        internal int Decimals;
        internal bool Restart;
        internal Control Editor;
        internal string Loaded;
    }

    readonly string folder, ini;
    readonly Action saved;
    readonly List<Field> fields=new List<Field>();
    readonly Label status=new Label {AutoSize=true, ForeColor=SystemColors.GrayText, Anchor=AnchorStyles.Left};

    internal SettingsWindow(string folder,Action saved) {
        this.folder=folder;
        this.saved=saved;
        ini=Path.Combine(folder,"TheBigRadVIo.ini");
        Text="TheBigRadVIo settings";
        try { Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch(Exception) {}
        StartPosition=FormStartPosition.CenterScreen;
        AutoScaleMode=AutoScaleMode.Dpi;
        Font=SystemFonts.MessageBoxFont;
        MinimumSize=new Size(560,520);
        Size=new Size(600,600);
        TopMost=true; // above a borderless game window
        Describe();
        Build();
        LoadValues();
    }

    // ---- what the window edits ----
    void Describe() {
        string[] modes={"app","ytmrs","ytmdesktop","folder","external"};
        string[] modeNames={"Spotify","ytm-rs","YTMDesktop","Local music folder","External app"};
        Add("Source","Music source","Source","Mode","app",Kind.Choice,values:modes,names:modeNames);
        Add("Source","Music folder","Source","Folder","",Kind.Folder,note:"Used when the source is a local folder.");
        Add("Source","Shuffle the folder","Source","Shuffle","1",Kind.Flag);
        Add("Source","Include subfolders","Source","Subfolders","0",Kind.Flag);
        Add("Source","Sources the switch button visits","Source","Cycle","app,ytmrs,ytmdesktop,folder",Kind.Flags,
            values:new[]{"app","ytmrs","ytmdesktop","folder"},names:new[]{"Spotify","ytm-rs","YTMDesktop","Local"});
        Add("Source","Start the player when selected","Source","LaunchPlayer","0",Kind.Flag);
        Add("Source","Keep the player out of your speakers","Source","Silence","auto",Kind.Choice,
            values:new[]{"auto","mixer","endpoint"},
            names:new[]{"Automatic","Lower it in the Volume Mixer","Use its separate muted output"},
            note:"Automatic uses a saved muted output if there is one, otherwise the Volume Mixer.");
        Add("Source","Volume Mixer level (%)","Source","MixerLevel","0.1",Kind.Number,0.01m,5m,decimals:2,
            note:"Applies the next time the player starts playing.");
        Add("Source","ReplayGain for local files","Source","ReplayGain","track",Kind.Choice,
            values:new[]{"track","album","off"},names:new[]{"Track","Album","Off"});
        Add("Source","Measure files without tags","Source","Loudness","1",Kind.Flag,note:"Cached in loudness.txt.");
        Add("Source","Repeat plays (0 = until off)","Source","RepeatCount","0",Kind.Whole,0,99);
        Add("Source","Station name (empty = source name)","Station","Name","",Kind.Text);

        Add("Sound","Spotify and local music volume (%)","Spatial","RadioVolume","1",Kind.Number,0,200,100,1);
        Add("Sound","ytm-rs volume (%)","YTMRs","MasterVolume","100",Kind.Whole,0,200);
        Add("Sound","YTMDesktop volume (%)","YTMDesktop","MasterVolume","100",Kind.Whole,0,200);
        Add("Sound","Inside the car (%)","Spatial","InteriorVolume","0.65",Kind.Number,0,200,100,1);
        Add("Sound","Outside the car (%)","Spatial","ExteriorVolume","0.55",Kind.Number,0,200,100,1);
        Add("Sound","Hearing distance (m)","Spatial","MaxDistance","35",Kind.Whole,3,150);
        Add("Sound","Outside muffling (Hz, lower = more)","Spatial","ExteriorCutoffHz","2300",Kind.Whole,300,20000);
        Add("Sound","During dialogue (%)","Spatial","DialogueVolume","0.48",Kind.Number,0,100,100,1);
        Add("Sound","During cutscenes (%)","Spatial","CinematicVolume","0.35",Kind.Number,0,100,100,1);
        Add("Sound","Automatic levelling target (0 = off)","Spatial","TargetRms","0.126",Kind.Number,0,0.25m,decimals:3);
        Add("Sound","Fade time (ms)","Spatial","TransitionMs","170",Kind.Whole,30,1500);

        Add("Controls","Controls on","Controls","Enabled","1",Kind.Flag,restart:true);
        Add("Controls","Controller layout","Controls","Preset","Standard",Kind.Choice,
            values:new[]{"Standard","Classic","Custom"},names:new[]{"Standard","Classic (B / X skip)","Custom (TheBigRadVIo.ini)"},
            note:"Standard: RB/LB skip, L3 play/pause (hold: repeat), Y/B volume, RT/LT seek, R3 shuffle, X source.");
        Add("Controls","Controls with the wheel closed (View + button)","Controls","AnytimeChords","0",Kind.Flag);
        Add("Controls","Skip songs on the game's stations","Controls","StationSkip","1",Kind.Flag,
            note:"The next button plays the next song, the previous button starts this one again. With Standard, only the keys L and J.");
        Add("Controls","Volume slider on the radio wheel","RadioVolume","Enabled","1",Kind.Flag,
            note:"Hold D-Pad Left or Q, then press up or down.");
        Add("Controls","Seek step (seconds)","Controls","SeekSeconds","10",Kind.Whole,1,120);

        Add("Vehicle","Tune to the station when getting in","Vehicle","AutoTune","1",Kind.Flag);
        Add("Vehicle","After leaving the vehicle","Vehicle","OutsidePlayback","DoubleTap",Kind.Choice,
            values:new[]{"DoubleTap","Always","Never"},
            names:new[]{"Off; double-tap exit keeps it playing","Keep playing","Always off"});
        Add("Vehicle","Traffic can play the station","Vehicle","NpcRadio","1",Kind.Flag);
        Add("Vehicle","Chance per passing vehicle (%)","Vehicle","NpcChance","10",Kind.Whole,0,100);
        Add("Vehicle","Headphones and portable radios","PersonalRadio","Enabled","1",Kind.Flag,restart:true);

        Add("Display","Pause when the game is not in front","Behavior","PauseOnFocusLoss","0",Kind.Flag);
        Add("Display","Media card","Card","Enabled","0",Kind.Flag);
        Add("Display","Show the card on track changes","Card","AutoShow","1",Kind.Flag);
        Add("Display","Show the HUD strip after a control","Card","Hud","1",Kind.Flag);
        Add("Display","Card size (%)","Card","Size","20",Kind.Whole,12,35);
        Add("Display","Card opacity (%)","Card","Opacity","94",Kind.Whole,25,100);
        Add("Display","Card position across (%)","Card","X","95",Kind.Whole,0,100);
        Add("Display","Card position down (%)","Card","Y","13",Kind.Whole,0,100);
        Add("Display","Card time on screen (s)","Card","DurationSeconds","6",Kind.Whole,1,30);
        Add("Display","Station notifications","UI","StationNotifications","0",Kind.Flag);
        Add("Display","Track notifications","UI","TrackNotifications","0",Kind.Flag);
        Add("Display","Check GitHub for updates daily","Updates","Check","1",Kind.Flag);
    }

    void Add(string tab,string label,string section,string key,string fallback,Kind kind,decimal min=0,decimal max=0,
             decimal scale=1,int decimals=0,string[] values=null,string[] names=null,string note=null,bool restart=false) {
        fields.Add(new Field {Tab=tab,Label=label,Section=section,Key=key,Fallback=fallback,Kind=kind,Min=min,Max=max,
            Scale=scale,Decimals=decimals,Values=values,Names=names,Note=note,Restart=restart});
    }

    // ---- layout ----
    void Build() {
        var tabs=new TabControl {Dock=DockStyle.Fill};
        foreach(var tab in fields.Select(f=>f.Tab).Distinct()) {
            var page=new TabPage(tab) {AutoScroll=true, Padding=new Padding(8)};
            var grid=new TableLayoutPanel {ColumnCount=2, AutoSize=true, Dock=DockStyle.Top,
                AutoSizeMode=AutoSizeMode.GrowAndShrink};
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent,48));
            grid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent,52));
            foreach(var field in fields.Where(f=>f.Tab==tab)) {
                var label=new Label {Text=field.Label+(field.Restart?" *":""), AutoSize=true,
                    Anchor=AnchorStyles.Left, Margin=new Padding(3,7,3,3)};
                field.Editor=MakeEditor(field);
                grid.Controls.Add(label);
                grid.Controls.Add(field.Editor);
                if(field.Note!=null) {
                    grid.Controls.Add(new Label());
                    grid.Controls.Add(new Label {Text=field.Note, AutoSize=true, MaximumSize=new Size(280,0),
                        ForeColor=SystemColors.GrayText, Margin=new Padding(3,0,3,6)});
                }
            }
            if(tab=="Source") {
                var logo=new Button {Text="Choose station logo…", AutoSize=true};
                logo.Click+=(s,e)=>ChooseLogo();
                grid.Controls.Add(new Label {Text="Station artwork", AutoSize=true, Anchor=AnchorStyles.Left,
                    Margin=new Padding(3,7,3,3)});
                grid.Controls.Add(logo);
                grid.Controls.Add(new Label());
                grid.Controls.Add(new Label {Text="A square PNG. It is written to the game after the game closes.",
                    AutoSize=true, MaximumSize=new Size(280,0), ForeColor=SystemColors.GrayText});
            }
            page.Controls.Add(grid);
            tabs.TabPages.Add(page);
        }

        var buttons=new FlowLayoutPanel {Dock=DockStyle.Bottom, FlowDirection=FlowDirection.RightToLeft,
            AutoSize=true, Padding=new Padding(6)};
        var close=new Button {Text="Close", AutoSize=true};
        var apply=new Button {Text="Apply", AutoSize=true};
        var save=new Button {Text="OK", AutoSize=true};
        close.Click+=(s,e)=>Close();
        apply.Click+=(s,e)=>Save();
        save.Click+=(s,e)=>{ if(Save())Close(); };
        buttons.Controls.Add(close);
        buttons.Controls.Add(apply);
        buttons.Controls.Add(save);
        buttons.Controls.Add(status);
        AcceptButton=save;
        CancelButton=close;

        var footer=new Label {Dock=DockStyle.Bottom, AutoSize=false, Height=24, Padding=new Padding(8,4,8,0),
            ForeColor=SystemColors.GrayText,
            Text="Changes apply while you play. * applies the next time the game starts."};
        Controls.Add(tabs);
        Controls.Add(footer);
        Controls.Add(buttons);
    }

    Control MakeEditor(Field field) {
        switch(field.Kind) {
        case Kind.Choice: {
            var box=new ComboBox {DropDownStyle=ComboBoxStyle.DropDownList, Width=250};
            box.Items.AddRange(field.Names);
            return box;
        }
        case Kind.Flag:
            return new CheckBox {AutoSize=true, Margin=new Padding(3,6,3,3)};
        case Kind.Whole:
        case Kind.Number:
            return new NumericUpDown {Minimum=field.Min, Maximum=field.Max, DecimalPlaces=field.Decimals,
                Increment=field.Decimals==0 ? 1 : (decimal)Math.Pow(10,-field.Decimals), Width=110};
        case Kind.Flags: {
            var panel=new FlowLayoutPanel {AutoSize=true, WrapContents=true, MaximumSize=new Size(290,0)};
            foreach(var name in field.Names)panel.Controls.Add(new CheckBox {Text=name, AutoSize=true});
            return panel;
        }
        case Kind.Folder: {
            var panel=new FlowLayoutPanel {AutoSize=true, WrapContents=false};
            var text=new TextBox {Width=200};
            var browse=new Button {Text="…", Width=32};
            browse.Click+=(s,e)=>{
                using(var dialog=new FolderBrowserDialog {SelectedPath=text.Text, ShowNewFolderButton=false}) {
                    if(dialog.ShowDialog(this)==DialogResult.OK)text.Text=dialog.SelectedPath;
                }
            };
            panel.Controls.Add(text);
            panel.Controls.Add(browse);
            return panel;
        }
        default:
            return new TextBox {Width=250, MaxLength=40};
        }
    }

    // ---- reading and writing ----
    string Read(Field field) {
        if(field.Key=="Preset" && UpdateCheck.Option(folder,"Controls","Preset","").Trim()=="") {
            // As RadioControls.h decides for a settings file from before presets.
            string next=UpdateCheck.Option(folder,"Controls","RadioNextPad","").Trim();
            string previous=UpdateCheck.Option(folder,"Controls","RadioPreviousPad","").Trim();
            if(next!=""||previous!="")
                return (next==""||next=="8192") && (previous==""||previous=="16384") ? "Classic" : "Custom";
        }
        return UpdateCheck.Option(folder,field.Section,field.Key,field.Fallback).Trim();
    }

    void LoadValues() {
        foreach(var field in fields) {
            Display(field,Read(field));
            // As the editor holds it, so a field nobody touched is never rewritten in another format.
            field.Loaded=Value(field);
        }
        status.Text="";
    }

    void Display(Field field,string value) {
        switch(field.Kind) {
        case Kind.Choice: {
            var box=(ComboBox)field.Editor;
            int index=Array.FindIndex(field.Values,v=>String.Equals(v,value,StringComparison.OrdinalIgnoreCase));
            if(index<0 && field.Key=="Mode" && String.Equals(value,"ytm-rs",StringComparison.OrdinalIgnoreCase))index=1;
            if(index<0 && field.Key=="Mode" && String.Equals(value,"youtube-music-desktop",StringComparison.OrdinalIgnoreCase))index=2;
            if(index<0 && field.Key=="Mode" && String.Equals(value,"local",StringComparison.OrdinalIgnoreCase))index=3;
            if(index<0)index=Array.FindIndex(field.Values,v=>v==field.Fallback);
            box.SelectedIndex=Math.Max(0,index);
            break;
        }
        case Kind.Flag:
            ((CheckBox)field.Editor).Checked=value=="1";
            break;
        case Kind.Whole:
        case Kind.Number: {
            decimal number;
            if(!Decimal.TryParse(value,NumberStyles.Float,CultureInfo.InvariantCulture,out number))
                Decimal.TryParse(field.Fallback,NumberStyles.Float,CultureInfo.InvariantCulture,out number);
            var spin=(NumericUpDown)field.Editor;
            spin.Value=Math.Min(spin.Maximum,Math.Max(spin.Minimum,Math.Round(number*field.Scale,field.Decimals)));
            break;
        }
        case Kind.Flags: {
            var chosen=new HashSet<string>(value.Split(',').Select(v=>v.Trim().ToLowerInvariant()));
            var boxes=((FlowLayoutPanel)field.Editor).Controls.OfType<CheckBox>().ToArray();
            for(int i=0;i<boxes.Length;++i)boxes[i].Checked=chosen.Contains(field.Values[i]) ||
                (field.Values[i]=="ytmrs" && chosen.Contains("ytm-rs")) || (field.Values[i]=="ytmdesktop" && chosen.Contains("youtube-music-desktop")) ||
                (field.Values[i]=="app" && chosen.Contains("spotify")) || (field.Values[i]=="folder" && chosen.Contains("local"));
            break;
        }
        case Kind.Folder:
            ((FlowLayoutPanel)field.Editor).Controls.OfType<TextBox>().First().Text=value;
            break;
        default:
            ((TextBox)field.Editor).Text=value;
            break;
        }
    }

    string Value(Field field) {
        switch(field.Kind) {
        case Kind.Choice: {
            int index=((ComboBox)field.Editor).SelectedIndex;
            return index>=0 ? field.Values[index] : field.Fallback;
        }
        case Kind.Flag:
            return ((CheckBox)field.Editor).Checked ? "1" : "0";
        case Kind.Whole:
        case Kind.Number: {
            decimal number=((NumericUpDown)field.Editor).Value/field.Scale;
            return field.Kind==Kind.Whole ? ((int)number).ToString(CultureInfo.InvariantCulture)
                                          : number.ToString("0.####",CultureInfo.InvariantCulture);
        }
        case Kind.Flags: {
            var boxes=((FlowLayoutPanel)field.Editor).Controls.OfType<CheckBox>().ToArray();
            return String.Join(",",field.Values.Where((v,i)=>boxes[i].Checked));
        }
        case Kind.Folder:
            return ((FlowLayoutPanel)field.Editor).Controls.OfType<TextBox>().First().Text.Trim();
        default:
            return ((TextBox)field.Editor).Text.Trim();
        }
    }

    // Writes only what changed, so a value edited elsewhere meanwhile is kept. Returns false when nothing could be saved.
    bool Save() {
        var mode=Value(fields.First(f=>f.Key=="Mode"));
        var folderField=fields.First(f=>f.Key=="Folder");
        if(mode=="folder" && !Directory.Exists(Value(folderField))) {
            status.Text="Choose an existing music folder first.";
            return false;
        }
        if(mode=="external" && String.IsNullOrWhiteSpace(UpdateCheck.Option(folder,"Source","ExecutablePath",""))) {
            status.Text="External app needs ExecutablePath in TheBigRadVIo.ini.";
            return false;
        }
        int changed=0, restart=0;
        // The source goes last: switching it restarts the helpers, which then read the other new values.
        foreach(var field in fields.OrderBy(f=>f.Key=="Mode" ? 1 : 0)) {
            var value=Value(field);
            if(String.Equals(value,field.Loaded,StringComparison.Ordinal))continue;
            if(changed==0 && !IniEncoding.EnsureUnicode(ini) || !WritePrivateProfileString(field.Section,field.Key,value,ini)) {
                status.Text="Could not write TheBigRadVIo.ini.";
                return false;
            }
            field.Loaded=value;
            ++changed;
            if(field.Restart)++restart;
        }
        WritePrivateProfileString(null,null,null,ini); // flush the profile cache
        status.Text=changed==0 ? "No changes." :
            restart>0 ? "Saved. Some changes apply the next time the game starts." : "Saved. Applied.";
        if(changed>0 && saved!=null)saved();
        return true;
    }

    void ChooseLogo() {
        using(var dialog=new OpenFileDialog {Filter="PNG image|*.png", Title="Choose a square station logo"}) {
            if(dialog.ShowDialog(this)!=DialogResult.OK)return;
            try {
                using(var image=Image.FromFile(dialog.FileName)) {
                    if(image.Width!=image.Height) { status.Text="The logo must be square."; return; }
                }
                File.Copy(dialog.FileName,Path.Combine(folder,"logo.png"),true);
                status.Text="Logo saved. It shows after the game closes and starts again.";
            } catch(Exception e) {
                status.Text="Could not use that file: "+e.GetBaseException().Message;
            }
        }
    }
}
