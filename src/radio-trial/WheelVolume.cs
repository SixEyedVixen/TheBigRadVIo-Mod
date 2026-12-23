// SPDX-License-Identifier: GPL-3.0-or-later
// WheelVolume.cs  --  the volume slider under the song lines while the radio wheel is open.
//
// The place and look follow the game's own LB ---- RB slider, as radio_volume_ui.luau of LoronsoDev's RadioVolume (MIT,
// https://github.com/LoronsoDev/gta6-vise-mods) does. Drawn here so it also works with ViceHook. The plugin says when
// the wheel is held and which volume it moves (StockRadioVolume.h, ControlBridge.h).
using System;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using System.Windows.Forms;

internal sealed class WheelVolume : Form {
    [StructLayout(LayoutKind.Sequential)] struct RectNative { internal int Left,Top,Right,Bottom; }
    [StructLayout(LayoutKind.Sequential)] struct PointNative { internal int X,Y; }
    [StructLayout(LayoutKind.Sequential)] struct SizeNative { internal int Width,Height; }
    [StructLayout(LayoutKind.Sequential,Pack=1)] struct Blend { internal byte Operation,Flags,Alpha,Format; }
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window,out uint pid);
    [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr window,out RectNative rect);
    [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr window,ref PointNative point);
    [DllImport("user32.dll")] static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr window,IntPtr dc);
    [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleDC(IntPtr dc);
    [DllImport("gdi32.dll")] static extern bool DeleteDC(IntPtr dc);
    [DllImport("gdi32.dll")] static extern IntPtr SelectObject(IntPtr dc,IntPtr item);
    [DllImport("gdi32.dll")] static extern bool DeleteObject(IntPtr item);
    [DllImport("user32.dll",SetLastError=true)] static extern bool UpdateLayeredWindow(IntPtr window,IntPtr screen,
        ref PointNative position,ref SizeNative size,IntPtr source,ref PointNative origin,int key,ref Blend blend,int flags);
    [DllImport("kernel32.dll")] static extern ulong GetTickCount64();
    [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);

    static IntPtr UseDpi(IntPtr context) {
        try { return SetThreadDpiAwarenessContext(context); }
        catch(EntryPointNotFoundException) { return IntPtr.Zero; } // before Windows 10 1607
    }

    // In units of a 1920 x 1080 screen, measured on the game's radio panel.
    const float Width1080=420, Height1080=66, Top1080=311, FadeIn=150, FadeOut=200;

    readonly CardSettings settings;
    readonly Process game;
    readonly MemoryMappedViewAccessor radio;
    readonly Func<ControlLink> control;
    readonly System.Windows.Forms.Timer timer=new System.Windows.Forms.Timer {Interval=30};
    float alpha;
    ulong last;
    int percent, maximum=100;
    bool pad=true;
    Bitmap picture;
    string drawn;

    internal WheelVolume(CardSettings settings,Process game,MemoryMappedViewAccessor radio,Func<ControlLink> control) {
        this.settings=settings; this.game=game; this.radio=radio; this.control=control;
        FormBorderStyle=FormBorderStyle.None;
        ShowInTaskbar=false;
        TopMost=true;
        StartPosition=FormStartPosition.Manual;
        timer.Tick+=(sender,args)=>{
            // Real pixels on scaled displays, so the slider is sharp. The window is created in here too.
            var previous=UseDpi(new IntPtr(-4));
            try { Step(); }
            finally { if(previous!=IntPtr.Zero)UseDpi(previous); }
        };
        timer.Start();
    }

    protected override bool ShowWithoutActivation { get { return true; } }
    protected override CreateParams CreateParams {
        get {
            var result=base.CreateParams;
            result.ExStyle|=0x08000000|0x00080000|0x00000080|0x00000020; // no focus, layered, no taskbar entry, click-through
            return result;
        }
    }

    void Step() {
        ulong now=GetTickCount64();
        float elapsed=last==0?0:now-last;
        last=now;
        var window=GetForegroundWindow();
        uint owner;
        GetWindowThreadProcessId(window,out owner);
        var link=settings.Hud?control():null;
        int wheel=0;
        if(link!=null && owner==(uint)game.Id) {
            ulong tick=radio.ReadUInt64(8);
            if(tick!=0 && tick<=now && now-tick<=500)wheel=link.Read(ControlLink.Wheel);
        }
        if((wheel&3)!=0) {
            bool own=(wheel&3)==2;
            pad=(wheel&4)!=0;
            maximum=own?200:100;
            percent=Math.Max(0,Math.Min(maximum,own?link.Read(ControlLink.VolumePercent):link.Read(ControlLink.StockVolume)*10));
            alpha=Math.Min(1,alpha+elapsed/FadeIn);
        } else if(owner!=(uint)game.Id)alpha=0;
        else alpha=Math.Max(0,alpha-elapsed/FadeOut);
        RectNative client;
        var place=new PointNative();
        if(alpha<=0 || !GetClientRect(window,out client) || !ClientToScreen(window,ref place) || client.Right<320 || client.Bottom<180) {
            if(Visible)Hide();
            return;
        }
        float unit=Unit(client.Right,client.Bottom);
        string wanted=unit+"/"+percent+"/"+maximum+"/"+pad;
        if(wanted!=drawn) {
            if(picture!=null)picture.Dispose();
            picture=Render(unit,percent,maximum,pad);
            drawn=wanted;
        }
        place.X+=(client.Right-picture.Width)/2;
        place.Y+=(int)Math.Round(Top1080*unit);
        if(!Visible)Show();
        Present(place);
    }

    // The game fits its 16:9 panel into the window and keeps it at the top.
    internal static float Unit(int width,int height) { return Math.Min(width/1920f,height/1080f); }

    void Present(PointNative place) {
        IntPtr screen=GetDC(IntPtr.Zero), memory=CreateCompatibleDC(screen), bitmap=IntPtr.Zero, previous=IntPtr.Zero;
        try {
            bitmap=picture.GetHbitmap(Color.FromArgb(0));
            previous=SelectObject(memory,bitmap);
            var size=new SizeNative {Width=picture.Width,Height=picture.Height};
            var origin=new PointNative();
            var blend=new Blend {Alpha=(byte)Math.Round(alpha*255),Format=1};
            UpdateLayeredWindow(Handle,screen,ref place,ref size,memory,ref origin,0,ref blend,2);
        } finally {
            if(previous!=IntPtr.Zero)SelectObject(memory,previous);
            if(bitmap!=IntPtr.Zero)DeleteObject(bitmap);
            DeleteDC(memory);
            ReleaseDC(IntPtr.Zero,screen);
        }
    }

    internal static Bitmap Render(float unit,int percent,int maximum,bool pad) {
        var result=new Bitmap((int)Math.Ceiling(Width1080*unit),(int)Math.Ceiling(Height1080*unit),PixelFormat.Format32bppPArgb);
        using(var g=Graphics.FromImage(result)) {
            g.SmoothingMode=SmoothingMode.AntiAlias;
            g.PixelOffsetMode=PixelOffsetMode.HighQuality;
            g.ScaleTransform(unit,unit);
            const float middle=Width1080/2, row=46, track=202;
            using(var family=Family())
            using(var text=new GraphicsPath(FillMode.Winding))
            using(var center=new StringFormat {Alignment=StringAlignment.Center})
            using(var edge=new Pen(Color.FromArgb(190,0,0,0),3.4f) {LineJoin=LineJoin.Round}) {
                text.AddString("VOLUME "+percent+"%",family,(int)FontStyle.Bold,24,new PointF(middle,2),center);
                g.DrawPath(edge,text);
                g.FillPath(Brushes.White,text);
            }
            float left=middle-track/2;
            using(var shade=new SolidBrush(Color.FromArgb(110,0,0,0)))g.FillRectangle(shade,left-1,row-2.5f,track+2,5);
            using(var line=new SolidBrush(Color.FromArgb(230,120,120,120)))g.FillRectangle(line,left,row-1.5f,track,3);
            float share=maximum>0?percent/(float)maximum:0;
            g.FillRectangle(Brushes.White,left,row-1.5f,share*(track-12),3);
            g.FillRectangle(Brushes.White,left+share*(track-12),row-3.5f,12,7);
            Button(g,left-17-24,row,false,pad);
            Button(g,left+track+17,row,true,pad);
        }
        return result;
    }

    static FontFamily Family() {
        foreach(var name in new[]{"Bahnschrift Condensed","Bahnschrift","Segoe UI"})
            try { return new FontFamily(name); } catch(ArgumentException) {}
        return new FontFamily(System.Drawing.Text.GenericFontFamilies.SansSerif);
    }

    // The D-Pad with its up or down arm lit, or an arrow key.
    static void Button(Graphics g,float x,float middle,bool up,bool pad) {
        const float size=24;
        float top=middle-size/2, center=x+size/2;
        using(var dark=new SolidBrush(Color.FromArgb(215,28,28,33)))
        using(var dim=new SolidBrush(Color.FromArgb(255,125,125,130))) {
            if(pad) {
                const float arm=8;
                g.FillEllipse(dark,x-1,top-1,size+2,size+2);
                g.FillRectangle(dim,x+3,middle-arm/2,size-6,arm);
                g.FillRectangle(dim,center-arm/2,top+3,arm,size-6);
                g.FillRectangle(Brushes.White,center-arm/2,up?top+3:middle,arm,size/2-3);
            } else {
                g.FillRectangle(dark,x,top,size,size);
                using(var frame=new Pen(Color.White,1.6f))g.DrawRectangle(frame,x+1,top+1,size-2,size-2);
                float tip=up?-5:5;
                g.FillPolygon(Brushes.White,new[]{new PointF(center,middle+tip),new PointF(center-5.5f,middle-tip),
                    new PointF(center+5.5f,middle-tip)});
            }
        }
    }

    protected override void Dispose(bool disposing) {
        if(disposing) {
            timer.Dispose();
            if(picture!=null)picture.Dispose();
        }
        base.Dispose(disposing);
    }
}
