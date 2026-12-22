using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Windows.Forms;

internal sealed class CardState {
    internal string Title, Artist, Source;
    internal long Position, Duration;
    internal bool Playing;
    internal byte[] Cover;
    internal ulong Stamp;
}

internal sealed class CardSettings {
    internal bool Enabled, AutoShow, Hud = true;
    internal int X, Y, Scale, Opacity, Seconds;
}

internal sealed class MediaCard : Form {
    [StructLayout(LayoutKind.Sequential)] struct Rect { internal int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] struct PointNative { internal int X,Y; }
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr window, ref PointNative point);
    [DllImport("kernel32.dll")] static extern ulong GetTickCount64();

    readonly CardSettings settings;
    readonly Process game;
    readonly WaitHandle stop;
    readonly MemoryMappedViewAccessor radio;
    readonly Func<CardState> getState;
    readonly Func<bool> isLocal;
    readonly Func<ControlLink> control;
    bool local;
    int hudSerial=-1;
    ulong hudUntil;
    string hudLine;
    int stockLevel=-1; // the game's own radio volume while its strip shows, else -1
    ulong stockUntil;
    int stockSerial=-1;
    readonly System.Windows.Forms.Timer timer;
    readonly Font titleFont=new Font("Segoe UI",12,FontStyle.Bold,GraphicsUnit.Pixel);
    readonly Font bodyFont=new Font("Segoe UI",10,GraphicsUnit.Pixel);
    readonly Font smallFont=new Font("Segoe UI",9,GraphicsUnit.Pixel);
    readonly StringFormat clipped=new StringFormat {Trimming=StringTrimming.EllipsisCharacter,FormatFlags=StringFormatFlags.NoWrap};
    readonly Bitmap stationArtwork=Brand.LoadArtwork();
    CardState state;
    Image cover;
    byte[] coverBytes;
    ulong visibleUntil;
    bool selected;
    int localSerial;
    MemoryMappedFile localMap;
    MemoryMappedViewAccessor localView;

    internal MediaCard(CardSettings settings, Process game, WaitHandle stop, MemoryMappedViewAccessor radio,
                       Func<bool> isLocal, Func<CardState> getState, Func<ControlLink> control) {
        this.settings=settings; this.game=game; this.stop=stop; this.radio=radio; this.isLocal=isLocal; this.getState=getState;
        this.control=control;
        FormBorderStyle=FormBorderStyle.None;
        ShowInTaskbar=false;
        TopMost=true;
        DoubleBuffered=true;
        StartPosition=FormStartPosition.Manual;
        BackColor=Brand.Background;
        ForeColor=Brand.Text;
        Opacity=settings.Opacity/100.0;
        timer=new System.Windows.Forms.Timer {Interval=125};
        timer.Tick+=(sender,args)=>UpdateCard();
        timer.Start();
    }

    protected override bool ShowWithoutActivation { get { return true; } }
    protected override CreateParams CreateParams {
        get {
            var result=base.CreateParams;
            result.ExStyle|=0x08000000|0x00000080|0x00000020;
            return result;
        }
    }

    internal static byte[] ReadCoverFile(string filename) {
        if (String.IsNullOrEmpty(filename)) return null;
        try {
            using(var file=new FileStream(filename,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete)) {
                if(file.Length<=0||file.Length>1024*1024)return null;
                using(var reader=new BinaryReader(file))return reader.ReadBytes((int)file.Length);
            }
        } catch(IOException) { return null; }
          catch(UnauthorizedAccessException) { return null; }
    }

    CardState LocalState() {
        if(localView==null) {
            try {
                localMap=MemoryMappedFile.OpenExisting(@"Local\LarpRadioFolder-"+game.Id,MemoryMappedFileRights.Read);
                localView=localMap.CreateViewAccessor(0,824,MemoryMappedFileAccess.Read);
            } catch(IOException) {
                if(localMap!=null)localMap.Dispose();
                localMap=null;
                return null;
            }
        }
        if(localView.ReadUInt32(0)!=0x3146524c)return null;
        int serial=localView.ReadInt32(4);
        if((serial&1)!=0)return state;
        var next=new CardState {
            Title=state==null?"":state.Title, Artist=state==null?"":state.Artist, Source="Local",
            Position=localView.ReadInt64(16), Duration=localView.ReadInt64(24), Stamp=localView.ReadUInt64(32),
            Playing=localView.ReadInt32(8)==3, Cover=state==null?null:state.Cover,
        };
        if(serial!=localSerial) {
            var metadata=new byte[776];
            localView.ReadArray(44,metadata,0,metadata.Length);
            Thread.MemoryBarrier();
            if(localView.ReadInt32(4)!=serial)return state;
            next.Title=ReadValue(Encoding.UTF8,metadata,0,160);
            next.Artist=ReadValue(Encoding.UTF8,metadata,160,96);
            string coverPath=ReadValue(Encoding.Unicode,metadata,256,520);
            // Only accept the deterministic path used by the local decoder for this user.
            var directory=Path.GetFullPath(Path.Combine(Path.GetTempPath(),"SpotifyRadio"))+Path.DirectorySeparatorChar;
            if(coverPath.StartsWith(directory,StringComparison.OrdinalIgnoreCase)&&
                String.Equals(Path.GetExtension(coverPath),".png",StringComparison.OrdinalIgnoreCase)&&
                Path.GetFileName(coverPath).StartsWith("cover-",StringComparison.OrdinalIgnoreCase)&&
                Path.GetDirectoryName(coverPath)==directory.TrimEnd(Path.DirectorySeparatorChar))
                next.Cover=ReadCoverFile(coverPath);
            else next.Cover=null;
            localSerial=serial;
        }
        return next;
    }

    static string ReadValue(Encoding encoding, byte[] bytes,int offset,int count) {
        return encoding.GetString(bytes,offset,count).Split('\0')[0];
    }

    void UpdateCard() {
        if(game.HasExited||stop.WaitOne(0)) { Application.ExitThread(); return; }
        if(Math.Abs(Opacity-settings.Opacity/100.0)>0.001)Opacity=settings.Opacity/100.0; // changed in the settings window
        ulong now=GetTickCount64(), tick=radio.ReadUInt64(8);
        var foreground=GetForegroundWindow();
        uint owner;
        GetWindowThreadProcessId(foreground,out owner);
        if(ShowStockVolume(foreground,owner==(uint)game.Id,now))return;
        if(owner!=(uint)game.Id || radio.ReadInt32(420)!=1 || tick==0 || tick>now || now-tick>500) {
            selected=false;
            if(Visible)Hide();
            return;
        }
        local=isLocal();
        var next=local?LocalState():getState();
        if(settings.Enabled && next!=null && (!selected || settings.AutoShow &&
            (state==null||next.Title!=state.Title||next.Artist!=state.Artist)))
            visibleUntil=now+(ulong)settings.Seconds*1000;
        var link=settings.Hud?control():null;
        if(link!=null) {
            int serial=link.Read(ControlLink.HudSerial);
            if(hudSerial>=0 && serial!=hudSerial) {
                hudUntil=now+2500;
                visibleUntil=Math.Max(visibleUntil,hudUntil);
            }
            hudSerial=serial;
            hudLine=HudLine(link);
        }
        selected=next!=null&&!String.IsNullOrWhiteSpace(next.Title);
        state=next;
        if(state==null||String.IsNullOrWhiteSpace(state.Title)||now>=visibleUntil) { if(Visible)Hide(); return; }
        Rect client;
        var origin=new PointNative();
        if(!GetClientRect(foreground,out client)||!ClientToScreen(foreground,ref origin)) { Hide(); return; }
        if(!Place(client,origin)) { Hide(); return; }
        if(!Object.ReferenceEquals(coverBytes,state.Cover)) {
            if(cover!=null)cover.Dispose();
            cover=null;
            coverBytes=state.Cover;
            if(coverBytes!=null) {
                try {
                    using(var memory=new MemoryStream(coverBytes,false))
                    using(var image=Image.FromStream(memory,false,true))
                        if(image.Width<=4096&&image.Height<=4096)cover=new Bitmap(image,256,256);
                } catch(ArgumentException) {}
                  catch(OutOfMemoryException) {}
            }
        }
        if(!Visible)Show();
        Invalidate();
    }

    // Puts the card at its configured place in the game window; false when the window is too small for it.
    bool Place(Rect client,PointNative origin) {
        int width=client.Right-client.Left,height=client.Bottom-client.Top;
        if(width<320||height<220)return false;
        int cardWidth=Math.Min(width/2,Math.Max(160,width*settings.Scale/100));
        int cardHeight=Math.Min(height/4,Math.Max(66,cardWidth*35/100));
        var bounds=new Rectangle(origin.X+(width-cardWidth)*settings.X/100,
            origin.Y+(height-cardHeight)*settings.Y/100,cardWidth,cardHeight);
        if(bounds!=Bounds)Bounds=bounds;
        return true;
    }

    // The volume of the game's own stations, changed from the radio wheel (StockRadioVolume.h). It shows in place of
    // the card, which belongs to Spotify Radio. True while it is on screen.
    bool ShowStockVolume(IntPtr window,bool focused,ulong now) {
        var link=settings.Hud?control():null;
        if(link==null) { stockLevel=-1; return false; }
        int serial=link.Read(ControlLink.HudSerial);
        if(stockSerial>=0 && serial!=stockSerial) {
            bool stock=link.Read(ControlLink.LastAction)==ControlLink.ActionStockVolume;
            stockUntil=stock ? now+2500 : 0;
            if(stock)hudSerial=serial; // not an action of Spotify Radio
        }
        stockSerial=serial;
        Rect client;
        var origin=new PointNative();
        if(!focused || now>=stockUntil || !GetClientRect(window,out client) || !ClientToScreen(window,ref origin) ||
           !Place(client,origin)) { stockLevel=-1; return false; }
        stockLevel=Math.Max(0,Math.Min(10,link.Read(ControlLink.StockVolume)));
        if(!Visible)Show();
        Invalidate();
        return true;
    }

    void PaintStockVolume(Graphics graphics) {
        graphics.ScaleTransform(ClientSize.Width/290f,ClientSize.Height/100f);
        using(var panel=new SolidBrush(Brand.Surface))
        using(var accent=new SolidBrush(Brand.Turquoise)) {
            graphics.DrawString("Radio volume",titleFont,Brushes.White,new RectangleF(16,22,170,22),clipped);
            graphics.DrawString(stockLevel*10+"%",titleFont,accent,new RectangleF(228,22,56,22),clipped);
            graphics.FillRectangle(panel,16,56,258,8);
            graphics.FillRectangle(accent,16,56,25.8f*stockLevel,8);
        }
    }

    protected override void OnPaint(PaintEventArgs e) {
        base.OnPaint(e);
        if(stockLevel>=0) { PaintStockVolume(e.Graphics); return; }
        if(state==null)return;
        e.Graphics.ScaleTransform(ClientSize.Width/290f,ClientSize.Height/100f);
        using(var panel=new SolidBrush(Brand.Surface))
        using(var rule=new System.Drawing.Drawing2D.LinearGradientBrush(
            new Rectangle(0,0,290,2),Brand.Pink,Brand.Violet,0f))
        using(var accent=new SolidBrush(Brand.Turquoise))
        using(var dim=new SolidBrush(Brand.Muted)) {
            e.Graphics.FillRectangle(rule,0,0,290,2);
            e.Graphics.FillRectangle(panel,12,13,67,67);
            if(cover!=null)e.Graphics.DrawImage(cover,12,13,67,67);
            else if(stationArtwork!=null)e.Graphics.DrawImage(stationArtwork,12,13,67,67);
            else e.Graphics.DrawString("Spotify Radio",smallFont,dim,new RectangleF(16,40,60,20),clipped);
            e.Graphics.DrawString(state.Title,titleFont,Brushes.White,new RectangleF(90,15,190,21),clipped);
            e.Graphics.DrawString(state.Artist,bodyFont,dim,new RectangleF(90,36,190,18),clipped);
            long position=Math.Max(0,state.Position);
            ulong now=GetTickCount64();
            if(state.Playing&&!local&&state.Stamp>0&&state.Stamp<now)position+=(long)(now-state.Stamp);
            if(state.Duration>0)position=Math.Min(position,state.Duration);
            string caption=(state.Playing?"Playing":"Paused")+"   "+state.Source;
            if(state.Duration>0)caption+="   "+FormatTime(position)+" / "+FormatTime(state.Duration);
            e.Graphics.DrawString(caption,smallFont,dim,new RectangleF(90,57,190,16),clipped);
            e.Graphics.FillRectangle(panel,90,77,186,3);
            if(state.Duration>0)e.Graphics.FillRectangle(accent,90,77,186f*position/state.Duration,3);
            if(GetTickCount64()<hudUntil) {
                if(!String.IsNullOrEmpty(hudLine))e.Graphics.DrawString(hudLine,smallFont,accent,new RectangleF(90,82,190,14),clipped);
                e.Graphics.DrawString("RB/LB skip  Y/B vol  LT/RT seek  X source",smallFont,dim,new RectangleF(12,84,76,14),clipped);
            }
        }
    }

    // Volume, repeat and shuffle, then the wheel controls of the default preset.
    string HudLine(ControlLink link) {
        var text=new StringBuilder();
        int volume=link.Read(ControlLink.VolumePercent);
        if(volume>0)text.Append("Vol ").Append(volume).Append('%');
        int repeat=link.Read(ControlLink.Repeat);
        if(repeat!=0)text.Append(text.Length>0?"   ":"").Append(repeat<0?"Repeat":"Repeat x"+repeat);
        if(link.Read(ControlLink.Shuffle)!=0)text.Append(text.Length>0?"   ":"").Append("Shuffle");
        return text.ToString();
    }

    static string FormatTime(long milliseconds) {
        long seconds=milliseconds/1000;
        return (seconds/60)+":"+(seconds%60).ToString("00");
    }

    protected override void Dispose(bool disposing) {
        if(disposing) {
            timer.Dispose();
            titleFont.Dispose(); bodyFont.Dispose(); smallFont.Dispose(); clipped.Dispose();
            if(cover!=null)cover.Dispose();
            if(stationArtwork!=null)stationArtwork.Dispose();
            if(localView!=null)localView.Dispose();
            if(localMap!=null)localMap.Dispose();
        }
        base.Dispose(disposing);
    }
}
